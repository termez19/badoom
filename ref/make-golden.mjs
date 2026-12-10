#!/usr/bin/env node
// Renders the reference buffers for the C++ golden tests from the JS engine (ref/js).
// Usage: node ref/make-golden.mjs --out DIR [--only id]
// Writes DIR/manifest.json (PLAN 4.3) and DIR/<id>.<part>.f32 (raw little-endian float32).
// Deterministic: no clocks, no randomness in the files. Exit 1 when a self-check fails.
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import cases from './cases.mjs';

const T = createRequire(import.meta.url)('./js/takes.js');
const M = createRequire(import.meta.url)('./js/master.js');
const { B, Dirt } = T;

const args = process.argv.slice(2);
const arg = (name) => { const i = args.indexOf(name); return i >= 0 ? args[i + 1] : null; };
const outDir = arg('--out'), only = arg('--only');
if (!outDir) { console.error('usage: node ref/make-golden.mjs --out DIR [--only id]'); process.exit(2); }
const t0 = Date.now();
const fail = [];
const check = (ok, msg) => { if (!ok) { fail.push(msg); console.error('SELF-CHECK FAILED: ' + msg); } };

fs.mkdirSync(outDir, { recursive: true });
const writeF32 = (name, arr) => {
  const f = Float32Array.from(arr), buf = Buffer.alloc(f.length * 4);
  for (let i = 0; i < f.length; i++) { check(Number.isFinite(f[i]), name + ': not finite at ' + i); buf.writeFloatLE(f[i], i * 4); }
  fs.writeFileSync(path.join(outDir, name), buf);
  return name;
};
const writeF64 = (name, arr) => {   // raw little-endian float64, exact
  const f = Float64Array.from(arr), buf = Buffer.alloc(f.length * 8);
  for (let i = 0; i < f.length; i++) { check(Number.isFinite(f[i]), name + ': not finite at ' + i); buf.writeDoubleLE(f[i], i * 8); }
  fs.writeFileSync(path.join(outDir, name), buf);
  return name;
};
const clone = (o) => JSON.parse(JSON.stringify(o));
const finiteOrNull = (v) => (typeof v === 'number' && !Number.isFinite(v) ? null : v);

/* ---- self-checks on the case list and on the reference itself (these run on every call) */
// Step 2: one chain. The kinds sound / take of the manifest are the chain 'master' of takes.js, made from the soundM / takeM
// cases of cases.mjs; the step-1 sound / take cases there only seed them (cases.mjs:126) and are not emitted.
const KIND = { soundM: 'sound', takeM: 'take', sound: null, take: null };
const kindOf = (c) => (c.kind in KIND ? KIND[c.kind] : c.kind);
const MIN = { kick: 41, dirt: 22, sound: 22, take: 30, master: 30 };   // step 3 W3-A: kick 41, sound 22; W4-C: take 30
if (!only) {
  const n = {}; for (const c of cases) { const k = kindOf(c); if (k) n[k] = (n[k] || 0) + 1; }
  for (const [kind, min] of Object.entries(MIN)) check((n[kind] || 0) >= min, 'case count ' + kind + ' = ' + (n[kind] || 0) + ', need at least ' + min);
  const ids = new Set(cases.map((c) => c.id)); check(ids.size === cases.length, 'duplicate case ids');
}
{ // the sub-aware limiter gain is the kick.js limiter gain: y * g equals B.limit(y) bit for bit
  const y = new Float64Array(9600); for (let i = 0; i < y.length; i++) y[i] = 1.4 * Math.sin(i * 0.05) * (i < 6000 ? 1 : 0.5);
  const g = T.limitGain(y, 0.966), z = Float64Array.from(y); B.limit(z, 0.966);
  let same = !!g; if (g) for (let i = 0; i < y.length; i++) if (y[i] * g[i] !== z[i]) { same = false; break; }
  check(same, 'limitGain differs from kick.js limit');
}
{ // U2 applyLength
  const f = T.FACTORY, a = T.applyLength(f, 320), b = T.applyLength(f, 1500);
  check(a.length === 320 && Math.abs(a.amp[a.amp.length - 1].t - 320) < 1e-9 && a.amp[0].t === 0, 'applyLength 320: end');
  check(a.pitch.every((q) => q.t <= 320) && JSON.stringify(a.pitch) === JSON.stringify(f.pitch), 'applyLength 320: pitch dots untouched');
  check(b.length === 1500 && JSON.stringify(b.amp) === JSON.stringify(f.amp), 'applyLength 1500: curves untouched');
}

