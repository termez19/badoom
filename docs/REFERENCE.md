# Badoom reference

The details behind the [README](../README.md): the command-line renderer, the signal chain, every host parameter and the editor.

## Command line: badoom-cli

A renderer for listening and for tests (not part of the plugin). It writes 24-bit WAV: mono, or 2 channels when
the master has a right channel (wide amount above 0 and no mono check).

    badoom-cli spec > my.json                                  # the factory 808 sound as JSON
    badoom-cli sound my.json -o picture.wav                    # the sound as drawn (the page's play button)
    badoom-cli kick src/cli/examples/kick-default.json -o k.wav
    badoom-cli play my.json --note 33 --hold 500 -o a1.wav     # the plugin voice: note 33 held for 500 ms
    badoom-cli play my.json --seq src/cli/examples/seq-legato.json --sr 48000 --tail 1000 -o seq.wav
    badoom-cli sound my.json --sample hit.wav -o picture.wav   # a WAV as the hit sample of the layer (also for play)
    badoom-cli --version

Other flags: `--midi N` (kick), `--os 1|2|4` (oversampling), `--sr`, `--tail ms`. Exit codes: 0 ok, 1 the output
could not be written, 2 bad arguments, 3 bad input file. `seq.json` is `[{"t":ms,"on":33},{"t":ms,"off":33}]`.
Examples are in `src/cli/examples/`.


## Signal chain

The sound of a note is rendered by a background thread (48 kHz), then played by the voice. Step 2 puts the page's
master section between the kick (with dirt) and the output; the sub does not go through the filter, wide or the
limiter as a signal, it only takes part in the ceiling.

    per take (worker thread, 48 kHz):
      main = kick (sub muted) + layer (noise, click or sample) -> dirt -> end fade 5 ms         sub = kick (sub only)
         \_____________ master(main, sub) ______________/
           FILTER -> WIDE -> push -> CLIP -> LIMIT (true peak, sub-aware, stereo-linked) -> + sub * subGain -> L, R
      o = cut to the length        h = master of the held part        loop = master of the loop cut (parts), then the
                                                                      cross-fade into h (as dirt takes did in step 1)
    voice (audio thread): reads L (and R when the take has it) with the same taps -> L, R
      release (by time, step 4): one gain per sample while the note is releasing, on the whole output (sub too); the last
      0.5 ms of every end is a half-cosine to exactly 0; the start of a note is a 0.5 ms fade-in
    then outDb (a gain after the ceiling) -> stereo bus L, R; mono bus 0.5 * (L + R)

- One ceiling for the whole output (`outCeiling`, true peak, default -0.3 dBFS). The step 1 sub limiter
  (`subLimit`, `scaleSub`) is gone; there is no second limiter anywhere.
- The sub is capped once per take by a static gain (`subGain`, at most 1) so that main plus sub stays under the ceiling.
  It never gets a time-varying gain.
- At master defaults (filter 0, wide 0, push 0, limit, knee 0.35, release 60 ms, ceiling -0.3 dB) the sound is close to
  step 1.
- Stereo only when Wide is above 0 and Mono check is off; then a note is stored with two channels. A mono sound costs
  what it cost in step 1 and the voice keeps its mono path.
- The layer (step 3) is part of the kick render, so it is in the main: it goes through the dirt and the master with the
  body. The sub is never touched by it. With the layer off the render is the render of step 2, bit for bit.
- The release by time (step 3, minimum 0.5 ms and half-cosine ends since step 4) is the only new per-sample work on the audio thread, and only while a voice is releasing.
  Nothing else was added there: the hold mark, the layer and the sample are all in the take, made on the worker thread.
- The master is double-precision code ported literally from the page (`ref/js/master.js`, comments `// master.js:NN`
  in `src/core/master/`). It runs only on the worker thread (and in the CLI), never on the audio thread.

## Parameters

73 host parameters: the 17 of step 1 (ParameterID version 1), 14 of step 2 appended after them (ParameterID
version 2), 21 of step 3 appended after those (ParameterID version 3: the release 2, the layer 18, then hitFollow) and
21 of step 4 appended at the end (ParameterID version 4, "Step 4" below; ids are never renamed, new ones are only appended).
Eight old rows are legacy since step 4: they are still registered (old projects and presets keep their values) but
they no longer change the sound (see "Compatibility"). "Re-render" means a change makes the sound render again in the background and
reaches notes started after that; for the master params only the master stage is redone.

