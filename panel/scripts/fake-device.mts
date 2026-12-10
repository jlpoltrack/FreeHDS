// The fake device the check-link/-dmm/-dmm-log/-scope scripts drive, and their shared helpers.
// Each script is its own process (scripts/run-checks.mjs runs them in parallel): own store, own link.
import assert from 'node:assert/strict';
import { sleep } from '../src/link.ts';
import { dmmCsvParts, dmmRec, stopDmmLog } from '../src/dmmlog.ts';
import { clearDmmData } from '../src/io/dmm.ts';

export const enc = new TextEncoder();
const dec = new TextDecoder();
export const IDN = 'OpenOSC,DS1052,TEST0001,0.21.7';
export type Answer = string | Uint8Array | { after: number; reply: string } | null;

// Answers each line in order and only after the previous answer, like the firmware. `ahead`: the most
// lines ever received past the last answered query (the firmware parser holds 4).
export function fakePort(device: (cmd: string) => Answer) {
  let ese = '0'; // the resync's mark (Link.sync): every fake keeps it, as the firmware does
  const answer = (c: string): Answer => (c === '*ESE?' ? ese : c.startsWith('*ESE ') ? ((ese = c.slice(5)), null) : device(c));
  let out!: ReadableStreamDefaultController<Uint8Array>;
  let busy = Promise.resolve();
  let pending = '', answered = -1;
  const written: string[] = [];
  const writes: string[][] = []; // the lines of each write: one batch, up to IN_FLIGHT ahead
  const seen = { ahead: 0 };
  const emit = (b: Uint8Array) => { try { out.enqueue(b); } catch { /* port closed */ } };
  const port = {
    readable: new ReadableStream<Uint8Array>({ start(c) { out = c; } }),
    writable: new WritableStream<Uint8Array>({
      write(chunk) {
        pending += dec.decode(chunk);
        writes.push(pending.split('\n').slice(0, -1));
        for (let i = pending.indexOf('\n'); i >= 0; i = pending.indexOf('\n')) {
          const cmd = pending.slice(0, i), at = written.length;
          pending = pending.slice(i + 1);
          written.push(cmd);
          seen.ahead = Math.max(seen.ahead, at - answered);
          busy = busy.then(async () => {
            await sleep(0); // a real port's reads are tasks: a loop that never sleeps must not starve timers
            const a = answer(cmd);
            if (a === null) return;
            if (a instanceof Uint8Array) emit(a);
            else if (typeof a === 'string') emit(enc.encode(a + '\n'));
            else { await sleep(a.after); emit(enc.encode(a.reply + '\n')); }
            if (cmd.includes('?')) answered = at;
          });
        }
      },
    }),
    open: async () => {},
    close: async () => {},
    getInfo: () => ({ usbVendorId: 0x0483, usbProductId: 0x572a }), // OpenOSC's, so io's `matches` takes it
  };
  // drop: the cable is pulled (the reader errors, as Web Serial's does).
  return { port: port as unknown as SerialPort, written, writes, seen, drop: () => out.error(new Error('device lost')) };
}

// navigator.serial over ports the check can change: a re-enumeration drops the old port (`drop()`)
// and pushes a new one onto the returned list, as Web Serial hands out a new SerialPort.
export function fakeSerial(...ports: SerialPort[]) {
  const list = [...ports];
  Object.defineProperty(navigator, 'serial', { configurable: true, value: { getPorts: async () => [...list], requestPort: async () => list[0] } });
  return list;
}

// MMEM:CAT? / MMEM:DATA? / SYST:ERR? over `folders` (folder → files) as scpi/system.cpp answers them:
// `page` entries a listing at most; a name over 60 characters is one too long for a reply, so the page
// stops before it, and a page that would start with it holds none and queues -223. A file named in
// `busy` (or a missing one) answers NAN and queues its error.
type DeviceFiles = Record<string, { name: string; data: Uint8Array }[]>;
export function fileDevice(folders: DeviceFiles, page = 3, busy = new Set<string>()) {
  const errors: string[] = [];
  const failed = (error: string) => { errors.push(error); return 'NAN'; };
  const block = (b: Uint8Array) => {
    const n = String(b.length);
    return Uint8Array.from([...enc.encode(`#${n.length}${n}`), ...b, 10]);
  };
  const listing = (folder: string, start: number) => {
    const files = folders[folder];
    if (!files) return failed('-257,"File name error"');
    const shown: typeof files = [];
    for (const f of files.slice(start, start + page)) {
      if (f.name.length > 60) break;
      shown.push(f);
    }
    if (!shown.length && start < files.length) errors.push('-223,"Too much data"');
    return [files.length, shown.length, ...shown.map((f) => `"${f.name}",${f.data.length}`)].join(',');
  };
  const reading = (folder: string, name: string) => {
    if (busy.has(name)) return failed('-221,"Settings conflict"');
    const f = folders[folder]?.find((x) => x.name === name);
    return f ? block(f.data) : failed('-256,"File name not found"');
  };
  return fakePort((c) => {
    if (c === 'SYST:ERR?') return errors.shift() ?? '0,"No error"';
    const list = /^MMEM:CAT\? "([A-Z]+)",(\d+)$/.exec(c);
    if (list) return listing(list[1], +list[2]);
    const read = /^MMEM:DATA\? "([A-Z]+)\/(.+)"$/.exec(c);
    if (read) return reading(read[1], read[2]);
    return c.includes('?') ? '0' : null;
  });
}