const manifest = { version: 2, sr: 48000, cases: [] };
let seenTake0 = false;

const kickCase = (c) => {
  const opts = { oversample: c.opts.oversample, noLimit: c.opts.noLimit, mute: c.opts.mute };
  if (c.opts.midi != null) opts.midi = c.opts.midi;
  const r = B.render(c.params, opts);
  return {
    id: c.id, kind: 'kick', tier: c.tier, params: c.params, normalized: B.normalize(c.params), opts: c.opts,
    files: { samples: writeF32(c.id + '.samples.f32', r.samples), freq: writeF32(c.id + '.freq.f32', r.freq) },
    n: r.samples.length, clickEnd: r.clickEnd,
  };
};

const stForDirtSet = (set) => { // the page state for a dirt settings object (fine controls kept per character)
  const st = T.fromSpec(c0spec(set));
  return st;
};
const c0spec = (set) => {
  const sp = clone(T.FACTORY), fine = {};
  for (const key of ['tone', 'bite', 'bias', 'breakup', 'sub']) if (set[key] != null) fine[key] = set[key];
  sp.dirt = { amount: set.amount, character: set.character, fine: Object.keys(fine).length ? fine : null };
  return sp;
};

const dirtCase = (c) => {
  const setNorm = Dirt.normalize(c.set);
  let input, ctx;
  if (c.src === 'loop') {
    const st = stForDirtSet(c.set), lb = T.loopBody(st, 0);
    input = lb.input; ctx = clone(lb.ctx);
  } else {
    const sp = clone(T.FACTORY); if (c.src === 'saw808') sp.wave = 'saw';
    const cp = T.cleanParts(T.fromSpec(sp), 4);
    input = cp.body; ctx = { truePeak: T.dTp(cp.pk) };
    ctx.freq = cp.freq;
  }
  const runCtx = Object.assign({}, ctx);                     // run carries the freq array, the manifest only its file name
  const ex = Dirt.processEx(input, setNorm, runCtx);
  if (c.id === 'd_amount0') {
    let same = ex.samples.length === input.length;
    for (let i = 0; same && i < input.length; i++) if (!Object.is(ex.samples[i], input[i]) && ex.samples[i] !== input[i]) same = false;
    check(same, 'dirt amount 0 output is not a bit copy of the input');
  }
  const mctx = clone(Object.assign({}, ctx, { freq: undefined }));
  mctx.freq = ctx.freq ? writeF32(c.id + '.freq.f32', ctx.freq) : null;
  const files = { in: writeF32(c.id + '.in.f32', input), out: writeF32(c.id + '.out.f32', ex.samples) };
  return {
    id: c.id, kind: 'dirt', tier: c.tier, set: c.set, setNorm, ctx: mctx, files,
    result: { gain: finiteOrNull(ex.gain), tries: ex.tries, lowAdd: finiteOrNull(ex.lowAdd), kMin: finiteOrNull(ex.kMin), clipped: ex.clipped, ok: ex.ok, hz: finiteOrNull(ex.hz) },
  };
};

