<p align="center">
  <img src="assets/icon/badoom-icon-1024.png" width="128" alt="Badoom icon">
</p>

<h1 align="center">Badoom</h1>

<p align="center">
  <b>A kick drum synth you draw.</b><br>
  Shape the pitch and the volume of a kick right on its waveform, and hear exactly what you see.
</p>

<p align="center">
  <img alt="macOS 12+" src="https://img.shields.io/badge/macOS-12%2B-black?logo=apple">
  <img alt="Apple silicon" src="https://img.shields.io/badge/Apple%20silicon-arm64-black">
  <img alt="VST3 · CLAP · Standalone" src="https://img.shields.io/badge/VST3%20%C2%B7%20CLAP%20%C2%B7%20Standalone-red">
  <a href="LICENSE"><img alt="License: AGPL v3" src="https://img.shields.io/badge/license-AGPL--3.0-blue"></a>
</p>

<p align="center">
  <img src="docs/screenshots/main.png" width="880" alt="Badoom: the stage with the waveform, the pitch curve and the envelope, the icons, the wave panel and the mix">
</p>

## What it does

The big stage is the sound itself: the red wave is the rendered kick, the green line is its volume, the blue line its
pitch. Drag a point and the wave redraws with the new sound. Everything below the stage shapes the same kick.

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/envelope.png" alt="the volume envelope"></td>
    <td width="50%"><img src="docs/screenshots/help.png" alt="how the envelope works"></td>
  </tr>
  <tr>
    <td><b>Envelope in three nodes.</b> Attack, hold and release always stay; add your own points on the fall and on the
    release slope, bend any segment. A held key keeps the sound at the hold level; the whole sound is up to 4 s.</td>
    <td><b>Help where you need it.</b> The <code>?</code> on the stage explains the envelope on your own sound, step by
    step: press the key, keep holding, let go.</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/dirt.png" alt="dirt panel"></td>
    <td><img src="docs/screenshots/mix.png" alt="mix of five layers"></td>
  </tr>
  <tr>
    <td><b>Dirt.</b> Several characters of a broken speaker (ember, fist, torn, snarl, disrespect, damn), each with its
    own shape of one wave and of the whole hit.</td>
    <td><b>Mix of five layers.</b> Body, tick, your own WAV sample, noise and sub, each drawn as its wave: drag for the
    level, tap to mute, tap the wave for its panel.</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/clip.png" alt="clip and limit"></td>
    <td><img src="docs/screenshots/filter.png" alt="filter"></td>
  </tr>
  <tr>
    <td><b>Clip or limit</b> under one true-peak ceiling, with the loudest moment shown on the curve.</td>
    <td><b>Filter, wide and glide.</b> A filter that can keep the sub, stereo width above a crossover, glide in legato
    or always, synced to the host tempo if you like.</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/snapshots.png" alt="snapshots"></td>
    <td>
      <b>Snapshots.</b> Save up to four versions of the kick, hold a cell to hear it and see it against the current one,
      double-click to take it.<br><br>
      <b>Presets</b> in the panel, your own as plain JSON files. <b>Drag the logo</b> into your DAW to drop the rendered
      kick as a .wav. Every gesture is one undo step.
    </td>
  </tr>
</table>

## Requirements

- A Mac with Apple silicon (M1 or later). Intel Macs are not supported (the build is arm64 only).
- macOS 12 or newer.
- A host that loads VST3 or CLAP: Ableton Live, Reaper, Bitwig, FL Studio, Cubase, Studio One and others.
  Logic Pro and GarageBand need Audio Units, which Badoom does not build.

## Installing a downloaded build

### 1. Download

