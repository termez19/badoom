# ref/js: JS reference of the Badoom engine

Reference for the C++ golden tests. Run with node (CommonJS), nothing to install.

- `kick.js`, `dirt.js`: copied verbatim from the engine of the page project (badoom-simple, engine/kick.js and
  engine/dirt.js), copied on 2026-12-06. Verbatim, do not edit. The data files with third-party kicks
  (kicks-data*.js) are NOT copied and must never be added here.
- `takes.js`: the sound path of the page synth-dirt.html (curves, dirt, sub, hold point, loop, release curve),
  with the page globals turned into an explicit state object `st`. It follows the page snapshot
  ref-page/synth-dirt.snapshot.html (kept next to the task files, not in this repo) with sha256 0639afb9526fdf204c039ae6158547e8e1106c55f49ab82de95590fadb3c0236
  (the live page may move on later; the `// synth-dirt.html:NNN` comments are line numbers of that snapshot).
  Owner updates of 2026-12-06 are implemented on top of it: U2 `applyLength` (trim keeps the tail) and U3 (the sub
  goes straight to the output: main -> dirt -> sub-aware limiter -> + clean sub, no +2 dB push). That is the step 1 chain (kept as the
  reference for the C4 check of the generator). Step 2 adds the chain `master` (option `{ chain: 'master' }`): main -> dirt ->
  `master.js` (filter, wide, clip/limit, sub added after the ceiling), loops through `processLoop`; the C++ sound code
  follows only this chain.
  Step 3 adds, in our own words (kick.js stays verbatim): the hold mark (`"hold": true` on one amp dot is the hold point, no 25 % floor),
  the layer mapping (`applyLayer`: the spec layer on the kick.js noise, synth click and captured-sample click before the drive) and the
  long-h rule for the noise layer (`renderHMain`: with noise on and o longer than h, the h main is rendered as long as o and cut back,
  so the noise grain keeps its level).
- `master.js`: the output section (FILTER, WIDE, CLIP/LIMIT, sub straight to the out), copied on 2026-12-06 from the
  page project snapshot ref-page/master.js (kept next to the task files, not in this repo; the snapshot has sha256
  09a1e7513e1cb13178eb6813a1191f0b4a4468c40b7af02e7c60655cd336d805). It is NOT verbatim any more: the true-peak
  edge fix (two lines, `if (i >= 32 && i < n - 33)` at :277 and :327, README D25) was made here, so the sha256 of the
  file in this repo is 222383fddc41b6b673c6c236db03b7c10fcd9d3436aa1a90d55b60d17b89297f. The page's own copy still
  needs the same two lines. Standalone (no kick.js/dirt.js). The golden cases of kind `master` call its internals
  `_filter`, `_side`, `_up2`, `_down2`, `_clip`, `truePeak` and `processEx`. Other edits only together with
  `src/core/master/` (the C++ port must match it).

The cases are in `../cases.mjs`, the generator is `../make-golden.mjs`.

Master golden files are raw little-endian float64 (`.f64`, the other kinds use `.f32`). Synthetic inputs: white noise = LCG
`s = (s * 1664525 + 1013904223) >>> 0; rnd = s / 2^32`, seed 7, `0.2 * (rnd - 0.5)`; tones are `0.5 * sin(2 pi f i / 48000)`.
