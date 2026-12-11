// Kick engine parameters: a typed mirror of the kick.js SCHEMA (kick.js:69-126, defaults :128-150,
// normalize :171-212). normalize() has the JS semantics exactly (see kick_params.cpp).
// The 'captured' click source holds a shared LayerSample (48 kHz pcm); normalize builds it with makeSample, render mixes it.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json.h"
#include "core/sample.h"

namespace bd {

enum class Wave { Sine, Triangle, Saw, Square };
enum class TuneMode { Free, Note };
enum class ClickSource { None, Synth, Captured };
enum class SubAmp { Body, Decay };
enum class DriveCharacter { Soft, Hard, Asym };
enum class NoiseType { Lp, Bp, Hp };

const char* toString(Wave w) noexcept;  // "sine" | "triangle" | "saw" | "square"
const char* toString(TuneMode m) noexcept;
const char* toString(ClickSource s) noexcept;
const char* toString(SubAmp a) noexcept;
const char* toString(DriveCharacter c) noexcept;
const char* toString(NoiseType t) noexcept;

// A breakpoint of a curve. Pitch: v = frequency in Hz (JSON key "f"); amp: v = gain (JSON key "g"). c = curvature -1..1.
struct Dot {
    double t = 0;  // ms
    double v = 0;
    double c = 0;
    bool operator==(const Dot&) const = default;
};

struct KickParams {
    std::string name = "Init";
    double length = 500;  // ms, 30..3000

    struct Body {
        double level = 1;
        Wave wave = Wave::Sine;
        double shape = 0;
        double phase = 90;  // deg 0..90
        bool invert = false;
        double fadeIn = 0;  // ms 0..3
        // The bend of the wave -1..1 (PLAN v3.1 C7, SoundSpec top "bend"): a sine or a triangle is phase-distorted
        // (dsp::waveBend), |bend| >= 0.99 plays the Saw; square and saw ignore it. 0 = the old wave bit for bit. Plugin path
        // only: not in toJson / normalize, renderK puts it back after normalize.
        double bend = 0;
        std::vector<Dot> pitch;  // 2..8 dots, sorted by t, pitch[0].t = 0, v = 20..5000 Hz
        std::vector<Dot> amp;    // 2..8 dots, v = 0..1
        struct Tune {
            TuneMode mode = TuneMode::Free;
            int note = 31;  // MIDI 12..60
            bool keytrack = true;
            std::optional<int> root;  // MIDI 12..60, nullopt = nearest note to the last pitch dot
        } tune;
    } body;

    struct Click {
        ClickSource source = ClickSource::Synth;
        double level = 0.4;
        double offset = 0;  // ms
        double hp = 20;     // Hz
        double lp = 20000;  // Hz; plugin path only (mixed), a 0.707 low-pass of the click when < 19000; not in toJson/normalize
        struct Synth {
            double noise = 0.5, blip = 0.5, decay = 6, tone = 4000, pitch = 1500;
        } synth;
        // Source Captured: the user sample (shared, never copied per render). Null in every other source.
        std::shared_ptr<const LayerSample> captured;
    } click;

    struct Sub {
        double level = 0;
        double decay = 400;  // ms
        int octave = 0;      // -2..0
        bool follow = false;
        SubAmp amp = SubAmp::Body;
    } sub;

    struct Drive {
        double amount = 0;
        DriveCharacter character = DriveCharacter::Soft;
        double mix = 1;
    } drive;

    struct Eq {
        struct Shelf { double f, g; };
        struct Bell { double f, g, q; };
        Shelf low{80, 0};
        Shelf high{6000, 0};
        Bell bell{400, 0, 1};
    } eq;

    struct Out {
        double gain = 0;  // dB
        bool limit = true;
        double ceiling = -0.3;  // dBFS
    } out;

    struct Noise {
        double level = 0;
        NoiseType type = NoiseType::Bp;
        double freq = 3000, freqEnd = 3000, sweep = 30, q = 0.8, attack = 0.5, hold = 0, decay = 40;
        int seed = 1;
        // The noise of the whole note (PLAN v3.1 C8, SoundSpec layer.noise.len "note"): its envelope is the body amp curve
        // (attack, hold, decay are not used) and its level is set by a calibration of the filter, not by the buffer. false =
        // the short grain bit for bit. Plugin path only: not in toJson / normalize, renderK puts it back after normalize.
        bool whole = false;
    } noise;

    struct Rumble {
        double level = 0, tone = 1.4, width = 1.3, delay = 40, attack = 60, hold = 0, decay = 600, drive = 0;
        int seed = 7;
    } rumble;

    // The plugin path (SoundSpec mix present, PLAN v3.1 C1). None of this is in toJson or normalize (the JS has no such
    // keys): a render through normalize(toJson(K)) must put these fields back after it (sound.cpp renderK). With mixed the
    // levels are the mix gains (body.level, click.level, sub.level, noise.level may be above the normalize clamps) and
    // body.fadeIn is at least 0.5 ms.
    bool mixed = false;
    // The sample lane, played together with the click (the tick): the code of the Captured click (post EQ, 48 kHz) on its
    // own params. level 0 or no sample = silent. Muted with the click (RenderOpts mute.click).
    struct Sample {
        double level = 0;
        double offset = 0;  // ms
        double hp = 20;     // Hz, a 0.707 high-pass when > 25
        double lp = 20000;  // Hz, a 0.707 low-pass when < 19000
        std::shared_ptr<const LayerSample> captured;  // shared, never copied per render
    } sample;
};

// kick.js:128-150
KickParams defaults();

// kick.js:171-212. raw: any JSON (not an object = all defaults). Deep merge onto defaults(), then clamps.
KickParams normalize(const json::Value& raw);

// Same keys and order as the JS normalized object (click.captured is null unless the source is captured: then {sr: srcSr, b64}). Numbers are plain doubles.
json::Value toJson(const KickParams& p);

// The shared tail of the dot cleaning (KickParams and SoundSpec): stable sort by t, cut to 8 dots, first dot at t = 0.
// The bool of each pair is the "hold" flag; it travels with its dot. holdOut (optional): the index of the first dot with the flag
// that is not the first dot, after the cut, or -1. tmp must not be empty.
std::vector<Dot> finishDots(std::vector<std::pair<Dot, bool>> tmp, int* holdOut = nullptr);

// The dots of a raw array (at least 2 items): each t clamped to 0..tMax, v (JSON key) to lo..hi, c to -1..1, then finishDots.
// readHold: also read "hold": true of each item (SoundSpec amp), else the flags are false.
std::vector<Dot> readDots(const json::Value& arr, std::string_view key, double lo, double hi, double tMax, bool readHold,
                          int* holdOut = nullptr);

// [{t, <key>, c}] in the JSON order; hold >= 0 adds "hold": true to that dot.
json::Value dotsJson(const std::vector<Dot>& dots, const char* key, int hold = -1);

}  // namespace bd
