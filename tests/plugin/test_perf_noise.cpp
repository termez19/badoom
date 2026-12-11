// Hidden perf case (tag [.perf][noisepaint]): the CPU time of the thread (not the wall clock) of the repaint of the noise
// tab of LAYERS (LayerNoise): both pictures (spectrum with the 161 points of the response, the burst in time) and the
// rows around them, painted into an Image at scale 2, N = 300 times with a sound spectrum set. The first paint (it bakes
// the neon glow of the curve) is not counted. Printed as "noise_paint_us" (microseconds per paint).
// Run: badoom_plugin_tests "[noisepaint][.perf]".
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/LayerNoise.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;

namespace
{
double threadCpuUs()
{
    timespec ts {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double> (ts.tv_sec) * 1e6 + static_cast<double> (ts.tv_nsec) * 1e-3;
}
}   // namespace

TEST_CASE ("perf_noise_paint", "[.perf][noisepaint]")
{
    auto proc = makeProcessor();
    setPlain (*proc, "noiseType", 1);
    setPlain (*proc, "noiseFreq", 2500);
    setPlain (*proc, "noiseFreqEnd", 1200);
    setPlain (*proc, "noiseQ", 1.5);
    setPlain (*proc, "mixNoiseOn", 1);
    juce::Component host;
    Animator anim { host };
    UiContext ctx { *proc, anim, [] {}, [] {} };
    LayerNoise tab (ctx);

    auto view = std::make_shared<bd::WaveView>();
    for (int i = 0; i < 161; ++i)
        view->specDb[static_cast<size_t> (i)] = static_cast<float> (-6.0 - 30.0 * std::pow (i / 160.0, 1.5) + 4.0 * std::sin (0.4 * i));
    auto& stem = view->stems[static_cast<size_t> (bd::WaveView::noise)];
    for (int i = 0; i < 500; ++i)
    {
        stem.topMs.push_back (0.8f * std::exp (-0.01f * static_cast<float> (i)));
        stem.botMs.push_back (-0.7f * std::exp (-0.01f * static_cast<float> (i)));
    }
    tab.setView (view);

    constexpr int kPaints = 300;
    const int w = LayerNoise::kWidth, h = LayerNoise::contentHeight();
    juce::Image img (juce::Image::ARGB, w * 2, h * 2, true, juce::NativeImageType());
    const auto paintOnce = [&] {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        tab.paintEntireComponent (g, true);
    };
    tab.setSize (w, h);
    paintOnce();   // the glow bake is not counted

    const double a = threadCpuUs();
    for (int i = 0; i < kPaints; ++i)
        paintOnce();
    const double us = (threadCpuUs() - a) / kPaints;
    REQUIRE (img.isValid());
    std::printf ("noise_paint_us %.3f (cpu per paint)\n", us);
}
