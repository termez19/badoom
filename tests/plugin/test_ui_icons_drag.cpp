// C10 (PLAN 4.14): dirt, filter, wide, clip, glide and wave drag their main value by height only, with the up-down
// cursor; layer and play are as before. The mouse events go straight into the handlers, no window.
#include <algorithm>
#include <cmath>
#include <memory>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/IconControl.h"
#include "plugin/ui/TopBar.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
using Catch::Matchers::WithinAbs;

namespace
{
    struct DragRig
    {
        DragRig() : proc (makeProcessor()), anim (host), ctx { *proc, anim, {}, {} }, bar (ctx)
        {
            ctx.beginEdit = [this] { ++editBegins; };
            ctx.endEdit = [this] { ++editEnds; };
            bar.setBounds (frame::iconGrid());
            bar.buttons().setBounds (frame::buttonRow());
            bar.onPanel = [this] (Setting, juce::Rectangle<int>) { ++panels; };
            host.addAndMakeVisible (bar);
            host.setSize (frame::w, frame::h);
        }

        std::unique_ptr<bd::plugin::Processor> proc;
        juce::Component host;
        Animator anim;
        UiContext ctx;
        TopBar bar;
        int editBegins = 0, editEnds = 0, panels = 0;

        double get (const char* id) { return getPlain (*proc, id); }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
    };

    juce::Point<float> centreOf (juce::Component& c) { return c.getLocalBounds().getCentre().toFloat(); }

    // Press in the centre, move by (dx, dy) in steps of at most 10 px (up = negative dy), release.
    void dragIcon (IconControl& ic, float dx, float dy)
    {
        const auto start = centreOf (ic);
        const juce::Time t = juce::Time::getCurrentTime();
        auto ev = [&] (juce::Point<float> p, bool dragged) {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                     1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &ic, &ic, t, start, t, 1, dragged);
        };
        ic.mouseDown (ev (start, false));
        const int n = std::max (1, static_cast<int> (std::ceil (std::max (std::abs (dx), std::abs (dy)) / 10.0f)));
        for (int i = 1; i <= n; ++i)
            ic.mouseDrag (ev (start + juce::Point<float> (dx * static_cast<float> (i) / static_cast<float> (n),
                                                          dy * static_cast<float> (i) / static_cast<float> (n)), true));
        ic.mouseUp (ev (start + juce::Point<float> (dx, dy), true));
    }

    struct Case
    {
        Setting s;
        const char* id;
        double start;
    };

    // Each icon with a parameter its drag moves and a start value that leaves room both ways.
    const Case vertical[] = {
        { Setting::dirt, "dirtAmount", 30.0 },
        { Setting::wide, "wideAmount", 0.3 },
        { Setting::clip, "outPush", 0.3 },
        { Setting::filter, "filterAmount", 0.3 },
        { Setting::glide, "glideMs", 90.0 },
        { Setting::wave, "wave", 1.0 },
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_vertical_drag_changes_the_main_parameter")
{
    for (const auto& c : vertical)
    {
        DragRig r;
        r.set (c.id, c.start);
        const double before = r.get (c.id);
        dragIcon (r.bar.icon (c.s), 0.0f, -60.0f);
        INFO (c.id);
        CHECK (r.get (c.id) > before);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_horizontal_drag_changes_nothing")
{
    for (const auto& c : vertical)
        for (float dx : { 90.0f, -90.0f })
        {
            DragRig r;
            r.set (c.id, c.start);
            const double before = r.get (c.id);
            dragIcon (r.bar.icon (c.s), dx, 0.0f);
            INFO (c.id << " dx " << dx);
            CHECK (r.get (c.id) == before);
        }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_a_diagonal_drag_takes_only_the_vertical_part")
{
    DragRig a, b;
    a.set ("dirtAmount", 30.0);
    b.set ("dirtAmount", 30.0);
    dragIcon (a.bar.icon (Setting::dirt), 0.0f, -45.0f);
    dragIcon (b.bar.icon (Setting::dirt), 70.0f, -45.0f);
    CHECK (a.get ("dirtAmount") > 30.0);
    CHECK (a.get ("dirtAmount") == b.get ("dirtAmount"));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_cursor_is_up_down_for_the_six_not_for_layer_and_play")
{
    DragRig r;
    for (const auto& c : vertical)
    {
        INFO (c.id);
        CHECK (r.bar.icon (c.s).getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    }
    CHECK_FALSE (r.bar.icon (Setting::layer).getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK_FALSE (r.bar.icon (Setting::play).getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);

    // the cursor stays the same during the drag
    auto& dirt = r.bar.icon (Setting::dirt);
    const auto start = centreOf (dirt);
    const juce::Time t = juce::Time::getCurrentTime();
    auto ev = [&] (juce::Point<float> p, bool dragged) {
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &dirt, &dirt, t, start, t, 1, dragged);
    };
    dirt.mouseDown (ev (start, false));
    dirt.mouseDrag (ev (start + juce::Point<float> (0.0f, -20.0f), true));
    CHECK (dirt.isDragging());
    CHECK (dirt.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    dirt.mouseUp (ev (start + juce::Point<float> (0.0f, -20.0f), true));
    CHECK (dirt.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_layer_still_takes_up_and_right_and_play_nothing")
{
    DragRig r;
    auto& layer = r.bar.icon (Setting::layer);
    // hitSource off: noiseLevel 0..3, 180 px
    CHECK (r.get ("hitSource") == 0.0);
    dragIcon (layer, 0.0f, -90.0f);
    CHECK_THAT (r.get ("noiseLevel"), WithinAbs (1.5, 0.011));
    r.set ("noiseLevel", 0.0);
    dragIcon (layer, 90.0f, 0.0f);   // right = more, as before
    CHECK_THAT (r.get ("noiseLevel"), WithinAbs (1.5, 0.011));
    dragIcon (layer, -90.0f, 0.0f);  // left = less
    CHECK_THAT (r.get ("noiseLevel"), WithinAbs (0.0, 0.011));

    // play: a drag does nothing in any direction
    const double note = r.get ("playStyle");
    for (auto d : { juce::Point<float> (0.0f, -100.0f), juce::Point<float> (80.0f, 0.0f), juce::Point<float> (0.0f, 100.0f) })
        dragIcon (r.bar.icon (Setting::play), d.x, d.y);
    CHECK (r.get ("playStyle") == note);
    CHECK (r.panels == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_iconsdrag_one_drag_is_one_edit_step")
{
    for (const auto& c : vertical)
    {
        DragRig r;
        r.set (c.id, c.start);
        dragIcon (r.bar.icon (c.s), 0.0f, -80.0f);   // eight moves, one gesture
        INFO (c.id);
        CHECK (r.editBegins == 1);
        CHECK (r.editEnds == 1);
    }
}