Step 1 (17):

| id | name | range | default | step | re-render |
|---|---|---|---|---|---|
| length | Length | 30..3000 ms | 1200 | 1 | yes |
| wave | Wave | sine, triangle, saw, square | sine | choice | yes |
| subOn | Sub | off/on | on | switch | yes |
| subDb | Sub level | -36..0 dB | -6 | 0.1 | yes |
| subOct | Sub octave | 0, -1, -2 | 0 | choice | yes |
| glideMode | Glide | off, legato, always | legato | choice | no |
| glideMs | Glide time | 0..1000 ms | 90 | 1 | no |
| dirtAmount | Dirt | 0..100 % | 0 | 0.1 | yes |
| dirtChar | Dirt character | EMBER, FIST, TORN, SNARL, DISRESPECT, DAMN | TORN | choice | yes |
| dirtFine | Dirt fine | character / custom | character | switch | yes |
| dirtTone | Dirt tone | -1..1 | 0 | 0.001 | yes |
| dirtBite | Dirt bite | 0..1 | 0.7 | 0.001 | yes |
| dirtBias | Dirt bias | 0..1 | 0.3 | 0.001 | yes |
| dirtBreakup | Dirt break-up | 0..1 | 0.55 | 0.001 | yes |
| dirtSub | Dirt low guard | 0..1 | 0.45 | 0.001 | yes |
| outDb | Output | -24..+6 dB | 0 | 0.1 | no |
| playStyle | Play style | trigger, note | note | choice | no |

Step 2 (14):

| id | name | range | default | step | re-render |
|---|---|---|---|---|---|
| glideSync | Glide sync | off/on | off | switch | no |
| glideNote | Glide note | 13 note values (see Glide sync) | 1/16 (index 10) | choice | no |
| filterAmount | Filter | -1..1 (negative: low-pass 20 kHz to 80 Hz, positive: high-pass 20 Hz to 2 kHz, 0 off) | 0 | 0.001 | yes |
| filterSlope | Filter slope | 12 dB, 24 dB | 12 dB | choice | yes |
| filterRes | Filter resonance | 0..0.9 | 0 | 0.01 | yes |
| filterKeepSub | Filter keeps sub (high-pass only) | off/on | off | switch | yes |
| wideAmount | Wide | 0..1 | 0 | 0.01 | yes |
| wideXover | Wide crossover | 300..8000 Hz, log | 1500 | 1 | yes |
| wideMonoCheck | Wide mono check | off/on | off | switch | yes |
| outPush | Push | 0..1 | 0 | 0.01 | yes |
| outMode | Out mode | clip, limit, both | limit | choice | yes |
| outKnee | Knee | 0..1 | 0.35 | 0.01 | yes |
| outRelease | Release | 10..500 ms, log | 60 | 1 | yes |
| outCeiling | Ceiling | -12..0 dBFS | -0.3 | 0.1 | yes |

Step 3, release (2). Legacy since step 4: registered, no effect on the sound (the release is `envReleaseMs`, always by time).

| id | name | range | default | step | re-render |
|---|---|---|---|---|---|
| ampRelMode | Amp release mode | curve, time | time | choice | no |
| ampRelMs | Amp release | 0..2000 ms (finer near 0) | 100 | 0.1 | no |

Step 3, layer (18) and the key follow switch (1). Of these, `noiseLevel`, `hitSource` and `hitLevel` are legacy since
step 4 (the MIX rows below take over). The values are in engine units, as in the sound spec and the page
(not 0..1 knobs). Every row re-renders. The sample itself is not a parameter: it is stored in the plugin state.
"log" marks an exact log mapping like `wideXover`.

