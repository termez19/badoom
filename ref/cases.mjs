// The golden case list (PLAN section 5 + owner updates U2/U3). Pure descriptors, nothing is rendered here.
// kind: kick | dirt | sound | take | master. tier: K (kick, sound, take without dirt) | D (dirt, anything with dirt).
// Ids: k_* kick, d_* dirt, s_* sound, t_* take, m_* master.
import { createRequire } from 'node:module';
const T = createRequire(import.meta.url)('./js/takes.js');

const clone = (o) => JSON.parse(JSON.stringify(o));
const merge = (dst, src) => {
  for (const k of Object.keys(src)) {
    const v = src[k];
    if (v && typeof v === 'object' && !Array.isArray(v) && dst[k] && typeof dst[k] === 'object' && !Array.isArray(dst[k])) merge(dst[k], v);
    else dst[k] = clone(v);
  }
  return dst;
};
/** A SoundSpec: the factory 808 with a patch on top (deep merge; arrays are replaced). */
export const spec = (patch) => merge(clone(T.FACTORY), patch || {});

// A second shape (a kick, not an 808) for the length and sound cases. The loudest dot is not the first one (A = 25 ms).
export const KICK_SHAPE = {
  pitch: [{ t: 0, f: 180, c: -0.6 }, { t: 40, f: 62, c: -0.4 }, { t: 700, f: 48, c: 0 }],
  amp: [{ t: 0, g: 0.8, c: 0 }, { t: 25, g: 1, c: 0 }, { t: 200, g: 0.7, c: -0.3 }, { t: 500, g: 0.3, c: -0.3 }, { t: 900, g: 0, c: 0 }],
};
const kickSpec = (patch) => spec(Object.assign({ pitch: KICK_SHAPE.pitch, amp: KICK_SHAPE.amp, length: 900 }, patch || {}));

const cases = [];
const add = (c) => { cases.push(c); };

/* ------------------------------------------------------------------ kick (B.render) */
const k = (id, params, opts) => add({ id, kind: 'kick', tier: 'K', params, opts: Object.assign({ midi: null, oversample: 4, noLimit: false, mute: {} }, opts || {}) });
const K808 = (patch) => clone(T.fromSpec(spec(patch)).K);   // the page 808 as engine params (sub follows the body, no push)

