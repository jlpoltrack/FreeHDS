// FreeHDS: a fake HDS25S that knows only the commands the real one answers (Hardware-FreeHDS tools/panel_cmd_probe.py,
// docs/scpi.md). Connect, the scope, meter and generator views: the panel must send nothing it would refuse (-113).
// Run: `npm run check`.
import assert from 'node:assert/strict';
import { sleep, unB64 } from '../src/link.ts';
import * as io from '../src/io/index.ts';
import { useDev } from '../src/store.ts';
import { MEM_DEPTHS, TIMEBASES, fwHas } from '../src/device.ts';
import { enc, fakePort, fakeSerial } from './fake-device.mts';
import { scopeData } from '../src/io/scope.ts';

const ANSWERS: Record<string, string> = {
  '*IDN?': 'FreeHDS,HDS25S,0123456789ABCDEF31323334,0.12',
  'SYST:CAP?': 'MODEL=HDS25S,FW=0.12,CHAN=2,REC=8000,INTL=AUTO,PAR=0,UPL=0,INST=0,DATA=WAVE;ENV;VIEW;MEAS;DEC;CONT;MENU;FILES;CLOCK;VWARN;RSSI;REF,CAL=ZERO',
  'SYST:MODE?': 'SCOP', 'SYST:REM?': '0', 'SYST:PAR?': '0', 'SYST:ERR?': '0,"No error"', '*OPC?': '1',
  'ACQ:SRAT?': '1.25e8', 'ACQ:MDEP?': '8000', 'ACQ:ROLL?': '0', 'TIM:SCAL?': '1e-7', 'TIM:OFFS?': '0',
  'TRIG:STAT?': 'TD', 'TRIG:SWE?': 'AUTO', 'TRIG:POS?': '50', 'TRIG:EDGE:SOUR?': 'CHAN1', 'TRIG:EDGE:SLOP?': 'POS',
  'TRIG:EDGE:LEV?': '0.2', 'TRIG:EDGE:NREJ?': '0', 'CHAN1:FCNT?': '2e6', 'CHAN2:FCNT?': 'NAN', 'MEAS:FCNT:QUAL?': 'CLEAN,1',
  'CHAN1:DISP?': '1', 'CHAN1:SCAL?': '0.2', 'CHAN1:OFFS?': '0', 'CHAN1:COUP?': 'DC', 'CHAN1:PROB?': '1',
  'CHAN2:DISP?': '0', 'CHAN2:SCAL?': '1', 'CHAN2:OFFS?': '0', 'CHAN2:COUP?': 'DC', 'CHAN2:PROB?': '1',
  'WAV:PRE?': '0,0,8000,1,8e-9,-3.2e-5,0,0.0075,0,128', 'WAV:SEQ?': '1', 'WAV:FRAM?': 'NAN', 'WAV:DATA?': 'NAN',
  'WAV:MEAS? SCR': '2e6,1.04,0.48,5e-7,0.01,-0.51,0.53,0.48,50.4,2,NAN,NAN,0.94,0.47,-0.47,0,EDGE',
  'DEC:STAT?': '0', 'DEC:RES?': 'NONE,OFF,0,0,0,0,0,0,0,0',
  'SOUR:FUNC?': 'SQU', 'SOUR:FREQ?': '2e6', 'SOUR:PULS:DCYC?': '50', 'SOUR:VOLT?': '1', 'OUTP?': '1', 'OUTP:STAR?': 'OFF',
  'FUNC?': '"VOLT"', 'SYST:DMM:RANG:LIST?': '5,0.2,2,20,200,1000', 'AUTO?': '1', 'SYST:DMM:HOLD?': '0',
  'SYST:DMM:CONT? WARNING': '1,"On"', 'SYST:DMM:CONT? WARNDC': '60', 'SYST:DMM:CONT? WARNAC': '30',
  'SYST:DMM:REL?': '0', 'SYST:DMM:HOLD:MODE?': 'MAN', 'SYST:DMM:RES?': '0,0.0001,0,NAN,0,1,1,0,0,7,1000', 'MEAS?': '0.0001', 'READ?': '0.0001',
};
// Settings the panel may write here (headers without their value).
const SETS = /^(\*CLS|SYST:MODE|FUNC2|WAV:(SOUR|STAR|STOP|POIN|POIN:MODE|SNAP)|TRIG:EDGE:(LEV|SLOP|SOUR)|CHAN[12]:(DISP|SCAL|OFFS|PROB|COUP)|TIM:(SCAL|OFFS)|SOUR:|OUTP|RUN|STOP|SING)\b/;

