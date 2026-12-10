// Runs the VoiceEngine over a list of key events and returns the stereo output (a mono take gives R == L). Kept in its own file because
// core/voice/voice_engine.h and core/sound_spec.h both declare bd::GlideMode and bd::PlayStyle (a clash when both are
// included in one translation unit), so this header uses its own small enums and does not include sound_spec.h.
#pragma once

#include <vector>

#include "core/release_curve.h"
#include "core/take_source.h"

namespace bd::cli {

enum class RunGlide { Off, Legato, Always };
enum class RunStyle { Note, Trigger };

struct KeyEvent {
    double tMs = 0;
    int note = 0;
    bool on = true;
};

struct VoiceRunConfig {
    double sampleRate = 48000;
    RunGlide glide = RunGlide::Legato;
    double glideMs = 90;
    RunStyle style = RunStyle::Note;
    double totalMs = 1000;  // output length
    bool relTimeMode = false;  // the release of a note-style voice: false = the take's curve, true = a fade of relMs with the shape relC
    double relMs = 100;
    double relC = -0.3;
    std::vector<bd::RelPt> relPts;   // the extra points of the release (spec.release.pts); empty = the plain bend relC
    double ceiling = 0;     // linear master ceiling: the fade of a cut voice is ducked under it; 0 = none
};

struct VoiceRunOutput {
    std::vector<float> left, right;  // same length
};

// Events must be sorted by time. Offline: the source may render on acquire (SyncTakeSource).
VoiceRunOutput runVoice (TakeSource& source, const VoiceRunConfig& cfg, const std::vector<KeyEvent>& events);

}  // namespace bd::cli