k('k_def_os4', {});
k('k_def_os2', {}, { oversample: 2 });
k('k_def_midi45', {}, { midi: 45 });
k('k_808_os4', K808());
k('k_808_os2', K808(), { oversample: 2 });
for (const w of ['triangle', 'saw', 'square']) k('k_808_' + w, K808({ wave: w, sub: { on: false } }));
for (const [o, n] of [[0, '0'], [-1, 'm1'], [-2, 'm2']]) k('k_808_sub_o' + n, K808({ sub: { on: true, db: -3, octave: o } }));
k('k_saw_sub_own', K808({ wave: 'saw', sub: { on: true, db: -4, octave: 0 } }));
k('k_sub_free_decay', { sub: { level: 0.6, decay: 250, octave: 0, follow: false, amp: 'decay' } });
k('k_sub_free_body', { sub: { level: 0.6, decay: 250, octave: -1, follow: false, amp: 'body' } });
k('k_shape1', { body: { shape: 1 } });
k('k_phase45_inv_fade', { body: { phase: 45, invert: true, fadeIn: 2 } });
k('k_saw_phase0', { body: { wave: 'saw', phase: 0 } });
k('k_tune_note', { body: { tune: { mode: 'note', note: 36 } } });
k('k_tune_note_midi40', { body: { tune: { mode: 'note', note: 36, keytrack: true } } }, { midi: 40 });
k('k_tune_root40_midi52', { body: { tune: { mode: 'free', root: 40 } } }, { midi: 52 });
k('k_click_full', { click: { source: 'synth', level: 0.8, offset: 3, hp: 300, synth: { noise: 0.8, blip: 0.3, decay: 12, tone: 6000, pitch: 2000 } } });
k('k_click_none', { click: { source: 'none' } });
k('k_drive_soft_050', { drive: { amount: 0.5, character: 'soft', mix: 1 } });
k('k_drive_hard_100_mix60', { drive: { amount: 1, character: 'hard', mix: 0.6 } });
k('k_drive_asym_070', { drive: { amount: 0.7, character: 'asym', mix: 1 } });
k('k_eq_all', { eq: { low: { f: 70, g: 5 }, bell: { f: 350, g: -4, q: 1.5 }, high: { f: 7000, g: 3 } } });
k('k_noise_lp', { noise: { level: 1, type: 'lp', freq: 2000, freqEnd: 6000, sweep: 80, q: 1, attack: 1, hold: 5, decay: 60, seed: 3 } });
k('k_noise_bp', { noise: { level: 1, type: 'bp', freq: 5000, freqEnd: 1500, sweep: 120, q: 1.5, attack: 0.5, hold: 0, decay: 80, seed: 11 } });
k('k_noise_hp', { noise: { level: 1.2, type: 'hp', freq: 3000, freqEnd: 9000, sweep: 40, q: 0.8, attack: 2, hold: 10, decay: 40, seed: 5 } });
k('k_rumble_drive', { rumble: { level: 1, tone: 1.4, width: 1.3, delay: 40, attack: 60, hold: 0, decay: 500, drive: 0.5, seed: 7 } });
k('k_rumble_midi40', { rumble: { level: 1, tone: 1.4, width: 1.3, delay: 40, attack: 60, hold: 0, decay: 500, drive: 0, seed: 7 } }, { midi: 40 });
k('k_nolimit_gain6', { out: { gain: 6, limit: false } });
k('k_hot_limit', { out: { gain: 12, ceiling: -1, limit: true } });
k('k_len30', { length: 30 });
k('k_len3000', { length: 3000 });
k('k_dots8', {
  length: 600,
  body: {
    pitch: [{ t: 0, f: 400, c: -0.7 }, { t: 15, f: 220, c: 0.3 }, { t: 40, f: 120, c: -0.5 }, { t: 90, f: 80, c: 0.2 }, { t: 160, f: 66, c: -0.2 }, { t: 260, f: 58, c: 0.1 }, { t: 400, f: 52, c: -0.1 }, { t: 600, f: 50, c: 0 }],
    amp: [{ t: 0, g: 1, c: 0.2 }, { t: 20, g: 0.9, c: -0.3 }, { t: 60, g: 0.8, c: -0.4 }, { t: 120, g: 0.7, c: 0.2 }, { t: 200, g: 0.55, c: -0.3 }, { t: 320, g: 0.4, c: 0.1 }, { t: 450, g: 0.2, c: -0.4 }, { t: 600, g: 0, c: 0 }],
  },
});
const MUTE_PATCH = { sub: { level: 0.5, follow: true, amp: 'body', octave: -1 }, noise: { level: 0.6 }, rumble: { level: 0.6 } };
k('k_mute_body_only', MUTE_PATCH, { noLimit: true, mute: { sub: true } });
k('k_mute_sub_only', MUTE_PATCH, { noLimit: true, mute: { body: true, click: true, noise: true, rumble: true } });
// Step 3 (PLAN 3.5, 3.6): the captured click with synthetic float32 samples (base64 of little-endian Float32, as kick.js f32ToB64).
// tick: a decaying 2.2 kHz tone plus a seeded noise burst; sr 48000 (no resample) or 44100 (kick.js resample, 32 zero crossings).
const lcg = (seed) => { let st = seed >>> 0; return () => { st = (Math.imul(st, 1664525) + 1013904223) >>> 0; return st / 4294967296 - 0.5; }; };
const tick = (sr, sec, f, seed) => {
  const n = Math.round(sr * sec), buf = Buffer.alloc(n * 4), rnd = lcg(seed);
  for (let i = 0; i < n; i++) {
    const t = i / sr, env = Math.exp(-t / 0.012), tail = Math.exp(-t / 0.08);
    buf.writeFloatLE(0.6 * Math.sin(2 * Math.PI * f * t) * env + 0.5 * rnd() * env * env + 0.15 * Math.sin(2 * Math.PI * 180 * t) * tail, i * 4);
  }
  return buf.toString('base64');
};
export const SAMPLES = {
  s48: { name: 'tick48', sr: 48000, b64: tick(48000, 0.1, 2200, 3) },
  s44: { name: 'tick44', sr: 44100, b64: tick(44100, 0.2, 3100, 5) },
  long48: { name: 'long48', sr: 48000, b64: tick(48000, 0.25, 1700, 9) },
};
const capOf = (sm) => ({ sr: sm.sr, b64: sm.b64 });
k('k_captured_48k', { click: { source: 'captured', level: 0.8, offset: 0, hp: 20, captured: capOf(SAMPLES.s48) } });
k('k_captured_44k_hp200_off3', { click: { source: 'captured', level: 1.2, offset: 3, hp: 200, captured: capOf(SAMPLES.s44) } });
k('k_captured_longer_than_kick', { length: 120, click: { source: 'captured', level: 1, offset: 5, hp: 20, captured: capOf(SAMPLES.long48) } });

