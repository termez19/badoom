'use strict';
/* BADOOM plugin reference: the sound path of the page synth-dirt.html as plain functions over an explicit state.
 * Source: the frozen page snapshot ref-page/synth-dirt.snapshot.html (sha256 0639afb9...0236). Every function carries the
 * snapshot line numbers (`// synth-dirt.html:NNN`), same code and same operation order. The page globals are the
 * state object st = { K, E, wave, subOn, subDb, subOct, dAmt, dChar, dFine }.
 *
 * Owner updates of 2026-12-06 that differ from the page (marked "U2"/"U3" below):
 *  U2 applyLength: trim keeps the tail (the amp dots after the loudest one are squeezed, the pitch is cut).
 *  U3 sub straight to the output: main (no sub, no limiter) -> dirt -> sub-aware limiter -> + clean sub. No +2 dB push.
 * Node only. No DOM. Does not read kicks-data*.js.
 *
 * Step 2 (2026-12-06): two chains. chain 'v1' (default) is the step-1 chain above, unchanged (mixParts = mixPartsV1).
 * chain 'master' (option { chain: 'master' } of renderSoundParts / renderSound / note) puts master.js after the dirt.
 * The master settings are st.master = Master.normalize(spec.master) (missing -> Master.defaults()). The C++ port copies this:
 *  Sound (soundMaster):
 *   main  = dirty main (or the clean body without dirt) as Float64 + the step-1 5 ms end fade (the same lines as mixParts)
 *   sub   = the clean sub render, NOT scaled (no scaleSub: the master owns the one static sub cap)
 *   res   = Master.processEx(main, st.master, { sub, float64: true, parts: true })
 *   R     exists only when wide.amount > 0 and not monoCheck (else the right channel is the left one and is not stored)
 *   samples = f32(res.left), samplesR = f32(res.right) | null
 *   main    = f32(res.main.left) (monoCheck with wide: f32(0.5 * (res.main.left + res.main.right)), as master.js:402),
 *   mainR   = f32(res.main.right) | null, sub = f32(sub * res.subGain) | null; samples - main == sub per channel.
 *   All cut to E with cutTo, as the v1 chain.
 *  Takes (dirtTakesM, plainTakesM): o and h go through the same masterParts (o cut to len); gs = subGain of the h call.
 *  Held loop, in BOTH branches (heldLoop):
 *   cut    = the dirty loop dl (dirt branch, as dirtTakes) or the melted hb[s0..s1] (plain branch)
 *   subcut = hs[s0..s1] * gs (Float64; hs = the melted, unscaled sub of h)
 *   y      = Master.processEx(cut, st.master, { sub: subcut, loop: true, float64: true, parts: true })
 *   loopL  = (monoCheck && R ? 0.5 * (y.main.left + y.main.right) : y.main.left) + subcut, loopR = y.main.right + subcut
 *            (only with R). The sub is added outside the loop master, so its level is exactly gs everywhere whatever
 *            y.subGain is (owner rule: one static cap); with y.subGain == 1 loopL equals y.left bit for bit.
 *   cross-fade: for i in xa..h.length, xa = round(th * SP) + 48, xb = s0 - 48, w = i >= xb ? 1 : (i - xa) / (xb - xa),
 *            ww = w * w * (3 - 2 * w), h[i] = h[i] * (1 - ww) + loop[((i - s0) mod Lp)] * ww (hR the same with loopR).
 *   Meters: subGain = gs, subGainO = the o call's subGain, loopSubGain = y.subGain.
 */
const B = require('./kick.js');
const Dirt = require('./dirt.js');
const Master = require('./master.js');

const clamp = (v, a, b) => v < a ? a : v > b ? b : v;                    // synth-dirt.html:145
const clone = (o) => JSON.parse(JSON.stringify(o));                      // synth-dirt.html:146
const SP = 48, SR = 48000;                                               // synth-dirt.html:148
const GAP = 0.5, LMIN = 30, LMAX = 3000;                                 // synth-dirt.html:151
const OUT_DB = -1.2;                                                     // synth-dirt.html:153
const SHAPE = { pitch: [{ t: 0, f: 110, c: -0.55 }, { t: 60, f: 60, c: -0.35 }, { t: 200, f: 55, c: 0 }],   // synth-dirt.html:156-157
  amp: [{ t: 0, g: 1, c: 0 }, { t: 200, g: 0.9, c: -0.2 }, { t: 820, g: 0.32, c: -0.3 }, { t: 1200, g: 0, c: 0 }] };
const SAT = 0.2;                                                         // synth-dirt.html:158
const SUB_DEF = -6, SUB_MIN = -36, WAVES = ['sine', 'triangle', 'saw', 'square'];   // synth-dirt.html:160 (SUB_PUSH is gone, U3)
const NOTE_Q = 2, HOLD_FLOOR = 0.25, HOLD_MAX = 2400, REL_MAX = 160, LOOP_MAX = 0.3, LOOP_XF = 240;   // synth-dirt.html:562
const DCH = Dirt.CHARACTERS;
const NOSUB = { sub: true };                                             // synth-dirt.html:184
const SUBMUTE = { body: true, click: true, noise: true, rumble: true };  // synth-dirt.html:537

