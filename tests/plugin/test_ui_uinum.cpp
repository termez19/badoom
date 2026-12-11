// ui::num (UiNum.h) and the shared Theme.h helpers against copies of the code they replace.
// The copies below are the old panel code, kept here verbatim (file:line of the original in each comment).

#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <random>

#include <catch2/catch_test_macros.hpp>

#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

using namespace bd::plugin::ui;

namespace
{
    using bd::jsRound;

    // PanelLayer.cpp:77 (with 'k').
    juce::String oldHzKLayer (double f)
    {
        if (f >= 1000.0)
        {
            const double k = f / 1000.0;
            return (std::fmod (k, 1.0) != 0.0 ? juce::String (k, 1) : juce::String (static_cast<int> (k))) + "k";
        }
        return juce::String (static_cast<int> (jsRound (f)));
    }

    // LayerNoise.cpp:44 (no 'k').
    juce::String oldHzKNoise (double f)
    {
        if (f >= 1000.0)
        {
            const double k = f / 1000.0;
            return std::fmod (k, 1.0) != 0.0 ? juce::String (k, 1) : juce::String (static_cast<int> (k));
        }
        return juce::String (static_cast<int> (jsRound (f)));
    }

    // LayerNoise.cpp:54 = PanelLayer.cpp:87.
    juce::String oldMsText (double ms) { return juce::String (ms, ms < 10.0 ? 1 : 0) + " ms"; }

    // PanelClip.cpp:28 = PanelWave.cpp:55.
    double oldRound1 (double v) noexcept { return jsRound (v * 10.0) / 10.0; }

    // LayerNoise.cpp:92 = PanelLayer.cpp:63 = PanelFilter.cpp:49.
    std::uint64_t oldMixKey (std::initializer_list<double> values)
    {
        std::uint64_t h = 1469598103934665603ull;
        for (double v : values)
        {
            std::uint64_t b = 0;
            std::memcpy (&b, &v, sizeof b);
            h = (h ^ b) * 1099511628211ull;
            h ^= h >> 29;
        }
        return h;
    }

    // PanelClip.cpp:31 = PanelWave.cpp:63.
    std::uint64_t oldKeyOf (std::initializer_list<double> values) noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const double v : values)
        {
            std::uint64_t bits = 0;
            std::memcpy (&bits, &v, sizeof bits);
            h = (h ^ bits) * 1099511628211ull;
        }
        return h;
    }

    // PanelDirt.cpp:24 = PanelGlide.cpp:21.
    std::uint64_t oldStep (std::uint64_t h, std::uint64_t v) noexcept { return (h ^ v) * 0x100000001b3ull; }

    // LayerSample.cpp:57 (the caller quantises with llround).
    std::uint64_t oldSampleKey (std::initializer_list<double> v)
    {
        std::uint64_t h = 1469598103934665603ull;
        for (double d : v)
        {
            const auto q = static_cast<std::uint64_t> (static_cast<std::int64_t> (std::llround (d * 1000.0)));
            h = (h ^ q) * 1099511628211ull;
        }
        return h;
    }
}

TEST_CASE ("uinum: hzText equals both old hzK on the whole Hz range", "[uinum]")
{
    long bad = 0;
    for (long i = 0; i <= 399600; ++i)   // 20 .. 20000 Hz, step 0.05
    {
        const double hz = 20.0 + static_cast<double> (i) * 0.05;
        if (num::hzText (hz, true) != oldHzKLayer (hz)
            || num::hzText (hz, false) != oldHzKNoise (hz))
            ++bad;
    }
    // negative and edge values (a text of a frequency never goes below 0, but the function must still agree)
    for (double hz : { -1000.0, -20.0, -0.4, -0.5, 0.0, 0.5, 999.4, 999.5, 999.9, 1000.0, 1050.0, 1049.9, 1500.0, 9999.0,
                       10000.0, 12345.6, 20000.0, 24000.0 })
        if (num::hzText (hz, true) != oldHzKLayer (hz) || num::hzText (hz, false) != oldHzKNoise (hz))
            ++bad;
    CHECK (bad == 0);
    CHECK (num::hzText (1500, true) == "1.5k");
    CHECK (num::hzText (3000, true) == "3k");
    CHECK (num::hzText (850, true) == "850");
    CHECK (num::hzText (1500, false) == "1.5");
}

TEST_CASE ("uinum: msText equals the old msText", "[uinum]")
{
    long bad = 0;
    for (long i = -10000; i <= 600000; ++i)   // -100 .. 6000 ms, step 0.01
    {
        const double ms = static_cast<double> (i) * 0.01;
        if (num::msText (ms) != oldMsText (ms))
            ++bad;
    }
    CHECK (bad == 0);
    CHECK (num::msText (3.5) == "3.5 ms");
    CHECK (num::msText (120.0) == "120 ms");
}

