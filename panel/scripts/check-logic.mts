// Self-check for the pure logic: typed frequency, DMM scaling, Bode maths/plan/restore,
// scope measurements and generator command order. Run: `npm run check`.
import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';
import { bodeEta, bodePlan, bodeRangeError, bodeSlow, bodeSweepPlan, decidesHigh, dmmFormatter, dmmLimits, dmmScale, hazard, fwAtLeast, fwHas, genMaxHz, interleaveBlockers, nextSignal, openHdsCaps, probesFor, rssiOf, scaleFor, signalText, signalWarning, SIGNAL_NONE, TIMEBASES, VDIV_MV, type TrigType } from '../src/device.ts';
import { dmmRangeText, dmmValueText, fmtCharge, fmtStable, fmtTime, type DmmFormat, parseHz, parseSI, startsFreqEntry } from '../src/format.ts';
import { addMeas, addStat, triggered, approxFreq, bodeResults, emptyStats, FFT_WINDOWS, fftNotes, fftSpanHz, bodeTone, findPeak, histogram, spanAtLeast, unwrapPhase, measure, peakIn, peakNear, spectrum, spectrumOf, stdDev, windowExtent, heldIdx, xyAxis, xyPair, type FftWindow, type Frame, type MeasStat } from '../src/dsp.ts';
import { parseDecCsv, parseDecRes, parseFrame, parseMeas, parseRefSetup, screenWindow, trigDiff } from '../src/io/scope.ts';
import { pointCmds, rerange, scopeRestore, sweepScope } from '../src/io/bode.ts';
import { dmmDiff } from '../src/io/dmm.ts';
import { genDiff } from '../src/io/gen.ts';
import { initialTheme, resolveTheme, THEMES, unsavedData, useDev } from '../src/store.ts';
import { parsePrefs } from '../src/prefs.ts';
import { decimate, flushPlan, Recording, REC_MAX } from '../src/recording.ts';
import { junctionWindow, tcCelsius, tcEmf, tcOf } from '../src/thermocouple.ts';
import { measuredAs } from '../src/dmmlog.ts';

let checks = 0;
const near = (got: number, want: number, tol: number, what: string) => {
  assert.ok(Math.abs(got - want) <= tol, `${what}: got ${got}, want ${want} ± ${tol}`);
  checks++;
};

// --- parseHz: k/K kilo, m milli, M mega; junk is null --------------------------------------
for (const [text, hz] of [
  ['10k', 1e4], ['10K', 1e4], ['10 kHz', 1e4], ['2.5MHz', 2.5e6], ['500 mHz', 0.5], ['1e3', 1e3],
  ['1.0000 kHz', 1e3], ['.5k', 500], ['50', 50], ['1.2.3', null], ['abc', null], ['', null], ['0', null], ['-5', null],
] as const) {
  assert.equal(parseHz(text), hz, `parseHz("${text}")`);
  checks++;
}

// --- parseSI: the one notation for typed numbers; unit optional, any case; m milli, M mega -----
for (const [text, unit, v] of [
  ['50us', 's', 50e-6], ['50 µs', 's', 50e-6], ['50 μs', 's', 50e-6], ['1.2ms', 's', 0.0012], ['2e-6', 's', 2e-6],
  ['1 S', 's', 1], ['5 m', 's', 0.005], ['3Ms', 's', 3e6], ['-1.5 V', 'V', -1.5], ['1G', 'Hz', 1e9], ['7 ns', 's', 7e-9],
  ['5 Hz', 's', null], ['5 ss', 's', null], ['5 x', 's', null], ['us', 's', null], ['1e', 's', null], ['5 constructor', 's', null],
] as const) {
  assert.equal(parseSI(text, unit), v, `parseSI("${text}", ${unit})`);
  checks++;
}

// --- startsFreqEntry: a digit or "." typed on the Generator view goes to the frequency field;
// shortcuts (Cmd/Ctrl+1 switches browser tabs) and every other key stay where they are ------
for (const [key, mods, starts] of [
  ['0', {}, true], ['7', {}, true], ['.', {}, true],
  ['k', {}, false], ['-', {}, false], [' ', {}, false], ['Enter', {}, false], ['Tab', {}, false], ['F1', {}, false],
  ['1', { ctrlKey: true }, false], ['1', { metaKey: true }, false], ['1', { altKey: true }, false],
] as const) {
  assert.equal(startsFreqEntry({ key, ctrlKey: false, metaKey: false, altKey: false, ...mods }), starts, `startsFreqEntry("${key}", ${JSON.stringify(mods)})`);
  checks++;
}

// --- scaleFor: every range of the meter, unit and decimals as its screen shows them (OpenOSC
// dmm/ranges.cpp, both models) -------------------------------------------------------------
for (const [base, ranges] of [
  ['V', [[2.5, 'V', 4], [25, 'V', 3], [250, 'V', 2], [1000, 'V', 1], [750, 'V', 1], [6.6, 'V', 4], [66, 'V', 3], [660, 'V', 2]]],
  ['V', [[0.025, 'mV', 3], [0.25, 'mV', 2], [0.066, 'mV', 3], [0.66, 'mV', 2]]],
  ['A', [[2.5, 'A', 4], [10, 'A', 3], [6.6, 'A', 4], [0.025, 'mA', 3], [0.25, 'mA', 2], [0.066, 'mA', 3], [0.66, 'mA', 2]]],
  ['Ω', [[250, 'Ω', 2], [2500, 'kΩ', 4], [25e3, 'kΩ', 3], [250e3, 'kΩ', 2], [2.5e6, 'MΩ', 4], [25e6, 'MΩ', 3], [250e6, 'MΩ', 1]]],
  ['Ω', [[660, 'Ω', 2], [6600, 'kΩ', 4], [66e3, 'kΩ', 3], [660e3, 'kΩ', 2], [6.6e6, 'MΩ', 4], [66e6, 'MΩ', 3]]],
  ['F', [[9.999e-9, 'nF', 3], [99.99e-9, 'nF', 2], [999.9e-9, 'nF', 1], [9.999e-6, 'µF', 3], [99.99e-6, 'µF', 2], [999.9e-6, 'µF', 1], [9.999e-3, 'mF', 3], [99.99e-3, 'mF', 2]]],
  ['V', [[1, 'V', 4]]], // dmmScale's fallback before the ranges arrive
] as const) {
  for (const [ref, unit, dp] of ranges) {
    const s = scaleFor(ref, base);
    assert.deepEqual([s.unit, s.dp], [unit, dp], `scaleFor(${ref}, ${base})`);
    near(s.lsd, s.div * 10 ** -dp, 1e-18, `scaleFor(${ref}, ${base}).lsd`);
    checks++;
  }
}

// --- dmmScale: no range list (continuity, diode, Type K) → one layout, as on the meter -------
for (const [func, rangeMax, unit, dp] of [
  ['CONT', undefined, 'Ω', 2], ['DIOD', undefined, 'V', 3], ['TEMP', undefined, '°C', 1],
  ['RES', 2500, 'kΩ', 4], ['VDC', 1000, 'V', 1], ['VDC', undefined, 'V', 4],
] as const) {
  const s = dmmScale(func, rangeMax);
  assert.deepEqual([s.unit, s.dp], [unit, dp], `dmmScale(${func}, ${rangeMax})`);
  near(s.lsd, s.div * 10 ** -dp, 1e-18, `dmmScale(${func}, ${rangeMax}).lsd`);
  checks++;
}

assert.deepEqual([dmmScale('TEMP', undefined, true).unit, dmmScale('DIOD', undefined, true).unit], ['°F', 'V'], 'only temperature follows °F');
checks++;

// --- DMM running stats: match a full rescan, counts keyed by display count -----------------
{
  const vals = [1.2344, 1.2345, 1.2345, 1.2346, 1.2345, 1.2391], lsd = 1e-4;
  let st = emptyStats();
  for (const v of vals) st = addStat(st, v, lsd);
  const mean = vals.reduce((a, b) => a + b) / vals.length;
  near(st.mean, mean, 1e-12, 'stats mean');
  near(stdDev(st), Math.sqrt(vals.reduce((a, v) => a + (v - mean) ** 2, 0) / vals.length), 1e-12, 'stats σ (population)');
  assert.deepEqual([st.n, st.min, st.max, st.counts.size], [6, 1.2344, 1.2391, 4], 'stats n/min/max/distinct');
  checks++;
  // 1.2345 ×3 is the centre, ±10 bins shown; 1.2391 is 46 counts out, still inside ±100.
  const bins = histogram(st.counts, lsd);
  const at = (v: number) => bins.find((b) => Math.round(b.value / lsd) === Math.round(v / lsd));
  assert.deepEqual([at(1.2345)?.count, at(1.2391)?.count, bins.reduce((a, b) => a + b.count, 0)], [3, 1, 6], 'histogram counts');
  near(bins[0].value, 1.2335, 1e-9, 'histogram left edge = centre − 10 counts');
  st = addStat(st, 1.3, lsd); // 655 counts out: an over-range edge bin, the window doesn't stretch
  const wide = histogram(st.counts, lsd);
  assert.deepEqual([wide.at(-1)?.kind, wide.at(-1)?.count, wide.length], ['over', 1, bins.length + 1], 'histogram over-range bin');
  near(wide.at(-1)!.value - wide.at(-2)!.value, lsd, 1e-12, 'over bin sits one step past the window (unique ordinal x)');
  assert.equal(histogram(new Map(), lsd, 5).length, 21, 'empty histogram frames the live value');
  checks += 4;
}

// --- dmmDiff cold junction: a value selects Manual on the meter; NONE (back to DC mV) is never sent
{
  const base = useDev.getState().dmm;
  assert.deepEqual(dmmDiff({ ...base, func: 'TEMP', cj: null }, { ...base, func: 'TEMP', cj: 21.5 }), ['SYST:DMM:TEMP:CJUN 21.5'], 'cj set');
  assert.deepEqual(dmmDiff({ ...base, func: 'TEMP', cj: 21.5 }, { ...base, func: 'TEMP', cj: null }), [], 'cj cleared sends nothing');
  checks += 2;
}

// --- 0.22 level thermocouple type: before CONF:TEMP (the first reading is of that type), never below the level
{
  const base = { ...useDev.getState().dmm, func: 'VDC' as const, tcType: null };
  assert.deepEqual(dmmDiff(base, { ...base, func: 'TEMP', tcType: 'J' }, true), ['SYST:DMM:TEMP:TYPE J', 'CONF:TEMP'], 'type, then CONF');
  assert.deepEqual(dmmDiff({ ...base, func: 'TEMP', tcType: 'J' }, { ...base, func: 'TEMP', tcType: null }, true), ['SYST:DMM:TEMP:TYPE K'], 'back to K, no CONF');
  assert.deepEqual(dmmDiff(base, { ...base, func: 'TEMP', tcType: 'J' }, false), ['CONF:TEMP'], 'below the level: never TYPE');
  assert.deepEqual(['K', 'j', ' N\n', 'X', 'NAN', undefined].map(tcOf), [null, 'J', 'N', undefined, undefined, undefined], 'TYPE? replies');
  assert.deepEqual((['K', 'B', 'J', 'T'] as const).map(junctionWindow), [null, [0, 100], [-40, 100], [-40, 100]], 'junction windows (SCPI_DESKTOP.md)');
  checks += 5;
}

// --- DMM value text: release firmware keeps the range's prefix; the 0.22 level gives each R/C value its own
// prefix as the meter's screen (display_prefix.hpp examples); dmmFormatter picks per firmware and function
{
  const t = (f: DmmFormat, v: number, sc: ReturnType<typeof scaleFor>, extra = 0) => Object.values(f(v, sc, extra)).join(' ');
  const mohm = scaleFor(6e6, 'Ω'), kohm = scaleFor(6e4, 'Ω'), mf = scaleFor(0.06, 'F'), volt = scaleFor(6, 'V');
  assert.deepEqual([t(dmmRangeText, 670000, mohm), t(dmmRangeText, 0.022, mf)], ['0.6700 MΩ', '22.00 mF'], 'release firmware: as before');
  assert.equal(t(dmmValueText, 670000, mohm), '670.0 kΩ', '0.6700 MΩ → 670.0 kΩ');
  assert.equal(t(dmmValueText, 0.022, mf), '22000 µF', 'µF is the largest');
  assert.equal(t(dmmValueText, 900, mohm), '900 Ω', 'a 100 Ω digit pads whole zeros');
  assert.equal(t(dmmValueText, 0, mohm), '0 Ω', 'zero in the digit\'s unit');
  assert.deepEqual([t(dmmValueText, -670000, mohm), t(dmmValueText, -20, mohm)], ['-670.0 kΩ', '0 Ω'], 'REL: sign by magnitude, never -0');
  assert.deepEqual([t(dmmValueText, 950, kohm), t(dmmValueText, 1020, kohm)], ['950 Ω', '1.020 kΩ'], 'statistics on one 1 Ω digit');
  assert.equal(t(dmmValueText, 9e-11, scaleFor(9.999e-9, 'F')), '90 pF', 'capacitance down to pF (1 pF digit)');
  assert.equal(t(dmmValueText, 1.2345, volt), '1.2345 V', 'not R or C: the range format');
  assert.equal(t(dmmValueText, 670000, mohm, 2), '670.000 kΩ', 'statistics extra decimals');
  assert.deepEqual(
    [dmmFormatter('0.22.12', 'RES'), dmmFormatter('0.22.12', 'CAP'), dmmFormatter('0.22.12', 'CONT'), dmmFormatter('0.22.11', 'RES'), dmmFormatter(undefined, 'CAP')],
    [dmmValueText, dmmValueText, dmmRangeText, dmmRangeText, dmmRangeText], 'per value only for R and C on the 0.22 level');
  checks += 11;
}

