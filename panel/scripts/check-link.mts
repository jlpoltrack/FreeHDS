// Self-check for src/link.ts (framing, pipelining, late replies, identify), the Bode sweep and the
// firmware dialog, against a fake one-command-at-a-time device. Run: `npm run check`.
import assert from 'node:assert/strict';
import { blockedHeader, isOpenHds, Link, OPEN_FW, sleep } from '../src/link.ts';
import { ctl, link } from '../src/io/core.ts';
import { answerFw, closeFiles, connect, consoleSend, disconnect, openFiles, setMode, startDmmLog } from '../src/io/index.ts'; // also: the store → SCPI subscription
import { bodeStop, bodeSweep } from '../src/io/bode.ts';
import { useDev } from '../src/store.ts';
import { ACQ_SETT_FIELDS, ACQ_STAT_FIELDS, type Answer, check, distinct, enc, fakePort, fakeSerial, fileDevice, grouped, IDN, passed, tableDevice, until } from './fake-device.mts';
import { filesIdle, listFolder, readFile } from '../src/io/files.ts';

// --- framing: a binary block is cut by its length, not by the 0x0a bytes inside it --------
{
  const l = new Link();
  const got: unknown[] = [];
  for (const part of ['a\r\n#', '2', '05', [1, 10], [35, 10, 2], '\n', 'next\n']) {
    l.push(typeof part === 'string' ? enc.encode(part) : Uint8Array.from(part));
    for (let r = l.take(); r; r = l.take()) got.push(r.text ?? [...r.bin!]);
  }
  assert.deepEqual(got, ['a', [1, 10, 35, 10, 2], 'next']);
  check();
}

// --- a '#' that starts no valid block (sample bytes after a resync cleared the buffer mid-transfer, or the rest
// of a previous session's block) is read as text: no NaN position, and the replies after it still come through.
// Bench-free repro of a frozen tab: with head at NaN every take() answered '' at once and sync never yielded.
{
  for (const junk of [[0x23, 0x33, 200, 17, 99, 5, 10], [0x23, 0x20, 1, 10], [0x0a, 0x23, 0x30, 10]]) {
    const l = new Link();
    l.push(Uint8Array.from(junk));
    l.push(enc.encode(`${IDN}\n`));
    const got: string[] = [];
    for (let r = l.take(), n = 0; r && n < 20; r = l.take(), n++) got.push(r.text ?? '<bin>');
    assert.equal(got.at(-1), IDN, `a reply after junk ${junk} still arrives: ${JSON.stringify(got)}`);
  }
  check(3);
}

// Slow on purpose (a resync gives up only after ~4 s of silence): started here, awaited at the end of the file.
// A resync that gave up must not leave the stalled batch's late replies (and its own *IDN? answers) for the next
// queries: the next batch resyncs first.
// SLOW? is answered `after` ms late, and so is everything behind it (the fake answers in order); A? still reads 'a'.
async function lateSlow(after: number, what: string) {
  const dev = fakePort((c) => (c === 'SLOW?' ? { after, reply: 'slow' } : c === '*IDN?' ? IDN : c === 'A?' ? 'a' : null));
  const l = new Link();
  await l.open(dev.port);
  await assert.rejects(l.run(['SLOW?'], 300), /timeout/);
  assert.equal(await l.q('A?'), 'a', what);
  check();
  await l.close();
}
const lateAfterResync = lateSlow(5000, 'a late reply after a failed resync answered the next query'); // 5 s: its resync fails too
// Wireless only (Bluetooth here): a link with no answer through 4 resyncs in a row is closed, so the panel reconnects.
const deadLink = (async () => {
  const dev = fakePort(() => null);
  const l = new Link();
  let closes = 0;
  l.openTransport({ kind: 'ble', readable: dev.port.readable!, writable: dev.port.writable!, close: () => {} });
  l.onClose = () => closes++;
  for (let i = 0; i < 5 && !l.closed; i++) await assert.rejects(l.run(['A?'], 300));
  assert.deepEqual([l.closed, closes], [true, 1], 'a dead wireless link is closed after 4 failed resyncs');
  check();
})();

// --- run: one reply per query, none for set-commands -------------------------------------
{
  const dev = fakePort((c) => ({ 'A?': 'a', 'B?': 'b' })[c] ?? null);
  const l = new Link();
  await l.open(dev.port);
  assert.deepEqual((await l.run(['X 1', 'A?', 'Y 2', 'B?'])).map((r) => r.text), ['a', 'b']);
  check();

  // tx holds the chain: a run queued meanwhile goes after both of the tx's batches.
  const t = l.tx(async (run) => { await run(['A?']); await sleep(50); await run(['B?']); });
  const r = l.run(['A?']);
  await Promise.all([t, r]);
  assert.deepEqual(dev.written.slice(-3), ['A?', 'B?', 'A?']);
  check();
  await l.close();

  // A batch queued for one connection never runs on the next: a reconnect inside a long transaction.
  const next = fakePort((c) => (c === 'A?' ? 'a' : null));
  const l2 = new Link();
  await l2.open(fakePort(() => null).port);
  const hold = l2.tx(async () => { await sleep(50); });
  const stale = l2.run(['A?']).then(() => 'ran', (e: Error) => e.message);
  await sleep(10); // the long transaction is running
  await l2.close();
  await l2.open(next.port);
  await hold;
  assert.equal(await stale, 'not connected');
  assert.deepEqual(next.written, [], "an earlier connection's batch reached the new one");
  check(2);
  await l2.close();
}

// --- queries go out without waiting for each reply, but never more than the parser's 4 lines past the
// last answer: behind a blocking query (a ZT706S generator setting, FRAM? waiting for a record) a line
// left half-received for 3 s resets the firmware parser (-102)
{
  const dev = fakePort((c) => (c === 'SLOW?' ? { after: 200, reply: 'slow' } : c.includes('?') ? c.slice(0, -1).toLowerCase() : null));
  const l = new Link();
  await l.open(dev.port);
  const lines = ['SLOW?', 'A?', 'X 1', 'B?', 'C?', 'Y 2', 'D?', 'E?', 'F?', 'G?'];
  assert.deepEqual((await l.run(lines)).map((r) => r.text), ['slow', 'a', 'b', 'c', 'd', 'e', 'f', 'g']);
  assert.ok(dev.seen.ahead >= 3, `queries pipelined: at most ${dev.seen.ahead} line(s) ahead of an answer`);
  assert.ok(dev.seen.ahead <= 4, `${dev.seen.ahead} lines ahead of the last answer: more than the parser holds`);
  check(3);
  await l.close();
}

// identify's mark (Link.sync) changes every try: compared as `*ESE n`
const unmark = (w: string[]) => w.map((c) => c.replace(/^\*ESE \d+$/, '*ESE n'));

// --- a reply that lands after its timeout must not answer the next query -----------------
await lateSlow(1000, 'late "slow" reply shifted the next answer');

// --- a wireless stall in the resync: the first *IDN? is answered after the next one was sent. Its late answer
// must not be taken for the second one's, or every later query reads its predecessor's answer for good. ---
{
  let idn = 0;
  const dev = fakePort((c) => (c === '*IDN?' ? (idn++ === 0 ? { after: 1500, reply: IDN } : IDN) : c === 'A?' ? 'a' : c === 'B?' ? 'b' : null));
  const l = new Link();
  await l.open(dev.port);
  await assert.rejects(l.run(['SLOW?'], 300), /timeout/);
  assert.deepEqual([await l.q('A?'), await l.q('B?'), idn], ['a', 'b', 2], 'replies in step after a stalled resync');
  check();
  await l.close();
}