TEST_CASE ("uinum: round1 equals the old round1", "[uinum]")
{
    long bad = 0;
    for (long i = -50000; i <= 600000; ++i)
    {
        const double v = static_cast<double> (i) * 0.01;
        const double a = num::round1 (v), b = oldRound1 (v);
        if (std::memcmp (&a, &b, sizeof a) != 0)
            ++bad;
    }
    for (double v : { 0.05, 0.15, 0.25, 0.35, -0.05, -0.15, 2.675, 1.005 })
    {
        const double a = num::round1 (v), b = oldRound1 (v);
        if (std::memcmp (&a, &b, sizeof a) != 0)
            ++bad;
    }
    CHECK (bad == 0);
}

TEST_CASE ("uinum: cache keys equal the old keys on 1000 random sets", "[uinum]")
{
    std::mt19937_64 rng (20261210u);
    std::uniform_real_distribution<double> dist (-20000.0, 20000.0);
    std::uniform_int_distribution<int> count (1, 5);

    long bad = 0;
    for (int n = 0; n < 1000; ++n)
    {
        double v[5];
        for (double& x : v)
            x = dist (rng);
        if (n % 7 == 0)
            v[0] = std::round (v[0]);          // whole numbers and flags, as the panels pass them
        if (n % 11 == 0)
            v[1] = n % 2 ? 1.0 : 0.0;

        std::uint64_t a = 0, b = 0, c = 0, d = 0;
        switch (count (rng))
        {
            case 1: a = num::cacheKey ({ v[0] });                       b = oldMixKey ({ v[0] });
                    c = num::cacheKeyPlain ({ v[0] });                  d = oldKeyOf ({ v[0] }); break;
            case 2: a = num::cacheKey ({ v[0], v[1] });                 b = oldMixKey ({ v[0], v[1] });
                    c = num::cacheKeyPlain ({ v[0], v[1] });            d = oldKeyOf ({ v[0], v[1] }); break;
            case 3: a = num::cacheKey ({ v[0], v[1], v[2] });           b = oldMixKey ({ v[0], v[1], v[2] });
                    c = num::cacheKeyPlain ({ v[0], v[1], v[2] });      d = oldKeyOf ({ v[0], v[1], v[2] }); break;
            case 4: a = num::cacheKey ({ v[0], v[1], v[2], v[3] });     b = oldMixKey ({ v[0], v[1], v[2], v[3] });
                    c = num::cacheKeyPlain ({ v[0], v[1], v[2], v[3] }); d = oldKeyOf ({ v[0], v[1], v[2], v[3] }); break;
            default: a = num::cacheKey ({ v[0], v[1], v[2], v[3], v[4] });  b = oldMixKey ({ v[0], v[1], v[2], v[3], v[4] });
                     c = num::cacheKeyPlain ({ v[0], v[1], v[2], v[3], v[4] }); d = oldKeyOf ({ v[0], v[1], v[2], v[3], v[4] }); break;
        }
        if (a != b || c != d)
            ++bad;

        // the step: Dirt / Glide chain and the LayerSample quantised key
        const std::uint64_t w = rng();
        if (num::cacheKeyStep (0x51ed270bull, w) != oldStep (0x51ed270bull, w))
            ++bad;
        std::uint64_t h = num::kKeySeed;
        for (int i = 0; i < 3; ++i)
            h = num::cacheKeyStep (h, static_cast<std::uint64_t> (static_cast<std::int64_t> (std::llround (v[i] * 1000.0))));
        if (h != oldSampleKey ({ v[0], v[1], v[2] }))
            ++bad;
    }
    CHECK (bad == 0);
    CHECK (num::cacheKey ({}) == num::kKeySeed);
    CHECK (num::cacheKey ({ 1.0 }) != num::cacheKey ({ 2.0 }));
    CHECK (num::kKeySeed == 1469598103934665603ull);
    CHECK (num::kTapPx == 4);
}

TEST_CASE ("uinum: modeNameFont equals the old nameFont", "[uinum]")
{
    // ModeRow.cpp:16 = PanelDirt.cpp:20
    const juce::Font old = mono (11.0f).withExtraKerningFactor (0.06f);
    const juce::Font now = modeNameFont();
    CHECK (now.getHeight() == old.getHeight());
    CHECK (now.getExtraKerningFactor() == old.getExtraKerningFactor());
    CHECK (now.getExtraKerningFactor() == 0.06f);
    CHECK (now.getTypefaceName() == old.getTypefaceName());
    CHECK (now == old);
}

TEST_CASE ("uinum: new grey names keep the old literals", "[uinum]")
{
    CHECK (grey::axis == juce::Colour (0xff444444));
    CHECK (grey::offLine == juce::Colour (0xff5a5a5a));
    CHECK (grey::lineHi == juce::Colour (0xff3a3a3a));
    CHECK (grey::offHandle == juce::Colour (0xff6a6a6a));
}