// --- measuredAs: the panel's type other than K is DC mV below the 0.22 level, the meter's TEMP on it; the
// other function never carries it (below the level the meter's own TEMP is type K, not the panel's J)
assert.deepEqual(
  [measuredAs('MVDC', 'J', false), measuredAs('TEMP', 'J', false), measuredAs('TEMP', 'J', true), measuredAs('MVDC', 'J', true), measuredAs('TEMP', null, true)],
  [{ func: 'TEMP', tc: 'J' }, { func: 'TEMP', tc: null }, { func: 'TEMP', tc: 'J' }, { func: 'MVDC', tc: null }, { func: 'TEMP', tc: null }],
);
checks++;

// --- heldIdx: the point a stepped line draws under the cursor, not the nearest one ---------------
{
  const t = [0, 10, 20, 20, 30]; // 20 twice: where a gap starts (value repeated, then null)
  assert.equal(heldIdx(t, 1, 9), 0, 'just before a step: still the earlier reading');
  assert.equal(heldIdx(t, 1, 14), 1, 'after it');
  assert.equal(heldIdx(t, 2, 21), 3, 'inside a gap: its null, whichever duplicate is nearest');
  assert.equal(heldIdx(t, 3, 19), 1, 'before a gap');
  assert.equal(heldIdx(t, 4, 30), 4, 'on the last point');
  assert.equal(heldIdx(t, 0, -1), null, 'before the line starts');
  assert.equal(heldIdx(t, 4, 31), null, 'past its end');
  checks += 7;
}

// --- windowExtent: what a stepped trend draws inside the window, including the value held into it ---
{
  const t = [0, 1, 2, 3], v = [5, 1, 9, 2];
  assert.deepEqual(windowExtent(t, v, 1.5, 2.5), [1, 9], 'inside, plus the one held at the left edge');
  assert.deepEqual(windowExtent(t, v, 10, 20), [2, 2], 'only a value held from before the window');
  assert.deepEqual(windowExtent(t, v, -5, 0.5), [5, 5], 'later readings are outside');
  assert.deepEqual(windowExtent([0, 1, 1], [5, 5, null], 10, 20), [Infinity, -Infinity], 'a gap holds nothing');
  assert.deepEqual(windowExtent([], [], 0, 1), [Infinity, -Infinity], 'no data');
  checks += 5;
}

// --- bodePlan: log-spaced, both ends included ---------------------------------------------
{
  const p = bodePlan(10, 100_000, 10);
  assert.equal(p.length, 41);
  near(p[0], 10, 1e-9, 'plan start');
  near(p.at(-1)!, 100_000, 1e-6, 'plan stop');
  near(p[10], 100, 1e-9, 'plan one decade in');
}

// --- bodeRangeError: from 1 Hz, Start under Stop, Stop at least 1 % above ------------------
{
  assert.equal(bodeRangeError(25, 150_000), null, 'a typical custom range');
  assert.equal(bodeRangeError(39_000, 42_000), null, 'a narrow span around a resonance');
  assert.equal(bodeRangeError(1, 1.01), null, 'exactly 1 % from the floor');
  assert.match(bodeRangeError(0.5, 1000)!, /below 1/, 'under 1 Hz');
  assert.match(bodeRangeError(5000, 1000)!, /must be below Stop/, 'Start above Stop');
  assert.match(bodeRangeError(1000, 1000)!, /must be below Stop/, 'Start equal to Stop');
  assert.match(bodeRangeError(40_000, 40_300)!, /1 % above Start: 40\.400 kHz/, 'under 1 %');
  checks += 7;
}

// --- bodeSweepPlan: Custom spreads a total, Presets keep points a decade, Stop capped -------
{
  const b = { start: 38_000, stop: 76_000, custom: false, ppd: 50, count: 100 };
  assert.equal(bodeSweepPlan(b, 223_214).length, 16, '38–76 kHz at 50 a decade: the 16 points reported');
  const c = bodeSweepPlan({ ...b, custom: true }, 223_214);
  assert.equal(c.length, 100, 'Custom: the total asked for');
  near(c[0], 38_000, 1e-9, 'custom start');
  near(c.at(-1)!, 76_000, 1e-6, 'custom stop');
  near(bodeSweepPlan({ ...b, custom: true }, 50_000).at(-1)!, 50_000, 1e-6, 'Stop capped at the ceiling');
  checks += 5;
}

const frame = (ch: 0 | 1, n: number, xinc: number, fn: (t: number) => number): Frame =>
  ({ ch, seq: 1, xinc, xorig: -n * xinc * 0.3, volts: Float32Array.from({ length: n }, (_, i) => fn(-n * xinc * 0.3 + i * xinc)) });

// --- bodeEta: from each point's record, so slow points dominate --------------------------
{
  const low = bodePlan(1, 100_000, 10), eta = bodeEta(low, 'ZT703S'), slow = bodeEta(low.filter((f) => f < 10), 'ZT703S');
  assert.ok(slow > eta / 2, `points below 10 Hz dominate: ${slow} of ${eta} s`);
  assert.ok(bodeEta(bodePlan(1000, 100_000, 10), 'ZT703S') < 120, 'a 1 kHz–100 kHz sweep stays under 2 min');
  assert.ok(bodeEta([1000], 'ZT706S') > bodeEta([1000], 'ZT703S'), 'ZT706S waits for its module');
  // Wi-Fi, 0.22.20, ZT703S (2048-sample points): measured sweeps within 15 %.
  const wifi = (plan: number[], s: number, what: string) => near(bodeEta(plan, 'ZT703S', 'wifi') / s, 1, 0.15, `Wi-Fi ETA, ${what} (${s} s)`);
  wifi(bodeSweepPlan({ start: 100, stop: 223_214, custom: false, ppd: 50, count: 0 }, 223_214), 49, '100 Hz–223 kHz, 50 a decade');
  wifi(bodeSweepPlan({ start: 10, stop: 223_214, custom: false, ppd: 10, count: 0 }, 223_214), 19.2, '10 Hz–223 kHz, 10 a decade');
  wifi([1, 2, 4, 8], 34.4, '1, 2, 4, 8 Hz');
  wifi(bodeSweepPlan({ start: 30_000, stop: 66_000, custom: true, ppd: 10, count: 50 }, 223_214), 14.8, '30–66 kHz, 50 points');
  assert.equal(bodeEta([1000], 'ZT703S', 'ble'), bodeEta([1000], 'ZT703S', 'wifi'), 'Bluetooth as Wi-Fi');
  checks += 8;
}

// --- bodeSlow: the plan's 10 Hz point is slow, the next ones up aren't -------------------
{
  const p10 = bodePlan(1, 100_000, 10), p50 = bodePlan(1, 100_000, 50);
  assert.ok(p10[10] > 10 && bodeSlow(p10[10]), `the 10 Hz point (${p10[10]}) is slow`);
  assert.ok(!bodeSlow(p10[11]) && !bodeSlow(p50[51]), `${p10[11]} and ${p50[51]} Hz are not slow`);
  assert.ok(bodeSlow(1), '1 Hz is slow');
  checks += 3;
}

// --- bodeResults: the meter's rules, on responses whose answers are known in closed form ----
{
  const wrap = (d: number) => d - 360 * Math.ceil((d - 180) / 360);
  // Points as the sweep stores them: phase wrapped to (-180, 180].
  const sweep = (fs: number[], db: (f: number) => number, ph: (f: number) => number) => fs.map((f) => ({ f, db: db(f), ph: wrap(ph(f)) }));
  const deg = (r: number) => (r * 180) / Math.PI;
  const p10 = bodePlan(10, 100_000, 10);
  const lp = (fc: number, k = 0) => sweep(p10, (f) => k - 10 * Math.log10(1 + (f / fc) ** 2), (f) => -deg(Math.atan(f / fc)));
  const off = (want: number) => (got: number | null) => Math.abs((got ?? NaN) / want - 1);

  const rc = bodeResults(lp(1000));
  assert.equal(rc.centre?.f, 10, 'low-pass: the peak is the first point');
  assert.ok(off(1000)(rc.f2) < 0.02, `low-pass f2 ${rc.f2}`);
  assert.ok(rc.f1 === null && rc.bw === null && rc.gm === null && rc.pm === null, 'low-pass: no f1, bandwidth or margins');

  const gain = bodeResults(lp(1000, 20));
  assert.ok(off(1000)(gain.f2) < 0.02, `+20 dB low-pass: f2 at +17 dB, got ${gain.f2}`);

  const hp = bodeResults(sweep(p10, (f) => 10 * Math.log10((f / 1000) ** 2 / (1 + (f / 1000) ** 2)), (f) => 90 - deg(Math.atan(f / 1000))));
  assert.ok(off(1000)(hp.f1) < 0.02 && hp.f2 === null && hp.bw === null, `high-pass f1 ${hp.f1}, f2 ${hp.f2}`);

  // Second order, Q = 1 at 1 kHz: the band-pass's 3 dB points and the notch's are the same pair.
  const x = (f: number) => f / 1000, edge = Math.sqrt(1.25);
  const bp = bodeResults(sweep(p10, (f) => 6 - 10 * Math.log10(1 + ((1 - x(f) ** 2) / x(f)) ** 2), (f) => 90 - deg(Math.atan2(x(f), 1 - x(f) ** 2))));
  assert.ok(off(1000 * (edge - 0.5))(bp.f1) < 0.03 && off(1000 * (edge + 0.5))(bp.f2) < 0.03, `band-pass f1 ${bp.f1}, f2 ${bp.f2}`);
  assert.ok(bp.centre?.notch === false && off(1000)(bp.bw) < 0.03, `band-pass bandwidth ${bp.bw}`);

  const nx = (f: number) => f / 1100; // off the plan's grid, so no point sits in the null
  const notch = bodeResults(sweep(p10, (f) => 20 * Math.log10(Math.abs(1 - nx(f) ** 2) / Math.hypot(1 - nx(f) ** 2, nx(f))), () => 0));
  assert.ok(notch.centre?.notch && off(1100 * (edge - 0.5))(notch.f1) < 0.03 && off(1100 * (edge + 0.5))(notch.f2) < 0.03, `notch ${JSON.stringify(notch)}`);

  const dip = bodeResults([0, 0, -4, 0, 0].map((db, i) => ({ f: 10 ** (i + 1), db, ph: 0 })));
  assert.ok(dip.centre && !dip.centre.notch && dip.centre.f === 10, 'a 4 dB dip in a passband is not a notch');

  const above = lp(1000).filter((p) => p.f > 2000), part = bodeResults(above);
  assert.ok(part.centre?.f === above[0].f && part.f1 === null, 'partial sweep above the corner: peak at its first point, no f1');

  // 4 / (1 + j f/100)^3: phase −180° at √3·100 Hz with |H| = 0.5 (GM 6.02 dB); 0 dB at x = √(4^(2/3) − 1).
  const p20 = bodePlan(10, 100_000, 20), xg = Math.sqrt(4 ** (2 / 3) - 1);
  const ol = bodeResults(sweep(p20, (f) => 20 * Math.log10(4) - 30 * Math.log10(1 + (f / 100) ** 2), (f) => -3 * deg(Math.atan(f / 100))));
  near(ol.gm!.v, 20 * Math.log10(2), 0.5, 'open loop gain margin');
  assert.ok(off(100 * Math.sqrt(3))(ol.gm!.f) < 0.03, `gain margin at ${ol.gm!.f}`);
  near(ol.pm!.v, 180 - 3 * deg(Math.atan(xg)), 1, 'open loop phase margin');
  assert.ok(off(100 * xg)(ol.pm!.f) < 0.03, `phase margin at ${ol.pm!.f}`);

  // Q = 2 at 1 kHz, peaking 6 dB: the −3 dB point is under the passband (DC) gain, where
  // x⁴ + (1/Q² − 2)x² − 1 = 0, not under the peak (which the meter uses: 22 % low).
  const q2 = (f: number) => 1 - (f / 1000) ** 2, s2 = (f: number) => f / 2000, bq = 1 / 4 - 2;
  const xc = Math.sqrt((-bq + Math.sqrt(bq * bq + 4)) / 2);
  const plp = bodeResults(sweep(p10, (f) => -10 * Math.log10(q2(f) ** 2 + s2(f) ** 2), (f) => -deg(Math.atan2(s2(f), q2(f)))));
  assert.ok(plp.ref === 'passband' && off(1000 * xc)(plp.f2) < 0.02 && plp.f1 === null && plp.bw === null, `peaked low-pass ${JSON.stringify(plp)}`);
  const php = bodeResults(sweep(p10, (f) => 40 * Math.log10(f / 1000) - 10 * Math.log10(q2(f) ** 2 + s2(f) ** 2), (f) => 180 - deg(Math.atan2(s2(f), q2(f)))));
  assert.ok(off(1000 / xc)(php.f1) < 0.02 && php.f2 === null, `peaked high-pass f1 ${php.f1}`);

  // A stopband flattening into the noise floor is no passband: deeper than 20 dB under the peak.
  const floor = (pts: { f: number; db: number; ph: number }[]) => pts.map((p) => ({ ...p, db: Math.max(p.db, -50) }));
  const lpFloor = bodeResults(floor(sweep(bodePlan(10, 1e6, 10), (f) => -10 * Math.log10(1 + (f / 1000) ** 2), () => 0)));
  assert.ok(lpFloor.ref === 'passband' && off(1000)(lpFloor.f2) < 0.02, `low-pass into the floor: f2 ${lpFloor.f2}`);
  const bpFloor = bodeResults(floor(sweep(bodePlan(0.01, 1e8, 10), (f) => -10 * Math.log10(1 + ((1 - x(f) ** 2) / x(f)) ** 2), () => 0)));
  assert.ok(bpFloor.ref === 'peak' && off(1000 * (edge - 0.5))(bpFloor.f1) < 0.03 && off(1000 * (edge + 0.5))(bpFloor.f2) < 0.03, `band-pass into the floor ${JSON.stringify(bpFloor)}`);

  // Roll-off: the slope over the last decade swept, not over the last few points.
  const rcDb = (f: number) => -10 * Math.log10(1 + (f / 1000) ** 2);
  near(bodeResults(lp(1000)).slope!, rcDb(100_000) - rcDb(10_000), 0.05, 'roll-off to 100 kHz');
  near(bodeResults(sweep(bodePlan(10, 2000, 10), rcDb, () => 0)).slope!, rcDb(2000) - rcDb(200), 0.05, 'roll-off ending at 2 kHz');
  checks += 17;
}