const dbG = (d) => Math.pow(10, d / 20);                                 // synth-dirt.html:172

/** The factory sound as a SoundSpec (PLAN 4.1). */
const FACTORY = {
  version: 1,
  pitch: clone(SHAPE.pitch), amp: clone(SHAPE.amp), length: 1200, wave: 'sine',
  sub: { on: true, db: SUB_DEF, octave: 0 },
  dirt: { amount: 0, character: 'torn', fine: null },
  glide: { mode: 'legato', ms: 90 }, outDb: 0,
  master: Master.defaults(),
};

// synth-dirt.html:161-168 (shape and length are arguments here; the page uses SHAPE and its last amp dot)
// Step 3 (PLAN 3.6): layer = the spec layer (undefined = off), put on the params by applyLayer before B.normalize.
function baseKick(shape, length, layer) {
  shape = shape || SHAPE;
  const p = B.defaults(), s = clone(shape);
  p.name = '808'; p.length = length == null ? s.amp[s.amp.length - 1].t : length;
  p.body.pitch = s.pitch; p.body.amp = s.amp;
  p.body.tune.mode = 'free'; p.body.shape = SAT;
  p.click.source = 'none'; p.click.level = 0; p.sub.level = 0; p.drive.amount = 0; p.out.gain = OUT_DB;
  applyLayer(p, layer);
  return B.normalize(p);
}

/* ------------------------------------------------------------------ step 3: the layer (PLAN 3.1, 3.6) */
// Our adaptation (the page has no layer). The spec layer on the engine params, before B.normalize: the noise is the kick.js
// noise (kick.js:202-206) with seed 1; the hit: off -> the click stays none with level 0 (as before); click -> the synth
// click (kick.js:596-614) with level, offset, hp and synth = hit.click; sample -> the captured click (kick.js:643-652) with
// captured = { sr, b64 } of the sample; a sample without data is a silent hit (as off). A missing or wrong number takes the
// SoundSpec default (sound_spec.cpp readLayer): B.normalize fills the same defaults, except noise.freqEnd (kick.js: = freq,
// the spec: 3000), set here. The sample is valid as in readLayer: b64 a non-empty string, sr a number 8000..384000 (rounded).
const isNum = (v) => typeof v === 'number' && isFinite(v);
function layerSample(sm) {
  if (!sm || typeof sm !== 'object' || typeof sm.b64 !== 'string' || !sm.b64.length) return null;
  if (!isNum(sm.sr) || sm.sr < 8000 || sm.sr > 384000) return null;
  return { sr: Math.round(sm.sr), b64: sm.b64 };
}
function applyLayer(p, layer) {
  if (!layer || typeof layer !== 'object') return;
  const nz = layer.noise;
  if (nz && typeof nz === 'object') p.noise = Object.assign({}, nz, { freqEnd: isNum(nz.freqEnd) ? nz.freqEnd : 3000, seed: 1 });
  const h = layer.hit;
  if (!h || typeof h !== 'object') return;
  const cap = h.source === 'sample' ? layerSample(h.sample) : null;
  if (h.source !== 'click' && !cap) return;
  p.click = { source: cap ? 'captured' : 'synth', level: h.level, offset: h.offset, hp: h.hp,
    synth: Object.assign({}, h.click && typeof h.click === 'object' ? h.click : {}), captured: cap };
}
// synth-dirt.html:170 (U2: the curves run as long as the render length, K.length; the page uses the last amp dot,
// which is the same number when the sound is not longer than its drawing)
const TF = (st) => st.K.length;

// synth-dirt.html:173-177 (U3: no SUB_PUSH, out.gain stays OUT_DB)
function applySound(st) {
  const K = st.K;
  K.body.wave = st.wave; K.sub.follow = true; K.sub.amp = 'body'; K.sub.octave = st.subOct;
  K.sub.level = st.subOn ? clamp(K.body.level * dbG(st.subDb), 0, 1) : 0;
  K.out.gain = OUT_DB;
}

// synth-dirt.html:182
const dSet = (st, ch, amt) => Dirt.normalize(Object.assign({ amount: amt == null ? st.dAmt : amt, character: ch || st.dChar }, st.dFine[ch || st.dChar] || {}));
// synth-dirt.html:185
const peakOf = (x) => { let m = 0; for (let i = 0; i < x.length; i++) { const a = x[i] < 0 ? -x[i] : x[i]; if (a > m) m = a; } return m; };
// synth-dirt.html:186
const dTp = (pk) => 0.97 * Math.max(1, pk / 0.949);

// synth-dirt.html:262-269
function evalRaw(pts, key, log, t) {
  const n = pts.length;
  if (t <= pts[0].t) return pts[0][key];
  if (t >= pts[n - 1].t) return pts[n - 1][key];
  let s = 0; while (s < n - 2 && t >= pts[s + 1].t) s++;
  const a = pts[s], b = pts[s + 1], d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = B.curveY(x, a.c || 0);
  return log ? Math.exp(Math.log(a[key]) + (Math.log(b[key]) - Math.log(a[key])) * y) : a[key] + (b[key] - a[key]) * y;
}
// synth-dirt.html:270-271
const fAt = (st, t) => evalRaw(st.K.body.pitch, 'f', true, t);
const gAt = (st, t) => evalRaw(st.K.body.amp, 'g', false, t);