// --- identify skips a stale reply from a previous session ---------------------------------
{
  const dev = fakePort((c) => (c === '*IDN?' ? enc.encode(`1.234\n${IDN}\n`) : null));
  const l = new Link();
  await l.open(dev.port);
  assert.equal(await l.identify(), IDN);
  check();
  await l.close();
}

// --- the HDS25S firmware under all its names: units in the field still answer with the old ones ---
{
  const names = ['FreeHDS', 'OpenHDS', 'OpenScopemeter'];
  for (const n of names) {
    assert.ok(OPEN_FW.test(`${n},HDS25S,SER,0.15.0`) && isOpenHds(`${n},HDS25S,SER,loader V17 slot A`), n);
  }
  assert.ok(OPEN_FW.test('OpenOSC,DS1052,1,0.30') && !isOpenHds('OpenOSC,DS1052,1,0.30') && !OPEN_FW.test('OWON,HDS25S,1,V8.8.0'));
  check(names.length + 1);
}

// --- firmware guard: no spelling the firmware parser accepts reaches MMEM:UPLoad or SYSTem:RECovery ---
{
  const blocked = ['SYST:REC', ':syst:recovery', 'SYST:RECO', 'SYST:REC:INST "FW.OSC"', 'SYST:REC:INST?', 'MMEM:UPL:END?',
    'mmemory:upload:data "FW.OSC",0,#11A', 'SYST:MODE?;REC', 'MMEM:CAT? "LOGS";UPL:END?', '*IDN?;:SYST:REC', '  SYST:REC', 'SYST:REC\r', 'SYST:\rREC', 'SY\rST:REC:INST?'];
  const allowed = ['SYST:REM?', 'SYST:RECX', 'MMEM:CAT? "REC"', 'SYST:MODE?;:REC', '*IDN?', 'WAV:FRAM?', 'SYST:ERR?', 'MMEM:DATA? "LOGS/A.CSV"'];
  for (const l of blocked) assert.equal(blockedHeader(l), true, `not blocked: ${l}`);
  for (const l of allowed) assert.equal(blockedHeader(l), false, `blocked: ${l}`);
  check(blocked.length + allowed.length);

  const dev = fakePort((c) => (c.includes('?') ? '0' : null));
  const l = new Link();
  await l.open(dev.port);
  await assert.rejects(l.run(['*CLS', 'SYST:REC', 'SYST:ERR?']), /blocked/);
  await sleep(20);
  assert.deepEqual(dev.written, [], 'a refused batch writes nothing, not even a resync');
  assert.equal(await l.q('SYST:ERR?'), '0', 'the link still works after a refusal');
  check(3);
  await l.close();
}

// --- any byte pipe (Wi-Fi, Bluetooth), not only a serial port: same framing, same chain ----------------
{
  const dev = fakePort((c) => (c === '*IDN?' ? IDN : c === 'A?' ? 'a' : null)); // SLOW? never answers
  const l = new Link();
  l.openTransport({ kind: 'wifi', readable: dev.port.readable!, writable: dev.port.writable!, close: () => {} });
  assert.deepEqual([l.kind, l.port, l.opens], ['wifi', null, 1], 'a transport is a connection of its own kind');
  assert.equal(await l.q('A?'), 'a');
  check(2);

  await l.close();
}

// --- a reply still arriving does not time out; a silent one times out on time -----------------------
{
  let out!: ReadableStreamDefaultController<Uint8Array>;
  const trickle = async (bytes: Uint8Array, piece: number, gap: number) => {
    for (let i = 0; i < bytes.length; i += piece) { await sleep(gap); out.enqueue(bytes.slice(i, i + piece)); }
  };
  const block = enc.encode('#3200' + 'x'.repeat(200) + '\n');
  const l = new Link();
  l.openTransport({
    kind: 'ble',
    readable: new ReadableStream({ start(c) { out = c; } }),
    writable: new WritableStream({
      write(b) {
        const cmd = new TextDecoder().decode(b).trim();
        if (cmd === 'BIG?') void trickle(block, 20, 40);
        // the resync after NONE? is quick: *IDN?, then its mark (*ESE n, *ESE? in one write)
        const mark = /^\*ESE (\d+)$/m.exec(cmd)?.[1];
        if (cmd === '*IDN?') out.enqueue(enc.encode(`${IDN}\n`));
        if (mark) out.enqueue(enc.encode(`${mark}\n`));
      },
    }),
    close: () => {},
  });
  const t0 = performance.now();
  const [big] = await l.run(['BIG?'], 100); // 11 pieces 40 ms apart: ~440 ms, over 4× the timeout
  assert.ok(performance.now() - t0 > 300 && big.bin?.length === 200, 'a reply that keeps arriving completes');
  const t1 = performance.now();
  await assert.rejects(l.tx((run) => run(['NONE?'], 100)), /timeout/);
  const waited = performance.now() - t1;
  assert.ok(waited > 90 && waited < 400, `a silent reply times out on time (${Math.round(waited)} ms incl. resync)`);
  check(2);
  l.onClose = null;
  await l.close();
}

