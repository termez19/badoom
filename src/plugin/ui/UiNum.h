#pragma once

// Small number helpers shared by the panels: one copy instead of one per .cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include <juce_core/juce_core.h>

#include "core/jsmath.h"

namespace bd::plugin::ui
{

// Math.round of the JS reference (bd::jsRound in core/jsmath.h).
using ::bd::jsRound;

// min(hi, max(lo, v)): lo first, hi second, as in the reference clamp.
inline double clampD (double v, double lo, double hi) { return std::min (hi, std::max (lo, v)); }

// Shared rounding, text and cache-key helpers of the panels. Each replaces the copies named in its comment (the
// copies go away when the panels move to this header, step 6 W2/W3). Message thread only.
namespace num
{

// A tap is a press that moved less than this many px (S:1415). Replaces MixStrip::tapPx (MixStrip.h:34) and
// IconControl::tapPx (IconControl.h:87), both compared with '<'. NOT PanelWave.cpp:425 (3.0f, '>'): another rule.
inline constexpr int kTapPx = 4;

// Round to one decimal like Math.round(v * 10) / 10. Replaces round1 of PanelClip.cpp:28 and PanelWave.cpp:55.
inline double round1 (double v) noexcept { return jsRound (v * 10.0) / 10.0; }

// '3k', '1.2k', '850' (kSuffix true) or '3', '1.2', '850' (false: the 'k' is left to the caller). A whole number of
// thousands has no decimal. Replaces hzK of PanelLayer.cpp:77 (kSuffix true) and LayerNoise.cpp:44 (kSuffix false).
// NOT PanelWide::hzK (PanelWide.cpp:96): it prints '8.0k' and '12k' (toFixed), another output.
inline juce::String hzText (double hz, bool kSuffix)
{
    if (hz >= 1000.0)
    {
        const double k = hz / 1000.0;
        const juce::String s = std::fmod (k, 1.0) != 0.0 ? juce::String (k, 1) : juce::String (static_cast<int> (k));
        return kSuffix ? s + "k" : s;
    }
    return juce::String (static_cast<int> (jsRound (hz)));
}

// '3.5 ms' below 10 ms, '120 ms' from 10 ms. Replaces msText of LayerNoise.cpp:54 and PanelLayer.cpp:87.
inline juce::String msText (double ms) { return juce::String (ms, ms < 10.0 ? 1 : 0) + " ms"; }

// Cache keys: FNV-1a style hash over the bytes of the values. The seed is NOT the classic FNV offset basis; the value
// is kept as the copies had it (a key is only compared inside one process, so it has no effect on pixels).
inline constexpr std::uint64_t kKeySeed = 1469598103934665603ull;
inline constexpr std::uint64_t kKeyPrime = 1099511628211ull;

// One step: (h ^ v) * prime. v is a whole word (a quantised value, a mode, a bit pattern). Replaces mixKey (h, v) of
// PanelDirt.cpp:24 and PanelGlide.cpp:21 and the step of LayerSample.cpp:57. Callers that quantise, as LayerSample
// does with llround (d * 1000.0), quantise themselves and pass the integer here.
inline constexpr std::uint64_t cacheKeyStep (std::uint64_t h, std::uint64_t v) noexcept { return (h ^ v) * kKeyPrime; }

// Key of a list of doubles: kKeySeed, then per value the step over the bits of the double and h ^= h >> 29.
// Replaces mixKey of LayerNoise.cpp:92, PanelLayer.cpp:63 and PanelFilter.cpp:49.
inline std::uint64_t cacheKey (std::initializer_list<double> values) noexcept
{
    std::uint64_t h = kKeySeed;
    for (double v : values)
    {
        std::uint64_t b = 0;
        std::memcpy (&b, &v, sizeof b);
        h = cacheKeyStep (h, b);
        h ^= h >> 29;
    }
    return h;
}

// The same without the final shift of each value. Replaces keyOf of PanelClip.cpp:31 and PanelWave.cpp:63, which
// have no 'h ^= h >> 29'. Kept apart so the key values stay equal to the old ones.
inline std::uint64_t cacheKeyPlain (std::initializer_list<double> values) noexcept
{
    std::uint64_t h = kKeySeed;
    for (double v : values)
    {
        std::uint64_t b = 0;
        std::memcpy (&b, &v, sizeof b);
        h = cacheKeyStep (h, b);
    }
    return h;
}

} // namespace num

} // namespace bd::plugin::ui