/* ---- sound / take: the chain 'master' of takes.js (PLAN 3.3, C2); C4 self-check against the step-1 chain on c4 cases */
const C4_RES = -50, C4_RMS = 0.05, C4_HARD = true;   // PLAN C4 limits, hard check (owner 2026-12-06: accept the true-peak limiter, lock the rest)
// Bright, loud cases where the master's true-peak limiter (5-7 dB GR) differs from step 1's sample-peak subLimit by design
// (measured -30.8 / -32.9 / -30.6 dB, rms -0.11 / -0.05 / -0.08 dB): printed only, owner accepted the difference 2026-12-06.
const C4_INFO_IDS = new Set(['sm_saw_sub_m1', 'tm_dirt_damn_100_sub_m2_semi_3']);
const C4 = [];   // { id, part, res, rms } per compared buffer of a c4 case
const c4cmp = (id, part, ref, x, info) => {   // info: printed in the table only, not in the worst   // residual 10log10(sum d^2 / sum ref^2) and the RMS difference in dB, new chain vs v1
  let d2 = 0, r2 = 0, x2 = 0; const n = Math.min(ref.length, x.length);
  check(ref.length === x.length, id + ' ' + part + ': C4 length ' + x.length + ' != v1 ' + ref.length);
  for (let i = 0; i < n; i++) { const d = x[i] - ref[i]; d2 += d * d; r2 += ref[i] * ref[i]; x2 += x[i] * x[i]; }
  const res = d2 === 0 ? -Infinity : 10 * Math.log10(d2 / r2), rms = 10 * Math.log10(x2 / r2);
  C4.push({ id, part, res, rms, info: !!info || C4_INFO_IDS.has(id) });
};
const partsCheck = (id, out, main, sub, ch) => {   // out - main == sub (2e-7), per channel; without sub out == main
  let mx = 0; for (let i = 0; i < out.length; i++) mx = Math.max(mx, Math.abs((out[i] - main[i]) - (sub ? sub[i] : 0)));
  check(mx < 2e-7, id + ' ' + ch + ': output minus main is not the sub (max diff ' + mx + ')');
};
const rCheck = (id, ms, hasR) => check(hasR === (ms.wide.amount > 0 && !ms.wide.monoCheck), id + ': R present ' + hasR + ' but wide ' + ms.wide.amount + ' monoCheck ' + ms.wide.monoCheck);
const v1Uncapped = (id, st, pk) => {   // the v1 scaleSub factor is 1 when the sub sample peak is not over the ceiling
  const K = st.K; check(!K.out.limit || !(pk > T.dbG(K.out.ceiling)), id + ': c4 flag but the v1 chain caps the sub (peak ' + pk + ')');
};

// Step 3 (PLAN 3.6): the engine params of the spec (st.K after fromSpec, layer included) go into the manifest as kparams, for the
// C++ buildKick check. A case with a layer: the clean sub equals the one of the same spec with the layer off (U3, bit for bit).
const kparamsOf = (st) => clone(st.K);
const layerSubCheck = (id, spec, q) => {
  if (!spec.layer) return;
  const off = clone(spec); delete off.layer;
  const st = T.fromSpec(spec), K = st.K, L = spec.layer, want = { off: 'none', click: 'synth', sample: 'captured' }[L.hit.source];
  check(K.noise.level === L.noise.level && K.noise.seed === 1 && K.click.source === want, id + ': layer not on the params');
  const ca = T.cleanParts(st, q), cb = T.cleanParts(T.fromSpec(off), q), a = ca.sub, b = cb.sub;
  let same = !a === !b && (!a || a.length === b.length);
  if (same && a) for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) { same = false; break; }
  check(same, id + ': the layer changes the clean sub');
  let d = 0; for (let i = 0; i < ca.body.length; i++) d = Math.max(d, Math.abs(ca.body[i] - cb.body[i]));
  if (L.noise.level > 0 || want !== 'none') check(d > 1e-3, id + ': the layer is not heard in the body (max diff ' + d + ')');
};
const soundCase = (c) => {
  const st = T.fromSpec(c.spec), kparams = kparamsOf(st), ms = M.normalize(c.spec.master), p = T.renderSoundParts(st, c.q, { chain: 'master' }), id = c.id;
  layerSubCheck(id, c.spec, c.q);
  const files = { samples: writeF32(id + '.samples.f32', p.samples) };
  rCheck(id, ms, !!p.samplesR);
  if (p.samplesR) files.samplesR = writeF32(id + '.samplesR.f32', p.samplesR);
  files.main = writeF32(id + '.main.f32', p.main);
  if (p.mainR) files.mainR = writeF32(id + '.mainR.f32', p.mainR);
  if (p.sub) files.sub = writeF32(id + '.sub.f32', p.sub);
  partsCheck(id, p.samples, p.main, p.sub, 'L');
  if (p.samplesR) partsCheck(id, p.samplesR, p.mainR, p.sub, 'R');
  check(Number.isFinite(p.subGain) && p.subGain > 0 && p.subGain <= 1, id + ': subGain ' + p.subGain);
  if (c.c4) {
    check(p.subGain === 1, id + ': c4 flag but the master caps the sub (subGain ' + p.subGain + ')');
    v1Uncapped(id, st, p.subPk);
    c4cmp(id, 'samples', T.renderSoundParts(T.fromSpec(c.spec), c.q).samples, p.samples);
  }
  return { id, kind: 'sound', tier: c.tier, spec: c.spec, master: ms, q: c.q, c4: !!c.c4, files, n: p.samples.length, len: st.E, kparams,
    meters: { subGain: p.subGain } };
};

