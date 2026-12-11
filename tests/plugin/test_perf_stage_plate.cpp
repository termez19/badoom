// Hidden perf case (tag [.perf][plate]): the frame of holding a dot in the StageEditor, the plate included. A dot of the amp
// envelope is taken and moved N times by a few pixels (the update path: model drag, states, the plate box); after each move
// the editor paints into an Image (paint, paintPlate). The CPU time of the thread (not the wall clock) per frame is printed
// as "plate_frame_ms" (best of 5 rounds of 200 frames). Run: badoom_plugin_tests "[plate][.perf]".
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"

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

TEST_CASE_METHOD (PluginTestFixture, "perf_stage_plate_frame", "[.perf][plate]")
{
    constexpr int kW = 1240, kH = 394, kFrames = 200, kRounds = 5;
    auto proc = makeProcessor();
    putStep4Default (*proc);
    juce::Component host;
    Animator anim { host };
    UiContext ctx { *proc, anim, [] {}, [] {} };
    StageView view { ctx };
    StageEditor ed { ctx };
    anim.setManualClock (true);
    view.onViewChanged = [&] (const bd::uimath::StageGeom& g, bool easing) { ed.setGeom (g, easing); };
    view.setSize (kW, kH);
    ed.setSize (kW, kH);
    ed.setStageView (&view);
    const auto spec = proc->currentSpec();
    view.setCurves (spec);
    view.setLength (spec.length);
    view.setTrigger (ed.model().trigger());
    for (int i = 0; i < 30; ++i)
        anim.tickForTest (16.0);
    ed.setGeom (view.geom());

    const auto q = ed.model().dotPos (CurveEdit::Env::amp, 2);
    const juce::Point<float> p { static_cast<float> (q.x), static_cast<float> (q.y) };
    const auto ev = [&] (juce::Point<float> at, bool drag)
    {
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &ed,
                                 &ed, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 1, drag);
    };
    ed.mouseMove (ev (p, false));
    ed.mouseDown (ev (p, false));

    juce::Image img (juce::Image::ARGB, kW, kH, true);
    double best = 1e30;
    for (int r = 0; r < kRounds; ++r)
    {
        const double t0 = threadCpuMs();
        for (int i = 0; i < kFrames; ++i)
        {
            const float d = static_cast<float> (i % 7) * 0.5f;
            ed.mouseDrag (ev (p + juce::Point<float> (-d, -d), true));
            juce::Graphics g (img);
            ed.paint (g);
        }
        best = std::min (best, (threadCpuMs() - t0) / kFrames);
    }
    REQUIRE (! ed.plate().empty());   // the plate was on while the dot was held
    ed.mouseUp (ev (p, false));
    std::printf ("plate_frame_ms %.4f (best of %d rounds of %d frames, thread cpu)\n", best, kRounds, kFrames);
}
