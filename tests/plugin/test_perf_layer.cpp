// Hidden perf case (tag [.perf][layertabs]): the repaint of the whole LAYERS panel, the tab bar (glyph svg paths) and the
// spectrum graph included. The panel is painted N times into an Image on each of its three tabs (tick, sample, noise);
// the CPU time of the thread (not the wall clock) per repaint is printed as "layer_paint_us" (best of 5 rounds).
// Run: badoom_plugin_tests "[layertabs]".
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;

namespace
{
double threadCpuMs()
{
    timespec ts {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double> (ts.tv_sec) * 1e3 + static_cast<double> (ts.tv_nsec) * 1e-6;
}
}   // namespace

TEST_CASE_METHOD (PluginTestFixture, "perf_layer_panel_paint", "[.perf][layertabs]")
{
    constexpr int kFramesPerTab = 100, kRounds = 5;
    auto proc = makeProcessor();
    juce::Component host;
    Animator anim { host };
    anim.setManualClock (true);
    UiContext ctx { *proc, anim, [] {}, [] {} };
    PanelLayer panel (ctx);
    const int w = panel.getWidth(), h = panel.getHeight();
    REQUIRE (w > 0);
    REQUIRE (h > 0);

    juce::Image img (juce::Image::ARGB, w, h, true);
    double best = 1e30;
    for (int r = 0; r < kRounds; ++r)
    {
        double cpu = 0.0;
        for (auto tab : { PanelLayer::tick, PanelLayer::sample, PanelLayer::noise })
        {
            panel.showTab (tab);
            const double t0 = threadCpuMs();
            for (int i = 0; i < kFramesPerTab; ++i)
            {
                juce::Graphics g (img);
                panel.paintEntireComponent (g, true);
            }
            cpu += threadCpuMs() - t0;
        }
        best = std::min (best, cpu * 1000.0 / (3 * kFramesPerTab));
    }
    std::printf ("layer_paint_us %.1f (best of %d rounds of %d repaints, thread cpu)\n", best, kRounds, 3 * kFramesPerTab);
}
