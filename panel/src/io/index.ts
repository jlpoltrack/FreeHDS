// Device I/O entry point for the views: connection + profile-switch state machine, the store →
// SCPI sync subscription, and system commands. Instruments live in ./dmm ./scope ./gen ./bode,
// shared plumbing (link, ctl, remote, loop control) in ./core. Timings measured on a real ZT703S
// are cited inline.
import { fwHas, LINK_LABEL, nextSignal, openHdsCaps, PROFILE_OF, rssiOf, SIGNAL_NONE, useBoard, RECONNECT_MS, reconnectMs, SWITCH_MS, type LinkKind, type Mode, type Profile } from '../device';
import { stopDmmLog } from '../dmmlog';
import { isOpenHds, matches, sleep, USB_IDS, type Transport } from '../link';
import { blePipe, pickBle, wifiUrl, wsPipe } from '../transports';
import { OPENHDS_UNANSWERED } from '../openhds';
import { useDev, type State } from '../store';
import { applying, ctl, current, errText, fail, get, type Key, lastSent, link, localAt, now, on, onOff, runLoop, serves, set, stopLoop } from './core';
import { dmmLoop, flushDmm } from './dmm';
import { filesIdle } from './files';
import { flushGen, readGen } from './gen';
import { flushScope, forgetWav, scopeLoop } from './scope';

export { download } from './core';
export { atLimit, dmmRec, liveReading, liveTrig, logMatches, setDmmFunc, setThermocouple, setTrig, shownFunc, startDmmLog, stopDmmLog } from '../dmmlog';
export { clearDmmData, exportDmmLog } from './dmm';
export { discardSaved, restoreSaved } from './saved';
export { clearRef, exportScope, FFT_MAX, followRef, hasRefs, onRefs, REF_SLOTS, resetMeasStats, saveRef, showRef, WIRELESS_FFT_MAX, scopeAuto, scopeData, scopeForce, scopeRun, scopeSingle, scopeStop, type ScopeRef, type ScopeRefs } from './scope';
export { bodeStop, bodeSweep } from './bode';
export { downloadFile, FOLDERS, listFolder, type DeviceFile, type Folder } from './files';
export { choicesAt, here, linksAt, onModule } from '../transports';

// ---------------------------------------------------------------- sync: store edits → SCPI
const timers: Partial<Record<Key, ReturnType<typeof setTimeout>>> = {};
const FLUSH: { [K in Key]: (a: State[K], b: State[K]) => Promise<void> } = { scope: flushScope, dmm: flushDmm, gen: flushGen };

useDev.subscribe((s, prev) => {
  if (applying || s.link !== 'connected') return;
  for (const k of ['scope', 'dmm', 'gen'] as const) {
    if (s[k] === prev[k]) continue;
    localAt[k] = now();
    timers[k] ??= setTimeout(() => void flush(k), 60); // coalesce slider drags
  }
});

// Diffs against what was last sent (read at flush time, so edits within 60 ms collapse). One flush per
// slice at a time: edits made while it waits behind a frame read go out together afterwards, rather than
// one queued batch per 60 ms, each restarting the device's capture.
const flushing: Partial<Record<Key, boolean>> = {};
const again: Partial<Record<Key, boolean>> = {};
async function flush<K extends Key>(k: K) {
  timers[k] = undefined;
  if (flushing[k]) { again[k] = true; return; }
  flushing[k] = true;
  try {
    do {
      again[k] = false;
      const cur = get()[k];
      const prev = (lastSent[k] ?? cur) as State[K];
      lastSent[k] = cur as never;
      await FLUSH[k](prev, cur);
    } while (again[k]);
  } finally {
    flushing[k] = false;
  }
}

// Nothing reads the meter once the link leaves 'connected' (profile switch, disconnect, lost cable):
// a log stops there and keeps its data. A lease belongs to its connection: left set, it would keep the
// next session's loop from starting (startLoop). A Bode sweep takes it again once the same meter is back.
useDev.subscribe((s, prev) => {
  if (s.lease === 'files' && s.link !== 'connected') set({ lease: null });
  if (prev.link === 'connected' && s.link !== 'connected') {
    stopDmmLog();
    if (s.lease) set({ lease: null });
  }
});