// --- bodeTone: −6 dB / −45° with DC, non-whole periods, generator 0.1 % off the request ----
{
  const req = 37, f = req * 1.001, w = 2 * Math.PI * f, n = 20_000, xinc = 2.5e-5; // 18.5 periods
  const inp = frame(0, n, xinc, (t) => 1.0 * Math.cos(w * t) + 0.2);
  const out = frame(1, n, xinc, (t) => 0.5 * Math.cos(w * t - Math.PI / 4) - 0.1);
  const r = bodeTone(inp, out, req);
  near(r.db, 20 * Math.log10(0.5), 0.05, 'tone gain dB');
  near(r.ph, -45, 0.2, 'tone phase deg');
  near(r.f, f, f * 1e-4, 'tone frequency is the played one');
  near(bodeTone(out, inp, req).ph, 45, 0.2, 'tone phase sign flips');
  // 8-bit samples (25 codes/div at 1 V/div) with ±0.5 code of noise before rounding.
  let seed = 1;
  const rnd = () => ((seed = (seed * 1103515245 + 12345) % 2 ** 31) / 2 ** 31) - 0.5;
  const q = (x: number) => Math.round(x / 0.04 + rnd()) * 0.04;
  const qi = frame(0, n, xinc, (t) => q(1.0 * Math.cos(w * t) + 0.2)), qo = frame(1, n, xinc, (t) => q(0.5 * Math.cos(w * t - Math.PI / 4) - 0.1));
  const rq = bodeTone(qi, qo, req);
  near(rq.db, 20 * Math.log10(0.5), 0.1, 'quantised tone gain dB');
  near(rq.ph, -45, 0.5, 'quantised tone phase deg');
}

// --- unwrapPhase: no step over 180° between neighbours ------------------------------------
assert.deepEqual(unwrapPhase([-170, 175, 160]), [-170, -185, -200]);
assert.deepEqual(unwrapPhase([10, -20, -90, -150]), [10, -20, -90, -150]);
assert.deepEqual(unwrapPhase([170, -170]), [170, 190]);
assert.deepEqual(unwrapPhase([]), []);
assert.deepEqual(unwrapPhase([42]), [42]);
checks += 5;

// --- spanAtLeast: Bode and DMM axes never magnify noise, never cut data --------------------------
{
  const [lo, hi] = spanAtLeast(-0.12, -0.03, 6);
  assert.ok(hi - lo >= 6 - 1e-9 && lo <= -0.12 && hi >= -0.03, `flat gain axis ${lo}…${hi}`);
  assert.deepEqual(spanAtLeast(-40, 0, 6), [-40, 0]);
  assert.deepEqual(spanAtLeast(Number.NaN, Number.NaN, 90), [-45, 45]);
  checks += 3;
}

// --- measure: 1 kHz square, 30 % duty, 0…3.3 V --------------------------------------------
{
  const sq = frame(0, 4096, 1e-6, (t) => (((t * 1000) % 1 + 1) % 1 < 0.3 ? 3.3 : 0));
  const m = measure(sq);
  near(m.freq, 1000, 10, 'square freq');
  near(m.duty, 30, 1, 'square duty');
  near(m.vpp, 3.3, 1e-6, 'square vpp');
  near(m.mean, 0.99, 0.05, 'square mean');
  near(m.max, 3.3, 1e-6, 'square max');
  near(m.acRms, 3.3 * Math.sqrt(0.3 * 0.7), 0.05, 'square AC RMS');
  near(m.edges, 4, 0, 'square rising edges (4 periods)');

  // A 4-sample ramp off the sample grid: 10–90 % is 3.2 samples. Whole samples read 5.
  const ramp = frame(0, 400, 1, (t) => Math.min(1, Math.max(0, (t - 0.5) / 4)));
  near(measure(ramp).rise, 3.2, 0.25, 'rise time interpolated between samples');
}

// --- measure: pulse widths at 50 %, interpolated, complete pulses only, noise is not a pulse --------
{
  const at = (vals: number[], yinc?: number): Frame =>
    ({ ch: 0, seq: 1, xinc: 1e-6, xorig: 0, volts: Float32Array.from(vals), ...(yinc ? { scale: { yinc, zero: 0, yref: 128 } } : {}) });
  const clamp = (x: number) => Math.min(1, Math.max(0, x));
  const len = (n: number, fn: (i: number) => number) => Array.from({ length: n }, (_, i) => fn(i));
  // 4-sample ramps off the grid: 50 % at 50.3 and 120.7, so 70.4 samples high.
  const pulse = len(200, (i) => clamp((i - 48.3) / 4) - clamp((i - 118.7) / 4));
  let m = measure(at(pulse));
  near(m.pwid / 1e-6, 70.4, 0.01, '+Width of one pulse, crossings interpolated');
  near(m.pt, 1e-6, 0, 'time per point of the measured frame, for the "≈" mark');
  assert.ok(Number.isNaN(m.nwid), `−Width with no complete low pulse: ${m.nwid}`);
  m = measure(at(pulse.map((v) => 1 - v)));
  near(m.nwid / 1e-6, 70.4, 0.01, '−Width of one low pulse');
  assert.ok(Number.isNaN(m.pwid), `+Width with no complete high pulse: ${m.pwid}`);
  checks += 2;
  // Cut by the screen edge: high from the start, or still high at the end.
  for (const cut of [len(200, (i) => (i < 60 ? 1 : 0)), len(200, (i) => (i >= 150 ? 1 : 0))]) {
    m = measure(at(cut));
    assert.ok(Number.isNaN(m.pwid) && Number.isNaN(m.nwid), `a cut pulse is not measured: ${m.pwid}, ${m.nwid}`);
    checks++;
  }
  // PWM, high 20, 30, 40 samples, low 30 between: means 30 and 30.
  const highs = [[20, 40], [70, 100], [130, 170]];
  m = measure(at(len(200, (i) => (highs.some(([r, f]) => i >= r && i < f) ? 1 : 0))));
  near(m.pwid / 1e-6, 30, 0.01, '+Width mean over three pulses');
  near(m.nwid / 1e-6, 30, 0.01, '−Width mean over the two complete low pulses');
  m = measure(at(len(200, () => 0.5)));
  assert.ok(Number.isNaN(m.pwid) && Number.isNaN(m.nwid), 'flat trace has no widths');
  // ±3 counts of noise (yinc 10 mV) spans 6 counts: under the 12-count guard. A 32-count (1 div) pulse with
  // the same noise is measured.
  const noise = (i: number) => (((i * 7919) % 7) - 3) * 0.01;
  m = measure(at(len(200, (i) => 0.5 + noise(i)), 0.01));
  assert.ok(Number.isNaN(m.pwid) && Number.isNaN(m.nwid), `noise read as pulses: ${m.pwid}, ${m.nwid}`);
  m = measure(at(len(200, (i) => (i >= 50 && i < 100 ? 0.32 : 0) + noise(i)), 0.01));
  near(m.pwid / 1e-6, 50, 1, '+Width of a 1-div pulse in noise');
  checks += 2;
  // PEAK columns: one holding an edge reads 50 % of the real envelope wherever the edge is. A pulse inside
  // two columns (no column wholly high) is narrower than the trace can show: "—", not two columns (bench:
  // 93.5 µs read ≈ 417 µs at 10 ms/div). One with whole high columns is still measured.
  const peakAt = (cols: (0 | 0.5 | 1)[]): Frame => {
    const lo = Float32Array.from(cols, (c) => (c === 1 ? 3.1 : -0.2)), hi = Float32Array.from(cols, (c) => (c ? 3.1 : -0.2));
    return { ch: 0, seq: 1, xinc: 1e-6, xorig: 0, volts: lo.map((l, i) => (l + hi[i]) / 2), lo, hi, scale: { yinc: 0.0375, zero: 0, yref: 128 } };
  };
  const cols = (edge: number[], full: number[]) => len(100, (i) => (full.includes(i) ? 1 : edge.includes(i) ? 0.5 : 0));
  m = measure(peakAt(cols([50, 51], [])));
  assert.ok(Number.isNaN(m.pwid), `a pulse narrower than a column is not measured: ${m.pwid}`);
  m = measure(peakAt(cols([39, 61], len(21, (i) => 40 + i))));
  near(m.pwid / 1e-6, 22, 1, '+Width of a PEAK pulse with whole high columns');
  checks++;
}

// --- addMeas: Welford per channel and readout; a clipped level and a missing value are left out and
// counted, time readouts stand through a clip ----------------------------------------------------
{
  const base = measure(frame(0, 4096, 1e-6, (t) => (((t * 1000) % 1 + 1) % 1 < 0.3 ? 3.3 : 0)));
  const stats = new Map<string, MeasStat>();
  for (const vpp of [1, 2, 3, 4]) addMeas(stats, 1, { ...base, vpp });
  const r = stats.get('1:vpp')!.run;
  assert.deepEqual([r.n, r.mean, r.min, r.max], [4, 2.5, 1, 4], 'n, mean, min, max of 1…4');
  near(stdDev(r), Math.sqrt(1.25), 1e-12, 'population σ of 1…4');
  addMeas(stats, 1, { ...base, vpp: 9, clipped: true });
  addMeas(stats, 1, { ...base, freq: NaN });
  assert.deepEqual([stats.get('1:vpp')!.run.max, stats.get('1:vpp')!.skipped], [4, 1], 'a clipped Vpp is left out, counted');
  assert.deepEqual([stats.get('1:freq')!.run.n, stats.get('1:freq')!.skipped], [5, 1], 'a clip keeps the frequency; NaN is left out, counted');
  assert.equal(stats.get('0:vpp'), undefined, 'channels apart');
  checks += 4;
}

// --- spectrum: every sample, mean removed; a bin-centred 1.5 V sine on 2 V reads 1.5 V ------
{
  const L = 3000, N = 4096, bin = 256, phase = (i: number) => (2 * Math.PI * bin * i) / N;
  const v = Float32Array.from({ length: L }, (_, i) => 1.5 * Math.sin(phase(i)) + 2);
  for (const w of FFT_WINDOWS) {
    const amp = spectrum(v, w);
    assert.equal(amp.length, N / 2, `${w}: ${L} samples padded to ${N}`);
    near(amp[bin], 1.5, 0.03, `${w} sine amplitude within 2 %`);
    near(amp[0], 0, 0.02, `${w} DC removed`);
  }
  const tail = Float32Array.from({ length: L }, (_, i) => (i < 2048 ? 0 : Math.sin(phase(i))));
  assert.ok(spectrum(tail, 'RECT')[bin] > 0.2, 'samples past the last power of two contribute');
  checks++;

  const dt = 1 / 6.25e6;
  const amp = spectrum(Float32Array.from({ length: 62_500 }, (_, i) => Math.sin(2 * Math.PI * 150e3 * i * dt)), 'HANN');
  let top = 1;
  for (let k = 2; k < amp.length; k++) if (amp[k] > amp[top]) top = k;
  near(top / (2 * amp.length * dt), 150e3, 48, '150 kHz at 6.25 MSa/s peaks at 150 kHz');
}

// --- findPeak: interpolated between bins; withheld or ≈ where it can't be trusted -----------
const wave = (L: number, fn: (i: number) => number): Frame =>
  ({ ch: 0, seq: 1, xinc: 1e-6, xorig: 0, volts: Float32Array.from({ length: L }, (_, i) => fn(i)) });
