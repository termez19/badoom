// W5-D: the WAVE panel as the "sculpt" (PLAN v3.1 sec. 1, C7, C10). The crest handle: sideways = waveBend 1 : 1 with the mouse
// (a quarter of the period = 1.0), up / down = the shape, a double-click = sine without lean, the saw is Wave::Saw shown as
// bend -1. The sub handle: sideways = subOct, up / down = mixSubDb, one history step. The panel fits the 382 x 380 slot.
#include <cmath>
#include <map>
#include <memory>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelWave.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
    struct GestureCount final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
    };

    struct Env
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        int begins = 0, ends = 0;
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };
        std::map<std::string, std::unique_ptr<GestureCount>> counts;

        void watch (const char* id)
        {
            auto c = std::make_unique<GestureCount>();
            proc->apvts.getParameter (id)->addListener (c.get());
            counts[id] = std::move (c);
        }
        ~Env()
        {
            for (auto& [id, c] : counts)
                proc->apvts.getParameter (id)->removeListener (c.get());
        }
        void expectGestures (int n, const char* id)
        {
            INFO (id);
            CHECK (counts[id]->begins == n);
            CHECK (counts[id]->ends == n);
        }
        double get (const char* id) { return getPlain (*proc, id); }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
    };

    PicHandle handleOf (PicCanvas& c, int id)
    {
        for (const auto& h : c.handles())
            if (h.id == id)
                return h;
        FAIL ("no handle " << id);
        return {};
    }

    juce::Point<float> at (const PicHandle& h) { return { h.x, h.y }; }

    juce::String plainText (const juce::String& marked) { return stripEmph (marked); }

    // A mouse event on the canvas of the panel (the panel listens to it).
    juce::MouseEvent mouseOn (PanelWave& p, juce::Point<float> pos, juce::Point<float> downPos, bool dragged)
    {
        auto& c = p.canvas();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c,
                                 juce::Time::getCurrentTime(), downPos, juce::Time::getCurrentTime(), 1, dragged);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_crest_pull_sideways_is_the_bend_one_to_one")
{
    using W = PanelWave;
    Env e;
    e.watch ("waveBend");
    e.watch ("wave");
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);

    const auto c = handleOf (cv, W::crest);
    CHECK (c.x == Approx (80.0f));   // a sine rests with the crest a quarter of the period in
    CHECK (c.y == Approx (26.0f));
    CHECK (c.main);
    CHECK (PicCanvas::axisOf (c) == HandleArt::Axis::xy);

    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (20.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (0.5).margin (0.002));   // 20 px = half of the quarter period (40 px)
    cv.move (at (c) + juce::Point<float> (30.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (0.75).margin (0.002));
    cv.move (at (c) + juce::Point<float> (10.0f, 0.0f), false);   // back: the same way
    CHECK (e.get ("waveBend") == Approx (0.25).margin (0.002));
    cv.move (at (c) + juce::Point<float> (-20.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (-0.5).margin (0.002));
    CHECK (e.get ("wave") == Approx (0.0));   // still a sine
    cv.release();
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    e.expectGestures (1, "waveBend");
    e.expectGestures (0, "wave");

    // the handle follows the bend: bend 0.5 = the crest at 3/8 of the period, -0.5 at 1/8
    CHECK (handleOf (cv, W::crest).x == Approx (40.0 + 160.0 * 0.125).margin (0.1));
    e.set ("waveBend", 1.0);
    CHECK (handleOf (cv, W::crest).x == Approx (40.0 + 80.0).margin (0.01));   // half a period
    e.set ("waveBend", -1.0);
    CHECK (handleOf (cv, W::crest).x == Approx (40.0).margin (0.01));          // at the start

    // Shift: a fifth of the way
    e.set ("waveBend", 0.0);
    cv.press (at (handleOf (cv, W::crest)));
    cv.move (at (handleOf (cv, W::crest)) + juce::Point<float> (40.0f, 0.0f), true);
    CHECK (e.get ("waveBend") == Approx (0.2).margin (0.002));
    cv.release();

    // a small pull stays at 0 (the dead zone), a long one stops at the ends
    e.set ("waveBend", 0.0);
    cv.press (at (handleOf (cv, W::crest)));
    cv.move (at (handleOf (cv, W::crest)) + juce::Point<float> (0.8f, 0.0f), false);   // 0.02
    CHECK (e.get ("waveBend") == 0.0);
    cv.move (at (handleOf (cv, W::crest)) + juce::Point<float> (500.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (1.0));
    cv.move ({ -900.0f, 26.0f }, false);
    CHECK (e.get ("waveBend") == Approx (-1.0));
    cv.release();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_crest_pull_up_down_is_the_shape")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);

    auto c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (0.0f, -10.0f), false);   // 10 px = 0.28: still a sine
    CHECK (e.get ("wave") == Approx (0.0));
    cv.move (at (c) + juce::Point<float> (0.0f, -20.0f), false);   // 0.56: a triangle
    CHECK (e.get ("wave") == Approx (1.0));
    cv.move (at (c) + juce::Point<float> (0.0f, 20.0f), false);    // the other way: a square
    CHECK (e.get ("wave") == Approx (3.0));
    cv.move (at (c), false);
    CHECK (e.get ("wave") == Approx (0.0));
    CHECK (e.get ("waveBend") == 0.0);   // nothing sideways: no lean
    cv.release();
    CHECK (e.begins == 1);

    // a triangle rests at the top of the axis: a short pull down gives a sine, up stays a triangle
    e.set ("wave", 1);
    c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (0.0f, -30.0f), false);
    CHECK (e.get ("wave") == Approx (1.0));
    cv.move (at (c) + juce::Point<float> (0.0f, 10.0f), false);   // the axis stopped at 1.0, 40 px down = -0.11: a sine
    CHECK (e.get ("wave") == Approx (0.0));
    cv.release();

    // a square rests at the bottom
    e.set ("wave", 3);
    c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (0.0f, -30.0f), false);   // -0.8 + 0.83 = 0.03: a sine
    CHECK (e.get ("wave") == Approx (0.0));
    cv.release();

    // up and sideways in one drag: two parameters, one host gesture each, one history step
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);
    Env f;
    f.watch ("wave");
    f.watch ("waveBend");
    W q (f.ctx);
    f.set ("wave", 0);
    f.set ("waveBend", 0.0);
    const int wb = f.counts["wave"]->begins, bb = f.counts["waveBend"]->begins;
    const auto c2 = handleOf (q.canvas(), W::crest);
    q.canvas().press (at (c2));
    q.canvas().move (at (c2) + juce::Point<float> (12.0f, -20.0f), false);
    q.canvas().move (at (c2) + juce::Point<float> (16.0f, -24.0f), false);
    q.canvas().release();
    CHECK (f.get ("wave") == Approx (1.0));
    CHECK (f.get ("waveBend") == Approx (0.4).margin (0.002));
    CHECK (f.begins == 1);
    CHECK (f.ends == 1);
    CHECK (f.counts["wave"]->begins == wb + 1);
    CHECK (f.counts["wave"]->ends == wb + 1);
    CHECK (f.counts["waveBend"]->begins == bb + 1);
    CHECK (f.counts["waveBend"]->ends == bb + 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_saw_button_is_the_saw_and_shows_bend_minus_one")
{
    using W = PanelWave;
    Env e;
    e.watch ("wave");
    e.watch ("waveBend");
    W p (e.ctx);

    p.modes().click (2);
    CHECK (e.get ("wave") == Approx (2.0));          // Wave::Saw
    CHECK (e.get ("waveBend") == Approx (-1.0));
    CHECK (p.bendShown() == Approx (-1.0));
    CHECK (handleOf (p.canvas(), W::crest).x == Approx (40.0f));   // the crest at the start of the period
    CHECK (plainText (p.readout()).startsWith ("saw   lean 100% l"));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    e.expectGestures (1, "wave");
    e.expectGestures (1, "waveBend");
    CHECK (p.modes().selected() == 2);

    // a saw from the host with any bend: the panel shows -1
    e.set ("waveBend", 0.3);
    CHECK (p.bendShown() == Approx (-1.0));
    CHECK (handleOf (p.canvas(), W::crest).x == Approx (40.0f));

    // the other shapes start straight
    p.modes().click (1);
    CHECK (e.get ("wave") == Approx (1.0));
    CHECK (e.get ("waveBend") == Approx (0.0));
    CHECK (p.bendShown() == Approx (0.0));
    p.modes().click (3);
    CHECK (e.get ("wave") == Approx (3.0));
    p.modes().click (0);
    CHECK (e.get ("wave") == Approx (0.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_pulling_to_the_left_end_makes_the_saw_and_back")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);

    auto c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (-40.0f, 0.0f), false);   // the whole quarter period to the left: bend -1
    CHECK (e.get ("waveBend") == Approx (-1.0));
    CHECK (e.get ("wave") == Approx (2.0));                        // Wave::Saw
    cv.release();

    // pulled again from the saw: it starts as a sine with bend -1 and follows the mouse
    c = handleOf (cv, W::crest);
    CHECK (c.x == Approx (40.0f));
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (20.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (-0.5).margin (0.002));
    CHECK (e.get ("wave") == Approx (0.0));
    cv.release();

    // a triangle at bend -1 is the saw too; a square never is
    e.set ("wave", 3);
    e.set ("waveBend", 0.0);
    c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (-60.0f, 0.0f), false);
    CHECK (e.get ("waveBend") == Approx (-1.0));
    CHECK (e.get ("wave") == Approx (3.0));
    cv.release();
    CHECK (plainText (p.readout()).startsWith ("square   sub"));   // no lean on a square
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_crest_double_click_is_sine_without_lean")
{
    using W = PanelWave;
    Env e;
    e.watch ("wave");
    e.watch ("waveBend");
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 1);
    e.set ("waveBend", 0.6);
    const int wb = e.counts["wave"]->begins, bb = e.counts["waveBend"]->begins;
    e.begins = e.ends = 0;

    cv.doubleClick (at (handleOf (cv, W::crest)));
    CHECK (e.get ("wave") == Approx (0.0));
    CHECK (e.get ("waveBend") == Approx (0.0));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (e.counts["wave"]->begins == wb + 1);
    CHECK (e.counts["waveBend"]->begins == bb + 1);

    // from the saw too
    p.modes().click (2);
    cv.doubleClick (at (handleOf (cv, W::crest)));
    CHECK (e.get ("wave") == Approx (0.0));
    CHECK (e.get ("waveBend") == Approx (0.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_sub_drag_changes_level_and_octave_in_one_step")
{
    using W = PanelWave;
    Env e;
    e.watch ("mixSubDb");
    e.watch ("subOct");
    e.watch ("mixSubOn");
    e.watch ("wave");
    e.watch ("waveBend");
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("mixSubOn", 1);
    e.set ("mixSubDb", -6.0);
    e.set ("subOct", 0);
    const int db0 = e.counts["mixSubDb"]->begins, oc0 = e.counts["subOct"]->begins;

    const auto s = handleOf (cv, W::sub);
    CHECK (PicCanvas::axisOf (s) == HandleArt::Axis::xy);
    cv.press (at (s));
    cv.move (at (s) + juce::Point<float> (45.0f, -3.0f), false);   // sideways to the third stop, up a little
    cv.move (at (s) + juce::Point<float> (120.0f, -5.0f), false);
    cv.release();
    CHECK (e.get ("subOct") == Approx (2.0));
    CHECK (e.get ("mixSubDb") == Approx (-36.0 + (148.0 - (s.y - 5.0)) / 32.0 * 36.0).margin (0.06));
    CHECK (e.get ("mixSubDb") > -6.0);
    CHECK (e.begins == 1);     // ONE history step for both rows
    CHECK (e.ends == 1);
    CHECK (e.counts["mixSubDb"]->begins == db0 + 1);
    CHECK (e.counts["mixSubDb"]->ends == db0 + 1);
    CHECK (e.counts["subOct"]->begins == oc0 + 1);
    CHECK (e.counts["subOct"]->ends == oc0 + 1);
    e.expectGestures (0, "wave");
    e.expectGestures (0, "waveBend");
    CHECK (e.get ("mixSubOn") == Approx (1.0));

    // the node is where the values say
    const auto n = handleOf (cv, W::sub);
    CHECK (n.x == Approx (200.0f).margin (0.01));
    CHECK (n.y == Approx (s.y - 5.0f).margin (0.2));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_the_pointer_picks_the_main_handle_for_an_empty_place")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);
    e.set ("mixSubOn", 1);
    e.set ("mixSubDb", -6.0);
    e.set ("subOct", 0);

    // over the separator line: the crest moves (relative)
    p.mouseMove (mouseOn (p, { 300.0f, 60.0f }, { 300.0f, 60.0f }, false));
    CHECK (handleOf (cv, W::crest).main);
    cv.press ({ 300.0f, 60.0f });
    cv.move ({ 320.0f, 60.0f }, false);
    cv.release();
    CHECK (e.get ("waveBend") == Approx (0.5).margin (0.002));
    CHECK (e.get ("mixSubDb") == Approx (-6.0).margin (1e-6));

    // under it: the sub
    p.mouseMove (mouseOn (p, { 300.0f, 170.0f }, { 300.0f, 170.0f }, false));
    CHECK (handleOf (cv, W::sub).main);
    CHECK_FALSE (handleOf (cv, W::crest).main);
    cv.press ({ 300.0f, 170.0f });
    cv.move ({ 300.0f, 150.0f }, false);
    cv.release();
    CHECK (e.get ("mixSubDb") > -6.0);
    CHECK (e.get ("waveBend") == Approx (0.5).margin (0.002));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_tap_on_the_sub_glyph_switches_the_sub")
{
    using W = PanelWave;
    Env e;
    e.watch ("mixSubOn");
    W p (e.ctx);
    e.set ("mixSubOn", 1);
    e.set ("mixSubDb", -6.0);
    const int b0 = e.counts["mixSubOn"]->begins;
    e.begins = e.ends = 0;

    const juce::Point<float> glyph (20.0f, 170.0f);
    p.mouseDown (mouseOn (p, glyph, glyph, false));
    p.mouseUp (mouseOn (p, glyph, glyph, false));
    CHECK (e.get ("mixSubOn") == Approx (0.0));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (e.counts["mixSubOn"]->begins == b0 + 1);
    p.mouseDown (mouseOn (p, glyph, glyph, false));
    p.mouseUp (mouseOn (p, glyph + juce::Point<float> (2.0f, 1.0f), glyph, false));   // a tap that slid 2 px is still a tap
    CHECK (e.get ("mixSubOn") == Approx (1.0));

    // a drag that left the glyph is not a tap; neither is a press anywhere else
    p.mouseDown (mouseOn (p, glyph, glyph, false));
    p.mouseUp (mouseOn (p, glyph + juce::Point<float> (20.0f, 0.0f), glyph, true));
    CHECK (e.get ("mixSubOn") == Approx (1.0));
    const juce::Point<float> elsewhere (200.0f, 170.0f);
    p.mouseDown (mouseOn (p, elsewhere, elsewhere, false));
    p.mouseUp (mouseOn (p, elsewhere, elsewhere, false));
    CHECK (e.get ("mixSubOn") == Approx (1.0));
    const juce::Point<float> above (20.0f, 60.0f);   // over the separator line: not the sub's glyph
    p.mouseDown (mouseOn (p, above, above, false));
    p.mouseUp (mouseOn (p, above, above, false));
    CHECK (e.get ("mixSubOn") == Approx (1.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_esc_puts_the_crest_back")
{
    using W = PanelWave;
    Env e;
    e.watch ("wave");
    e.watch ("waveBend");
    W p (e.ctx);
    auto& cv = p.canvas();
    e.set ("wave", 1);
    e.set ("waveBend", 0.3);
    const auto c = handleOf (cv, W::crest);
    cv.press (at (c));
    cv.move (at (c) + juce::Point<float> (-80.0f, 60.0f), false);   // the left end and well down: a square
    CHECK (e.get ("waveBend") == Approx (-1.0));
    CHECK (e.get ("wave") == Approx (3.0));
    CHECK (cv.cancelGesture());
    CHECK (e.get ("wave") == Approx (1.0));
    CHECK (e.get ("waveBend") == Approx (0.3).margin (0.002));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    for (const char* id : { "wave", "waveBend" })
        CHECK (e.counts[id]->begins == e.counts[id]->ends);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_crest_arrows")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    auto& cv = p.canvas();   // the pointer is over the separator line: the crest is the main handle
    e.set ("wave", 0);
    e.set ("waveBend", 0.0);
    e.begins = e.ends = 0;

    CHECK (cv.arrow (1, 0, false));   // right: the lean +0.05
    CHECK (e.get ("waveBend") == Approx (0.05).margin (1e-6));
    CHECK (cv.arrow (1, 0, true));    // Shift: 0.01
    CHECK (e.get ("waveBend") == Approx (0.06).margin (1e-6));
    CHECK (cv.arrow (-1, 0, false));
    CHECK (cv.arrow (-1, 0, false));
    CHECK (e.get ("waveBend") == Approx (-0.04).margin (1e-6));
    CHECK (cv.arrow (0, 1, false));   // up: a triangle
    CHECK (e.get ("wave") == Approx (1.0));
    CHECK (cv.arrow (0, 1, false));   // the end
    CHECK (e.get ("wave") == Approx (1.0));
    CHECK (cv.arrow (0, -1, false));
    CHECK (cv.arrow (0, -1, false));  // down twice: a square
    CHECK (e.get ("wave") == Approx (3.0));
    CHECK (e.begins == 8);
    CHECK (e.ends == 8);

    e.set ("waveBend", -0.95);
    CHECK (cv.arrow (-1, 0, false));  // to the left end: the saw
    CHECK (e.get ("waveBend") == Approx (-1.0));
    CHECK (e.get ("wave") == Approx (3.0));   // a square stays a square
    e.set ("wave", 0);
    CHECK (cv.arrow (-1, 0, false));
    CHECK (e.get ("wave") == Approx (2.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_pure_maps_of_the_crest")
{
    using W = PanelWave;
    CHECK (W::bendPeak (0.0) == Approx (0.25));
    CHECK (W::bendPeak (-1.0) == Approx (0.0).margin (1e-5));
    CHECK (W::bendPeak (1.0) == Approx (0.5).margin (1e-5));
    CHECK (W::crestX (0.5) == Approx (40.0 + 160.0 * 0.375));

    // the stored shape at rest, the lean, and the way to the saw
    const auto sine = W::crestStart (0, 0.2);
    CHECK (sine.sy == 0.0);
    CHECK (sine.b == Approx (0.2));
    CHECK (W::crestStart (1, 0.0).sy == Approx (0.8));
    CHECK (W::crestStart (3, 0.0).sy == Approx (-0.8));
    const auto saw = W::crestStart (2, 0.7);   // the saw starts as a sine with bend -1, whatever the parameter says
    CHECK (saw.sy == 0.0);
    CHECK (saw.b == Approx (-1.0));
    CHECK (W::waveOfCrest (saw) == 2);

    auto c = W::crestStep ({ 0.0, 0.0 }, 20.0, -18.0);   // 20 px right = 0.5, 18 px up = 0.5
    CHECK (c.b == Approx (0.5));
    CHECK (c.sy == Approx (0.5));
    CHECK (W::waveOfCrest (c) == 1);
    c = W::crestStep (c, 0.0, 36.0 * 2);                 // clamps at -1
    CHECK (c.sy == Approx (-1.0));
    CHECK (W::waveOfCrest (c) == 3);
    c = W::crestStep (c, 1000.0, 0.0);
    CHECK (c.b == 1.0);
    c = W::crestStep (c, -1000.0, 0.0);
    CHECK (c.b == -1.0);

    CHECK (W::snapBend (0.02) == 0.0);
    CHECK (W::snapBend (-0.029) == 0.0);
    CHECK (W::snapBend (0.03) == Approx (0.03));
    CHECK (W::snapBend (0.98) == 1.0);
    CHECK (W::snapBend (-0.971) == -1.0);
    CHECK (W::snapBend (0.4) == Approx (0.4));
    CHECK (W::waveOfCrest ({ 0.0, -1.0 }) == 2);
    CHECK (W::waveOfCrest ({ 0.9, -1.0 }) == 2);      // a triangle at bend -1 is the saw
    CHECK (W::waveOfCrest ({ -0.9, -1.0 }) == 3);     // a square is not
    CHECK (W::waveOfCrest ({ 0.0, 1.0 }) == 0);       // bend +1 is a rising saw: still the sine button of the panel
    CHECK (W::waveOfCrest ({ 0.39, 0.0 }) == 0);
    CHECK (W::waveOfCrest ({ 0.4, 0.0 }) == 1);
    CHECK (W::waveOfCrest ({ -0.4, 0.0 }) == 3);

    // the picture: the crest of the bent shape is where the handle is
    for (const double b : { -0.6, -0.2, 0.0, 0.3, 0.8 })
    {
        const double q = W::bendPeak (b);
        CHECK (W::waveAt (0, b, q) == Approx (1.0).margin (1e-3));
        CHECK (W::waveAt (1, b, q) == Approx (1.0).margin (1e-6));
        CHECK (W::waveAt (0, b, 0.0) == Approx (0.0).margin (1e-3));   // the rising zero crossing stays
        CHECK (W::waveAt (0, b, 0.999999) == Approx (0.0).margin (1e-2));
    }
    CHECK (W::waveAt (0, 0.0, 0.1) == Approx (W::shapeAt (0, 0.1)));
    CHECK (W::waveAt (1, -1.0, 0.5) == Approx (0.0).margin (1e-3));   // a falling ramp: 0 in the middle
    CHECK (W::waveAt (1, -1.0, 0.25) > 0.4);

    // the header
    CHECK (W::leanText (0.4) == "lean 40% r");
    CHECK (W::leanText (-0.254) == "lean 25% l");
    CHECK (plainText (W::readoutOf (0, 0.4, true, -6.0, 0)) == "sine   lean 40% r   sub -6.0 dB   0 oct");
    CHECK (plainText (W::readoutOf (0, 0.0, true, -6.0, 0)) == "sine   sub -6.0 dB   0 oct");
    CHECK (plainText (W::readoutOf (0, 0.004, true, -6.0, 0)) == "sine   sub -6.0 dB   0 oct");
    CHECK (plainText (W::readoutOf (3, 0.5, false, -6.0, 0)) == "square   sub off");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_fits_the_slot_382_by_380")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    CHECK (W::kContentW == 382);
    CHECK (W::kContentH <= 380);
    CHECK (p.getWidth() == Panel::outerW (382));
    CHECK (p.getHeight() == Panel::outerH (W::kContentH));
    const auto area = p.contentBounds();
    CHECK (area.getWidth() == 382);
    CHECK (area.getHeight() == W::kContentH);
    CHECK (p.canvas().getBottom() <= area.getBottom());
    CHECK (p.canvas().getRight() <= area.getRight());
    CHECK (p.modes().getRight() <= area.getRight());
    CHECK (p.modes().getBottom() <= p.canvas().getY());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave4_all_text_is_lowercase")
{
    using W = PanelWave;
    Env e;
    W p (e.ctx);
    CHECK (p.getName() == "wave");
    for (int i = 0; i < 4; ++i)
    {
        p.modes().setHover (i);
        const auto b = p.modes().blurbShown();
        CHECK (b == b.toLowerCase());
    }
    p.modes().setHover (-1);
    CHECK (p.modes().blurbShown() == p.modes().blurbShown().toLowerCase());
    for (const int wave : { 0, 1, 2, 3 })
    {
        const auto r = plainText (W::readoutOf (wave, -0.3, true, -6.0, 0)).replace (" dB", " db");   // the unit stays as it is
        CHECK (r == r.toLowerCase());
    }
}
