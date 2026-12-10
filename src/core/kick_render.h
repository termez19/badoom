// Offline kick render: literal port of kick.js render() (kick.js:541-666) at 48 kHz.
// Input is a normalized KickParams (bd::normalize). The audio thread never calls this (it allocates).
#pragma once

#include <limits>
#include <optional>
#include <vector>

#include "core/kick_params.h"

namespace bd {

struct RenderOpts {
    struct Mute {
        bool body = false, click = false, sub = false, noise = false, rumble = false;
    };

    std::optional<int> midi;  // nullopt = JS midi == null (no keytrack)
    int oversample = 4;       // 1, 2 or 4 (anything else is 4)
    bool noLimit = false;
    bool noDrive = false;
    Mute mute;
    double maxMs = std::numeric_limits<double>::infinity();  // 0 counts as infinity, like `opts.maxMs || Infinity`
};

struct KickRender {
    std::vector<float> samples;  // lenS samples at 48 kHz
    std::vector<float> freq;     // body Hz per output sample
    std::vector<float> amp;      // body amp (times body.level) per output sample
    int clickEnd = 0;            // sample index where the click ends
};

// kick.js:541-666 (captured click included; without the layers / debugPhase hooks and opts.noCaptured).
KickRender render(const KickParams& normalized, const RenderOpts& opts = {});

}  // namespace bd