// synth-dirt.html:233-240
const cutTo = (x, ms) => {
  const n = Math.max(1, Math.round(ms * SP)); if (n >= x.length) return x;
  const y = x.slice(0, n), fl = Math.min(Math.round(0.005 * SR), Math.floor(n * 0.1));
  for (let i = 0; i < fl; i++) y[n - 1 - i] *= 0.5 - 0.5 * Math.cos(Math.PI * i / fl);
  return y;
};

/* ------------------------------------------------------------------ U2: the trim keeps the tail */
// U2 (PLAN 12). Uses the curve cut of synth-dirt.html:241-252 (bakeArrays) for the pitch. Pure: returns
// { pitch, amp, length } for the render; spec is not changed. Step 3: clone keeps every key of a dot, so a "hold" flag of an
// amp dot goes through (the dots are only moved, never added or removed).
function applyLength(spec, L) {
  const pitch = clone(spec.pitch), amp = clone(spec.amp);
  L = clamp(L, LMIN, LMAX);
  const Eo = amp[amp.length - 1].t;                      // the drawn end
  if (L >= Eo) return { pitch, amp, length: L };         // as before: the last values hold to L
  let A = amp[0].t, gm = amp[0].g;                       // the loudest dot, the first one if tied
  for (let i = 1; i < amp.length; i++) if (amp[i].g > gm) { gm = amp[i].g; A = amp[i].t; }
  let Lc = Math.max(L, A + 10);
  if (Lc > Eo) Lc = Eo;                                  // (edge: a loudest dot less than 10 ms before the end: no stretch)
  if (Eo > A) { const f = (Lc - A) / (Eo - A); for (const q of amp) if (q.t > A) q.t = A + (q.t - A) * f; }   // curvatures kept
  if (pitch[pitch.length - 1].t > Lc + 1e-6) {           // pitch dots are not moved: the curve is cut at Lc, a dot is born there
    const pts = pitch; let s = 0; while (s < pts.length - 2 && Lc >= pts[s + 1].t) s++;
    const a = pts[s], b = pts[s + 1], u = (Lc - a.t) / (b.t - a.t), v = evalRaw(pts, 'f', true, Lc), q = { t: Lc, c: 0, f: v };
    pts.length = s + 1;
    if (Lc - a.t < GAP && s > 0) { a.t = Lc; a.f = v; } else { a.c = (a.c || 0) * u; pts.push(q); }
  }
  return { pitch, amp, length: Lc };
}

/** SoundSpec JSON (PLAN 4.1) -> state. E = the render length (U2: K.length after applyLength; was min(length, TF)).
 * Step 3: K carries the spec layer (applyLayer); no layer key = the layer off. */
function fromSpec(spec) {
  const a = applyLength(spec, spec.length);
  const st = { K: baseKick({ pitch: a.pitch, amp: a.amp }, a.length, spec.layer), E: 0, wave: spec.wave, subOn: !!spec.sub.on, subDb: spec.sub.db, subOct: spec.sub.octave,
    dAmt: spec.dirt.amount, dChar: spec.dirt.character, dFine: {} };
  if (spec.dirt.fine) st.dFine[st.dChar] = Object.assign({}, spec.dirt.fine);
  st.master = Master.normalize(spec.master);   // step 2: missing -> defaults (used only by the chain 'master')
  // step 3: the hold mark. B.normalize (kick.js:164) drops the extra key of a dot, so the index of the first amp dot flagged
  // "hold": true (1..n-2, after applyLength, which only moves the dots) is kept beside K. -1 = no mark.
  st.hold = -1;
  for (let i = 1; i < a.amp.length - 1; i++) if (a.amp[i].hold === true) { st.hold = i; break; }
  applySound(st);
  st.E = TF(st);
  return st;
}