| id | name | range | default | step | note |
|---|---|---|---|---|---|
| noiseLevel | Noise level | 0..3 | 0 (off) | 0.01 | |
| noiseType | Noise type | LP, BP, HP | BP | choice | |
| noiseFreq | Noise freq | 20..20000 Hz | 3000 | 1 | log |
| noiseFreqEnd | Noise freq end | 20..20000 Hz | 3000 | 1 | log |
| noiseSweep | Noise sweep | 0..2000 ms | 30 | 1 | |
| noiseQ | Noise Q | 0.3..12 | 0.8 | 0.01 | log |
| noiseAttack | Noise attack | 0..200 ms | 0.5 | 0.1 | |
| noiseHold | Noise hold | 0..2000 ms | 0 | 1 | |
| noiseDecay | Noise decay | 1..3000 ms | 40 | 1 | log |
| hitSource | Hit source | off, click, sample | off | choice | |
| hitLevel | Hit level | 0..1.5 | 0.4 | 0.01 | |
| hitOffset | Hit offset | 0..20 ms | 0 | 0.1 | |
| hitHp | Hit low cut | 20..5000 Hz | 20 | 1 | log |
| clickNoise | Click noise | 0..1 | 0.5 | 0.01 | |
| clickBlip | Click blip | 0..1 | 0.5 | 0.01 | |
| clickDecay | Click decay | 0.5..60 ms | 6 | 0.1 | log |
| clickTone | Click tone | 200..16000 Hz | 4000 | 1 | log |
| clickPitch | Click pitch | 100..5000 Hz | 1500 | 1 | log |
| hitFollow | Hit follows key | off/on | off | switch | the sample is resampled per note |

Step 4 (21, ParameterID version 4, appended at the end). The MIX rows are levels in dB (-60 is off) and an on/off switch
for each of the five lanes; the envelope has the host values of its three fixed points. Re-render = yes except the release.

| id | name | range | default | step | note |
|---|---|---|---|---|---|
| mixBodyDb / mixBodyOn | Mix body | -60..12 dB / switch | 0 / on | 0.1 | |
| mixHitDb / mixHitOn | Mix tick | -60..12 dB / switch | -8 / off | 0.1 | tick and sample sound together |
| mixSampleDb / mixSampleOn | Mix sample | -60..12 dB / switch | -8 / off | 0.1 | |
| mixNoiseDb / mixNoiseOn | Mix noise | -60..12 dB / switch | -6 / off | 0.1 | |
| mixSubDb / mixSubOn | Mix sub | -60..12 dB / switch | -6 / on | 0.1 | |
| envAttackMs | Env attack | 0.5..2000 ms | 0.5 | 0.1 | log |
| envAttackLevel | Env attack level | 0.01..1 | 1 | 0.001 | the attack peak |
| envSustainMs | Env hold | 1.5..3000 ms | 400 | 0.1 | log, when the fall lands on hold (editor: hold + release <= 4000 ms) |
| envSustainLevel | Env hold level | 0..1 | 0.25 | 0.001 | the level kept while the key is down |
| envReleaseMs | Env release | 0.5..4000 ms | 500 | 0.1 | log, no re-render (editor: up to 4000 ms minus hold) |
| waveBend | Wave bend | -1..1 | 0 | 0.001 | saw = -1 |
| noiseLen | Noise length | short, whole | short | switch | whole follows the main envelope |
| sampleOffset | Sample offset | 0..20 ms | 0 | 0.1 | |
| sampleHp | Sample low cut | 20..5000 Hz | 20 | 1 | log |
| sampleLp | Sample high cut | 200..20000 Hz | 20000 | 1 | log |
| hitLp | Hit high cut | 200..20000 Hz | 20000 | 1 | log, the tick |

The dirt fine knobs (tone, bite, break-up, bias, low guard) matter only with Dirt fine = custom; their
defaults are those of TORN. Low guard (`dirtSub`) has no control in the editor since step 4. The extra dots of the envelope, the bends of its
segments and the pitch curve are not host parameters: they are stored in the plugin state and in presets.
Log ranges (wideXover, outRelease) are an exact log mapping snapped to the step.

## Glide sync

With Glide sync on, the glide time is not `glideMs` but a note value at the host tempo: `ms = beats * 60000 / bpm`.
Glide mode (off, legato, always) works as before; sync only changes where the time comes from.

- Note list (`glideNote`, the index is stable, presets will read it): 0 "1 bar" (4 beats), 1 "1/2" (2), 2 "1/2." (3),
  3 "1/2T" (4/3), 4 "1/4" (1), 5 "1/4." (1.5), 6 "1/4T" (2/3), 7 "1/8" (0.5), 8 "1/8." (0.75), 9 "1/8T" (1/3),
  10 "1/16" (0.25, default), 11 "1/16." (0.375), 12 "1/16T" (1/6). One bar is always 4 quarter notes (the host
  meter is not used). An unknown name in a spec means "1/16".
- Tempo: the host play head bpm if the host gives it and it is finite and in 10..1000, else 120 BPM.
- The tempo is read once per processing block, before the voice runs, and the voice takes the glide time at note-on,
  so a tempo change reaches the next glide, not the one in progress.