/* ------------------------------------------------------------------ dirt (Dirt.processEx on the page path) */
// src: which clean body is the input: 'sound808' (cleanParts of the factory 808 at q 4), 'saw808' (the same with a saw
// body), 'loop' (the loop slice of the held 808 take). set = raw settings (amount, character, fine controls).
const d = (id, src, set, extra) => add(Object.assign({ id, kind: 'dirt', tier: 'D', src, set }, extra || {}));
const AMT = [[0.15, '015'], [0.5, '050'], [1, '100']];
for (const ch of ['ember', 'fist', 'torn', 'snarl', 'disrespect', 'damn']) for (const [a, n] of AMT) d('d_' + ch + '_' + n, 'sound808', { amount: a, character: ch });
d('d_torn_tone_m1', 'sound808', { amount: 0.7, character: 'torn', tone: -1 });
d('d_torn_tone_p1', 'sound808', { amount: 0.7, character: 'torn', tone: 1 });
d('d_damn_breakup1_bias1', 'sound808', { amount: 0.8, character: 'damn', breakup: 1, bias: 1 });
d('d_snarl_sub0', 'sound808', { amount: 0.8, character: 'snarl', sub: 0 });
d('d_fist_saw', 'saw808', { amount: 1, character: 'fist' });
d('d_loop_torn_060', 'loop', { amount: 0.6, character: 'torn' });
d('d_amount0', 'sound808', { amount: 0, character: 'torn' });

/* ------------------------------------------------------------------ sound (page rerender path, q 4, U3 chain) */
const dirtOf = (s) => s.dirt.amount > 0;
const s = (id, sp, extra) => add(Object.assign({ id, kind: 'sound', tier: dirtOf(sp) ? 'D' : 'K', spec: sp, q: 4 }, extra || {}));
s('s_808', spec());
s('s_saw_sub_m1', spec({ wave: 'saw', sub: { on: true, db: -6, octave: -1 } }));
s('s_dirt_torn_060', spec({ dirt: { amount: 0.6, character: 'torn', fine: null } }));
s('s_dirt_ember_100_fine', spec({ dirt: { amount: 1, character: 'ember', fine: { tone: 0.4, bite: 0.6, bias: 0.1, breakup: 0.2, sub: 0.5 } } }));
s('s_trim_500', spec({ length: 500 }));
// U2: length L on the factory 808 (drawn end 1200) and on the kick shape (drawn end 900)
for (const L of [320, 600, 1500]) s('s_len_808_' + L, spec({ length: L }));
for (const L of [320, 600, 1500]) s('s_len_kick_' + L, kickSpec({ length: L }));
// U3: the sub on, dirt on: output minus main must be the sub
s('s_u3_torn_060', spec({ sub: { on: true, db: -3, octave: -1 }, dirt: { amount: 0.6, character: 'torn', fine: null } }));
s('s_u3_fist_100', spec({ sub: { on: true, db: -6, octave: 0 }, dirt: { amount: 1, character: 'fist', fine: null } }));

/* ------------------------------------------------------------------ take (page note()) */
const t = (id, sp, semi) => add({ id, kind: 'take', tier: dirtOf(sp) ? 'D' : 'K', spec: sp, semi });
t('t_808_semi_0', spec(), 0);
t('t_808_semi_m12', spec(), -12);
t('t_808_semi_p7', spec(), 7);
t('t_808_semi_p24', spec(), 24);
t('t_808_sub_m1_semi_5', spec({ sub: { on: true, db: -6, octave: -1 } }), 5);
t('t_square_semi_m5', spec({ wave: 'square' }), -5);
t('t_dirt_torn_060_semi_0', spec({ dirt: { amount: 0.6, character: 'torn', fine: null } }), 0);
t('t_dirt_torn_060_semi_p12', spec({ dirt: { amount: 0.6, character: 'torn', fine: null } }), 12);
t('t_trim300_semi_0', spec({ length: 300 }), 0);
t('t_dirt_damn_100_sub_m2_semi_3', spec({ sub: { on: true, db: -6, octave: -2 }, dirt: { amount: 1, character: 'damn', fine: null } }), 3);
t('t_len_808_320_semi_0', spec({ length: 320 }), 0);   // U2
t('t_len_kick_320_semi_7', kickSpec({ length: 320 }), 7);   // U2