/* ------------------------------------------------------------------ U3: sound chain pieces */
// kick.js:669-684 (limit), but returns the gain curve instead of changing y; null when nothing is over the ceiling
function limitGain(y, ceil) {
  const n = y.length;
  let over = false;
  for (let i = 0; i < n; i++) if (Math.abs(y[i]) > ceil) { over = true; break; }
  if (!over) return null;
  const req = new Float64Array(n);
  for (let i = 0; i < n; i++) { const a = Math.abs(y[i]); req[i] = a > ceil ? ceil / a : 1; }
  return smoothGain(req);
}
// the smoothing of limitGain (kick.js:669-684) on a ready request curve: lookahead minimum over 1.5 ms, release 60 ms, box average.
// Every stage keeps g[i] <= req[i] (the box covers j in i-L..i, and m[j] is the minimum over j..j+L, which contains i).
function smoothGain(req) {
  const n = req.length, L = Math.round(0.0015 * SR), rel = 1 - Math.exp(-1 / (0.06 * SR));
  const m = new Float64Array(n);
  for (let i = 0; i < n; i++) { let v = 1; const e = Math.min(n - 1, i + L); for (let k = i; k <= e; k++) if (req[k] < v) v = req[k]; m[i] = v; }
  let r = 1;
  for (let i = 0; i < n; i++) { r = Math.min(m[i], r + (1 - r) * rel); m[i] = r; }
  let acc = 0; const g = new Float64Array(n);
  for (let i = 0; i < n; i++) { acc += m[i]; if (i > L) acc -= m[i - L - 1]; g[i] = acc / Math.min(i + 1, L + 1); }
  return g;
}
// U3: the sub-aware limiter. The sub goes to the output unchanged, so the gain is solved for main alone: per sample the largest
// g with |g*main + sub| <= ceil (sub alone is <= ceil, scaleSub). Smoothed like limitGain, applied to main only; null when
// nothing is over the ceiling. main is Float64Array, in place.
function subLimit(main, sub, ceil) {
  const n = main.length, req = new Float64Array(n);
  let over = false;
  for (let i = 0; i < n; i++) {
    const m = main[i], s = sub ? sub[i] : 0, t = m + s;
    if (Math.abs(t) <= ceil) { req[i] = 1; continue; }
    over = true;
    req[i] = m === 0 ? 1 : Math.min(1, Math.max(0, ((t > 0 ? ceil : -ceil) - s) / m));
  }
  if (!over) return main;
  const g = smoothGain(req);
  for (let i = 0; i < n; i++) main[i] *= g[i];
  return main;
}
// U3: if the sub alone is hotter than the ceiling it is scaled once, statically (Float32 copy; nothing to do normally)
function scaleSub(K, sub) {
  if (!sub || !K.out.limit) return sub;
  const ceil = dbG(K.out.ceiling), pk = peakOf(sub);
  if (!(pk > ceil)) return sub;
  const f = ceil / pk, y = new Float32Array(sub.length);
  for (let i = 0; i < sub.length; i++) y[i] = sub[i] * f;
  return y;
}
// U3, replaces dirtMix synth-dirt.html:195-202: dirty main + clean sub. Limiter on main by (main + sub), the engine's end
// fade on main (the sub got it in its own render), then + sub. Returns { main, sub, out }, all Float32Array.
function mixParts(K, dirty, sub0) {
  const n = dirty.length, main = new Float64Array(n), sub = scaleSub(K, sub0);
  for (let i = 0; i < n; i++) main[i] = dirty[i];
  if (K.out.limit) subLimit(main, sub, dbG(K.out.ceiling));
  const fl = Math.min(Math.round(0.005 * SR), Math.floor(n * 0.1));
  for (let i = 0; i < fl; i++) main[n - 1 - i] *= 0.5 - 0.5 * Math.cos(Math.PI * i / fl);
  const out = new Float32Array(n);
  for (let i = 0; i < n; i++) out[i] = main[i] + (sub ? sub[i] : 0);
  return { main: Float32Array.from(main), sub: sub || null, out };
}

// synth-dirt.html:188-194 (no cache). U3: the body render has no limiter and no sub; out.gain has no push.
function cleanParts(st, q) {
  const K = st.K;
  K.length = TF(st);
  const b = B.render(K, { oversample: q, noLimit: true, mute: NOSUB });
  return { q, body: b.samples, freq: b.freq, pk: peakOf(b.samples), sub: K.sub.level > 0 ? B.render(K, { oversample: q, noLimit: true, mute: SUBMUTE }).samples : null };
}

// synth-dirt.html:203-207 (no fx maps) and rerender :538-552 for the no-dirt path, both in the U3 chain.
// Returns { c, set, ex, parts } ; ex = null without dirt. parts = mixParts(...)
function dirtRender(st, q) {
  const c = cleanParts(st, q), set = dSet(st);
  let ex = null, dirty = c.body;
  if (st.dAmt > 0) { ex = Dirt.processEx(c.body, set, { freq: c.freq, truePeak: dTp(c.pk) }); dirty = ex.samples; }
  return { c, set, ex, parts: mixParts(st.K, dirty, c.sub) };
}

/* ------------------------------------------------------------------ step 2: the chain 'master' (see the head comment) */
const isMaster = (opts) => !!opts && opts.chain === 'master';
const f32 = (x) => Float32Array.from(x);
// the end fade of mixParts (lines 178-179 above) on a Float64 copy of the main
function fadeMain(x) {
  const n = x.length, main = new Float64Array(n);
  for (let i = 0; i < n; i++) main[i] = x[i];
  const fl = Math.min(Math.round(0.005 * SR), Math.floor(n * 0.1));
  for (let i = 0; i < fl; i++) main[n - 1 - i] *= 0.5 - 0.5 * Math.cos(Math.PI * i / fl);
  return main;
}
/** The master in place of mixParts: dirty main (+ end fade) -> Master.processEx with the unscaled sub. Returns
 * { out, outR, main, mainR, sub, subGain, subPk } (Float32Array; outR/mainR null when R does not exist, sub null without sub;
 * subPk = the sample peak of the unscaled sub, for the C4 check). */
