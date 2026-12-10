/* BADOOM kick engine.
 * Core (no DOM): params, render, WAV parse/write, resample, analysis ("drop a kick"), metrics, colourForHz.
 * kick-next.js = kick.js + body.wave (sine/triangle/saw/square, band-limited) + sub.octave/follow/amp (see ENGINE.md).
 * Node:    const Badoom = require('./kick.js')
 * Browser: <script src="kick.js"></script>  -> window.Badoom (+ browser layer: play, keyboard, drop, export)
 * See ENGINE.md for the API.
 */
(function (root, factory) {
  const B = factory();
  if (typeof module === 'object' && module.exports) module.exports = B;
  if (root) root.Badoom = B;
  if (typeof window !== 'undefined' && typeof document !== 'undefined') B._attachBrowser(window);
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const SR = 48000;
  const TWO_PI = Math.PI * 2;
  const CENTS = 1200 / Math.LN2;
  const now = () => (typeof performance !== 'undefined' ? performance.now() : Date.now());
  const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
  const dbToGain = (db) => Math.pow(10, db / 20);
  const gainToDb = (g) => 20 * Math.log10(Math.max(g, 1e-12));
  const midiToHz = (m) => 440 * Math.pow(2, (m - 69) / 12);
  const hzToMidi = (f) => 69 + 12 * Math.log2(f / 440);
  const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  const noteName = (m) => NOTE_NAMES[((Math.round(m) % 12) + 12) % 12] + (Math.floor(Math.round(m) / 12) - 1);
  function parseNote(s) {
    if (typeof s === 'number') return s;
    const m = /^([A-Ga-g])(#|b)?(-?\d)$/.exec(String(s).trim());
    if (!m) return null;
    let n = { c: 0, d: 2, e: 4, f: 5, g: 7, a: 9, b: 11 }[m[1].toLowerCase()];
    if (m[2] === '#') n++; else if (m[2] === 'b') n--;
    return n + (parseInt(m[3], 10) + 1) * 12;
  }
  const deepCopy = (o) => JSON.parse(JSON.stringify(o));

  /* ------------------------------------------------------------------ colour rule */
  // colour = pitch on one log scale: >= 2 kHz violet, blue, green, yellow, orange, <= 30 Hz red.
  const HUE_STOPS = [[0, 0], [0.18, 28], [0.36, 52], [0.56, 125], [0.78, 215], [1, 278]];
  function hueForHz(f) {
    const x = clamp(Math.log(Math.max(f, 1) / 30) / Math.log(2000 / 30), 0, 1);
    for (let i = 1; i < HUE_STOPS.length; i++) {
      if (x <= HUE_STOPS[i][0]) {
        const a = HUE_STOPS[i - 1], b = HUE_STOPS[i];
        return a[1] + (b[1] - a[1]) * (x - a[0]) / (b[0] - a[0]);
      }
    }
    return 278;
  }
  function hslToRgb(h, s, l) {
    h = ((h % 360) + 360) % 360 / 360;
    const q = l < 0.5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    const t = (v) => { v = (v + 1) % 1; return v < 1 / 6 ? p + (q - p) * 6 * v : v < 0.5 ? q : v < 2 / 3 ? p + (q - p) * (2 / 3 - v) * 6 : p; };
    return [Math.round(t(h + 1 / 3) * 255), Math.round(t(h) * 255), Math.round(t(h - 1 / 3) * 255)];
  }
  function colourForHzRGB(f, light) { return hslToRgb(hueForHz(f), 1, light == null ? 0.56 : light); }
  function colourForHz(f, alpha, light) {
    const c = colourForHzRGB(f, light);
    return alpha == null ? `rgb(${c[0]},${c[1]},${c[2]})` : `rgba(${c[0]},${c[1]},${c[2]},${alpha})`;
  }
  const COLOURS = {
    click: '#ffffff', grit: '#9c9189', gritRGB: [156, 145, 137], bg: '#000000',
    // round 2: noise and rumble are grain too (warm grey); rumble a deeper grey. Tell them apart by line style/position.
    noise: '#b3a89f', noiseRGB: [179, 168, 159], rumble: '#7d736c', rumbleRGB: [125, 115, 108],
  };

  /* ------------------------------------------------------------------ params */
  const WAVES = ['sine', 'triangle', 'saw', 'square'];
  const SCHEMA = {
    length: { min: 30, max: 3000, unit: 'ms' },
    'body.level': { min: 0, max: 1, unit: 'gain' },
    'body.wave': { values: ['sine', 'triangle', 'saw', 'square'], unit: 'main oscillator waveform (default sine); band-limited, RMS-matched to the sine' },
    'body.shape': { min: 0, max: 1, unit: '0 sine .. 1 near-square' },
    'body.phase': { min: 0, max: 90, unit: 'deg' },
    'body.invert': { type: 'bool' },
    'body.fadeIn': { min: 0, max: 3, unit: 'ms' },
    'body.pitch': { points: [2, 8], t: 'ms 0..length', f: { min: 20, max: 5000, unit: 'Hz' }, c: { min: -1, max: 1 } },
    'body.amp': { points: [2, 8], t: 'ms 0..length', g: { min: 0, max: 1, unit: 'gain' }, c: { min: -1, max: 1 } },
    'body.tune.mode': { values: ['free', 'note'] },
    'body.tune.note': { min: 12, max: 60, unit: 'midi (24 = C1)' },
    'body.tune.keytrack': { type: 'bool' },
    'body.tune.root': { min: 12, max: 60, unit: 'midi or null: key-tracking root in free mode (null = nearest note to the last pitch point)' },
    'click.source': { values: ['none', 'synth', 'captured'] },
    'click.level': { min: 0, max: 1.5, unit: 'gain' },
    'click.offset': { min: 0, max: 20, unit: 'ms' },
    'click.hp': { min: 20, max: 5000, unit: 'Hz' },
    'click.synth.noise': { min: 0, max: 1, unit: 'gain' },
    'click.synth.blip': { min: 0, max: 1, unit: 'gain' },
    'click.synth.decay': { min: 0.5, max: 60, unit: 'ms to -60 dB' },
    'click.synth.tone': { min: 200, max: 16000, unit: 'Hz' },
    'click.synth.pitch': { min: 100, max: 5000, unit: 'Hz' },
    'sub.level': { min: 0, max: 1, unit: 'gain' },
    'sub.decay': { min: 20, max: 3000, unit: 'ms to -60 dB' },
    'sub.octave': { values: [0, -1, -2], unit: 'octaves relative to the body pitch (default 0)' },
    'sub.follow': { type: 'bool', unit: 'false = starts when the pitch lands (as before); true = pure sine following the body pitch from t = 0, phase-locked to the body' },
    'sub.amp': { values: ['body', 'decay'], unit: 'only with follow: body = body amp curve, decay = sub.decay envelope' },
    'drive.amount': { min: 0, max: 1, unit: '0..36 dB pre-gain' },
    'drive.character': { values: ['soft', 'hard', 'asym'] },
    'drive.mix': { min: 0, max: 1, unit: 'wet' },
    'eq.low.f': { min: 20, max: 500, unit: 'Hz' }, 'eq.low.g': { min: -18, max: 18, unit: 'dB' },
    'eq.high.f': { min: 200, max: 16000, unit: 'Hz (round 2: from 200, was 1000)' }, 'eq.high.g': { min: -18, max: 18, unit: 'dB' },
    'eq.bell.f': { min: 30, max: 12000, unit: 'Hz' }, 'eq.bell.g': { min: -18, max: 18, unit: 'dB' }, 'eq.bell.q': { min: 0.3, max: 10 },
    'out.gain': { min: -36, max: 24, unit: 'dB' },
    'out.limit': { type: 'bool' },
    'out.ceiling': { min: -12, max: 0, unit: 'dBFS' },
    // round 2 (2026-12-05): both layers default to level 0 = off
    'noise.level': { min: 0, max: 3, unit: 'gain (1 = -6 dB rms at the envelope peak, before out gain)' },
    'noise.type': { values: ['lp', 'bp', 'hp'] },
    'noise.freq': { min: 20, max: 20000, unit: 'Hz (filter at the start)' },
    'noise.freqEnd': { min: 20, max: 20000, unit: 'Hz (filter after the sweep)' },
    'noise.sweep': { min: 0, max: 2000, unit: 'ms (log-frequency glide freq -> freqEnd)' },
    'noise.q': { min: 0.3, max: 12 },
    'noise.attack': { min: 0, max: 200, unit: 'ms' },
    'noise.hold': { min: 0, max: 2000, unit: 'ms at full level after the attack' },
    'noise.decay': { min: 1, max: 3000, unit: 'ms to -60 dB' },
    'noise.seed': { min: 1, max: 9999, unit: 'integer (same seed = same grain)' },
    'rumble.level': { min: 0, max: 3, unit: 'gain (1 = -6 dB rms at the envelope peak, before out gain)' },
    'rumble.tone': { min: 0.5, max: 4, unit: 'x body final pitch (centre; follows tune and key tracking)' },
    'rumble.width': { min: 0.3, max: 4, unit: 'octaves (band edges centre / 2^(w/2) .. centre * 2^(w/2))' },
    'rumble.delay': { min: 0, max: 1000, unit: 'ms' },
    'rumble.attack': { min: 0, max: 1000, unit: 'ms' },
    'rumble.hold': { min: 0, max: 2000, unit: 'ms at full level after the attack' },
    'rumble.decay': { min: 20, max: 4000, unit: 'ms to -60 dB' },
    'rumble.drive': { min: 0, max: 1, unit: '0..30 dB tanh drive on the rumble only' },
    'rumble.seed': { min: 1, max: 9999, unit: 'integer' },
  };

  function defaults() {
    return {
      name: 'Init',
      length: 500,
      body: {
        level: 1, wave: 'sine', shape: 0, phase: 90, invert: false, fadeIn: 0,
        pitch: [{ t: 0, f: 320, c: -0.6 }, { t: 40, f: 62, c: -0.3 }, { t: 400, f: 52, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 80, g: 0.85, c: -0.5 }, { t: 500, g: 0, c: 0 }],
        tune: { mode: 'free', note: 31, keytrack: true },
      },
      click: {
        source: 'synth', level: 0.4, offset: 0, hp: 20,
        synth: { noise: 0.5, blip: 0.5, decay: 6, tone: 4000, pitch: 1500 },
        captured: null,
      },
      sub: { level: 0, decay: 400, octave: 0, follow: false, amp: 'body' },
      drive: { amount: 0, character: 'soft', mix: 1 },
      eq: { low: { f: 80, g: 0 }, high: { f: 6000, g: 0 }, bell: { f: 400, g: 0, q: 1 } },
      out: { gain: 0, limit: true, ceiling: -0.3 },
      noise: { level: 0, type: 'bp', freq: 3000, freqEnd: 3000, sweep: 30, q: 0.8, attack: 0.5, hold: 0, decay: 40, seed: 1 },
      rumble: { level: 0, tone: 1.4, width: 1.3, delay: 40, attack: 60, hold: 0, decay: 600, drive: 0, seed: 7 },
    };
  }

  function merge(dst, src) {
    if (!src || typeof src !== 'object') return dst;
    for (const k of Object.keys(src)) {
      const v = src[k];
      if (v && typeof v === 'object' && !Array.isArray(v) && dst[k] && typeof dst[k] === 'object' && !Array.isArray(dst[k])) merge(dst[k], v);
      else dst[k] = Array.isArray(v) ? deepCopy(v) : v;
    }
    return dst;
  }
  const num = (v, d) => (typeof v === 'number' && isFinite(v) ? v : d);
  function cleanPoints(pts, key, lo, hi, len, def) {
    if (!Array.isArray(pts) || pts.length < 2) pts = def;
    pts = pts.map((p) => ({ t: clamp(num(p.t, 0), 0, len), [key]: clamp(num(p[key], lo), lo, hi), c: clamp(num(p.c, 0), -1, 1) }));
    pts.sort((a, b) => a.t - b.t);
    if (pts.length > 8) pts = pts.slice(0, 8);
    pts[0].t = 0;
    return pts;
  }
  /** Fill defaults, clamp ranges, sort breakpoints. Returns a new object. */
  function normalize(p) {
    const d = defaults();
    const o = merge(d, deepCopy(p || {}));
    o.length = clamp(num(o.length, 500), 30, 3000);
    const b = o.body;
    if (!WAVES.includes(b.wave)) b.wave = 'sine';
    b.level = clamp(num(b.level, 1), 0, 1); b.shape = clamp(num(b.shape, 0), 0, 1);
    b.phase = clamp(num(b.phase, 90), 0, 90); b.invert = !!b.invert; b.fadeIn = clamp(num(b.fadeIn, 0), 0, 3);
    b.pitch = cleanPoints(b.pitch, 'f', 20, 5000, o.length, defaults().body.pitch);
    b.amp = cleanPoints(b.amp, 'g', 0, 1, o.length, defaults().body.amp);
    if (b.tune.mode !== 'note') b.tune.mode = 'free';
    b.tune.note = clamp(Math.round(num(parseNote(b.tune.note), 31)), 12, 60); b.tune.keytrack = b.tune.keytrack !== false;
    const rt = b.tune.root == null ? null : parseNote(b.tune.root);
    b.tune.root = typeof rt === 'number' && isFinite(rt) ? clamp(Math.round(rt), 12, 60) : null;
    const c = o.click;
    if (!['none', 'synth', 'captured'].includes(c.source)) c.source = 'synth';
    if (c.source === 'captured' && !(c.captured && c.captured.b64)) c.source = 'synth';
    c.level = clamp(num(c.level, 0.4), 0, 1.5); c.offset = clamp(num(c.offset, 0), 0, 20); c.hp = clamp(num(c.hp, 20), 20, 5000);
    const s = c.synth;
    s.noise = clamp(num(s.noise, 0.5), 0, 1); s.blip = clamp(num(s.blip, 0.5), 0, 1); s.decay = clamp(num(s.decay, 6), 0.5, 60);
    s.tone = clamp(num(s.tone, 4000), 200, 16000); s.pitch = clamp(num(s.pitch, 1500), 100, 5000);
    o.sub.level = clamp(num(o.sub.level, 0), 0, 1); o.sub.decay = clamp(num(o.sub.decay, 400), 20, 3000);
    o.sub.octave = clamp(Math.round(num(o.sub.octave, 0)), -2, 0) + 0; o.sub.follow = o.sub.follow === true;
    if (o.sub.amp !== 'decay') o.sub.amp = 'body';
    o.drive.amount = clamp(num(o.drive.amount, 0), 0, 1); o.drive.mix = clamp(num(o.drive.mix, 1), 0, 1);
    if (!['soft', 'hard', 'asym'].includes(o.drive.character)) o.drive.character = 'soft';
    const e = o.eq;
    e.low.f = clamp(num(e.low.f, 80), 20, 500); e.low.g = clamp(num(e.low.g, 0), -18, 18);
    e.high.f = clamp(num(e.high.f, 6000), 200, 16000); e.high.g = clamp(num(e.high.g, 0), -18, 18);
    e.bell.f = clamp(num(e.bell.f, 400), 30, 12000); e.bell.g = clamp(num(e.bell.g, 0), -18, 18); e.bell.q = clamp(num(e.bell.q, 1), 0.3, 10);
    o.out.gain = clamp(num(o.out.gain, 0), -36, 24); o.out.limit = o.out.limit !== false; o.out.ceiling = clamp(num(o.out.ceiling, -0.3), -12, 0);
    const nz = o.noise;
    nz.level = clamp(num(nz.level, 0), 0, 3); nz.hold = clamp(num(nz.hold, 0), 0, 2000); if (!['lp', 'bp', 'hp'].includes(nz.type)) nz.type = 'bp';
    nz.freq = clamp(num(nz.freq, 3000), 20, 20000); nz.freqEnd = clamp(num(nz.freqEnd, nz.freq), 20, 20000);
    nz.sweep = clamp(num(nz.sweep, 30), 0, 2000); nz.q = clamp(num(nz.q, 0.8), 0.3, 12);
    nz.attack = clamp(num(nz.attack, 0.5), 0, 200); nz.decay = clamp(num(nz.decay, 40), 1, 3000); nz.seed = clamp(Math.round(num(nz.seed, 1)), 1, 9999);
    const ru = o.rumble;
    ru.level = clamp(num(ru.level, 0), 0, 3); ru.hold = clamp(num(ru.hold, 0), 0, 2000); ru.tone = clamp(num(ru.tone, 1.4), 0.5, 4); ru.width = clamp(num(ru.width, 1.3), 0.3, 4);
    ru.delay = clamp(num(ru.delay, 40), 0, 1000); ru.attack = clamp(num(ru.attack, 60), 0, 1000); ru.decay = clamp(num(ru.decay, 600), 20, 4000);
    ru.drive = clamp(num(ru.drive, 0), 0, 1); ru.seed = clamp(Math.round(num(ru.seed, 7)), 1, 9999);
    return o;
  }

  /* ------------------------------------------------------------------ curves */
  /** Segment shape: x in 0..1, c in -1..1 (0 straight, <0 fast-then-slow, >0 slow-then-fast). */
  function curveY(x, c) {
    const k = c * 10;
    if (k > -1e-4 && k < 1e-4) return x;
    return (Math.exp(k * x) - 1) / (Math.exp(k) - 1);
  }
  // pitch segments interpolate in log-frequency, amp segments in linear gain.
  function pitchRatio(p, midi) {
    const last = p.body.pitch[p.body.pitch.length - 1].f;
    let r = 1;
    if (p.body.tune.mode === 'note') r = midiToHz(p.body.tune.note) / last;
    if (midi != null && p.body.tune.keytrack) r *= Math.pow(2, (midi - rootMidi(p)) / 12);
    return r;
  }
  /** MIDI note that plays the kick untransposed (tune note, or nearest note to the final pitch in free mode). */
  function rootMidi(p) {
    const last = p.body.pitch[p.body.pitch.length - 1].f;
    if (p.body.tune.mode === 'note') return p.body.tune.note;
    return p.body.tune.root != null ? p.body.tune.root : Math.round(hzToMidi(last));
  }
  function curveWalker(pts, key, logDomain, fs) {
    const n = pts.length, T = pts.map((q) => q.t / 1000), V = pts.map((q) => (logDomain ? Math.log(q[key]) : q[key]));
    let s = 0, i = 0;
    return function next() {
      const t = i++ / fs;
      while (s < n - 2 && t >= T[s + 1]) s++;
      let y;
      if (t <= T[0]) y = V[0];
      else if (t >= T[n - 1]) y = V[n - 1];
      else { const d = T[s + 1] - T[s]; y = V[s] + (V[s + 1] - V[s]) * curveY(d > 0 ? (t - T[s]) / d : 1, pts[s].c); }
      return logDomain ? Math.exp(y) : y;
    };
  }
  function evalAt(pts, key, logDomain, tMs) {
    const n = pts.length;
    if (tMs <= pts[0].t) return pts[0][key];
    if (tMs >= pts[n - 1].t) return pts[n - 1][key];
    let s = 0; while (s < n - 2 && tMs >= pts[s + 1].t) s++;
    const a = pts[s], b = pts[s + 1], d = b.t - a.t, x = d > 0 ? (tMs - a.t) / d : 1;
    if (logDomain) return Math.exp(Math.log(a[key]) + (Math.log(b[key]) - Math.log(a[key])) * curveY(x, a.c));
    return a[key] + (b[key] - a[key]) * curveY(x, a.c);
  }
  /** Body pitch in Hz at time tMs (tune + key tracking applied). */
  function pitchAt(params, tMs, midi) { const p = normalize(params); return evalAt(p.body.pitch, 'f', true, tMs) * pitchRatio(p, midi); }
  /** Body amp (0..1) at tMs. */
  function ampAt(params, tMs) { const p = normalize(params); return evalAt(p.body.amp, 'g', false, tMs) * p.body.level; }
  /** n evenly spaced samples over 0..length (or opts.ms): {t: ms[], f: Hz[]} */
  function samplePitch(params, n, midi, ms) {
    const p = normalize(params), r = pitchRatio(p, midi), L = ms || p.length, t = new Float32Array(n), f = new Float32Array(n);
    for (let i = 0; i < n; i++) { t[i] = (L * i) / (n - 1); f[i] = evalAt(p.body.pitch, 'f', true, t[i]) * r; }
    return { t, f };
  }
  function sampleAmp(params, n, ms) {
    const p = normalize(params), L = ms || p.length, t = new Float32Array(n), g = new Float32Array(n);
    for (let i = 0; i < n; i++) { t[i] = (L * i) / (n - 1); g[i] = evalAt(p.body.amp, 'g', false, t[i]) * p.body.level; }
    return { t, g };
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
      case 'peak': b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A; break;
      case 'lowshelf': case 'highshelf': {
        alpha = (sw / 2) * Math.SQRT2; const sA = 2 * Math.sqrt(A) * alpha;
        if (type === 'lowshelf') {
          b0 = A * ((A + 1) - (A - 1) * cw + sA); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sA);
          a0 = (A + 1) + (A - 1) * cw + sA; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sA;
        } else {
          b0 = A * ((A + 1) + (A - 1) * cw + sA); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sA);
          a0 = (A + 1) - (A - 1) * cw + sA; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sA;
        }
        break;
      }
      default: throw new Error('biquad type ' + type);
    }
    return { b0: b0 / a0, b1: b1 / a0, b2: b2 / a0, a1: a1 / a0, a2: a2 / a0 };
  }
  function bqRun(c, x, from, to) {
    let z1 = 0, z2 = 0; const { b0, b1, b2, a1, a2 } = c;
    from = from || 0; to = to == null ? x.length : to;
    for (let i = from; i < to; i++) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  function bqRunReverse(c, x) {
    let z1 = 0, z2 = 0; const { b0, b1, b2, a1, a2 } = c;
    for (let i = x.length - 1; i >= 0; i--) { const v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2; z2 = b2 * v - a2 * y; x[i] = y; }
    return x;
  }
  function zeroPhase(c, x) { bqRun(c, x); bqRunReverse(c, x); return x; }
  function bqMagDb(c, f, fs) {
    const w = (TWO_PI * f) / fs, cr = Math.cos(w), ci = -Math.sin(w), c2r = Math.cos(2 * w), c2i = -Math.sin(2 * w);
    const nr = c.b0 + c.b1 * cr + c.b2 * c2r, ni = c.b1 * ci + c.b2 * c2i, dr = 1 + c.a1 * cr + c.a2 * c2r, di = c.a1 * ci + c.a2 * c2i;
    return 10 * Math.log10((nr * nr + ni * ni) / (dr * dr + di * di));
  }
  function besselI0(x) { let s = 1, t = 1; for (let k = 1; k < 40; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; if (t < 1e-12 * s) break; } return s; }
  const firCache = {};
  function decimFir(os) {
    if (firCache[os]) return firCache[os];
    const N = os === 2 ? 95 : os === 4 ? 191 : 255, beta = 8.6, fc = 20500 / (SR * os), h = new Float64Array(N), M = (N - 1) / 2;
    let sum = 0; const i0b = besselI0(beta);
    for (let k = 0; k < N; k++) {
      const m = k - M, sinc = m === 0 ? 2 * fc : Math.sin(TWO_PI * fc * m) / (Math.PI * m);
      const r = m / M, w = besselI0(beta * Math.sqrt(Math.max(0, 1 - r * r))) / i0b;
      h[k] = sinc * w; sum += h[k];
    }
    for (let k = 0; k < N; k++) h[k] /= sum;
    return (firCache[os] = h);
  }
  function decimate(x, os, outLen) {
    if (os === 1) return x.length === outLen ? x : x.slice(0, outLen);
    const h = decimFir(os), N = h.length, D = (N - 1) / 2, y = new Float64Array(outLen), L = x.length;
    for (let m = 0; m < outLen; m++) {
      const c = m * os + D; let acc = 0;
      const k0 = Math.max(0, c - (L - 1)), k1 = Math.min(N - 1, c);
      for (let k = k0; k <= k1; k++) acc += h[k] * x[c - k];
      y[m] = acc;
    }
    return y;
  }
  /** Windowed-sinc resampler (Kaiser, 32 zero crossings). */
  function resample(x, srIn, srOut) {
    if (srIn === srOut) return Float32Array.from(x);
    const ratio = srOut / srIn, n = Math.floor(x.length * ratio), y = new Float32Array(n);
    const cut = Math.min(1, ratio) * 0.95, Z = 32, W = Math.ceil(Z / cut), beta = 9, i0b = besselI0(beta), RES = 256;
    const tab = new Float64Array(Z * RES + 2);
    for (let i = 0; i < tab.length; i++) {
      const u = i / RES, r = u / Z;
      tab[i] = (u === 0 ? 1 : Math.sin(Math.PI * u) / (Math.PI * u)) * (r < 1 ? besselI0(beta * Math.sqrt(1 - r * r)) / i0b : 0);
    }
    for (let m = 0; m < n; m++) {
      const t = m / ratio, i0 = Math.floor(t); let acc = 0;
      for (let k = i0 - W + 1; k <= i0 + W; k++) {
        if (k < 0 || k >= x.length) continue;
        const u = Math.abs(t - k) * cut * RES, j = Math.floor(u);
        if (j >= Z * RES) continue;
        acc += x[k] * (tab[j] + (tab[j + 1] - tab[j]) * (u - j));
      }
      y[m] = acc * cut;
    }
    return y;
  }
  function makeNoise(seed) { let s = seed >>> 0 || 1; return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 2147483648 - 1; }; }

  /* ------------------------------------------------------------------ base64 */
  const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  const B64I = (() => { const a = new Int16Array(256).fill(-1); for (let i = 0; i < 64; i++) a[B64.charCodeAt(i)] = i; return a; })();
  function bytesToB64(u8) {
    let s = '';
    for (let i = 0; i < u8.length; i += 3) {
      const n = (u8[i] << 16) | ((u8[i + 1] || 0) << 8) | (u8[i + 2] || 0);
      s += B64[(n >> 18) & 63] + B64[(n >> 12) & 63] + (i + 1 < u8.length ? B64[(n >> 6) & 63] : '=') + (i + 2 < u8.length ? B64[n & 63] : '=');
    }
    return s;
  }
  function b64ToBytes(s) {
    s = s.replace(/[^A-Za-z0-9+/]/g, '');
    const out = new Uint8Array(Math.floor((s.length * 3) / 4)); let o = 0;
    for (let i = 0; i < s.length; i += 4) {
      const a = B64I[s.charCodeAt(i)], b = B64I[s.charCodeAt(i + 1)], c = i + 2 < s.length ? B64I[s.charCodeAt(i + 2)] : -1, d = i + 3 < s.length ? B64I[s.charCodeAt(i + 3)] : -1;
      const n = (a << 18) | (b << 12) | ((c < 0 ? 0 : c) << 6) | (d < 0 ? 0 : d);
      out[o++] = (n >> 16) & 255; if (c >= 0) out[o++] = (n >> 8) & 255; if (d >= 0) out[o++] = n & 255;
    }
    return out.subarray(0, o);
  }
  function f32ToB64(f) { const a = Float32Array.from(f); return bytesToB64(new Uint8Array(a.buffer)); }
  function b64ToF32(s) { const u = b64ToBytes(s), c = new Uint8Array(u.length - (u.length % 4)); c.set(u.subarray(0, c.length)); return new Float32Array(c.buffer); }
  function pcm16ToB64(f) {
    const a = new Int16Array(f.length);
    for (let i = 0; i < f.length; i++) a[i] = clamp(Math.round(f[i] * 32767), -32768, 32767);
    return bytesToB64(new Uint8Array(a.buffer));
  }
  function b64ToPcm16(s) {
    const u = b64ToBytes(s), c = new Uint8Array(u.length - (u.length % 2)); c.set(u.subarray(0, c.length));
    const a = new Int16Array(c.buffer), f = new Float32Array(a.length);
    for (let i = 0; i < a.length; i++) f[i] = a[i] / 32768;
    return f;
  }
  const capCache = new Map();
  function capturedSamples(cap) {
    if (!cap || !cap.b64) return null;
    let v = capCache.get(cap.b64);
    if (!v) {
      v = b64ToF32(cap.b64);
      if (cap.sr && cap.sr !== SR) v = resample(v, cap.sr, SR);
      if (capCache.size > 64) capCache.clear();
      capCache.set(cap.b64, v);
    }
    return v;
  }

  /* ------------------------------------------------------------------ noise + rumble (round 2) */
  // Seeded white noise: hashes the seed so neighbouring seeds give unrelated streams.
  function seededNoise(seed) {
    let h = Math.imul((seed >>> 0) || 1, 0x9e3779b1) ^ 0x85ebca6b; h = Math.imul(h ^ (h >>> 13), 0xc2b2ae35) ^ 0x27d4eb2f;
    const r = makeNoise(h >>> 0 || 1); for (let i = 0; i < 16; i++) r(); return r;
  }
  /** TPT state-variable filter (Zavalishin): stable under fast cutoff modulation. mode 'lp' | 'bp' (peak gain 1) | 'hp'. */
  function svf(mode, fs) {
    let ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0, k = 1;
    return {
      set(fc, q) { const g = Math.tan((Math.PI * Math.min(fc, fs * 0.49)) / fs); k = 1 / q; a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2; },
      run(v0) {
        const v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        return mode === 'lp' ? v2 : mode === 'bp' ? k * v1 : v0 - k * v1 - v2;
      },
    };
  }
  // envelope: delay, raised-cosine attack, exponential decay (to -60 dB after decayMs). Returns [Float64Array, lastIndex].
  function grainEnv(n, delayMs, attackMs, decayMs, holdMs) {
    const env = new Float64Array(n), d = Math.round((delayMs / 1000) * SR), a = Math.round((attackMs / 1000) * SR), k = -3 / ((decayMs / 1000) * SR), hd = Math.round(((holdMs || 0) / 1000) * SR);
    let last = 0;
    for (let i = d; i < n; i++) {
      const j = i - d; let v;
      if (j < a) v = 0.5 - 0.5 * Math.cos((Math.PI * (j + 1)) / (a + 1)); else if (j < a + hd) v = 1; else { v = Math.pow(10, (j - a - hd) * k); if (v < 1e-5) break; }
      env[i] = v; last = i;
    }
    return [env, last];
  }
  function normGrain(f, env, last, gain) {
    let s = 0, e = 0; for (let i = 0; i <= last; i++) { const w = env[i] * env[i]; s += f[i] * f[i] * w; e += w; }
    const g = e > 0 && s > 0 ? gain / Math.sqrt(s / e) : 0;
    for (let i = 0; i <= last; i++) f[i] *= env[i] * g;
    for (let i = last + 1; i < f.length; i++) f[i] = 0;
    return f;
  }
  /** Noise layer at 48 kHz (pre-EQ): white noise -> swept SVF -> envelope; rms at the envelope peak = 0.5 * level. */
  function renderNoise(nz, n) {
    if (!(nz.level > 0) || n < 1) return null;
    const [env, last] = grainEnv(n, 0, nz.attack, nz.decay, nz.hold), f = new Float64Array(n), rnd = seededNoise(nz.seed), flt = svf(nz.type, SR);
    const swN = (nz.sweep / 1000) * SR, lr = Math.log(nz.freqEnd / nz.freq);
    for (let i = 0; i <= last; i++) {
      if ((i & 15) === 0) flt.set(nz.freq * Math.exp(lr * (swN > 0 ? Math.min(1, i / swN) : 1)), nz.q);
      f[i] = flt.run(rnd());
    }
    return normGrain(f, env, last, 0.5 * nz.level);
  }
  /** Rumble layer at 48 kHz (pre-EQ): band-limited noise (2-pole HP + 2-pole LP around tone x final pitch), delay/attack/decay, own tanh drive. */
  function renderRumble(ru, n, finalF) {
    if (!(ru.level > 0) || n < 1) return null;
    const c = ru.tone * finalF, lo = c / Math.pow(2, ru.width / 2), hi = c * Math.pow(2, ru.width / 2);
    const [env, last] = grainEnv(n, ru.delay, ru.attack, ru.decay, ru.hold), f = new Float64Array(n), rnd = seededNoise(ru.seed + 7919);
    const h = svf('hp', SR), l = svf('lp', SR); h.set(Math.max(10, lo), 0.707); l.set(hi, 0.707);
    // pre-roll so the filters are settled when the envelope opens
    const pre = Math.round(SR / Math.max(10, lo)), start = Math.max(0, env.findIndex((v) => v > 0));
    for (let i = 0; i < pre; i++) l.run(h.run(rnd()));
    for (let i = start; i <= last; i++) f[i] = l.run(h.run(rnd()));
    normGrain(f, env, last, 1);
    if (ru.drive > 0) {
      const a = 0.35 * Math.pow(10, (ru.drive * 30) / 20), na = Math.tanh(a);
      for (let i = 0; i <= last; i++) f[i] = Math.tanh(a * f[i]) / na;
    }
    for (let i = 0; i <= last; i++) f[i] *= 0.5 * ru.level;
    return f;
  }
  function eqRun48(e, x) {
    if (Math.abs(e.low.g) > 0.01) bqRun(biquad('lowshelf', e.low.f, SR, 0.707, e.low.g), x);
    if (Math.abs(e.bell.g) > 0.01) bqRun(biquad('peak', e.bell.f, SR, e.bell.q, e.bell.g), x);
    if (Math.abs(e.high.g) > 0.01) bqRun(biquad('highshelf', Math.min(e.high.f, SR * 0.45), SR, 0.707, e.high.g), x);
    return x;
  }

  /* ------------------------------------------------------------------ body waveforms (kick-next) */
  // Band-limited triangle / saw / square for the body oscillator. Evaluated at the oversampled rate with polyBLEP (saw,
  // square) and polyBLAMP (triangle), phase-continuous because the caller integrates the frequency. All peak at +-1
  // (before the RMS match, see WAVE_GAIN) and are aligned to the sine: the sine's start phase gives the same "hit".
  //   triangle: same phase as sine (zero at 0 rising, peak at 90, trough at 270).
  //   saw: falling ramp, jumps up to +1 at 90 deg; start phase 0 -> value 0 (falling), 90 -> +1 (the peak at the jump).
  //   square: sign(sin) (+1 from 0 to 180 deg), so every start phase 0..90 begins at +1.
  // RMS match: the sine's rms is 0.7071; tri and saw have 0.5774 (x1.2247), square 1 (x0.7071). RMS (not peak) because
  // the drive stage and the ear respond to energy; peaks of tri/saw reach 1.22, the limiter deals with them.
  const WAVE_GAIN = [1, Math.SQRT1_2 / Math.sqrt(1 / 3), Math.SQRT1_2 / Math.sqrt(1 / 3), Math.SQRT1_2];
  const INV_TWO_PI = 1 / TWO_PI;
  // Residuals of the ideal step / ramp convolved with the cubic B-spline kernel (4 samples wide). x = distance from the
  // edge in samples (negative before it). Returns the correction for a UNIT step / UNIT slope change (per sample).
  // A cubic B-spline lowpass falls as sinc^4 (24 dB/oct); the usual 2-sample polyBLEP only as sinc^2.
  function blep(t, dt) {
    let x;
    if (t < 2 * dt) x = t / dt; else if (t > 1 - 2 * dt) x = (t - 1) / dt; else return 0;
    if (x < 0) {
      if (x < -1) { const y = x + 2; return (y * y * y * y) / 24; }
      return 0.5 + (2 / 3) * x - (x * x * x) / 3 - (x * x * x * x) / 8;
    }
    if (x < 1) return -0.5 + (2 / 3) * x - (x * x * x) / 3 + (x * x * x * x) / 8;
    const y = 2 - x; return -(y * y * y * y) / 24;
  }
  function blamp(t, dt) {
    let x;
    if (t < 2 * dt) x = t / dt; else if (t > 1 - 2 * dt) x = (t - 1) / dt; else return 0;
    if (x < 0) {
      if (x < -1) { const y = x + 2; return (y * y * y * y * y) / 120; }
      return 7 / 30 + x / 2 + (x * x) / 3 - (x * x * x * x) / 12 - (x * x * x * x * x) / 40;
    }
    if (x < 1) return 7 / 30 - x / 2 + (x * x) / 3 - (x * x * x * x) / 12 + (x * x * x * x * x) / 40;
    const y = 2 - x; return (y * y * y * y * y) / 120;
  }
  /** kind 1 triangle, 2 saw, 3 square. u phase in cycles, du increment per sample. */
  function waveBL(kind, u, du) {
    if (u >= 1) u -= 1;
    if (kind === 2) {
      let t = u - 0.25; if (t < 0) t += 1;
      return 1 - 2 * t + 2 * blep(t, du);
    }
    if (kind === 3) {
      let t = u + 0.5; if (t >= 1) t -= 1;
      return (u < 0.5 ? 1 : -1) + 2 * (blep(u, du) - blep(t, du));
    }
    let v, t1 = u - 0.25, t2 = u - 0.75;
    if (t1 < 0) t1 += 1; if (t2 < 0) t2 += 1;
    v = u < 0.25 ? 4 * u : u < 0.75 ? 2 - 4 * u : 4 * u - 4;
    return v - 8 * du * blamp(t1, du) + 8 * du * blamp(t2, du);
  }

  /* ------------------------------------------------------------------ render */
  /**
   * Render a kick. opts: { midi, oversample: 1|2|4 (default 4), mute: {body, click, sub}, noDrive, noLimit, noCaptured }
   * Returns { sr, samples: Float32Array, freq: Float32Array (body Hz per sample), amp: Float32Array (body amp per sample),
   *           clickEnd: sample index where click layer ends, ms: render time }
   */
  function render(params, opts) {
    opts = opts || {};
    const t0 = now();
    const p = normalize(params), os = opts.oversample === 1 || opts.oversample === 2 ? opts.oversample : 4, fs = SR * os;
    const lenS = Math.max(1, Math.round((Math.min(p.length, opts.maxMs || Infinity) / 1000) * SR)), N = lenS * os;
    const ratio = pitchRatio(p, opts.midi), mute = opts.mute || {};
    const b = p.body, finalF = b.pitch[b.pitch.length - 1].f * ratio;
    const pitchNext = curveWalker(b.pitch, 'f', true, fs), ampNext = curveWalker(b.amp, 'g', false, fs);
    const pre = new Float64Array(N), freqOut = new Float32Array(lenS), ampOut = new Float32Array(lenS);
    const subOn = p.sub.level > 0 && !mute.sub, sub = subOn ? new Float64Array(N) : null;
    let ph = ((b.phase + (b.invert ? 180 : 0)) * Math.PI) / 180;
    // kick-next: body wave (0 sine = exactly the old code path), sub oscillator own phase
    const waveId = WAVES.indexOf(b.wave), wGain = WAVE_GAIN[waveId] * (b.invert ? -1 : 1);
    let sph = ph; // sub phase: sine convention, locked to the body start
    if (waveId === 1 || waveId === 3) ph = (b.phase * Math.PI) / 180;
    else if (waveId === 2) ph = 1.5 * Math.PI - (2 * b.phase * Math.PI) / 180;
    const dbgPh = opts.debugPhase ? new Float64Array(N) : null; // test hook: body phase (rad) per oversampled sample
    const subFollow = p.sub.follow, subBodyAmp = p.sub.amp === 'body', subMul = Math.pow(2, p.sub.octave);
    const subOwn = subOn && (waveId !== 0 || p.sub.octave !== 0);
    const shK = b.shape > 0 ? 0.05 + 10 * Math.pow(b.shape, 1.5) : 0, shN = shK ? Math.tanh(shK) : 1;
    const fadeMs = b.phase !== 0 && b.phase !== 90 ? Math.max(1, b.fadeIn) : b.fadeIn, fadeN = Math.round((fadeMs / 1000) * fs);
    const lvl = mute.body ? 0 : b.level, nyq = fs * 0.45;
    const subAtt = Math.round(0.004 * fs), subDecK = -3 / ((p.sub.decay / 1000) * fs);
    let subStart = -1, aS = b.amp[0].g;
    const aK = 1 - Math.exp(-1 / (0.00015 * fs));
    for (let i = 0; i < N; i++) {
      const f = Math.min(pitchNext() * ratio, nyq);
      aS += (ampNext() - aS) * aK; const a = aS;
      if (dbgPh) dbgPh[i] = ph;
      const s = waveId === 0 ? Math.sin(ph) : waveBL(waveId, ph * INV_TWO_PI, f / fs);
      let v = shK ? Math.tanh(shK * s) / shN : s;
      if (waveId !== 0) v *= wGain;
      v *= a * lvl;
      let fadeG = 1;
      if (i < fadeN) { fadeG = 0.5 - 0.5 * Math.cos((Math.PI * i) / fadeN); v *= fadeG; }
      pre[i] = v;
      if (subOn) {
        const ss = subOwn ? Math.sin(sph) : s; // sub is always a pure sine
        if (subFollow) {
          sub[i] = ss * (subBodyAmp ? a : Math.pow(10, i * subDecK)) * fadeG * p.sub.level;
        } else {
          if (subStart < 0 && f <= finalF * 1.5) subStart = i;
          if (subStart >= 0) {
            const k = i - subStart;
            const env = (k < subAtt ? 0.5 - 0.5 * Math.cos((Math.PI * k) / subAtt) : 1) * Math.pow(10, Math.max(0, k - subAtt) * subDecK);
            sub[i] = ss * env * p.sub.level;
          }
        }
        if (subOwn) { sph += (TWO_PI * f * subMul) / fs; if (sph > TWO_PI) sph -= TWO_PI; }
      }
      if (i % os === 0) { freqOut[i / os] = f; ampOut[i / os] = a * b.level; }
      ph += (TWO_PI * f) / fs;
      if (ph > TWO_PI) ph -= TWO_PI;
    }
    // synth click (goes through the drive)
    const c = p.click;
    let clickEnd = 0;
    if (c.source === 'synth' && c.level > 0 && !mute.click) {
      const s = c.synth, off = Math.round((c.offset / 1000) * fs), decN = (s.decay / 1000) * fs;
      const len = Math.min(N - off, Math.ceil(decN * 1.4));
      if (len > 0) {
        const nz = new Float64Array(len), rnd = makeNoise(0x9e3779b9);
        for (let i = 0; i < len; i++) nz[i] = rnd();
        bqRun(biquad('bp', s.tone, fs, 0.9), nz);
        const ck = new Float64Array(len);
        for (let i = 0; i < len; i++) {
          const env = Math.pow(10, (-3 * i) / decN);
          ck[i] = (s.noise * 2.2 * nz[i] + s.blip * Math.sin((TWO_PI * s.pitch * i) / fs)) * env * c.level;
        }
        if (c.hp > 25) bqRun(biquad('hp', c.hp, fs, 0.707), ck);
        for (let i = 0; i < len; i++) pre[off + i] += ck[i];
        clickEnd = Math.ceil((off + len) / os);
      }
    }
    // drive (oversampled)
    const d = p.drive;
    if (d.amount > 0 && d.mix > 0 && !opts.noDrive) {
      const g = Math.pow(10, (d.amount * 36) / 20), mix = d.mix, dry = 1 - mix;
      if (d.character === 'soft') {
        const n = Math.tanh(g);
        for (let i = 0; i < N; i++) pre[i] = mix * (Math.tanh(g * pre[i]) / n) + dry * pre[i];
      } else if (d.character === 'hard') {
        for (let i = 0; i < N; i++) { const u = g * pre[i]; pre[i] = mix * (u > 1 ? 1 : u < -1 ? -1 : u) + dry * pre[i]; }
      } else {
        const bias = 0.45, tb = Math.tanh(bias), n = Math.tanh(g + bias) - tb;
        for (let i = 0; i < N; i++) pre[i] = mix * ((Math.tanh(g * pre[i] + bias) - tb) / n) + dry * pre[i];
        bqRun(biquad('hp', 8, fs, 0.6), pre);
      }
    }
    if (subOn) for (let i = 0; i < N; i++) pre[i] += sub[i];
    // EQ
    const e = p.eq;
    if (Math.abs(e.low.g) > 0.01) bqRun(biquad('lowshelf', e.low.f, fs, 0.707, e.low.g), pre);
    if (Math.abs(e.bell.g) > 0.01) bqRun(biquad('peak', e.bell.f, fs, e.bell.q, e.bell.g), pre);
    if (Math.abs(e.high.g) > 0.01) bqRun(biquad('highshelf', e.high.f, fs, 0.707, e.high.g), pre);
    const y = decimate(pre, os, lenS);
    // noise + rumble (round 2): rendered at 48 kHz whatever the oversampling, so the grain is identical while dragging
    // (2x) and after release (4x); same EQ, added after decimation.
    const gN = mute.noise ? null : renderNoise(p.noise, lenS), gR = mute.rumble ? null : renderRumble(p.rumble, lenS, finalF);
    let layerNoise = null, layerRumble = null;
    if (opts.layers) { if (gN) layerNoise = eqRun48(e, gN); if (gR) layerRumble = eqRun48(e, gR); for (const g of [layerNoise, layerRumble]) if (g) for (let i = 0; i < lenS; i++) y[i] += g[i]; }
    else if (gN || gR) { const g = gN || gR; if (gN && gR) for (let i = 0; i < lenS; i++) g[i] += gR[i]; eqRun48(e, g); for (let i = 0; i < lenS; i++) y[i] += g[i]; }
    // captured click (post EQ, it already is a finished sound)
    if (c.source === 'captured' && c.level > 0 && !mute.click && !opts.noCaptured) {
      const cap = capturedSamples(c.captured);
      if (cap) {
        const off = Math.round((c.offset / 1000) * SR), n = Math.min(cap.length, lenS - off);
        let ck = cap;
        if (c.hp > 25) ck = bqRun(biquad('hp', c.hp, SR, 0.707), Float64Array.from(cap));
        for (let i = 0; i < n; i++) y[off + i] += ck[i] * c.level;
        clickEnd = Math.max(clickEnd, off + n);
      }
    }
    // output gain, end fade, limiter
    const og = dbToGain(p.out.gain);
    for (let i = 0; i < lenS; i++) y[i] *= og;
    const fl = Math.min(Math.round(0.005 * SR), Math.floor(lenS * 0.1));
    for (let i = 0; i < fl; i++) y[lenS - 1 - i] *= 0.5 - 0.5 * Math.cos((Math.PI * i) / fl);
    const lay = (g) => { if (!g) return new Float32Array(lenS); const o = new Float32Array(lenS); for (let i = 0; i < lenS; i++) o[i] = g[i] * og; for (let i = 0; i < fl; i++) o[lenS - 1 - i] *= 0.5 - 0.5 * Math.cos((Math.PI * i) / fl); return o; };
    if (p.out.limit && !opts.noLimit) limit(y, dbToGain(p.out.ceiling));
    const out = Float32Array.from(y);
    const res = { sr: SR, samples: out, freq: freqOut, amp: ampOut, clickEnd, ms: now() - t0 };
    if (dbgPh) res.debugPhase = dbgPh;
    if (opts.layers) { res.noise = lay(layerNoise); res.rumble = lay(layerRumble); }
    return res;
  }

  /** Clean lookahead peak limiter (1.5 ms lookahead, 60 ms release); gain only, no clipping. In place. */
  function limit(y, ceil) {
    const n = y.length, L = Math.round(0.0015 * SR), rel = 1 - Math.exp(-1 / (0.06 * SR));
    let over = false;
    for (let i = 0; i < n; i++) if (Math.abs(y[i]) > ceil) { over = true; break; }
    if (!over) return y;
    const req = new Float64Array(n);
    for (let i = 0; i < n; i++) { const a = Math.abs(y[i]); req[i] = a > ceil ? ceil / a : 1; }
    const m = new Float64Array(n);
    for (let i = 0; i < n; i++) { let v = 1; const e = Math.min(n - 1, i + L); for (let k = i; k <= e; k++) if (req[k] < v) v = req[k]; m[i] = v; }
    let r = 1;
    for (let i = 0; i < n; i++) { r = Math.min(m[i], r + (1 - r) * rel); m[i] = r; }
    let acc = 0; const g = new Float64Array(n);
    for (let i = 0; i < n; i++) { acc += m[i]; if (i > L) acc -= m[i - L - 1]; g[i] = acc / Math.min(i + 1, L + 1); }
    for (let i = 0; i < n; i++) y[i] *= g[i]; // box-average of the look-ahead minimum: g[i] <= req[i] by construction
    return y;
  }

  /** Layers for drawing (visual only; layers pass the chain separately, so they do not sum exactly to full). */
  function renderLayers(params, opts) {
    opts = Object.assign({}, opts || {});
    const full = render(params, Object.assign({}, opts, { layers: true }));
    const body = render(params, Object.assign({}, opts, { mute: { click: true, sub: true, noise: true, rumble: true } }));
    const click = render(params, Object.assign({}, opts, { mute: { body: true, sub: true, noise: true, rumble: true } }));
    const p = normalize(params);
    const sub = p.sub.level > 0 ? render(params, Object.assign({}, opts, { mute: { body: true, click: true, noise: true, rumble: true } })) : null;
    const clean = render(params, Object.assign({}, opts, { noDrive: true }));
    const grit = new Float32Array(full.samples.length);
    for (let i = 0; i < grit.length; i++) grit[i] = full.samples[i] - clean.samples[i];
    return { sr: SR, full: full.samples, body: body.samples, click: click.samples, sub: sub ? sub.samples : new Float32Array(full.samples.length), grit, noise: full.noise, rumble: full.rumble, freq: full.freq, amp: full.amp };
  }

  /* ------------------------------------------------------------------ WAV */
  function parseWav(buf) {
    const u8 = buf instanceof Uint8Array ? buf : new Uint8Array(buf.buffer ? buf.buffer : buf, buf.byteOffset || 0, buf.byteLength);
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const tag = (o) => String.fromCharCode(u8[o], u8[o + 1], u8[o + 2], u8[o + 3]);
    if (u8.length < 12 || tag(0) !== 'RIFF' || tag(8) !== 'WAVE') throw new Error('not a RIFF/WAVE file');
    let o = 12, fmt = null, data = null;
    while (o + 8 <= u8.length) {
      const id = tag(o); let size = dv.getUint32(o + 4, true); const body = o + 8;
      if (id === 'fmt ') {
        fmt = { format: dv.getUint16(body, true), channels: dv.getUint16(body + 2, true), sr: dv.getUint32(body + 4, true), align: dv.getUint16(body + 12, true), bits: dv.getUint16(body + 14, true) };
        if (fmt.format === 0xfffe && size >= 26) fmt.format = dv.getUint16(body + 24, true);
      } else if (id === 'data') {
        if (size === 0 || size === 0xffffffff || body + size > u8.length) size = u8.length - body;
        data = { o: body, size };
      }
      if (data && fmt) break;
      o = body + size + (size & 1);
    }
    if (!fmt || !data) throw new Error('WAV without fmt or data chunk');
    const { format, channels, bits } = fmt, bps = bits / 8, align = fmt.align || channels * bps, frames = Math.floor(data.size / align);
    if (!(format === 1 || format === 3)) throw new Error('unsupported WAV format ' + format);
    const ch = []; for (let c = 0; c < channels; c++) ch.push(new Float32Array(frames));
    for (let i = 0; i < frames; i++) {
      for (let c = 0; c < channels; c++) {
        const q = data.o + i * align + c * bps; let v;
        if (format === 3) v = bits === 64 ? dv.getFloat64(q, true) : dv.getFloat32(q, true);
        else if (bits === 8) v = (u8[q] - 128) / 128;
        else if (bits === 16) v = dv.getInt16(q, true) / 32768;
        else if (bits === 24) { let n = u8[q] | (u8[q + 1] << 8) | (u8[q + 2] << 16); if (n & 0x800000) n -= 0x1000000; v = n / 8388608; }
        else if (bits === 32) v = dv.getInt32(q, true) / 2147483648;
        else throw new Error('unsupported bit depth ' + bits);
        ch[c][i] = v;
      }
    }
    return { sr: fmt.sr, channels: ch, bits, format: format === 3 ? 'float' : 'pcm' };
  }
  function toMono(ch) {
    if (ch.length === 1) return Float32Array.from(ch[0]);
    const n = ch[0].length, m = new Float32Array(n);
    for (let i = 0; i < n; i++) { let s = 0; for (let c = 0; c < ch.length; c++) s += ch[c][i]; m[i] = s / ch.length; }
    return m;
  }
  /** Encode mono Float32 -> WAV bytes (Uint8Array). bits 16 | 24 | 32 (float). */
  function encodeWav(samples, sr, bits) {
    sr = sr || SR; bits = bits || 24;
    const bps = bits / 8, n = samples.length, buf = new ArrayBuffer(44 + n * bps), dv = new DataView(buf), u8 = new Uint8Array(buf);
    const w = (o, s) => { for (let i = 0; i < 4; i++) u8[o + i] = s.charCodeAt(i); };
    w(0, 'RIFF'); dv.setUint32(4, 36 + n * bps, true); w(8, 'WAVE'); w(12, 'fmt '); dv.setUint32(16, 16, true);
    dv.setUint16(20, bits === 32 ? 3 : 1, true); dv.setUint16(22, 1, true); dv.setUint32(24, sr, true);
    dv.setUint32(28, sr * bps, true); dv.setUint16(32, bps, true); dv.setUint16(34, bits, true); w(36, 'data'); dv.setUint32(40, n * bps, true);
    for (let i = 0; i < n; i++) {
      const v = clamp(samples[i], -1, 1), q = 44 + i * bps;
      if (bits === 32) dv.setFloat32(q, v, true);
      else if (bits === 16) dv.setInt16(q, Math.round(v * 32767), true);
      else { let x = Math.round(v * 8388607); if (x < 0) x += 0x1000000; u8[q] = x & 255; u8[q + 1] = (x >> 8) & 255; u8[q + 2] = (x >> 16) & 255; }
    }
    return u8;
  }
  /** WAV bytes -> mono 48 kHz Float32Array. */
  function wavToMono48(bytes) { const w = parseWav(bytes); return resample(toMono(w.channels), w.sr, SR); }
  /** Index of the onset (first sample within -40 dB of the peak, backed off to a quiet point, max 1 ms). */
  function findOnset(x) {
    let pk = 0; for (let i = 0; i < x.length; i++) pk = Math.max(pk, Math.abs(x[i]));
    const thr = pk * 0.01; let i = 0;
    while (i < x.length && Math.abs(x[i]) < thr) i++;
    let j = i; const lim = Math.max(0, i - Math.round(0.001 * SR));
    while (j > lim && Math.abs(x[j - 1]) > thr * 0.1) j--;
    return Math.max(0, j);
  }
  /** Onset-trim, cap length (ms), short fades. */
  function prepareKick(x, maxMs) {
    const on = findOnset(x), n = Math.min(x.length - on, Math.round(((maxMs || 1500) / 1000) * SR)), y = x.slice(on, on + n);
    const fo = Math.min(Math.round(0.01 * SR), n >> 3);
    if (on + n < x.length) for (let i = 0; i < fo; i++) y[n - 1 - i] *= i / fo;
    return y;
  }

  /* ------------------------------------------------------------------ analysis: pitch tracking */
  function envFollow(x, ms) {
    const n = x.length, k = Math.exp(-1 / ((ms / 1000) * SR)), a = new Float64Array(n);
    let e = 0; for (let i = 0; i < n; i++) { e = Math.max(Math.abs(x[i]), e * k); a[i] = e; }
    e = 0; for (let i = n - 1; i >= 0; i--) { e = Math.max(Math.abs(x[i]), e * k); a[i] = Math.max(a[i], e); }
    return a;
  }
  function hystCross(y, env, endI, hk) {
    const cross = []; let state = 0, lastUp = -1, lastDn = -1;
    for (let i = 1; i <= endI; i++) {
      const a = y[i - 1], v = y[i];
      if (a <= 0 && v > 0) lastUp = i - 1 + a / (a - v);
      if (a >= 0 && v < 0) lastDn = i - 1 + a / (a - v);
      const h = env[i] * hk;
      if (v > h && state !== 1 && lastUp >= 0) { cross.push({ i: lastUp, up: true }); state = 1; }
      else if (v < -h && state !== -1 && lastDn >= 0) { cross.push({ i: lastDn, up: false }); state = -1; }
    }
    return cross;
  }
  /**
   * Track the fundamental (robust to distortion and strong 2nd harmonics): a bank of zero-phase low-passes
   * (cutoffs 1.25x apart); in each, hysteresis zero crossings give full-period estimates, kept only where the cutoff
   * sits 1.05..1.5x above the estimate (so the 2nd harmonic is >= 25 dB down). Per 1 ms the lowest candidate within
   * 10 dB of the strongest wins, then a median clean-up.
   * Returns { t: ms[], f: Hz[], w: weight 0..1[], cross: [{t ms, up}] (from the matching band), endMs }
   */
  function trackPitch(x, opts) {
    opts = opts || {};
    const y0 = Float64Array.from(x);
    zeroPhase(biquad('hp', 15, SR, 0.6), y0);
    const env0 = envFollow(y0, 12);
    let pk = 0; for (let i = 0; i < env0.length; i++) pk = Math.max(pk, env0[i]);
    const floor = pk * dbToGain(opts.floorDb || -45);
    let endI = env0.length - 1; while (endI > 0 && env0[endI] < floor) endI--;
    const nG = Math.floor((endI / SR) * 1000) + 1, bands = [];
    for (let cut = 32; cut <= 2000; cut *= 1.25) {
      const y = Float64Array.from(y0), lp = biquad('lp', cut, SR, 0.6);
      zeroPhase(lp, y); zeroPhase(lp, y);
      const env = envFollow(y, 8), cr = hystCross(y, env, endI, 0.12);
      const gf = new Float64Array(nG), ga = new Float64Array(nG), ea = new Float64Array(nG);
      for (let g = 0; g < nG; g++) ea[g] = env[Math.min(endI, Math.round((g / 1000) * SR))];
      const est = [];
      for (let k = 0; k + 2 < cr.length; k++) {
        const per = cr[k + 2].i - cr[k].i; if (per <= 2) continue;
        const f = SR / per, r = cut / f;
        if (r < 1.05 || r > 1.5) continue;
        // periodicity check: a neighbouring period must agree within ~12 %
        const pPrev = k >= 1 ? cr[k + 1].i - cr[k - 1].i : 0, pNext = k + 3 < cr.length ? cr[k + 3].i - cr[k + 1].i : 0;
        const ok = (pPrev > 0 && Math.abs(Math.log(per / pPrev)) < 0.25) || (pNext > 0 && Math.abs(Math.log(per / pNext)) < 0.25);
        if (!ok) continue;
        est.push({ t: (cr[k + 1].i / SR) * 1000, f, a: env[Math.round(cr[k + 1].i)], per: (per / SR) * 1000 });
      }
      for (let k = 0; k + 1 < est.length; k++) {
        const A = est[k], Bq = est[k + 1];
        if (Bq.t - A.t > 1.6 * Math.max(A.per, Bq.per)) continue;
        for (let g = Math.ceil(A.t); g <= Math.floor(Bq.t) && g < nG; g++) {
          const u = (g - A.t) / Math.max(1e-9, Bq.t - A.t);
          gf[g] = Math.exp(Math.log(A.f) + (Math.log(Bq.f) - Math.log(A.f)) * u); ga[g] = A.a + (Bq.a - A.a) * u;
        }
      }
      bands.push({ cut, gf, ga, ea, cr });
    }
    // Viterbi over per-ms candidates: emission = level below the strongest band (dB/10) + 0.5 per octave above the
    // lowest valid candidate; transition = |jump| in cents / 100. Breaks the chain where there are no candidates.
    const t = [], f = [];
    let prev = null;
    const flush = (chain) => { for (const q of chain) { t.push(q.g); f.push(q.f); } };
    let chain = [];
    const finishChain = () => {
      if (!chain.length) return;
      // backtrack
      let j = 0, bc = Infinity; const last = chain[chain.length - 1];
      last.cands.forEach((c, i) => { if (c.cost < bc) { bc = c.cost; j = i; } });
      const out = [];
      for (let k = chain.length - 1; k >= 0; k--) { const c = chain[k].cands[j]; out.push({ g: chain[k].g, f: c.f }); j = c.from; }
      out.reverse(); flush(out); chain = [];
    };
    for (let g = 0; g < nG; g++) {
      let amax = 0, any = false; for (const b of bands) { amax = Math.max(amax, b.ea[g]); if (b.gf[g] > 0) any = true; }
      const cands = [];
      if (any && amax > 0) {
        let fmin = Infinity;
        for (const b of bands) if (b.gf[g] > 0 && b.ga[g] >= amax * 0.2) fmin = Math.min(fmin, b.gf[g]);
        for (const b of bands) {
          if (!(b.gf[g] > 0) || b.ga[g] < amax * 0.2) continue;
          cands.push({ f: b.gf[g], e: (-20 * Math.log10(b.ga[g] / amax)) / 10 + 0.5 * Math.log2(b.gf[g] / fmin), cost: 0, from: -1 });
        }
      }
      if (!cands.length) { finishChain(); prev = null; continue; }
      for (const c of cands) {
        if (!prev) { c.cost = c.e; continue; }
        let bc = Infinity, bi = -1;
        prev.forEach((pq, i) => { const v = pq.cost + Math.abs(Math.log(c.f / pq.f)) * CENTS / 100; if (v < bc) { bc = v; bi = i; } });
        c.cost = bc + c.e; c.from = bi;
      }
      chain.push({ g, cands }); prev = cands;
    }
    finishChain();
    const w = t.map((g) => Math.min(1, env0[Math.min(endI, Math.round((g / 1000) * SR))] / pk));
    // median-of-7 cleanup in log domain
    const lf = f.map(Math.log), fm = f.slice();
    for (let k = 0; k < f.length; k++) {
      const win = []; for (let j = Math.max(0, k - 3); j <= Math.min(f.length - 1, k + 3); j++) win.push(lf[j]);
      win.sort((p, q) => p - q); const med = win[win.length >> 1];
      fm[k] = Math.abs(lf[k] - med) * CENTS > 100 ? Math.exp(med) : f[k];
    }
    // crossings from the band that matches the track at that time
    const cross = [];
    let lastT = -1;
    for (let k = 0; k < t.length; k++) {
      const want = fm[k] * 1.25; let bj = 0, bd = Infinity;
      for (let j = 0; j < bands.length; j++) { const d = Math.abs(Math.log(bands[j].cut / want)); if (d < bd) { bd = d; bj = j; } }
      for (const c of bands[bj].cr) { const tc = (c.i / SR) * 1000; if (tc >= t[k] - 0.5 && tc < t[k] + 0.5 && tc > lastT) { cross.push({ t: tc, up: c.up }); lastT = tc; } }
    }
    return { t, f: fm, w, cross, endMs: (endI / SR) * 1000 };
  }

  /* ------------------------------------------------------------------ analysis: breakpoint fitting */
  function evalPts(pts, T, out) {
    const n = pts.length; let s = 0;
    for (let i = 0; i < T.length; i++) {
      const t = T[i];
      while (s < n - 2 && t >= pts[s + 1].t) s++;
      if (t <= pts[0].t) out[i] = pts[0].v;
      else if (t >= pts[n - 1].t) out[i] = pts[n - 1].v;
      else { const a = pts[s], b = pts[s + 1], d = b.t - a.t; out[i] = a.v + (b.v - a.v) * curveY(d > 0 ? (t - a.t) / d : 1, a.c); }
    }
    return out;
  }
  /**
   * Greedy breakpoint insertion + coordinate descent. cfg: { err(model, target) -> display units, tol, maxPts,
   * tStart, tEnd, endV (fixed end value or null), vMin, vMax, vStep, extra(pts) -> cost, errW (cost weight) }
   */
  function fitBreakpoints(T, Y, W, cfg) {
    const M = T.length, buf = new Float64Array(M);
    const cost = (pts) => {
      evalPts(pts, T, buf); let s = 0;
      for (let i = 0; i < M; i++) { const e = cfg.err(buf[i], Y[i]); s += W[i] * e * e; }
      return s * (cfg.errW || 1) + (cfg.extra ? cfg.extra(pts) : 0);
    };
    const segCost = (pts, k) => {
      const a = pts[k], b = pts[k + 1]; let s = 0;
      for (let i = 0; i < M; i++) {
        if (T[i] < a.t || T[i] > b.t) continue;
        const x = (T[i] - a.t) / Math.max(1e-9, b.t - a.t), m = a.v + (b.v - a.v) * curveY(x, a.c), e = cfg.err(m, Y[i]);
        s += W[i] * e * e;
      }
      return s;
    };
    const fitC = (pts) => {
      for (let k = 0; k < pts.length - 1; k++) {
        let best = 0, bc = Infinity;
        for (let c = -1; c <= 1.0001; c += 0.05) { pts[k].c = c; const v = segCost(pts, k); if (v < bc) { bc = v; best = c; } }
        pts[k].c = Math.round(best * 100) / 100;
      }
    };
    const pts = cfg.init ? cfg.init.map((q) => ({ t: q.t, v: q.v, c: q.c })) : [{ t: cfg.tStart, v: cfg.startV != null ? cfg.startV : Y[0], c: 0 }, { t: cfg.tEnd, v: cfg.endV != null ? cfg.endV : Y[M - 1], c: 0 }];
    for (;;) {
      if (cfg.init) break;
      fitC(pts);
      evalPts(pts, T, buf);
      let wi = -1, we = 0;
      for (let i = 0; i < M; i++) {
        if (W[i] < 0.02) continue;
        const e = Math.abs(cfg.err(buf[i], Y[i])) * (cfg.selW ? W[i] : 1);
        if (e > we && pts.every((q) => Math.abs(q.t - T[i]) > (cfg.minGap || 0.4))) { we = e; wi = i; }
      }
      if (wi < 0 || we < cfg.tol || pts.length >= cfg.maxPts) break;
      pts.push({ t: T[wi], v: Y[wi], c: 0 }); pts.sort((a, b) => a.t - b.t);
    }
    // coordinate descent
    const steps = pts.map((q, i) => ({ v: cfg.vStep, t: i > 0 && i < pts.length - 1 ? Math.max(0.2, (pts[i + 1].t - pts[i - 1].t) * 0.1) : 0, c: 0.2 }));
    let cur = cost(pts);
    for (let round = 0; round < (cfg.rounds || 40); round++) {
      let moved = false;
      for (let i = 0; i < pts.length; i++) {
        for (const key of ['v', 't', 'c']) {
          const st = steps[i][key];
          if (!st || st < 1e-5) continue;
          if (key === 'v' && i === pts.length - 1 && cfg.endV != null) continue;
          if (key === 'c' && i === pts.length - 1) continue;
          let improved = false;
          for (const dir of [1, -1]) {
            const old = pts[i][key]; let nv = old + dir * st;
            if (key === 'v') nv = clamp(nv, i === 0 && cfg.firstMin != null ? cfg.firstMin : cfg.vMin, cfg.vMax);
            if (key === 'c') nv = clamp(nv, -1, 1);
            if (key === 't') nv = clamp(nv, pts[i - 1].t + (cfg.minGap || 0.2), pts[i + 1].t - (cfg.minGap || 0.2));
            if (nv === old) continue;
            pts[i][key] = nv; const v = cost(pts);
            if (v < cur - 1e-12) { cur = v; improved = true; moved = true; break; }
            pts[i][key] = old;
          }
          if (!improved) steps[i][key] = st * 0.5;
        }
      }
      if (!moved && round > 4) { let any = false; for (const s of steps) if (s.v > cfg.vStep * 0.01) any = true; if (!any) break; }
    }
    evalPts(pts, T, buf);
    let maxE = 0, sumE = 0, sw = 0;
    for (let i = 0; i < M; i++) { const e = Math.abs(cfg.err(buf[i], Y[i])); if (W[i] >= 0.3) maxE = Math.max(maxE, e); sumE += W[i] * e; sw += W[i]; }
    return { pts, maxErr: maxE, meanErr: sw ? sumE / sw : 0 };
  }

  /** Cumulative phase (rad) at sorted times (ms) of a log-f breakpoint curve (pts with v = log f); 0.05 ms steps. */
  function phaseAt(pts, times) {
    const out = new Float64Array(times.length), n = pts.length, dt = 0.1;
    let acc = 0, t = 0, k = 0, s = 0;
    const fAt = (tm) => {
      while (s < n - 2 && tm >= pts[s + 1].t) s++;
      let v;
      if (tm <= pts[0].t) v = pts[0].v; else if (tm >= pts[n - 1].t) v = pts[n - 1].v;
      else { const a = pts[s], b = pts[s + 1], d = b.t - a.t; v = a.v + (b.v - a.v) * curveY(d > 0 ? (tm - a.t) / d : 1, a.c); }
      return Math.exp(v);
    };
    while (k < times.length) {
      const target = times[k];
      if (t + dt >= target) { out[k] = acc + TWO_PI * fAt((t + target) / 2) * ((target - t) / 1000); k++; continue; }
      acc += TWO_PI * fAt(t + dt / 2) * (dt / 1000); t += dt;
    }
    return out;
  }
  /* ------------------------------------------------------------------ analysis: envelopes, bands */
  /** RMS over one local period (period from fn(tMs) Hz), sampled every stepMs. Returns Float64Array (sine-equivalent amplitude). */
  function periodRms(x, tGrid, periodMs) {
    const n = x.length, cs = new Float64Array(n + 1);
    for (let i = 0; i < n; i++) cs[i + 1] = cs[i] + x[i] * x[i];
    const out = new Float64Array(tGrid.length);
    for (let k = 0; k < tGrid.length; k++) {
      const c = (tGrid[k] / 1000) * SR, h = (periodMs[k] / 1000) * SR * 0.5;
      const a = clamp(Math.round(c - h), 0, n), b = clamp(Math.round(c + h), 0, n);
      out[k] = b > a ? Math.sqrt(((cs[b] - cs[a]) / (b - a)) * 2) : 0;
    }
    return out;
  }
  const BAND_FC = (() => { const a = []; for (let i = 0; i < 24; i++) a.push(35 * Math.pow(15000 / 35, i / 23)); return a; })();
  /** 24 log-spaced band envelopes (dB, 1 ms frames, ~5 ms smoothing). Returns { fc, frames, db: Float32Array[24] } */
  function bandEnvelopes(x, nFrames, smoothMs) {
    const hop = SR / 1000, n = x.length, frames = nFrames || Math.ceil(n / hop), sm = Math.round(((smoothMs || 5) / 1000) * SR), out = [];
    const y = new Float64Array(n), cs = new Float64Array(n + 1);
    for (const fc of BAND_FC) {
      y.set(x);
      const c = biquad('bp', fc, SR, 2.5); bqRun(c, y); bqRun(c, y);
      for (let i = 0; i < n; i++) cs[i + 1] = cs[i] + y[i] * y[i];
      const d = new Float32Array(frames);
      for (let k = 0; k < frames; k++) {
        const cI = k * hop + hop / 2, a = clamp(Math.round(cI - sm / 2), 0, n), b = clamp(Math.round(cI + sm / 2), 0, n);
        d[k] = 10 * Math.log10((b > a ? (cs[b] - cs[a]) / sm : 0) + 1e-20);
      }
      out.push(d);
    }
    return { fc: BAND_FC, frames, db: out };
  }
  /** Mean |dB| difference over active cells (either above floor = max(orig) - rangeDb), frames [f0, f1). */
  function envDiff(eo, er, f0, f1, rangeDb) {
    let mx = -Infinity;
    for (const b of eo.db) for (let k = 0; k < b.length; k++) if (b[k] > mx) mx = b[k];
    const fl = mx - (rangeDb || 60); let s = 0, n = 0;
    const perBand = [];
    for (let j = 0; j < eo.db.length; j++) {
      const a = eo.db[j], b = er.db[j]; let bs = 0, bn = 0;
      for (let k = Math.max(0, f0 || 0); k < Math.min(a.length, f1 == null ? a.length : f1); k++) {
        const va = Math.max(a[k], fl), vb = Math.max(b[k], fl);
        if (va <= fl && vb <= fl) continue;
        bs += Math.abs(va - vb); bn++;
      }
      perBand.push(bn ? bs / bn : 0); s += bs; n += bn;
    }
    return { mean: n ? s / n : 0, perBand };
  }

  /* ------------------------------------------------------------------ FFT + metrics */
  function fft(re, im) {
    const n = re.length;
    for (let i = 1, j = 0; i < n; i++) { let bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
    for (let len = 2; len <= n; len <<= 1) {
      const ang = -TWO_PI / len, wr = Math.cos(ang), wi = Math.sin(ang);
      for (let i = 0; i < n; i += len) {
        let cr = 1, ci = 0;
        for (let j = 0; j < len / 2; j++) {
          const a = i + j, b = a + len / 2, tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
          re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
          const nc = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nc;
        }
      }
    }
  }
  function stftDb(x, N, hop) {
    const win = new Float64Array(N); for (let i = 0; i < N; i++) win[i] = 0.5 - 0.5 * Math.cos((TWO_PI * i) / N);
    const frames = [], re = new Float64Array(N), im = new Float64Array(N);
    for (let s = 0; s < x.length; s += hop) {
      for (let i = 0; i < N; i++) { const v = s + i < x.length ? x[s + i] : 0; re[i] = v * win[i]; im[i] = 0; }
      fft(re, im);
      const p = new Float32Array(N / 2); for (let k = 0; k < N / 2; k++) p[k] = 10 * Math.log10(re[k] * re[k] + im[k] * im[k] + 1e-20);
      frames.push(p);
    }
    return frames;
  }
  /** Log-spectral distance (dB RMS over 30 Hz..16 kHz), averaged over active frames. */
  function lsd(a, b) {
    const N = 2048, hop = 480, A = stftDb(a, N, hop), Bf = stftDb(b, N, hop), k0 = Math.ceil((30 * N) / SR), k1 = Math.floor((16000 * N) / SR);
    let mx = -Infinity, emx = -Infinity; const fe = A.map((fr) => { let e = 0; for (let k = k0; k <= k1; k++) { e += Math.pow(10, fr[k] / 10); if (fr[k] > mx) mx = fr[k]; } return 10 * Math.log10(e + 1e-20); });
    for (const e of fe) emx = Math.max(emx, e);
    const fl = mx - 80; let s = 0, n = 0;
    for (let i = 0; i < A.length; i++) {
      if (fe[i] < emx - 50) continue;
      const fb = Bf[i] || new Float32Array(N / 2).fill(-200); let d = 0;
      for (let k = k0; k <= k1; k++) { const e = Math.max(A[i][k], fl) - Math.max(fb[k], fl); d += e * e; }
      s += Math.sqrt(d / (k1 - k0 + 1)); n++;
    }
    return n ? s / n : 0;
  }
  /**
   * Compare a rebuilt kick with the original (both mono 48 kHz). Returns numbers:
   * env (mean |dB|, 24 bands, ~5 ms, 60 dB range), envLoud (30 dB range), envAttack (0-30 ms), envBody (30 ms-end),
   * lsd (dB), pitchCents (mean |cents| 5..300 ms, tonal frames), pitchCentsMax.
   */
  function compare(orig, rebuilt) {
    const n = orig.length, r = new Float32Array(n); r.set(rebuilt.subarray(0, Math.min(n, rebuilt.length)));
    const eo = bandEnvelopes(orig), er = bandEnvelopes(r, eo.frames);
    const all = envDiff(eo, er), loud = envDiff(eo, er, 0, null, 30), att = envDiff(eo, er, 0, 30), bod = envDiff(eo, er, 30, null);
    const e20 = envDiff(bandEnvelopes(orig, null, 20), bandEnvelopes(r, eo.frames, 20));
    const po = trackPitch(orig), pr = trackPitch(r);
    let cs = 0, cn = 0, cmax = 0, ms = 0, mn = 0;
    for (let k = 0; k < po.t.length; k++) {
      const t = po.t[k]; if (t < 5 || t > 300 || po.w[k] < 0.03) continue;
      let j = 0; while (j < pr.t.length - 1 && pr.t[j + 1] < t) j++;
      if (!pr.t.length || pr.t[0] > t || j >= pr.t.length - 1) continue;
      const x = (t - pr.t[j]) / (pr.t[j + 1] - pr.t[j]), lf = Math.log(pr.f[j]) + (Math.log(pr.f[j + 1]) - Math.log(pr.f[j])) * x;
      const c = Math.abs(Math.log(po.f[k]) - lf) * CENTS; cs += c; cn++; cmax = Math.max(cmax, c);
      if (po.w[k] >= 0.25) { ms += c; mn++; } // round 2: main tonal part only (original within 12 dB of its peak)
    }
    let po_ = 0, pr_ = 0; for (let i = 0; i < n; i++) { po_ = Math.max(po_, Math.abs(orig[i])); pr_ = Math.max(pr_, Math.abs(r[i])); }
    return {
      env: all.mean, env20: e20.mean, envLoud: loud.mean, envAttack: att.mean, envBody: bod.mean, envPerBand: all.perBand.map((v) => +v.toFixed(2)),
      lsd: lsd(orig, r), pitchCents: cn ? cs / cn : null, pitchCentsMax: cn ? cmax : null, pitchMain: mn ? ms / mn : null, peakDiffDb: gainToDb(pr_) - gainToDb(po_),
    };
  }

  /* ------------------------------------------------------------------ analysis: drive tables */
  // For a character + shape: sine-equivalent rms r(u) and peak p(u) of D(u * S(sin)) over one cycle, u on a log grid.
  const U_GRID = (() => { const a = []; for (let i = 0; i <= 160; i++) a.push(0.01 * Math.pow(10, (i / 160) * 3.9)); return a; })();
  const driveTabCache = {};
  function shaperFn(ch) {
    if (ch === 'hard') return (x) => (x > 1 ? 1 : x < -1 ? -1 : x);
    if (ch === 'asym') { const b = 0.45, tb = Math.tanh(b); return (x) => Math.tanh(x + b) - tb; }
    return Math.tanh;
  }
  function driveNorm(ch, g) { if (ch === 'hard') return Math.min(1, g); if (ch === 'asym') return Math.tanh(g + 0.45) - Math.tanh(0.45); return Math.tanh(g); }
  function driveTable(ch, shape) {
    const key = ch + shape;
    if (driveTabCache[key]) return driveTabCache[key];
    const D = ch === 'none' ? (x) => x : shaperFn(ch), shK = shape > 0 ? 0.05 + 10 * Math.pow(shape, 1.5) : 0, shN = shK ? Math.tanh(shK) : 1, M = 512;
    const osc = new Float64Array(M); for (let i = 0; i < M; i++) { const s = Math.sin((TWO_PI * i) / M); osc[i] = shK ? Math.tanh(shK * s) / shN : s; }
    const r = [], pk = [];
    for (const u of U_GRID) {
      let mean = 0; const y = new Float64Array(M);
      for (let i = 0; i < M; i++) { y[i] = D(u * osc[i]); mean += y[i]; }
      mean /= M; let ss = 0, mx = 0;
      for (let i = 0; i < M; i++) { const v = y[i] - mean; ss += v * v; mx = Math.max(mx, Math.abs(v)); }
      r.push(Math.sqrt((ss / M) * 2)); pk.push(mx);
    }
    return (driveTabCache[key] = { r, pk, ch, shape });
  }
  /** u such that r(u) = R (log-interpolated; clamps at the grid ends). */
  function invR(tab, R) {
    const r = tab.r; if (R <= r[0]) return U_GRID[0] * (R / r[0]); if (R >= r[r.length - 1]) return U_GRID[U_GRID.length - 1];
    let lo = 0, hi = r.length - 1; while (hi - lo > 1) { const m = (lo + hi) >> 1; if (r[m] < R) lo = m; else hi = m; }
    const x = Math.log(R / r[lo]) / Math.log(r[hi] / r[lo]); return U_GRID[lo] * Math.pow(U_GRID[hi] / U_GRID[lo], x);
  }
  function tabAt(tab, arr, u) {
    if (u <= U_GRID[0]) return arr[0] * (u / U_GRID[0]);
    const i = clamp(Math.floor((Math.log10(u / 0.01) / 3.9) * 160), 0, 159), x = Math.log(u / U_GRID[i]) / Math.log(U_GRID[i + 1] / U_GRID[i]);
    return arr[i] * Math.pow(arr[i + 1] / arr[i], clamp(x, 0, 1));
  }
  /** d log r / d log u at u (1 = linear, -> 0 when fully saturated). */
  function rSlope(tab, u) { const a = tabAt(tab, tab.r, u / 1.1), b = tabAt(tab, tab.r, u * 1.1); return Math.log(b / a) / Math.log(1.21); }
  /**
   * Closed-form drive estimate: per period, measured rms R and peak P of the original. For each character+shape and a
   * global gain K, u(t) = r^-1(R/K) and the predicted peak is K p(u). The combination that best predicts the peaks wins.
   */
  function estimateDrive(x, G, per, R, from) {
    const n = x.length, P = new Float64Array(G.length);
    let rmax = 0; for (let k = 0; k < G.length; k++) rmax = Math.max(rmax, R[k]);
    const idx = [];
    for (let k = 0; k < G.length; k++) {
      const c = (G[k] / 1000) * SR, h = (per[k] / 1000) * SR * 0.5, a = clamp(Math.round(c - h), 0, n), b = clamp(Math.round(c + h), 0, n);
      let m = 0; for (let i = a; i < b; i++) m = Math.max(m, Math.abs(x[i])); P[k] = m;
      if (G[k] >= from && R[k] > rmax * 0.01 && P[k] > 0) idx.push(k);
    }
    let best = null;
    const combos = [['none', 0]];
    for (const ch of ['soft', 'hard', 'asym']) for (const sh of [0, 0.1, 0.2, 0.35, 0.5]) combos.push([ch, sh]);
    for (const sh of [0.1, 0.2, 0.35, 0.5, 0.7]) combos.push(['none', sh]);
    for (const [ch, sh] of combos) {
      const tab = driveTable(ch, sh);
      for (let i = -400; i <= 400; i += 2) {
        const K = rmax * Math.pow(10, i / 200);
        let e = 0, umax = 0;
        for (const k of idx) {
          const u = invR(tab, R[k] / K); umax = Math.max(umax, u);
          const d = Math.log(P[k] / (K * tabAt(tab, tab.pk, u))); e += d * d;
        }
        if (ch !== 'none' && (umax < 1 || umax > 70)) continue;
        if (ch === 'none' && i !== 0) continue;
        e = e / idx.length + (ch === 'none' ? 0 : 0.0004) + sh * 0.0004;
        if (!best || e < best.e) best = { e, ch, sh, K, umax, tab };
      }
    }
    return best;
  }

  /* ------------------------------------------------------------------ analysis: main */
  /**
   * "Drop a kick": mono 48 kHz Float32 (already onset-trimmed, or opts.trim) -> parameter JSON.
   * opts: { name, trim: false, maxMs: 1500, quick: false }
   */
  function analyseTonal(input, opts) {
    opts = opts || {};
    const t0 = now();
    const x = opts.trim ? prepareKick(input, opts.maxMs) : Float32Array.from(input);
    const n = x.length;
    let pk = 0; for (let i = 0; i < n; i++) pk = Math.max(pk, Math.abs(x[i]));
    if (pk < 1e-5) throw new Error('silent input');
    // length: where the 10 ms envelope falls below -60 dB
    const env = envFollow(x, 10);
    let endI = n - 1; while (endI > 0 && env[endI] < pk * 1e-3) endI--;
    const lengthMs = opts.lengthMs || clamp(Math.round(((Math.min(n, endI + Math.round(0.01 * SR))) / SR) * 1000), 30, 3000);
    const meta = {};
    const p = defaults();
    p.name = opts.name || 'Dropped kick'; p.length = lengthMs;
    p.click.source = 'none'; p.out.limit = true; p.out.ceiling = 0; p.body.phase = 0;

    // 1) pitch
    const tr = trackPitch(x);
    if (tr.t.length < 4) throw new Error('could not find a pitch in this sample');
    // early sweep: raw-signal crossings (no low-pass) are exact phase markers while the body is loud
    const yr = Float64Array.from(x); zeroPhase(biquad('hp', 15, SR, 0.6), yr);
    const envR = envFollow(yr, 4);
    let pkR = 0; for (let i = 0; i < envR.length; i++) pkR = Math.max(pkR, envR[i]);
    let eEnd = Math.min(n - 1, Math.round(0.06 * SR)); while (eEnd > 0 && envR[eEnd] < pkR * 0.1) eEnd--;
    const rawC = hystCross(yr, envR, eEnd, 0.15).map((c) => ({ t: (c.i / SR) * 1000, up: c.up }));
    // keep the raw crossings only while they stay consistent with the band tracker (within 30 %)
    const trackAt = (t) => { let j = 0; while (j < tr.t.length - 1 && tr.t[j + 1] < t) j++; return tr.f[Math.min(j, tr.f.length - 1)]; };
    const early = [];
    for (let k = 0; k + 2 < rawC.length; k++) {
      const per = rawC[k + 2].t - rawC[k].t, f = 1000 / per, tm = rawC[k + 1].t;
      if (tm > 10 && Math.abs(Math.log(f / trackAt(tm))) > 0.26) break;
      early.push({ t: tm, f });
    }
    const tEarly = early.length ? early[early.length - 1].t : 0;
    const crossU = rawC.filter((c) => c.t <= tEarly + 0.5 * (1000 / (early.length ? early[early.length - 1].f : 100)));
    const Td = [], Yd = [], Wd = [];
    for (const e of early) { Td.push(e.t); Yd.push(Math.log(e.f)); Wd.push(1); }
    for (let k = 0; k < tr.t.length; k++) if (tr.t[k] > tEarly) { Td.push(tr.t[k]); Yd.push(Math.log(tr.f[k])); Wd.push(Math.max(0.05, Math.sqrt(tr.w[k]))); }
    const T = Float64Array.from(Td), Y = Float64Array.from(Yd), W = Float64Array.from(Wd);
    const tEnd = Math.min(T[T.length - 1], lengthMs);
    const unwrapCost = (pts) => {
      if (crossU.length < 2) return { cost: 0, phi: 0 };
      const ph = phaseAt(pts, crossU.map((c) => c.t)), r = [];
      const first = crossU[0].up ? 0 : Math.PI;
      for (let k = 0; k < crossU.length; k++) r.push(first + k * Math.PI - ph[k]);
      let m = 0; for (const v of r) m += v; m /= r.length;
      const base = Math.floor(m / TWO_PI) * TWO_PI, cands = [];
      for (const off of [-TWO_PI, 0, TWO_PI]) for (const [lo, hi] of [[0, Math.PI / 2], [Math.PI, 1.5 * Math.PI]]) cands.push(clamp(m - base - off, lo, hi) + base + off);
      let bestPhi = cands[0], bc = Infinity;
      for (const c of cands) { let e = 0; for (const v of r) e += (v - c) * (v - c); if (e < bc) { bc = e; bestPhi = c; } }
      return { cost: bc / (0.25 * 0.25), phi: ((bestPhi % TWO_PI) + TWO_PI) % TWO_PI };
    };
    const pitchCfg = {
      err: (m, y) => (m - y) * CENTS, tol: 10, maxPts: 7, tStart: 0, tEnd, vMin: Math.log(20), vMax: Math.log(5000), vStep: 0.05, rounds: 60,
      extra: (pts) => unwrapCost(pts).cost, errW: 1 / 100, selW: true, firstMin: Y[0] - 0.05,
    };
    let pf = fitBreakpoints(T, Y, W, pitchCfg);
    // stage 2: phase lock over the whole tonal part (unwrapped crossing phase), so the rebuild stays in phase
    const lockC = crossU.slice();
    const wAt = (t) => { let j = 0; while (j < tr.t.length - 1 && tr.t[j + 1] < t) j++; return tr.w[Math.min(j, tr.w.length - 1)] || 0; };
    for (const c of tr.cross) if (c.t <= 450 && c.t > (lockC.length ? lockC[lockC.length - 1].t + 0.2 : 0) && wAt(c.t) >= 0.03) lockC.push(c);
    const lockT = [], lockPh = [], lockW = [];
    if (lockC.length > 4) {
      let ph = lockC[0].up ? 0 : Math.PI; lockT.push(lockC[0].t); lockPh.push(ph); lockW.push(1);
      for (let k = 1; k < lockC.length; k++) {
        const dtm = lockC[k].t - lockC[k - 1].t, f = trackAt((lockC[k].t + lockC[k - 1].t) / 2);
        let m = Math.max(1, Math.round((2 * f * dtm) / 1000));
        const same = lockC[k].up === lockC[k - 1].up;
        if (same && m % 2 === 1) m += (2 * f * dtm) / 1000 > m ? 1 : -1;
        if (!same && m % 2 === 0) m += (2 * f * dtm) / 1000 > m ? 1 : -1;
        if (m < 1) m = same ? 2 : 1;
        if (m > 6) break; // a long gap: stop locking here
        ph += m * Math.PI; lockT.push(lockC[k].t); lockPh.push(ph); lockW.push(Math.sqrt(Math.max(0.03, wAt(lockC[k].t))));
      }
    }
    const lockCost = (pts) => {
      const ph = phaseAt(pts, lockT), r = lockPh.map((v, k) => v - ph[k]);
      let m = 0, sw = 0; for (let k = 0; k < r.length; k++) { m += lockW[k] * r[k]; sw += lockW[k]; } m /= sw;
      const base = Math.floor(m / TWO_PI) * TWO_PI; let bestPhi = m, bc = Infinity;
      for (const off of [-TWO_PI, 0, TWO_PI]) for (const [lo, hi] of [[0, Math.PI / 2], [Math.PI, 1.5 * Math.PI]]) {
        const c = clamp(m - base - off, lo, hi) + base + off; let e = 0;
        for (let k = 0; k < r.length; k++) { const d = r[k] - c; e += lockW[k] * Math.min(d * d, 4); }
        if (e < bc) { bc = e; bestPhi = c; }
      }
      return { cost: bc / (0.2 * 0.2), phi: ((bestPhi % TWO_PI) + TWO_PI) % TWO_PI };
    };
    if (lockT.length > 6 && !opts.noLock) {
      const pf2 = fitBreakpoints(T, Y, W, Object.assign({}, pitchCfg, { init: pf.pts, extra: (pts) => lockCost(pts).cost, rounds: 50, vStep: 0.01 }));
      if (lockCost(pf2.pts).cost < lockCost(pf.pts).cost) pf = pf2;
    }
    meta.lock = { crossings: lockT.length, untilMs: lockT.length ? +lockT[lockT.length - 1].toFixed(1) : 0 };
    p.body.pitch = pf.pts.map((q) => ({ t: +q.t.toFixed(2), f: +Math.exp(q.v).toFixed(2), c: +q.c.toFixed(3) }));
    const sp = lockT.length > 6 && !opts.noLock ? lockCost(pf.pts) : unwrapCost(pf.pts);
    let phDeg = (sp.phi * 180) / Math.PI;
    if (phDeg >= 180) { p.body.invert = true; phDeg -= 180; }
    p.body.phase = +clamp(phDeg, 0, 90).toFixed(1);
    p.body.tune = { mode: 'free', note: clamp(Math.round(hzToMidi(p.body.pitch[p.body.pitch.length - 1].f)), 12, 60), keytrack: true };

    // 2) target envelope (sine-equivalent amplitude over one local period), 1 ms grid
    const G = []; for (let t = 0; t <= lengthMs; t += 1) G.push(t);
    const per = G.map((t) => 1000 / evalAt(p.body.pitch, 'f', true, t));
    const Eo = periodRms(x, G, per);
    let eoMax = 0; for (const v of Eo) eoMax = Math.max(eoMax, v);
    const fitStart = 6; // ms: before this the click/transient dominates (the captured click covers it)
    // dips in a target where the original does not dip are an ill-posed artefact of saturation: fill them
    const fillDips = (tgt) => { for (let k = tgt.length - 2; k >= 0; k--) if (G[k] >= fitStart && Eo[k] * 1.12 >= Eo[k + 1] && tgt[k] < tgt[k + 1]) tgt[k] = tgt[k + 1]; return tgt; };
    const eoRobust = (() => { const v = []; for (let k = 0; k < G.length; k++) if (G[k] >= 5) v.push(Eo[k]); v.sort((a, b) => a - b); return v.length ? v[Math.floor(v.length * 0.97)] : eoMax; })();
    const ampFromTarget = (target) => {
      const tg = [], yg = [], wg = [];
      let mx = 0; for (let k = 0; k < G.length; k++) if (G[k] >= fitStart) mx = Math.max(mx, target[k]);
      const fl = 1e-4, dbT = G.map((t, k) => gainToDb(Math.max(target[k] / mx, fl)));
      const sm = dbT.map((v, k) => { let s = 0, c = 0; for (let j = Math.max(0, k - 2); j <= Math.min(dbT.length - 1, k + 2); j++) { s += dbT[j]; c++; } return k < 12 ? v : s / c; });
      let tEndA = lengthMs;
      for (let k = G.length - 1; k > 0; k--) { if (Eo[k] > eoMax * 1e-3) { tEndA = Math.min(lengthMs, G[k] + 4); break; } }
      for (let k = 0; k < G.length; k++) {
        if (G[k] < fitStart || G[k] > tEndA) continue;
        const lvl = gainToDb(Math.max(Eo[k], 1e-9) / eoMax);
        tg.push(G[k]); yg.push(dbToGain(sm[k])); wg.push(clamp(Math.pow((lvl + 60) / 60, 2), 0.01, 1));
      }
      tg.unshift(0); yg.unshift(yg[0]); wg.unshift(1);
      const r = fitBreakpoints(Float64Array.from(tg), Float64Array.from(yg), Float64Array.from(wg), {
        err: (m, y) => 20 * Math.log10(Math.max(m, fl) / Math.max(y, fl)), tol: 0.6, maxPts: 8, tStart: 0, tEnd: tEndA, endV: 0,
        vMin: 0, vMax: 1, vStep: 0.05, rounds: 30, selW: true, minGap: 2,
      });
      return { pts: r.pts.map((q) => ({ t: +q.t.toFixed(2), g: +clamp(q.v, 0, 1).toFixed(4), c: +q.c.toFixed(3) })), maxMs: mx };
    };
    // 3) drive / shape: closed-form estimate from per-period crest, then amp from u(t)
    const est = estimateDrive(x, G, per, Eo, 8);
    const applyEst = (pp, e) => {
      const g = e.ch === 'none' ? 1 : Math.max(1, e.umax);
      pp.drive = { amount: e.ch === 'none' ? 0 : +clamp(gainToDb(g) / 36, 0, 1).toFixed(3), character: e.ch === 'none' ? 'soft' : e.ch, mix: 1 };
      const gEff = e.ch === 'none' ? 1 : Math.pow(10, (pp.drive.amount * 36) / 20);
      pp.body.shape = e.sh;
      const tgt = G.map((t, k) => invR(e.tab, Math.max(Eo[k], 1e-9) / e.K) / gEff);
      const fit = ampFromTarget(tgt);
      pp.body.amp = fit.pts;
      // amp was normalised by fit.maxMs: u = gEff * a * maxMs  -> compensate in the drive gain where possible
      const outLin = e.K * (e.ch === 'none' ? 1 : driveNorm(e.ch, gEff)) * (e.ch === 'none' ? fit.maxMs : 1);
      pp.out.gain = clamp(gainToDb(outLin), -36, 24);
      return pp;
    };
    applyEst(p, est);
    const tabOf = (pp) => driveTable(pp.drive.amount > 0 ? pp.drive.character : 'none', pp.body.shape);
    const envOf = (pp, os) => periodRms(render(pp, { oversample: os, noLimit: true }).samples, G, per);
    const ampLoop = (pp, iters, os) => {
      const tab = tabOf(pp), gEff = pp.drive.amount > 0 ? Math.pow(10, (pp.drive.amount * 36) / 20) : 1;
      const level = () => {
        const Er = envOf(pp, os); let sw = 0, sd = 0;
        for (let k = 0; k < G.length; k++) { if (G[k] < fitStart || Eo[k] < eoMax * 1e-3) continue; const w = Eo[k] * Eo[k]; sw += w; sd += w * (gainToDb(Eo[k]) - gainToDb(Er[k])); }
        const gDb = sw ? sd / sw : 0; pp.out.gain = clamp(pp.out.gain + gDb, -36, 24); return { Er, gDb };
      };
      for (let it = 0; it < iters; it++) {
        const { Er, gDb } = level();
        const target = G.map((t, k) => {
          const cur = evalAt(pp.body.amp, 'g', false, t);
          if (Eo[k] < eoMax * 1e-4 && Er[k] < eoMax * 1e-4) return cur;
          const sl = clamp(rSlope(tab, Math.max(1e-3, cur * gEff)), 0.25, 1);
          const d = clamp(gainToDb(Eo[k]) - gainToDb(Er[k]) - gDb, -24, 24) / sl;
          return Math.max(cur, 1e-5) * dbToGain(clamp(d, -8, 8));
        });
        pp.body.amp = ampFromTarget(fillDips(target)).pts;
      }
      level();
      return pp;
    };
    ampLoop(p, 3, 2);

    // local search around the estimate, scored by band-envelope error after the click region
    const eoBands = bandEnvelopes(x);
    const scoreFrom = 12;
    const scoreTo = Math.min(eoBands.frames, 600);
    const score = (pp, os) => { const r = render(pp, { oversample: os, noLimit: true, maxMs: scoreTo + 10 }).samples, rr = new Float32Array(x.length); rr.set(r.subarray(0, Math.min(r.length, rr.length))); return envDiff(eoBands, bandEnvelopes(rr, eoBands.frames), scoreFrom, scoreTo).mean; };
    // EQ fit from per-band mean differences over the body (used inside every trial)
    const fitEq = (pp) => {
      const r = render(pp, { oversample: 2, noLimit: true }).samples, er = bandEnvelopes(r, eoBands.frames);
      let mx = -Infinity; for (const bnd of eoBands.db) for (let k = scoreFrom; k < bnd.length; k++) mx = Math.max(mx, bnd[k]);
      const diff = [], w = [];
      for (let j = 0; j < 24; j++) {
        let sw = 0, sd = 0, lv = -Infinity;
        for (let k = scoreFrom; k < eoBands.frames; k++) {
          const a = eoBands.db[j][k]; if (a < mx - 60) continue;
          const ww = Math.pow(10, (a - mx) / 20); sw += ww; sd += ww * (a - Math.max(er.db[j][k], mx - 80)); lv = Math.max(lv, a);
        }
        diff.push(sw ? clamp(sd / sw, -18, 18) : 0); const wl = sw ? Math.pow(10, (lv - mx) / 20) : 0; w.push(wl >= 0.03 ? wl : 0);
      }
      const fs = SR, sections = [];
      const resp = (type, f, g, qq) => BAND_FC.map((fc) => bqMagDb(biquad(type, f, fs, qq || 0.707, g), fc, fs));
      const fitOne = (type, freqs, qs, resid) => {
        let bestS = null, be = Infinity;
        for (const f of freqs) for (const qq of qs) {
          const shape = resp(type, f, 6, qq); let num = 0, den = 0;
          for (let j = 0; j < 24; j++) { num += w[j] * resid[j] * shape[j]; den += w[j] * shape[j] * shape[j]; }
          if (den < 1e-9) continue;
          const g = clamp((6 * num) / (den + 0.15 * 36), -9, 9), sh = resp(type, f, g, qq); let e = 0.15 * g * g;
          for (let j = 0; j < 24; j++) e += w[j] * Math.pow(resid[j] - sh[j], 2);
          if (e < be) { be = e; bestS = { type, f, g, q: qq, sh }; }
        }
        return bestS;
      };
      let resid = diff.slice();
      const lows = [30, 40, 50, 60, 80, 100, 130, 170, 220, 300], highs = [1000, 1500, 2000, 3000, 4000, 6000, 8000, 11000], bells = BAND_FC.filter((f) => f > 40 && f < 11000);
      const order = [['lowshelf', lows, [0.707]], ['highshelf', highs, [0.707]], ['peak', bells, [0.7, 1.4, 2.8]]];
      const chosen = {};
      for (let pass = 0; pass < 2; pass++) {
        for (const [type, fr, qs] of order) {
          if (chosen[type]) for (let j = 0; j < 24; j++) resid[j] += chosen[type].sh[j];
          const s = fitOne(type, fr, qs, resid);
          if (s && Math.abs(s.g) >= 0.5) { chosen[type] = s; for (let j = 0; j < 24; j++) resid[j] -= s.sh[j]; } else chosen[type] = null;
        }
      }
      const add = (cur, s, keyF) => (s ? { f: s.f, g: +clamp(cur.g + s.g, -18, 18).toFixed(2), q: s.q } : cur);
      if (chosen.lowshelf) pp.eq.low = { f: chosen.lowshelf.f, g: +clamp(pp.eq.low.g + chosen.lowshelf.g, -12, 12).toFixed(2) };
      if (chosen.highshelf) pp.eq.high = { f: chosen.highshelf.f, g: +clamp(pp.eq.high.g + chosen.highshelf.g, -12, 12).toFixed(2) };
      if (chosen.peak) pp.eq.bell = { f: Math.round(chosen.peak.f), g: +clamp(pp.eq.bell.g + chosen.peak.g, -12, 12).toFixed(2), q: chosen.peak.q };
      void add; void sections;
      return pp;
    };
    const withEq = (pp) => { pp.eq = deepCopy(defaults().eq); ampLoop(pp, 2, 2); if (!opts.quick) { fitEq(pp); ampLoop(pp, 1, 2); } return pp; };
    let best = { pp: withEq(deepCopy(p)), s: 0 }; best.s = score(best.pp, 2);
    const consider = (pp) => { withEq(pp); const s2 = score(pp, 2); if (s2 < best.s) best = { pp, s: s2 }; };
    // per candidate: invert the candidate's own saturation curve so the amp starts where it should
    const initFor = (pp) => {
      const tab = tabOf(pp), g = pp.drive.amount > 0 ? Math.pow(10, (pp.drive.amount * 36) / 20) : 1;
      // deepest useful saturation: where the output still moves 0.3 dB per dB of input
      let uCap = U_GRID[U_GRID.length - 1]; for (const u of U_GRID) if (rSlope(tab, u) < 0.3) { uCap = u; break; }
      const K = eoRobust / tabAt(tab, tab.r, Math.min(g, uCap));
      pp.body.amp = ampFromTarget(fillDips(G.map((t, k) => Math.min(uCap, invR(tab, Math.max(Eo[k], 1e-9) / K)) / g))).pts;
      pp.out.gain = clamp(gainToDb(K * (pp.drive.amount > 0 ? driveNorm(pp.drive.character, g) : 1)), -36, 24);
      return pp;
    };
    const fromBase = (drive, shape) => { const pp = deepCopy(p); pp.drive = { amount: drive.amount, character: drive.character, mix: 1 }; pp.body.shape = shape; return initFor(pp); };

    if (opts.force) { best = { pp: null, s: Infinity }; consider(fromBase(opts.force.drive, opts.force.shape)); }
    else if (opts.fast) {
      for (const [d, sh] of [[{ amount: 0, character: 'soft' }, 0], [{ amount: 0.4, character: 'soft' }, 0], [{ amount: 0.4, character: 'hard' }, 0], [{ amount: p.drive.amount, character: p.drive.character }, p.body.shape]]) consider(fromBase(d, sh));
    } else if (!opts.quick) {
      const cands = [[{ amount: 0, character: 'soft' }, 0]];
      for (const ch of ['soft', 'hard']) for (const a of [0.2, 0.4, 0.6, 0.8]) cands.push([{ amount: a, character: ch }, 0]);
      for (const a of [0.3, 0.6]) cands.push([{ amount: a, character: 'asym' }, 0]);
      cands.push([{ amount: p.drive.amount, character: p.drive.character }, p.body.shape]);
      for (const [d, sh] of cands) consider(fromBase(d, sh));
      const b0 = best.pp;
      for (const da of [-0.1, 0.1]) if (b0.drive.amount > 0) consider(fromBase({ amount: clamp(b0.drive.amount + da, 0.02, 1), character: b0.drive.character }, b0.body.shape));
      const b1 = best.pp;
      for (const sh of [0.1, 0.25, 0.45]) consider(fromBase(b1.drive, sh));
    }
    const q = best.pp;
    meta.estimate = { ch: est.ch, shape: est.sh, umax: +est.umax.toFixed(2), err: +est.e.toFixed(4) };

    ampLoop(q, 2, 4);

    q.name = p.name;
    q._fit = { pf, meta, searchScore: best.s, t0 };
    return q;
  }

  /* ------------------------------------------------------------------ analysis: noise + rumble (round 2) */
  /** Cycle-to-cycle periodicity (0..1, median over +-15 ms) every 5 ms: low where the signal stops being a tone. */
  function periodicity(x, tr, lengthMs) {
    const fAt = (t) => { let j = 0; while (j < tr.t.length - 1 && tr.t[j + 1] < t) j++; return tr.f[j] || 50; };
    const out = [];
    for (let t = 5; t < lengthMs; t += 5) {
      const T0 = SR / fAt(t), c = Math.round((t / 1000) * SR); let best = -1;
      for (let lag = Math.round(T0 * 0.9); lag <= Math.round(T0 * 1.1); lag += 3) {
        const a = c - lag; if (a < 0 || c + lag > x.length) continue;
        let xy = 0, xx = 0, yy = 0; for (let i = a; i < c; i += 2) { const u = x[i], v = x[i + lag]; xy += u * v; xx += u * u; yy += v * v; }
        best = Math.max(best, xy / Math.sqrt(xx * yy + 1e-30));
      }
      out.push({ t, c: best });
    }
    return out.map((o, k) => { const w = []; for (let j = Math.max(0, k - 3); j <= Math.min(out.length - 1, k + 3); j++) w.push(out[j].c); w.sort((a, b) => a - b); return { t: o.t, c: w[w.length >> 1] }; });
  }
  /** Where the tonal body ends and a noisy tail (rumble) takes over, or null. */
  function tonalEnd(x, tr, lengthMs) {
    const env = envFollow(x, 10); let pk = 0, iPk = 0; for (let i = 0; i < env.length; i++) if (env[i] > pk) { pk = env[i]; iPk = i; }
    const per = periodicity(x, tr, lengthMs), tMin = Math.max(40, (iPk / SR) * 1000 + 20);
    let tot = 0; for (let i = 0; i < x.length; i++) tot += x[i] * x[i];
    for (let k = 0; k + 2 < per.length; k++) {
      const t = per[k].t; if (t < tMin || t > lengthMs - 30) continue;
      if (per[k].c < 0.6 && per[k + 2].c < 0.7) {
        let after = 0; for (let i = Math.round((t / 1000) * SR); i < x.length; i++) after += x[i] * x[i];
        return after > tot * 0.01 ? t : null;
      }
    }
    return null;
  }
  /** Perceived key: exp(mean log f) of the tracked pitch, weighted by level^2, from 30 ms (after the sweep) to the tonal end. */
  function detectNote(tr, teMs) {
    let s = 0, w = 0;
    for (let i = 0; i < tr.t.length; i++) { if (tr.t[i] < 30 || (teMs && tr.t[i] > teMs)) continue; const ww = tr.w[i] * tr.w[i]; s += ww * Math.log(tr.f[i]); w += ww; }
    if (!w) for (let i = 0; i < tr.t.length; i++) { const ww = tr.w[i] * tr.w[i]; s += ww * Math.log(tr.f[i]); w += ww; }
    const hz = w ? Math.exp(s / w) : 50, m = hzToMidi(hz);
    return { hz, midi: clamp(Math.round(m), 12, 60), cents: (m - Math.round(m)) * 100 };
  }
  // Expected band powers of a noise layer (for the fit): layer |H|^2 x analysis-band |H|^4 on a log frequency grid.
  const GRID = (() => { const f = [], w = [], N = 160, f0 = 15, f1 = 23000; for (let i = 0; i < N; i++) { const a = f0 * Math.pow(f1 / f0, i / N), b = f0 * Math.pow(f1 / f0, (i + 1) / N); f.push(Math.sqrt(a * b)); w.push(b - a); } return { f, w }; })();
  let BAND_H4 = null;
  function bandH4() { if (!BAND_H4) BAND_H4 = BAND_FC.map((fc) => { const c = biquad('bp', fc, SR, 2.5); return Float64Array.from(GRID.f, (f) => Math.pow(10, bqMagDb(c, f, SR) / 5)); }); return BAND_H4; }
  function svfMag2(type, fc, q, f) { const r = f / fc, d = (1 - r * r) * (1 - r * r) + (r / q) * (r / q); return type === 'lp' ? 1 / d : type === 'bp' ? ((r / q) * (r / q)) / d : (r * r * r * r) / d; }
  function layerSpec(mag2) {
    const H4 = bandH4(), A = new Float64Array(24), m = new Float64Array(GRID.f.length); let tot = 0;
    for (let i = 0; i < m.length; i++) { m[i] = mag2(GRID.f[i]) * GRID.w[i]; tot += m[i]; }
    for (let j = 0; j < 24; j++) { let s2 = 0; const h = H4[j]; for (let i = 0; i < m.length; i++) s2 += m[i] * h[i]; A[j] = s2; }
    return { A, tot };
  }
  /** Expected 24-band power (1 ms frames, 20 ms box smoothing) of a noise or rumble layer at level 1, before EQ/out gain. */
  function grainPowModel(kind, pr, frames, finalF) {
    const sub = 4, e2 = new Float64Array(frames), specAt = [];
    const env = (tMs) => {
      const d = kind === 'rumble' ? pr.delay : 0, a = pr.attack, j = tMs - d;
      if (j < 0) return 0; if (j < a) return 0.5 - 0.5 * Math.cos((Math.PI * j) / Math.max(a, 1e-6)); if (j < a + pr.hold) return 1; return Math.pow(10, (-3 * (j - a - pr.hold)) / pr.decay);
    };
    for (let k = 0; k < frames; k++) { let s2 = 0; for (let u = 0; u < sub; u++) { const v = env(k + (u + 0.5) / sub); s2 += v * v; } e2[k] = s2 / sub; }
    let spec;
    if (kind === 'rumble') {
      const c = pr.tone * finalF, lo = Math.max(10, c / Math.pow(2, pr.width / 2)), hi = c * Math.pow(2, pr.width / 2);
      spec = layerSpec((f) => svfMag2('hp', lo, 0.707, f) * svfMag2('lp', hi, 0.707, f));
    }
    const cache = new Map(), lr = Math.log(pr.freqEnd / pr.freq);
    let M = 0, E = 0;
    for (let k = 0; k < frames; k++) {
      let sp = spec;
      if (!sp) {
        const fc = pr.freq * Math.exp(lr * (pr.sweep > 0 ? Math.min(1, (k + 0.5) / pr.sweep) : 1)), key = Math.round(Math.log2(fc) * 48);
        sp = cache.get(key); if (!sp) { sp = layerSpec((f) => svfMag2(pr.type, fc, pr.q, f)); cache.set(key, sp); }
      }
      specAt.push(sp); M += e2[k] * sp.tot; E += e2[k];
    }
    M = E > 0 ? M / E : 1;
    const h = 10, cs = new Float64Array(frames + 1); for (let k = 0; k < frames; k++) cs[k + 1] = cs[k] + e2[k];
    const out = []; for (let j = 0; j < 24; j++) out.push(new Float64Array(frames));
    for (let k = 0; k < frames; k++) {
      const a = Math.max(0, k - h), b = Math.min(frames, k + h), es = (cs[b] - cs[a]) / (2 * h), sp = specAt[k];
      for (let j = 0; j < 24; j++) out[j][k] = (0.25 * es * sp.A[j]) / M;
    }
    return out;
  }
  /**
   * Fit the noise and rumble layers to what the tonal rebuild leaves over: 24-band powers (20 ms smoothing) of the
   * original vs body + layer; level solved per trial (layer power scales with level^2), other params by coordinate
   * descent from an init read off the residual (low bands -> rumble, high bands -> noise), then the best seed.
   */
  function fitGrain(x, q, opts) {
    const fast = !!opts.fast, n = x.length, SM = 20, F0 = 8, FS = 4;
    const pad = (s) => { const r = new Float32Array(n); r.set(s.subarray(0, Math.min(n, s.length))); return r; };
    const toPow = (e) => e.db.map((d) => { const o = new Float64Array(d.length); for (let k = 0; k < d.length; k++) o[k] = Math.pow(10, d[k] / 10); return o; });
    const eo = bandEnvelopes(x, null, SM), frames = eo.frames;
    const body = render(q, { oversample: fast ? 2 : 4, noLimit: true, mute: { click: true, noise: true, rumble: true } }).samples;
    const Po = toPow(eo), Pb = toPow(bandEnvelopes(pad(body), frames, SM));
    let mx = -Infinity; for (const b of eo.db) for (let k = 0; k < frames; k++) mx = Math.max(mx, b[k]);
    const fl = mx - 60, fl30 = mx - 30;
    // score = mean of the 60 dB-range and the 30 dB-range ('loud') band-envelope errors, frames >= 8 ms
    const score = (base, U, L2) => {
      let s = 0, c = 0, s3 = 0, c3 = 0;
      for (let j = 0; j < 24; j++) {
        const o = eo.db[j], b = base[j], u = U && U[j];
        for (let k = F0; k < frames; k += FS) {
          const tt = b[k] + (u ? L2 * u[k] : 0), vb0 = 10 * Math.log10(tt + 1e-30), o0 = o[k];
          if (o0 > fl || vb0 > fl) { const va = o0 > fl ? o0 : fl, vb = vb0 > fl ? vb0 : fl; s += va > vb ? va - vb : vb - va; c++; }
          if (o0 > fl30 || vb0 > fl30) { const va = o0 > fl30 ? o0 : fl30, vb = vb0 > fl30 ? vb0 : fl30; s3 += va > vb ? va - vb : vb - va; c3++; }
        }
      }
      return 0.5 * (c ? s / c : 0) + 0.5 * (c3 ? s3 / c3 : 0);
    };
    const solveLevel = (base, U) => {
      let a = -3, b = Math.log10(3); const gr = 0.618;
      let c = b - gr * (b - a), d = a + gr * (b - a), fc = score(base, U, Math.pow(10, 2 * c)), fd = score(base, U, Math.pow(10, 2 * d));
      for (let it = 0; it < 13; it++) {
        if (fc < fd) { b = d; d = c; fd = fc; c = b - gr * (b - a); fc = score(base, U, Math.pow(10, 2 * c)); }
        else { a = c; c = d; fc = fd; d = a + gr * (b - a); fd = score(base, U, Math.pow(10, 2 * d)); }
      }
      const L = Math.pow(10, (a + b) / 2); return { L, s: score(base, U, L * L) };
    };
    const nq = normalize(q), og = dbToGain(q.out.gain), finalF = nq.body.pitch[nq.body.pitch.length - 1].f * pitchRatio(nq);
    const eq2 = BAND_FC.map((fc) => { let d = 0; const e = nq.eq; if (Math.abs(e.low.g) > 0.01) d += bqMagDb(biquad('lowshelf', e.low.f, SR, 0.707, e.low.g), fc, SR); if (Math.abs(e.bell.g) > 0.01) d += bqMagDb(biquad('peak', e.bell.f, SR, e.bell.q, e.bell.g), fc, SR); if (Math.abs(e.high.g) > 0.01) d += bqMagDb(biquad('highshelf', Math.min(e.high.f, SR * 0.45), SR, 0.707, e.high.g), fc, SR); return Math.pow(10, d / 10) * og * og; });
    // fast expected-power model for the search (no noise realisation), real renders only for seed / drive
    const unitPow = (kind, prm) => {
      const pr = normalize({ [kind]: Object.assign({}, prm, { level: 1 }) })[kind];
      const U = grainPowModel(kind, pr, frames, finalF); for (let j = 0; j < 24; j++) { const u = U[j], g = eq2[j]; for (let k = 0; k < frames; k++) u[k] *= g; }
      return U;
    };
    const unitPowReal = (kind, prm) => {
      const pr = normalize({ [kind]: Object.assign({}, prm, { level: 1 }) })[kind];
      const g = kind === 'noise' ? renderNoise(pr, n) : renderRumble(pr, n, finalF); eqRun48(nq.eq, g);
      const f = new Float32Array(n); for (let i = 0; i < n; i++) f[i] = g[i] * og;
      return toPow(bandEnvelopes(f, frames, SM));
    };
    const addPow = (A, U, L2) => A.map((a, j) => { const o = new Float64Array(frames); for (let k = 0; k < frames; k++) o[k] = a[k] + L2 * U[j][k]; return o; });
    const fitLayer = (kind, init, base, specs, rounds) => {
      let cur = Object.assign({}, init), U = unitPow(kind, cur), lv = solveLevel(base, U);
      const steps = specs.map((sp) => sp.step);
      for (let r = 0; r < rounds; r++) {
        let improved = false;
        specs.forEach((sp, i) => {
          for (const dir of [1, -1]) {
            const v0 = cur[sp.key], v = clamp(sp.log ? v0 * Math.pow(2, dir * steps[i]) : v0 + dir * steps[i], sp.min, sp.max);
            if (Math.abs(v - v0) < 1e-9) continue;
            const tr = Object.assign({}, cur, { [sp.key]: v }), Ut = unitPow(kind, tr), lt = solveLevel(base, Ut);
            if (lt.s < lv.s - 1e-3) { cur = tr; U = Ut; lv = lt; improved = true; break; }
          }
        });
        if (!improved) { for (let i = 0; i < steps.length; i++) steps[i] *= 0.5; if (r > 1 && steps.every((s2, i) => s2 < specs[i].step / 5)) break; }
      }
      return { prm: cur, U, L: lv.L, s: lv.s };
    };
    const s0 = score(Pb, null, 0);
    // residual split by band and time
    const R = Po.map((o, j) => { const r = new Float64Array(frames); for (let k = 0; k < frames; k++) r[k] = Math.max(0, o[k] - Pb[j][k]); return r; });
    const lowEdge = Math.max(250, 4 * finalF);
    const sumBands = (sel) => { const s = new Float64Array(frames); for (let j = 0; j < 24; j++) if (sel(BAND_FC[j])) for (let k = 0; k < frames; k++) s[k] += R[j][k]; return s; };
    const envInit = (S) => {
      let kp = F0; for (let k = F0; k < frames; k++) if (S[k] > S[kp]) kp = k;
      const pDb = 10 * Math.log10(S[kp] + 1e-30); let sx = 0, sy = 0, sxx = 0, sxy = 0, m = 0;
      for (let k = kp; k < frames; k++) { const v = 10 * Math.log10(S[k] + 1e-30); if (v < pDb - 40) break; sx += k; sy += v; sxx += k * k; sxy += k * v; m++; }
      const slope = m > 3 ? (m * sxy - sx * sy) / (m * sxx - sx * sx) : -0.5; // dB per ms (power)
      return { peakMs: kp, decay: clamp(60 / Math.max(0.01, -slope), 5, 3000) };
    };
    const centreOf = (sel) => { let s = 0, w = 0; for (let j = 0; j < 24; j++) if (sel(BAND_FC[j])) { let e = 0; for (let k = F0; k < frames; k++) e += R[j][k]; s += e * Math.log(BAND_FC[j]); w += e; } return w ? Math.exp(s / w) : 0; };
    const rounds = fast ? 3 : 8;
    const out = { base: +s0.toFixed(3) };
    // rumble
    let base = Pb, cur = s0, rum = null;
    const lowSel = (f) => f <= lowEdge;
    const eL = envInit(sumBands(lowSel)), cL = centreOf(lowSel);
    if (cL > 0) {
      const init = { tone: clamp(cL / finalF, 0.5, 4), width: 1.3, delay: 0, attack: clamp(eL.peakMs, 0, 1000), hold: 0, decay: clamp(eL.decay, 20, 4000), drive: 0, seed: 7 };
      rum = fitLayer('rumble', init, Pb, [
        { key: 'tone', log: true, step: 0.4, min: 0.5, max: 4 }, { key: 'width', step: 0.5, min: 0.6, max: 4 },
        { key: 'delay', step: 20, min: 0, max: 1000 }, { key: 'attack', step: 30, min: 0, max: 1000 }, { key: 'hold', step: 40, min: 0, max: 2000 },
        { key: 'decay', log: true, step: 0.5, min: 20, max: 4000 }, { key: 'drive', step: 0.25, min: 0, max: 1 }], rounds);
      if (rum.s < cur - 0.1) { base = addPow(Pb, rum.U, rum.L * rum.L); cur = rum.s; } else rum = null;
    }
    // noise
    let noi = null;
    const hiSel = (f) => f > Math.max(400, 5 * finalF);
    const eH = envInit(sumBands(hiSel)), cH = centreOf(hiSel);
    if (cH > 0) {
      let bestN = null;
      for (const type of fast ? ['bp'] : ['bp', 'lp', 'hp']) {
        const init = { type, freq: clamp(type === 'lp' ? cH * 2 : type === 'hp' ? cH / 2 : cH, 20, 20000), freqEnd: 0, sweep: 30, q: 0.8, attack: clamp(eH.peakMs, 0, 200), hold: 0, decay: clamp(eH.decay, 1, 3000), seed: 1 };
        init.freqEnd = init.freq;
        const r = fitLayer('noise', init, base, [
          { key: 'freq', log: true, step: 1, min: 20, max: 20000 }, { key: 'freqEnd', log: true, step: 1, min: 20, max: 20000 },
          { key: 'sweep', step: 40, min: 0, max: 2000 }, { key: 'q', log: true, step: 0.7, min: 0.3, max: 12 },
          { key: 'attack', step: 5, min: 0, max: 200 }, { key: 'hold', step: 30, min: 0, max: 2000 }, { key: 'decay', log: true, step: 0.6, min: 1, max: 3000 }], fast ? 2 : rounds);
        if (!bestN || r.s < bestN.s) bestN = r;
      }
      if (bestN.s < cur - 0.1) { noi = bestN; cur = noi.s; } else noi = null;
    }
    // re-level the rumble with the noise in place, then pick seeds
    const pickSeed = (kind, layer, other) => {
      const b0 = other ? addPow(Pb, other.U, other.L * other.L) : Pb;
      let best = null;
      const drives = kind === 'rumble' ? [layer.prm.drive, 0.25, 0.5, 0.75] : [null];
      for (const dv of drives) { // rumble drive: the model has no harmonics, so judge it on real renders
        const pr = Object.assign({}, layer.prm, dv == null ? {} : { drive: dv }), U = unitPowReal(kind, pr), lv = solveLevel(b0, U);
        if (!best || lv.s < best.s - 0.01) best = { seed: pr.seed, drive: dv, U, ...lv };
      }
      if (best.drive != null) layer.prm.drive = best.drive;
      for (let sd = 1; sd <= (fast ? 4 : 12); sd++) {
        if (sd === best.seed) continue;
        const pr = Object.assign({}, layer.prm, { seed: sd }), U = unitPowReal(kind, pr), lv = solveLevel(b0, U);
        if (lv.s < best.s) best = { seed: sd, U, ...lv };
      }
      layer.prm.seed = best.seed; layer.U = best.U; layer.L = best.L; layer.s = best.s;
    };
    if (rum) pickSeed('rumble', rum, noi);
    if (noi) pickSeed('noise', noi, rum);
    let fin = Pb; if (rum) fin = addPow(fin, rum.U, rum.L * rum.L); if (noi) fin = addPow(fin, noi.U, noi.L * noi.L);
    const r3 = (v) => +v.toFixed(3);
    q.rumble = rum ? { level: r3(rum.L), tone: r3(rum.prm.tone), width: r3(rum.prm.width), delay: +rum.prm.delay.toFixed(1), attack: +rum.prm.attack.toFixed(1), hold: +rum.prm.hold.toFixed(1), decay: Math.round(rum.prm.decay), drive: r3(rum.prm.drive), seed: rum.prm.seed } : deepCopy(defaults().rumble);
    q.noise = noi ? { level: r3(noi.L), type: noi.prm.type, freq: Math.round(noi.prm.freq), freqEnd: Math.round(noi.prm.freqEnd), sweep: +noi.prm.sweep.toFixed(1), q: r3(noi.prm.q), attack: +noi.prm.attack.toFixed(2), hold: +noi.prm.hold.toFixed(1), decay: +noi.prm.decay.toFixed(1), seed: noi.prm.seed } : deepCopy(defaults().noise);
    out.score = score(fin, null, 0); out.rumble = !!rum; out.noise = !!noi;
    return out;
  }

  /** Headline-style numbers of a rebuild without its captured click, frames >= 8 ms: env20 (60 dB) and loud (5 ms, 30 dB). */
  function quickMetrics(x, q, ref) {
    const r = render(q, { oversample: 2, noLimit: true, mute: { click: true } }).samples, rr = new Float32Array(x.length); rr.set(r.subarray(0, Math.min(r.length, rr.length)));
    const env20 = envDiff(ref.e20, bandEnvelopes(rr, ref.e20.frames, 20), 8, null, 60).mean, loud = envDiff(ref.e5, bandEnvelopes(rr, ref.e5.frames, 5), 8, null, 30).mean;
    return { env20, loud, lsd: lsd(x, rr), sum: env20 + loud };
  }
  // a change is kept only if env20 + loud improves and neither loud nor LSD gets worse
  const better = (a, b) => a.sum < b.sum - 0.02 && a.loud <= b.loud + 0.03 && a.lsd <= b.lsd + 0.05;
  /** Band-envelope score of a full rebuild (no captured click) vs x: mean of the 60 dB and 30 dB range errors, 20 ms, from 8 ms. */
  function scoreRebuild(x, eo, q, os) {
    const r = render(q, { oversample: os || 2, noLimit: true, mute: { click: true } }).samples, rr = new Float32Array(x.length); rr.set(r.subarray(0, Math.min(r.length, rr.length)));
    const er = bandEnvelopes(rr, eo.frames, 20);
    return 0.5 * envDiff(eo, er, 8, null, 60).mean + 0.5 * envDiff(eo, er, 8, null, 30).mean;
  }
  /** Low shelf + high shelf + bell (greedy, 2 passes) fitted to a per-band dB difference with weights. */
  function fitEqSections(diff, w) {
    const resp = (type, f, g, qq) => BAND_FC.map((fc) => bqMagDb(biquad(type, f, SR, qq || 0.707, g), fc, SR));
    const fitOne = (type, freqs, qs, resid) => {
      let bestS = null, be = Infinity;
      for (const f of freqs) for (const qq of qs) {
        const shape = resp(type, f, 6, qq); let nu = 0, de = 0;
        for (let j = 0; j < 24; j++) { nu += w[j] * resid[j] * shape[j]; de += w[j] * shape[j] * shape[j]; }
        if (de < 1e-9) continue;
        const g = clamp((6 * nu) / (de + 0.05 * 36), -12, 12), sh = resp(type, f, g, qq); let e = 0.05 * g * g;
        for (let j = 0; j < 24; j++) e += w[j] * Math.pow(resid[j] - sh[j], 2);
        if (e < be) { be = e; bestS = { f, g, q: qq, sh }; }
      }
      return bestS;
    };
    const resid = diff.slice(), chosen = {};
    const order = [['lowshelf', [30, 40, 50, 60, 70, 80, 100, 130, 170, 220, 300], [0.707]], ['highshelf', [250, 400, 600, 1000, 1500, 2000, 3000, 4000, 6000, 8000, 11000], [0.707]], ['peak', BAND_FC.filter((f) => f > 40 && f < 11000), [0.7, 1.4, 2.8]]];
    for (let pass = 0; pass < 2; pass++) for (const [type, fr, qs] of order) {
      if (chosen[type]) for (let j = 0; j < 24; j++) resid[j] += chosen[type].sh[j];
      const s2 = fitOne(type, fr, qs, resid);
      if (s2 && Math.abs(s2.g) >= 0.3) { chosen[type] = s2; for (let j = 0; j < 24; j++) resid[j] -= s2.sh[j]; } else chosen[type] = null;
    }
    const e = deepCopy(defaults().eq);
    if (chosen.lowshelf) e.low = { f: chosen.lowshelf.f, g: +chosen.lowshelf.g.toFixed(2) };
    if (chosen.highshelf) e.high = { f: chosen.highshelf.f, g: +chosen.highshelf.g.toFixed(2) };
    if (chosen.peak) e.bell = { f: Math.round(chosen.peak.f), g: +chosen.peak.g.toFixed(2), q: chosen.peak.q };
    let sw = 0, sr = 0; for (let j = 0; j < 24; j++) { sw += w[j]; sr += w[j] * resid[j]; }
    return { eq: e, gain: sw ? sr / sw : 0 };
  }
  /** Joint EQ refit once noise/rumble are in: EQ from a flat-EQ render vs the original (loud cells), kept only if better. */
  function refitEq(x, q) {
    const eo = bandEnvelopes(x, null, 20), flat = deepCopy(q); flat.eq = deepCopy(defaults().eq);
    const r = render(flat, { oversample: 2, noLimit: true, mute: { click: true } }).samples, rr = new Float32Array(x.length); rr.set(r.subarray(0, Math.min(r.length, rr.length)));
    const er = bandEnvelopes(rr, eo.frames, 20);
    let mx = -Infinity; for (const b of eo.db) for (let k = 8; k < eo.frames; k++) mx = Math.max(mx, b[k]);
    const diff = [], w = [];
    for (let j = 0; j < 24; j++) {
      let sw = 0, sd = 0;
      for (let k = 8; k < eo.frames; k++) { const a = eo.db[j][k]; if (a < mx - 30) continue; const ww = Math.pow(10, (a - mx) / 20); sw += ww; sd += ww * (a - Math.max(er.db[j][k], mx - 60)); }
      diff.push(sw ? clamp(sd / sw, -18, 18) : 0); w.push(sw);
    }
    const fit = fitEqSections(diff, w), q2 = deepCopy(q); q2.eq = fit.eq; q2.out.gain = clamp(q.out.gain + fit.gain, -36, 24);
    const ref = { e20: eo, e5: bandEnvelopes(x, null, 5) }, m1 = quickMetrics(x, q, ref), m2 = quickMetrics(x, q2, ref);
    return better(m2, m1) ? { q: q2, before: m1.sum, after: m2.sum } : { q, before: m1.sum, after: m1.sum };
  }

  /**
   * "Drop a kick": mono 48 kHz Float32 (already onset-trimmed, or opts.trim) -> parameter JSON.
   * Round 2: the tonal fit (analyseTonal) runs on the whole kick and, when the kick turns into a noisy tail, also on the
   * kick gated at that tonal end; noise + rumble are fitted to what is left for each, the better total wins.
   * opts: { name, trim: false, maxMs: 1500, fast: false, noGrain: false }
   */
  function analyse(input, opts) {
    opts = opts || {};
    const t0 = now();
    const x = opts.trim ? prepareKick(input, opts.maxMs) : Float32Array.from(input);
    const n = x.length;
    let pk = 0; for (let i = 0; i < n; i++) pk = Math.max(pk, Math.abs(x[i]));
    if (pk < 1e-5) throw new Error('silent input');
    const env = envFollow(x, 10);
    let endI = n - 1; while (endI > 0 && env[endI] < pk * 1e-3) endI--;
    const lengthMs = clamp(Math.round(((Math.min(n, endI + Math.round(0.01 * SR))) / SR) * 1000), 30, 3000);
    const tr0 = trackPitch(x);
    const te = opts.noGrain ? null : opts.te !== undefined ? opts.te : tonalEnd(x, tr0, lengthMs);
    const cands = [null]; if (te && !opts.fast) cands.push(te); // fast (browser drop): skip the gated hypothesis, about half the time
    let best = null;
    for (const c of cands) {
      let xt = x;
      if (c) { // gate the tail: raised-cosine fade over 30 ms after the tonal end
        xt = Float32Array.from(x); const a = Math.round((c / 1000) * SR), fn = Math.round(0.03 * SR);
        for (let i = a; i < n; i++) xt[i] *= i - a < fn ? 0.5 + 0.5 * Math.cos((Math.PI * (i - a)) / fn) : 0;
      }
      const q = analyseTonal(xt, Object.assign({}, opts, { trim: false, lengthMs, skipClick: true }));
      const g = opts.noGrain ? { score: 0 } : fitGrain(x, q, opts);
      if (opts.debug) console.log("cand", c, JSON.stringify(g), Math.round(now() - t0) + " ms");
      if (!best || g.score < best.g.score - (c ? 0.03 : 0)) best = { q, g, te: c };
    }
    let q = best.q; const fit = q._fit; delete q._fit;
    if (!opts.noGrain && (q.noise.level > 0 || q.rumble.level > 0)) {
      // keep a layer only where it helps the headline numbers (env20 and loud) and loud does not get worse
      const ref = { e20: bandEnvelopes(x, null, 20), e5: bandEnvelopes(x, null, 5) };
      const variants = [];
      for (const [nOn, rOn] of [[1, 1], [1, 0], [0, 1], [0, 0]]) {
        if ((nOn && !(q.noise.level > 0)) || (rOn && !(q.rumble.level > 0))) continue;
        const v = deepCopy(q); if (!nOn) v.noise = deepCopy(defaults().noise); if (!rOn) v.rumble = deepCopy(defaults().rumble);
        variants.push({ v, m: quickMetrics(x, v, ref), nOn, rOn });
      }
      let pick = variants[variants.length - 1];
      for (const c of variants.slice().reverse()) if (c !== pick && better(c.m, pick.m)) pick = c;
      best.g.kept = { noise: !!pick.nOn, rumble: !!pick.rOn, env20: +pick.m.env20.toFixed(2), loud: +pick.m.loud.toFixed(2), lsd: +pick.m.lsd.toFixed(2) };
      if (opts.debug) console.log('variants', variants.map((c) => `${c.nOn}${c.rOn}: ${c.m.env20.toFixed(2)}/${c.m.loud.toFixed(2)}/${c.m.lsd.toFixed(2)}`).join('  '));
      q = pick.v;
    }
    // joint EQ refit only when a layer is in (otherwise the tonal fit's EQ already is the joint one)
    const rq = opts.noGrain || !(q.noise.level > 0 || q.rumble.level > 0) ? null : refitEq(x, q);
    if (rq) { q = rq.q; best.g.eqRefit = [+rq.before.toFixed(3), +rq.after.toFixed(3)]; }

    // captured click: residual (original minus body + noise + rumble) over the first 5..30 ms
    const body = render(q, { oversample: 4, noLimit: true, mute: { click: true } }).samples;
    const maxC = Math.min(n, Math.round(0.03 * SR)), res = new Float64Array(maxC);
    for (let i = 0; i < maxC; i++) res[i] = x[i] - body[i];
    const sm = Math.round(0.001 * SR);
    let nc = maxC;
    for (let i = Math.round(0.005 * SR); i + 2 * sm < maxC; i += sm >> 2) {
      let er = 0, eo = 0; for (let k = i; k < i + 2 * sm; k++) { er += res[k] * res[k]; eo += x[k] * x[k]; }
      if (er < eo * dbToGain(-26) * dbToGain(-26)) { nc = i + 2 * sm; break; }
    }
    const fadeN = Math.max(Math.round(0.002 * SR), Math.round(nc * 0.3)), og = dbToGain(q.out.gain), cap = new Float32Array(nc);
    for (let i = 0; i < nc; i++) { let w = 1; if (i >= nc - fadeN) w = 0.5 + 0.5 * Math.cos((Math.PI * (i - (nc - fadeN))) / fadeN); cap[i] = (res[i] * w) / og; }
    q.click = { source: 'captured', level: 1, offset: 0, hp: 20, synth: deepCopy(defaults().click.synth), captured: { sr: SR, ms: +((nc / SR) * 1000).toFixed(2), b64: f32ToB64(cap) } };
    q.drive.amount = +q.drive.amount.toFixed(3); q.body.shape = +q.body.shape.toFixed(3); q.out.gain = +q.out.gain.toFixed(2);
    // key: perceived pitch of the tonal part (not the last breakpoint, which can sit in a noisy tail)
    const nt = detectNote(tr0, te);
    q.body.tune.note = nt.midi; q.body.tune.root = nt.midi;
    q.meta = {
      analysed: true, ms: Math.round(now() - t0), pitchFitCents: { mean: +fit.pf.meanErr.toFixed(1), max: +fit.pf.maxErr.toFixed(1) },
      note: noteName(nt.midi), noteHz: +nt.hz.toFixed(2), noteCents: +nt.cents.toFixed(0), tonalEndMs: te, bodyGatedAt: best.te,
      grain: best.g, clickMs: q.click.captured.ms, estimate: fit.meta.estimate, lock: fit.meta.lock, searchScore: +fit.searchScore.toFixed(2),
    };
    return q;
  }

  /* ------------------------------------------------------------------ presets */
  const PRESETS = [
    {
      name: 'Deep 808', length: 1400,
      body: { shape: 0.05, phase: 90, pitch: [{ t: 0, f: 190, c: -0.7 }, { t: 22, f: 66, c: -0.4 }, { t: 160, f: 47.5, c: 0 }, { t: 900, f: 46.25, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 120, g: 0.92, c: -0.25 }, { t: 1000, g: 0.28, c: -0.35 }, { t: 1400, g: 0, c: 0 }], tune: { mode: 'note', note: 30, keytrack: true } },
      click: { source: 'synth', level: 0.22, hp: 400, synth: { noise: 0.25, blip: 0.6, decay: 3.5, tone: 3000, pitch: 900 } },
      sub: { level: 0.25, decay: 1100 }, drive: { amount: 0.22, character: 'soft', mix: 0.6 },
      eq: { low: { f: 60, g: 1.5 }, high: { f: 6000, g: -3 }, bell: { f: 250, g: -2, q: 1 } }, out: { gain: -3, limit: true, ceiling: -0.3 },
    },
    {
      name: 'Techno thump', length: 520,
      body: { shape: 0.12, phase: 90, pitch: [{ t: 0, f: 420, c: -0.6 }, { t: 9, f: 150, c: -0.4 }, { t: 45, f: 62, c: -0.3 }, { t: 400, f: 51.91, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 70, g: 0.86, c: -0.2 }, { t: 360, g: 0.18, c: -0.3 }, { t: 520, g: 0, c: 0 }], tune: { mode: 'note', note: 32, keytrack: true } },
      click: { source: 'synth', level: 0.38, hp: 700, synth: { noise: 0.55, blip: 0.35, decay: 6, tone: 4200, pitch: 1700 } },
      sub: { level: 0, decay: 400 }, drive: { amount: 0.38, character: 'soft', mix: 1 },
      eq: { low: { f: 70, g: 2 }, high: { f: 7000, g: -2 }, bell: { f: 320, g: -3.5, q: 1.2 } }, out: { gain: -2, limit: true, ceiling: -0.3 },
    },
    {
      name: 'Punchy', length: 300,
      body: { shape: 0.08, phase: 90, pitch: [{ t: 0, f: 650, c: -0.7 }, { t: 5, f: 210, c: -0.4 }, { t: 28, f: 82, c: -0.3 }, { t: 220, f: 58.27, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 35, g: 0.9, c: -0.15 }, { t: 220, g: 0.12, c: -0.2 }, { t: 300, g: 0, c: 0 }], tune: { mode: 'note', note: 34, keytrack: true } },
      click: { source: 'synth', level: 0.45, hp: 900, synth: { noise: 0.35, blip: 0.7, decay: 4, tone: 5000, pitch: 1500 } },
      sub: { level: 0, decay: 300 }, drive: { amount: 0.25, character: 'soft', mix: 1 },
      eq: { low: { f: 90, g: 1 }, high: { f: 5000, g: 1.5 }, bell: { f: 450, g: -3, q: 1.5 } }, out: { gain: -1.8, limit: true, ceiling: -0.3 },
    },
    {
      name: 'Hard clip', length: 560,
      body: { shape: 0, phase: 90, pitch: [{ t: 0, f: 520, c: -0.7 }, { t: 10, f: 125, c: -0.4 }, { t: 65, f: 56, c: -0.2 }, { t: 480, f: 49, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 380, g: 0.55, c: -0.1 }, { t: 560, g: 0, c: -0.3 }], tune: { mode: 'note', note: 31, keytrack: true } },
      click: { source: 'synth', level: 0.3, hp: 1200, synth: { noise: 0.6, blip: 0.2, decay: 5, tone: 6000, pitch: 2000 } },
      sub: { level: 0.12, decay: 450 }, drive: { amount: 0.62, character: 'hard', mix: 1 },
      eq: { low: { f: 60, g: 2 }, high: { f: 7000, g: -6 }, bell: { f: 1800, g: -3, q: 1 } }, out: { gain: -3, limit: true, ceiling: -0.3 },
    },
    {
      name: 'Sub boom', length: 2000,
      body: { shape: 0, phase: 0, pitch: [{ t: 0, f: 130, c: -0.5 }, { t: 45, f: 46, c: -0.3 }, { t: 1500, f: 41.2, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 900, g: 0.62, c: -0.1 }, { t: 2000, g: 0, c: -0.4 }], tune: { mode: 'note', note: 28, keytrack: true } },
      click: { source: 'synth', level: 0.15, hp: 300, synth: { noise: 0.1, blip: 0.8, decay: 5, tone: 2000, pitch: 600 } },
      sub: { level: 0.35, decay: 1800 }, drive: { amount: 0.12, character: 'soft', mix: 0.5 },
      eq: { low: { f: 50, g: 2 }, high: { f: 4000, g: -6 }, bell: { f: 200, g: -2, q: 0.8 } }, out: { gain: -3.8, limit: true, ceiling: -0.3 },
    },
    {
      name: 'Tight click', length: 200,
      body: { shape: 0.15, phase: 90, pitch: [{ t: 0, f: 1100, c: -0.8 }, { t: 3, f: 280, c: -0.5 }, { t: 16, f: 95, c: -0.3 }, { t: 140, f: 69.3, c: 0 }],
        amp: [{ t: 0, g: 1, c: 0 }, { t: 25, g: 0.75, c: -0.2 }, { t: 200, g: 0, c: -0.3 }], tune: { mode: 'note', note: 37, keytrack: true } },
      click: { source: 'synth', level: 0.75, hp: 1500, synth: { noise: 0.8, blip: 0.5, decay: 2.5, tone: 6500, pitch: 2400 } },
      sub: { level: 0, decay: 200 }, drive: { amount: 0.3, character: 'asym', mix: 0.8 },
      eq: { low: { f: 100, g: -1 }, high: { f: 5000, g: 3 }, bell: { f: 600, g: -4, q: 1.4 } }, out: { gain: -5.5, limit: true, ceiling: -0.3 },
    },
  ].map((pr) => normalize(pr));

  /* ------------------------------------------------------------------ export */
  const B = {
    SR, SCHEMA, COLOURS, PRESETS, BAND_FC, renderNoise, renderRumble, WAVES, WAVE_GAIN, waveBL, decimate,
    defaults, normalize, render, renderLayers, limit,
    pitchAt, ampAt, samplePitch, sampleAmp, curveY, pitchRatio, rootMidi,
    colourForHz, colourForHzRGB, hueForHz,
    midiToHz, hzToMidi, noteName, parseNote, dbToGain, gainToDb,
    parseWav, encodeWav, toMono, resample, wavToMono48, findOnset, prepareKick,
    trackPitch, analyse, compare, bandEnvelopes, lsd,
    bytesToB64, b64ToBytes, f32ToB64, b64ToF32, pcm16ToB64, b64ToPcm16,
  };

  /* ------------------------------------------------------------------ browser layer (only attached when window exists) */
  B._attachBrowser = function (win) {
    let ctx = null, current = null, octave = 0, origCache = new Map();
    const audio = () => {
      if (!ctx) { try { ctx = new (win.AudioContext || win.webkitAudioContext)({ sampleRate: SR }); } catch (e) { ctx = new (win.AudioContext || win.webkitAudioContext)(); } }
      if (ctx.state === 'suspended') ctx.resume();
      return ctx;
    };
    const playSamples = (samples, sr) => {
      const c = audio(); stop();
      const buf = c.createBuffer(1, samples.length, sr || SR); buf.copyToChannel(samples instanceof Float32Array ? samples : Float32Array.from(samples), 0);
      const src = c.createBufferSource(); src.buffer = buf; src.connect(c.destination); src.start();
      current = src; return src;
    };
    function stop() { if (current) { try { current.stop(); } catch (e) { /* already stopped */ } current = null; } }
    const kicks = () => (win.BADOOM_KICKS || []);
    function originalSamples(i) {
      const k = kicks()[i]; if (!k) return null;
      if (!origCache.has(i)) origCache.set(i, b64ToPcm16(k.pcm16));
      return origCache.get(i);
    }
    B.audio = audio;
    B.stop = stop;
    B.playSamples = playSamples;
    /** Render + play. Returns the render result ({samples, freq, amp, ms, ...}) so the UI can draw it. */
    B.play = function (params, midiNote, opts) { const r = render(params, Object.assign({ midi: midiNote }, opts || {})); playSamples(r.samples, SR); B.lastRender = r; return r; };
    B.originalSamples = originalSamples;
    B.playOriginal = function (i) { const s = typeof i === 'number' ? originalSamples(i) : i; if (s) playSamples(s, SR); return s; };
    B.ab = 'B';
    /** A/B: which = 'A' (original) | 'B' (rebuilt) | undefined (toggle). kick = index into BADOOM_KICKS or Float32Array. */
    B.playAB = function (which, kick, params, midiNote) {
      B.ab = which || (B.ab === 'A' ? 'B' : 'A');
      if (B.ab === 'A') B.playOriginal(kick); else B.play(params, midiNote);
      return B.ab;
    };
    B.exportWav = function (params, filename, midiNote, bits) {
      const r = render(params, { midi: midiNote }), bytes = encodeWav(r.samples, SR, bits || 24);
      const url = URL.createObjectURL(new Blob([bytes], { type: 'audio/wav' })), a = win.document.createElement('a');
      a.href = url; a.download = filename || ((params && params.name) || 'badoom-kick').replace(/[^\w\- ]+/g, '') + '.wav';
      win.document.body.appendChild(a); a.click(); setTimeout(() => { URL.revokeObjectURL(url); a.remove(); }, 1000);
      return bytes;
    };
    B.KEYS = ['a', 'w', 's', 'e', 'd', 'f', 't', 'g', 'y', 'h', 'u', 'j', 'k'];
    B.baseNote = 24; // key A = C1 at octave 0
    B.octave = () => octave;
    /** Chromatic keyboard. opts: { getParams() -> params, onNote(midi, render), onOctave(oct) }. Returns unbind(). */
    B.bindKeyboard = function (opts) {
      const h = (ev) => {
        const tg = ev.target, tag = tg && tg.tagName;
        if (ev.metaKey || ev.ctrlKey || ev.altKey || ev.repeat) return;
        if (tag === 'INPUT' && !/range|checkbox|radio|button/.test(tg.type) || tag === 'TEXTAREA' || tag === 'SELECT' || (tg && tg.isContentEditable)) return;
        const k = ev.key.toLowerCase();
        if (k === 'z' || k === 'x') { octave = clamp(octave + (k === 'z' ? -1 : 1), -1, 3); if (opts.onOctave) opts.onOctave(octave); ev.preventDefault(); return; }
        const idx = B.KEYS.indexOf(k); if (idx < 0) return;
        const midi = B.baseNote + octave * 12 + idx, r = B.play(opts.getParams(), midi);
        if (opts.onNote) opts.onNote(midi, r);
        ev.preventDefault();
      };
      win.addEventListener('keydown', h);
      return () => win.removeEventListener('keydown', h);
    };
    /** Decode a File/ArrayBuffer -> mono 48 kHz Float32 (own WAV parser; decodeAudioData fallback for other formats). */
    B.decodeFile = async function (fileOrBuf) {
      const ab = fileOrBuf instanceof ArrayBuffer ? fileOrBuf : await fileOrBuf.arrayBuffer();
      try { return wavToMono48(new Uint8Array(ab)); } catch (e) {
        const c = audio(), buf = await c.decodeAudioData(ab.slice(0));
        const ch = []; for (let i = 0; i < buf.numberOfChannels; i++) ch.push(buf.getChannelData(i));
        return resample(toMono(ch), buf.sampleRate, SR);
      }
    };
    /** File -> { name, samples (onset-trimmed mono 48k, max 1.5 s), params (analysed) }. Takes ~0.5-2 s on the main thread. */
    B.analyseFile = async function (file) {
      const raw = await B.decodeFile(file), samples = prepareKick(raw, 1500), name = (file.name || 'Dropped kick').replace(/\.[^.]+$/, '');
      await new Promise((r) => setTimeout(r, 0));
      return { name, samples, params: analyse(samples, Object.assign({ name, fast: true }, B.analyseOptions || {})) };
    };
    /** Make an element a drop zone. onKick({name, samples, params}), onStart(file), onError(err). Returns unbind(). */
    B.dropHandler = function (el, onKick, onStart, onError) {
      const over = (e) => { e.preventDefault(); el.classList.add('drop-over'); };
      const leave = () => el.classList.remove('drop-over');
      const drop = async (e) => {
        e.preventDefault(); leave();
        const f = e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files[0]; if (!f) return;
        try { if (onStart) onStart(f); onKick(await B.analyseFile(f)); } catch (err) { if (onError) onError(err); else console.error(err); }
      };
      el.addEventListener('dragover', over); el.addEventListener('dragleave', leave); el.addEventListener('drop', drop);
      return () => { el.removeEventListener('dragover', over); el.removeEventListener('dragleave', leave); el.removeEventListener('drop', drop); };
    };
  };

  return B;
});