// ---------------------------------------------------------------- connection + profile switch
let switching = false;
let expectClose = false;
// Bumped by Disconnect. A reconnect or profile switch in progress checks it after each wait and gives up
// quietly: the panel never brings back a device the user disconnected.
let session = 0;
let skipGranted = false;
// How to open the Wi-Fi / Bluetooth link again without a user gesture (reconnect, a switch that lost it).
let wireless: (() => Promise<Transport>) | null = null;
const PROFILE_WAIT_MS = 10_000; // a profile switch: the meter back on USB, or *IDN? naming it over Wi-Fi/BLE

// probe: a profile switch keeps the board, so it skips the board probe.
async function openPort(port: SerialPort, probe = true) {
  link.onClose = null;
  await link.open(port);
  await handshake(probe);
}

async function openWireless(open: () => Promise<Transport>, probe = true) {
  link.onClose = null;
  link.openTransport(await open());
  await handshake(probe);
}

async function handshake(probe: boolean) {
  const idn = await link.identify();
  if (!idn) { await link.close(); throw new Error('No OpenOSC or FreeHDS reply to *IDN?'); }
  link.onClose = onLinkClosed;
  // FreeHDS: features from SYST:CAP?, its own board tables, and one session for scope, meter and generator
  // (SYST:MODE changes only the screen, nothing re-enumerates): the panel's parallel mode.
  const hds = isOpenHds(idn);
  link.unanswered = new Set(hds ? OPENHDS_UNANSWERED : []);
  link.b64 = hds;
  const cap = hds ? await link.q('SYST:CAP?').catch(() => '') : '';
  openHdsCaps(hds ? cap : null);
  // FreeHDS 0.15+: its clock from this computer's (UTC, offset east in minutes, now as the setting's stamp)
  if (/DATA=[^,]*\bCLOCK\b/.test(cap)) {
    const utc = Math.floor(Date.now() / 1000), tz = -new Date().getTimezoneOffset();
    await link.q(`SYST:CLOC:SYNC? ${utc},${tz},${utc}`).catch(() => '');
  }
  useBoard(hds ? 'HDS25S' : null);
  // par: read again before a switch that needs it (SYST:PAR?), never at connect.
  set({ ...identity(idn), via: link.kind, par: hds, voltWarn: null, signal: SIGNAL_NONE, ...(hds ? { model: 'HDS25S' as const } : {}) });
  if (probe && !hds) await probeBoard();
}

function identity(idn: string) {
  const [, model, serial, fw] = idn.split(',');
  return { idn: { model, serial, fw }, profile: (model === 'XDM1041' ? 'XDM1041' : 'DS1052') as Profile };
}

// *IDN? names only the emulated instrument. SOUR:VOLT (module amplitude) exists on the ZT706S
// only: it answers a number and no error, the ZT703S NAN and -241 "Hardware missing". Generator commands
// work in both profiles. Both replies must agree: one reply left over from the module's previous client
// shifts them, and a NAN read as the error made a ZT703S a ZT706S (Bode offered 10 MHz). Otherwise
// resync and ask again; never clear, the ZT703S, whose limits are the lower ones.
async function probeBoard() {
  for (let i = 0; i < 3; i++) {
    const [volt, err] = await link.texts(['*CLS', 'SOUR:VOLT?', 'SYST:ERR?']).catch(() => ['', '']);
    const amplitude = Number.isFinite(parseFloat(volt));
    if (amplitude ? err.startsWith('0,') : err.startsWith('-241')) return set({ model: amplitude ? 'ZT706S' : 'ZT703S' });
    await link.identify(3).catch(() => null);
  }
  set({ model: 'ZT703S' });
}

// Below FW.min or an unreadable version: the user decides before anything polls the meter.
let fwAnswer: ((ok: boolean) => void) | null = null;
function askFw(fw: string | undefined): Promise<boolean> {
  if (fwHas(fw, 'min')) return Promise.resolve(true);
  set({ fwWarn: fw ?? '' });
  return new Promise((resolve) => { fwAnswer = resolve; });
}

export function answerFw(ok: boolean) {
  const resolve = fwAnswer;
  fwAnswer = null;
  set({ fwWarn: null });
  resolve?.(ok);
}

function onLinkClosed() {
  answerFw(false); // a cable pulled while the firmware dialog is open: that connect never starts
  if (switching) return;
  if (!expectClose && get().link === 'connected') return void reconnect();
  void stopLoop();
  set({ link: 'disconnected' });
  if (!expectClose) fail('Device disconnected (cable, hub or reboot).');
  expectClose = false;
}

