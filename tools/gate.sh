#!/bin/bash
# Usage: sh tools/gate.sh   (from anywhere). One command runs all the gates of the project.
# Gates: G0 build, G1 ctest Release, G1d ctest Debug, G2 pluginval (VST3), G3 clap-validator (CLAP),
#        G4 cli_smoke, G5 static checks, G6 editor snapshots (badoom_ui_tool snap). Prints PASS/FAIL per gate and a summary; exit code 0 only if all PASS.
# Env: BADOOM_DEPS_DIR (ready dependency sources, see tools/configure.sh), BADOOM_PLUGINVAL, BADOOM_CLAP_VALIDATOR.
set -u
set -o pipefail
cd "$(dirname "$0")/.." || exit 2
ROOT=$(pwd)
PATH=/opt/homebrew/bin:$PATH
export PATH
PV="${BADOOM_PLUGINVAL:-/Applications/pluginval.app/Contents/MacOS/pluginval}"
CV="${BADOOM_CLAP_VALIDATOR:-$(command -v clap-validator || echo clap-validator)}"
VST3=build/Badoom_artefacts/Release/VST3/Badoom.vst3
CLAP=build/Badoom_artefacts/Release/CLAP/Badoom.clap
LOGDIR=build/gate-logs
mkdir -p "$LOGDIR"

SUMMARY=""
fail=0
# res <gate name> <exit code>
res() {
    if [ "$2" -eq 0 ]; then line="PASS $1"; else line="FAIL $1"; fail=1; fi
    echo "$line"
    SUMMARY="$SUMMARY$line
"
}
# run_log <log name> <command...>: runs, saves the whole output to the log, prints its tail.
run_log() {
    name="$1"; shift
    "$@" > "$LOGDIR/$name.log" 2>&1
    rc=$?
    tail -25 "$LOGDIR/$name.log"
    return $rc
}

# G0: configure if needed, build every target (golden_data makes the node reference data).
[ -f build/build.ninja ] || sh tools/configure.sh Release build || exit 2
[ -f build-debug/build.ninja ] || sh tools/configure.sh Debug build-debug || exit 2
TARGETS="golden_data badoom_core badoom_tests badoom_plugin_tests badoom-cli Badoom_VST3 Badoom_CLAP Badoom_Standalone badoom_ui_tool"
run_log build-release cmake --build build --target $TARGETS; a=$?
run_log build-debug cmake --build build-debug --target golden_data badoom_tests badoom_plugin_tests badoom-cli; b=$?
res "G0 build (release, debug)" $((a + b))
if [ $((a + b)) -ne 0 ]; then
    echo "build failed, tests not run (logs in $LOGDIR)"
    echo; echo "== summary =="; printf '%s' "$SUMMARY"; echo "FAIL (build)"
    exit 1
fi

# G1: all unit and golden tests, Release.
run_log ctest-release ctest --test-dir build --no-tests=error --output-on-failure; a=$?
res "G1 ctest release" $a
# G1d: the same in Debug (golden dirt is slow there, hence the long per-test timeout).
run_log ctest-debug ctest --test-dir build-debug --no-tests=error --timeout 1800 --output-on-failure; a=$?
res "G1d ctest debug" $a

# G2: pluginval strictness 5 on the VST3, with the editor tests (no --skip-gui-tests).
if [ -x "$PV" ] && [ -d "$VST3" ]; then
    run_log pluginval "$PV" --strictness-level 5 --validate-in-process --validate "$VST3"; a=$?
else
    echo "pluginval ($PV) or $VST3 not found"; a=1
fi
res "G2 pluginval strictness 5 (VST3)" $a

# G3: clap-validator on the CLAP.
if [ -x "$CV" ] && [ -e "$CLAP" ]; then
    run_log clap-validator "$CV" validate "$CLAP"; a=$?
else
    echo "clap-validator ($CV) or $CLAP not found (set BADOOM_CLAP_VALIDATOR)"; a=1
