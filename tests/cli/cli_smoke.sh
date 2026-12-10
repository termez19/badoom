#!/bin/sh
# Smoke test of badoom-cli: every mode renders a non-silent 24-bit WAV (mono; 2 channels with master wide > 0), bad input gives 3, bad flags give 2.
# Usage: sh tests/cli/cli_smoke.sh <path to badoom-cli>
LC_ALL=C
export LC_ALL
CLI="$1"
[ -n "$CLI" ] && [ -x "$CLI" ] || { echo "usage: cli_smoke.sh <badoom-cli>"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
EX="$HERE/../../src/cli/examples"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/zz_cli_smoke.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT

fails=0
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# hex of N bytes at OFFSET (0-based) of a file, no spaces
hex() { od -An -tx1 -v -j "$2" -N "$3" "$1" | tr -d ' \n'; }

# check_wav <file> <sample rate hex little-endian, 8 digits> [channels, 1 or 2; default 1]
check_wav() {
    f="$1"; sr="$2"; ch="${3:-1}"
    if [ "$ch" = 2 ]; then chhex=0200; bahex=0600; else chhex=0100; bahex=0300; fi
    [ -s "$f" ] || { fail "$f missing or empty"; return; }
    [ "$(hex "$f" 0 4)" = "52494646" ] || fail "$f: no RIFF"
    [ "$(hex "$f" 8 4)" = "57415645" ] || fail "$f: no WAVE"
    [ "$(hex "$f" 20 2)" = "0100" ] || fail "$f: not PCM"
    [ "$(hex "$f" 22 2)" = "$chhex" ] || fail "$f: wrong channel count (want $ch)"
    [ "$(hex "$f" 24 4)" = "$sr" ] || fail "$f: wrong sample rate"
    [ "$(hex "$f" 32 2)" = "$bahex" ] || fail "$f: wrong block align"
    [ "$(hex "$f" 34 2)" = "1800" ] || fail "$f: not 24-bit"
    size=$(wc -c < "$f" | tr -d ' ')
    data=$(( $(hex "$f" 40 4 | sed 's/\(..\)\(..\)\(..\)\(..\)/\4\3\2\1/' | { read h; echo $((0x$h)); }) ))
    [ "$data" -gt 0 ] && [ $((data + 44)) -eq "$size" ] || fail "$f: data size does not match the file size"
    nz=$(tail -c +45 "$f" | tr -d '\000' | wc -c | tr -d ' ')
    [ "$nz" -gt 0 ] || fail "$f: silent"
}

# peak24 <file>: the largest |sample| of a 24-bit WAV (44-byte header, little-endian samples) as an integer
peak24() {
    tail -c +45 "$1" | od -An -v -tu1 | awk '{ for (i = 1; i <= NF; i++) { b[n++] = $i; if (n == 3) { v = b[0] + 256 * b[1] + 65536 * b[2]; if (v >= 8388608) v = 16777216 - v; if (v > m) m = v; n = 0 } } } END { print m + 0 }'
}

# run <expected exit code> <args...>
run() {
    want="$1"; shift
    "$CLI" "$@" > "$TMP/stdout" 2> "$TMP/stderr"
    got=$?
    [ "$got" -eq "$want" ] || fail "badoom-cli $* : exit $got, wanted $want"
}

SR48=80bb0000
SR44=44ac0000

run 0 --version
grep -q '^badoom-cli ' "$TMP/stdout" || fail "--version output"

run 0 spec
"$CLI" spec > "$TMP/spec.json"
grep -q '"wave":"sine"' "$TMP/spec.json" || fail "spec: no wave"
# the factory (owner 2026-12-06): the hold mark on dot 1 and the release in time mode (the step-2 factory had neither)
grep -q '"hold":true' "$TMP/spec.json" || fail "spec: no hold mark on the factory amp"
grep -q '"release":{"mode":"time","ms":100,"c":-0.3}' "$TMP/spec.json" || fail "spec: the factory release is not time 100 ms"

run 0 kick "$EX/kick-default.json" -o "$TMP/kick.wav"
check_wav "$TMP/kick.wav" $SR48
run 0 kick "$EX/kick-default.json" --midi 33 --os 1 -o "$TMP/kick1.wav"
check_wav "$TMP/kick1.wav" $SR48

run 0 sound "$EX/spec-808.json" -o "$TMP/sound.wav"
check_wav "$TMP/sound.wav" $SR48
run 0 sound "$EX/spec-808-dirt-torn.json" --os 2 -o "$TMP/dirt.wav"
check_wav "$TMP/dirt.wav" $SR48

run 0 play "$EX/spec-808.json" --note 33 --hold 300 --tail 200 -o "$TMP/note.wav"
check_wav "$TMP/note.wav" $SR48
run 0 play "$EX/spec-808.json" --seq "$EX/seq-legato.json" --sr 44100 --tail 300 -o "$TMP/legato.wav"
check_wav "$TMP/legato.wav" $SR44
run 0 play "$EX/spec-808-always.json" --seq "$EX/seq-always.json" --tail 300 -o "$TMP/always.wav"
check_wav "$TMP/always.wav" $SR48
run 0 play "$EX/spec-808-trigger.json" --note 40 --hold 50 --tail 300 -o "$TMP/trigger.wav"
check_wav "$TMP/trigger.wav" $SR48

# step 3: ADSR release (hold mark, time 0), the layer (noise + torn, click, sample) in sound and note modes
for ex in adsr_release0 layer_noise_torn layer_click; do
    run 0 sound "$EX/$ex.json" --os 2 -o "$TMP/$ex-sound.wav"
    check_wav "$TMP/$ex-sound.wav" $SR48
    run 0 play "$EX/$ex.json" --note 33 --hold 300 --tail 200 -o "$TMP/$ex-note.wav"
    check_wav "$TMP/$ex-note.wav" $SR48
done
# a key up before the hold point (100 ms < 200 ms): the time release fades the voice, the curve release of spec-808 plays on
run 0 play "$EX/adsr_release0.json" --note 33 --hold 100 --tail 300 -o "$TMP/rel0.wav"
run 0 play "$EX/spec-808.json" --note 33 --hold 100 --tail 300 -o "$TMP/relcurve.wav"
check_wav "$TMP/rel0.wav" $SR48
cmp -s "$TMP/rel0.wav" "$TMP/relcurve.wav" && fail "adsr_release0 and spec-808 render the same note (the release is ignored)"
# release points (spec.release.pts) are played by the voice: the same time release with a point differs from the one without
echo '{"release":{"mode":"time","ms":400,"c":-0.3}}' > "$TMP/relplain.json"
echo '{"release":{"mode":"time","ms":400,"c":-0.3,"pts":[[0.4,0.7,0.2]]}}' > "$TMP/relpts.json"
run 0 play "$TMP/relplain.json" --note 33 --hold 600 --tail 500 -o "$TMP/relplain.wav"
run 0 play "$TMP/relpts.json" --note 33 --hold 600 --tail 500 -o "$TMP/relpts.wav"
check_wav "$TMP/relplain.wav" $SR48
check_wav "$TMP/relpts.wav" $SR48
cmp -s "$TMP/relplain.wav" "$TMP/relpts.wav" && fail "release.pts: the note with a release point equals the one without (the points are not played)"
# the layer is heard: with it the render differs from the plain sound
run 0 sound "$EX/spec-808.json" --os 2 -o "$TMP/plain.wav"
for ex in layer_noise_torn layer_click; do
    cmp -s "$TMP/$ex-sound.wav" "$TMP/plain.wav" && fail "$ex: the render equals the plain sound (no layer)"
done

# --sample: a WAV made by the CLI itself (a kick) is the hit of the layer, in sound and note modes
run 0 kick "$EX/kick-default.json" -o "$TMP/hit.wav"
check_wav "$TMP/hit.wav" $SR48
run 0 sound "$EX/layer_sample.json" --os 2 -o "$TMP/nosample.wav"
run 0 sound "$EX/layer_sample.json" --os 2 --sample "$TMP/hit.wav" -o "$TMP/sample-sound.wav"
check_wav "$TMP/sample-sound.wav" $SR48
cmp -s "$TMP/sample-sound.wav" "$TMP/nosample.wav" && fail "--sample: the hit sample is not played in sound mode"
run 0 play "$EX/layer_sample.json" --note 33 --hold 300 --tail 200 --sample "$TMP/hit.wav" -o "$TMP/sample-note.wav"
check_wav "$TMP/sample-note.wav" $SR48
# a spec whose hit source is not "sample": the file is loaded, a note goes to stderr
run 0 sound "$EX/layer_click.json" --os 2 --sample "$TMP/hit.wav" -o "$TMP/x.wav"
grep -q 'not "sample"' "$TMP/stderr" || fail "--sample with a click source: no note on stderr"
rm -f "$TMP/x.wav"

# retriggers stay under the master ceiling (-0.3 dB = 0.96605, 8103953 of 8388608): the cut voice fades are ducked. Before the
# fix these two files peaked at full scale (a retrigger summed past the ceiling).
for pair in "spec-808-always seq-always" "spec-808-trigger seq-always"; do
    set -- $pair
    run 0 play "$EX/$1.json" --seq "$EX/$2.json" --tail 300 -o "$TMP/ceil.wav"
    pk=$(peak24 "$TMP/ceil.wav")
    [ "$pk" -gt 1000000 ] && [ "$pk" -le 8103960 ] || fail "$1 $2: peak $pk is not under the ceiling (8103960)"
done

# master wide: a 2-channel file (the amount alone is enough, the rest of the spec is the defaults); without wide stays mono
echo '{"master":{"wide":{"amount":0.6}}}' > "$TMP/wide.json"
echo '{"master":{"wide":{"amount":0.6,"monoCheck":true}}}' > "$TMP/widemono.json"
run 0 sound "$TMP/wide.json" -o "$TMP/wide.wav"
check_wav "$TMP/wide.wav" $SR48 2
run 0 play "$TMP/wide.json" --note 33 --hold 300 --tail 200 --bpm 90 -o "$TMP/widenote.wav"
check_wav "$TMP/widenote.wav" $SR48 2
run 0 sound "$TMP/widemono.json" -o "$TMP/widemono.wav"
check_wav "$TMP/widemono.wav" $SR48

# bad input files: exit 3
echo '{ not json' > "$TMP/bad.json"
echo '[{"t":0,"on":999}]' > "$TMP/badseq.json"
run 3 kick "$TMP/bad.json" -o "$TMP/x.wav"
run 3 sound "$TMP/bad.json" -o "$TMP/x.wav"
run 3 play "$TMP/bad.json" --note 33 -o "$TMP/x.wav"
run 3 sound "$TMP/does-not-exist.json" -o "$TMP/x.wav"
run 3 play "$EX/spec-808.json" --seq "$TMP/badseq.json" -o "$TMP/x.wav"
run 3 play "$EX/spec-808.json" --seq "$TMP/bad.json" -o "$TMP/x.wav"
# a broken WAV, a text file posing as a WAV, a missing WAV: exit 3, no output file
head -c 30 "$TMP/hit.wav" > "$TMP/short.wav"
echo 'not a wav' > "$TMP/notwav.wav"
for w in short.wav notwav.wav does-not-exist.wav; do
    run 3 sound "$EX/layer_sample.json" --sample "$TMP/$w" -o "$TMP/x.wav"
    run 3 play "$EX/layer_sample.json" --note 33 --sample "$TMP/$w" -o "$TMP/x.wav"
done

# bad arguments: exit 2
run 2
run 2 frobnicate
run 2 kick "$EX/kick-default.json" --bogus 1 -o "$TMP/x.wav"
run 2 kick "$EX/kick-default.json"
run 2 kick "$EX/kick-default.json" --os 3 -o "$TMP/x.wav"
run 2 kick "$EX/kick-default.json" --midi
run 2 sound "$EX/spec-808.json" --midi 33 -o "$TMP/x.wav"
run 2 play "$EX/spec-808.json" -o "$TMP/x.wav"
run 2 play "$EX/spec-808.json" --note 33 --seq "$EX/seq-legato.json" -o "$TMP/x.wav"
run 2 play "$EX/spec-808.json" --note 300 -o "$TMP/x.wav"
run 2 kick "$EX/kick-default.json" --sample "$TMP/hit.wav" -o "$TMP/x.wav"
run 2 spec --sample "$TMP/hit.wav"
run 2 sound "$EX/spec-808.json" --sample -o "$TMP/x.wav"
[ ! -e "$TMP/x.wav" ] || fail "a failed run left an output file"

if [ "$fails" -ne 0 ]; then echo "cli_smoke: $fails failure(s)"; exit 1; fi
echo "cli_smoke: ok"