// WAV:VIEW?: the screen's 300 columns of CH1 as (min, max) pairs in WAV:FRAM?'s block, a square of +-0.5 V.
function viewBlock() {
  const head = enc.encode('1,1\nCHAN1,0,1,300,1,4e-9,-6e-7,0,0.0075,0,128\n');
  const pairs = new Uint8Array(600).map((_, i) => 128 + ((i >> 1) % 125 < 62 ? 71 : -71));
  const payload = new Uint8Array([...head, ...pairs]);
  return Uint8Array.from([...enc.encode(`#9${String(payload.length).padStart(9, '0')}`), ...payload, 10]);
}

// The BLE bridge's binary replies: "B64 <base64>" of the bytes USB sends, a block unwrapped as usual
const b64 = (b: Uint8Array) => btoa(String.fromCharCode(...b));
assert.deepEqual(unB64(b64(enc.encode('#15hello\n'))), { bin: enc.encode('hello') }, 'a block over BLE');
assert.deepEqual(unB64(b64(Uint8Array.from([0x89, 0x50, 0x4e, 0x47]))), { bin: Uint8Array.from([0x89, 0x50, 0x4e, 0x47]) }, 'a raw reply over BLE');

// The scope's references R1-R4 (docs/scpi.md "Reference waveforms"): R1 holds CH1 at 0.2 V/div, +1 div, shown, Fixed.
const ref = { sig: 3, held: 1, shown: 1, follow: 0 };
const refBlock = () => Uint8Array.from([...enc.encode('#3600'), ...new Uint8Array(600).map((_, i) => (i & 1 ? 25 - 40 : 25 + 40) & 0xff), 10]);
function refAnswer(c: string): string | Uint8Array | null | undefined {
  if (c === 'REF:STAT?') return `${ref.sig},${ref.held},${ref.shown},${ref.follow}`;
  const m = /^REF([1-4]):(SET\?|DATA\?|SAVE CHAN([12])|DISP (ON|OFF)|FOLL (ON|OFF)|CLE)$/.exec(c);
  if (!m) return undefined;
  const bit = 1 << (Number(m[1]) - 1), held = (ref.held & bit) !== 0;
  if (m[2] === 'SET?') return held ? 'CHAN1,2.000e-01,1.000e-07,1.000e+00,0.000e+00' : 'NONE';
  if (m[2] === 'DATA?') return held ? refBlock() : 'NAN';
  if (m[3]) { ref.held |= bit; ref.shown |= bit; ref.sig++; }
  else if (m[4]) ref.shown = m[4] === 'ON' ? ref.shown | bit : ref.shown & ~bit;
  else if (m[5]) ref.follow = m[5] === 'ON' ? ref.follow | bit : ref.follow & ~bit;
  else { ref.held &= ~bit; ref.shown &= ~bit; ref.sig++; }
  return null;
}

const refused: string[] = [];
let screen = 'SCOP'; // SYST:MODE?: the panel's own SYST:MODE, or the Mode key (set below)
const dev = fakePort((c) => {
  if (c === 'WAV:VIEW?') return viewBlock();
  if (c === 'SYST:MODE?') return screen;
  if (c === 'MMEM:CAT? "SCREENSHOTS",0') return '1,1,"SHOT0007.PNG",4';
  if (c === 'MMEM:DATA? "SCREENSHOTS/SHOT0007.PNG"') return Uint8Array.from([...enc.encode('#14'), 0x89, 0x50, 0x4e, 0x47, 10]);
  if (c.startsWith('SYST:MODE ')) { screen = c.slice(10, 14); return null; }
  if (c in ANSWERS) return ANSWERS[c];
  const r = refAnswer(c);
  if (r !== undefined) return r;
  if (c.startsWith('SYST:CLOC:SYNC? ')) return c.slice(16);
  if (!c.includes('?') && SETS.test(c)) return null;
  refused.push(c);
  return c.includes('?') ? 'NAN' : null;
});
(dev.port as unknown as { getInfo: () => SerialPortInfo }).getInfo = () => ({ usbVendorId: 0x1209, usbProductId: 0x0002 });
fakeSerial(dev.port);