function masterParts(ms, dirty, sub0) {
  const n = dirty.length, sub = sub0 && sub0.length ? sub0 : null;
  const r = Master.processEx(fadeMain(dirty), ms, { sub, float64: true, parts: true });
  const hasR = ms.wide.amount > 0, mc = hasR && ms.wide.monoCheck, stereo = hasR && !mc;
  const main = new Float32Array(n);
  for (let i = 0; i < n; i++) main[i] = mc ? 0.5 * (r.main.left[i] + r.main.right[i]) : r.main.left[i];
  let subOut = null;
  if (sub) { subOut = new Float32Array(n); for (let i = 0; i < n; i++) subOut[i] = sub[i] * r.subGain; }
  return { out: f32(r.left), outR: stereo ? f32(r.right) : null, main, mainR: stereo ? f32(r.main.right) : null, sub: subOut,
    subGain: r.subGain, subPk: sub ? peakOf(sub) : 0 };
}
/** The sound in the chain 'master': { samples, samplesR, main, mainR, sub, subGain, subPk, pk, ex }, all cut to E. */
function soundMaster(st, q) {
  st.K.length = TF(st); q = q || 4;
  const c = cleanParts(st, q), set = dSet(st);
  let ex = null, dirty = c.body;
  if (st.dAmt > 0) { ex = Dirt.processEx(c.body, set, { freq: c.freq, truePeak: dTp(c.pk) }); dirty = ex.samples; }
  const p = masterParts(Master.normalize(st.master), dirty, c.sub), E = st.E, cut = (x) => (x ? cutTo(x, E) : null);
  return { samples: cut(p.out), samplesR: cut(p.outR), main: cut(p.main), mainR: cut(p.mainR), sub: cut(p.sub),
    subGain: p.subGain, subPk: p.subPk, pk: c.pk, ex };
}

/** renderSound(st, q) = rerender synth-dirt.html:538-552: the whole sound at oversample q, cut to E. U3 chain.
 * opts { chain: 'master' } -> the left channel of the chain 'master'. */
function renderSound(st, q, opts) {
  if (isMaster(opts)) return soundMaster(st, q).samples;
  st.K.length = TF(st); q = q || 4;
  return cutTo(dirtRender(st, q).parts.out, st.E);
}
/** The same with the parts: { samples, main, sub } (main = processed main, sub = the clean sub or null). out - main == sub.
 * opts { chain: 'master' } -> soundMaster(st, q). */
function renderSoundParts(st, q, opts) {
  if (isMaster(opts)) return soundMaster(st, q);
  st.K.length = TF(st); q = q || 4;
  const d = dirtRender(st, q), p = d.parts;
  return { samples: cutTo(p.out, st.E), main: cutTo(p.main, st.E), sub: p.sub ? cutTo(p.sub, st.E) : null, pk: d.c.pk, ex: d.ex };
}

/* ------------------------------------------------------------------ notes */
// synth-dirt.html:563-569
function holdPoint(st) {
  const Q = st.K.body.pitch, len = st.E;
  // step 3 (PLAN 3.3): a marked amp dot is the hold point: its time after applyLength, no 25 % floor. Without the mark
  // (st.hold undefined or -1, the page states too) the rule below is unchanged.
  if (st.hold >= 0) return clamp(st.K.body.amp[st.hold].t, 1, Math.min(len, HOLD_MAX));
  let th = Math.min(Q[Q.length - 1].t, len, HOLD_MAX), peak = 0;
  for (let t = 0; t <= len; t += 1) peak = Math.max(peak, gAt(st, t));
  while (th > 1 && gAt(st, th) < peak * HOLD_FLOOR) th -= 1;
  return Math.max(1, th);
}
// synth-dirt.html:570-577
function cutAt(pts, key, log, th) {
  const out = []; let i = 0;
  for (; i < pts.length && pts[i].t < th - 1e-6; i++) { const q = { t: pts[i].t, c: pts[i].c || 0 }; q[key] = pts[i][key]; out.push(q); }
  if (i < pts.length && out.length) { const a = out[out.length - 1]; a.c = a.c * (th - a.t) / (pts[i].t - a.t); }
  const e = { t: th, c: 0 }; e[key] = evalRaw(pts, key, log, th); out.push(e);
  return out;
}
// synth-dirt.html:585-591 (the geometry of the loop, taken out of note() with the same lines)
function holdGeom(st, semi) {
  const K = st.K;
  const ratio = Math.pow(2, semi / 12), len = st.E, th = holdPoint(st), up = (q) => ({ t: q.t, f: clamp(q.f * ratio, 20, 5000), c: q.c || 0 });
  const fh = clamp(fAt(st, th) * ratio, 20, 5000), per = SR / fh, MM = K.sub.level > 0 ? Math.pow(2, -K.sub.octave) : 1;
  let k = MM, err = 9;
  for (let j = MM; j === MM || j * per <= SR * LOOP_MAX; j += MM) { const e = Math.abs(j * per - Math.round(j * per)); if (e < err - 1e-9) { err = e; k = j; } if (err < 1e-6) break; }
  const s0 = Math.round((th + 8) * SP), s1 = s0 + Math.round(k * per);
  return { ratio, len, th, up, fh, per, MM, k, err, s0, s1 };
}