// 1 V sine with `periods` periods in L samples, so its frequency is `periods` resolutions.
const tonePk = (L: number, periods: number, win: FftWindow, phase = 0) => {
  const s = spectrumOf(wave(L, (i) => Math.sin((2 * Math.PI * periods * i) / L + phase) + 0.5), win);
  return { s, p: findPeak(s, 1, win) };
};
{
  for (const [win, tol] of [['HANN', 0.05], ['BLACK', 0.05], ['HAMM', 0.06]] as const) {
    let worstHz = 0, worstLevel = 0;
    for (const L of [1000, 600]) { // barely and heavily zero-padded
      for (let periods = 5; periods < L / 2 - 2.1; periods += 0.37) {
        for (const phase of [0, 1, 2]) {
          const { s, p } = tonePk(L, periods, win, phase);
          assert.deepEqual([p.withheld, p.approxHz], [null, false], `${win} L=${L} ${periods} periods`);
          if (periods >= 5.1) assert.equal(p.approxLevel, false, `${win} L=${L} ${periods} periods is exact`); // boundary ± the error
          worstHz = Math.max(worstHz, Math.abs(p.hz / s.resHz - periods));
          worstLevel = Math.max(worstLevel, Math.abs(p.amp - 1));
        }
      }
    }
    near(worstHz, 0, 0.1, `${win} worst frequency error in resolutions`);
    near(worstLevel, 0, tol, `${win} worst level error`);
  }
  for (const phase of [0, 1, 2, 3]) assert.equal(tonePk(1000, 1.5, 'HANN', phase).p.withheld, 'low', `1.5 periods, phase ${phase}`);
  const few = tonePk(1000, 3, 'HANN').p;
  assert.deepEqual([few.withheld, few.approxHz, few.approxLevel, few.fewPeriods], [null, false, true, true], '3 periods');
  assert.equal(tonePk(1000, 499, 'HANN').p.withheld, 'limit', '1 resolution below half rate');
  const rect = tonePk(1000, 20.5, 'RECT').p;
  assert.deepEqual([rect.withheld, rect.approxHz, rect.approxLevel, rect.fewPeriods], [null, true, true, false], 'Rect is approximate');
  const noise = spectrumOf(wave(1000, (i) => 0.01 * Math.sin(i * i * 12.9898)), 'HANN');
  assert.equal(findPeak(noise, 1, 'HANN').withheld, 'none', 'noise far below vdiv/50');

  const { s } = tonePk(1000, 20.3, 'HANN'), at = (20.3 * s.resHz) / s.binHz;
  near(peakIn(s.amp, 14, 22)!.bin, at, 0.1, 'a range holding the peak off-centre finds it');
  assert.equal(peakIn(s.amp, 14, 18)!.bin, 18, 'a range on the slope gives its highest bin, not an extrapolation');
  assert.equal(peakIn(Float32Array.of(9, 1, 2, 1), 0, 3)!.bin, 2, 'never bin 0');
  assert.equal(peakIn(s.amp, s.amp.length, s.amp.length + 5), null, 'a range past the end is empty');
  checks += 10;
}

// --- fftNotes: one id per condition, in the order the panel lists them -----------------------
{
  const peak = tonePk(1000, 20.5, 'HANN').p; // 20.5 kHz
  const fine = { samples: 1000, screen: 1000, clipped: false, swing: 4, vdiv: 1, peak, spanHz: 1e5, wireless: false };
  assert.deepEqual(fftNotes(fine), [], 'nothing wrong, no notes');
  for (const [change, ids] of [
    [{ screen: 2000 }, ['partial']],
    [{ screen: 2000, wireless: true }, ['partialLink']],
    [{ wireless: true }, []],
    [{ clipped: true }, ['clipped']],
    [{ swing: 0.25 }, ['small']],
    [{ samples: 63, screen: 63, peak: null }, ['few']],
    [{ peak: { ...peak, withheld: 'low', fewPeriods: true } }, ['low']],
    [{ peak: { ...peak, withheld: 'limit' } }, ['limit']],
    [{ peak: { ...peak, fewPeriods: true } }, ['periods']],
    [{ peak: { ...peak, approxHz: true } }, ['rect']],
    [{ spanHz: 1e4 }, ['beyond']],
    [{ spanHz: 1e4, peak: { ...peak, withheld: 'none' } }, []],
    [{ spanHz: 1e4, screen: 2000, clipped: true, peak: { ...peak, fewPeriods: true, approxHz: true } }, ['partial', 'clipped', 'periods', 'rect', 'beyond']],
  ] as const) {
    assert.deepEqual(fftNotes({ ...fine, ...change }), ids, ids.join() || 'no signal is not "beyond the view"');
  }
  checks += 14;
  // The Wi-Fi case at 2 ms/div: the middle 8 192 of 64 516 samples at 3.2258 MS/s, as the note words its times.
  const xinc = 1 / 3.2258e6;
  assert.deepEqual([fmtTime(8192 * xinc), fmtTime(64516 * xinc)], ['2.54 ms', '20 ms']);
  checks++;
}

// --- fftSpanHz: Auto shows 1000 resolution steps, never past half the sample rate ------------
{
  const at = (samples: number, xinc: number) => spectrumOf({ ch: 0, seq: 1, xinc, xorig: 0, volts: new Float32Array(samples) }, 'HANN');
  const slow = at(62_500, 1 / 6.25e6); // 1 ms/div: 10 ms on screen
  near(fftSpanHz(slow, 'AUTO'), 100_000, 1e-6, 'Auto span for 10 ms at 6.25 MSa/s');
  near(fftSpanHz(slow, 'FULL'), 3.125e6, 1e-6, 'Full span is half the sample rate');
  near(fftSpanHz(at(1000, 1e-6), 'AUTO'), 500_000, 1e-6, 'Auto stops at half the sample rate');
}

// --- peakNear: what a marker reads; nothing above half the sample rate -----------------------
{
  const { s } = tonePk(1000, 20.3, 'HANN'); // 20.3 kHz, resolution 1 kHz
  const on = peakNear(s, 19_500, 1000)!;
  near(on.hz, 20_300, 100, 'a marker next to a peak reads the peak');
  near(on.amp, 1, 0.05, 'and its level');
  assert.equal(peakNear(s, 600_000, 1000), null, 'above half the sample rate there is no value');
  assert.equal(peakNear(s, NaN, 1000), null, 'an unplaced marker reads nothing');
  checks += 2;
  const square = spectrumOf(wave(2000, (i) => ((i % 100) < 50 ? 1 : -1)), 'HANN'); // 10 kHz
  const a = peakNear(square, 10_000, 500)!, b = peakNear(square, 30_000, 500)!;
  near(b.hz - a.hz, 20_000, 50, 'ΔF from the fundamental to the third harmonic');
  near(20 * Math.log10(b.amp / a.amp), -9.5, 0.3, 'their level difference in dB');
}

// --- fmtStable: a reading hovering at a prefix edge keeps its unit and its width --------------
{
  const seq = (vals: number[], unit: string, digits: number) => {
    let exp: number | undefined;
    return vals.map((v) => { const r = fmtStable(v, unit, digits, exp); exp = r.exp; return r.text; });
  };
  assert.deepEqual(seq([1000.2, 999.8, 1000, 951, 940, 1000.1], 'Hz', 5),
    ['1.0002 kHz', '0.9998 kHz', '1.0000 kHz', '0.9510 kHz', '940.00 Hz', '1.0001 kHz']);
  assert.deepEqual(seq([0.1, 0.10004, 1.2, 0, -0.05], 'V', 4), ['100.0 mV', '100.0 mV', '1.200 V', '0.000 V', '-50.00 mV']);
  assert.equal(fmtStable(999.996, 'Hz', 5).text, '1.0000 kHz', 'rounding up to 1000 moves the prefix');
  assert.equal(fmtStable(NaN, 'V', 4, -3).text, '—');
  assert.equal(fmtStable(0, 'V', 4).text, '0.000 V', 'zero on the first call (grounded input, cursors together)');
  assert.equal(fmtStable(2e-7, 's', 4).text, '200.0 ns');
  checks += 6;
}

// --- firmware gating: version compare and the ZT703S DAC limit from 0.21.8 -------------------
for (const [fw, min, want] of [
  ['0.21.9', '0.21.9', true], ['0.21.10', '0.21.9', true], ['0.21.8', '0.21.9', false], ['0.22.0', '0.21.9', true],
  ['0.21.9-dirty', '0.21.9', true], ['', '0.21.9', false], [undefined, '0.21.8', false],
] as const) {
  assert.equal(fwAtLeast(fw, min), want, `fwAtLeast(${fw}, ${min})`);
  checks++;
}
assert.equal(genMaxHz('ZT703S', '0.21.8').SIN, 223_214);
assert.equal(genMaxHz('ZT703S', '0.21.8').POS, 223_214);
assert.equal(genMaxHz('ZT703S', '0.21.8').HALF, 129_000);
assert.equal(genMaxHz('ZT703S', '0.21.7').SIN, 343_999);
assert.equal(genMaxHz('ZT706S', '0.21.9').SIN, 10_000_000);
assert.equal(genMaxHz('ZT703S', undefined).SIN, 343_999, 'unknown firmware keeps the old ceiling');
// fwHas: each feature from its version; below the minimum or unreadable, none.
for (const [fw, f, want] of [
  ['0.21.19', 'qualTrig', true], ['0.22.4', 'qualTrig', true], ['0.21.14', 'qualTrig', false],
  ['0.21.14', 'desktop', true], ['0.21.7', 'desktop', false], ['0.21.4', 'min', true],
  ['0.21.3', 'min', false], ['0.20.9', 'min', false], ['garbage', 'min', false], [undefined, 'desktop', false],
  ['0.22.12', 'v022', true], ['0.22.15', 'v022', true], ['0.23.0', 'v022', true], ['0.22.11', 'v022', false],
  ['0.21.19', 'v022', false], [undefined, 'v022', false],
  ['0.23.7', 'v023', true], ['0.23.10', 'v023', true], ['0.23.6', 'v023', false], ['0.22.20', 'v023', false],
  ['0.23.7', 'rssi', true], ['0.23.6', 'vwarn', false],
] as const) {
  assert.equal(fwHas(fw, f), want, `fwHas(${fw}, ${f})`);
  checks++;
}
// Wireless signal: the meter's own grading (signal_levels.hpp) and the panel's warning (≤ -81 dBm or a stall).
assert.deepEqual(['-60', '-61', '-75', '-76'].map((d) => signalText(+d)), ['-60 dBm (Good)', '-61 dBm (Fair)', '-75 dBm (Fair)', '-76 dBm (Weak)']);
assert.deepEqual([rssiOf('-73,NAN,0', 'wifi'), rssiOf('-73,-58,0', 'ble'), rssiOf('-73,NAN,0', 'ble'), rssiOf('NAN,NAN,0', 'wifi'), rssiOf('', 'wifi')], [-73, -58, null, null, null]);
{
  const poll = (s: typeof SIGNAL_NONE, ...steps: [number | null, number][]) => steps.reduce((x, [dbm, ms]) => nextSignal(x, dbm, ms), s);
  assert.equal(poll(SIGNAL_NONE, [-80, 20]).warn, false, '-80 dBm, in time: no warning');
  assert.equal(poll(SIGNAL_NONE, [-81, 20]).warn, true, '-81 dBm warns');
  assert.equal(poll(SIGNAL_NONE, [-70, 1500]).warn, true, 'a 1.5 s answer is a stall');
  assert.equal(poll(SIGNAL_NONE, [null, Infinity]).warn, true, 'no answer is a stall');
  assert.equal(poll(SIGNAL_NONE, [-73, 20], [null, Infinity]).dbm, -73, 'a lost poll keeps the last level');
  assert.equal(poll(SIGNAL_NONE, [null, 20]).warn, false, 'no level, in time: no warning');
  const bad = poll(SIGNAL_NONE, [-84, 20]);
  assert.equal(poll(bad, [-75, 20]).warn, true, 'one good poll is not recovery');
  assert.equal(poll(bad, [-75, 20], [-75, 20]).warn, false, 'two good polls clear it');
  assert.equal(poll(bad, [-75, 20], [-84, 20], [-75, 20]).warn, true, 'good polls must be consecutive');
  const hidden = { ...bad, hidden: true };
  assert.equal(poll(hidden, [-84, 20], [-86, 20]).hidden, true, 'hidden stays hidden while it lasts');
  const back = poll(hidden, [-75, 20], [-75, 20], [-84, 20]);
  assert.deepEqual([back.warn, back.hidden], [true, false], 'after recovery a new episode shows again');
  checks += 14;
  // The warning's text: the level when there is one, the remedy that fits the link; none hidden, none over USB.
  const weak = { ...SIGNAL_NONE, dbm: -84, warn: true };
  assert.equal(signalWarning(weak, 'wifi'), 'Wi-Fi link unstable (-84 dBm): the panel may freeze or drop. Move the meter closer to the router, or raise Wi-Fi TX power on the meter (Settings → Wireless Module).');
  assert.equal(signalWarning({ ...weak, dbm: null }, 'ble'), 'Bluetooth link unstable: the panel may freeze or drop. Move the meter closer to this computer.');
  assert.equal(signalWarning({ ...weak, dbm: -83 }, 'ble', 'scope'), 'Bluetooth link unstable (-83 dBm): the panel may freeze or drop. Move the scope closer to this computer.', 'FreeHDS');
  assert.deepEqual([signalWarning({ ...weak, hidden: true }, 'wifi'), signalWarning(weak, 'usb'), signalWarning({ ...weak, warn: false }, 'wifi')], [null, null, null]);
  checks += 4;
}
// FreeHDS: VWARN and RSSI in SYST:CAP? DATA turn on upstream's 0.23 meter-warning read and signal poll; nothing else of 0.23.
openHdsCaps('MODEL=HDS25S,FW=0.16.0,DATA=WAVE;MEAS;VWARN;RSSI');
assert.deepEqual([fwHas('0.16.0', 'vwarn'), fwHas('0.16.0', 'rssi'), fwHas('0.16.0', 'v023')], [true, true, false]);
openHdsCaps('MODEL=HDS25S,FW=0.16.0,DATA=WAVE;MEAS');
assert.deepEqual([fwHas('0.16.0', 'vwarn'), fwHas('0.16.0', 'rssi')], [false, false]);
// REF: the scope's references R1-R4; OpenOSC has none at any version.
openHdsCaps('MODEL=HDS25S,FW=0.18.0,DATA=WAVE;MEAS;REF');
assert.ok(fwHas('0.18.0', 'refs'), 'REF in SYST:CAP?');
openHdsCaps(null);
assert.ok(!fwHas('0.23.9', 'refs'), 'not on OpenOSC');
assert.deepEqual(parseRefSetup('CHAN2,5.000e-01,2.000e-04,-1.200e+00,4.000e-01'), { ch: 1, vdiv: 0.5, tb: 2e-4, posDiv: -1.2, pts: null }, 'REF<n>:SETup?');
assert.deepEqual([parseRefSetup('NONE'), parseRefSetup('CHAN3,1,1,0,0'), parseRefSetup('CHAN1,0,1,0,0'), parseRefSetup('CHAN1,1,1,0')], [null, null, null, null], 'SETup? out of shape');
checks += 6;
assert.deepEqual(interleaveBlockers(4 | 8 | 64), ['timebase', 'not CH1 alone', 'generator DAC']);
// Probe picker: 20 and 200 from the 0.22 level only (the firmware refuses them before, -222).
assert.deepEqual(probesFor('0.22.12'), [1, 10, 20, 50, 100, 200, 500, 1000, 10000]);
assert.deepEqual(probesFor('0.21.19'), [1, 10, 50, 100, 500, 1000, 10000]);
assert.deepEqual(probesFor('0.22.11'), probesFor(undefined), '0.22.11 is not the 0.22 level');
checks += 3;
checks += 6;

