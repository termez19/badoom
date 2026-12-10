// SoundSpec (PLAN 4.1): the sound of the plugin as data. Curves (pitch, amp) plus the page-level settings, and the
// mapping to the engine params the page does (synth-dirt.html:161-182) with the owner updates U2 (applyLength) and
// U3 (no +2 dB sub push, see buildKick). Pure C++ + std.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/dirt_params.h"
#include "core/json.h"
#include "core/kick_params.h"
#include "core/master/master_settings.h"
#include "core/release_curve.h"
#include "core/sample.h"

namespace bd {

enum class GlideMode { off, legato, always };
enum class PlayStyle { trigger, note };  // owner update U1: trigger = the key sets the pitch, the whole take plays, release ignored, glide works

const char* toString(GlideMode m) noexcept;   // "off" | "legato" | "always"
const char* toString(PlayStyle s) noexcept;   // "trigger" | "note"

// dirt.fine of the spec: a missing key follows the character's default (dSet, synth-dirt.html:182).
struct DirtFineSpec {
    std::optional<double> tone, bite, bias, breakup, sub;
    bool operator==(const DirtFineSpec&) const = default;
};

struct SoundSpec {
    int version = 2;
    std::vector<Dot> pitch;  // 2..8 dots; v = Hz
    std::vector<Dot> amp;    // 2..8 dots; v = gain; the last dot time is the drawn end Eo
    int ampHold = -1;        // index of the hold (sustain) dot in amp, 1..n-1 (the last dot too); -1 = no mark (the old holdPoint rule)
    struct Release {
        enum class Mode { curve, time } mode = Mode::curve;  // curve: the drawn tail; time: a fade of ms with the shape c
        double ms = 100;  // 0..2000
        double c = -0.3;  // -1..1; with pts: the bend of the first segment (key up -> pts[0])
        // Step 5: optional extra points on the time release (release_curve.h), normalised. JSON "pts": [[u, k, c], ...]
        // inside "release", written only when not empty (a spec without points prints as before, byte for byte).
        std::vector<RelPt> pts;
        bool operator==(const Release&) const = default;
    } release;
    // The layer (PLAN 3.1): a noise burst and a hit (a synth click or a sample) played with the body. Ranges are the ones of
    // kick.js SCHEMA (:83-116); level 0 of the noise and source off of the hit = the layer is off. Noise seed is fixed 1.
    struct Layer {
        struct Noise {
            double level = 0;  // 0..3
            NoiseType type = NoiseType::Bp;
            double freq = 3000, freqEnd = 3000;  // Hz 20..20000
            double sweep = 30;                   // ms 0..2000
            double q = 0.8;                      // 0.3..12
            double attack = 0.5;                 // ms 0..200
            double hold = 0;                     // ms 0..2000
            double decay = 40;                   // ms 1..3000
            // PLAN v3.1 C1/C8: short = the burst of its own envelope (as before), note = the noise for the whole note. Stored
            // here; the render reads it in W3-B. JSON "len": "short" | "note", written only when note.
            enum class Len { short_, note } len = Len::short_;
        } noise;
        struct Hit {
            enum class Source { off, click, sample } source = Source::off;  // sample with a null pointer = a silent hit
            double level = 0.4;                                              // 0..1.5
            double offset = 0;                                               // ms 0..20
            double hp = 20;                                                  // Hz 20..5000
            double lp = 20000;  // Hz 200..20000, the high cut of the tick; plugin path only; 20000 = off; written when != 20000
            struct Click {
                double noise = 0.5, blip = 0.5;  // 0..1
                double decay = 6;                // ms 0.5..60
                double tone = 4000;              // Hz 200..16000
                double pitch = 1500;             // Hz 100..5000
            } click;
            bool follow = false;                                             // the sample is resampled by 2^(semi/12) per note
            std::shared_ptr<const LayerSample> sample;  // shared between copies of the spec, never deep copied
        } hit;
    } layer;
    // The plugin path (PLAN v3.1 C1). present = the levels of the five lanes come from here (buildKick); absent = the page path,
    // bit for bit as before (golden, page presets, factory808()). Gain of a lane: g = (on && db > -60) ? 10^(db/20) : 0.
    struct Mix {
        struct Lane {
            double db = 0;   // -60..12 (-60 = off)
            bool on = true;
            bool operator==(const Lane&) const = default;
        };
        struct SampleLane : Lane {
            double offset = 0;  // ms 0..20
            double hp = 20;     // Hz 20..5000
            double lp = 20000;  // Hz 200..20000 (20000 = off)
            bool operator==(const SampleLane&) const = default;
        };
        bool present = false;
        Lane body{0, true};
        Lane hit{-8, false};  // the tick: the synth click of layer.hit.click (offset, hp, lp of layer.hit)
        SampleLane sample{{-8, false}};  // the sample of layer.hit.sample (follow of layer.hit)
        Lane noise{-6, false};  // the noise of layer.noise
        Lane sub{-6, true};     // not multiplied by the body level (the page path multiplies)
        bool operator==(const Mix&) const = default;
    } mix;
    double length = 1200;    // ms 30..3000 (the render length before U2, see applyLength)
    Wave wave = Wave::Sine;
    double bend = 0;         // -1..1, the bend of the wave (PLAN v3.1 C7, rendered in W3-B); top key "bend", written when != 0
    int env = 0;             // >= 1: the amp envelope of the new format (plugin only; PLAN v3.1 C2); top key "env", written when != 0
    struct Sub {
        bool on = true;
        double db = -6;  // -36..0
        int octave = 0;  // 0, -1, -2
    } sub;
    struct Dirt {
        double amount = 0;  // 0..1
        dirt::Character character = dirt::Character::Torn;
        std::optional<DirtFineSpec> fine;  // nullopt = the character's defaults
    } dirt;
    struct Glide {
        GlideMode mode = GlideMode::legato;
        double ms = 90;  // 0..1000
        bool sync = false;  // true: the glide time is the note value at the host tempo, ms is not used
        int note = 10;      // 0..12, index in core/voice/glide_sync.h; 10 = 1/16
    } glide;
    bd::master::MasterSettings master;  // affects takes (the master chain, rendered offline)
    double outDb = 0;                      // -24..6; does not affect takes
    PlayStyle playStyle = PlayStyle::note;  // does not affect takes
};

const char* toString(SoundSpec::Release::Mode m) noexcept;  // "curve" | "time"
const char* toString(SoundSpec::Layer::Hit::Source s) noexcept;  // "off" | "click" | "sample"
const char* toString(SoundSpec::Layer::Noise::Len l) noexcept;    // "short" | "note"

// g = (on && db > -60) ? 10^(db/20) : 0 (PLAN v3.1 C1)
double laneGain(const SoundSpec::Mix::Lane& lane);

// The mix of the page settings of spec, "as it sounded" (PLAN v2 C1 without attack/startMs): present; body {0, on}; hit {db =
// layer.hit.level > 0 ? 20 log10(level) : -8, on = source click && level > 0}; sample {the same db, on = source sample && level
// > 0, offset/hp = layer.hit.offset/hp, lp 20000}; noise {db = layer.noise.level > 0 ? 20 log10(level) : -6, on = level > 0};
// sub {sub.db, sub.on}. dB clamped to -60..12. buildKick of spec with this mix = the page path except the 0.5 ms fade-in.
SoundSpec::Mix mixFromLegacy(const SoundSpec& spec);

// synth-dirt.html:156-160 and the page start state: the 808 as step 2 played it: version 1, no hold mark, release curve.
SoundSpec legacy808();

// The factory sound of the plugin (owner 2026-12-06): legacy808() + version 2 + the hold mark on amp dot 1 (t 200, g 0.9) + the
// release in time mode (100 ms, c -0.3). Its hold point stays 200, so its takes are the takes of legacy808().
SoundSpec factory808();

// JSON <-> SoundSpec. fromJson is tolerant: a missing or wrong-typed key takes the legacy value (legacy808(), NOT
// factory808(): an old spec or a page preset loads and plays as in step 2), numbers are clamped to their ranges, dots are
// clamped (t 0..3000, f 20..5000, g 0..1, c -1..1), stably sorted by t, cut to 8, the first dot gets t = 0; fewer than 2
// valid dots = the legacy curve. An amp dot may carry "hold": true: after cleaning the first flagged dot with index
// 1..n-1 (the last dot may be the sustain, PLAN v3.1 C2) is the hold dot, other flags are dropped. "release": {mode curve|time (unknown = curve), ms 0..2000, c -1..1}.
// "layer": {noise {level, type lp|bp|hp, freq, freqEnd, sweep, q, attack, hold, decay}, hit {source off|click|sample, level,
// offset, hp, click {noise, blip, decay, tone, pitch}, sample null | {name, sr, b64}}}: numbers clamped to the kick.js ranges,
// an unknown type or source takes the default, a sample goes through makeSample(sr, b64, name, kMaxSampleFrames) (invalid = null).
// Plugin keys (PLAN v3.1 C1): "mix" {body, hit, noise, sub: {db -60..12, on}, sample: {db, on, offset 0..20, hp 20..5000, lp
// 200..20000}} (an object = present; a missing lane or key takes the default), layer.hit.lp 200..20000, layer.noise.len
// short|note, top "bend" -1..1, top "env" 0..1000000 (rounded).
// toJson writes every key ("hold": true only on the marked dot, the whole layer always, the sample as {name, sr: srcSr, b64}
// or null) except the plugin keys at their defaults: "mix" only when present (after "layer"), hit "lp" when != 20000 (after
// "hp"), noise "len" when note (last), "env" when != 0 (after "release"), "bend" when != 0 (after "wave"). A spec without them
// writes the text of before; the canonical text is json::write(toJson(spec)). With sampleAsHash the sample is written as {name, hash (16 lower
// case hex), n (frames of pcm)} instead: only for cache keys, fromJson does not read that form.
SoundSpec fromJson(const json::Value& raw);
json::Value toJson(const SoundSpec& spec, bool sampleAsHash = false);

// U2 (PLAN 12): the trim keeps the tail. Pure: spec is not changed.
struct LengthResult {
    std::vector<Dot> pitch;
    std::vector<Dot> amp;
    int ampHold = -1;   // = spec.ampHold (amp dots are only moved, never added or removed)
    double length = 0;  // the render length Lc (ms)
};
// ref/js/takes.js applyLength. L is clamped to 30..3000. Eo = last amp dot time, A = time of the loudest amp dot (the
// first one if tied). L >= Eo: curves unchanged, length L. L < Eo: Lc = max(L, A + 10) (at most Eo); amp dots after A are
// squeezed towards A by (Lc - A) / (Eo - A), curvatures kept; pitch dots are not moved, the pitch curve is cut at Lc.
LengthResult applyLength(const SoundSpec& spec, double L);

// The render length of the spec: applyLength(spec, spec.length).length. (The page: min(length, TF); see U2.)
double effectiveLength(const SoundSpec& spec);

// ref/js/takes.js fromSpec(spec).K = baseKick(applyLength(spec)) + applySound (synth-dirt.html:161-177): defaults, the
// curves, length = Lc, tune free, shape 0.2, click none with level 0, sub 0, drive 0, out.gain -1.2, then body.wave,
// sub.follow true, sub.amp body, sub.octave, sub.level = clamp(body.level * 10^(db/20), 0, 1) when the sub is on.
// U3: out.gain stays -1.2 (the page added +2 dB with the sub on; the sub now goes straight to the output instead).
// Step 3 (PLAN 3.6, takes.js applyLayer): the layer on the params, noise = layer.noise with seed 1; hit off -> click none,
// level 0 (as before); click -> the synth click; sample -> click Captured sharing spec.layer.hit.sample (none when null).
// The result is normalized.
// With spec.mix.present (the plugin path, PLAN v3.1 C1) the result has mixed = true and, after normalize (the gains may pass its
// clamps): body.level = g(body); the tick = synth click of layer.hit (click, offset, hp, lp) with level g(hit) when > 0, else
// none; the sample lane = {g(sample), mix.sample offset/hp/lp, layer.hit.sample (resampled per note as below)} when the sample
// is loaded; noise.level = g(noise); sub.level = g(sub) (not times the body level); body.fadeIn = max(fadeIn, 0.5).
// layer.hit.source/level, layer.noise.level and sub.on/db are not read then.
KickParams buildKick(const SoundSpec& spec);
// PLAN 4.1: the same for the note semi. With layer.hit.follow, a sample source and semi != 0 the captured click is a private
// copy of the sample resampled by 2^(semi/12) with resampleJs (pitch up = shorter), cut to the sound length; the shared sample
// is not touched. semi 0 or follow off = buildKick(spec) bit for bit. Runs on the worker only (the resample allocates).
KickParams buildKick(const SoundSpec& spec, int semi);

// dSet (synth-dirt.html:182): normalized dirt settings of the spec (amount, character, fine overrides, seed 7).
dirt::DirtParams dirtSet(const SoundSpec& spec);

}  // namespace bd