// Step 3 (PLAN 3.6, W4-C; our adaptation, the page has no layer): the h main of a held take. The noise grain is normalised over
// the whole buffer (kick.js:441-447), so a short h render would change the noise level. With noise (level > 0) and o longer than
// h, h is rendered max(h, o) long and cut back to the h sample count; the render's own end fade (kick.js:657-658) is then put
// at the h end with fl from the h count. freq / amp are cut too (the dirt reads freq). Noise level 0: the plain render.
// sound.cpp renderHMain is the same lines.
function renderHMain(ph, po, Q) {
  const lenS = (p) => Math.max(1, Math.round((B.normalize(p).length / 1000) * SR)), n = lenS(ph);
  if (!(ph.noise && ph.noise.level > 0) || lenS(po) <= n) return B.render(ph, Q);
  const pl = clone(ph); pl.length = po.length;
  const r = B.render(pl, Q), samples = r.samples.slice(0, n), fl = Math.min(Math.round(0.005 * SR), Math.floor(n * 0.1));
  for (let i = 0; i < fl; i++) samples[n - 1 - i] *= 0.5 - 0.5 * Math.cos(Math.PI * i / fl);
  return Object.assign({}, r, { samples, freq: r.freq.slice(0, n), amp: r.amp.slice(0, n) });
}

// synth-dirt.html:208-232 (env dropped). U3: the sub-aware limiter and the sub are added after the dirt.
function dirtTakes(st, po, ph, len, th, s0, s1, fh) {
  const K = st.K;
  const set = dSet(st), Q = { oversample: NOTE_Q, noLimit: true, mute: NOSUB }, QS = { oversample: NOTE_Q, noLimit: true, mute: SUBMUTE }, sub = po.sub.level > 0;
  const ro = B.render(po, Q), pk = peakOf(ro.samples), tp = dTp(pk), ex = Dirt.processEx(ro.samples, set, { freq: ro.freq, truePeak: tp });
  const o = cutTo(mixParts(po, ex.samples, sub ? B.render(po, QS).samples : null).out, len);
  const rh = renderHMain(ph, po, Q), hb = rh.samples, hs0 = sub ? B.render(ph, QS).samples : null;
  const melt = (x) => { for (let i = 0; i < LOOP_XF; i++) { const w = (i + 1) / LOOP_XF; x[s1 - LOOP_XF + i] = x[s1 - LOOP_XF + i] * (1 - w) + x[s0 - LOOP_XF + i] * w; } };
  melt(hb); if (hs0) melt(hs0);
  const hs = scaleSub(ph, hs0);                                                      // U3 (same scale for the loop below)
  const same = { level: pk, gain: ex.gain, ceiling: pk, truePeak: tp };
  const h = mixParts(ph, Dirt.processEx(hb, set, Object.assign({ freq: rh.freq }, same)).samples, hs0).out;
  const Lp = s1 - s0, exl = Dirt.processEx(hb.slice(s0, s1), set, Object.assign({ note: fh, loop: true }, same)), dl = exl.samples;
  const reps = Math.ceil(0.4 * SR / Lp) + 2, ym = new Float64Array(reps * Lp), ys = hs ? new Float64Array(reps * Lp) : null;
  for (let k = 0; k < reps; k++) for (let i = 0; i < Lp; i++) { ym[k * Lp + i] = dl[i]; if (hs) ys[k * Lp + i] = hs[s0 + i]; }
  if (K.out.limit) subLimit(ym, ys, dbG(K.out.ceiling));                             // U3: the gain from (main + sub), applied to main
  const y = ym; if (ys) for (let i = 0; i < y.length; i++) y[i] += ys[i];
  const off = (reps - 2) * Lp, xa = Math.round(th * SP) + 48, xb = s0 - 48;
  for (let i = xa; i < h.length; i++) { const w = i >= xb ? 1 : (i - xa) / (xb - xa), ww = w * w * (3 - 2 * w); h[i] = h[i] * (1 - ww) + y[off + ((((i - s0) % Lp) + Lp) % Lp)] * ww; }
  return { o, h };
}
// synth-dirt.html:596-600 (no dirt), in the U3 chain: main without sub and limiter, then the sub-aware limiter and the sub
function plainTakes(st, po, ph, len, s0, s1) {
  const Q = { oversample: NOTE_Q, noLimit: true, mute: NOSUB }, QS = { oversample: NOTE_Q, noLimit: true, mute: SUBMUTE }, sub = po.sub.level > 0;
  const o = cutTo(mixParts(po, B.render(po, Q).samples, sub ? B.render(po, QS).samples : null).out, len);
  const hb = renderHMain(ph, po, Q).samples, hs = sub ? B.render(ph, QS).samples : null;
  const melt = (x) => { for (let i = 0; i < LOOP_XF; i++) { const w = (i + 1) / LOOP_XF; x[s1 - LOOP_XF + i] = x[s1 - LOOP_XF + i] * (1 - w) + x[s0 - LOOP_XF + i] * w; } };
  melt(hb); if (hs) melt(hs);
  return { o, h: mixParts(ph, hb, hs).out };
}