// --- Bode sweep: whole records from a fresh acquisition, slow records waited for, generator stop ---
// The generator plays 0.1 % above the request; CH2 = CH1 at −6 dB, −45°. Each CH1 WAV:PRE? is a newer
// record (the firmware's repeated PRE?), CH2's reads the same one. `nanAt`: the first two PRE? after that
// frequency set answer NAN; `stuckAt`: all of them; `outOffAt`: that OUTP? query reads 0, `muteAt`: never answers; `pairMissAt`: that CH2 read is of the next record; `amp`: volts
// peak per channel; `saved`: the V/div CHAN1:SCAL? reports before the sweep.
function fakeBode() {
  const st = { mode: 'RUNT', shortSett: false, freq: 1000, tb: 1e-3, vd: [1, 1], amp: [1, 0.5], saved: '1', src: 1, poin: 0, seq: 0, nan: 0, nanAt: 0, stuckAt: 0, outOffAt: 0, muteAt: 0, outQ: 0, ch2Seq: 0, pairMissAt: 0, freqSets: 0, star: [] as string[] };
  const xinc = () => (20 * st.tb) / 65536;
  const cfg: Record<string, string> = {
    '*IDN?': 'OpenOSC,DS1052,T,0.21.14', '*OPC?': '1', 'SYST:ERR?': '0,"No error"', 'TIM:SCAL?': '0.001', 'TIM:OFFS?': '0',
    'TRIG:SWE?': 'AUTO', 'TRIG:STAT?': 'TD', 'TRIG:EDGE:SOUR?': 'CHAN1', 'CHAN1:DISP?': '1', 'CHAN2:DISP?': '0',
    'CHAN2:SCAL?': '2', 'CHAN1:OFFS?': '0', 'CHAN2:OFFS?': '0', 'CHAN1:PROB?': '1', 'CHAN2:PROB?': '1',
    'CHAN1:COUP?': 'DC', 'CHAN2:COUP?': 'DC', 'ACQ:ROLL?': '1', 'ACQ:MDEP?': '2.58048e+5',
    'TRIG:EDGE:SLOP?': 'POS', 'TRIG:EDGE:NREJ?': '1', 'TRIG:EDGE:LEV?': '1.44375e+0',
  };
  const data = () => {
    const f = st.freq * 1.001, ch = st.src, yinc = st.vd[ch - 1] / 25, amp = st.amp[ch - 1], ph = ch === 1 ? 0 : -Math.PI / 4;
    const stride = st.poin && 65536 > st.poin ? Math.ceil(65536 / st.poin) : 1; // WAV:POIN n: every stride-th sample (STR)
    const b = Uint8Array.from({ length: Math.ceil(65536 / stride) }, (_, k) => Math.max(0, Math.min(255, 128 + Math.round((amp * Math.cos(2 * Math.PI * f * k * stride * xinc() + ph)) / yinc))));
    const len = String(b.length);
    return Uint8Array.from([...enc.encode(`#${len.length}${len}`), ...b, 10]);
  };
  const setting: Record<string, (arg: string) => void> = {
    'SOUR:FREQ': (a) => { st.freq = +a; if (++st.freqSets === st.nanAt) st.nan = 2; },
    'TIM:SCAL': (a) => (st.tb = +a), 'CHAN1:SCAL': (a) => (st.vd[0] = +a), 'CHAN2:SCAL': (a) => (st.vd[1] = +a),
    'WAV:SOUR': (a) => (st.src = +a.slice(4)), 'WAV:STAR': (a) => st.star.push(a), 'WAV:POIN': (a) => (st.poin = +a),
  };
  const pre = () => {
    if (st.freqSets === st.stuckAt || st.nan-- > 0) return 'NAN';
    if (st.src === 1) st.seq++;
    return `0,0,65536,1,${xinc()},0,0,${st.vd[st.src - 1] / 25},0,128`;
  };
  const wave: Record<string, () => Answer> = {
    'CHAN1:SCAL?': () => st.saved, 'TRIG:MODE?': () => st.mode, 'WAV:PRE?': pre,
    'ACQ:STAT?': () => grouped(ACQ_STAT_FIELDS, ask), 'ACQ:SETT?': () => grouped(ACQ_SETT_FIELDS.slice(st.shortSett ? 1 : 0), ask), 'WAV:SEQ?': () => String(st.seq + (st.src === 2 && ++st.ch2Seq === st.pairMissAt ? 1 : 0)), 'WAV:DATA?': data, 'OUTP?': () => (++st.outQ === st.outOffAt ? '0' : st.outQ === st.muteAt ? null : '1'),
  };
  const ask = (q: string) => (q === 'CHAN1:SCAL?' ? st.saved : q === 'TRIG:MODE?' ? st.mode : cfg[q]);
  const dev = tableDevice(setting, wave, cfg);
  return { dev, st };
}
const near = (got: number, want: number, tol: number, what: string) => assert.ok(Math.abs(got - want) <= tol, `${what}: got ${got}, want ${want} ± ${tol}`);
async function runBode(setup: (st: ReturnType<typeof fakeBode>['st']) => void, storeTb = 15, fw = '0.21.14', kind: 'usb' | 'wifi' = 'usb') {
  const { dev, st } = fakeBode();
  setup(st);
  useDev.setState({ idn: { model: 'DS1052', serial: 'T', fw }, model: 'ZT703S', profile: 'DS1052', error: null });
  useDev.getState().patch('scope', { tb: storeTb });
  useDev.getState().patch('bode', { start: 1000, stop: 10_000, ppd: 2 }); // 1 k, 3.16 k, 10 k
  const ats: (number | null)[] = []; // every frequency the view was told is being measured
  const unsub = useDev.subscribe((s, prev) => void (s.bode.at !== prev.bode.at && ats.push(s.bode.at)));
  await link.open(dev.port);
  link.kind = kind;
  await bodeSweep();
  await link.close();
  unsub();
  return { sent: dev.written, st, ats, points: useDev.getState().bode.points, error: useDev.getState().error };
}
// Over Wi-Fi / Bluetooth a point reads 2048 evenly spaced samples a channel, and still fits the same tone.
{
  const r = await runBode(() => {}, 15, '0.21.14', 'wifi');
  assert.equal(r.points.length, 3, `Wi-Fi points: ${JSON.stringify(r.points)} ${r.error}`);
  for (const p of r.points) { near(p.db, -6.02, 0.1, 'Wi-Fi Bode gain'); near(p.ph, -45, 0.5, 'Wi-Fi Bode phase'); }
  const reads = r.sent.flatMap((c, i) => (c === 'WAV:DATA?' ? [r.sent.slice(0, i).findLast((x) => /^WAV:POIN \d/.test(x))] : []));
  assert.ok(reads.length >= 6 && reads.every((x) => x === 'WAV:POIN 2048'), `every Wi-Fi Bode read is 2048 samples: ${[...new Set(reads)]}`);
  check(4);
}
{
  const r = await runBode((st) => (st.nanAt = 2)); // the 2nd point's first two PRE? answer NAN
  assert.equal(r.points.length, 3, `points: ${JSON.stringify(r.points)} ${r.error}`);
  for (const p of r.points) {
    near(p.db, -6.02, 0.1, 'Bode gain');
    near(p.ph, -45, 0.5, 'Bode phase');
  }
  [1000, 10 ** 3.5, 10_000].forEach((f, i) => near(r.points[i].f, f * 1.001, f * 1e-4, 'Bode point at the played frequency'));
  assert.ok(r.st.star.every((a) => a === '1'), `whole records only: WAV:STAR ${r.st.star.join(',')}`);
  assert.ok(r.sent.includes('CHAN2:SCAL 0.5'), 'CH2 (0.5 V on the 1 V/div start) ranged down');
  assert.ok(!r.sent.some((c) => c.startsWith('TRIG:MODE')), '0.21.14: no TRIG:MODE, setup or restore');
  const tail = r.sent.slice(r.sent.lastIndexOf('WAV:DATA?'));
  for (const c of ['ACQ:ROLL ON', 'ACQ:MDEP 262144', 'CHAN1:COUP DC', 'CHAN2:DISP OFF', 'CHAN2:SCAL 2']) assert.ok(tail.includes(c), `restored ${c}`);
  const sweep = r.sent.slice(0, r.sent.lastIndexOf('WAV:SNAP')); // before the restore
  assert.equal(sweep.filter((c) => c === 'TIM:OFFS 0').length, 1, 'TIM:OFFS once, at setup');
  assert.ok(!sweep.includes('*OPC?'), 'ZT703S: no *OPC? per point');
  assert.equal(r.ats.at(-1), null, 'no point being measured after the sweep');
  [1000, 10 ** 3.5, 10_000].forEach((f, i) => near(r.ats[i] ?? NaN, f, 1e-6, 'point being measured, in plan order'));
  check(7);

  const fast = await runBode((st) => (st.nanAt = 2), 6); // Scope screen last at 1 µs/div
  assert.deepEqual(fast.points, r.points, 'the Scope screen\'s timebase changes nothing');
  // Whatever V/div the scope was left at, the sweep starts from its own and measures the same.
  for (const left of ['0.02', '10']) {
    const other = await runBode((st) => { st.nanAt = 2; st.saved = left; });
    assert.deepEqual(other.points, r.points, `scope left at ${left} V/div changes nothing`);
  }
  check(4);

  // 0.21.19 left in Runt: Edge before any channel change, Runt back after the channels and the level.
  const runt = await runBode((st) => (st.nanAt = 2), 15, '0.21.19');
  const setup = runt.sent.slice(0, runt.sent.indexOf('WAV:SNAP')), back = runt.sent.slice(runt.sent.lastIndexOf('WAV:SNAP'));
  const first = (list: string[], re: RegExp) => list.findIndex((c) => re.test(c));
  assert.ok(first(setup, /^TRIG:MODE EDGE$/) >= 0 && first(setup, /^TRIG:MODE EDGE$/) < first(setup, /^CHAN\d:(SCAL|OFFS) /), 'Edge before the first channel change');
  assert.ok(first(back, /^TRIG:MODE RUNT$/) > back.findLastIndex((c) => /^CHAN\d:(SCAL|OFFS) /.test(c)), 'Runt restored after the channels');
  assert.ok(back.includes('TRIG:EDGE:LEV 1.44375'), 'the edge level restored');
  assert.deepEqual(runt.points, r.points, 'same result as on 0.21.14');
  // Video set on the meter (0.22.11): the sweep runs on Edge and puts Video back.
  const video = await runBode((st) => { st.nanAt = 2; st.mode = 'VID'; }, 15, '0.21.19');
  assert.ok(video.sent.slice(video.sent.lastIndexOf('WAV:SNAP')).includes('TRIG:MODE VID'), 'Video restored after the sweep');
  // 0.22 level: the save read is WAV:SEQ?, ACQ:STAT?, ACQ:SETT?; the sweep and its restore are the same.
  const g = await runBode((st) => (st.nanAt = 2), 15, '0.22.15');
  const restore = (sent: string[]) => sent.slice(sent.lastIndexOf('WAV:SNAP'));
  assert.ok(g.sent.includes('ACQ:STAT?') && g.sent.includes('ACQ:SETT?') && !g.sent.includes('CHAN1:COUP?'), 'grouped save read');
  assert.deepEqual(restore(g.sent), restore(runt.sent), 'same restore as from the single queries');
  assert.deepEqual(g.points, r.points, 'same result');
  // A grouped read that fails: the single-query fallback reuses its WAV:SEQ? lease, never a second one.
  const short = await runBode((st) => { st.nanAt = 2; st.shortSett = true; }, 15, '0.22.15');
  const save = short.sent.slice(0, short.sent.indexOf('TRIG:MODE EDGE'));
  assert.ok(save.includes('CHAN1:COUP?') && save.filter((c) => c === 'WAV:SEQ?').length === 1, `one WAV:SEQ? before the fallback reads: ${save.join(' ')}`);
  check(5);
}
{
  const r = await runBode((st) => (st.stuckAt = 3)); // SOUR:FREQ #1 is the setup, #3 the 2nd point
  assert.equal(r.points.length, 2, 'a point with no record before its deadline is skipped');
  assert.match(r.error ?? '', /1 point\(s\) skipped/);
  assert.equal(useDev.getState().bode.running, false);
  check(3);
}
{
  const r = await runBode((st) => (st.outOffAt = 3));
  assert.equal(r.points.length, 2, 'the point measured with the output off is dropped, earlier ones stay');
  assert.match(r.error ?? '', /generator output turned off/);
  assert.ok(r.sent.lastIndexOf('ACQ:MDEP 262144') > r.sent.lastIndexOf('WAV:DATA?'), 'restore still sent');
  assert.equal(r.ats.at(-1), null, 'generator stop: no point being measured');
  near(r.ats.at(-2) ?? NaN, 10_000, 1e-6, 'generator stop: the point with the output off was the last measured');
  check(5);
}

