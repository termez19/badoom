/* BADOOM master: the output section after the kick and the dirt. Three stages, each one icon with one main amount:
 *   FILTER (bipolar: down = low-pass closing, up = high-pass rising) -> WIDE (stereo width of the highs only)
 *   -> CLIP / LIMIT (push into the output ceiling) -> + clean SUB (mono, centre, untouched) -> out (stereo).
 * Works on rendered buffers (mono, 48 kHz, the kick.js rate) and returns { left, right }.
 * Node:    const Master = require('./master.js')
 * Browser: <script src="master.js"></script>  -> window.BadoomMaster
 * Stands alone (does not need kick.js or dirt.js). API: see ENGINE.md, section "master.js".
 *
 * Main (body/click/dirt) ---> FILTER ---> WIDE: L = M + S, R = M - S ---> CLIP/LIMIT (gain from main + sub, applied to
 *                                          S = width x quadrature(highs of M)    main only) ---> (+) ---> L, R
 * Sub (clean sine) -------------------------------------------------------------------------------^  (both channels)
 */
(function (root, factory) {
  const M = factory();
  if (typeof module === 'object' && module.exports) module.exports = M;
  if (root) root.BadoomMaster = M;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const SR = 48000, TWO_PI = Math.PI * 2;
  const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
  const num = (v, d) => (typeof v === 'number' && isFinite(v) ? v : d);
  const now = () => (typeof performance !== 'undefined' ? performance.now() : Date.now());
  const smooth = (x) => { x = clamp(x, 0, 1); return x * x * (3 - 2 * x); };
  const dbToGain = (db) => Math.pow(10, db / 20);
  const gainToDb = (g) => 20 * Math.log10(Math.max(g, 1e-12));
  const i0 = (x) => { let s = 1, t = 1; for (let k = 1; k < 50; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; if (t < 1e-14 * s) break; } return s; };
  const kaiser = (r, beta) => (Math.abs(r) >= 1 ? 0 : i0(beta * Math.sqrt(1 - r * r)) / i0(beta));

  /* ------------------------------------------------------------------ settings */
  const PUSH_DB = 18, BOTH_DB = 3, CATCH_MS = 10, SUB_SPLIT = 90, TRAVEL = 0.05;
  const SCHEMA = {
    filter: {
      amount: { min: -1, max: 1, def: 0, what: 'down = low-pass 20 kHz -> 80 Hz, up = high-pass 20 Hz -> 2 kHz (log), 0 = off' },
      slope: { options: [12, 24], def: 12, unit: 'dB/oct' },
      res: { min: 0, max: 0.9, def: 0, what: 'resonance: 0 = flat (Butterworth), 0.9 = about +9 dB peak' },
      keepSub: { def: false, hz: SUB_SPLIT, what: 'the high-pass leaves everything under ~90 Hz alone' },
    },
    wide: {
      amount: { min: 0, max: 1, def: 0, what: 'width of the highs: 0 = mono (bit-identical), 1 = L/R uncorrelated above the crossover' },
      xover: { min: 300, max: 8000, def: 1500, unit: 'Hz', scale: 'log', what: 'below this the sound stays mono' },
      monoCheck: { def: false, what: 'listen to (L + R) / 2 in both channels' },
    },
    out: {
      push: { min: 0, max: 1, def: 0, db: PUSH_DB, what: 'gain into the stage, 0..+18 dB' },
      mode: { options: ['clip', 'limit', 'both'], def: 'limit' },
      knee: { min: 0, max: 1, def: 0.35, what: 'clip: 0 = hard corner, 1 = soft (bends from 10 % of the ceiling)' },
      release: { min: 10, max: 500, def: 60, unit: 'ms', scale: 'log', what: 'limit / both' },
      ceiling: { min: -12, max: 0, def: -0.3, unit: 'dBFS', what: 'true-peak ceiling of the whole output (main + sub)' },
    },
  };
  function defaults() {
    return { filter: { amount: 0, slope: 12, res: 0, keepSub: false }, wide: { amount: 0, xover: 1500, monoCheck: false },
      out: { push: 0, mode: 'limit', knee: 0.35, release: 60, ceiling: -0.3 } };
  }
  function normalize(s) {
    s = s || {}; const f = s.filter || {}, w = s.wide || {}, o = s.out || {}, S = SCHEMA;
    return {
      filter: { amount: clamp(num(f.amount, 0), -1, 1), slope: num(f.slope, 12) >= 18 ? 24 : 12, res: clamp(num(f.res, 0), 0, 0.9), keepSub: !!f.keepSub },
      wide: { amount: clamp(num(w.amount, 0), 0, 1), xover: clamp(num(w.xover, 1500), S.wide.xover.min, S.wide.xover.max), monoCheck: !!w.monoCheck },
      out: { push: clamp(num(o.push, 0), 0, 1), mode: S.out.mode.options.indexOf(o.mode) >= 0 ? o.mode : 'limit', knee: clamp(num(o.knee, 0.35), 0, 1),
        release: clamp(num(o.release, 60), 10, 500), ceiling: clamp(num(o.ceiling, -0.3), -12, 0) },
    };
  }

  /* ------------------------------------------------------------------ biquads (RBJ, transposed direct form II, float64) */
  function biquad(type, f, q) {
    const w0 = (TWO_PI * clamp(f, 1, SR * 0.49)) / SR, cw = Math.cos(w0), sw = Math.sin(w0), alpha = sw / (2 * q);
    let b0, b1, b2; const a0 = 1 + alpha, a1 = -2 * cw, a2 = 1 - alpha;
    if (type === 'lp') { b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; } else { b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; }
    return { b0: b0 / a0, b1: b1 / a0, b2: b2 / a0, a1: a1 / a0, a2: a2 / a0 };
  }
  function bqFwd(c, x) {
    let z1 = 0, z2 = 0; const { b0, b1, b2, a1, a2 } = c;
    for (let i = 0, n = x.length; i < n; i++) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  function bqRev(c, x) {
    let z1 = 0, z2 = 0; const { b0, b1, b2, a1, a2 } = c;
    for (let i = x.length - 1; i >= 0; i--) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  function bqH(c, f) { // complex response [re, im] at f Hz
    const w = (TWO_PI * f) / SR, cr = Math.cos(w), ci = -Math.sin(w), c2r = Math.cos(2 * w), c2i = -Math.sin(2 * w);
    const nr = c.b0 + c.b1 * cr + c.b2 * c2r, ni = c.b1 * ci + c.b2 * c2i, dr = 1 + c.a1 * cr + c.a2 * c2r, di = c.a1 * ci + c.a2 * c2i, d = dr * dr + di * di;
    return [(nr * dr + ni * di) / d, (ni * dr - nr * di) / d];
  }
  const BW4 = [0.5411961001461969, 1.3065629648763766];

  /* ------------------------------------------------------------------ FILTER */
  /** The cutoff for a main amount: { type: 'lp' | 'hp' | 'off', hz }. */
  function cutoff(amount) {
    const a = clamp(num(amount, 0), -1, 1);
    if (a < 0) return { type: 'lp', hz: 20000 * Math.pow(80 / 20000, -a) };
    if (a > 0) return { type: 'hp', hz: 20 * Math.pow(2000 / 20, a) };
    return { type: 'off', hz: 0 };
  }
  const resK = (res) => Math.pow(1 - clamp(res, 0, 0.9), -0.6); // Q multiplier: 1 (flat) .. 3.98 at 0.9 (about +9 dB)
  function filterCoefs(f) {
    const c = cutoff(f.amount); if (c.type === 'off') return null;
    const k = resK(f.res);
    const list = f.slope === 24 ? [biquad(c.type, c.hz, BW4[0]), biquad(c.type, c.hz, BW4[1] * k)] : [biquad(c.type, c.hz, Math.SQRT1_2 * k)];
    return { type: c.type, hz: c.hz, list, t: smooth(Math.abs(f.amount) / TRAVEL), keep: f.keepSub && c.type === 'hp' };
  }
  let SPLIT = null;
  /** FILTER on a Float64Array (returns a new array). */
  function filterRun(x, f) {
    const fc = filterCoefs(f); if (!fc) return Float64Array.from(x);
    const n = x.length; let low = null, y;
    if (fc.keep) { // zero-phase split: low = forward + backward 2nd-order low-pass, high = x - low (complementary, no phase)
      if (!SPLIT) SPLIT = biquad('lp', SUB_SPLIT, Math.SQRT1_2);
      low = Float64Array.from(x); bqFwd(SPLIT, low); bqRev(SPLIT, low);
      y = new Float64Array(n); for (let i = 0; i < n; i++) y[i] = x[i] - low[i];
    } else y = Float64Array.from(x);
    for (const c of fc.list) bqFwd(c, y);
    if (low) for (let i = 0; i < n; i++) y[i] += low[i];
    if (fc.t < 1) for (let i = 0; i < n; i++) y[i] = x[i] + fc.t * (y[i] - x[i]); // first 5 % of the travel: dry -> wet
    return y;
  }
  /** Response of the FILTER in dB at the given frequencies (to draw the curve). */
  function filterResponse(settings, freqs) {
    const f = normalize({ filter: settings && settings.filter ? settings.filter : settings }).filter, fc = filterCoefs(f), out = new Float64Array(freqs.length);
    if (!fc) return out;
    for (let j = 0; j < freqs.length; j++) {
      let re = 1, im = 0;
      for (const c of fc.list) { const h = bqH(c, freqs[j]); const r = re * h[0] - im * h[1]; im = re * h[1] + im * h[0]; re = r; }
      if (fc.keep) { const h = bqH(SPLIT || (SPLIT = biquad('lp', SUB_SPLIT, Math.SQRT1_2)), freqs[j]), G = h[0] * h[0] + h[1] * h[1]; re = G + (1 - G) * re; im = (1 - G) * im; }
      re = 1 + fc.t * (re - 1); im = fc.t * im;
      out[j] = 10 * Math.log10(Math.max(re * re + im * im, 1e-30));
    }
    return out;
  }

  /* ------------------------------------------------------------------ WIDE */
  // Side = width x quadrature (90 degrees, Hilbert) of the highs. Highs = zero-phase high-pass (Butterworth-4 forward and
  // backward: -6 dB at the crossover, -48 dB an octave below). The Hilbert FIR is antisymmetric and centred on 0, so its
  // phase is exactly 90 degrees at every frequency: each channel is |1 +- j w A(f)| >= 1, smooth, no comb; L + R = 2 M.
  const hilCache = new Map();
  function hilbert(xover) {
    const K = Math.min(255, Math.max(15, Math.round((3 * SR) / xover) | 1)); // largest odd offset
    let h = hilCache.get(K); if (h) return h;
    h = new Float64Array((K + 1) / 2); // h[i] for offset 2i+1
    for (let i = 0; i < h.length; i++) { const k = 2 * i + 1; h[i] = (2 / (Math.PI * k)) * kaiser(k / (K + 2), 8); }
    hilCache.set(K, h); return h;
  }
  /** The side signal S (Float64Array) for a mid signal: L = M + S, R = M - S. */
  function wideSide(x, w, xover, fadeIn) {
    const n = x.length, hp = Float64Array.from(x), c1 = biquad('hp', xover, BW4[0]), c2 = biquad('hp', xover, BW4[1]);
    // a buffer that starts with a jump (a kick at its peak): the side is made from a softly started copy and fades in too,
    // so the non-causal filters cut off at sample 0 leave nothing under the crossover (1.5 periods of the crossover, >= 0.5 ms)
    const F = fadeIn ? Math.min(n, Math.round(SR * Math.max(0.0005, 1.5 / xover))) : 0, fw = (i) => 0.5 - 0.5 * Math.cos((Math.PI * i) / F);
    for (let i = 0; i < F; i++) hp[i] *= fw(i);
    bqFwd(c1, hp); bqFwd(c2, hp); bqRev(c1, hp); bqRev(c2, hp);
    const h = hilbert(xover), H = h.length, K = 2 * H - 1, S = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      let acc = 0;
      if (i >= K && i + K < n) { for (let j = 0, k = 1; j < H; j++, k += 2) acc += h[j] * (hp[i - k] - hp[i + k]); }
      else { for (let j = 0, k = 1; j < H; j++, k += 2) { const a = i - k, b = i + k; acc += h[j] * ((a >= 0 ? hp[a] : 0) - (b < n ? hp[b] : 0)); } }
      S[i] = w * acc;
    }
    for (let i = 0; i < F; i++) S[i] *= fw(i);
    return S;
  }
  /** Magnitude (linear) of the side path relative to the mid at f Hz, width 1 (A(f) above). */
  function sideGain(xover, f) {
    const c1 = biquad('hp', xover, BW4[0]), c2 = biquad('hp', xover, BW4[1]), a = bqH(c1, f), b = bqH(c2, f);
    const hp2 = (a[0] * a[0] + a[1] * a[1]) * (b[0] * b[0] + b[1] * b[1]);
    const h = hilbert(xover), w = (TWO_PI * f) / SR; let s = 0;
    for (let j = 0; j < h.length; j++) s += 2 * h[j] * Math.sin(w * (2 * j + 1));
    return hp2 * Math.abs(s);
  }

  /* ------------------------------------------------------------------ CLIP (4x, centred half-band stages, zero delay) */
  function halfband(N, beta) {
    const Mid = (N - 1) / 2, c = new Float64Array((Mid + 1) / 2); let s = 0;
    for (let i = 0; i < c.length; i++) { const o = 2 * i + 1; c[i] = (Math.sin((Math.PI * o) / 2) / (Math.PI * o)) * kaiser(o / (Mid + 1), beta); s += c[i]; }
    for (let i = 0; i < c.length; i++) c[i] *= 0.25 / s; // centre tap exactly 0.5, odd taps sum to 0.5: x passes on the even samples
    return c;
  }
  const HB1 = halfband(71, 8), HB2 = halfband(23, 8); // 48 -> 96 kHz (flat to 20 kHz), 96 -> 192 kHz
  function up2(x, c) {
    const n = x.length, y = new Float64Array(2 * n), K = c.length;
    for (let j = 0; j < n; j++) {
      y[2 * j] = x[j];
      let acc = 0;
      if (j - K + 1 >= 0 && j + K < n) { for (let i = 0; i < K; i++) acc += c[i] * (x[j - i] + x[j + 1 + i]); }
      else { for (let i = 0; i < K; i++) { const a = j - i, b = j + 1 + i; acc += c[i] * ((a >= 0 ? x[a] : 0) + (b < n ? x[b] : 0)); } }
      y[2 * j + 1] = 2 * acc;
    }
    return y;
  }
  function down2(y, c) {
    const n = y.length >> 1, out = new Float64Array(n), K = c.length, L = y.length;
    for (let j = 0; j < n; j++) {
      const m = 2 * j; let acc = 0.5 * y[m];
      if (m - 2 * K + 1 >= 0 && m + 2 * K - 1 < L) { for (let i = 0, o = 1; i < K; i++, o += 2) acc += c[i] * (y[m - o] + y[m + o]); }
      else { for (let i = 0, o = 1; i < K; i++, o += 2) { const a = m - o, b = m + o; acc += c[i] * ((a >= 0 ? y[a] : 0) + (b < L ? y[b] : 0)); } }
      out[j] = acc;
    }
    return out;
  }
  // the curve: straight up to 1 - k, a quadratic knee, flat (exactly 1) from 1 + k; and its antiderivative
  function clipF(u, k) {
    const a = u < 0 ? -u : u; let v;
    if (a <= 1 - k) v = a; else if (a >= 1 + k) v = 1; else { const r = 1 + k - a; v = 1 - (r * r) / (4 * k); }
    return u < 0 ? -v : v;
  }
  function clipFI(u, k) {
    const a = u < 0 ? -u : u, e = 1 - k;
    if (a <= e) return 0.5 * a * a;
    if (k <= 0) return 0.5 + (a - 1);
    if (a < 1 + k) { const r = 1 + k - a; return 0.5 * e * e + (a - e) - (8 * k * k * k - r * r * r) / (12 * k); }
    return 0.5 * e * e + 2 * k - (2 * k * k) / 3 + (a - 1 - k);
  }
  const ADAA_FIX = 0.27; // 3-tap fix for the cos^2 droop of the centred antiderivative step (+-0.03 dB to 20 kHz)
  /** Clip x against thr (number or Float64Array per sample at 48 kHz) with knee k, 4x oversampled, anti-aliased. New array. */
  function clipRun(x, thr, k) {
    const n = x.length, flat = typeof thr === 'number';
    const u0 = new Float64Array(n);
    for (let i = 0; i < n; i++) u0[i] = x[i] / (flat ? thr : thr[i]);
    const u = up2(up2(u0, HB1), HB2), N = u.length, d = new Float64Array(N);
    const Fu = new Float64Array(N); for (let i = 0; i < N; i++) Fu[i] = clipFI(u[i], k);
    for (let i = 0; i < N - 1; i++) { const a = u[i], b = u[i + 1], dd = b - a; d[i] = dd > 1e-5 || dd < -1e-5 ? (Fu[i + 1] - Fu[i]) / dd : clipF(0.5 * (a + b), k); }
    d[N - 1] = clipF(u[N - 1], k);
    const v = new Float64Array(N); v[0] = d[0]; for (let i = 1; i < N; i++) v[i] = 0.5 * (d[i - 1] + d[i]);
    const w = new Float64Array(N), A = ADAA_FIX;
    w[0] = v[0]; w[N - 1] = v[N - 1]; for (let i = 1; i < N - 1; i++) w[i] = (1 + 2 * A) * v[i] - A * (v[i - 1] + v[i + 1]);
    const y = down2(down2(w, HB2), HB1);
    for (let i = 0; i < n; i++) y[i] *= flat ? thr : thr[i];
    return y;
  }
  /** Slow envelope of |sub| that is never below |sub|: sliding max over +-20 ms, then a +-10 ms box average. */
  function subEnvelope(s) {
    const n = s.length, W = Math.round(0.02 * SR), B = Math.round(0.01 * SR), mx = slidingMax(s, W, W), env = new Float64Array(n);
    let acc = 0; const pre = new Float64Array(n + 1); for (let i = 0; i < n; i++) { acc += mx[i]; pre[i + 1] = acc; }
    for (let i = 0; i < n; i++) { const a = Math.max(0, i - B), b = Math.min(n, i + B + 1); env[i] = Math.max((pre[b] - pre[a]) / (b - a), Math.abs(s[i])); }
    return env;
  }
  function slidingMax(s, back, ahead) { // max |s| over [i - back, i + ahead]
    const n = s.length, out = new Float64Array(n), q = new Int32Array(n); let h = 0, t = 0, r = 0;
    for (let i = 0; i < n; i++) {
      const e = Math.min(n - 1, i + ahead);
      while (r <= e) { const v = Math.abs(s[r]); while (t > h && Math.abs(s[q[t - 1]]) <= v) t--; q[t++] = r; r++; }
      while (q[h] < i - back) h++;
      out[i] = Math.abs(s[q[h]]);
    }
    return out;
  }

  /* ------------------------------------------------------------------ LIMIT (true peak, stereo-linked, sub-aware) */
  // interpolation between samples at 1/8 .. 7/8 (32 taps, Kaiser sinc), used at local extrema and the edges only
  const TPK = (function () { const out = [];
    for (let p = 1; p < 8; p++) { const f = p / 8, h = new Float64Array(32); let s = 0; for (let k = 0; k < 32; k++) { const t = k - 15 - f; h[k] = (Math.sin(Math.PI * t) / (Math.PI * t)) * kaiser(t / 16.5, 8); s += h[k]; } for (let k = 0; k < 32; k++) h[k] /= s; out.push(h); }
    return out; })();
  // near the edges of a buffer that starts with a jump the ringing between samples needs a longer kernel (64 taps)
  const TPKE = (function () { const out = [];
    for (let p = 1; p < 8; p++) { const f = p / 8, h = new Float64Array(64); let s = 0; for (let k = 0; k < 64; k++) { const t = k - 31 - f; h[k] = (Math.sin(Math.PI * t) / (Math.PI * t)) * kaiser(t / 32.5, 9); s += h[k]; } for (let k = 0; k < 64; k++) h[k] /= s; out.push(h); }
    return out; })();
  function interpE(x, i, h) { let acc = 0; const n = x.length; for (let k = 0; k < 64; k++) { const j = i - 31 + k; if (j >= 0 && j < n) acc += h[k] * x[j]; } return acc; }
  function interp(x, i, h) { // value at i + p/8; outside = 0
    let acc = 0, n = x.length;
    if (i >= 15 && i + 16 < n) { for (let k = 0; k < 32; k++) acc += h[k] * x[i - 15 + k]; }
    else for (let k = 0; k < 32; k++) { const j = i - 15 + k; if (j >= 0 && j < n) acc += h[k] * x[j]; }
    return acc;
  }
  const needG = (m, s, c) => { const v = m + s; const g = v > c ? (c - s) / m : v < -c ? (-c - s) / m : 1; return g > 0 ? g : 0; }; // main gain so |g m + s| <= c (0 when the sub alone is at the ceiling)
  /** Required main gain per sample (Float64Array, <= 1), samples and between samples (at local extrema of main + sub). */
  const TPK3 = [TPK[1], TPK[3], TPK[5]];
  function required(chs, sub, c, from, to, fine) { // fine: 8x and only near the ceiling (check passes); else 4x, from -6 dB
    const n = chs[0].length, req = new Float64Array(n).fill(1); let any = false; const lo = (fine ? 0.9 : 0.5) * c, K = fine ? TPK : TPK3;
    for (const m of chs) {
      for (let i = 0; i < n; i++) { const s = sub ? sub[i] : 0, g = needG(m[i], s, c); if (g < req[i]) { req[i] = g; any = true; } }
      // the buffer is silence before and after: a sound that starts (or ends) with a jump rings between the samples
      // around the edge, so the first and last 32 intervals are always measured (64-tap kernel)
      const y = (i) => (i >= 0 && i < n ? m[i] + (sub ? sub[i] : 0) : 0);
      for (let i = Math.max(-32, from - 32); i < Math.min(n + 31, to + 31); i++) {
        if (i >= 32 && i < n - 33) {
          const s0 = sub ? sub[i] : 0, s1 = sub ? sub[i + 1] : 0, y0 = m[i] + s0, y1 = m[i + 1] + s1;
          if ((y0 < 0 ? -y0 : y0) < lo && (y1 < 0 ? -y1 : y1) < lo) continue;
          const d0 = y0 - y(i - 1), d1 = y1 - y0, d2 = y(i + 2) - y1;
          if (d0 * d1 > 0 && d1 * d2 > 0) continue; // no extremum near (i, i+1): the wave between is inside the two samples
        }
        const a = i < 0 ? 0 : i >= n ? n - 1 : i, b = i + 1 < 0 ? 0 : i + 1 >= n ? n - 1 : i + 1;
        if (i < 32 || i > n - 33) { // the edges: all 7 phases, long kernel
          for (const h of TPKE) { const mp = interpE(m, i, h), sp = sub ? interpE(sub, i, h) : 0, g = needG(mp, sp, c); if (g < 1) { any = true; if (g < req[a]) req[a] = g; if (g < req[b]) req[b] = g; } }
          continue;
        }
        for (const h of K) {
          const mp = interp(m, i, h), sp = sub ? interp(sub, i, h) : 0, g = needG(mp, sp, c);
          if (g < 1) { any = true; if (g < req[a]) req[a] = g; if (g < req[b]) req[b] = g; }
        }
      }
    }
    return any ? req : null;
  }
  /** kick.js limit(): 1.5 ms look-ahead minimum, release, box average (gain <= required by construction). Gain array. */
  function gainCurve(req, relMs) {
    const n = req.length, L = Math.round(0.0015 * SR), rel = 1 - Math.exp(-1 / ((relMs / 1000) * SR));
    const m = new Float64Array(n), q = new Int32Array(n); let h = 0, t = 0, r = n - 1;
    for (let i = n - 1; i >= 0; i--) { // min over [i, i + L], deque from the right
      while (r >= i) { const v = req[r]; while (t > h && req[q[t - 1]] >= v) t--; q[t++] = r; r--; }
      while (q[h] > i + L) h++;
      m[i] = req[q[h]];
    }
    let g = 1; for (let i = 0; i < n; i++) { g = Math.min(m[i], g + (1 - g) * rel); m[i] = g; }
    const out = new Float64Array(n); let acc = 0;
    for (let i = 0; i < n; i++) { acc += m[i]; if (i > L) acc -= m[i - L - 1]; out[i] = acc / Math.min(i + 1, L + 1); }
    return out;
  }
  /** Limit main channels in place so main x g + sub stays under c (true peak). Returns the lowest gain used. */
  function limitRun(chs, sub, c, relMs, from, to) {
    let gMin = 1;
    for (let pass = 0; pass < 4; pass++) {
      const req = required(chs, sub, c * (1 - 3e-4 * pass), from, to, pass > 0); if (!req) break;
      const g = gainCurve(req, pass ? Math.min(relMs, CATCH_MS) : relMs);
      for (let i = 0; i < g.length; i++) if (g[i] < gMin) gMin = g[i];
      for (const m of chs) for (let i = 0; i < m.length; i++) m[i] *= g[i];
    }
    return gMin;
  }
  /** True peak (linear) of a buffer: samples plus 8x interpolation at local extrema. Optional second buffer is added. */
  function truePeak(x, add) {
    const n = x.length; let pk = 0;
    const at = (i) => (i >= 0 && i < n ? x[i] + (add ? add[i] : 0) : 0);
    for (let i = 0; i < n; i++) { const v = Math.abs(at(i)); if (v > pk) pk = v; }
    for (let i = -32; i < n + 31; i++) { // silence before and after: the edges are always measured
      if (i >= 32 && i < n - 33) {
        const d0 = at(i) - at(i - 1), d1 = at(i + 1) - at(i), d2 = at(i + 2) - at(i + 1);
        if (d0 * d1 > 0 && d1 * d2 > 0) continue;
        if (Math.abs(at(i)) < 0.9 * pk && Math.abs(at(i + 1)) < 0.9 * pk) continue; // more than 0.9 dB between the samples: only for content near 20 kHz
      }
      const edge = i < 32 || i > n - 33, K = edge ? TPKE : TPK, f = edge ? interpE : interp;
      for (const h of K) { const v = Math.abs(f(x, i, h) + (add ? f(add, i, h) : 0)); if (v > pk) pk = v; }
    }
    return pk;
  }

  /* ------------------------------------------------------------------ the chain */
  function fadeEnd(x, n) { const fl = Math.min(Math.round(0.005 * SR), Math.floor(n * 0.1)); for (let i = 0; i < fl; i++) x[n - 1 - i] *= 0.5 - 0.5 * Math.cos((Math.PI * i) / fl); }
  function wrapCopy(src, n, P0, N, into) { const x = into || new Float64Array(N); for (let i = 0; i < N; i++) x[i] = src[(((i - P0) % n) + n) % n]; return x; }

  /**
   * processEx(mono, settings, ctx) -> { left, right, subGain, peakDb, truePeakDb, grDb, clipDb, ms, main? }
   *   mono     Float32Array / Float64Array, 48 kHz: the main sound (body, click, dirt). Not changed.
   *   settings { filter: { amount, slope, res, keepSub }, wide: { amount, xover, monoCheck },
   *              out: { push, mode, knee, release, ceiling } }  (see SCHEMA, normalize)
   *   ctx      { sub: the clean sub, same length (added after everything, never processed);
   *              loop: true = the buffers repeat end to start (seamless held loop: every turn is the same);
   *              float64: true = return Float64Arrays; parts: true = also return main: { left, right } (before + sub) }
   */
  function processEx(mono, settings, ctx) {
    const t0 = now(), s = normalize(settings), n = mono.length; ctx = ctx || {};
    const Out = ctx.float64 ? Float64Array : Float32Array, wrap = ctx.loop === true && n > 0;
    const subIn = ctx.sub && ctx.sub.length ? ctx.sub : null;
    if (subIn && subIn.length !== n) throw new Error('master: sub length ' + subIn.length + ' != main length ' + n);
    if (n === 0) return { left: new Out(0), right: new Out(0), subGain: 1, peakDb: -240, truePeakDb: -240, grDb: 0, clipDb: 0, ms: now() - t0 };
    const P0 = wrap ? Math.ceil(Math.max(24000, (6 * s.out.release * SR) / 1000) / n) * n : 0, N = P0 + n + P0;
    let x = wrap ? wrapCopy(mono, n, P0, N) : Float64Array.from(mono);
    const c = dbToGain(s.out.ceiling);

    // the sub: untouched, except one static cap if its own true peak is over the ceiling
    let sub = null, subGain = 1;
    if (subIn) {
      const tp = truePeak(subIn); if (tp > 0.999 * c) subGain = (0.999 * c) / tp; // leave the main a sliver of room
      sub = wrap ? wrapCopy(subIn, n, P0, N) : Float64Array.from(subIn);
      if (subGain !== 1) for (let i = 0; i < N; i++) sub[i] *= subGain;
    }

    // FILTER
    const fOn = s.filter.amount !== 0;
    if (fOn) { x = filterRun(x, s.filter); if (!wrap) fadeEnd(x, n); }
    // WIDE
    let L, R = null;
    if (s.wide.amount > 0) {
      const S = wideSide(x, s.wide.amount, s.wide.xover, !wrap); if (!wrap) fadeEnd(S, n);
      L = new Float64Array(N); R = new Float64Array(N);
      for (let i = 0; i < N; i++) { L[i] = x[i] + S[i]; R[i] = x[i] - S[i]; }
    } else L = x;
    const chs = R ? [L, R] : [L];

    // CLIP / LIMIT on the main, gain from main + sub
    const G = dbToGain(PUSH_DB * s.out.push);
    if (G !== 1) for (const m of chs) for (let i = 0; i < N; i++) m[i] *= G;
    let clipDb = 0;
    if (s.out.mode !== 'limit') {
      const top = s.out.mode === 'both' ? c * dbToGain(BOTH_DB) : c, k = 0.9 * s.out.knee;
      let thr = top;
      if (sub) { const env = subEnvelope(sub); thr = new Float64Array(N); for (let i = 0; i < N; i++) thr[i] = Math.max(0.05 * top, top - env[i]); }
      for (let ch = 0; ch < chs.length; ch++) {
        const m = chs[ch]; let over = 0, need = false;
        for (let i = 0; i < N; i++) { const t = typeof thr === 'number' ? thr : thr[i], a = Math.abs(m[i]) / t; if (a > over) over = a; }
        need = over * 1.25 > 1 - k; // under the knee with room for the wave between samples: the stage is a straight line, skip it
        clipDb = Math.max(clipDb, gainToDb(over));
        if (need) chs[ch] = clipRun(m, thr, k);
      }
      L = chs[0]; if (R) R = chs[1];
    }
    const gMin = limitRun(chs, sub, c, s.out.mode === 'clip' ? CATCH_MS : s.out.release, 0, N);

    // out: + sub, mono check, cut the middle turn of a loop
    const left = new Out(n), right = new Out(n), mono2 = s.wide.monoCheck && R;
    for (let i = 0; i < n; i++) {
      const j = P0 + i, sv = sub ? sub[j] : 0, l = L[j], r = R ? R[j] : l;
      if (mono2) { const m = 0.5 * (l + r) + sv; left[i] = m; right[i] = m; } else { left[i] = l + sv; right[i] = r + sv; }
    }
    let pk = 0; for (let i = 0; i < n; i++) { const a = Math.max(Math.abs(left[i]), Math.abs(right[i])); if (a > pk) pk = a; }
    const res = { left, right, subGain, peakDb: gainToDb(pk), truePeakDb: gainToDb(Math.max(truePeak(left), R ? truePeak(right) : 0)),
      grDb: -gainToDb(gMin), clipDb, ms: 0 };
    if (ctx.parts) res.main = { left: L.slice(P0, P0 + n), right: (R || L).slice(P0, P0 + n) };
    res.ms = now() - t0;
    return res;
  }
  /** process(mono, settings, ctx) -> { left, right } (Float32Array each, same length). */
  function process(mono, settings, ctx) { const r = processEx(mono, settings, ctx); return { left: r.left, right: r.right }; }
  /** A held loop (both buffers repeat end to start): every turn of the result is the same and the seam is smooth. */
  function processLoop(mono, settings, ctx) { return processEx(mono, settings, Object.assign({}, ctx, { loop: true })); }

  /** Short text for the floating value next to an icon: 'LP 1.2k' / 'HP 120' / 'off', '50%', '+9.0 dB'. */
  function label(stage, settings) {
    const s = normalize(settings);
    const hz = (f) => (f >= 1000 ? (f / 1000).toFixed(f >= 10000 ? 0 : 1) + 'k' : Math.round(f) + '');
    if (stage === 'filter') { const c = cutoff(s.filter.amount); return c.type === 'off' ? 'off' : c.type.toUpperCase() + ' ' + hz(c.hz); }
    if (stage === 'wide') return s.wide.amount > 0 ? Math.round(s.wide.amount * 100) + '%' : 'mono';
    if (stage === 'out') return '+' + (PUSH_DB * s.out.push).toFixed(1) + ' dB';
    return '';
  }

  return { SR, SCHEMA, defaults, normalize, process, processEx, processLoop, cutoff, filterResponse, sideGain, label, truePeak,
    _filter: filterRun, _side: wideSide, _clip: clipRun, _clipF: clipF, _clipFI: clipFI, _up2: up2, _down2: down2, HB1, HB2 };
});