- The result is not limited to 0..1000 ms: at 60 BPM "1 bar" is 4000 ms, as meant.

## Interface

The window is a native JUCE editor drawn like the original HTML prototype: no web view, no HTML, no OpenGL.
Sources are in `src/plugin/ui/`; the engine side of it (wave levels, preset codec) is in `src/core`.

**Size.** The page is one logical frame of 1280x896 that the editor scales to the window with a transform, so it stays
sharp on Retina. The window opens at 1120x784, can be resized from 960x672 to 2560x1792, and keeps the 10:7 shape. The size
is saved in the project (the `<Ui w h snap/>` row of the plugin state, read only inside these limits; a project without it
is byte-identical to before). All UI text is lowercase (units such as Hz, dB, ms, kHz and notes such as A1 stay as they are; the
preset name "Start 808" is not changed; host parameter names are not changed).

**Layout (1280x896).** The logo row on top (the logo, the preset name, messages; the buttons snap, undo, redo, play and ? are 52x38
each, from x 1000). The stage is 1240x394 at 20,44: the wave, with the pitch curve drawn over its lower half and the amplitude envelope.
Under it the console (y 452..884) has three blocks:
- left, 420x432: the eight icons in a 4x2 grid (play, wave, glide, dirt, filter, wide, clip, layers) and under them the snapshots;
- middle, 420x432: the settings slot. One panel is always open, nothing jumps and nothing closes; it starts with wave;
- right, 372x432: MIX.

**Icons.** Tap an icon: its panel opens in the slot. Dirt, filter, wide, clip, glide and wave drag only vertically (ns cursor, a
small up/down arrow pair): the main value changes right on the icon, with a readout under it. Shift = fine, double-click = default,
Esc during a drag = back to where it was, arrow keys = one step. PLAY is different: one click switches note / trigger, no panel.
The play button sounds while it is held (like the space key). Undo and redo are dim at the ends of the history.

**Panels.** The knobs have arrows for the direction of the pull (x, y or xy), neon handles, and every panel has a contrast
colour (the hue turned by 180 degrees); the cursor follows the axis.
- WAVE ("sculpt"): sideways pull of the crest = bend -1..+1 (saw = -1), up and down = the shape; the sub dot: sideways = octave, up and
  down = the level of MIX sub. Bend and sub are two XY handles in one picture.
- DIRT: two XY squares (tone x bias and break x bite), the amount by a vertical pull, shake and sparks on the stage; low guard is gone.
- WIDE: a fan over frequencies and one XY handle (sideways = mono below 300 Hz..8 kHz, up and down = width) with a small vectorscope.
- CLIP: a loupe on the peak, with the modes named shave, squash and both (the same parameter as before).
- LAYERS: tabs tick, sample and noise drawn as pictures, low cut and high cut as in FILTER; noise is short or whole (whole follows
  the main envelope and holds as long as the note is held).
- FILTER, GLIDE, PLAY and HELP are as in step 3.

**MIX (372x432).** Five waves, one lane each: body, tick, sample, noise, sub. The height of a wave is its level, -60 (off) to +12 dB;
tap the icon = mute, tap the wave = the panel of that source; the colours go by family; a wave is drawn with time on a root scale.
Tick and sample sound together. Every lane level and mute is a host parameter (the 10 mix rows).

**Envelope (the amplitude on the stage).** Three nodes that always stay, named on the stage: attack (time 0.5..2000 ms and the peak),
hold (time 1.5..3000 ms and the level: the fall lands there, the sound stays at that level while the key is down, and the release starts
there; there is no separate held stretch) and release (sideways only, from 0.5 ms, down to exactly 0). In the editor the whole sound,
hold + release, is at most 4000 ms (so the release is 0.5 ms .. 4000 ms minus hold); a push against it shows "the sound cannot be longer
than 4 s" and the number turns green. An older project or preset with a longer sound opens as it was (nothing is cut); an edit then
may make it shorter, not longer. Dragging hold or release past the right edge of the stage grows the view (1.5 times a second, also with
reduced motion) and the node follows the edge, so a long sound takes one drag; the hand back inside stops it, the view fits the sound
again after the drag. The default (Start 808) is
attack 0.5 ms 100 %, hold 400 ms 25 %, release 500 ms. Extra points are optional: double-click the fall or the release slope adds one
(6 extra points in all, 5 on the fall); double-click, right-click or Del removes it. The three main nodes cannot be removed: the hint
line says so. The small dot in the middle of a segment bends it (double-click: straight); Alt-drag bends the pitch line.
What is drawn is what is heard: the picture is the rendered and played sound, the end of the sound is where the line ends, and the
axis of the stage is always the full length. A key released before hold goes to the release at once. In the trigger style the sound
plays to hold and then the release follows. The pitch curve is free (drawn as before) and does not cut the sound: the length is
min(3000, hold time + 10 ms, or the end of the pitch curve when that is later).
- Only the numbers (attack time and peak, hold time and level, release time) and the MIX rows are host parameters, so only those are
  automated. Extra points and bends live in the preset and in the state (release points as the optional `release.pts`).