// --- screenWindow: 10 div around the trigger; untriggered (origin 0 or rounding dust) uses TRIG:POS
{
  const tb = 10; // TIMEBASES[10] = 20 µs/div → 200 µs screen = 2000 samples at 100 MSa/s
  const s = { tb, trig: { src: 1, slope: 'POS', level: 0, nrej: false, pos: 50 } } as const;
  const at = (first: number, end: number) => ({ first, end, start: first, len: end - first });
  assert.deepEqual(screenWindow(65536, 1e-7, -1e-7 * 30000, s), at(29000, 31000), 'triggered at 30000');
  assert.deepEqual(screenWindow(65536, 1e-7, 0, s), at(31768, 33768), 'untriggered: record centre');
  assert.deepEqual(screenWindow(65536, 1e-7, -1e-21, s), at(31768, 33768), 'origin rounding dust is untriggered');
  // Bench 0.30.0: a stopped record viewed at a slower timebase: all of it, at its place on the longer screen.
  const rounded = (w: ReturnType<typeof screenWindow>) => [w.first, w.end, Math.round(w.start * 1e6) / 1e6, Math.round(w.len * 1e6) / 1e6];
  assert.deepEqual(rounded(screenWindow(1000, 1e-7, 0, s)), [0, 1000, -500, 2000], 'record shorter than the screen: centred, untriggered');
  assert.deepEqual(rounded(screenWindow(1000, 1e-7, -1e-7 * 300, s)), [0, 1000, -700, 2000], 'record shorter than the screen: its trigger at TRIG:POS');
  // Bench, 0.30.0: Single at 500 µs/div (620 ns a sample), then 100 ns/div: 1.6 samples on a 1 µs screen.
  const z = screenWindow(262144, 6.2e-7, -6.2e-7 * 100000, { ...s, tb: TIMEBASES.indexOf(1e-7) });
  assert.deepEqual([z.first, z.end], [99999, 100002], 'sparse: the samples around the screen, one past each edge');
  assert.ok(Math.abs(z.start - (100000 - 0.5 * 1e-6 / 6.2e-7)) < 1e-9 && Math.abs(z.len * 6.2e-7 - 1e-6) < 1e-15, 'sparse: the screen is exactly 1 µs, centred on the trigger');
  checks += 7;
}

// --- triggered: a Single stopped under Roll settings keeps its trigger (bench 0.30.0); a rolling record has none
{
  const f = (first: number, xorig: number) => ({ ch: 0, seq: 1, xinc: 1e-7, xorig, volts: new Float32Array(4), win: { first, end: first + 4, interval: 1e-7, start: first, len: 4 } }) as Frame;
  assert.equal(triggered(f(0, -1e-7 * 300)), true, 'whole record, trigger at sample 300');
  assert.equal(triggered(f(200, -1e-7 * 100)), true, 'a window from sample 200, trigger at 300');
  assert.equal(triggered(f(0, 0)), false, 'untriggered (a rolling record): origin 0');
  assert.equal(triggered(f(0, -1e-21)), false, 'origin rounding dust is untriggered');
  assert.equal(triggered({ ...f(0, -1e-5), win: undefined }), false, 'no window: taken as untriggered');
  checks += 5;
}

// --- parseFrame: WAV:FRAM? block with a STR channel and a PEAK channel (bytes may be 0x0a) -----
{
  const enc = new TextEncoder();
  const head = enc.encode('42,2\nCHAN1,0,0,3,1,1e-6,-2e-6,0,0.1,0,128\nCHAN2,0,1,2,1,2e-6,0,0,0.5,-28,128\n');
  const data = Uint8Array.from([128, 138, 10, /* CH2 pairs */ 10, 120, 100, 110]);
  const fr = parseFrame(Uint8Array.from([...head, ...data]));
  assert.equal(fr.length, 2);
  assert.deepEqual([fr[0].ch, fr[0].seq, fr[0].xinc, fr[0].xorig], [0, 42, 1e-6, -2e-6]);
  assert.deepEqual([...fr[0].volts].map((v) => +v.toFixed(3)), [0, 1, -11.8]);
  assert.equal(fr[0].lo, undefined, 'STR frame has no envelope');
  assert.deepEqual([...fr[1].lo!], [-45, 0], 'PEAK min: (code − 128 − (−28)) × 0.5');
  assert.deepEqual([...fr[1].hi!], [10, 5]);
  assert.deepEqual([...fr[1].volts], [-17.5, 2.5], 'PEAK volts = bucket midpoint');
  assert.throws(() => parseFrame(Uint8Array.from([...head, 1, 2])), /cut short/);
  checks += 7;
}

// --- parseMeas: WAV:MEAS? field order; NAN stays NaN ----------------------------------------
{
  const m = parseMeas('1000,3.3,1.8,0.001,0.99,0,3.3,1.5,30,10,NAN,1000.2,3.28,3.29,0.01,1,EDGE')!;
  assert.deepEqual([m.freq, m.vpp, m.rms, m.period, m.mean, m.min, m.max, m.acRms, m.duty, m.edges], [1000, 3.3, 1.8, 0.001, 0.99, 0, 3.3, 1.5, 30, 10]);
  assert.deepEqual([m.amp, m.top, m.base, m.clipped, m.src], [3.28, 3.29, 0.01, true, 'EDGE']);
  assert.ok(Number.isNaN(parseMeas('NAN,1,1,NAN,0,0,0,0,NAN,0,NAN,NAN,NAN,NAN,NAN,0,NONE')!.freq));
  assert.equal(parseMeas('NAN'), null, 'a failed query (-230) gives no readouts');
  // 0.22.0 (#171): CNT? is an approximate count, marked like SPEC; CNT is exact.
  assert.equal(parseMeas('1000,1,1,0.001,0,0,1,1,50,10,NAN,1000,1,1,0,0,CNT?\n')!.src, 'CNT?', 'CNT? survives parsing');
  assert.deepEqual(['SPEC', 'CNT?', 'CNT', 'EDGE', 'NONE', 'HOST'].map(approxFreq), [true, true, false, false, false, false]);
  checks += 2;
  checks += 4;
}

// --- DEC:RES? (18 fields, scpi/decode.cpp) and DEC:DATA? CSV (columns by name, csv_stream.cpp) --------
{
  const r = parseDecRes('done,UART,2,1,3,0,0,4096,4096,7,812,123456789,32768,0x0BADF00D,0x12345678,100000000,1,5')!;
  assert.deepEqual(r, { status: 'done', protocol: 'UART', events: 2, lost: 1, dropped: 3, revision: 5 });
  for (const bad of ['-230', '0', '', 'done,UART,2,1,3,0,0,4096,4096,7,812,123456789,32768,0x0BADF00D,0x12345678,100000000,1']) {
    assert.equal(parseDecRes(bad), null, `DEC:RES? "${bad}" is no result`);
  }
  checks += 5;

  const head = 'event_index,group,cont,group_last,start_sample,end_sample,start_s,end_s,time_ref,protocol,kind,status,flags,flags_hex,id_hex,id_bits,lin_pid_hex,rw,element_bits,element_count,data_hex,data_ascii,crc_model';
  const uart = [
    '# format=openosc-decode-events-csv-v2', '# protocol=uart', '# decode_status=done', '# events=3', head,
    '0,0,0,1,100,200,-0.000001000000,0.000000500000,trigger,uart,uart_data,ok,,0x0000,,,,,8,1,48,"H",',
    '1,1,0,1,300,400,0.000002000000,0.000003000000,trigger,uart,uart_data,ok,PARITY|FRAMING,0x0180,,,,,8,1,69,"i",',
    '2,2,0,1,500,600,0.000004000000,0.000005000000,trigger,uart,uart_data,ok,,0x0000,,,,,8,3,2C 22 5C,",""\\\\",',
  ].join('\r\n') + '\r\n';
  assert.deepEqual(parseDecCsv(uart).map((e) => [e.start, e.kind, e.hex, e.ascii, e.flags]), [
    [-0.000001, 'uart_data', '48', 'H', ''], [0.000002, 'uart_data', '69', 'i', 'PARITY|FRAMING'],
    [0.000004, 'uart_data', '2C 22 5C', ',"\\\\', ''],
  ], 'rows by column name; a quoted field keeps its comma and its doubled quote');
  const dmx = parseDecCsv(['# format=openosc-decode-events-csv-v3', `kind,start_s,flags,data_hex,data_ascii,dmx_first_slot,dmx_slots,break_s,mab_s`,
    'dmx_packet,0.5,,00 FF,,1,2,0.000092,0.000012', ''].join('\n'));
  assert.deepEqual(dmx.map((e) => [e.start, e.kind, e.hex, e.ascii]), [[0.5, 'dmx_packet', '00 FF', '']], 'v3 (more columns, another order) by name, LF endings');
  assert.deepEqual(parseDecCsv('# events=0\r\n' + head + '\r\n'), [], 'no events: header only');
  // id_hex (0.23: address, ROM command, LED or PHY number; firmware csv_stream.cpp): empty for UART.
  const modbus = [head, '0,0,0,1,100,900,0.0001,0.0009,trigger,modbus,modbus_frame,ok,,0x0000,11,,,,8,6,03 00 6B 00 03,,crc16_modbus'].join('\n');
  assert.deepEqual(parseDecCsv(modbus).map((e) => [e.kind, e.id, e.hex]), [['modbus_frame', '11', '03 00 6B 00 03']], 'a Modbus frame keeps its address');
  assert.deepEqual(parseDecCsv(uart).map((e) => e.id), ['', '', ''], 'UART rows have no ID');
  checks += 5;
}