const takeCase = (c) => {
  const st = T.fromSpec(c.spec), kparams = kparamsOf(st), ms = M.normalize(c.spec.master), n = T.note(st, c.semi, { chain: 'master' }), id = c.id;
  layerSubCheck(id, c.spec, 4);
  if (id === 'tm_808_semi_0') {
    seenTake0 = true;
    check(n.th === 200 && n.s0 === 9984 && n.k === 11 && n.s1 === 19584, id + ': th ' + n.th + ' s0 ' + n.s0 + ' k ' + n.k + ' s1 ' + n.s1 + ', want 200 9984 11 19584');
  }
  rCheck(id, ms, !!n.hR); check(!!n.oR === !!n.hR, id + ': oR and hR');
  const files = { o: writeF32(id + '.o.f32', n.o), h: writeF32(id + '.h.f32', n.h), rel: writeF32(id + '.rel.f32', n.rel) };
  if (n.oR) { files.oR = writeF32(id + '.oR.f32', n.oR); files.hR = writeF32(id + '.hR.f32', n.hR); }
  for (const key of ['subGain', 'subGainO', 'loopSubGain']) check(Number.isFinite(n[key]) && n[key] > 0 && n[key] <= 1, id + ': ' + key + ' ' + n[key]);
  if (c.c4) {
    check(n.subGain === 1 && n.subGainO === 1, id + ': c4 flag but the master caps the sub (subGain ' + n.subGain + ', o ' + n.subGainO + ')');
    v1Uncapped(id, st, n.subPk.o); v1Uncapped(id, st, n.subPk.h);
    const v = T.note(T.fromSpec(c.spec), c.semi);
    // h is compared over 0..s1, the part the voice plays (LoopAcc reads h[s0 + (i - s1) % len] past s1, resampler.h:33-38):
    // past s1 v1 kept the plain render tail with its end fade (plainTakes has no loop) and the chain 'master' has the loop.
    c4cmp(id, 'o', v.o, n.o); c4cmp(id, 'h', v.h.subarray(0, n.s1), n.h.subarray(0, n.s1)); c4cmp(id, 'h_full', v.h, n.h, true);
  }
  return {
    id, kind: 'take', tier: c.tier, spec: c.spec, master: ms, semi: c.semi, c4: !!c.c4, files, kparams,
    th: n.th, len: n.len, s0: n.s0, s1: n.s1, k: n.k, err: n.err, fh: n.fh, relDur: n.relDur,
    meters: { subGain: n.subGain, subGainO: n.subGainO, loopSubGain: n.loopSubGain },
  };
};