{
  // A silent channel jumps down; clipping climbs one step per record, and the longest climb (20 mV → 10 V,
  // 10 steps + the measurement) must not use up the first point.
  const silent = await runBode((st) => (st.amp[1] = 0.001)); // grounded or deep-stopband CH2: 1 V → 20 mV/div
  assert.equal(silent.points.length, 3, `silent CH2: ${silent.points.length} points, ${silent.error}`);
  const climb = await runBode((st) => (st.amp = [30, 15])); // 60 Vpp input: climbs from the 1 V/div start to 10 V/div
  assert.equal(climb.points.length, 3, `60 Vpp input: ${climb.points.length} points, ${climb.error}`);
  check(2);
}

{
  // Stop while a point waits for a record that never comes: the wait ends at once, nothing counts as skipped.
  // Stop only asks: the sweep owns the device (panel and mode tabs locked) until it has restored it.
  const t0 = performance.now();
  let heldAfterStop: boolean | undefined;
  const mode = useDev.getState().mode;
  let during: { lease: string | null; mode: string } | undefined;
  setTimeout(() => {
    void openFiles();
    void setMode(mode === 'scope' ? 'dmm' : 'scope');
    during = { lease: useDev.getState().lease, mode: useDev.getState().mode };
    bodeStop();
    heldAfterStop = useDev.getState().bode.running;
  }, 300);
  const r = await runBode((st) => (st.stuckAt = 2));
  assert.ok(performance.now() - t0 < 1500, `stop took ${Math.round(performance.now() - t0)} ms`);
  assert.equal(heldAfterStop, true, 'still running right after Stop');
  assert.deepEqual(during, { lease: 'bode', mode }, 'a sweep refuses Files and a mode switch');
  assert.equal(useDev.getState().bode.running, false, 'released once the sweep ended');
  assert.equal(useDev.getState().lease, null, 'and its lease');
  assert.equal(r.error, null, 'a stopped point is not reported as skipped');
  assert.ok(r.sent.includes('ACQ:MDEP 262144'), 'restore sent after stop');
  assert.equal(r.ats.at(-1), null, 'stop: no point being measured');
  const again = await runBode(() => {});
  assert.equal(again.points.length, 3, `a stop does not carry into the next sweep: ${again.points.length} points`);
  check(9);
}
// The link drops while a point settles (10 Hz: 0.5 s with no link call). The lease goes with the connection;
// `back` decides what the panel's reconnect brings: the same meter, another one, or nothing.
async function dropMidSweep(back: 'same' | 'other' | 'none', stop = false) {
  const old = fakeBode();
  useDev.setState({ idn: { model: 'DS1052', serial: 'T', fw: '0.21.14' }, model: 'ZT703S', profile: 'DS1052', error: null });
  useDev.getState().patch('bode', { start: 10, stop: 100, ppd: 2 });
  await link.open(old.dev.port);
  useDev.setState({ link: 'connected' });
  const sweep = bodeSweep();
  await until(() => old.st.freqSets >= 2, 'the first point is set');
  await sleep(100); // its ctl has finished: inside the 500 ms settle sleep
  useDev.setState({ link: 'reconnecting' });
  const released = useDev.getState().lease;
  await link.close();
  if (stop) bodeStop();
  const next = fakeBode();
  if (back === 'none') useDev.setState({ link: 'disconnected' });
  else {
    await link.open(next.dev.port);
    useDev.setState({ link: 'connected', idn: { model: 'DS1052', serial: back === 'same' ? 'T' : 'U', fw: '0.21.14' } });
  }
  const t0 = performance.now();
  await sweep;
  const r = { released, sent: next.dev.written, ms: performance.now() - t0, points: useDev.getState().bode.points, error: useDev.getState().error, running: useDev.getState().bode.running, lease: useDev.getState().lease };
  await link.close();
  useDev.setState({ link: 'disconnected', lease: null });
  return r;
}
{
  // The same meter back: the sweep takes the new connection, sends its setup again, measures every point and
  // puts the meter back there (the generator off again).
  const r = await dropMidSweep('same');
  assert.equal(r.released, null, 'losing the link releases the Bode lease');
  assert.ok(r.sent.includes('OUTP ON') && r.sent.indexOf('OUTP ON') < r.sent.indexOf('WAV:DATA?'), 'the setup again before the first read');
  assert.equal(r.points.length, 3, `every point after the drop: ${r.points.length}, ${r.error}`);
  const lastRead = r.sent.lastIndexOf('WAV:DATA?'), genBack = r.sent.findLastIndex((c) => /^OUTP (ON|OFF)$/.test(c));
  assert.ok(r.sent.lastIndexOf('ACQ:MDEP 262144') > lastRead && genBack > lastRead, `restored on the new connection: ${r.sent.slice(-30).join(' ')}`);
  assert.deepEqual([r.error, r.running, r.lease], [null, false, null], 'no toast, ended, lease released');
  // Stop during the drop: no more points, but the meter is still put back once it is reconnected.
  const s = await dropMidSweep('same', true);
  assert.ok(!s.sent.includes('WAV:DATA?') && s.sent.includes('ACQ:MDEP 262144'), `stopped while dropped: restored, nothing measured: ${s.sent.join(' ')}`);
  // Another meter, or none: the old sweep sends nothing and ends without waiting out the reconnect.
  for (const back of ['other', 'none'] as const) {
    const o = await dropMidSweep(back);
    assert.deepEqual([o.sent, o.running], [[], false], `${back}: nothing sent to the next session, ended`);
    assert.ok(o.ms < 1000, `${back}: ends at once (${Math.round(o.ms)} ms)`);
  }
  check(10);
}
// CH2 read from another record than CH1: the pair is read again, the point not skipped.
{
  const r = await runBode((st) => (st.pairMissAt = 2));
  assert.deepEqual([r.points.length, r.error], [3, null], `a mismatched pair read again: ${r.points.length} points, ${r.error}`);
  check();
}
// A lost reply (one OUTP? never answered): the point is measured again, the sweep goes on, no toast.
{
  const r = await runBode((st) => (st.muteAt = 2));
  assert.equal(r.points.length, 3, `points after a lost reply: ${r.points.length}, ${r.error}`);
  assert.equal(r.error, null, 'a lost reply is no toast');
  assert.ok(r.st.outQ >= 4, `the point was checked again: ${r.st.outQ} OUTP?`);
  check(3);
}
{
  // The reverse: with Files open a sweep never starts (the dialog covers Run; this is the io guard).
  useDev.setState({ link: 'connected', lease: 'files', error: null });
  await bodeSweep();
  assert.equal(useDev.getState().bode.running, false, 'no sweep while Files holds the link');
  assert.match(useDev.getState().error ?? '', /Files/);
  assert.equal(useDev.getState().lease, 'files', 'the Files lease is left alone');
  useDev.setState({ lease: null, link: 'disconnected' });
  check(3);
}