fi
res "G3 clap-validator (CLAP)" $a

# G4: command-line smoke test (the test must exist: --no-tests=error).
run_log cli-smoke ctest --test-dir build --no-tests=error --output-on-failure -R '^cli_smoke$'; a=$?
res "G4 cli_smoke" $a

# G5: static checks.
a=0
# JUCE use, not the word: includes, juce:: names, JUCE_ macros, juce_ modules (comments saying "no JUCE" are fine).
if rg -n -i '#\s*include\s*[<"]juce|juce::|JUCE_|juce_' src/core > "$LOGDIR/static.log" 2>&1; then
    echo "JUCE used in src/core:"; head -10 "$LOGDIR/static.log"; a=1
fi
if ! rg -q -e '-ffp-contract=off' src/core/CMakeLists.txt; then
    echo "-ffp-contract=off missing in src/core/CMakeLists.txt"; a=1
fi
# every compile command of core and tests (from the Release build) must carry the flag
bad=$(jq -r '.[] | select((.file | test("/(src/core|tests)/")) and (.command | contains("-ffp-contract=off") | not)) | .file' build/compile_commands.json 2>&1 | head -5)
n=$(jq -r '[.[] | select(.file | test("/(src/core|tests)/"))] | length' build/compile_commands.json 2>/dev/null)
if [ "${n:-0}" -eq 0 ]; then
    echo "no core/tests entries in build/compile_commands.json"; a=1
fi
if [ -n "$bad" ]; then
    echo "-ffp-contract=off missing when compiling:"; echo "$bad"; a=1
fi
if git ls-files | rg -i 'kicks-data|\.wav$|cymatics'; then
    echo "third-party audio or wav tracked in git"; a=1
fi
# step 1 sub limiter must be gone (the master owns the one ceiling)
if rg -n 'subLimit|scaleSub' src > "$LOGDIR/static-sublimit.log" 2>&1; then
    echo "step 1 sub limiter left in src:"; head -10 "$LOGDIR/static-sublimit.log"; a=1
fi
res "G5 static checks (no juce in core, fp-contract, no audio in git, no step 1 sub limiter)" $a

# G6: editor snapshot smoke. badoom_ui_tool snap draws every UI state (states x sizes in tools/ui/main.cpp, allStates());
# all expected PNGs must exist and each must be > 1 KB. Raise UI_PNG_EXPECT when a state or a size is added there.
# Step 5 envelope: 7 new states (env-default, env-hold-100, env-rel-point, env-rel-point-hover, env-limit-release-min,
# env-delete-hint, env-release-near-hold) on the std2 list (2 sizes) = 14 more PNG: 82 + 14 = 96 (= ls <out>/*.png | wc -l).
# L6: env-long-sound (hold 2500 + release 1400, std2) = 2 more: 100.
UI_PNG_EXPECT=100
UI_OUT=build/gate-ui
a=0
if [ -x build/bin/badoom_ui_tool ]; then
    run_log ui-snap build/bin/badoom_ui_tool snap --out "$UI_OUT" || a=1
    n=$(find "$UI_OUT" -maxdepth 1 -name '*.png' 2>/dev/null | wc -l | tr -d ' ')
    small=$(find "$UI_OUT" -maxdepth 1 -name '*.png' -size -1025c 2>/dev/null | wc -l | tr -d ' ')
    echo "snapshots: $n (expected $UI_PNG_EXPECT), under 1 KB: $small"
    [ "$n" -eq "$UI_PNG_EXPECT" ] || a=1
    [ "$small" -eq 0 ] || a=1
else
    echo "build/bin/badoom_ui_tool not found"; a=1
fi
res "G6 editor snapshots (badoom_ui_tool snap, $UI_PNG_EXPECT PNG, each > 1 KB)" $a

echo
echo "== summary =="
printf '%s' "$SUMMARY"
if [ "$fail" -eq 0 ]; then echo "ALL GATES PASS"; else echo "FAILED (logs in $LOGDIR)"; fi
exit $fail
