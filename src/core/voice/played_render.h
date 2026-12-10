// The played picture of the root note (PLAN v3.1 C6): the root take run offline through a VoiceEngine, as the plugin plays one
// press of the root key. Note style: the key goes down at 0 and up at th + platMs (0 for the plugin: no held stretch), then
// the release runs to exactly 0. Trigger style: the key does not matter, the release follows the sustain dot (C3,
// setTriggerRelease). L/R at 48 kHz, cut after the first sample of the silence (the last sample is 0).
// Worker / message thread only: it allocates (never call it on the audio thread). Pure C++ + std.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "core/release_curve.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace bd {

// How the root key is played for the picture.
struct PlayedOpts {
    PlayStyle style = PlayStyle::note;
    bool relTime = true;         // VoiceEngine::setRelease timeMode (the plugin plays the time release, PLAN C5 / W4-A)
    double relMs = 100;          // VoiceEngine::setRelease ms (the engine keeps it >= 0.5)
    double relC = -0.3;          // VoiceEngine::setRelease c
    bool triggerRelease = true;  // VoiceEngine::setTriggerRelease (the plugin: on for the trigger style)
    double platMs = 250;         // note style: the key goes up at th + platMs (the plugin plays 0: no held stretch, the release starts at the hold)
    std::vector<RelPt> relPts;   // the extra points of the release (VoiceEngine::setRelease p, n); empty = the plain bend relC
    bool operator==(const PlayedOpts&) const = default;
};

// The held stretch of the picture: 0 (owner v11c: the line goes attack -> hold, the key goes up at the hold, the release
// starts there in note style too). Kept for its callers; sustainLevel is ignored.
double playedPlatMs(double sustainLevel);

// The sustain level gs of spec at its hold point thMs: the marked hold dot's gain (ampHold, the sustain dot of the new
// envelope, PLAN C2); without a mark the amp curve at thMs (curveY bends, as the engine walks it), clamped 0..1.
double sustainLevelOf(const SoundSpec& spec, double thMs);

// The options of the plugin for spec (PLAN C5 / W4-A): its play style, the time release (spec.release ms and c), the
// trigger release on, platMs 0, relPts = spec.release.pts.
PlayedOpts playedOptsOf(const SoundSpec& spec, double thMs);

// A private copy of a take (every field but users, which starts at 0). NoteTake holds an atomic, so it has no copy constructor.
std::shared_ptr<const NoteTake> copyTake(const NoteTake& take);

struct Played {
    std::vector<float> L;   // 48 kHz, ends with exactly one 0 (the first silent sample after the sound)
    std::vector<float> R;   // empty when the take is mono (then R == L)
    int64_t keyUp = -1;     // the sample of the note-off event (note style), -1 = none (trigger)
    double endMs() const { return static_cast<double>(L.size()) / 48.0; }
};

// The root take played once (semi = take.semi on midi VoiceEngine::kRootNote + take.semi): VoiceEngine::prepare(48000, 512),
// setSource (a source that holds only this take), setPlayStyle / setRelease / setTriggerRelease from opts, glide off, no
// ceiling; note-on at sample 0, note-off at llround((take.th + opts.platMs) * 48) in note style; blocks of 512 until the engine
// is no longer active (at most 30 s). Bit for bit the output of that engine run.
Played renderPlayed(const NoteTake& take, const PlayedOpts& opts);

}  // namespace bd