// --- board probe: SOUR:VOLT? and SYST:ERR? must agree. A ZT703S answers NAN, -241; a ZT706S a number, 0. ---
{
  // `stale`: one reply left over from the module's previous client lands in front of the probe's.
  const probe = async (volt: string, err: string, stale: boolean) => {
    let left = stale;
    const dev = fakePort((c) => {
      if (c === '*IDN?') return 'OpenOSC,DS1052,TEST0001,0.22.20';
      if (c === '*CLS' && left) { left = false; return '0'; }
      return c === 'SOUR:VOLT?' ? volt : c === 'SYST:ERR?' ? err : c.includes('?') ? '0' : null;
    });
    fakeSerial(dev.port);
    useDev.setState({ link: 'disconnected', mode: 'gen', model: 'ZT703S', error: null });
    await connect();
    const model = useDev.getState().model;
    await disconnect();
    return model;
  };
  assert.equal(await probe('NAN', '-241,"Hardware missing"', false), 'ZT703S', 'ZT703S');
  assert.equal(await probe('3e+0', '0,"No error"', false), 'ZT706S', 'ZT706S');
  assert.equal(await probe('NAN', '-241,"Hardware missing"', true), 'ZT703S', 'a ZT703S behind a leftover reply stays a ZT703S');
  assert.equal(await probe('3e+0', '0,"No error"', true), 'ZT706S', 'a ZT706S behind a leftover reply is still found');
  check(4);
}

// --- firmware below FW.min or unreadable: nothing after identification until the user answers -----
{
  const ID_BATCH = ['*IDN?', '*ESE n', '*ESE?', '*CLS', 'SOUR:VOLT?', 'SYST:ERR?']; // *ESE: identify's mark (Link.sync)
  const meter = (fw: string) => {
    const dev = fakePort((c) => (c === '*IDN?' ? `OpenOSC,DS1052,TEST0001,${fw}` : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null));
    (dev.port as unknown as { getInfo: () => SerialPortInfo }).getInfo = () => ({ usbVendorId: 0x0483, usbProductId: 0x572a });
    Object.defineProperty(navigator, 'serial', { configurable: true, value: { getPorts: async () => [dev.port], requestPort: async () => dev.port } });
    return dev;
  };
  // gen mode on the scope profile: connect reads the generator but starts no instrument loop.
  const connectTo = (fw: string) => {
    const dev = meter(fw);
    useDev.setState({ link: 'disconnected', mode: 'gen', fwWarn: null, error: null });
    return { dev, done: connect() };
  };
  const until = async (f: () => boolean) => { for (let i = 0; i < 200 && !f(); i++) await sleep(5); };
  const within = (p: Promise<unknown>, what: string) => Promise.race([p, sleep(3000).then(() => assert.fail(`${what}: connect never returned`))]);

  const old = connectTo('0.20.9');
  await until(() => useDev.getState().fwWarn !== null);
  assert.equal(useDev.getState().fwWarn, '0.20.9', 'dialog names the firmware');
  await sleep(50);
  assert.deepEqual(unmark(old.dev.written), ID_BATCH, 'nothing sent past identification while the dialog waits');
  answerFw(true);
  await old.done;
  assert.equal(useDev.getState().link, 'connected', 'Connect anyway connects');
  assert.ok(old.dev.written.includes('SYST:REM?'), 'and starts talking to the meter');
  await disconnect();
  check(4);

  const declined = connectTo('');
  await until(() => useDev.getState().fwWarn !== null);
  assert.equal(useDev.getState().fwWarn, '', 'unreadable version asks too');
  answerFw(false);
  await declined.done;
  assert.equal(useDev.getState().link, 'disconnected', 'Disconnect closes');
  assert.deepEqual(unmark(declined.dev.written), ID_BATCH, 'Disconnect sends nothing more');
  check(3);

  const pulled = connectTo('0.21.3');
  await until(() => useDev.getState().fwWarn !== null);
  pulled.dev.drop();
  await within(pulled.done, 'cable pulled at the dialog');
  assert.equal(useDev.getState().fwWarn, null, 'a lost cable closes the dialog');
  assert.equal(useDev.getState().link, 'disconnected');
  answerFw(true); // a late click on a dialog that is gone
  await sleep(50);
  assert.deepEqual(unmark(pulled.dev.written), ID_BATCH, 'a late Connect anyway starts nothing');
  check(3);

  const fine = connectTo('0.21.19');
  await fine.done;
  assert.equal(useDev.getState().fwWarn, null, 'supported firmware: no dialog');
  assert.equal(useDev.getState().link, 'connected');
  check(2);

  // Typed in the console: logged with the reason, nothing written, still connected.
  await consoleSend('SYST:MODE?;REC');
  assert.deepEqual(useDev.getState().consoleLog.slice(-2), ['> SYST:MODE?;REC', '<blocked: firmware commands are disabled in this panel>']);
  assert.ok(!fine.dev.written.some((c) => c.includes('REC')), 'the blocked line never reached the device');
  assert.equal(useDev.getState().link, 'connected');
  await disconnect();
  check(3);
}