// --- trigDiff: the meter refuses (-222) a band end that crosses the other (measured 0.21.19). Replaying the
// commands on that rule, every move must end at the target with no refusal. EDGE:LEV never in a band type.
{
  const T0 = useDev.getState().scope.trig;
  const at = (type: TrigType, lvLow: number, lvHigh: number) => ({ ...T0, type, lvLow, lvHigh });
  const replay = (from: { lvLow: number; lvHigh: number }, cmds: string[]) => {
    const band = { low: from.lvLow, high: from.lvHigh };
    for (const c of cmds) {
      const [, end, v] = c.match(/^TRIG:LEV:(LOW|HIGH) (\S+)$/) ?? [];
      if (!end) continue;
      if (end === 'LOW' ? +v > band.high : +v < band.low) assert.fail(`-222: ${c} with band ${band.low}..${band.high} (${cmds.join(' | ')})`);
      band[end === 'LOW' ? 'low' : 'high'] = +v;
    }
    return [band.low, band.high];
  };
  for (const [what, from, to] of [
    ['up past the old high', [0.5, 1], [1.5, 2]], ['down past the old low', [1.5, 2], [0.5, 1]],
    ['widen', [1, 1.5], [0.5, 2]], ['narrow', [0.5, 2], [1, 1.5]], ['high only', [0.5, 1], [0.5, 3]], ['low only', [0.5, 1], [0.8, 1]],
  ] as const) {
    for (const type of ['RUNT', 'SLOP'] as const) {
      const cmds = trigDiff(at(type, ...from), at(type, ...to), true);
      assert.deepEqual(replay({ lvLow: from[0], lvHigh: from[1] }, cmds), [...to], `${type} band ${what}`);
      assert.ok(!cmds.some((c) => c.startsWith('TRIG:EDGE:LEV')), `${type}: no EDGE:LEV for a band`);
      checks += 2;
    }
  }
  assert.deepEqual(trigDiff(at('RUNT', 0.5, 1), at('RUNT', 0.5, 1), true), [], 'unchanged band sends nothing');
  // The deciding level (firmware docs/SCOPE_TRIGGERS.md): runt + low, runt − high, rise high, fall low.
  assert.deepEqual((['RUNT', 'SLOP'] as const).flatMap((type) => (['POS', 'NEG'] as const).map((slope) => decidesHigh({ type, slope }))), [false, true, true, false]);
  // A type change goes first; Pulse keeps the single level.
  assert.deepEqual(trigDiff(at('EDGE', 0, 0), { ...at('PULS', 0, 0), when: 'LESS', level: 2 }, true), ['TRIG:MODE PULS', 'TRIG:WHEN LESS', 'TRIG:EDGE:LEV 2']);
  // Older firmware: whatever the store says, only the Edge settings go out.
  assert.deepEqual(trigDiff(at('EDGE', 0, 0), { ...at('RUNT', 0.5, 1), when: 'ANY', tUpp: 2e-6, level: 1 }, false), ['TRIG:EDGE:LEV 1']);
  checks += 4;
}

// --- genDiff: SOUR:FUNC must never be sent while the frequency is over the new shape's limit
{
  const g = useDev.getState().gen;
  assert.deepEqual(genDiff({ ...g, shape: 'SQU', freq: 1e6 }, { ...g, shape: 'SIN', freq: 343_999 }, 'ZT703S'), ['SOUR:FREQ 343999', 'SOUR:FUNC SINusoid']);
  assert.deepEqual(genDiff({ ...g, shape: 'SIN', freq: 1e3 }, { ...g, shape: 'SQU', freq: 5e5 }, 'ZT703S'), ['SOUR:FUNC SQUare', 'SOUR:FREQ 500000']);
  // ZT706S: lower amplitude before the shape/frequency change, higher after; no DAC level commands.
  assert.deepEqual(genDiff({ ...g, amp: 5, freq: 1e3 }, { ...g, amp: 3, freq: 8e6 }, 'ZT706S'), ['SOUR:VOLT 3.0', 'SOUR:FREQ 8000000']);
  assert.deepEqual(genDiff({ ...g, amp: 3, freq: 8e6 }, { ...g, amp: 5, freq: 1e3 }, 'ZT706S'), ['SOUR:FREQ 1000', 'SOUR:VOLT 5.0']);
  assert.deepEqual(genDiff(g, { ...g, low: 100, out: true }, 'ZT706S'), ['OUTP ON']);
  assert.deepEqual(genDiff(g, { ...g, low: 100, out: true }, 'ZT703S'), ['SOUR:LEV:LOW 100', 'OUTP ON']);
  checks += 6;
}

// --- Bode re-range: one step up on clipping, straight down when tiny, else exactly unchanged ---
{
  const sine = (amp: number) => frame(0, 1000, 1e-5, (t) => amp * Math.sin(2 * Math.PI * 1000 * t));
  const steps = VDIV_MV.map((m) => m / 1000), i1v = steps.indexOf(1);
  assert.deepEqual(rerange([sine(4.5), sine(0.5), sine(2)], [1, 1, 1.0000001], [1, 1, 1]), [steps[i1v + 1], steps[i1v - 1], 1.0000001]);
  // A tiny channel lands in one call where one-step walking would end (≥ 1.5 div p-p, or 20 mV/div).
  for (const amp of [0.0001, 0.004, 0.017, 0.051, 0.13, 0.31, 0.7]) {
    let i = i1v;
    while (i > 0 && (2 * amp) / steps[i] < 1.5) i--;
    assert.deepEqual(rerange([sine(amp)], [1], [1]), [steps[i]], `${amp} V from 1 V/div`);
  }
  // Under one 8-bit code a signal reads flat: at 5 V/div (0.2 V codes) that is not proof of silence, so
  // the jump goes only where one code would show (0.1 V/div), not on to 20 mV where it could clip.
  const flat = { ...sine(0), scale: { yinc: 0.2, zero: 0, yref: 128 } };
  assert.deepEqual(rerange([flat], [5], [1]), [0.1]);
  // Tiny but offset (0.1 V DC): never down into a range its peak would clip, or it steps back up for ever.
  const offset = frame(0, 1000, 1e-5, (t) => 0.1 + 0.01 * Math.sin(2 * Math.PI * 1000 * t));
  assert.deepEqual([rerange([offset], [1], [1]), rerange([offset], [0.04], [1])], [[0.04], [0.04]]);
  checks += 4;
}

// --- Bode restore covers everything the sweep touches on the scope -------------------------
{
  const head = (c: string) => c.split(' ')[0];
  const touched = new Set([...sweepScope(true), ...pointCmds(1000, 1e-3), 'CHAN1:SCAL 1', 'CHAN2:SCAL 1'].map(head).filter((h) => !h.startsWith('SOUR') && h !== 'RUN'));
  assert.deepEqual(pointCmds(1000, 1e-3, 1e-3), ['SOUR:FREQ 1000'], 'an unchanged timebase is not sent again');
  checks++;
  const saved = {
    tb: '0.001', hoff: '0', swe: 'NORMal', stat: 'STOP', src: 'CHAN2', d1: '1', d2: '0',
    s1: '0.5', s2: '2', o1: '0.1', o2: '-0.4', p1: '10', p2: '1', c1: 'DC', c2: 'GND', roll: '1', mdep: '2.58048e+5',
    slope: 'NEG', nrej: '1', lev: '1.44375e+0', mode: 'RUNT', pos: '0', int: 'AUTO',
  };
  const restore = scopeRestore(saved);
  // ACQ:MDEP? is the planned length: 258 048 sent back would select 512K (measured), so snap it.
  assert.ok(restore.includes('ACQ:MDEP 262144') && restore.includes('ACQ:ROLL ON') && restore.includes('CHAN1:COUP DC') && restore.includes('CHAN2:COUP GND'), restore.join('; '));
  const at = (h: string) => restore.findIndex((c) => c.startsWith(h));
  assert.ok(at('ACQ:MDEP') > at('CHAN1:DISP') && at('ACQ:MDEP') > at('CHAN2:DISP'), 'depth restored after the channels');
  assert.ok(!scopeRestore({ ...saved, c1: '', mdep: 'NAN' }).some((c) => c.startsWith('CHAN1:COUP') || c.startsWith('ACQ:MDEP')), 'unreported coupling/depth skipped');
  assert.ok(sweepScope(true).indexOf('ACQ:MDEP 32768') > sweepScope(true).indexOf('CHAN2:DISP ON'), 'sweep: 32 768 per channel of two = the 64K budget, the smallest');
  // ACQ:MDEP is per enabled channel (firmware RecordBudget::covering): 2 channels on a 64K budget report 32 768.
  const two = (mdep: string) => scopeRestore({ ...saved, d2: '1', mdep }).find((c) => c.startsWith('ACQ:MDEP'));
  assert.deepEqual([two('3.2768e+4'), two('1.26976e+5'), two('2.58048e+5')], ['ACQ:MDEP 32768', 'ACQ:MDEP 131072', 'ACQ:MDEP 262144']);
  checks += 5;
  for (const h of touched) assert.ok(restore.some((c) => head(c) === h), `restore misses ${h}`);
  assert.ok(restore.includes('TRIG:SWE NORM') && restore.includes('TRIG:EDGE:SOUR CHAN2') && restore.at(-1) === 'STOP', restore.join('; '));
  assert.ok(scopeRestore({ ...saved, swe: 'SINGle', stat: 'WAIT' }).at(-1) === 'SING', 'single is restored with SING');
  assert.ok(!scopeRestore({ ...saved, s1: '' }).some((c) => c.startsWith('CHAN1:SCAL')), 'missing value is skipped');
  checks += 4;
  // The trigger type: Edge before any channel change, the user's type back only after the channels and the
  // level (in Runt/Rise-fall a V/div or offset change clamps the band's other level to the screen).
  const sweep = sweepScope(true), first = (list: string[], re: RegExp) => list.findIndex((c) => re.test(c));
  const last = (list: string[], re: RegExp) => list.findLastIndex((c) => re.test(c));
  assert.ok(first(sweep, /^TRIG:MODE EDGE$/) === 0 && first(sweep, /^CHAN\d:(SCAL|OFFS)/) > 0, `sweep: Edge first (${sweep.join('; ')})`);
  assert.ok(!sweepScope(false).some((c) => c.startsWith('TRIG:MODE')), 'older firmware: no TRIG:MODE');
  assert.ok(sweep.includes('TRIG:EDGE:LEV 0') && sweep.includes('TRIG:EDGE:SLOP POS') && sweep.includes('TRIG:EDGE:NREJ OFF'), 'an edge the AC sine always crosses');
  const lev = first(restore, /^TRIG:EDGE:LEV /), mode = first(restore, /^TRIG:MODE /);
  assert.ok(lev > last(restore, /^CHAN\d:(SCAL|OFFS|PROB)/) && mode > lev, `restore: channels, then level, then type (${restore.join('; ')})`);
  assert.ok(restore.includes('TRIG:EDGE:LEV 1.44375') && restore.includes('TRIG:MODE RUNT') && restore.includes('TRIG:EDGE:SLOP NEG') && restore.includes('TRIG:EDGE:NREJ ON'));
  assert.ok(!scopeRestore({ ...saved, mode: '' }).some((c) => c.startsWith('TRIG:MODE')), 'no type read (older firmware): none restored');
  checks += 6;
}

// --- unsavedData: the reload/close guard fires exactly when a log or Bode result would be lost
const s0 = useDev.getInitialState();
for (const [s, want, what] of [
  [s0, false, 'fresh state'],
  [{ ...s0, logging: true }, false, 'logging armed, no rows yet'],
  [{ ...s0, dstats: { ...s0.dstats, n: 1 } }, true, 'DMM recorded readings'],
  [{ ...s0, bode: { ...s0.bode, running: true } }, true, 'Bode sweep running'],
  [{ ...s0, bode: { ...s0.bode, points: [{ f: 1, db: 0, ph: 0 }] } }, true, 'Bode result'],
] as const) {
  assert.equal(unsavedData(s), want, `unsavedData: ${what}`);
  checks++;
}

// --- Recording: chunked columns, one NaN entry per gap, `gen` moves on clear and load ------------
{
  const r = new Recording();
  for (let i = 0; i < 1500; i++) r.push(1000 + i, i % 7);
  assert.equal(r.gap(2500), true, 'a gap after a value');
  assert.equal(r.gap(2501), false, 'never two gaps in a row');
  r.push(2400, 5); // the clock stepped back
  assert.deepEqual([r.length, r.valid, r.chunks.length], [1502, 1501, 2], 'across a chunk boundary');
  assert.ok(Number.isNaN(r.v(1500)) && r.t(1500) === 2500 && r.v(1499) === 1499 % 7, 'the gap is one entry, no repeated value');
  assert.equal(r.t(1501), 2500, 'a timestamp never goes back');
  const g = r.gen;
  const copy = new Recording();
  copy.load([r.chunk(0), r.chunk(1)]);
  assert.deepEqual([copy.length, copy.valid, copy.t(1501), copy.v(1023), copy.v(1024)], [r.length, r.valid, 2500, 1023 % 7, 1024 % 7], 'chunk export → load round trip');
  assert.ok(Number.isNaN(copy.v(1500)) && copy.gen !== 0, 'load keeps gaps and moves gen');
  assert.equal(r.chunk(1).t.length, 1502 - 1024, 'the tail is saved at its length');
  r.clear();
  assert.deepEqual([r.length, r.valid, r.chunks.length, r.gen !== g], [0, 0, 0, true], 'clear empties and moves gen');
  assert.equal(REC_MAX, 1_800_000);
  checks += 9;
}

// --- CSV parts: header once, one row per reading, no row for a break, columns as before --------
{
  const r = new Recording();
  r.push(0, 1.5); r.push(1, 1.25); r.gap(2); r.push(3, 2);
  const csv = r.csvParts('DC Voltage', 'V').join('');
  assert.equal(csv, 'time,function,value,unit\n1970-01-01T00:00:00.000Z,DC Voltage,1.5,V\n1970-01-01T00:00:01.000Z,DC Voltage,1.25,V\n1970-01-01T00:00:03.000Z,DC Voltage,2,V\n');
  checks++;
}

