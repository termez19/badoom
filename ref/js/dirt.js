/* BADOOM dirt: the distortion. One big amount, a character, five fine controls.
 * Works on a rendered kick buffer (mono, 48 kHz, the kick.js sample rate) and returns a new buffer.
 * Node:    const Dirt = require('./dirt.js')
 * Browser: <script src="dirt.js"></script>  -> window.BadoomDirt
 * Stands alone (does not need kick.js). API: see ENGINE.md, section "dirt.js".
 *
 * Chain:  clean x ------------------------------------------------------------------+
 *           |                                                                       v
 *           +-> drive(t) -> offset -> shaper (2x, anti-aliased) -> droop -> dirt = shaped - clean -> DC block -> tone
 *               -> break-up (dropouts, rattle) ------------------------------------> (+) -> low guard -> make-up (only up)
 *               -> ceiling -> true-peak guard -> out
 * The clean signal always passes untouched; everything the distortion does is the added "dirt" part. The low guard
 * adds clean sub back wherever the result would have less energy below 120 Hz than the clean kick (and lets the dirt
 * step back where the ceiling leaves no room), there is never a gain down, and the peak never goes above the clean peak.
 */
(function (root, factory) {
  const D = factory();
  if (typeof module === 'object' && module.exports) module.exports = D;
  if (root) root.BadoomDirt = D;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const SR = 48000, TWO_PI = Math.PI * 2;
  const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
  const num = (v, d) => (typeof v === 'number' && isFinite(v) ? v : d);
  const now = () => (typeof performance !== 'undefined' ? performance.now() : Date.now());
  const smooth = (x) => { x = clamp(x, 0, 1); return x * x * (3 - 2 * x); };

  /* ------------------------------------------------------------------ shaper curves (all bounded by +-1) */
  // clip with a rounded corner: straight up to 1-k, flat from 1+k
  function clipK(u, k) { const a = Math.abs(u); if (a <= 1 - k) return u; if (a >= 1 + k) return u < 0 ? -1 : 1; const r = 1 + k - a, v = 1 - (r * r) / (4 * k); return u < 0 ? -v : v; }
  // soft: slope 1 at zero, creeps to 1
  function softS(u) { const a = Math.abs(u); return u / Math.pow(1 + Math.pow(a, 2.5), 0.4); }
  // fold: up to the top at 1, back through zero at 2, to the other side at 3, then it stays there
  function foldS(u) { const a = Math.abs(u); if (a >= 3) return u < 0 ? 1 : -1; return Math.sin(1.5707963267948966 * u); }

  /* ------------------------------------------------------------------ characters */
  // drive = dB of pre-gain at amount 1, bend = how late the drive comes in over the travel (drive * amount^bend);
  // droop = corner of the sag as a multiple of the note (0 = none); lp = dirt low-pass at tone 0 (Hz);
  // shelf = dirt high shelf at tone 0 (dB at 2.5 kHz), heat = extra shelf dB that comes with the amount (x amount^2).
  // What the bias control moves, each at bias 1:
  // dc = offset after the drive (leaning curve, even harmonics at any level), skew = offset before the drive as a part
  // of the level (the two halves of the cycle get different lengths), rect = part of the negative half flipped up.
  // def = fine-control defaults.
  const CHARACTERS = [
    { id: 'ember', name: 'EMBER', blurb: 'warm and round, the tops lean over. The polite one.',
      drive: 14, bend: 1.2, droop: 0, lp: 6500, shelf: 0, dc: 0.45, skew: 0.1, rect: 0, curve: (u) => softS(u),
      def: { tone: 0, bite: 0.5, bias: 0.25, breakup: 0, sub: 0.3 } },
    { id: 'fist', name: 'FIST', blurb: 'flat tops, square shoulders. Hard clip, nothing else.',
      drive: 30, bend: 1.6, droop: 0, lp: 12000, shelf: 0, dc: 0.2, skew: 0.3, rect: 0, curve: (u) => clipK(u, 0.07),
      def: { tone: 0, bite: 0.55, bias: 0, breakup: 0, sub: 0.3 } },
    { id: 'torn', name: 'TORN', blurb: 'the broken speaker: the top sags, the cone rattles and cuts out.',
      drive: 27, bend: 1.4, droop: 0.4, lp: 5200, shelf: 2, heat: 3, dc: 0.3, skew: 0.3, rect: 0, curve: (u) => clipK(u, 0.14),
      def: { tone: 0, bite: 0.7, bias: 0.3, breakup: 0.55, sub: 0.45 } },
    { id: 'snarl', name: 'SNARL', blurb: 'the wave folds back on itself: a growl above the note.',
      drive: 10.5, bend: 1, droop: 0, lp: 9000, shelf: 0, dc: 0.3, skew: 0.15, rect: 0, curve: (u) => foldS(u),
      def: { tone: 0, bite: 0.75, bias: 0.1, breakup: 0, sub: 0.6 } },
    { id: 'disrespect', name: 'DISRESPECT', blurb: 'lopsided: one half long and flat, the other short and flipped. It leans on you.',
      drive: 24, bend: 1.3, droop: 0.2, lp: 8000, shelf: 1, dc: 0.1, skew: 0.62, rect: 0.45, curve: (u) => clipK(u, 0.1),
      def: { tone: 0, bite: 0.65, bias: 0.75, breakup: 0.15, sub: 0.6 } },
    { id: 'damn', name: 'DAMN', blurb: 'everything at once: one side slammed flat, the other spikes and folds, sparks fly.',
      drive: 26, bend: 1.3, droop: 0.15, lp: 14000, shelf: 2, heat: 4, dc: 0.2, skew: 0.45, rect: 0, usesDrive: true,
      // the fold sees only a part of the drive (drive^0.3), so its spike and dip stay wide enough to hear at any amount
      curve: (u, G) => (u >= 0 ? clipK((1 + 0.8 * smooth((G - 1) / 3)) * u, 0.05) : -(0.6 * foldS(2.6 * Math.tanh((-1.2 * u) / Math.pow(G, 0.7))) + 0.4 * clipK(-u, 0.1))),
      def: { tone: 0.15, bite: 0.85, bias: 0.5, breakup: 0.35, sub: 0.5 } },
  ];
  const BY_ID = {}; CHARACTERS.forEach((c) => { BY_ID[c.id] = c; });

  const SCHEMA = {
    amount: { min: 0, max: 1, def: 0, unit: '0 = bypass (bit-identical) .. 1 = all of it' },
    character: { values: CHARACTERS.map((c) => c.id), def: 'torn' },
    tone: { min: -1, max: 1, unit: '-1 dark (dirt low-passed down to 500 Hz) .. 0 as the character is .. +1 bright (open + up to +9 dB above 2.5 kHz)' },
    bite: { min: 0, max: 1, unit: '0 attack only (follows the pitch drop) .. 0.5 natural (louder = dirtier) .. 1 the whole tail as dirty as the hit' },
    bias: { min: 0, max: 1, unit: 'asymmetry: even harmonics, the wave leans to one side and sags' },
    breakup: { min: 0, max: 1, unit: 'blown cone: rattle at the far end of each swing, cycles that cut out' },
    sub: { min: 0, max: 1, unit: 'low keep: 0 = exactly as heavy as clean (never less) .. 1 = clean low end pushed up to +2 dB under the dirt' },
    seed: { min: 1, max: 9999, def: 7, unit: 'integer: same seed = same rattle and dropouts' },
  };
  CHARACTERS.forEach((c) => { SCHEMA['defaults.' + c.id] = Object.assign({}, c.def); });

  function defaults(character) {
    const c = BY_ID[character] || BY_ID[SCHEMA.character.def];
    return Object.assign({ amount: 0, character: c.id }, c.def, { seed: 7 });
  }
  /** Clamped copy. Missing fine controls take the defaults of the character. */
  function normalize(s) {
    s = s || {};
    const c = BY_ID[s.character] || BY_ID[SCHEMA.character.def], o = { amount: clamp(num(s.amount, 0), 0, 1), character: c.id };
    for (const k of ['tone', 'bite', 'bias', 'breakup', 'sub']) o[k] = clamp(num(s[k], c.def[k]), SCHEMA[k].min, SCHEMA[k].max);
    o.seed = Math.round(clamp(num(s.seed, 7), 1, 9999));
    return o;
  }

  /* ------------------------------------------------------------------ DSP primitives */
  function biquad(type, f, fs, q, gainDb) {
    const w0 = (TWO_PI * clamp(f, 1, fs * 0.49)) / fs, cw = Math.cos(w0), sw = Math.sin(w0);
    q = q || Math.SQRT1_2;
    const A = Math.pow(10, (gainDb || 0) / 40);
    let b0, b1, b2, a0, a1, a2, alpha = sw / (2 * q);
    switch (type) {
      case 'lp': b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
      case 'hp': b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
      case 'bp': b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
      default: { // highshelf
        alpha = (sw / 2) * Math.SQRT2; const sA = 2 * Math.sqrt(A) * alpha;
        b0 = A * ((A + 1) + (A - 1) * cw + sA); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sA);
        a0 = (A + 1) - (A - 1) * cw + sA; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sA;
      }
    }
    return { b0: b0 / a0, b1: b1 / a0, b2: b2 / a0, a1: a1 / a0, a2: a2 / a0 };
  }
  function bqRun(c, x) {
    let z1 = 0, z2 = 0; const b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (let i = 0, n = x.length; i < n; i++) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2 + 1e-30; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  function bqRunRev(c, x) {
    let z1 = 0, z2 = 0; const b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (let i = x.length - 1; i >= 0; i--) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2 + 1e-30; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  const LOW_HZ = 120;
  let LOWC = null;
  /** Zero-phase low band (< 120 Hz): the same biquad forwards and backwards. Returns a new Float64Array. */
  function lowBand(x) { if (!LOWC) LOWC = biquad('lp', LOW_HZ, SR, Math.SQRT1_2); const y = Float64Array.from(x); bqRun(LOWC, y); bqRunRev(LOWC, y); return y; }

  // half-band FIR for 2x up and down (47 taps, Kaiser): only the odd offsets from the centre are non-zero
  const HB_N = 47, HB_M = 23, HB_K = 12;
  const HB = (function () {
    const i0 = (x) => { let s = 1, t = 1; for (let k = 1; k < 40; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
    const beta = 7.5, c = new Float64Array(HB_K);
    for (let i = 0; i < HB_K; i++) { const o = 2 * i + 1, r = o / (HB_M + 1); c[i] = (Math.sin(Math.PI * o / 2) / (Math.PI * o)) * (i0(beta * Math.sqrt(1 - r * r)) / i0(beta)); }
    let s = 0.5; for (let i = 0; i < HB_K; i++) s += 2 * c[i];
    for (let i = 0; i < HB_K; i++) c[i] /= s; // DC gain exactly 1 with the centre tap 0.5 / s
    return { c, mid: 0.5 / s };
  })();
  /** 2x up. Output is delayed by 23 samples at the high rate. */
  function up2(x) {
    const n = x.length, y = new Float64Array(2 * n), c = HB.c, mid = 2 * HB.mid;
    for (let j = 0; j < n; j++) {
      if (j >= 11) y[2 * j + 1] = mid * x[j - 11];
      let acc = 0;
      const lo = j - 12, hi = j - 11;
      if (lo - 11 >= 0 && hi + 11 < n) { for (let i = 0; i < HB_K; i++) acc += c[i] * (x[lo - i] + x[hi + i]); }
      else { for (let i = 0; i < HB_K; i++) { const a = lo - i, b = hi + i; acc += c[i] * ((a >= 0 && a < n ? x[a] : 0) + (b >= 0 && b < n ? x[b] : 0)); } }
      y[2 * j] = 2 * acc;
    }
    return y;
  }
  /** 2x down. Output is delayed by 23 samples at the high rate (so up2 + down2 = 23 samples at 48 kHz). */
  function down2(y, n) {
    const out = new Float64Array(n), c = HB.c, mid = HB.mid, L = y.length;
    for (let j = 0; j < n; j++) {
      const m = 2 * j - HB_M; let acc = m >= 0 && m < L ? mid * y[m] : 0;
      if (m - 23 >= 0 && m + 23 < L) { for (let i = 0; i < HB_K; i++) { const o = 2 * i + 1; acc += c[i] * (y[m - o] + y[m + o]); } }
      else { for (let i = 0; i < HB_K; i++) { const o = 2 * i + 1, a = m - o, b = m + o; acc += c[i] * ((a >= 0 && a < L ? y[a] : 0) + (b >= 0 && b < L ? y[b] : 0)); } }
      out[j] = acc;
    }
    return out;
  }

  /* Shaper as a table plus its exact antiderivative (the table is read as straight pieces, so the integral is exact).
   * Anti-aliasing: the output for a step from u0 to u1 is the mean of the curve over that step, (F(u1) - F(u0)) / (u1 - u0). */
  const TAB_R = 8, TAB_N = 8192, TAB_H = (2 * TAB_R) / TAB_N, TAB_IH = 1 / TAB_H;
  function makeTable(fn) {
    const S = new Float64Array(TAB_N + 2), F = new Float64Array(TAB_N + 2);
    for (let i = 0; i <= TAB_N + 1; i++) S[i] = fn(-TAB_R + i * TAB_H);
    for (let i = 1; i <= TAB_N + 1; i++) F[i] = F[i - 1] + 0.5 * (S[i - 1] + S[i]) * TAB_H;
    const mid = TAB_N >> 1, f0 = F[mid]; for (let i = 0; i <= TAB_N + 1; i++) F[i] -= f0; // small numbers around zero
    return { S, F };
  }
  function tabS(t, u) {
    if (u <= -TAB_R) return t.S[0]; if (u >= TAB_R) return t.S[TAB_N];
    const p = (u + TAB_R) * TAB_IH, i = p | 0, d = p - i; return t.S[i] + (t.S[i + 1] - t.S[i]) * d;
  }
  function tabF(t, u) {
    if (u <= -TAB_R) return t.F[0] + t.S[0] * (u + TAB_R); if (u >= TAB_R) return t.F[TAB_N] + t.S[TAB_N] * (u - TAB_R);
    const p = (u + TAB_R) * TAB_IH, i = p | 0, d = (p - i) * TAB_H, s0 = t.S[i]; return t.F[i] + d * (s0 + 0.5 * d * (t.S[i + 1] - s0) * TAB_IH);
  }
  const tableCache = new Map();
  function shaperTable(ch, rect, G) {
    const key = ch.id + '|' + rect.toFixed(3) + (ch.usesDrive ? '|' + G.toFixed(3) : ''); let t = tableCache.get(key); if (t) return t;
    const f = ch.usesDrive ? (u) => ch.curve(u, G) : ch.curve;
    t = makeTable(rect > 0 ? (u) => { const v = f(u); return u < 0 ? v * (1 - rect) - 0.85 * rect * v : v; } : f);
    if (tableCache.size > 24) tableCache.clear();
    tableCache.set(key, t); return t;
  }
  let CEIL_TAB = null;

  function hash01(i, seed) { // 0..1, the same for the same (i, seed)
    let h = Math.imul(i ^ Math.imul(seed, 0x9E3779B1), 0x85EBCA6B); h ^= h >>> 13; h = Math.imul(h, 0xC2B2AE35); h ^= h >>> 16;
    return (h >>> 0) / 4294967296;
  }

  /* true peak: where the wave between two samples would rise above the limit, a short smooth dip in gain (0.7 ms each side) */
  const TPK = (function () { const i0 = (x) => { let s = 1, t = 1; for (let k = 1; k < 30; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; }; const out = [];
    for (const ph of [0.25, 0.5, 0.75]) { const h = new Float64Array(16); for (let k = 0; k < 16; k++) { const t = k - 7 - ph, r = t / 8.5; h[k] = (Math.sin(Math.PI * t) / (Math.PI * t)) * (i0(8 * Math.sqrt(Math.max(0, 1 - r * r))) / i0(8)); } out.push(h); } return out; })();
  function tpGuard(o, N, lim) {
    let any = false; const thr = 0.6 * lim, bend = 0.004 * lim, R = 32;
    for (let i = 8; i < N - 9; i++) {
      const a0 = o[i] < 0 ? -o[i] : o[i], a1 = o[i + 1] < 0 ? -o[i + 1] : o[i + 1];
      if (a0 < thr && a1 < thr) continue;
      const c0 = o[i - 1] - 2 * o[i] + o[i + 1], c1 = o[i] - 2 * o[i + 1] + o[i + 2];
      if (c0 < bend && c0 > -bend && c1 < bend && c1 > -bend) continue;
      let mx = a0 > a1 ? a0 : a1;
      for (let p = 0; p < 3; p++) { const h = TPK[p]; let acc = 0; for (let k = 0; k < 16; k++) acc += h[k] * o[i - 7 + k]; if (acc < 0) acc = -acc; if (acc > mx) mx = acc; }
      if (mx > lim) { // dip, widest where it is needed; later samples see the already lowered wave
        const r = lim / mx; any = true;
        for (let j = -R; j <= R + 1; j++) { const q = i + j; if (q < 0 || q >= N) continue; const dist = j <= 0 ? -j : j - 1; o[q] *= 1 - (1 - r) * (dist <= 1 ? 1 : 0.5 + 0.5 * Math.cos((Math.PI * (dist - 1)) / (R - 1))); }
      }
    }
    return any;
  }

  /** Note of a buffer in Hz (mean period of the low band over its louder second half), 0 when there is none. */
  function estimateHz(x, low) {
    const L = low || lowBand(x), n = L.length; let pk = 0; for (let i = 0; i < n; i++) { const a = Math.abs(L[i]); if (a > pk) pk = a; }
    if (pk < 1e-7) return 0;
    let end = n - 1; while (end > 0 && Math.abs(L[end]) < 0.05 * pk) end--;
    const from = Math.floor(end * 0.45), th = 0.02 * pk; let first = -1, last = -1, count = 0, armed = false;
    for (let i = Math.max(1, from); i <= end; i++) {
      if (L[i] < -th) armed = true;
      if (armed && L[i - 1] <= 0 && L[i] > 0) { const t = i - 1 + L[i - 1] / (L[i - 1] - L[i]); if (first < 0) first = t; else count++; last = t; armed = false; }
    }
    return count > 0 ? (SR * count) / (last - first) : 0;
  }

  /* ------------------------------------------------------------------ the process */
  /**
   * processEx(samples, settings, ctx) -> { samples, dirt, gain, lowAdd, clipped, ok, hz, ms }
   *   samples  Float32Array / Float64Array, mono 48 kHz (not changed)
   *   settings { amount, character, tone, bite, bias, breakup, sub, seed }  (see SCHEMA, normalize)
   *   ctx      { freq: Hz per sample (kick.js render().freq) so the dirt follows the note; note: Hz of the final note;
   *              level: peak of the whole note when the buffer is only a part of it; ceiling: linear peak limit;
   *              gain: use this make-up gain (the `gain` returned for another take of the same note) instead of measuring;
   *              truePeak: linear limit for the wave between the samples (default 0.97 = -0.26 dBFS);
   *              loop: true = the buffer repeats end to start, or { start, end } samples = that part is looped by the player }
   */
  function processEx(samples, settings, ctx) {
    const t0 = now(), s = normalize(settings), n = samples.length, Out = samples.constructor === Float64Array ? Float64Array : Float32Array;
    ctx = ctx || {};
    if (s.amount <= 0 || n === 0) return { samples: Out.from(samples), dirt: new Out(n), gain: 1, lowAdd: 0, kMin: 1, clipped: false, ok: true, tries: 0, hz: 0, ms: now() - t0 };
    const ch = BY_ID[s.character], a = s.amount;
    const wrap = ctx.loop === true, region = ctx.loop && typeof ctx.loop === 'object' ? ctx.loop : null;
    let pkC = 0, sqC = 0;
    for (let i = 0; i < n; i++) { const v = samples[i], av = v < 0 ? -v : v; if (av > pkC) pkC = av; sqC += v * v; }
    const rmsC = Math.sqrt(sqC / n), ref = num(ctx.level, 0) > 0 ? ctx.level : pkC;
    if (!(pkC > 1e-7) || !isFinite(pkC)) return { samples: Out.from(samples), dirt: new Out(n), gain: 1, lowAdd: 0, kMin: 1, clipped: false, ok: isFinite(pkC), tries: 0, hz: 0, ms: now() - t0 };

    // padded working copy: a looping buffer is wrapped around itself so every filter is already in its steady state
    const P0 = wrap ? 12000 : 48, P1 = wrap ? P0 : 96, N = P0 + n + P1, x = new Float64Array(N);
    for (let i = 0; i < n; i++) x[P0 + i] = samples[i];
    if (wrap) { for (let i = 0; i < P0; i++) x[i] = samples[(((i - P0) % n) + n) % n]; for (let i = 0; i < P1; i++) x[P0 + n + i] = samples[i % n]; }

    const low = lowBand(x);
    const freq = ctx.freq && ctx.freq.length ? ctx.freq : null;
    let fEnd = num(ctx.note, 0); if (!(fEnd > 0)) fEnd = freq ? freq[Math.min(freq.length, n) - 1] : estimateHz(x, low);
    if (!(fEnd > 15)) fEnd = 55;
    const fAt = (i) => { if (!freq) return fEnd; const j = i - P0, m = Math.min(freq.length, n); const v = freq[j < 0 ? (wrap ? ((j % m) + m) % m : 0) : j >= m ? (wrap ? j % m : m - 1) : j]; return v > 15 ? v : fEnd; };

    /* envelope (peak, smooth, never under the wave) and the drive over time, both at a 64-sample control rate */
    const HOP = 64, nb = Math.ceil(N / HOP) + 1, bm = new Float64Array(nb), env = new Float64Array(nb);
    for (let i = 0; i < N; i++) { const av = x[i] < 0 ? -x[i] : x[i], b = (i / HOP) | 0; if (av > bm[b]) bm[b] = av; }
    const W = 16; // +-21 ms: longer than one cycle of the lowest notes, so the envelope has no ripple
    for (let b = 0; b < nb; b++) { let m = 0; const e = Math.min(nb - 1, b + W); for (let k = Math.max(0, b - W); k <= e; k++) if (bm[k] > m) m = bm[k]; env[b] = m; }
    for (let pass = 0; pass < 2; pass++) { const tmp = Float64Array.from(env), R = 6; for (let b = 0; b < nb; b++) { let acc = 0, cnt = 0; const e = Math.min(nb - 1, b + R); for (let k = Math.max(0, b - R); k <= e; k++) { acc += tmp[k]; cnt++; } env[b] = Math.max(acc / cnt, bm[b]); } }
    const floorE = 0.004 * ref;
    const biteLo = clamp(s.bite / 0.5, 0, 1), kNorm = smooth((s.bite - 0.5) / 0.5), driveDb = ch.drive * Math.pow(a, ch.bend);
    let fMax = fEnd; if (freq) { const m = Math.min(freq.length, n); for (let i = 0; i < m; i += 16) if (freq[i] > fMax) fMax = freq[i]; }
    const span = Math.log(fMax / fEnd), hasDrop = span > 0.05 && !wrap;
    const gB = new Float64Array(nb + 1), eB = new Float64Array(nb + 1), kB = new Float64Array(nb + 1); // drive gain, envelope^k * ref, skew offset
    const skew = ch.skew * s.bias * smooth(a / 0.1) * (0.55 + 0.45 * a);
    for (let b = 0; b < nb; b++) {
      const i = b * HOP, tMs = (i - P0) / 48;
      let w = 0;
      if (!wrap && biteLo < 1) { w = tMs <= 0 ? 1 : Math.exp(-tMs / 35); if (hasDrop) { const pw = Math.pow(clamp(Math.log(fAt(Math.min(N - 1, i)) / fEnd) / span, 0, 1), 0.6); if (pw > w) w = pw; } }
      const en = Math.max(env[b], floorE) / ref, ek = Math.pow(Math.min(en, 4), kNorm);
      gB[b] = Math.pow(10, (driveDb * (biteLo + (1 - biteLo) * w)) / 20) / ek; eB[b] = ek * ref; kB[b] = skew * Math.min(en, 1) * gB[b];
    }
    gB[nb] = gB[nb - 1]; eB[nb] = eB[nb - 1]; kB[nb] = kB[nb - 1];

    /* the shaper at 2x: u = drive * clean + bias; dirt = mean of the curve over each step, minus the clean step */
    const mix = smooth(a / 0.1), late = 0.55 + 0.45 * a, rect = ch.rect * s.bias * mix * late, Bias = ch.dc * s.bias * mix, tab = shaperTable(ch, rect, Math.pow(10, driveDb / 20)), sB = tabS(tab, Bias);
    const xu = up2(x), NU = 2 * N, du = new Float64Array(NU), invRef = 1 / ref;
    const droopK = ch.droop > 0 ? (TWO_PI * ch.droop * (0.5 + 0.5 * a)) / (2 * SR) : 0;
    const aB = new Float64Array(nb + 1); if (droopK > 0) for (let b = 0; b <= nb; b++) aB[b] = 1 - droopK * fAt(Math.min(N - 1, b * HOP));
    let vPrev = 0, uPrev = Bias, FPrev = tabF(tab, Bias), hpY = 0, hpX = 0;
    const invHop = 1 / HOP;
    for (let m = 0; m < NU; m++) {
      const i = (m - HB_M) >> 1, ii = i < 0 ? 0 : i, bp = ii * invHop, b = bp | 0, fr = bp - b;
      const g = gB[b] + (gB[b + 1] - gB[b]) * fr, ek = eB[b] + (eB[b + 1] - eB[b]) * fr;
      const v = xu[m] * invRef, u = g * v + Bias + kB[b] + (kB[b + 1] - kB[b]) * fr, Fu = tabF(tab, u), dlt = u - uPrev;
      let sh = (dlt > 1e-6 || dlt < -1e-6) ? (Fu - FPrev) / dlt : tabS(tab, 0.5 * (u + uPrev));
      sh -= sB;
      if (droopK > 0) { hpY = aB[b] * (hpY + sh - hpX) + 1e-30; hpX = sh; sh = hpY; } // the top cannot be held: it sags (AC-coupled, follows the note)
      du[m] = sh * ek - 0.5 * (v + vPrev) * ref;
      vPrev = v; uPrev = u; FPrev = Fu;
    }
    const d = down2(du, N + HB_M).subarray(HB_M); // back in step with the clean signal

    /* dirt tone: DC block (9 Hz, forwards and backwards so flat tops stay flat), low-pass, shelf */
    if (wrap) { let m = 0; for (let i = P0; i < P0 + n; i++) m += d[i]; m /= n; for (let i = 0; i < N; i++) d[i] -= m; } // a loop: take out exactly its mean, so every turn stays the same
    else      { const al = 1 - (TWO_PI * 9) / SR; let py = 0, px = 0; for (let i = 0; i < N; i++) { const v = d[i]; py = al * (py + v - px) + 1e-30; px = v; d[i] = py; } py = 0; px = 0; for (let i = N - 1; i >= 0; i--) { const v = d[i]; py = al * (py + v - px) + 1e-30; px = v; d[i] = py; } }
    const lpHz = s.tone < 0 ? ch.lp * Math.pow(500 / ch.lp, -s.tone) : ch.lp * Math.pow(18000 / ch.lp, s.tone);
    if (lpHz < 17500) bqRun(biquad('lp', lpHz, SR, Math.SQRT1_2), d);
    const shelfDb = (ch.shelf + (ch.heat || 0) * a * a) * (1 + Math.min(0, s.tone)) + 9 * Math.max(0, s.tone);
    if (shelfDb > 0.05) bqRun(biquad('hs', 2500, SR, 0, shelfDb), d);

    /* break-up: some cycles of the dirt cut out, and the cone rattles at the far end of its swing */
    const bu = s.breakup * mix, per = region ? Math.max(1, (region.end | 0) - (region.start | 0)) : n;
    const ridx = (i) => { let j = i - P0; if (region && j >= region.start) j = region.start + ((j - region.start) % per); else if (wrap) j = ((j % n) + n) % n; return j; };
    if (bu > 0.001) {
      const pDrop = 0.42 * Math.pow(bu, 1.4) * (0.5 + 0.5 * a), depth = 0.55 + 0.4 * bu, th = 0.03 * ref;
      let start = -1, cyc = 0, armed = false, cycBase = 0;
      const duck = (from, to, id) => { if (hash01(id, s.seed) >= pDrop) return; const len = to - from, dp = depth * (0.6 + 0.4 * hash01(id + 7919, s.seed)); for (let i = from; i < to; i++) d[i] *= 1 - dp * (0.5 - 0.5 * Math.cos((TWO_PI * (i - from)) / len)); };
      for (let i = 1; i < N; i++) {
        if (low[i] < -th) armed = true;
        if (armed && low[i - 1] <= 0 && low[i] > 0) {
          armed = false;
          if (start >= 0 && i - start < 4000) duck(start, i, cycBase + cyc);
          start = i; cyc++;
          if (region || wrap) { const j = ridx(i); cycBase = 0; cyc = Math.round(((j - (region ? region.start : 0)) / per) * 64) + (region && i - P0 < region.start ? 100000 + cyc : 0); } // the same cycle of the loop always gets the same fate
        }
      }
      const nz = new Float64Array(N); for (let i = 0; i < N; i++) nz[i] = hash01(ridx(i) + 104729, s.seed) * 2 - 1;
      bqRun(biquad('bp', 2600, SR, 0.8), nz);
      const lvl = 0.55 * bu * (0.35 + 0.65 * a), thr = 0.5;
      for (let i = 0; i < N; i++) {
        const b = (i * invHop) | 0, e = Math.max(env[b], floorE), exc = low[i] / e;
        if (exc > thr) { const gt = (exc - thr) / (1 - thr), g2 = gt > 1 ? 1 : gt * gt; d[i] += nz[i] * g2 * lvl * e; }
      }
    }

    /* never weak. The shaped wave already sits at the clean peak (every curve is bounded), so there is no make-up gain:
     * out = ceiling( clean + k(t) * dirt + c(t) * clean low band ). c adds clean sub where the result would have less
     * energy under 120 Hz than the clean kick; if the ceiling leaves no room for that, the dirt steps back there (k < 1). */
    for (let i = 0; i < N; i++) d[i] *= mix;
    const y = new Float64Array(N); for (let i = 0; i < N; i++) y[i] = x[i] + d[i];
    const lowTarget = Math.pow(10, ((0.1 + 1.9 * s.sub) * mix) / 10); // energy ratio wanted before the ceiling: +0.1 .. +2 dB (fades in with the first tenth of the amount)
    const need = 1 - 1e-7 + 0.035 * mix; // what every frame must reach after the ceiling
    const one = N < 4096 || wrap, // a looping buffer gets one value for the whole loop, so every turn is the same
       FR = one ? N : 2048, HP2 = one ? N : 1024, nf = one ? 0 : Math.ceil(N / HP2), cF = new Float64Array(nf + 2), kF = new Float64Array(nf + 2).fill(1), Ec = new Float64Array(nf + 2);
    const win = new Float64Array(FR); for (let i = 0; i < FR; i++) win[i] = one ? 1 : 0.5 - 0.5 * Math.cos((TWO_PI * (i + 0.5)) / FR);
    const st = { cc: 0, yy: 0, cy: 0 }; let eps = 0;
    const frameStats = (ly, f) => { const s0 = one ? 0 : f * HP2 - HP2, k0 = s0 < 0 ? -s0 : 0, k1 = Math.min(FR, N - s0); let ecc = 0, eyy = 0, ecy = 0; for (let k = k0; k < k1; k++) { const w = win[k], lc = low[s0 + k], l2 = ly[s0 + k]; ecc += w * lc * lc; eyy += w * l2 * l2; ecy += w * lc * l2; } st.cc = ecc; st.yy = eyy; st.cy = ecy; };
    const Ex = new Float64Array(nf + 2); let epsX = 0;
    const frameEnergy = (buf, f) => { const s0 = one ? 0 : f * HP2 - HP2, k0 = s0 < 0 ? -s0 : 0, k1 = Math.min(FR, N - s0); let e = 0; for (let k = k0; k < k1; k++) { const v = buf[s0 + k]; e += win[k] * v * v; } return e; };
    for (let f = 0; f <= nf; f++) { Ex[f] = frameEnergy(x, f); if (Ex[f] > epsX) epsX = Ex[f]; }
    epsX *= 1e-5;
    for (let f = 0; f <= nf; f++) { frameStats(low, f); if (st.cc > eps) eps = st.cc; }
    eps = Math.max(eps * 1e-5, 1e-12 * ref * ref * FR); // frames more than 50 dB under the heaviest one are left alone
    let lowY = lowBand(y);
    for (let f = 0; f <= nf; f++) {
      frameStats(lowY, f); Ec[f] = st.cc;
      if (st.cc > eps) { const p = st.cy / st.cc, er = Math.max(0, st.yy - p * p * st.cc) / st.cc; cF[f] = Math.max(0, Math.sqrt(Math.max(0, lowTarget - er)) - p); }
    }
    cF[nf + 1] = cF[nf];
    const build = () => { // y = clean + k * dirt + c * clean low band; k and c run straight between frame centres
      if (one) { const c = cF[0], k = kF[0]; for (let i = 0; i < N; i++) y[i] = x[i] + k * d[i] + c * low[i]; return; }
      for (let f = 0; f < nf; f++) { const c0 = cF[f], dc = (cF[f + 1] - c0) / HP2, k0 = kF[f], dk = (kF[f + 1] - k0) / HP2, i0 = f * HP2, i1 = Math.min(N, i0 + HP2); for (let i = i0; i < i1; i++) { const t = i - i0; y[i] = x[i] + (k0 + dk * t) * d[i] + (c0 + dc * t) * low[i]; } }
    };
    const ceil = num(ctx.ceiling, 0) > 0 ? ctx.ceiling : pkC;
    if (!CEIL_TAB) CEIL_TAB = makeTable((u) => clipK(u, 0.04));
    let out = y, clipped = false, ok = false, lowAdd = 0, tries = 0, g = 1;
    const tpCeil = num(ctx.truePeak, 0) > 0 ? ctx.truePeak : 0.97, forced = num(ctx.gain, 0) > 0;
    const outBuf = new Float64Array(N), ic = 1 / ceil;
    const dbg = ctx.debug ? [] : null;
    for (let it = 0; it < 9; it++) {
      tries = it + 1; build();
      let pk = 0; for (let i = 0; i < N; i++) { const v = y[i] < 0 ? -y[i] : y[i]; if (v > pk) pk = v; }
      if (it === 0) g = forced ? ctx.gain : clamp(ceil / pk, 1, 4); // make-up only upwards: a wave that lost height (DC taken out, soft curve) fills its outline again
      if (g !== 1) { for (let i = 0; i < N; i++) y[i] *= g; pk *= g; }
      clipped = pk > ceil * 0.96;
      if (clipped) { out = outBuf; let uP = 0, FP = tabF(CEIL_TAB, 0); for (let i = 0; i < N; i++) { const u = y[i] * ic, Fu = tabF(CEIL_TAB, u), dl = u - uP; out[i] = ceil * ((dl > 1e-6 || dl < -1e-6) ? (Fu - FP) / dl : tabS(CEIL_TAB, 0.5 * (u + uP))); uP = u; FP = Fu; } } else out = y;
      if (Math.min(pk, ceil) > tpCeil * 0.72) tpGuard(out, N, tpCeil);
      let sq = 0; for (let i = P0; i < P0 + n; i++) sq += out[i] * out[i];
      const quiet = Math.sqrt(sq / n) < rmsC * (1 + 0.0005 * mix), lo = lowBand(out); let grew = false;
      for (let f = 0; f <= nf; f++) {
        if (!(Ec[f] > eps)) continue; frameStats(lo, f); let r = st.yy / Ec[f];
        if (Ex[f] > epsX) { const rx = frameEnergy(out, f) / Ex[f]; if (rx < r) r = rx; } // the whole band must not fall under clean either
        if (dbg && (r < need || quiet)) dbg.push(it + ':f' + f + ' r' + r.toFixed(4) + (quiet ? ' quiet' : '') + ' c' + cF[f].toFixed(2) + ' k' + kF[f].toFixed(2));
        if (r < need || quiet) { cF[f] += Math.max(0.05 * mix + 1e-4, (Math.sqrt((need * 1.05) / Math.max(r, 0.01)) - 1) * (1 + cF[f])); if (it >= 2) kF[f] *= 0.6; grew = true; }
      }
      cF[nf + 1] = cF[nf]; kF[nf + 1] = kF[nf];
      if (!grew) { ok = true; break; }
    }
    for (let f = 0; f <= nf; f++) if (cF[f] > lowAdd) lowAdd = cF[f];

    const res = new Out(n), dirt = new Out(n);
    for (let i = 0; i < n; i++) { const v = out[P0 + i]; res[i] = v; dirt[i] = v - g * x[P0 + i]; }
    let kMin = 1; for (let f = 0; f <= nf; f++) if (kF[f] < kMin) kMin = kF[f];
    return { debug: dbg, samples: res, dirt, gain: g, lowAdd, kMin, clipped, ok, tries, hz: fEnd, ms: now() - t0 };
  }

  /** process(samples, settings, ctx) -> new buffer of the same type and length. amount 0 = bit-identical copy. */
  function process(samples, settings, ctx) { return processEx(samples, settings, ctx).samples; }

  return { SR, SCHEMA, CHARACTERS, LOW_HZ, defaults, normalize, process, processEx, estimateHz, lowBand, _up2: up2, _down2: down2 };
});