/* ------------------------------------------------------------------ step 2: takes in the chain 'master' (head comment) */
// the melt of dirtTakes / plainTakes (same lines)
function meltLoop(x, s0, s1) { for (let i = 0; i < LOOP_XF; i++) { const w = (i + 1) / LOOP_XF; x[s1 - LOOP_XF + i] = x[s1 - LOOP_XF + i] * (1 - w) + x[s0 - LOOP_XF + i] * w; } }
/** The held loop through Master.processEx(loop: true), sub added outside at gs, cross-faded into hp.out / hp.outR (in place).
 * cut = the loop main (length s1 - s0), hs = the melted unscaled sub of h or null. Returns y.subGain (meter loopSubGain). */
function heldLoop(ms, hp, cut, hs, th, s0, s1) {
  const Lp = s1 - s0, gs = hp.subGain, subcut = hs ? new Float64Array(Lp) : null;
  if (subcut) for (let i = 0; i < Lp; i++) subcut[i] = hs[s0 + i] * gs;
  const y = Master.processEx(cut, ms, { sub: subcut, loop: true, float64: true, parts: true });
  const hasR = ms.wide.amount > 0, mc = hasR && ms.wide.monoCheck, stereo = hasR && !mc;
  const lL = new Float64Array(Lp), lR = stereo ? new Float64Array(Lp) : null, yl = y.main.left, yr = y.main.right;
  for (let i = 0; i < Lp; i++) {
    const sv = subcut ? subcut[i] : 0;
    lL[i] = (mc ? 0.5 * (yl[i] + yr[i]) : yl[i]) + sv;
    if (lR) lR[i] = yr[i] + sv;
  }
  const h = hp.out, hR = hp.outR, xa = Math.round(th * SP) + 48, xb = s0 - 48;
  for (let i = xa; i < h.length; i++) {
    const w = i >= xb ? 1 : (i - xa) / (xb - xa), ww = w * w * (3 - 2 * w), k = (((i - s0) % Lp) + Lp) % Lp;
    h[i] = h[i] * (1 - ww) + lL[k] * ww;
    if (hR) hR[i] = hR[i] * (1 - ww) + lR[k] * ww;
  }
  return y.subGain;
}
// dirtTakes in the chain 'master': o and h through masterParts, the dirty loop through heldLoop
function dirtTakesM(st, po, ph, len, th, s0, s1, fh) {
  const ms = Master.normalize(st.master), set = dSet(st), Q = { oversample: NOTE_Q, noLimit: true, mute: NOSUB }, QS = { oversample: NOTE_Q, noLimit: true, mute: SUBMUTE }, sub = po.sub.level > 0;
  const ro = B.render(po, Q), pk = peakOf(ro.samples), tp = dTp(pk), ex = Dirt.processEx(ro.samples, set, { freq: ro.freq, truePeak: tp });
  const op = masterParts(ms, ex.samples, sub ? B.render(po, QS).samples : null);
  const rh = renderHMain(ph, po, Q), hb = rh.samples, hs = sub ? B.render(ph, QS).samples : null;
  meltLoop(hb, s0, s1); if (hs) meltLoop(hs, s0, s1);
  const same = { level: pk, gain: ex.gain, ceiling: pk, truePeak: tp };
  const hp = masterParts(ms, Dirt.processEx(hb, set, Object.assign({ freq: rh.freq }, same)).samples, hs);
  const dl = Dirt.processEx(hb.slice(s0, s1), set, Object.assign({ note: fh, loop: true }, same)).samples;
  const loopSubGain = heldLoop(ms, hp, dl, hs, th, s0, s1);
  return { o: cutTo(op.out, len), oR: op.outR ? cutTo(op.outR, len) : null, h: hp.out, hR: hp.outR,
    subGain: hp.subGain, subGainO: op.subGain, loopSubGain, subPk: { o: op.subPk, h: hp.subPk } };
}
// plainTakes in the chain 'master': the same without dirt; the loop cut is the melted hb[s0..s1]
function plainTakesM(st, po, ph, len, th, s0, s1) {
  const ms = Master.normalize(st.master), Q = { oversample: NOTE_Q, noLimit: true, mute: NOSUB }, QS = { oversample: NOTE_Q, noLimit: true, mute: SUBMUTE }, sub = po.sub.level > 0;
  const op = masterParts(ms, B.render(po, Q).samples, sub ? B.render(po, QS).samples : null);
  const hb = renderHMain(ph, po, Q).samples, hs = sub ? B.render(ph, QS).samples : null;
  meltLoop(hb, s0, s1); if (hs) meltLoop(hs, s0, s1);
  const hp = masterParts(ms, hb, hs);
  const loopSubGain = heldLoop(ms, hp, hb.slice(s0, s1), hs, th, s0, s1);
  return { o: cutTo(op.out, len), oR: op.outR ? cutTo(op.outR, len) : null, h: hp.out, hR: hp.outR,
    subGain: hp.subGain, subGainO: op.subGain, loopSubGain, subPk: { o: op.subPk, h: hp.subPk } };
}