/* ------------------------------------------------------------------ soundM / takeM (step 2: the chain 'master' of takes.js)
 * Every sound / take case above at master defaults (ids sm_* / tm_* from s_* / t_*), plus master settings cases. c4: true =
 * master defaults with a quiet sub (-3..-6 dB) or none: make-golden compares the chain with mixPartsV1 there (PLAN C4).
 * Hot sub: spec sub.db is capped at 0 dB (sub level <= 1, sample peak about 0.949), under the default ceiling; so the hot sub
 * is sub 0 dB with the ceiling at -3 dB (0.999 * 0.708 < 0.949 -> subGain < 1). Never c4. */
const MDEF = () => T.Master.defaults();
const withMaster = (sp, ms) => Object.assign(clone(sp), { master: merge(MDEF(), ms || {}) });
for (const c of cases.filter((x) => x.kind === 'sound' || x.kind === 'take')) {
  const id = (c.kind === 'sound' ? 'sm_' : 'tm_') + c.id.slice(2);
  add(Object.assign(clone(c), { id, kind: c.kind + 'M', spec: withMaster(c.spec), c4: true }));
}
const TORN = { amount: 0.6, character: 'torn', fine: null };
const HOT = { sub: { on: true, db: 0, octave: 0 } }, HOT_MS = { out: { ceiling: -3 } };
const MCASES = [   // [name, spec patch, master settings, take only]
  ['wide060_torn', { dirt: TORN }, { wide: { amount: 0.6 } }],
  ['hp030_res050', {}, { filter: { amount: 0.3, res: 0.5 } }],
  ['clip_push060', {}, { out: { push: 0.6, mode: 'clip' } }],
  ['both_push080', { dirt: TORN }, { out: { push: 0.8, mode: 'both' } }],
  ['monocheck_wide', { sub: { on: true, db: -3, octave: -1 } }, { wide: { amount: 0.7, monoCheck: true }, out: { push: 0.5, mode: 'both' } }],
  ['rel500_loop', { dirt: TORN }, { out: { push: 0.6, mode: 'limit', release: 500 } }, true],
  ['hotsub', HOT, HOT_MS],
  ['hotsub_loop', Object.assign({ dirt: TORN }, HOT), Object.assign({ wide: { amount: 0.5 } }, HOT_MS, { out: { ceiling: -3, push: 0.4 } }), true],
];
for (const [name, patch, ms, takeOnly] of MCASES) {
  const sp = withMaster(spec(patch), ms), tier = dirtOf(sp) ? 'D' : 'K';
  if (!takeOnly) add({ id: 'sm_m_' + name, kind: 'soundM', tier, spec: sp, q: 4, c4: false });
  add({ id: 'tm_m_' + name, kind: 'takeM', tier, spec: sp, semi: 0, c4: false });
}

/* ------------------------------------------------------------------ step 3: the hold mark on an amp dot (PLAN 3.3, 3.5)
 * A dot flagged "hold": true is the hold point of the takes (th = its time after applyLength, clamped to 1..min(len, 2400), no
 * 25 % floor). Added after the copy loop as takeM with c4: false (the copy loop sets c4: true and the C4 check is hard). */