// A remembered port that opens but stays silent takes ~15 s to give up on. By then the click's
// user activation (~5 s) is gone and requestPort() would throw, so ask for a second click.
async function pickPort() {
  const granted = skipGranted ? undefined : (await navigator.serial!.getPorts()).find(matches);
  if (granted) {
    try { await openPort(granted); return; } catch (e) {
      if (navigator.userActivation && !navigator.userActivation.isActive) {
        skipGranted = true;
        throw new Error(`the remembered port did not answer (${errText(e)}). Click Connect again to pick a port`, { cause: e });
      }
    }
  }
  await openPort(await navigator.serial!.requestPort({ filters: USB_IDS }));
}

export async function connect(kind: LinkKind = 'usb') {
  if (kind === 'usb' && !navigator.serial) return fail('Web Serial is not available in this browser. Use Chrome, Edge or Firefox 151+.');
  set({ link: 'connecting', error: null });
  wireless = null;
  try {
    if (kind === 'usb') await pickPort();
    else {
      wireless = await opener(kind);
      await openWireless(wireless);
    }
    skipGranted = false;
    if (!(await askFw(get().idn?.fw))) return await closeUnused();
    await afterOpen();
  } catch (e) {
    set({ link: 'disconnected' });
    const m = errText(e);
    if (/No port selected|cancelled the requestDevice/i.test(m)) return; // the user closed the browser's chooser
    if (kind !== 'usb' || skipGranted) return fail(`Connect failed: ${m}.`);
    fail(`Connect failed: ${m}. On Linux add yourself to the dialout group; check Settings → Files & USB on the device.`);
  }
}

// Bluetooth asks for the device once (needs the click); the returned opener reconnects to it without asking.
async function opener(kind: 'wifi' | 'ble'): Promise<() => Promise<Transport>> {
  if (kind === 'wifi') {
    const url = wifiUrl();
    return () => wsPipe(url);
  }
  const device = await pickBle();
  return () => blePipe(device);
}

// The port answered *IDN?: connect() and a reconnect go on alike. The view follows the profile unless it
// works in both (Generator).
async function afterOpen() {
  const remoteOn = on(await link.q('SYST:REM?').catch(() => '0'));
  const { profile, mode } = get();
  const fits = (PROFILE_OF[mode] === null || PROFILE_OF[mode] === profile) && !usbOnly(mode);
  set({ remote: remoteOn, link: 'connected', mode: fits ? mode : profile === 'XDM1041' || usbOnly('scope') ? 'dmm' : 'scope' });
  // After the loop's first batch, where the scope holds a frame: its 9 queries took 4 ms there, ~380 ms
  // before it (ZT703S, 0.21.19). The view shows the defaults meanwhile.
  startLoop();
  void readGen(true);
  void watchProfile();
  void followHdsMode();
}

// Closed by the device while connected (a mode switch on its keys, a reboot): wait for the same device
// (same serial) to come back. Another granted meter is never taken over.
async function reconnect() {
  const mine = session, gone = () => session !== mine;
  switching = true; // closes on the way are this function's to handle
  set({ link: 'reconnecting' });
  const old = link.port, serial = get().idn?.serial, same = () => get().idn?.serial === serial;
  try {
    await stopLoop();
    await link.close();
    if (link.kind === 'usb') await reopen(old, RECONNECT_MS, true, gone, same);
    else await reopenWireless(reconnectMs(link.kind), true, gone, same);
    if (gone()) return await link.close();
    // A reboot may bring other firmware: the same check as connect(), its dialog on the connect screen.
    if (!fwHas(get().idn?.fw, 'min')) {
      set({ link: 'connecting' });
      if (!(await askFw(get().idn?.fw)) || gone()) {
        await link.close();
        set({ link: 'disconnected' });
        return;
      }
    }
    await afterOpen();
  } catch {
    if (gone()) return;
    set({ link: 'disconnected' });
    fail('Device disconnected (cable, hub or reboot).');
  } finally {
    switching = false;
  }
}