// The commands a run sent, each once: queries whole, settings by header (their values vary with timing).
// Frozen per path on 0.21.19, so a change for newer firmware can't alter what older firmware gets.
// A 0.22 meter (0.22.10+) takes DMM profile commands as DMM:<command>. `meter(c)` strips the prefix for the
// fake's tables and keeps every DMM profile command that came without it in `bare` (any case, any long form).
export function dmmPrefix() {
  const bare: string[] = [];
  const meter = (c: string) => {
    if (/^(CONF|AUTO|RANG|FUNC|READ|MEAS)/i.test(c)) bare.push(c);
    return c.replace(/^DMM:/, '');
  };
  return { bare, meter };
}

export const distinct = (sent: string[]) => [...new Set(sent.map((c) => (c.includes('?') ? c : c.split(' ')[0])))].sort();

// The meter's grouped scope queries (0.22.9): ACQ:STAT? and ACQ:SETT? answer these single queries in this
// order, `|` between them, NAN for one it can't answer. Copied from the firmware, not from the panel's
// tables: OpenOSC v0.22.15 src/scpi/scope.cpp StatusFields / SettingFields.
export const ACQ_STAT_FIELDS = [
  'TRIG:STAT', 'TRIG:SWE', 'ACQ:SRAT', 'ACQ:INT:STAT', 'ACQ:PROG', 'CHAN1:FCNT', 'CHAN2:FCNT', 'MEAS:FCNT:QUAL', 'SYST:REM',
];
export const ACQ_SETT_FIELDS = [
  'TIM:SCAL', 'TIM:OFFS', 'TRIG:EDGE:SOUR', 'TRIG:EDGE:SLOP', 'TRIG:EDGE:LEV',
  'TRIG:EDGE:NREJ', 'TRIG:POS', 'ACQ:MDEP', 'ACQ:ROLL', 'ACQ:INT',
  'CHAN1:DISP', 'CHAN1:COUP', 'CHAN1:PROB', 'CHAN1:SCAL', 'CHAN1:OFFS',
  'CHAN2:DISP', 'CHAN2:COUP', 'CHAN2:PROB', 'CHAN2:SCAL', 'CHAN2:OFFS',
  'TRIG:MODE', 'TRIG:WHEN', 'TRIG:TIME:LOW', 'TRIG:TIME:UPP', 'TRIG:LEV:LOW', 'TRIG:LEV:HIGH',
];
// One grouped reply from the device's own answers to the single queries.
export const grouped = (fields: string[], ask: (q: string) => string | undefined) => fields.map((f) => ask(`${f}?`) ?? 'NAN').join('|');

// Each check file counts its own asserts and prints them at the end.
let checks = 0;
export const check = (n = 1) => void (checks += n);
export const passed = (name: string) => console.log(`${name}: ${checks} checks passed`);

export async function until(cond: () => boolean, what: string, ms = 2000) {
  for (const end = performance.now() + ms; !cond() && performance.now() < end;) await sleep(10);
  assert.ok(cond(), what);
  check();
}

// Recorded data outlives a loop and a link: each DMM section starts from none.
export const freshDmm = async () => { stopDmmLog(); await clearDmmData(); };
export const dmmCsv = () => dmmCsvParts().join('');
// The recorded entries; NaN = a break (OL, blank or pause).
export const recValues = () => Array.from({ length: dmmRec.length }, (_, i) => dmmRec.v(i));
export const lastValue = () => dmmRec.v(dmmRec.length - 1);

// A fake from three tables: set-commands change state, `wave` queries are computed, `cfg` are fixed.
// A `wave` answer of null is a reply that never comes (a lost one); an unknown query answers NAN.
export function tableDevice(setting: Record<string, (arg: string) => void>, wave: Record<string, () => Answer>, cfg: Record<string, string>) {
  return fakePort((c) => {
    const [cmd, arg] = c.split(' ');
    setting[cmd]?.(arg);
    if (c in wave) return wave[c]();
    return cfg[c] ?? (c.includes('?') ? 'NAN' : null);
  });
}