await io.connect('usb');
const s = useDev.getState;
assert.equal(s().link, 'connected', `connected (${s().error})`);
assert.equal(s().model, 'HDS25S');
const sync = dev.written.find((c) => c.startsWith('SYST:CLOC:SYNC? '))?.slice(16).split(',').map(Number) ?? [];
assert.ok(sync.length === 3 && sync[0] === sync[2] && Math.abs(sync[0] - Date.now() / 1000) < 5 &&
  sync[1] === -new Date().getTimezoneOffset(), 'the clock set at connect (SYST:CAP? lists CLOCK)');
assert.ok(s().par, 'one session for scope and meter');
assert.ok(fwHas(s().idn?.fw, 'desktop') && !fwHas(s().idn?.fw, 'qualTrig') && fwHas(s().idn?.fw, 'files'), 'features from SYST:CAP?');
assert.deepEqual([TIMEBASES[0], TIMEBASES.at(-1), TIMEBASES.length, MEM_DEPTHS], [5e-9, 10, 29, [8000]], 'board tables');
await sleep(1500);
const f = scopeData.frames[0];
assert.ok(f?.lo && f.volts.length === 300 && f.win?.len === 250, 'the live view from WAV:VIEW?');
assert.ok(Math.abs(Math.max(...f.hi!) - 0.5325) < 0.01, 'its volts');
assert.ok(!dev.written.includes('WAV:FRAM?') && !dev.written.includes('WAV:MEAS? SCR'), 'no record read while running');
{
  const r1 = scopeData.refs.slots[0];
  assert.ok(r1?.pts?.length === 600 && r1.ch === 0 && r1.vdiv === 0.2 && r1.posDiv === 1, 'R1 read from the scope (SYST:CAP? REF)');
  assert.ok(r1.pts[0] === 65 && r1.pts[1] === -15, 'its (max, min) counts, signed');
  assert.deepEqual([scopeData.refs.slots[1], scopeData.refs.shown], [null, 1], 'R2 empty');
  assert.equal(await io.saveRef(1, 0), null, 'R2 saved from CH1 on the scope');
  await sleep(1500);
  assert.ok(scopeData.refs.slots[1]?.pts && scopeData.refs.shown === 3, 'R2 read back after its save');
  const reads = dev.written.filter((c) => /^REF\d:DATA\?$/.test(c)).length;
  assert.equal(await io.followRef(1, true), null, 'R2 Follow');
  await sleep(1500);
  assert.ok(scopeData.refs.follow === 2 && dev.written.filter((c) => /^REF\d:DATA\?$/.test(c)).length === reads, 'Follow: no points read again');
  assert.equal(await io.clearRef(0), null, 'R1 cleared on the scope');
  await sleep(1500);
  assert.deepEqual([scopeData.refs.slots[0], scopeData.refs.held], [null, 2], 'R1 gone from the panel');
}
useDev.getState().set({ liveRecord: true }); // full resolution: the record again
const at = dev.written.length;
await sleep(1000);
assert.ok(dev.written.slice(at).some((c) => c === 'WAV:FRAM?' || c === 'WAV:DATA?'), 'Record mode reads the record');
useDev.getState().set({ liveRecord: false });
screen = 'DMM'; // the Mode key: the panel follows within a poll
await sleep(1500);
assert.equal(s().mode, 'dmm', 'follows the scope\'s Mode key to the meter');
screen = 'SCOP';
await sleep(1500);
assert.equal(s().mode, 'scope', 'and back');
await io.setMode('dmm');
await sleep(2000);
assert.deepEqual(s().voltWarn, { on: true, dc: 60, ac: 30 }, 'the meter warning follows the scope\'s settings (SYST:CAP? VWARN)');
await io.setMode('gen');
await sleep(500);
await io.setMode('scope');
await sleep(1000);
await io.openFiles();
const listed = await io.listFolder('SCREENSHOTS');
assert.deepEqual(listed.files, [{ name: 'SHOT0007.PNG', bytes: 4 }], 'the Save key\'s screenshots listed');
await io.closeFiles();
await io.deviceInfo();
await io.disconnect();
assert.deepEqual([...new Set(refused)], [], 'nothing the HDS25S would refuse');
console.log(`check-openhds: ${dev.written.length} lines, none refused`);
process.exit(0);