/* ---- master (master.js): inputs, then one entry per case */
const SR = 48000;
const startShape = (i) => {   // the two start shapes of synth-808.html as in master-check.js, rendered without the engine limiter
  const SHAPES = [
    { pitch: [{ t: 0, f: 110, c: -0.55 }, { t: 60, f: 60, c: -0.35 }, { t: 200, f: 55, c: 0 }], amp: [{ t: 0, g: 1, c: 0 }, { t: 200, g: 0.9, c: -0.2 }, { t: 820, g: 0.32, c: -0.3 }, { t: 1200, g: 0, c: 0 }] },
    { pitch: [{ t: 0, f: 330, c: -0.65 }, { t: 24, f: 98, c: -0.45 }, { t: 100, f: 55, c: 0 }], amp: [{ t: 0, g: 1, c: 0 }, { t: 45, g: 0.94, c: -0.2 }, { t: 200, g: 0.3, c: -0.3 }, { t: 320, g: 0, c: 0 }] }];
  const p = B.defaults(), sh = SHAPES[i];
  p.length = sh.amp[sh.amp.length - 1].t; p.body.pitch = sh.pitch.map((q) => Object.assign({}, q)); p.body.amp = sh.amp; p.body.tune.mode = 'free'; p.body.shape = 0.2;
  p.click.source = 'none'; p.click.level = 0; p.sub.level = 0; p.drive.amount = 0; p.out.gain = -1.2;
  if (i === 1) { p.click.source = 'synth'; p.click.level = 0.5; }
  return p;
};
const kickParts = (i, subLevel) => {   // main (sub muted) and the clean sub (everything else muted), noLimit, oversample 4
  const p = startShape(i); p.sub = Object.assign({}, p.sub, { level: subLevel, decay: p.length * 0.9 });
  const q = B.normalize(p);
  return {
    main: Float64Array.from(B.render(q, { oversample: 4, noLimit: true, mute: { sub: true } }).samples),
    sub: Float64Array.from(B.render(q, { oversample: 4, noLimit: true, mute: { body: true, click: true, noise: true, rumble: true } }).samples),
  };
};
let kparts = null;
const KP = () => kparts || (kparts = { k808: kickParts(0, 0.5), kick: kickParts(1, 0.6) });
const lcgNoise = (n) => { let st = 7; const x = new Float64Array(n); for (let i = 0; i < n; i++) { st = (Math.imul(st, 1664525) + 1013904223) >>> 0; x[i] = 0.2 * (st / 4294967296 - 0.5); } return x; };
const tone = (n, f) => Float64Array.from({ length: n }, (_, i) => 0.5 * Math.sin((2 * Math.PI * f * i) / SR));
const SIG = {
  noise: (n) => lcgNoise(n || 24000),
  tone55: (n) => tone(n || 24000, 55.3), tone331: (n) => tone(n || 24000, 331.7), tone3311: (n) => tone(n || 24000, 3311.1),
  silence: (n) => new Float64Array(n || 9600),
  tiny: (n) => Float64Array.from({ length: n || 9600 }, (_, i) => (i % 2 ? -1e-30 : 1e-30)),
  hard: (n) => Float64Array.from({ length: n || 24000 }, (_, i) => 0.9 * Math.cos((2 * Math.PI * 110.3 * i) / SR) * Math.exp(-i / 9600)),
  tpsine: (n) => Float64Array.from({ length: n || 9600 }, (_, i) => Math.sin(2 * Math.PI * (i / 4) + Math.PI / 4)),
  one: () => Float64Array.of(0.9),
  k808: () => KP().k808.main, k808sub: () => KP().k808.sub, kick: () => KP().kick.main, kicksub: () => KP().kick.sub,
};
const sigCache = new Map(), sigFile = new Map();
/** 'name[@n][*gain]' -> { x: Float64Array, file } (one file per distinct input, shared by the cases). */
const signal = (spec) => {
  if (sigCache.has(spec)) return sigCache.get(spec);
  const mt = /^([a-z0-9]+)(?:@(\d+))?(?:\*([0-9.]+))?$/.exec(spec);
  if (!mt || !SIG[mt[1]]) throw new Error('master case: unknown source ' + spec);
  const x = Float64Array.from(SIG[mt[1]](mt[2] ? +mt[2] : 0)); if (mt[3]) for (let i = 0; i < x.length; i++) x[i] *= +mt[3];
  const file = writeF64('master_in_' + spec.replace('@', '_n').replace('*', '_x') + '.f64', x);
  const r = { x, file }; sigCache.set(spec, r); return r;
};
const thrWave = (n) => Float64Array.from({ length: n }, (_, i) => 0.3 + 0.25 * (0.5 + 0.5 * Math.cos((2 * Math.PI * i) / 12000)));

