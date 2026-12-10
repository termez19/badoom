// Glide time tied to the tempo: the glide is either in ms or a note value (a fraction of a beat at the host tempo;
// without a host tempo, 120 BPM). Pure math, no JUCE. The index order is stable: presets and state store the label.
#pragma once

#include <algorithm>
#include <cmath>
#include <string_view>

namespace bd {

constexpr int kGlideNoteCount = 13;
constexpr int kGlideNoteDefault = 10;  // 1/16

namespace glide_sync_detail {
struct Note {
    const char* label;
    double beats;  // a quarter note is one beat
};
inline constexpr Note kNotes[kGlideNoteCount] = {
    {"1 bar", 4.0},        {"1/2", 2.0},         {"1/2.", 3.0},          {"1/2T", 4.0 / 3.0}, {"1/4", 1.0},
    {"1/4.", 1.5},         {"1/4T", 2.0 / 3.0},  {"1/8", 0.5},           {"1/8.", 0.75},      {"1/8T", 1.0 / 3.0},
    {"1/16", 0.25},        {"1/16.", 0.375},     {"1/16T", 1.0 / 6.0},
};
}  // namespace glide_sync_detail

// The host tempo if it is there and sane (10..1000), else 120.
inline double sanitizeBpm(double bpm, bool has) noexcept {
    if (has && std::isfinite(bpm) && bpm >= 10.0 && bpm <= 1000.0) return bpm;
    return 120.0;
}

// Duration of a note value in ms; idx is clamped to 0..12.
inline double glideNoteMs(int idx, double bpm) noexcept {
    const int i = std::clamp(idx, 0, kGlideNoteCount - 1);
    return glide_sync_detail::kNotes[i].beats * 60000.0 / sanitizeBpm(bpm, true);
}

inline double effectiveGlideMs(bool sync, int note, double glideMs, double bpm) noexcept {
    return sync ? glideNoteMs(note, bpm) : glideMs;
}

inline const char* glideNoteLabel(int idx) noexcept {
    return glide_sync_detail::kNotes[std::clamp(idx, 0, kGlideNoteCount - 1)].label;
}

// Unknown label gives the default (1/16).
inline int glideNoteFromLabel(std::string_view label) noexcept {
    for (int i = 0; i < kGlideNoteCount; ++i)
        if (label == glide_sync_detail::kNotes[i].label) return i;
    return kGlideNoteDefault;
}

}  // namespace bd
