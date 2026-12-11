// Hidden perf cases (tag [.perf][glow]): the CPU time of the thread (not the wall clock) of the neon glow.
//  - perf_glow_bake: GlowCache::bake of a big wave-like path (1240 x 394 logical px, scale 2, kWaveRecipe), best of 30,
//    printed as "glow_bake_ms".
//  - perf_glow_cold_open: the first full paint of the editor 1280x896 at scale 2 (2560x1792 px) with a rendered root note,
//    best of 5 fresh editors, printed as "cold_open_ms".
// Run: badoom_plugin_tests "[glow][.perf]".
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/Glow.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;

namespace
{
double threadCpuMs()
{
    timespec ts {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double> (ts.tv_sec) * 1e3 + static_cast<double> (ts.tv_nsec) * 1e-6;
}

// A decaying zig-zag over the width of the stage, like the polyline of WaveLayer.
juce::Path wavePath (float w, float h, int points)
{
    juce::Path p;
    for (int i = 0; i < points; ++i)
    {
        const float t = static_cast<float> (i) / static_cast<float> (points - 1);
        const float amp = 0.45f * h * std::exp (-3.0f * t) * (0.6f + 0.4f * std::sin (97.0f * t));
        const float x = 20.0f + t * w;
        const float y = 0.5f * h + ((i & 1) ? amp : -amp) * std::sin (23.0f * t + 0.3f * static_cast<float> (i % 5));
        if (i == 0)
            p.startNewSubPath (x, y);
        else
            p.lineTo (x, y);
    }
    return p;
}
}   // namespace

TEST_CASE ("perf_glow_bake", "[.perf][glow]")
{
    const auto path = wavePath (1240.0f, 394.0f, 2400);
    const auto neon = juce::Colour::fromRGB (0x00, 0xff, 0xa2);
    constexpr int kRuns = 30;
    double best = 1e9;
    std::size_t sink = 0;
    for (int i = 0; i < kRuns; ++i)
    {
        const double a = threadCpuMs();
        const auto img = GlowCache::bake (path, neon, kWaveRecipe, 2.0f);
        best = std::min (best, threadCpuMs() - a);
        sink += img.bytes();
    }
    REQUIRE (sink > 0);
    std::printf ("glow_bake_ms %.3f\n", best);
}

TEST_CASE_METHOD (PluginTestFixture, "perf_glow_cold_open", "[.perf][glow]")
{
    constexpr int kRounds = 5;
    double best = 1e9;
    for (int r = 0; r < kRounds; ++r)
    {
        auto proc = makeProcessor();
        putStep4Default (*proc);
        REQUIRE (proc->takeStore().renderNow (0));
        proc->pollParams();
        auto ed = openEditorChecked<Editor> (*proc);
        proc->pollUiForTest();
        ed->settleViewsForTest();
        const int w = ed->getWidth(), h = ed->getHeight();
        const double a = threadCpuMs();
        const auto img = renderImage (*ed, w, h, 2.0f);
        best = std::min (best, threadCpuMs() - a);
        REQUIRE (img.isValid());
    }
    std::printf ("cold_open_ms %.3f\n", best);
}