const marked = (amp, i, extra) => { const a = clone(amp); a[i].hold = true; return Object.assign({ amp: a }, extra || {}); };
const FA = T.FACTORY.amp;   // dots: t 0, 200, 820, 1200
const holdCase = (name, sp, semi) => add({ id: 'tm_hold_' + name, kind: 'takeM', tier: dirtOf(sp) ? 'D' : 'K', spec: withMaster(sp), semi, c4: false });
holdCase('200_semi_0', spec(marked(FA, 1)), 0);   // th must equal today's 200 (the same take as tm_808_semi_0)
holdCase('820_semi_0', spec(marked(FA, 2)), 0);
holdCase('trim500_semi_0', spec(marked(FA, 2, { length: 500 })), 0);   // the mark moves with U2 (820 -> 341.7)
holdCase('torn060_semi_3', spec(marked(FA, 2, { dirt: TORN })), 3);
holdCase('far_semi_0', spec(marked([{ t: 0, g: 1, c: 0 }, { t: 2800, g: 0.8, c: -0.2 }, { t: 3000, g: 0, c: 0 }], 1, { length: 3000 })), 0);   // th = 2400
holdCase('s0_semi_0', spec(marked([{ t: 0, g: 1, c: 0 }, { t: 200, g: 0, c: -0.2 }, { t: 820, g: 0.32, c: -0.3 }, { t: 1200, g: 0, c: 0 }], 1)), 0);   // S = 0

/* ------------------------------------------------------------------ step 3: the layer (PLAN 3.1, 3.6, 3.5)
 * The layer goes into the main before dirt (takes.js applyLayer), the sub is untouched (U3). Full layer objects, so the spec
 * text read by C++ carries every key. Noise in the takes: the held-take rule of W4-C (below). c4: false. */
const LAYER_OFF = () => ({
  noise: { level: 0, type: 'bp', freq: 3000, freqEnd: 3000, sweep: 30, q: 0.8, attack: 0.5, hold: 0, decay: 40 },
  hit: { source: 'off', level: 0.4, offset: 0, hp: 20, click: { noise: 0.5, blip: 0.5, decay: 6, tone: 4000, pitch: 1500 }, sample: null },
});
const layerOf = (patch) => merge(LAYER_OFF(), patch);
const NOISE_A = { level: 1, type: 'bp', freq: 4000, freqEnd: 1500, sweep: 60, q: 1.2, attack: 1, hold: 10, decay: 80 };
const CLICK_A = { source: 'click', level: 0.7, offset: 2, hp: 150, click: { noise: 0.6, blip: 0.7, decay: 10, tone: 5000, pitch: 1800 } };
const SAMPLE_44 = { source: 'sample', level: 1.1, offset: 1, hp: 20, sample: clone(SAMPLES.s44) };
const layerCase = (kind, name, sp, semi) => {
  const full = withMaster(sp), tier = dirtOf(full) ? 'D' : 'K';
  if (kind === 'soundM') add({ id: 'sm_layer_' + name, kind, tier, spec: full, q: 4, c4: false });
  else add({ id: 'tm_layer_' + name, kind, tier, spec: full, semi, c4: false });
};
layerCase('soundM', 'noise_torn', spec({ dirt: TORN, layer: layerOf({ noise: NOISE_A }) }));
layerCase('soundM', 'click', spec({ sub: { on: true, db: -3, octave: -1 }, layer: layerOf({ hit: CLICK_A }) }));
layerCase('soundM', 'sample44k', spec({ sub: { on: true, db: -6, octave: 0 }, layer: layerOf({ hit: SAMPLE_44 }) }));
layerCase('takeM', 'click_torn_semi_5', spec({ dirt: TORN, layer: layerOf({ hit: CLICK_A }) }), 5);
layerCase('takeM', 'sample44k_semi_m7', spec({ sub: { on: true, db: -6, octave: -1 }, layer: layerOf({ hit: SAMPLE_44 }) }), -7);
// W4-C: noise in the held takes (h rendered as long as o and cut back, PLAN 3.6). A long noise (hold 1500) on the marked dot 1
// (th 200, h ~0.3 s, o 1.2 s); the second one with the sub an octave down and the torn dirt (the dirt branch reads the cut freq).
const NOISE_LONG = { level: 0.8, type: 'lp', freq: 2500, freqEnd: 900, sweep: 300, q: 0.9, attack: 2, hold: 1500, decay: 400 };
layerCase('takeM', 'noise_hold1500_semi_0', spec(marked(FA, 1, { layer: layerOf({ noise: NOISE_LONG }) })), 0);
layerCase('takeM', 'noise_sub_m1_semi_2', spec(marked(FA, 1, { sub: { on: true, db: -3, octave: -1 }, dirt: TORN,
  layer: layerOf({ noise: Object.assign({}, NOISE_A, { hold: 600, decay: 300 }) }) })), 2);