const masterCase = (c) => {
  const e = { id: c.id, kind: 'master', tier: c.tier, fn: c.fn, settings: M.normalize(c.settings), args: c.args };
  const inp = signal(c.src), x = inp.x, files = { in: inp.file }, id = c.id;
  const sub = c.sub ? signal(c.sub) : null;
  if (sub) files.sub = sub.file;
  if (c.fn === 'filter') files.out = writeF64(id + '.out.f64', M._filter(x, e.settings.filter));
  else if (c.fn === 'side') files.out = writeF64(id + '.out.f64', M._side(x, c.args.amount, c.args.xover, c.args.fade));
  else if (c.fn === 'up2' || c.fn === 'down2') {
    check(x.length % 2 === 0, id + ': odd input length');
    files.out = writeF64(id + '.out.f64', (c.fn === 'up2' ? M._up2 : M._down2)(x, M[c.args.hb]));
  } else if (c.fn === 'clip') {
    let thr = c.args.thr; if (thr === 'wave') files.thr = writeF64(id + '.thr.f64', thrWave(x.length)), thr = thrWave(x.length);
    files.out = writeF64(id + '.out.f64', M._clip(x, thr, c.args.k));
  } else if (c.fn === 'truePeak') {
    e.value = sub ? M.truePeak(x, sub.x) : M.truePeak(x); check(Number.isFinite(e.value) && e.value > 0, id + ': true peak ' + e.value);
    if (c.id === 'm_tp_sine_fs4') check(Math.abs(e.value - 1) < 2e-2, id + ': fs/4 sine true peak ' + e.value + ', want about 1 (the 8x kernel is not exact)');
  } else if (c.fn === 'process') {
    const ctx = { parts: true, float64: true, loop: !!c.args.loop }; if (sub) ctx.sub = sub.x;
    const r = M.processEx(x, c.settings, ctx);
    check(r.left.length === x.length && r.right.length === x.length, id + ': output length');
    files.left = writeF64(id + '.left.f64', r.left); files.right = writeF64(id + '.right.f64', r.right);
    files.mainL = writeF64(id + '.mainL.f64', r.main.left); files.mainR = writeF64(id + '.mainR.f64', r.main.right);
    e.rNull = e.settings.wide.amount === 0 || e.settings.wide.monoCheck;   // JS R is null (wide 0) or the monoCheck makes right == left
    if (e.settings.wide.amount === 0) for (let i = 0; i < x.length; i++) if (r.main.right[i] !== r.main.left[i]) { check(false, id + ': wide 0 but main R != L'); break; }
    if (e.settings.wide.monoCheck) for (let i = 0; i < x.length; i++) if (r.right[i] !== r.left[i]) { check(false, id + ': monoCheck but right != left'); break; }
    e.meters = {};
    for (const key of ['subGain', 'peakDb', 'truePeakDb', 'grDb', 'clipDb']) { e.meters[key] = r[key]; check(Number.isFinite(r[key]), id + ': meter ' + key + ' = ' + r[key]); }
  } else throw new Error('master case: unknown fn ' + c.fn);
  e.files = files; e.n = x.length;
  return e;
};

const run = { master: masterCase, kick: kickCase, dirt: dirtCase, sound: soundCase, take: takeCase };
const list = cases.filter((c) => kindOf(c) && (!only || c.id === only));
if (only && !list.length) { console.error('no such case: ' + only); process.exit(2); }
for (const c of list) manifest.cases.push(run[kindOf(c)](c));
if (!only) check(seenTake0, 'case tm_808_semi_0 is missing');

if (C4.length) {   // PLAN C4: hard check at -50 dB residual and 0.05 dB RMS once measured; until then it only prints
  const fmt = (v) => (v === -Infinity ? '-inf' : v.toFixed(2));
  let wr = C4[0], wm = C4[0];
  const C4m = C4.filter((r) => !r.info);
  wr = wm = C4m[0];
  for (const r of C4m) { if (r.res > wr.res) wr = r; if (Math.abs(r.rms) > Math.abs(wm.rms)) wm = r; }
  if (process.env.C4_TABLE) for (const r of C4) console.log('C4 ' + r.id + ' ' + r.part + (r.info ? ' (info)' : '') + ' residual ' + fmt(r.res) + ' dB, rms ' + fmt(r.rms) + ' dB');
  const ok = wr.res <= C4_RES && Math.abs(wm.rms) <= C4_RMS;
  console.log((ok ? 'C4 ok' : 'C4 FAIL') + ': ' + C4m.length + ' buffers, worst residual ' + fmt(wr.res) + ' dB (' + wr.id + ' ' + wr.part + '), worst rms diff ' + fmt(wm.rms) + ' dB (' + wm.id + ' ' + wm.part + ')');
  if (C4_HARD) check(ok, 'C4: worst residual ' + fmt(wr.res) + ' dB > ' + C4_RES + ' or worst rms diff ' + fmt(wm.rms) + ' dB > ' + C4_RMS);
}

fs.writeFileSync(path.join(outDir, 'manifest.json'), JSON.stringify(manifest, null, 1) + '\n');
const per = {}; for (const c of manifest.cases) per[c.kind] = (per[c.kind] || 0) + 1;
const perFn = {}; for (const c of manifest.cases) if (c.kind === 'master') perFn[c.fn] = (perFn[c.fn] || 0) + 1;
console.log('master per fn ' + JSON.stringify(perFn));
console.log('cases ' + manifest.cases.length + ' ' + JSON.stringify(per) + ', ' + ((Date.now() - t0) / 1000).toFixed(1) + ' s');
if (fail.length) { console.error(fail.length + ' self-check(s) failed'); process.exit(1); }