- Starting a note, there is no click: a fixed 0.5 ms fade-in; every end of a sound (the release, a steal, all-sound-off) takes at
  least 0.5 ms and is a half-cosine to exactly 0.

**Snapshots.** Under the icons: 4 cells, "before <panel>" (taken by itself when you open a panel) and "now". Click an empty cell =
save, hold = you hear it and see it (the stage shows the snapshot with a grey ghost of the current sound), double-click = take it (one
undo step), x = clear. A saved snapshot is made at once from the ready take; while the root still renders the cell shows "...". Snapshots
live in the session (not in the saved state).

**Drag out.** Drag the logo (only the logo, top left) into a DAW track: the file is the played sound of the root, 48 kHz, 24 bit (stereo
when WIDE is on), named `badoom-<preset>-<note>-<ms>ms-<date-time>.wav` (never overwritten, `-2`, `-3` added). It is written only when a real drag starts
(past 4 px; a plain click writes nothing) into the permanent folder `~/Music/Badoom/Drag` (or `~/Documents/Badoom/Drag`), and is never
deleted automatically, so a DAW project that only references the file keeps its audio; while it renders, the hint says "preparing...". The hint: "drag me into
your DAW (.wav)".

**Standalone.** The Standalone has its own top: no system title bar, the macOS dots (close = quit, minimize, green = the default size)
on the left of the logo row, the logo shifted right, the free place of the row drags the window, the corner resizes it. A gear in the
logo row (Standalone only) opens the audio settings. In a DAW the host's own bar is not touched, and there is no gear.

**Stage.**
- Double-click: add a dot or remove the one under the pointer. Drag a dot to move it. Alt-drag a curve segment: bend it. Shift: fine,
  in any drag.
- Sparks and shake: with DIRT the wave shakes the whole time the sound lasts, at every character: 6 px x amount x (0.35 + 0.65 x the
  loudness under the cursor); sparks are strokes from the edge of the wave with gravity, embers, double "snarl" strokes, no crosses, more
  dust. With the reduced-motion setting there is no shake and no sparks. DIRT 0 is still and quiet. There is no knock analysis any more.

**Presets.** The name next to the logo: tap opens the list (the 7 factory presets, then yours), drag it to step through the
list (26 px per preset), double-click = Start 808, a small white dot = edited. The panel renames, exports and deletes yours
(a factory preset can be put back), saves under a name (a taken name is replaced on the second press), imports and exports
JSON and has "show folder". Your presets are files `badoom-<name>.json` in
`~/Library/Badoom/Presets/` (created on the first save). A bad file is listed as a warning, never a
crash. Loading a preset is one undo step.

**Drops.** (Dropping into the window is separate from the drag out of the logo.) A `.wav` dropped on the window loads the LAYER hit sample (the LAYER panel opens to show the name or the error; the
hit source switches to sample if it was off). A `.json` dropped on the window imports presets (one preset also loads). Any
other file gets a message. A dark overlay "drop a .wav sample or a .json preset" shows while a file is over the window.

**Undo.** Every gesture is one step (a drag is one step, a double-click is one step); 200 steps; Cmd-Z undo, Shift-Cmd-Z or
Cmd-Y redo, also the two buttons. Undo is blocked while a hand is dragging. Host automation is not recorded.

**Keys.** Space plays a note while held; Esc cancels a drag or closes the panel; arrows and Delete work on a selected point (the stage needs the focus).
Keys only work while the plugin window has the focus, and some hosts keep keys for themselves (see [Known limits](../README.md#known-limits)); the mouse
and the menus never depend on a key.

**Sizes and cost.** At 1280x800 on a Retina screen (2560x1600 physical pixels) the image caches take about 19 MB; the biggest
window on a 5K screen about 75 MB. An idle editor draws 0 frames.