// A profile change re-enumerates USB: the old port goes and the device returns. Chrome hands out a new
// SerialPort; Firefox hands back the same object once the device is there again. A new port wins; the
// old one is tried only while none is listed, one open per pass, so a stale port left in the list never
// holds up the new one. `fits`: the opened port is the device wanted; one that isn't is closed and skipped.
async function reopen(old: SerialPort | null, ms: number, probe: boolean, gone: () => boolean, fits = () => true) {
  const skip = new Set<SerialPort>();
  for (const end = now() + ms; now() < end && !gone();) {
    const ports = (await navigator.serial!.getPorts()).filter((x) => matches(x) && !skip.has(x));
    const p = ports.find((x) => x !== old) ?? ports.find((x) => x === old);
    if (!p) { await sleep(30); continue; }
    if (p !== old) skip.add(p);
    if (!(await openRetrying(p, probe, p === old ? 0 : ms, gone))) { await sleep(30); continue; }
    if (fits()) return;
    skip.add(p);
    await link.close();
  }
  throw new Error(gone() ? 'disconnected' : 'device did not come back');
}

// Wi-Fi / Bluetooth: the same module again, no chooser. A refused or failed open (Wi-Fi: 409 until the module
// drops the old client) is retried until `ms` has passed; another meter answering ends it.
async function reopenWireless(ms: number, probe: boolean, gone: () => boolean, fits = () => true) {
  for (const end = now() + ms; now() < end && !gone();) {
    try {
      await openWireless(wireless!, probe);
    } catch {
      await sleep(500);
      continue;
    }
    if (fits()) return;
    await link.close();
    break;
  }
  throw new Error(gone() ? 'disconnected' : 'device did not come back');
}

// A port that has just appeared can refuse to open for a moment: retry it until `ms` has passed.
async function openRetrying(p: SerialPort, probe: boolean, ms: number, gone: () => boolean) {
  for (const end = now() + ms; !gone();) {
    try {
      await openPort(p, probe);
      return true;
    } catch {
      if (now() > end) return false;
      await sleep(50);
    }
  }
  return false;
}

// Declined at the firmware dialog. A lost cable already closed the link (and toasted): setting
// expectClose then would swallow the next real disconnect's toast.
async function closeUnused() {
  if (!link.closed) { expectClose = true; await link.close(); }
  set({ link: 'disconnected' });
}

// A loop on a silent meter (a wireless stall) would hold Disconnect through its timeouts, resyncs and WAV:SNAP (~20 s):
// past this the link closes under it, which ends its read at once. OpenOSC drops a held frame after 10 s itself;
// FreeHDS holds none (a record read restarts the acquisition on its own).
const DISCONNECT_WAIT_MS = 1500;

export async function disconnect() {
  session++;
  wireless = null;
  await Promise.race([stopLoop(), sleep(DISCONNECT_WAIT_MS)]);
  expectClose = true;
  await link.close();
  // Its onLinkClosed has run by now (close waits for the read loop); during a switch or reconnect it
  // returned early, so this flag would swallow the next real cable pull's toast.
  expectClose = false;
  set({ link: 'disconnected' });
}

async function switchProfile(want: Profile) {
  const mine = session, gone = () => session !== mine;
  switching = true;
  set({ link: 'switching' });
  const old = link.port;
  try {
    await link.run([`SYST:MODE ${want === 'DS1052' ? 'SCOPe' : 'DMM'}`]);
    if (link.kind === 'usb') {
      // The reply is lost: the port drops ~0.12 s later and the device returns ~0.6 s after.
      for (const end = now() + 5000; !link.closed && now() < end && !gone();) await sleep(10);
      await link.close();
      await reopen(old, PROFILE_WAIT_MS, false, gone);
    } else await waitProfile(want, gone);
    if (gone()) return await link.close();
    set({ link: 'connected' });
  } catch (e) {
    if (gone()) return;
    if (!link.closed) await link.close(); // a wireless link is still open
    set({ link: 'disconnected' });
    fail(`Mode switch failed: ${errText(e)}. Reconnect.`);
  } finally {
    switching = false;
  }
}

// Wi-Fi / Bluetooth: the meter's USB re-enumerates but the wireless session stays (upstream esp32c3 README):
// *IDN? names the new profile once the switch is done (~0.2 s without an answer meanwhile). A link that
// drops on the way is reopened once.
async function waitProfile(want: Profile, gone: () => boolean) {
  for (const end = now() + PROFILE_WAIT_MS; now() < end && !gone(); await sleep(80)) {
    if (link.closed) await reopenWireless(end - now(), false, gone);
    if (get().profile === want) return;
    const idn = await link.identify(1);
    if (idn && identity(idn).profile === want) return void set(identity(idn));
  }
  if (!gone()) throw new Error('the meter did not switch profile');
}

