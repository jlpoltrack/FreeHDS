// The panel's own connect, scope, meter and generator code against a real FreeHDS scope on USB (its CDC port), with
// Node standing in for the browser's Web Serial. First reads only.
// Then the settings, changed in the store as a click does: each read back from the scope and kept by the panel, all
// put back at the end and compared reply by reply. The meter never gets a current function (a shunt across the leads).
// Run: `npm run hw -- [/dev/cu.usbmodemXXXX]` with the scope on; exits 1 if a check failed.
import { execFileSync } from 'node:child_process';
import { openSync, read, write } from 'node:fs';
import { sleep } from '../src/link.ts';
import * as io from '../src/io/index.ts';
import { link } from '../src/io/core.ts';
import { scopeData } from '../src/io/scope.ts';
import { readFile } from '../src/io/files.ts';
import { useDev, type State } from '../src/store.ts';
import { MEM_DEPTHS, TIMEBASES, VDIV_MV, fwHas } from '../src/device.ts';

const trace = !!process.env.TRACE;
// The scope's CDC port only (1209:0002), never another usbmodem: its tty under its own USB device node.
function scopePort(): string {
  const usb = execFileSync('ioreg', ['-p', 'IOUSB', '-l', '-w0']).toString();
  for (const dev of usb.split('+-o ').slice(1)) {
    const name = dev.slice(0, dev.indexOf('@'));
    if (!/"idVendor" = 4617\b/.test(dev) || !/"idProduct" = 2\b/.test(dev)) continue;
    const node = execFileSync('ioreg', ['-r', '-n', name, '-l', '-w0']).toString();
    const tty = /"IOCalloutDevice" = "([^"]+)"/.exec(node)?.[1];
    if (tty) return tty;
  }
  console.error('no FreeHDS scope on USB (1209:0002): connect it and turn it on');
  process.exit(2);
}
const dev = process.argv[2] ?? scopePort();
let failed = 0;
const check = (name: string, ok: boolean, got: unknown) => {
  failed += ok ? 0 : 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}: ${typeof got === 'string' ? got : JSON.stringify(got)}`);
};
const get = useDev.getState;
async function until(ok: () => boolean, ms: number) {
  for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (ok()) return true;
  return ok();
}

// A serial port over the tty: raw mode, blocking reads on libuv's pool (a tty has no end, so stop by flag).
function ttyPort(path: string) {
  let fd = -1, open = false;
  const port = {
    getInfo: () => ({ usbVendorId: 0x1209, usbProductId: 0x0002 }),
    readable: null as ReadableStream<Uint8Array> | null,
    writable: null as WritableStream<Uint8Array> | null,
    async open() {
      execFileSync('stty', ['-f', path, 'raw', '-echo']);
      fd = openSync(path, 'r+');
      open = true;
      port.readable = new ReadableStream<Uint8Array>({
        pull: (c) => new Promise<void>((resolve) => {
          const b = Buffer.alloc(4096);
          read(fd, b, 0, b.length, null, (e, n) => {
            try {
              if (!open || e) c.close();
              else if (n) { if (trace) console.log('<', JSON.stringify(b.subarray(0, Math.min(n, 80)).toString('latin1'))); c.enqueue(new Uint8Array(b.subarray(0, n))); }
            } catch { /* cancelled by the link's close */ }
            resolve();
          });
        }),
        cancel: () => { open = false; },
      });
      port.writable = new WritableStream<Uint8Array>({
        write: (chunk) => new Promise<void>((resolve, reject) => { if (trace) console.log('>', JSON.stringify(Buffer.from(chunk).toString('latin1'))); write(fd, chunk, (e) => (e ? reject(e) : resolve())); }),
      });
    },
    async close() { open = false; },
  };
  return port;
}

const port = ttyPort(dev);
Object.defineProperty(globalThis.navigator, 'serial', { configurable: true, value: { getPorts: async () => [port], requestPort: async () => port } });

console.log(`port ${dev}`);
await io.connect('usb');
check('connected', get().link === 'connected', `${get().link} ${get().error ?? ''}`);
check('identity', /^HDS25S$/.test(get().idn?.model ?? ''), get().idn);
check('board', get().model === 'HDS25S', get().model);
check('one session serves scope and meter', get().par, get().par);
check('features from SYST:CAP?', fwHas(get().idn?.fw, 'min') && fwHas(get().idn?.fw, 'desktop') && !fwHas(get().idn?.fw, 'v022'), 'min, desktop; not v022');
check('board tables', TIMEBASES[0] === 5e-9 && MEM_DEPTHS.length === 1 && VDIV_MV[0] === 10, { tb0: TIMEBASES[0], depths: MEM_DEPTHS, vdiv0: VDIV_MV[0] });
const startMode = get().mode;

if (get().mode !== 'scope') await io.setMode('scope');
const v0 = scopeData.version;
await until(() => scopeData.version > v0 + 3, 8000);
const f = scopeData.frames[0];
check('scope frames arrive', scopeData.version > v0 + 3, { frames: scopeData.version - v0, points: f?.volts?.length, stats: get().stats });
check('scope settings read back', TIMEBASES[get().scope.tb] > 0 && VDIV_MV.includes(get().scope.ch[0].vdivMv), { tb: TIMEBASES[get().scope.tb], ch1: get().scope.ch[0] });
check('scope status', ['AUTO', 'TD', 'WAIT', 'STOP'].includes(get().scopeStatus.stat), get().scopeStatus);
check('scope readouts (WAV:MEAS?)', scopeData.meas.some((m) => m !== null), scopeData.meas[0]);

// The Mode key (pressed over SCPI): the panel follows the scope's screen, and back to the scope
// A tap toggles scope and meter (a hold opens the generator).
const keyed: string[] = [];
await sleep(1500); // the panel's first poll has seen the screen as it was
for (let k = 0; k < 4 && keyed.at(-1) !== 'scope:SCOP'; k++) {
  await link.texts([':SYSTem:KEY MODE']);
  await until(() => false, 2500);
  keyed.push(`${get().mode}:${(await link.texts(['SYST:MODE?']))[0]}`);
}
const MODE_OF: Record<string, string> = { SCOP: 'scope', DMM: 'dmm', GEN: 'gen' };
check('follows the Mode key', keyed.length > 1 && keyed.every((x) => MODE_OF[x.split(':')[1]] === x.split(':')[0]), keyed.join(' '));

// ---- settings: store edit -> SCPI -> the scope's answer -> the panel's read-back
const ALL_Q = ['TIM:SCAL?', 'TIM:OFFS?', 'CHAN1:SCAL?', 'CHAN1:OFFS?', 'CHAN1:COUP?', 'CHAN1:PROB?', 'CHAN2:DISP?', 'TRIG:EDGE:SOUR?',
  'TRIG:EDGE:SLOP?', 'TRIG:EDGE:LEV?', 'TRIG:POS?', 'TRIG:SWE?', 'ACQ:ROLL?', 'SOUR:FUNC?', 'SOUR:FREQ?', 'SOUR:VOLT?',
  'SOUR:PULS:DCYC?', 'OUTP?', 'FUNC?', 'AUTO?', 'SYST:DMM:HOLD?', 'SYST:DMM:REL?'];
const near = (a: string, b: number) => Math.abs(Number(a) - b) <= Math.abs(b) * 1e-3 + 1e-9;
const before = await link.texts(ALL_Q);
const was = { scope: structuredClone(get().scope), gen: { ...get().gen }, dmm: { ...get().dmm } };
type Sc = State['scope'];
const ch1 = (p: Partial<Sc['ch'][0]>): Partial<Sc> => ({ ch: [{ ...get().scope.ch[0], ...p }, get().scope.ch[1]] });
const trig = (p: Partial<Sc['trig']>): Partial<Sc> => ({ trig: { ...get().scope.trig, ...p } });
// The meter chip settles a range change in about 1.5 s, passing through auto on the way: ask until it agrees, up to 4 s.
async function step(name: string, apply: () => unknown, q: string[], ok: (r: string[]) => boolean, kept?: () => boolean) {
  await apply();
  await sleep(700);
  let r = await link.texts(q);
  for (const end = Date.now() + 3300; !ok(r) && Date.now() < end; r = await link.texts(q)) await sleep(250);
  check(`set ${name}`, ok(r), r.join(' '));
  if (kept) { await sleep(1500); check(`  the panel keeps ${name}`, kept(), 'store after its read-back'); }
}
const sc = (p: Partial<Sc>) => get().patch('scope', p);
const tbAt = (t: number) => TIMEBASES.findIndex((x) => Math.abs(x - t) < t * 1e-6);
await step('timebase 1 us/div', () => sc({ tb: tbAt(1e-6) }), ['TIM:SCAL?'], ([a]) => near(a, 1e-6), () => TIMEBASES[get().scope.tb] === 1e-6);
await step('horizontal offset 2 us', () => sc({ hoff: 2e-6 }), ['TIM:OFFS?'], ([a]) => near(a, 2e-6), () => Math.abs(get().scope.hoff - 2e-6) < 1e-9);
await step('CH1 500 mV/div (relay)', () => sc(ch1({ vdivMv: 500 })), ['CHAN1:SCAL?'], ([a]) => near(a, 0.5), () => get().scope.ch[0].vdivMv === 500);
await step('CH1 offset 1 div', () => sc(ch1({ offsetDiv: 1 })), ['CHAN1:OFFS?'], ([a]) => near(a, 0.5), () => get().scope.ch[0].offsetDiv === 1);
await step('CH1 AC coupling', () => sc(ch1({ coup: 'AC' })), ['CHAN1:COUP?'], ([a]) => a === 'AC', () => get().scope.ch[0].coup === 'AC');
await step('CH1 probe 10x', () => sc(ch1({ probe: 10 })), ['CHAN1:PROB?', 'CHAN1:SCAL?'], ([p, v]) => near(p, 10) && near(v, 5),
  () => get().scope.ch[0].probe === 10 && get().scope.ch[0].vdivMv === 500); // V/div before the probe factor
await step('CH2 on', () => sc({ ch: [get().scope.ch[0], { ...get().scope.ch[1], on: true }] }), ['CHAN2:DISP?'], ([a]) => a === '1', () => get().scope.ch[1].on);
await step('trigger level 1 V', () => sc(trig({ level: 1 })), ['TRIG:EDGE:LEV?'], ([a]) => near(a, 1), () => Math.abs(get().scope.trig.level - 1) < 0.05);
await step('trigger slope falling', () => sc(trig({ slope: 'NEG' })), ['TRIG:EDGE:SLOP?'], ([a]) => a === 'NEG', () => get().scope.trig.slope === 'NEG');
await step('trigger source CH2', () => sc(trig({ src: 2 })), ['TRIG:EDGE:SOUR?'], ([a]) => a === 'CHAN2', () => get().scope.trig.src === 2);
await step('trigger position 30 %', () => sc(trig({ pos: 30 })), ['TRIG:POS?'], ([a]) => near(a, 30), () => get().scope.trig.pos === 30);
await step('sweep Normal', () => sc({ sweep: 'NORM' }), ['TRIG:SWE?'], ([a]) => a === 'NORM', () => get().scope.sweep === 'NORM');
await step('Stop', () => io.scopeStop(), ['TRIG:STAT?'], ([a]) => a === 'STOP');
await step('Run', () => io.scopeRun(), ['TRIG:STAT?'], ([a]) => a !== 'STOP');
await step('Single', () => io.scopeSingle(), ['TRIG:SWE?'], ([a]) => a === 'SING');
await step('Run after Single', () => io.scopeRun(), ['TRIG:SWE?', 'TRIG:STAT?'], ([w, t]) => w === 'NORM' && t !== 'STOP');
await step('Roll at 200 ms/div', () => sc({ tb: tbAt(0.2), roll: true }), ['ACQ:ROLL?'], ([a]) => a === '1', () => get().scope.roll);
sc({ ...was.scope, ch: [{ ...was.scope.ch[0] }, { ...was.scope.ch[1] }], trig: { ...was.scope.trig } });
await sleep(1500);
await io.scopeRun();

await io.setMode('gen');
await sleep(500);
const gen = (p: Partial<State['gen']>) => get().patch('gen', p);
await step('generator sine', () => gen({ shape: 'SIN' }), ['SOUR:FUNC?'], ([a]) => /^SIN/.test(a), () => get().gen.shape === 'SIN');
await step('generator 100 kHz', () => gen({ freq: 1e5 }), ['SOUR:FREQ?'], ([a]) => near(a, 1e5), () => get().gen.freq === 1e5);
await step('generator 0.5 Vpp', () => gen({ amp: 0.5 }), ['SOUR:VOLT?'], ([a]) => near(a, 0.5), () => get().gen.amp === 0.5);
await step('generator pulse 30 %', () => gen({ shape: 'PULS', duty: 30 }), ['SOUR:FUNC?', 'SOUR:PULS:DCYC?'], ([f, d]) => /^PULS/.test(f) && near(d, 30),
  () => get().gen.shape === 'PULS' && get().gen.duty === 30);
await step('generator output off', () => gen({ out: false }), ['OUTP?'], ([a]) => a === '0', () => !get().gen.out);
gen(was.gen);
await sleep(1500);

await io.setMode('dmm');
await sleep(500);
const dmm = (p: Partial<State['dmm']>) => get().patch('dmm', p);
await step('meter AC volts', () => io.setDmmFunc('VAC'), ['FUNC?'], ([a]) => /VOLT[: ]AC/.test(a), () => get().dmm.func === 'VAC');
await step('meter resistance', () => io.setDmmFunc('RES'), ['FUNC?'], ([a]) => /RES/.test(a), () => get().dmm.func === 'RES');
await step('meter DC volts', () => io.setDmmFunc('VDC'), ['FUNC?'], ([a]) => /"VOLT"|VOLT:DC/.test(a), () => get().dmm.func === 'VDC');
await step('meter manual range', () => dmm({ auto: false, range: 1 }), ['AUTO?'], ([a]) => a === '0', () => !get().dmm.auto);
await step('meter hold', () => dmm({ hold: true }), ['SYST:DMM:HOLD?'], ([a]) => a === '1', () => get().dmm.hold);
await step('meter relative', () => dmm({ hold: false, rel: true }), ['SYST:DMM:REL?'], ([a]) => a === '1', () => get().dmm.rel);
if (was.dmm.func !== get().dmm.func) io.setDmmFunc(was.dmm.func);
dmm({ auto: was.dmm.auto, range: was.dmm.range, hold: was.dmm.hold, rel: was.dmm.rel });
await sleep(1500);
await io.setMode('scope');
await sleep(1000);
const after = await link.texts(ALL_Q);
const diff = ALL_Q.filter((_, i) => before[i] !== after[i] && before[i] !== 'NAN' && !(near(before[i], Number(after[i])) && near(after[i], Number(before[i]))));
check('everything put back', diff.length === 0, diff.length ? diff.map((q) => `${q} ${before[ALL_Q.indexOf(q)]} -> ${after[ALL_Q.indexOf(q)]}`).join('; ') : 'all 22 as before');

// BODE=1: a short sweep (1-100 kHz, 5 a decade) for its mechanics: gain needs CH2 on the circuit's output, the loopback
// gives CH1 only. It must finish, leave no error and put every setting back.
if (process.env.BODE) {
  const q0 = await link.texts(ALL_Q);
  get().patch('bode', { start: 1000, stop: 100_000, custom: false, ppd: 5 });
  const t0 = Date.now();
  await io.setMode('bode');
  await io.bodeSweep();
  const b = get().bode;
  check('Bode sweep finishes', !b.running && b.points.length > 0, `${b.points.length} points in ${((Date.now() - t0) / 1000).toFixed(0)} s, ${b.points.map((x) => `${x.f}:${x.db.toFixed(1)}dB`).join(' ')}`);
  await io.setMode('scope');
  await sleep(1500);
  const q1 = await link.texts(ALL_Q);
  const moved = ALL_Q.filter((_, i) => q0[i] !== q1[i] && q0[i] !== 'NAN' && !(near(q0[i], Number(q1[i])) && near(q1[i], Number(q0[i]))));
  check('Bode puts settings back', !moved.length, moved.map((q) => `${q} ${q0[ALL_Q.indexOf(q)]} -> ${q1[ALL_Q.indexOf(q)]}`).join('; ') || 'all as before');
  check('Bode leaves no panel error', !get().error, get().error ?? 'none');
}

// Files: the Save key's screenshots over MMEM (none stored: the listing alone)
check('Files offered (SYST:CAP? FILES)', fwHas(get().idn?.fw, 'files'), get().idn?.fw);
await io.openFiles();
const listed = await io.listFolder('SCREENSHOTS').catch((e) => ({ files: [], skipped: -1, e: String(e) }));
check('screenshots listed', listed.skipped === 0, listed.files.map((x) => `${x.name} ${x.bytes}`).join(', ') || 'none stored');
if (listed.files.length) {
  const f0 = listed.files[0], got = await readFile('SCREENSHOTS', f0);
  const head = new Uint8Array(await got.blob.slice(0, 4).arrayBuffer());
  check('a screenshot read', got.blob.size === f0.bytes && head[1] === 0x50 && head[2] === 0x4e, `${got.name} ${got.blob.size} bytes`);
}
await io.closeFiles();

const shot = await io.screenshot();
check('screenshot', (shot?.size ?? 0) > 10_000, `${shot?.size} bytes ${shot?.type}`);

await io.setMode('dmm');
await until(() => (get().reading?.seq ?? 0) > 0 && !get().reading?.blank, 10000);
check('meter reading', (get().reading?.seq ?? 0) > 0 && !get().reading?.blank, { reading: get().reading, func: get().dmm.func, ranges: get().ranges });
await io.setMode('gen');
await sleep(500);
check('generator read', get().gen.freq > 0, get().gen);
await io.setMode(startMode === 'dmm' ? 'dmm' : 'scope');
await sleep(300);
const errs = await link.texts(['SYST:ERR?']);
check('no error left', errs[0].startsWith('0,'), errs[0]);
check('no panel error', !get().error, get().error ?? 'none');
await io.disconnect();
console.log(failed ? `${failed} check(s) failed` : 'all checks passed');
process.exit(failed ? 1 : 0);