Get `Badoom-<version>-macos-arm64.zip` from [Releases](https://github.com/termez19/badoom/releases/latest) and double-click
it. The `Badoom` folder inside has three things:

| File | What it is | Where it goes |
|---|---|---|
| `Badoom.vst3` | the plugin for most hosts | `~/Library/Audio/Plug-Ins/VST3` |
| `Badoom.clap` | the same plugin in CLAP format (Bitwig, Reaper) | `~/Library/Audio/Plug-Ins/CLAP` |
| `Badoom.app` | a standalone app, no host needed | `/Applications` |

You only need the ones you will use.

### 2. Copy

In Finder press Cmd+Shift+G, paste the folder path from the table and drag the file there. If the `VST3` or `CLAP`
folder does not exist, create it. `~/Library` is the Library folder in your home folder, not the one at the disk root.

### 3. Remove the quarantine flag

Badoom is signed ad hoc and not notarized by Apple, so macOS marks a downloaded copy as quarantined and refuses to load
it: the host skips the plugin, or macOS says the file "is damaged" or "cannot be opened". The file is fine; the flag has
to go. Open Terminal and run the lines for what you installed:

    xattr -cr ~/Library/Audio/Plug-Ins/VST3/Badoom.vst3
    xattr -cr ~/Library/Audio/Plug-Ins/CLAP/Badoom.clap
    xattr -cr /Applications/Badoom.app

No output means it worked.

### 4. Load it

Restart the host or rescan plugins (in Ableton Live: Settings, Plug-Ins, Rescan). Badoom is an instrument: put it on a
MIDI track and play a note. The standalone app opens like any other app.

### If it still does not load

- Check the Mac: Apple menu, About This Mac. Badoom runs only on Apple silicon (M1 or later) with macOS 12 or newer.
- Re-sign the copy, then repeat step 3 and rescan:

      codesign --force --deep -s - ~/Library/Audio/Plug-Ins/VST3/Badoom.vst3

- Logic Pro and GarageBand cannot load it: they need Audio Units, which Badoom does not build.

### Uninstall

Delete the files you copied. Presets live in `~/Library/Badoom/Presets`; delete that folder too if you want them gone.

## Building from source

Needs CMake 3.28+, Ninja, Xcode command line tools (Apple clang, C++20) and Node.js (it generates the golden test data
from the JavaScript reference in `ref/`). JUCE, clap-juce-extensions and Catch2 are downloaded by CMake.

    sh tools/configure.sh Release build
    cmake --build build
    sh tools/install.sh          # copies VST3, CLAP and the app, signs each copy ad hoc

Outputs: `build/Badoom_artefacts/Release/{VST3/Badoom.vst3,CLAP/Badoom.clap,Standalone/Badoom.app}` and
`build/bin/badoom-cli`. A Debug tree: `sh tools/configure.sh Debug build-debug`. `tools/install.sh --dry-run` only prints;
`BADOOM_PLUGINS_DIR` and `BADOOM_APPS_DIR` change the target folders. To use dependency sources you already have instead of
downloading them, set `BADOOM_DEPS_DIR` (see the top of `tools/configure.sh`).

Layout: `src/core` is the sound engine (pure C++20, no JUCE), `src/plugin` is the JUCE plugin and its editor
(`src/plugin/ui`), `src/cli` is the command-line renderer, `ref/` is the JavaScript reference that produces the golden test
data, `tests/` are the Catch2 tests, `tools/` are the scripts. `badoom_ui_tool` (`tools/ui/`) draws the editor without a host:
`snap --out DIR` writes every UI state as PNG, `bench --out FILE.json` measures frame costs, `icon --out FILE.png` draws the
app icon. Comments of the form `S:NNN` and `partN:NNN` point at lines of the original HTML prototype, which is not part of
this repository.

## Tests

    sh tools/gate.sh

Builds Release and Debug and runs every check; prints PASS or FAIL per gate, exit code 0 only if all pass, logs in
`build/gate-logs/`.

| gate | what |
|---|---|
| G0 | build of every target, including the golden data made by Node.js |
| G1 | ctest in Release (unit tests, golden tests against the JS reference) |
| G1d | the same ctest in Debug |
| G2 | [pluginval](https://github.com/Tracktion/pluginval), strictness 5, on the VST3 (expected at `/Applications/pluginval.app`, or `BADOOM_PLUGINVAL`) |
| G3 | [clap-validator](https://github.com/free-audio/clap-validator) on the CLAP (found in `PATH`, or `BADOOM_CLAP_VALIDATOR`) |
| G4 | `cli_smoke`, every CLI mode |
| G5 | static checks: no JUCE in `src/core`, `-ffp-contract=off` on core and tests, no audio files in git |
| G6 | editor snapshots: `badoom_ui_tool snap` must write every PNG (`UI_PNG_EXPECT` in `tools/gate.sh`), each over 1 KB |

Only the tests: `ctest --test-dir build --output-on-failure`.

## More

- [docs/REFERENCE.md](docs/REFERENCE.md): the command-line renderer `badoom-cli`, the signal chain, every host parameter,
  glide sync and the editor in detail.

## Known limits

- A parameter change reaches new notes only after the background re-render (about 30 ms plus render time); a sounding
  note keeps its sound. Fine for a kick, but not live automation of dirt or the master.
- Velocity, pitch bend and the sustain pedal are ignored.
- Output gain (`outDb`) is after the ceiling, so a positive value can go past it.
- The glide note values ignore the host time signature (one bar is 4 beats).
- Sample import is WAV only; the sample is cut to 3 s, mono, 48 kHz.
- The extra points and bends of the envelope and the pitch curve are not host parameters, so they cannot be automated.
  The attack, hold and release numbers are host parameters.
- Hosts may keep keys for themselves: Space, the arrows and Delete reach the plugin only while its window has the focus.
  The mouse and the menus never depend on a key.
- The host's own preset list stays empty: presets live in the plugin's panel.
- With the window open the standalone app uses about 2 % CPU at idle (the window's display refresh).

## License

Badoom is free software under the GNU Affero General Public License v3.0, see [LICENSE](LICENSE).

Third-party code, downloaded at build time or kept in the repository:

- [JUCE](https://github.com/juce-framework/JUCE), AGPLv3 (or a commercial JUCE licence).
- [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions) and [CLAP](https://github.com/free-audio/clap), MIT.
- The VST3 SDK, as shipped inside JUCE, under its own licence.
- [Catch2](https://github.com/catchorg/Catch2) (tests only), Boost Software License 1.0.
- [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) font in `assets/fonts`, SIL Open Font License 1.1 (the licence
  file is next to it).

VST is a registered trademark of Steinberg Media Technologies GmbH.