// Over Wi-Fi / Bluetooth a profile change on the meter's keys (or SYST:PAR OFF from the console) closes nothing,
// and from 0.22.19 (#301) the session answers the other profile's queries with NAN (-113) at once: no loop
// notices. So *IDN? is asked every PROFILE_POLL_MS (~10 ms over Wi-Fi) and a new profile followed like a USB
// re-enumeration. One watch per connection; it idles while a switch, reconnect or lease runs.
const PROFILE_POLL_MS = 1500, SIGNAL_POLL_MS = 5000;
let watching = -1;
// Also reads the link's signal level (0.23 level; FreeHDS SYST:CAP? RSSI) every SIGNAL_POLL_MS: the one wireless-only poll there is.
async function watchProfile() {
  if (link.kind === 'usb' || watching === link.opens) return;
  const mine = (watching = link.opens);
  let signalDue = 0;
  while (link.opens === mine && !link.closed) {
    await sleep(PROFILE_POLL_MS);
    if (switching || get().link !== 'connected' || get().lease) continue;
    const idn = await link.q('*IDN?').catch(() => null);
    if (idn) await followProfile(idn);
    if (now() < signalDue || !fwHas(get().idn?.fw, 'rssi') || get().link !== 'connected' || link.opens !== mine) continue;
    signalDue = now() + SIGNAL_POLL_MS;
    await readSignal();
  }
}

// Timed inside its transaction: the time on the wire, not the wait behind the scope loop's reads.
async function readSignal() {
  const { reply, ms } = await link.tx(async (run) => {
    const t = now(), [r] = await run(['SYST:WIRE:RSSI?']);
    return { reply: r.text ?? '', ms: now() - t };
  }).catch(() => ({ reply: '', ms: Infinity }));
  if (get().link === 'connected') set({ signal: nextSignal(get().signal, rssiOf(reply, link.kind), ms) });
}

async function followProfile(idn: string) {
  const next = identity(idn);
  if (link.kind === 'usb' || switching || get().link !== 'connected' || next.profile === get().profile) return;
  const mine = session;
  set({ link: 'reconnecting' }); // the overlay; setMode and another follow wait for 'connected'
  await stopLoop();
  if (session !== mine || link.closed) return; // Disconnect, or onLinkClosed has already reported the loss
  set({ ...next, par: false });
  await afterOpen();
}

// FreeHDS: the scope's Mode key changes its screen without a word on the link. Follow a change of SYST:MODE? that
// the panel didn't make (never its own tab back: Generator and Bode keep the scope's screen as it was).
const DEV_MODE: Record<string, Mode> = { SCOP: 'scope', DMM: 'dmm', GEN: 'gen' };
const HDS_MODE_POLL_MS = 1000;
let devMode = '', ownSwitchAt = 0, followingMode = -1;
async function followHdsMode() {
  if (get().model !== 'HDS25S' || followingMode === link.opens) return;
  const mine = (followingMode = link.opens);
  devMode = '';
  for (let first = true; link.opens === mine && !link.closed; first = false) {
    if (!first) await sleep(HDS_MODE_POLL_MS); // the first read at once: the screen as found is the base
    if (get().link !== 'connected' || get().lease) continue;
    const asked = now();
    const m = (await link.q('SYST:MODE?').catch(() => '')).trim().toUpperCase();
    if (!DEV_MODE[m] || asked < ownSwitchAt + SWITCH_MS) continue; // asked before our own switch had settled
    if (devMode && m !== devMode && get().mode !== DEV_MODE[m]) void setMode(DEV_MODE[m]);
    devMode = m;
  }
}

// FreeHDS over its BLE bridge: no Bode (owner, 2026-12-03): its records take a second or more each over BLE, where the
// scope's screen view (WAV:VIEW?) comes about 11 times a second (docs/panel.md).
export const usbOnly = (m: Mode) => get().model === 'HDS25S' && link.kind === 'ble' && m === 'bode';

export async function setMode(m: Mode) {
  if (get().link === 'switching' || get().link === 'reconnecting' || get().lease || usbOnly(m)) return;
  set({ mode: m });
  const id = await stopLoop(); // the scope loop releases its held frame on exit
  await filesIdle(); // right after Files was closed, a listing may still page
  if (get().link !== 'connected' || !current(id)) return;
  const want = PROFILE_OF[m];
  if (want) await toProfile(want);
  // A parallel switch never leaves `connected`, which ends a DMM log on a profile switch: end it here.
  if (get().par && m !== 'dmm' && m !== 'gen') stopDmmLog();
  if (current(id) && get().link === 'connected') {
    if (m === 'gen') await readGen(true);
    startLoop();
  }
}