// --- flushPlan: what a flush writes; a wrong plan corrupts the saved copy silently ---------------
{
  const plan = (saved: { gen: number; length: number }, gen: number, length: number, valid = length) => flushPlan(saved, { gen, length, valid });
  for (const [got, want, what] of [
    [plan({ gen: 1, length: 0 }, 1, 10), { clear: false, from: 0 }, 'first flush'],
    [plan({ gen: 1, length: 10 }, 1, 20), { clear: false, from: 0 }, 'append within the tail rewrites it'],
    [plan({ gen: 1, length: 1000 }, 1, 1030), { clear: false, from: 0 }, 'a tail sealed since the last flush is written once more'],
    [plan({ gen: 1, length: 1024 }, 1, 1030), { clear: false, from: 1 }, 'a chunk saved full is not rewritten'],
    [plan({ gen: 1, length: 3000 }, 2, 5), { clear: true, from: 0 }, 'clear then refill: old chunks must not survive'],
    [plan({ gen: 1, length: 3000 }, 2, 0, 0), { clear: true, from: null }, 'empty recording clears storage'],
    [plan({ gen: 1, length: 3000 }, 1, 3, 0), { clear: true, from: null }, 'no valid reading counts as empty'],
    [plan({ gen: 2, length: 0 }, 2, 0, 0), null, 'nothing saved, nothing recorded'],
    [plan({ gen: 1, length: 30 }, 1, 30), null, 'nothing changed'],
    [plan({ gen: 7, length: 1502 }, 7, 1502), null, 'just loaded'],
  ] as const) {
    assert.deepEqual(got, want, `flushPlan: ${what}`);
    checks++;
  }
}

// --- decimate: each column's real min and max at their own times; a gap breaks the line ----------
{
  const rec = (vals: number[], dt = 1) => { const r = new Recording(); vals.forEach((v, i) => (Number.isNaN(v) ? r.gap(i * dt) : r.push(i * dt, v))); return r; };
  const pairs = (d: { t: number[]; v: (number | null)[] }) => d.t.map((t, i) => [t, d.v[i]]);
  assert.deepEqual(pairs(decimate(rec([1, 2, 3, 4, 5]), 0, 10, 1200)), [[0, 1], [1, 2], [2, 3], [3, 4], [4, 5]], 'sparse columns are the readings as they are');
  assert.deepEqual(pairs(decimate(rec([1, 2, NaN, 3]), 0, 10, 1200)), [[0, 1], [1, 2], [2, 2], [2, null], [3, 3]], 'a gap: the held value to its time, then a break');
  const spike = Array.from({ length: 10000 }, (_, i) => (i === 5000 ? 9 : i === 7000 ? -4 : 1));
  const wide = decimate(rec(spike), 0, 10000, 10);
  assert.ok(wide.t.length <= 20 && wide.v.includes(9) && wide.v.includes(-4), 'a spike survives a wide column');
  assert.equal(wide.t[wide.v.indexOf(9)], 5000, 'at its own time');
  const desc = decimate(rec([5, 9, 1, 3]), 0, 4, 1);
  assert.deepEqual(pairs(desc), [[1, 9], [2, 1]], 'min and max in time order');
  const gapWide = decimate(rec([...Array(500).fill(1), NaN, ...Array(499).fill(2)]), 0, 1000, 1);
  assert.deepEqual(pairs(gapWide), [[0, 1], [500, 1], [500, null], [999, 2]], 'a gap inside a wide column breaks it');
  assert.deepEqual(decimate(rec([1, 2, 3, 4, 5, 6]), 2.5, 4.5, 1200).t, [2, 3, 4], 'the reading held into the window is included');
  assert.deepEqual(decimate(new Recording(), 0, 10).t, [], 'empty');
  assert.deepEqual(decimate(rec([1, NaN, 2, NaN, 3, NaN, 4]), 0, 6, 1200).gaps, [1, 3, 5], 'a marker per gap in sparse columns');
  assert.deepEqual(decimate(rec([...Array(300).fill(1), NaN, 1, NaN, ...Array(300).fill(1)]), 0, 600, 2).gaps, [300], 'one marker per wide column, at its first gap');
  checks += 10;

  // The block-summary path equals a plain per-column scan, gaps and ties included.
  const columnPoints = (r: Recording, idx: number[]) => {
    const vals = idx.filter((i) => !Number.isNaN(r.v(i))), gaps = idx.filter((i) => Number.isNaN(r.v(i)));
    const pts: [number, number | null][] = [];
    if (vals.length) {
      const lo = vals.reduce((a, i) => (r.v(i) < r.v(a) ? i : a)), hi = vals.reduce((a, i) => (r.v(i) >= r.v(a) ? i : a));
      pts.push([r.t(lo), r.v(lo)]);
      if (hi !== lo) pts.push([r.t(hi), r.v(hi)]);
      if (r.t(hi) < r.t(lo)) pts.reverse();
    }
    for (const g of new Set([gaps[0], gaps.at(-1)].filter((g) => g !== undefined))) {
      if (g > 0 && !Number.isNaN(r.v(g - 1))) pts.push([r.t(g), r.v(g - 1)]);
      pts.push([r.t(g), null]);
    }
    return pts.sort((p, q) => p[0] - q[0]);
  };
  const naive = (r: Recording, x0: number, x1: number, cols: number) => {
    const w = x1 > x0 ? (x1 - x0) / cols : 1, byCol = new Map<number, number[]>();
    let i0 = 0;
    while (i0 + 1 < r.length && r.t(i0 + 1) <= x0) i0++;
    for (let i = i0; i < r.length && r.t(i) <= x1; i++) {
      const c = Math.floor((r.t(i) - x0) / w);
      if (!byCol.has(c)) byCol.set(c, []);
      byCol.get(c)!.push(i);
    }
    return [...byCol.values()].flatMap((idx) => columnPoints(r, idx));
  };
  let seed = 7;
  const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
  const r = new Recording();
  for (let i = 0; i < 200_000; i++) (rnd() < 0.001 ? r.gap(i / 3) : r.push(i / 3, Math.round(rnd() * 50) / 10));
  for (const [x0, x1, cols] of [[0, r.t(r.length - 1), 1200], [100, 5000, 300], [-50, 70_000, 7], [20_000, 20_010, 1200], [1234.5, 60_000, 1200]]) {
    assert.deepEqual(pairs(decimate(r, x0, x1, cols)), naive(r, x0, x1, cols), `summary path = plain scan for [${x0}, ${x1}] / ${cols}`);
    checks++;
  }
}

// --- decimate cost: a week at the limit reads block summaries, not every reading. A ratio, not a
// time, so a slow CI runner can't fail it (measured 4×; with the summary path off it is below 1×).
{
  const r = new Recording();
  for (let i = 0; i < REC_MAX; i++) (i % 9000 === 0 ? r.gap(i / 3) : r.push(i / 3, Math.sin(i / 1e4)));
  const x1 = r.t(r.length - 1), cols = 1200, w = x1 / cols;
  const rawScan = () => {
    const lo = new Float64Array(cols + 1).fill(Infinity), hi = new Float64Array(cols + 1).fill(-Infinity);
    for (const ch of r.chunks) for (let j = 0; j < ch.t.length; j++) { const c = Math.floor(ch.t[j] / w), v = ch.v[j]; if (v < lo[c]) lo[c] = v; if (v >= hi[c]) hi[c] = v; }
    return lo;
  };
  const median = (f: () => unknown) => {
    const ms: number[] = [];
    for (let k = 0; k < 15; k++) { const s = performance.now(); f(); ms.push(performance.now() - s); }
    return ms.sort((a, b) => a - b)[7];
  };
  const fast = median(() => decimate(r, 0, x1, cols)), raw = median(rawScan);
  assert.ok(raw / fast >= 2, `decimate ${fast.toFixed(2)} ms vs raw scan ${raw.toFixed(2)} ms`);
  checks++;
}

// --- dmmLimits: what the meter can read, so a typed trigger or chart value it never shows is refused.
// Sources: firmware TypeK, DiodeScale, the display counts; the top range from the meter ---
for (const [args, want] of [
  [['VDC', 1000, 25000, null, false, false], [-1000, 1000]],
  [['VAC', 750, 25000, null, false, false], [0, 750]],
  [['MADC', 0.25, 25000, null, false, false], [-0.25, 0.25]],
  [['RES', 250e6, 25000, null, false, false], [0, 250e6]],
  [['RES', null, 25000, null, false, false], [0, Infinity]], // a recorded function: top range not known
  [['CONT', null, 25000, null, false, false], [0, 250]],
  [['CONT', null, 66000, null, false, false], [0, 660]],
  [['DIOD', null, 25000, null, false, false], [0, 3.3]],
  [['TEMP', null, 25000, null, false, false], [-270, 1372]],
  [['TEMP', null, 25000, null, true, false], [-454, 2501.6]],
  [['TEMP', null, 25000, 'J', false, false], [-210, 1200]],
  [['TEMP', null, 25000, 'B', false, false], [250, 1820]],
  [['VAC', 750, 25000, null, false, true], [-750, 750]], // REL: a difference either way
  [['TEMP', null, 25000, null, false, true], [-1642, 1642]],
] as const) {
  const got = dmmLimits(...(args as unknown as Parameters<typeof dmmLimits>));
  assert.ok(Math.abs(got[0] - want[0]) < 1e-9 || got[0] === want[0], `dmmLimits(${args}) lo ${got[0]}`);
  assert.ok(Math.abs(got[1] - want[1]) < 1e-9 || got[1] === want[1], `dmmLimits(${args}) hi ${got[1]}`);
  checks++;
}

// --- prefs: what a reload restores. A value this build doesn't offer (an old build's, a hand edit)
// is dropped, never handed to a view that would draw or sweep with it ---
{
  const good = {
    cursors: 'TV', fftWin: 'BLACK', fftScale: 'LIN', fftSpan: 'FULL', scopeFolds: ['acq', 'ch1'], trendWin: 600,
    trendY: { key: 'VDC V', lo: -1, hi: 2.5 }, bode: { start: 25, stop: 40_000, custom: true, ppd: 20, count: 50 },
  };
  assert.deepEqual(parsePrefs(JSON.stringify(good)), { ...good, scopeFolds: ['ch1', 'acq'] }, 'prefs round trip');
  checks++;
  for (const raw of [null, '', 'not json', '42', 'null', '[]']) {
    assert.deepEqual(parsePrefs(raw), {}, `parsePrefs(${raw})`);
    checks++;
  }
  const bad = {
    cursors: 'X', fftWin: 'KAISER', fftScale: 'dB', fftSpan: 'HALF', scopeFolds: ['math'], trendWin: 30,
    trendY: { key: 'VDC V', lo: 2, hi: 1 },
  };
  assert.deepEqual(parsePrefs(JSON.stringify(bad)), { scopeFolds: [] }, 'values this build does not offer are dropped');
  checks++;
  assert.deepEqual(parsePrefs('{"trendY":null}'), { trendY: null }, 'a cleared manual Y stays cleared');
  checks++;
  for (const bode of [
    { ...good.bode, start: 0.5 }, // below 1 Hz
    { ...good.bode, stop: 25 }, // Start ≥ Stop
    { ...good.bode, custom: false }, // 25 Hz is no preset Start
    { ...good.bode, ppd: 7 },
    { ...good.bode, count: 1000 },
    { ...good.bode, stop: '40000' },
  ]) {
    assert.equal(parsePrefs(JSON.stringify({ bode })).bode, undefined, `bode ${JSON.stringify(bode)}`);
    checks++;
  }
}