/** note(st, semi) = synth-dirt.html:582-606 (no cache, env dropped): { semi, o, h, th, len, s0, s1, rel, relDur, k, err, fh }
 * opts { chain: 'master' }: takes from dirtTakesM / plainTakesM, plus { oR, hR, subGain, subGainO, loopSubGain, subPk }. */
function note(st, semi, opts) {
  const K = st.K;
  const g = holdGeom(st, semi), { ratio, len, th, up, fh, per, k, err, s0, s1 } = g;
  const po = clone(K); po.length = TF(st); po.body.pitch = K.body.pitch.map(up);
  const ph = clone(K);
  ph.length = (s1 + 480) / SP; ph.body.pitch = cutAt(K.body.pitch, 'f', true, th).map(up); ph.body.amp = cutAt(K.body.amp, 'g', false, th);
  const mc = isMaster(opts);
  const tk = mc ? (st.dAmt > 0 ? dirtTakesM(st, po, ph, len, th, s0, s1, fh) : plainTakesM(st, po, ph, len, th, s0, s1))
    : st.dAmt > 0 ? dirtTakes(st, po, ph, len, th, s0, s1, fh) : plainTakes(st, po, ph, len, s0, s1), o = tk.o, h = tk.h;
  const gh = gAt(st, th), D = Math.max(5, Math.min(len - th, REL_MAX)), dt = 0.25, m = Math.round(D / dt) + 1, wn = Math.max(2, Math.round(Math.min(6, D / 2) / dt));
  const pad = new Float32Array(m + 2 * wn).fill(1, 0, wn), win = new Float32Array(wn), rel = new Float32Array(m + wn + 1); let ws = 0;
  for (let i = 0; i < m - 1; i++) pad[wn + i] = gh > 0 ? clamp(gAt(st, th + (len - th) * i / (m - 1)) / gh, 0, 4) : 0;
  for (let j = 0; j < wn; j++) { win[j] = 1 - Math.cos(2 * Math.PI * (j + 0.5) / wn); ws += win[j]; }
  for (let i = 0; i < rel.length; i++) { let a = 0; for (let j = 0; j < wn; j++) a += win[j] * pad[i + j]; rel[i] = a / ws; }
  rel[0] = 1; rel[rel.length - 1] = 0;
  const res = { semi, o, h, th, len, s0, s1, rel, relDur: (rel.length - 1) * dt / 1000, k, err, fh };
  if (mc) Object.assign(res, { oR: tk.oR, hR: tk.hR, subGain: tk.subGain, subGainO: tk.subGainO, loopSubGain: tk.loopSubGain, subPk: tk.subPk });
  return res;
}

/** Test helper (not page code): the loop slice of the held take of `semi` for the dirt loop golden case, with the ctx that
 * dirtTakes passes for it (synth-dirt.html:209-224). Same lines as dirtTakes; the dirt itself is not run on the slice. */
function loopBody(st, semi) {
  const K = st.K, set = dSet(st), g = holdGeom(st, semi), { len, th, up, fh, s0, s1 } = g;
  const Q = { oversample: NOTE_Q, noLimit: true, mute: NOSUB };
  const po = clone(K); po.length = TF(st); po.body.pitch = K.body.pitch.map(up);
  const ph = clone(K);
  ph.length = (s1 + 480) / SP; ph.body.pitch = cutAt(K.body.pitch, 'f', true, th).map(up); ph.body.amp = cutAt(K.body.amp, 'g', false, th);
  const ro = B.render(po, Q), pk = peakOf(ro.samples), tp = dTp(pk), ex = Dirt.processEx(ro.samples, set, { freq: ro.freq, truePeak: tp });
  const hb = renderHMain(ph, po, Q).samples;
  for (let i = 0; i < LOOP_XF; i++) { const w = (i + 1) / LOOP_XF; hb[s1 - LOOP_XF + i] = hb[s1 - LOOP_XF + i] * (1 - w) + hb[s0 - LOOP_XF + i] * w; }
  return { input: hb.slice(s0, s1), ctx: { note: fh, loop: true, level: pk, gain: ex.gain, ceiling: pk, truePeak: tp }, s0, s1, fh };
}

module.exports = { B, Dirt, Master, SR, SP, FACTORY, SHAPE, WAVES, DCH, NOTE_Q, LOOP_XF, SUB_MIN, SUB_DEF, OUT_DB,
  baseKick, TF, applySound, dSet, peakOf, dTp, evalRaw, fAt, gAt, cutTo, applyLength, fromSpec,
  limitGain, smoothGain, subLimit, scaleSub, mixParts, mixPartsV1: mixParts, cleanParts, dirtRender, renderSound, renderSoundParts,
  masterParts, soundMaster, heldLoop, dirtTakesM, plainTakesM,
  holdPoint, cutAt, holdGeom, loopBody, dirtTakes, plainTakes, note, clone, dbG };