// SYST:PAR (0.22.10, SCPI only, never set by the panel): the session serves both profiles and SYST:MODE
// changes only the screen, no re-enumeration. Read just before a switch that would need the other profile.
async function toProfile(want: Profile) {
  if (fwHas(get().idn?.fw, 'v022') && want !== get().profile) set({ par: on(await link.q('SYST:PAR?').catch(() => '0')) });
  if (get().par) {
    devMode = want === 'DS1052' ? 'SCOP' : 'DMM';
    ownSwitchAt = now();
    await ctl([`SYST:MODE ${want === 'DS1052' ? 'SCOPe' : 'DMM'}`]);
  }
  else if (want !== get().profile) await switchProfile(want);
}

// One loop at a time, chosen by mode + profile; the generator view runs one only for a DMM log or an
// armed trigger (it keeps the meter profile if opened from it), the Bode view none.
function startLoop() {
  const { mode, profile, logging, armed, lease } = get();
  if (lease) return; // Files (until closeFiles) or a Bode sweep holds the link
  if ((mode === 'dmm' || (mode === 'gen' && (logging || armed))) && serves('XDM1041')) runLoop('dmm', dmmLoop);
  else if (mode === 'scope' && serves('DS1052')) runLoop('scope', scopeLoop);
  else set({ stats: `${LINK_LABEL[link.kind]} · ${profile} profile · idle` });
}

// ---------------------------------------------------------------- system
// The Files dialog: no live updates while it is open (owner's choice), so file reads never meet a
// frame stream holding the transfer stage (MMEM:DATA? -200).
let filesOpen: Promise<unknown> = Promise.resolve();
export async function openFiles() {
  if (get().lease) return; // a Bode sweep owns the device until its restore
  filesOpen = stopLoop(); // the scope loop releases its held frame on exit
  set({ lease: 'files' }); // mounts the dialog, which waits for filesReady()
  await filesOpen;
}
// The dialog lists only once the live loop has let go of the link.
export const filesReady = () => filesOpen;

// A listing pages on after Close: the loop waits for every file read before it uses the link again.
// A mode click meanwhile (setMode also waits for them) starts the loop instead: then this one doesn't.
export async function closeFiles() {
  if (get().lease !== 'files') return;
  set({ lease: null });
  const id = await stopLoop();
  await filesIdle();
  if (current(id) && get().link === 'connected' && !get().lease) startLoop();
}

export async function setRemote(v: boolean) {
  if (await ctl([`SYST:REM ${onOff(v)}`])) return;
  const r = await link.q('SYST:REM?').catch(() => null);
  if (r !== null) set({ remote: on(r) });
}

export async function screenshot(): Promise<Blob | null> {
  try {
    const [r] = await link.run(['DISP:DATA?'], 10000);
    if (!r.bin) { fail(`Screenshot: ${r.text}`); return null; }
    return new Blob([r.bin as BlobPart], { type: 'image/bmp' });
  } catch (e) {
    fail(`Screenshot failed: ${errText(e)}`);
    return null;
  }
}

const clog = (...l: string[]) => set({ consoleLog: [...get().consoleLog, ...l].slice(-500) });

export async function consoleSend(cmd: string) {
  clog(`> ${cmd}`);
  // It may move WAV:SOUR/STAR/STOP/POIN under the frame reads: forgotten before the next batch runs.
  const run = (lines: string[], timeout?: number) => link.tx(async (r) => {
    try { return await r(lines, timeout); } finally { forgetWav(); }
  });
  try {
    if (cmd.includes('?')) {
      const [r] = await run([cmd], 10000);
      clog(r.text ?? `<${r.bin!.length}-byte block>`);
    } else {
      const [e] = await run([cmd, 'SYST:ERR?']);
      if (!e.text?.startsWith('0,')) clog(e.text ?? '');
    }
  } catch (e) {
    clog(`<${errText(e)}>`);
  }
}

export async function deviceInfo() {
  set({ console: true });
  const hds = get().model === 'HDS25S';
  for (const c of hds ? ['*IDN?', 'SYST:CAP?', 'SYST:MODE?', 'SYST:ERR?'] : ['*IDN?', 'SYST:MODE?', 'SYST:REM?', 'SYST:CLOC:MODE?', 'SYST:PERF?', 'SYST:MEM?', 'SYST:CAL:FACT?', 'SYST:ERR?']) await consoleSend(c);
}