// --- themes: a saved choice is trusted only if it names a theme. A token a theme forgets silently
// shows the default dark colour there, and a literal colour in a component ignores every theme ---
{
  for (const [saved, id] of [
    ['dark', 'dark'], ['carbon', 'carbon'], ['datasheet', 'datasheet'], ['frontpanel', 'frontpanel'],
    ['system', 'system'], [null, 'system'], ['', 'system'], ['solarized', 'system'], ['constructor', 'system'],
  ] as const) {
    assert.equal(initialTheme(saved), id, `initialTheme(${saved})`);
    checks++;
  }
  // System follows the OS; an explicit pick ignores it.
  for (const [choice, osDark, id] of [
    ['system', true, 'dark'], ['system', false, 'datasheet'], ['carbon', false, 'carbon'], ['datasheet', true, 'datasheet'],
  ] as const) {
    assert.equal(resolveTheme(choice, osDark), id, `resolveTheme(${choice}, ${osDark})`);
    checks++;
  }
  const src = new URL('../src/', import.meta.url);
  const css = readFileSync(new URL('index.css', src), 'utf8');
  const block = (head: string) => css.split(`\n${head} {`)[1]?.split('\n}')[0] ?? '';
  const tokens = (head: string) => [...block(head).matchAll(/(--(?:color|glow|trig)-[\w-]+):/g)].map((m) => m[1]).sort();
  const base = tokens('@theme static');
  assert.ok(base.includes('--color-plot') && base.includes('--glow-text') && base.includes('--trig-alpha'), `default theme tokens: ${base}`);
  for (const { id } of THEMES.slice(1)) {
    assert.deepEqual(tokens(`[data-theme='${id}']`), base, `theme ${id} defines exactly the default's tokens`);
    checks++;
  }
  // WCAG contrast of text on its background, for pairs that were once unreadable or look alike.
  const lum = (hex: string) => {
    const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255)
      .map((v) => (v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4));
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  };
  const contrast = (a: string, b: string) => {
    const [hi, lo] = [lum(a), lum(b)].sort((x, y) => y - x);
    return (hi + 0.05) / (lo + 0.05);
  };
  for (const { id } of THEMES) {
    const body = block(id === 'dark' ? '@theme static' : `[data-theme='${id}']`);
    const of = (name: string) => body.match(new RegExp(`--color-${name}: (#[0-9a-f]{6});`))?.[1] ?? assert.fail(`${id}: no #rrggbb --color-${name}`);
    for (const [text, on] of [['on-border', 'border'], ['command', 'panel'], ['muted', 'plot']] as const) {
      const ratio = contrast(of(text), of(on));
      assert.ok(ratio >= 4.5, `${id}: ${text} on ${on} is ${ratio.toFixed(2)}:1`);
      checks++;
    }
    assert.notEqual(of('command'), of('fg'), `${id}: sent console commands stand apart from replies`);
    checks++;
  }
  // bg-black stays allowed: dialog backdrops and the device screenshot are the same in every theme.
  const hues = 'slate|gray|zinc|neutral|stone|red|orange|amber|yellow|lime|green|emerald|teal|cyan|sky|blue|indigo|violet|purple|fuchsia|pink|rose';
  const utils = 'text|border(?:-[trblxyse])?|ring|outline|fill|stroke|shadow|accent|caret|decoration|divide|placeholder|from|via|to';
  const literal = new RegExp([
    '#(?:[0-9a-fA-F]{8}|[0-9a-fA-F]{6}|[0-9a-fA-F]{3,4})\\b',
    '\\b(?:rgba?|hsla?|hwb|lab|lch|oklab|oklch|color)\\(',
    `\\b(?:bg|${utils})-(?:(?:${hues})-\\d{2,3}|white)\\b`,
    `\\b(?:${utils})-black\\b`,
    '([\'"`])(?:white|black|red|green|blue|yellow|orange|purple|cyan|magenta|gray|grey|silver)\\1',
  ].join('|'), 'g');
  // Comments are dropped first: an issue number such as #123 reads as a colour.
  const literals = (code: string) => code.replace(/\/\*[\s\S]*?\*\/|(?<![:'"`])\/\/.*/g, '').match(literal) ?? [];
  // Planted violations: a pattern that stops matching would pass the scan below for ever.
  for (const bad of [
    "'#fff'", 'bg-[#07090d]', 'rgba(0,0,0,0.5)', 'hsl(0 0% 50%)', 'oklch(0.7 0.1 200)', 'className="border-white"',
    'border-t-black', 'text-red-500', 'bg-sky-400/20', 'fill="white"', "g.fillStyle = 'red'", "'https://x' + '#fff'",
  ]) {
    assert.ok(literals(bad).length, `caught as a literal colour: ${bad}`);
    checks++;
  }
  for (const fine of [
    '// see issue #123', '{/* #fff */}', 'bg-black/60', 'text-amber bg-amber/10', 'tone="success"', 'colors().ch',
    'color-mix(in srgb, var(--color-ch1) 33%, transparent)',
  ]) {
    assert.deepEqual(literals(fine), [], `not a literal colour: ${fine}`);
    checks++;
  }
  const found = readdirSync(src, { recursive: true, encoding: 'utf8' }).filter((f) => /\.tsx?$/.test(f))
    .flatMap((f) => literals(readFileSync(new URL(f, src), 'utf8')).map((m) => `${f}: ${m}`));
  assert.deepEqual(found, [], 'colours come from the theme tokens (index.css)');
  checks += 2;
}

// --- Charge: the meter's rule (firmware dmm/charge.hpp): trapezoid between valid readings ≤ 2 s apart ---
{
  const r = new Recording();
  r.push(0, 1); r.push(1, 1); r.push(2, 3);
  near(r.coulombs, 3, 1e-12, 'trapezoid: 1 A·s + 2 A·s');
  r.push(5, 3);
  near(r.coulombs, 3, 1e-12, 'a 3 s step adds nothing');
  r.push(5.5, NaN); r.push(6, 3);
  near(r.coulombs, 3, 1e-12, 'a gap breaks both intervals next to it');
  r.push(7, 3, false);
  near(r.coulombs, 3, 1e-12, 'joins = false (REL / HOLD) adds nothing');
  r.push(8, 1);
  near(r.coulombs, 3, 1e-12, 'a REL / HOLD reading ends the run: the next one starts a new one');
  r.push(9, 1);
  near(r.coulombs, 4, 1e-12, 'and joins the one after it');
  const copy = new Recording();
  copy.load([r.chunk(0)]);
  near(copy.coulombs, 9, 1e-12, 'a restored copy joins every pair, REL / HOLD included (flags are not saved)');
  // Firmware ChargeCounter::observe on the same input (independent review): REL / HOLD unlink both sides.
  const run = (pts: [number, number, boolean?][]) => { const x = new Recording(); for (const [t, v, j] of pts) x.push(t, v, j); return x.coulombs; };
  near(run([[0, 1], [1, 0.2, false], [2, 0.2, false], [3, 1], [4, 1]]), 1, 1e-12, 'REL stretch: only the run after it counts');
  near(run([[0, 2], [1, 2, false], [2, 2]]), 0, 1e-12, 'one HOLD reading breaks both intervals');
  near(run([[10, 1], [5, 1], [6, 1]]), 1, 1e-12, 'a clock step back skips that interval only');
  near(run([[0, 1], [2, 1], [4.0001, 1]]), 2, 1e-12, 'exactly 2 s joins, a hair over does not');
  near(run([[0, -1], [1, 1]]), 0, 1e-12, 'a sign change through zero integrates to the mean');
  r.clear();
  assert.equal(r.coulombs, 0, 'clear resets the charge');
  checks++;
  for (const [ah, text] of [
    [0.0012346, '1 mAh'], [0.0004, '0 mAh'], [-0.0004, '0 mAh'], [0.0005474, '1 mAh'], [-0.0216, '-22 mAh'], [0.5, '500 mAh'],
    [0.9994, '999 mAh'], [0.9996, '1.000 Ah'], [0.0005, '1 mAh'], [-0.0005, '-1 mAh'], [0.9995, '1.000 Ah'], [-0.9995, '-1.000 Ah'], [-1.5, '-1.500 Ah'], [0, '0 mAh'], [12.3456, '12.346 Ah'], [1234.5678, '1234.568 Ah'],
  ] as const) {
    assert.equal(fmtCharge(ah), text, `fmtCharge(${ah})`);
    checks++;
  }
}

// --- hazard: 60 V DC / 30 V AC rms, or OL on the top V range; never on other functions ---------------
for (const [func, v, over, top, want] of [
  ['VDC', -75, false, false, '60 V DC'], ['VAC', 230, false, false, '30 V AC rms'], ['VDC', 60, false, false, null],
  ['VDC', 12, false, false, null], ['VAC', 24, false, false, null], ['VDC', null, true, true, '60 V DC'],
  ['VAC', null, true, true, '30 V AC rms'], ['VDC', null, true, false, null], ['MVDC', 0.2, false, false, null],
  ['ADC', 100, false, false, null], ['RES', 1e6, false, false, null], ['MVAC', null, true, true, null],
] as const) {
  const got = hazard(func, v, over, top);
  if (want === null) assert.equal(got, null, `hazard(${func}, ${v}, ${over}, ${top})`);
  else assert.ok(got?.includes(want), `hazard(${func}, ${v}, ${over}, ${top}) names ${want}: ${got}`);
  checks++;
}
// The meter's Voltage warning settings (0.23 level): its thresholds and on/off; shows at the threshold and clears
// below 95 % of it, as the meter; OL on the top range warns even with the meter's warning off.
{
  const meter = { on: true, dc: 24, ac: 30 };
  assert.ok(hazard('VDC', 30, false, false, meter)?.includes('24 V DC'), 'a threshold set on the meter');
  assert.ok(hazard('VDC', 24, false, false, meter)?.includes('24 V DC'), 'at the threshold, as the meter');
  assert.equal(hazard('VAC', 230, false, false, { ...meter, on: false }), null, 'warning off on the meter');
  assert.ok(hazard('VAC', null, true, true, { ...meter, on: false })?.includes('30 V AC rms'), 'OL on the top range still warns');
  const at60 = { on: true, dc: 60, ac: 30 };
  assert.equal(hazard('VDC', 58, false, false, at60), null, '58 V does not start the warning');
  assert.ok(hazard('VDC', 58, false, false, at60, true), 'a shown warning holds at 58 V');
  assert.ok(hazard('VDC', -57, false, false, at60, true), '…and at 57 V');
  assert.equal(hazard('VDC', 56.9, false, false, at60, true), null, '…and goes below 57 V');
  assert.equal(hazard('VDC', 59.9, false, false, null, true), null, 'pre-0.23: no hold, 60 V DC fixed');
  checks += 9;
}

// --- thermocouples the app converts: NIST ITS-90 table values (SRD 60), junction compensation, limits ---
for (const [type, c, mv] of [['J', 100, 5.269], ['T', 100, 4.279], ['E', 100, 6.319], ['N', 100, 2.774], ['R', 100, 0.647], ['S', 100, 0.646], ['B', 1000, 4.834], ['J', -100, -4.633], ['T', -100, -3.379], ['E', 900, 68.787], ['N', 1200, 43.846], ['R', 1700, 20.222], ['S', 1500, 15.582], ['J', 1000, 57.953]] as const) {
  near(tcEmf(type, c), mv, 0.0006, `type ${type} at ${c} °C`);
  // The table rounds to 1 µV: its inverse is good to 0.6 µV over the sensitivity (type R: ~6 µV/°C at 100 °C).
  const perC = (tcEmf(type, c + 1) - tcEmf(type, c - 1)) / 2;
  near(tcCelsius(type, mv / 1000, 0) ?? NaN, c, 0.0006 / perC, `type ${type} ${mv} mV inverts`);
  near(tcCelsius(type, tcEmf(type, c) / 1000, 0) ?? NaN, c, 0.01, `type ${type} ${c} °C round trip`);
}
near(tcCelsius('T', (tcEmf('T', 100) - tcEmf('T', 25)) / 1000, 25) ?? NaN, 100, 0.01, 'type T with the junction at 25 °C');
near(tcCelsius('J', (tcEmf('J', -50) - tcEmf('J', 22.4)) / 1000, 22.4) ?? NaN, -50, 0.01, 'type J below the junction');
for (const [type, volts, junction, what] of [
  ['B', tcEmf('B', 100) / 1000, 25, 'type B below 250 °C'], ['J', 0.1, 25, 'type J above 1200 °C'], ['T', 0.03, 0, 'type T above 400 °C'],
  ['R', -0.001, 25, 'type R below −50 °C'], ['J', NaN, 25, 'no reading'],
] as const) {
  assert.equal(tcCelsius(type, volts, junction), null, what);
  checks++;
}

// --- X-Y: CH1 → x over 10 divisions, CH2 → y over 8 (the meter's ui/scope/xy.cpp); 0 V at its offset ----
{
  const W = 1000, H = 800;
  const px = (a: ReturnType<typeof xyAxis>, v: number) => a.at + v * a.perV;
  near(px(xyAxis(1, 0, W, 10), 0), 500, 1e-9, 'xy: 0 V, no offset → centre');
  near(px(xyAxis(1, 0, W, 10), 2), 700, 1e-9, 'xy: CH1 +2 V at 1 V/div → two divisions right');
  near(H - px(xyAxis(1, 0, H, 8), 1), 300, 1e-9, 'xy: CH2 +1 V at 1 V/div → one division up');
  near(px(xyAxis(10, 0, W, 10), 20), 700, 1e-9, 'xy: probe ×10 (10 V/div) scales');
  near(px(xyAxis(1, 1, W, 10), 0), 600, 1e-9, 'xy: +1 div offset puts 0 V one division right');
  const ax = xyAxis(0.5, 0, W, 10), ay = xyAxis(0.5, 0, H, 8);
  const slopes = [-1.3, -0.4, 0.2, 0.9, 1.7].map((v) => (H - px(ay, v) - H / 2) / (px(ax, v) - W / 2));
  assert.ok(slopes.every((k) => Math.abs(k - slopes[0]) < 1e-9) && slopes[0] < 0, 'xy: one sine on both → a line through the centre, rising right (y down on canvas)');
  checks++;

  const f = (ch: 0 | 1, seq: number, n = 4): Frame => ({ ch, seq, xinc: 1, xorig: 0, volts: new Float32Array(n) });
  const a = f(0, 7), b = f(1, 7);
  assert.deepEqual(xyPair([b, a]), [a, b], 'xyPair: same acquisition → [CH1, CH2]');
  assert.equal(xyPair([a, f(1, 8)]), null, 'xyPair: two acquisitions → none');
  assert.equal(xyPair([a]), null, 'xyPair: one channel → none');
  assert.equal(xyPair([a, f(1, 7, 5)]), null, 'xyPair: different lengths → none');
  assert.equal(xyPair([{ ...a, lo: a.volts, hi: a.volts }, b]), null, 'xyPair: PEAK buckets → none');
  checks += 5;
}

console.log(`check-logic: ${checks} checks passed`);