/* ------------------------------------------------------------------ master (master.js, the output section)
 * fn: filter | side | up2 | down2 | clip | truePeak | process. tier MS: filter, side, up2, down2 (float64 maths); M: the rest.
 * src (the input, made in make-golden): name[@n][*gain]. Names: k808 (808 1200 ms main), kick (320 ms kick main), noise (LCG seed 7),
 * tone55 / tone331 / tone3311 (55.3 / 331.7 / 3311.1 Hz), silence, tiny (+-1e-30), hard (hard start at peak phase), tpsine (fs/4, 45 deg),
 * one (one sample). sub: the clean sub of the same source (k808sub, kicksub), same syntax. */
const m = (id, fn, src, extra) => add(Object.assign({ id, kind: 'master', tier: ['filter', 'side', 'up2', 'down2'].includes(fn) ? 'MS' : 'M', fn, src, settings: {}, args: {} }, extra || {}));
// FILTER (settings.filter): LP/HP, 12/24, resonance, keepSub, the first-touch blend
const flt = (id, src, f) => m(id, 'filter', src, { settings: { filter: f } });
flt('m_filter_lp12_808', 'k808', { amount: -0.5, slope: 12 });
flt('m_filter_lp24_808', 'k808', { amount: -0.5, slope: 24 });
flt('m_filter_hp12_808', 'k808', { amount: 0.5, slope: 12 });
flt('m_filter_hp24_808', 'k808', { amount: 0.5, slope: 24 });
flt('m_filter_lp24_res09_noise', 'noise', { amount: -0.6, slope: 24, res: 0.9 });
flt('m_filter_hp12_res09_kick', 'kick', { amount: 0.4, slope: 12, res: 0.9 });
flt('m_filter_hp12_keepsub_808', 'k808', { amount: 0.8, slope: 12, keepSub: true });
flt('m_filter_hp24_keepsub_kick', 'kick', { amount: 0.6, slope: 24, res: 0.3, keepSub: true });
flt('m_filter_pos0002_808', 'k808', { amount: 0.002, slope: 12 });
flt('m_filter_neg0002_808', 'k808', { amount: -0.002, slope: 24 });
flt('m_filter_lp24_tone331', 'tone331', { amount: -0.7, slope: 24, res: 0.5 });
flt('m_filter_hp12_hard', 'hard', { amount: 0.3, slope: 12 });
flt('m_filter_lp12_res09_tiny', 'tiny', { amount: -0.3, slope: 12, res: 0.9 });
// SIDE: args { amount, xover, fade }
const sd = (id, src, amount, xover, fade) => m(id, 'side', src, { args: { amount, xover, fade } });
for (const xo of [300, 1500, 8000]) for (const a of [0.25, 1]) sd('m_side_k808_x' + xo + '_a' + String(a).replace('.', ''), 'k808', a, xo, true);
sd('m_side_kick_x300_a1_nofade', 'kick', 1, 300, false);
sd('m_side_kick_x1500_a025_nofade', 'kick', 0.25, 1500, false);
sd('m_side_noise_x8000_a1', 'noise', 1, 8000, true);
sd('m_side_hard_x300_a1', 'hard', 1, 300, true);
sd('m_side_hard_x1500_a1_nofade', 'hard', 1, 1500, false);
// up2 / down2 (args.hb: HB1 | HB2); down2 takes the same signals as a 96 kHz input (even length)
for (const [nm, src] of [['noise', 'noise@9600'], ['tone3311', 'tone3311@9600'], ['hard', 'hard@9600']]) {
  m('m_up2_hb1_' + nm, 'up2', src, { args: { hb: 'HB1' } });
  m('m_down2_hb1_' + nm, 'down2', src, { args: { hb: 'HB1' } });
}
m('m_up2_hb2_noise', 'up2', 'noise@9600', { args: { hb: 'HB2' } });
m('m_down2_hb2_noise', 'down2', 'noise@9600', { args: { hb: 'HB2' } });
// CLIP: args { k, thr } thr = number or 'wave' (a per-sample threshold file); k is the curve k as passed to _clip (0.9 x knee)
for (const k of [0, 0.35]) {
  const kn = String(k).replace('.', '');
  m('m_clip_k808_k' + kn + '_thr050', 'clip', 'k808', { args: { k, thr: 0.5 } });
  m('m_clip_k808_k' + kn + '_thrwave', 'clip', 'k808', { args: { k, thr: 'wave' } });
}
m('m_clip_noise_k035_thr015', 'clip', 'noise*4', { args: { k: 0.35, thr: 0.15 } });
m('m_clip_hard_k0_thrwave', 'clip', 'hard', { args: { k: 0, thr: 'wave' } });
// true peak (add: the second buffer added before the peak)
m('m_tp_sine_fs4', 'truePeak', 'tpsine*1');
m('m_tp_hard', 'truePeak', 'hard');
m('m_tp_k808_add_sub', 'truePeak', 'k808', { sub: 'k808sub' });
// PROCESS (processEx with parts and float64): args { loop }, sub = clean sub source
const pr = (id, src, settings, extra) => m(id, 'process', src, Object.assign({ settings }, extra || {}));
const OUT = (o) => ({ out: o });
pr('m_proc_def_808_bypass', 'k808', {});
pr('m_proc_def_kick_sub_bypass', 'kick*0.3', {}, { sub: 'kicksub*0.3' });
pr('m_proc_def_hot_808', 'k808*2', {});
pr('m_proc_def_hot_kick_sub', 'kick*2', {}, { sub: 'kicksub' });
pr('m_proc_limit06_808_sub', 'k808', OUT({ push: 0.6, mode: 'limit' }), { sub: 'k808sub' });
pr('m_proc_clip06_808_sub', 'k808', OUT({ push: 0.6, mode: 'clip' }), { sub: 'k808sub' });
pr('m_proc_clip06_808_nosub', 'k808', OUT({ push: 0.6, mode: 'clip' }));
pr('m_proc_both08_808_sub', 'k808', OUT({ push: 0.8, mode: 'both' }), { sub: 'k808sub' });
pr('m_proc_both08_kick_nosub', 'kick', OUT({ push: 0.8, mode: 'both', knee: 0 }));
const ALL = { filter: { amount: 0.2, slope: 12, res: 0.4 }, wide: { amount: 0.7 }, out: { push: 0.8, mode: 'both' } };
pr('m_proc_allon_808_sub', 'k808', ALL, { sub: 'k808sub' });
pr('m_proc_allon_808_nosub', 'k808', ALL);
pr('m_proc_allon_kick_sub', 'kick', ALL, { sub: 'kicksub' });
pr('m_proc_sub_x3_cap', 'k808', OUT({ push: 0.4, mode: 'limit' }), { sub: 'k808sub*3' });
pr('m_proc_monocheck_wide', 'kick', { wide: { amount: 0.7, monoCheck: true }, out: { push: 0.5, mode: 'both' } }, { sub: 'kicksub' });
pr('m_proc_monocheck_nowide', 'kick', { wide: { amount: 0, monoCheck: true }, out: { push: 0.5, mode: 'clip' } }, { sub: 'kicksub' });
pr('m_proc_ceiling_m6', 'k808', OUT({ push: 0.6, mode: 'limit', ceiling: -6 }), { sub: 'k808sub' });
pr('m_proc_loop_rel60', 'kick', { wide: { amount: 0.5 }, out: { push: 0.6, mode: 'both', release: 60 } }, { sub: 'kicksub', args: { loop: true } });
pr('m_proc_loop_rel500', 'kick', OUT({ push: 0.6, mode: 'limit', release: 500 }), { sub: 'kicksub', args: { loop: true } });
pr('m_proc_wide1_x300_noise', 'noise@24000*8', { wide: { amount: 1, xover: 300 }, filter: { amount: -0.2, slope: 24 }, out: { push: 0.5, mode: 'both' } });
pr('m_proc_n1', 'one', OUT({ push: 1, mode: 'both' }));
pr('m_proc_n1_wide_filter', 'one', { filter: { amount: 0.5 }, wide: { amount: 1 } }, { sub: 'one*0.1' });
pr('m_proc_silence', 'silence', { wide: { amount: 1 }, out: { push: 1, mode: 'both' } });
pr('m_proc_tiny', 'tiny', { filter: { amount: -0.5 }, out: { push: 1, mode: 'clip' } });

export default cases;