// --- device files: every page of a listing, exact bytes, .gz unpacked, the device's reason on a refusal ---
{
  const bytes = (s: string) => enc.encode(s);
  const gz = new Uint8Array(await new Response(new Blob([bytes('t,v\n0,1.5\n')]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer());
  const logs = Array.from({ length: 7 }, (_, i) => ({ name: `L${i}.CSV`, data: bytes(`#1\n${i}\n`) })); // '#' and LF inside: framed by length
  const dev = fileDevice({
    LOGS: logs,
    SCREENSHOTS: [{ name: 'A.PNG', data: bytes('a') }, { name: `${'X'.repeat(70)}.PNG`, data: bytes('x') }, { name: 'B.PNG', data: bytes('b') }],
    CAPTURES: [{ name: 'CAP00012.CSV.GZ', data: gz }],
    DECODE: [{ name: 'DEC.CSV', data: bytes('d') }],
    FRA: [],
  }, 3, new Set(['DEC.CSV']));
  await link.open(dev.port);

  const all = await listFolder('LOGS');
  assert.deepEqual(all.files.map((f) => f.name), logs.map((f) => f.name), '7 files at 3 a page, each once');
  assert.equal(all.skipped, 0);
  const shots = await listFolder('SCREENSHOTS');
  assert.deepEqual(shots.files.map((f) => f.name), ['A.PNG', 'B.PNG'], 'the too-long name is skipped');
  assert.equal(shots.skipped, 1);
  assert.equal(await link.q('SYST:ERR?'), '0,"No error"', 'its -223 was drained');
  assert.deepEqual(await listFolder('FRA'), { files: [], skipped: 0 }, 'empty folder');
  let listed = false;
  void listFolder('LOGS').then(() => { listed = true; });
  await filesIdle();
  assert.ok(listed, 'filesIdle waits for a listing still paging');
  check(7);

  const log = await readFile('LOGS', all.files[3]);
  assert.equal(log.name, 'L3.CSV');
  assert.deepEqual(new Uint8Array(await log.blob.arrayBuffer()), logs[3].data, 'exact bytes');
  const cap = await readFile('CAPTURES', (await listFolder('CAPTURES')).files[0]);
  assert.equal(cap.name, 'CAP00012.CSV', 'saved without .gz');
  assert.equal(await cap.blob.text(), 't,v\n0,1.5\n', 'and unpacked');
  await assert.rejects(readFile('DECODE', { name: 'DEC.CSV', bytes: 1 }), /in use/, '-221 names the reason');
  assert.equal(await link.q('SYST:ERR?'), '0,"No error"', 'the refusal was read, not left queued');
  check(6);
  await link.close();
}

const CONNECT_0_21_19 = [
  '*CLS', '*ESE', '*ESE?', '*IDN?', 'OUTP:STAR?', 'OUTP?', 'SOUR:FREQ?', 'SOUR:FUNC?', 'SOUR:LEV:HIGH?', 'SOUR:LEV:LOW?', 'SOUR:LEV:PROF?',
  'SOUR:PULS:DCYC?', 'SOUR:SQU:DRIV?', 'SOUR:VOLT?', 'SYST:ERR?', 'SYST:REM?',
];

// --- reconnect: the device closes the port on its own (mode switch on its keys) and comes back -------
{
  // profile: the instrument *IDN? names; serial/fw: what the new port reports.
  const device = (profile: 'DS1052' | 'XDM1041', serial = 'TEST0001', fw = '0.21.19') =>
    fakePort((c) => (c === '*IDN?' ? `OpenOSC,${profile},${serial},${fw}` : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null));
  const links: string[] = [];
  useDev.subscribe((s, p) => { if (s.link !== p.link) links.push(s.link); });
  const waitFor = async (f: () => boolean, what: string, ms = 3000) => {
    for (const end = performance.now() + ms; !f() && performance.now() < end;) await sleep(5);
    assert.ok(f(), what);
  };
  // Connects to a first device in `mode`, then drops it; `next` (if any) appears `after` ms later.
  // `others`: more granted meters, there from the start.
  const session = async (mode: 'gen' | 'bode', next?: ReturnType<typeof device>, after = 600, others: SerialPort[] = []) => {
    const first = device('DS1052');
    const ports = fakeSerial(first.port, ...others);
    useDev.setState({ link: 'disconnected', mode, fwWarn: null, error: null });
    await connect();
    assert.equal(useDev.getState().link, 'connected');
    links.length = 0;
    first.drop();
    if (next) setTimeout(() => ports.push(next.port), after);
    return first;
  };

  // Scope-profile view, device returns as the meter: no picker, no toast, the meter view.
  const meter = device('XDM1041');
  let sentAtConnect: string[] = [];
  const unsub = useDev.subscribe((s, p) => { if (s.link === 'connected' && p.link !== 'connected') sentAtConnect = [...meter.written]; });
  await session('bode', meter);
  await waitFor(() => useDev.getState().link === 'connected', 'reconnected');
  unsub();
  assert.deepEqual(links, ['reconnecting', 'connected']);
  assert.equal(useDev.getState().error, null, 'no disconnect toast');
  assert.equal(useDev.getState().mode, 'dmm', 'the view follows the meter profile');
  assert.deepEqual(unmark(sentAtConnect), ['*IDN?', '*ESE n', '*ESE?', '*CLS', 'SOUR:VOLT?', 'SYST:ERR?', 'SYST:REM?'], 'only identification while reconnecting');
  await disconnect();
  check(5);

  // The Generator view works in both profiles: it stays.
  await session('gen', device('XDM1041'));
  await waitFor(() => useDev.getState().link === 'connected', 'reconnected from gen');
  assert.equal(useDev.getState().mode, 'gen');
  await disconnect();
  check(2);

  // The same meter back on unsupported firmware (reflashed, rebooted): the firmware dialog asks first.
  await session('gen', device('DS1052', 'TEST0001', '0.20.9'));
  await waitFor(() => useDev.getState().fwWarn === '0.20.9', 'old firmware after a reboot asks first');
  answerFw(false);
  await waitFor(() => useDev.getState().link === 'disconnected', 'Disconnect at the dialog');
  check(2);

  // Another granted meter is never taken over: the session waits for its own serial.
  const other = device('DS1052', 'OTHER001');
  await session('gen', device('DS1052'), 600, [other.port]);
  await waitFor(() => useDev.getState().link === 'connected', 'reconnected to its own meter');
  assert.equal(useDev.getState().idn?.serial, 'TEST0001', 'not the other meter');
  await disconnect();
  check(2);

  // Disconnect while reconnecting: the device coming back afterwards is left alone, and the next
  // unexpected close still reconnects (Disconnect left no expectClose behind).
  const late = device('DS1052');
  await session('gen', late, 600);
  await waitFor(() => useDev.getState().link === 'reconnecting', 'reconnecting');
  await disconnect();
  await sleep(1200);
  assert.equal(useDev.getState().link, 'disconnected', 'Disconnect ends the reconnect');
  assert.ok(!links.includes('connected'), 'and nothing reconnects later');
  assert.equal(useDev.getState().error, null, 'no toast for the user\'s own Disconnect');
  await session('gen', device('DS1052'));
  await waitFor(() => useDev.getState().link === 'connected', 'the next close reconnects again');
  assert.deepEqual(links, ['reconnecting', 'connected']);
  await disconnect();
  check(5);

  // The panel's own profile switch (SYST:MODE) shares the wait for the new port, without "reconnecting".
  {
    let ports: SerialPort[] = [];
    // Connected to a meter in the DMM profile whose SYST:MODE SCOPe drops the port; the scope comes back 0.4 s later.
    const connectSwitching = async () => {
      const scope = device('DS1052');
      const meter = fakePort((c) => {
        if (c === 'SYST:MODE SCOPe') setTimeout(() => { meter.drop(); setTimeout(() => ports.push(scope.port), 300); }, 100);
        return c === '*IDN?' ? 'OpenOSC,XDM1041,TEST0001,0.21.19' : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null;
      });
      ports = fakeSerial(meter.port);
      useDev.setState({ link: 'disconnected', mode: 'gen', error: null });
      await connect();
      links.length = 0;
    };
    await connectSwitching();
    await setMode('bode');
    assert.deepEqual(links, ['switching', 'connected']);
    assert.equal(useDev.getState().profile, 'DS1052');
    assert.equal(useDev.getState().error, null);
    await disconnect();
    check(3);

    // Disconnect during the switch: the scope coming back is left alone, no toast.
    await connectSwitching();
    const switched = setMode('bode');
    await waitFor(() => useDev.getState().link === 'switching', 'switching');
    await disconnect();
    await switched;
    await sleep(600);
    assert.equal(useDev.getState().link, 'disconnected', 'Disconnect ends the switch');
    assert.ok(!links.includes('connected'), 'and nothing reconnects later');
    assert.equal(useDev.getState().error, null, 'no "Mode switch failed" toast');
    check(3);

    // Firefox hands back the same SerialPort after the re-enumeration: open() fails until the device
    // is back, then gives the port the new profile's streams.
    const scope3 = device('DS1052');
    let gone = false, back = false;
    const meter3 = fakePort((c) => {
      if (c === 'SYST:MODE SCOPe') gone = true, setTimeout(() => { meter3.drop(); setTimeout(() => { back = true; }, 300); }, 100);
      return c === '*IDN?' ? 'OpenOSC,XDM1041,TEST0001,0.21.19' : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null;
    });
    let cur = meter3.port;
    const same = {
      get readable() { return cur.readable; },
      get writable() { return cur.writable; },
      open: async () => {
        if (back) cur = scope3.port;
        else if (gone) throw new Error('NetworkError: device not found');
      },
      close: async () => {},
      getInfo: () => ({ usbVendorId: 0x0483, usbProductId: 0x572a }),
    } as unknown as SerialPort;
    ports = fakeSerial(same);
    useDev.setState({ link: 'disconnected', mode: 'gen', error: null });
    await connect();
    links.length = 0;
    await setMode('bode');
    assert.deepEqual(links, ['switching', 'connected'], 'the same port object comes back (Firefox)');
    assert.equal(useDev.getState().profile, 'DS1052');
    assert.equal(useDev.getState().error, null);
    await disconnect();
    check(3);
  }

  // The Files dialog stops the live loop while open and restarts it on close.
  {
    const meterDev = device('XDM1041');
    fakeSerial(meterDev.port);
    useDev.setState({ link: 'disconnected', mode: 'dmm', error: null });
    await connect();
    await sleep(300);
    const polled = meterDev.written.length;
    assert.ok(polled > 5, 'the meter loop polls');
    await openFiles();
    const opened = meterDev.written.length;
    await sleep(500);
    assert.equal(meterDev.written.length, opened, 'nothing polled while the dialog is open');
    await closeFiles();
    await sleep(300);
    assert.ok(meterDev.written.length > opened, 'polling resumes on close');
    await openFiles();
    await disconnect();
    assert.equal(useDev.getState().lease, null, 'leaving the session closes the dialog, so the next loop can start');
    check(4);
  }

  // Close while a listing still pages, then a mode click: no loop until the read ends, then exactly one.
  {
    const pages: Record<string, string> = { '"LOGS",0': '2,1,"A.CSV",1', '"LOGS",1': '2,1,"B.CSV",1' };
    const slow = fakePort((c) => {
      if (c === '*IDN?') return 'OpenOSC,XDM1041,TEST0001,0.21.19';
      if (c.startsWith('MMEM:CAT? ')) return { after: 200, reply: pages[c.slice(10)] };
      return c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null;
    });
    fakeSerial(slow.port);
    useDev.setState({ link: 'disconnected', mode: 'dmm', error: null });
    await connect();
    await openFiles();
    const from = slow.written.length;
    const read = listFolder('LOGS');
    await sleep(20);
    const closed = closeFiles();
    const clicked = setMode('dmm');
    await Promise.all([read, closed, clicked]);
    await sleep(300);
    const w = slow.written.slice(from);
    const cats = w.flatMap((c, i) => (c.startsWith('MMEM:CAT?') ? [i] : []));
    assert.deepEqual(w.slice(cats[0], cats[1]).filter((c) => !c.startsWith('MMEM')), [], `no meter poll between the pages (${w.join('; ')})`);
    assert.equal(w.filter((c) => c === 'FUNC2 FREQ').length, 1, 'one loop starts afterwards, not one per caller');
    await disconnect();
    check(2);
  }

  // Disconnect is the user's: no reconnect.
  const ports = fakeSerial(device('DS1052').port);
  useDev.setState({ link: 'disconnected', mode: 'gen', error: null });
  await connect();
  links.length = 0;
  ports.push(device('DS1052').port);
  await disconnect();
  await sleep(800);
  assert.deepEqual(links, ['disconnected'], 'Disconnect never reconnects');
  check();

  // Cable pulled: nothing of its own comes back within 5 s (another granted meter doesn't count), today's
  // toast. Files can't be opened meanwhile, so it can't pop up on the next connect.
  const t0 = performance.now();
  await session('gen', undefined, 0, [device('DS1052', 'OTHER001').port]);
  await waitFor(() => useDev.getState().link === 'reconnecting', 'reconnecting');
  useDev.setState({ lease: 'files' });
  assert.equal(useDev.getState().lease, null, 'Files is only for a connected device');
  await waitFor(() => useDev.getState().link === 'disconnected', 'gives up', 7000);
  const waited = performance.now() - t0;
  assert.ok(waited > 4500 && waited < 6500, `gave up after ${Math.round(waited)} ms`);
  assert.deepEqual(links, ['reconnecting', 'disconnected']);
  assert.match(useDev.getState().error ?? '', /Device disconnected/);
  check(5);
}

// --- 0.21.19 gets exactly the connect commands it got before 0.22 support (scope profile, Generator view:
// identify, board probe, Remote state and the generator read; no loop runs there), and 0.22.15 the same: no
// SYST:PAR? at connect
for (const fw of ['0.21.19', '0.22.15']) {
  const dev = fakePort((c) => (c === '*IDN?' ? `OpenOSC,DS1052,TEST0001,${fw}` : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null));
  fakeSerial(dev.port);
  useDev.setState({ link: 'disconnected', mode: 'gen', fwWarn: null, error: null });
  await connect();
  await until(() => dev.written.includes('SOUR:FUNC?') && dev.written.at(-1) !== 'SOUR:FUNC?', 'generator read after connect');
  await sleep(100);
  await disconnect();
  assert.deepEqual(distinct(dev.written), CONNECT_0_21_19, `connect commands on ${fw} as on 0.21.19`);
  check();
}

// --- SYST:PAR (0.22.10, set by SCPI only): one session serves scope and DMM, SYST:MODE then changes only the
// screen. The panel reads it just before a switch to the other profile, follows it and never changes it.
type Par = { profile: 'DS1052' | 'XDM1041'; par: boolean; screen: 'DS1052' | 'XDM1041'; fw: string; sent: string[]; bare: string[]; drops: number; seq: number };
const parState = (profile: Par['profile'], par: boolean, fw = '0.22.15'): Par => ({ profile, par, screen: profile, fw, sent: [], bare: [], drops: 0, seq: 0 });
// A drop comes back ~0.4 s later as the screen's profile (re-enumeration), on a new port.
function parDevice(ports: SerialPort[], m: Par): ReturnType<typeof fakePort> {
  const restart = () => setTimeout(() => {
    dev.drop();
    m.drops++;
    m.profile = m.screen;
    setTimeout(() => ports.push(parDevice(ports, m).port), 300);
  }, 100);
  const dev = fakePort((c): Answer => {
    m.sent.push(c);
    if (c === '*IDN?') return `OpenOSC,${m.profile},TEST0001,${m.fw}`;
    if (c === 'SYST:PAR?') return m.par ? '1' : '0';
    if (c === 'SYST:PAR OFF') { m.par = false; if (m.screen !== m.profile) restart(); return null; }
    if (c.startsWith('SYST:MODE ')) {
      m.screen = c.endsWith('DMM') ? 'XDM1041' : 'DS1052';
      if (!m.par && m.screen !== m.profile) restart();
      return null;
    }
    return parMeter(c, m);
  });
  return dev;
}
// Unprefixed DMM profile commands: the DMM profile only (in the scope profile -113; AUTO = Auto Setup there).
function parMeter(c: string, m: Par): Answer {
  if (/^(CONF|AUTO|RANG|FUNC|READ|MEAS)/i.test(c) && m.profile === 'DS1052') { m.bare.push(c); return c.includes('?') ? 'NAN' : null; }
  const d = c.replace(/^DMM:/, '');
  const fixed: Record<string, string> = { 'FUNC?': '"VOLT"', 'SYST:DMM:RANG:LIST?': '3,2.5,25,250', 'SYST:ERR?': '0,"No error"' };
  if (d === 'SYST:DMM:RES?') return `0,1.5,0,NAN,0,1,1,0,0,${++m.seq},0`;
  return fixed[d] ?? (d.includes('?') ? '0' : null);
}
{
  const links: string[] = [];
  useDev.subscribe((s, p) => { if (s.link !== p.link) links.push(s.link); });
  const start = async (m: Par, mode: 'scope' | 'dmm') => {
    const ports: SerialPort[] = [];
    fakeSerial(); // navigator.serial over `ports`, filled below
    Object.defineProperty(navigator, 'serial', { configurable: true, value: { getPorts: async () => [...ports], requestPort: async () => ports[0] } });
    ports.push(parDevice(ports, m).port);
    useDev.setState({ link: 'disconnected', mode, fwWarn: null, error: null, logging: false });
    await connect();
    links.length = 0;
    m.sent.length = 0;
  };
  const reading = () => useDev.getState().reading?.seq ?? 0;

  // Scope profile, PAR on: Multimeter and back without a reconnect; DMM commands carry DMM:.
  const a = parState('DS1052', true);
  await start(a, 'scope');
  await setMode('dmm');
  await until(() => reading() > 0, 'PAR: DMM readings over the scope profile', 4000);
  assert.ok(a.sent.includes('SYST:PAR?') && a.sent.includes('SYST:MODE DMM'), 'reads PAR, moves the meter\'s screen');
  assert.deepEqual([a.drops, links, a.bare, useDev.getState().par], [0, [], [], true], 'no reconnect, no bare DMM command, par known');
  // A log ends when the multimeter's readings stop (Scope), not on Generator, as with a profile switch.
  startDmmLog();
  await setMode('gen');
  assert.equal(useDev.getState().logging, true, 'PAR: Generator keeps the log');
  await setMode('dmm');
  a.sent.length = 0;
  await setMode('scope');
  assert.equal(useDev.getState().logging, false, 'PAR: Scope ends the log');
  await until(() => a.sent.includes('WAV:SEQ?'), 'PAR: the scope loop starts');
  assert.ok(a.sent.includes('SYST:MODE SCOPe') && a.drops === 0 && links.length === 0, 'Multimeter → Scope: screen only, no reconnect');
  await disconnect();
  check(6);

  // DMM profile, PAR on: Bode runs over it, no reconnect.
  const b = parState('XDM1041', true);
  await start(b, 'dmm');
  await setMode('bode');
  assert.ok(b.sent.includes('SYST:PAR?') && b.sent.includes('SYST:MODE SCOPe') && b.drops === 0, 'Bode: screen only');
  let leased = false;
  const unl = useDev.subscribe((s) => { if (s.lease === 'bode') leased = true; });
  const sweep = bodeSweep();
  await until(() => leased, 'PAR: a Bode sweep starts over the DMM profile');
  bodeStop();
  await sweep;
  unl();
  assert.notEqual(useDev.getState().error, 'Bode needs the scope profile.');
  await until(() => !useDev.getState().bode.running, 'sweep wound down', 8000);
  await disconnect();
  check(2);

  // Turned off from the console in the Multimeter view over the scope profile: the meter restarts the
  // session as its DMM profile; the panel reconnects there and readings go on.
  const c = parState('DS1052', true);
  await start(c, 'scope');
  await setMode('dmm');
  await until(() => reading() > 0, 'PAR again');
  await consoleSend('SYST:PAR OFF');
  await until(() => useDev.getState().link === 'connected' && useDev.getState().profile === 'XDM1041', 'reconnected as the DMM profile', 5000);
  const r = reading();
  await until(() => reading() > r, 'readings go on');
  assert.deepEqual([c.drops, useDev.getState().mode, useDev.getState().par], [1, 'dmm', false]);
  await disconnect();
  check(2);

  // PAR off, and firmware below the 0.22 level: today's switch; never SYST:PAR ON|OFF from the panel.
  for (const [fw, asks] of [['0.22.15', true], ['0.22.10', false], ['0.21.19', false]] as const) {
    const d = parState('DS1052', false, fw);
    await start(d, 'scope');
    await setMode('dmm');
    await until(() => useDev.getState().link === 'connected' && useDev.getState().profile === 'XDM1041', `${fw}: switched by reconnect`, 5000);
    assert.deepEqual([d.sent.includes('SYST:PAR?'), d.drops], [asks, 1], `${fw}: SYST:PAR? ${asks ? 'read' : 'never sent'}, USB switch`);
    await disconnect();
    check();
  }
  for (const m of [a, b, c]) assert.ok(!m.sent.some((x) => /^SYST:PAR (ON|OFF|1|0)/.test(x) && x !== 'SYST:PAR OFF'), 'the panel never sends SYST:PAR ON|OFF');
  check();
}

// --- an edit over a wireless link rides out a stall (2–6 s measured on OpenOSC's module) instead of failing at 3 s
{
  const dev = fakePort((c) => (c === 'SYST:ERR?' ? { after: 4000, reply: '0,"No error"' } : null));
  link.openTransport({ kind: 'wifi', readable: dev.port.readable!, writable: dev.port.writable!, close: () => {} });
  assert.equal(await ctl(['CHAN1:SCAL 1']), null, 'a 4 s wireless stall failed the edit');
  check();
  await link.close();
}

// --- Disconnect on a meter gone silent mid-loop (a wireless stall) closes at once: it doesn't wait out the loop's
// timeouts, resyncs and its WAV:SNAP (~20 s before) -------------------------------------------------------
{
  let mute = false;
  const dev = fakePort((c) => (mute ? null : c === '*IDN?' ? 'OpenOSC,DS1052,TEST0001,0.21.19' : c === 'SYST:ERR?' ? '-241,"Hardware missing"' : c === 'SOUR:VOLT?' ? 'NAN' : c.includes('?') ? '0' : null));
  fakeSerial(dev.port);
  useDev.setState({ link: 'disconnected', mode: 'scope', fwWarn: null, error: null });
  await connect();
  await sleep(200); // the scope loop is running
  mute = true;
  await sleep(700); // its next status read (every 500 ms) now waits for a reply that never comes
  const t = performance.now();
  await Promise.race([disconnect(), sleep(6000)]);
  const took = performance.now() - t;
  assert.ok(took < 3000, `Disconnect on a silent meter took ${Math.round(took)} ms`);
  assert.equal(useDev.getState().link, 'disconnected');
  check(2);
}

await Promise.all([lateAfterResync, deadLink]);
passed('check-link');
