// B2-B: IconControl (gestures of the icon row, S:1371-1427) and TopBar. The mouse events are sent straight into the
// components' handlers, no window; the only pixels are the PNG of the bar for a human to look at.
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/ui_math.h"
#include "core/voice/glide_sync.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/IconControl.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/TopBar.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
using Catch::Matchers::WithinAbs;

namespace
{
    // Counts what the host sees of one parameter.
    using bd::test::ui_harness::GestureLog;

    struct Rig
    {
        Rig() : proc (makeProcessor()), anim (host), ctx { *proc, anim, {}, {} }, bar (ctx)
        {
            ctx.beginEdit = [this] { ++editBegins; };
            ctx.endEdit = [this] { ++editEnds; };
            // The step 4 console (Theme.h frame::): the icon grid in the band, the buttons in the logo line (not in
            // the host: the plate test counts the host's children).
            bar.setBounds (frame::iconGrid());
            bar.buttons().setBounds (frame::buttonRow());
            bar.onPanel = [this] (Setting s, juce::Rectangle<int> r) { panels.push_back ({ s, r }); };
            host.addAndMakeVisible (bar);
            host.setSize (frame::w, frame::h);
        }

        std::unique_ptr<bd::plugin::Processor> proc;
        juce::Component host;
        Animator anim;
        UiContext ctx;
        TopBar bar;
        int editBegins = 0, editEnds = 0;
        std::vector<std::pair<Setting, juce::Rectangle<int>>> panels;

        double get (const char* id) { return getPlain (*proc, id); }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
        int panelCount (Setting s) const
        {
            return static_cast<int> (std::count_if (panels.begin(), panels.end(), [s] (const auto& p) { return p.first == s; }));
        }
    };

    // A pointer on one component: builds the MouseEvents JUCE would send.
    struct Pointer
    {
        explicit Pointer (juce::Component& comp) : c (comp) {}
        juce::Component& c;
        juce::Point<float> downPos;
        juce::Time t = juce::Time::getCurrentTime();

        juce::MouseEvent ev (juce::Point<float> p, bool shift, int clicks, bool dragged) const
        {
            int flags = juce::ModifierKeys::leftButtonModifier;
            if (shift)
                flags |= juce::ModifierKeys::shiftModifier;
            return bd::test::ui_harness::mouseEvent (c, p, downPos, dragged, juce::ModifierKeys (flags), clicks, t);
        }
        void down (juce::Point<float> p, int clicks = 1) { downPos = p; c.mouseDown (ev (p, false, clicks, false)); }
        void drag (juce::Point<float> p, bool shift = false) { c.mouseDrag (ev (p, shift, 1, true)); }
        void up (juce::Point<float> p, int clicks = 1, bool dragged = false) { c.mouseUp (ev (p, false, clicks, dragged)); }

        // From the centre of the icon by (dx, dy) in steps of at most 10 px (up = negative dy), then release.
        void dragBy (float dx, float dy, bool shift = false)
        {
            const juce::Point<float> start = downPos;
            const int n = std::max (1, static_cast<int> (std::ceil (std::max (std::abs (dx), std::abs (dy)) / 10.0f)));
            for (int i = 1; i <= n; ++i)
                drag (start + juce::Point<float> (dx * static_cast<float> (i) / static_cast<float> (n), dy * static_cast<float> (i) / static_cast<float> (n)), shift);
        }
        void doubleClick (juce::Point<float> p)
        {
            down (p, 1);
            up (p, 1);
            down (p, 2);
            up (p, 2);
            c.mouseDoubleClick (ev (p, false, 2, false));
        }
    };

    juce::Point<float> centreOf (juce::Component& c) { return c.getLocalBounds().getCentre().toFloat(); }

    // Press, move by (dx, dy), release.
    void dragIcon (IconControl& ic, float dx, float dy, bool shift = false)
    {
        Pointer m (ic);
        m.down (centreOf (ic));
        m.dragBy (dx, dy, shift);
        m.up (centreOf (ic) + juce::Point<float> (dx, dy), 1, true);
    }

    void clickIcon (juce::Component& c, int clicks = 1)
    {
        Pointer m (c);
        m.down (centreOf (c), clicks);
        m.up (centreOf (c), clicks);
    }

    double glideMsFor (double u) { return bd::uimath::gRound (bd::uimath::gOfU (u)); }
}

// ---------------------------------------------------------------------------------------------------- tap and drag

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_tap_vs_drag_threshold_4px")
{
    Rig r;
    auto& dirt = r.bar.icon (Setting::dirt);

    {   // 3.9 px: still a tap, the value stays
        Pointer m (dirt);
        m.down (centreOf (dirt));
        m.drag (centreOf (dirt) + juce::Point<float> (0.0f, -3.9f));
        m.up (centreOf (dirt) + juce::Point<float> (0.0f, -3.9f));
    }
    CHECK (r.panelCount (Setting::dirt) == 1);
    CHECK (r.get ("dirtAmount") == 0.0);
    CHECK_FALSE (dirt.isDragging());
    CHECK (r.editBegins == 0);

    {   // exactly 4 px: a drag, no tap
        Pointer m (dirt);
        m.down (centreOf (dirt));
        m.drag (centreOf (dirt) + juce::Point<float> (0.0f, -4.0f));
        CHECK (dirt.isDragging());
        m.up (centreOf (dirt) + juce::Point<float> (0.0f, -4.0f), 1, true);
    }
    CHECK (r.panelCount (Setting::dirt) == 1);
    CHECK (r.get ("dirtAmount") > 0.0);

    // Horizontal moves count as well.
    r.set ("dirtAmount", 0.0);
    {
        Pointer m (dirt);
        m.down (centreOf (dirt));
        m.drag (centreOf (dirt) + juce::Point<float> (3.0f, 0.0f));
        m.up (centreOf (dirt) + juce::Point<float> (3.0f, 0.0f));
    }
    CHECK (r.panelCount (Setting::dirt) == 2);

    // The panel bounds come in the coordinates of the bar's parent.
    CHECK (r.panels.back().second == dirt.getBounds() + r.bar.getPosition());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_one_gesture_and_history_hooks")
{
    Rig r;
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("dirtAmount");
    param->addListener (&log);
    dragIcon (r.bar.icon (Setting::dirt), 0.0f, -90.0f);
    param->removeListener (&log);
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (log.values >= 5);   // many moves, one gesture
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
    CHECK_FALSE (r.bar.icon (Setting::dirt).isDragging());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_mapping_dirt_wide_clip")
{
    Rig r;
    // dirt 0..100 %, 180 px for the whole range; up = more
    r.set ("dirtAmount", 30.0);
    dragIcon (r.bar.icon (Setting::dirt), 0.0f, -90.0f);
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (80.0, 0.11));
    r.set ("dirtAmount", 30.0);
    dragIcon (r.bar.icon (Setting::dirt), 0.0f, 30.0f);
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (30.0 - 30.0 / 180.0 * 100.0, 0.11));
    r.set ("dirtAmount", 30.0);
    // PLAN 4.14: dirt goes by height only, a horizontal drag no longer moves it (was: right = up, left = down)
    dragIcon (r.bar.icon (Setting::dirt), 90.0f, 0.0f);
    CHECK (r.get ("dirtAmount") == 30.0);
    dragIcon (r.bar.icon (Setting::dirt), -90.0f, 0.0f);
    CHECK (r.get ("dirtAmount") == 30.0);
    dragIcon (r.bar.icon (Setting::dirt), 0.0f, -400.0f);
    CHECK (r.get ("dirtAmount") == 100.0);

    // wide 0..1, 180 px
    dragIcon (r.bar.icon (Setting::wide), 0.0f, -90.0f);
    CHECK_THAT (r.get ("wideAmount"), WithinAbs (0.5, 0.006));
    dragIcon (r.bar.icon (Setting::wide), 0.0f, 90.0f);
    CHECK (r.get ("wideAmount") == 0.0);

    // clip (outPush) 0..1, 180 px
    dragIcon (r.bar.icon (Setting::clip), 0.0f, -90.0f);
    CHECK_THAT (r.get ("outPush"), WithinAbs (0.5, 0.006));
    dragIcon (r.bar.icon (Setting::clip), 0.0f, 90.0f);
    CHECK (r.get ("outPush") == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_mapping_wave_24px_per_shape")
{
    Rig r;
    auto& wave = r.bar.icon (Setting::wave);
    CHECK (r.get ("wave") == 0.0);
    dragIcon (wave, 0.0f, -50.0f);   // 50 / 72 * 3 = 2.08
    CHECK (r.get ("wave") == 2.0);
    dragIcon (wave, 0.0f, 30.0f);    // 2 - 1.25 = 0.75
    CHECK (r.get ("wave") == 1.0);
    dragIcon (wave, 0.0f, 100.0f);
    CHECK (r.get ("wave") == 0.0);
    dragIcon (wave, 0.0f, -200.0f);
    CHECK (r.get ("wave") == 3.0);
    CHECK (wave.look().state == IconLook::on);   // the wave is always on
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_mapping_glide_off_below_zero_and_log_time")
{
    Rig r;
    auto& glide = r.bar.icon (Setting::glide);
    const double u0 = bd::uimath::uOfG (90.0);
    CHECK (r.get ("glideMode") == 1.0);

    dragIcon (glide, 0.0f, -70.0f);   // 220 px = 1.15 of u
    CHECK (r.get ("glideMs") == glideMsFor (u0 + 70.0 / 220.0 * 1.15));
    CHECK (r.get ("glideMode") == 1.0);

    // far down: below 0 is off; like the page the time keeps what the drag set on its way down (S:1286)
    r.set ("glideMs", 90.0);
    dragIcon (glide, 0.0f, 220.0f);
    CHECK (r.get ("glideMode") == 0.0);
    CHECK (r.get ("glideMs") <= 3.0);
    CHECK (glide.look().state == IconLook::off);

    // from off, up again: back to the mode it had, a time on the log axis
    dragIcon (glide, 0.0f, -100.0f);
    CHECK (r.get ("glideMode") == 1.0);
    CHECK (r.get ("glideMs") == glideMsFor (-0.15 + 100.0 / 220.0 * 1.15));

    // the top of the axis is 1000 ms
    dragIcon (glide, 0.0f, -400.0f);
    CHECK (r.get ("glideMs") == 1000.0);

    // sync: the notes, the axis grows with the time ("1 bar" at the top)
    r.set ("glideSync", 1.0);
    r.set ("glideNote", 4.0);   // 1/4
    const double uNote = (12.0 - 4.0) / 12.0;
    dragIcon (glide, 0.0f, -40.0f);
    const int expectNote = 12 - static_cast<int> (std::floor (std::min (1.0, uNote + 40.0 / 220.0 * 1.15) * 12.0 + 0.5));
    CHECK (r.get ("glideNote") == expectNote);
    CHECK (r.get ("glideMs") == 1000.0);   // untouched in sync
    dragIcon (glide, 0.0f, -400.0f);
    CHECK (r.get ("glideNote") == 0.0);   // 1 bar
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_mapping_filter_bipolar_zero_snap")
{
    Rig r;
    auto& f = r.bar.icon (Setting::filter);
    // 360 px for -1..1: 90 px = 0.5
    dragIcon (f, 0.0f, -90.0f);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (0.5, 0.002));
    dragIcon (f, 0.0f, 90.0f);   // from 0.5 down by 0.5 -> exactly the zero window
    CHECK (r.get ("filterAmount") == 0.0);
    dragIcon (f, 0.0f, 90.0f);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (-0.5, 0.002));
    dragIcon (f, 0.0f, 500.0f);
    CHECK (r.get ("filterAmount") == -1.0);

    // within 3 % of the range of zero the value is zero (S:1503)
    r.set ("filterAmount", 0.0);
    dragIcon (f, 0.0f, -10.0f);   // 0.0556 < 0.06
    CHECK (r.get ("filterAmount") == 0.0);
    dragIcon (f, 0.0f, -20.0f);   // 0.111
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (0.111, 0.002));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_layer_moves_the_three_mix_lanes_together")
{
    Rig r;
    auto& l = r.bar.icon (Setting::layer);

    // tick -8, sample -8, noise -6 by default: u is the height of the loudest (noise), all three move by the same dB
    dragIcon (l, 0.0f, -30.0f);   // noise -6 -> -2.1, +3.9 dB
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-2.1, 1e-4));
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-4.1, 1e-4));
    CHECK_THAT (r.get ("mixSampleDb"), WithinAbs (-4.1, 1e-4));
    // the switches are not touched
    CHECK (r.get ("mixHitOn") == 0.0);
    CHECK (r.get ("mixSampleOn") == 0.0);
    CHECK (r.get ("mixNoiseOn") == 0.0);

    dragIcon (l, 0.0f, 400.0f);   // all the way down: all three at -60
    CHECK (r.get ("mixNoiseDb") == -60.0);
    CHECK (r.get ("mixHitDb") == -60.0);
    CHECK (r.get ("mixSampleDb") == -60.0);
    dragIcon (l, 0.0f, -90.0f);   // from -60 together: u 0.5
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-5.3, 1e-4));
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-5.3, 1e-4));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_drag_layer_keeps_the_balance_within_a_gesture")
{
    Rig r;
    auto& l = r.bar.icon (Setting::layer);
    r.set ("mixHitDb", -50.0);   // tick far below noise (-6) and sample (-8)
    {
        Pointer m (l);
        m.down (centreOf (l));
        m.dragBy (0.0f, 60.0f);   // -15.9 dB: tick stops at -60
        CHECK (r.get ("mixHitDb") == -60.0);
        CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-21.9, 1e-4));
        CHECK_THAT (r.get ("mixSampleDb"), WithinAbs (-23.9, 1e-4));
        for (int i = 1; i <= 6; ++i)   // back up to where it began, in the same gesture
            m.drag (centreOf (l) + juce::Point<float> (0.0f, 60.0f - 10.0f * static_cast<float> (i)));
        m.up (centreOf (l), 1, true);
    }
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-50.0, 1e-4));
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-6.0, 1e-4));
    CHECK_THAT (r.get ("mixSampleDb"), WithinAbs (-8.0, 1e-4));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_shift_makes_the_drag_a_fifth")
{
    Rig r;
    dragIcon (r.bar.icon (Setting::dirt), 0.0f, -100.0f, true);
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (100.0 / 180.0 * 100.0 * 0.2, 0.11));
    r.set ("wideAmount", 0.0);
    dragIcon (r.bar.icon (Setting::wide), 0.0f, -100.0f, true);
    CHECK_THAT (r.get ("wideAmount"), WithinAbs (100.0 / 180.0 * 0.2, 0.011));
    dragIcon (r.bar.icon (Setting::filter), 0.0f, -100.0f, true);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (100.0 / 360.0 * 2.0 * 0.2, 0.002));
    dragIcon (r.bar.icon (Setting::layer), 0.0f, -100.0f, true);   // noise -6 + u 100 / 180 * 0.2: +2.7 dB to all three
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-3.3, 1e-4));
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-5.3, 1e-4));
}

// ---------------------------------------------------------------------------------------------------- double-click

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_double_click_default_of_each_icon")
{
    Rig r;
    auto dbl = [&r] (Setting s) { Pointer m (r.bar.icon (s)); m.doubleClick (centreOf (r.bar.icon (s))); };

    r.set ("wave", 3.0);
    dbl (Setting::wave);
    CHECK (r.get ("wave") == 0.0);

    r.set ("glideMode", 2.0);
    r.set ("glideMs", 300.0);
    dbl (Setting::glide);
    CHECK (r.get ("glideMode") == 1.0);
    CHECK (r.get ("glideMs") == 90.0);
    r.set ("glideSync", 1.0);
    r.set ("glideNote", 2.0);
    dbl (Setting::glide);
    CHECK (r.get ("glideNote") == 10.0);   // 1/16, the default

    // dirt, filter, wide, clip: off, and back to the last value
    r.set ("dirtAmount", 50.0);
    dbl (Setting::dirt);
    CHECK (r.get ("dirtAmount") == 0.0);
    dbl (Setting::dirt);
    CHECK (r.get ("dirtAmount") == 50.0);
    r.set ("dirtAmount", 0.0);
    r.bar.icon (Setting::dirt).refresh();

    r.set ("filterAmount", -0.7);
    dbl (Setting::filter);
    CHECK (r.get ("filterAmount") == 0.0);
    dbl (Setting::filter);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (-0.7, 0.0006));

    r.set ("wideAmount", 0.3);
    dbl (Setting::wide);
    CHECK (r.get ("wideAmount") == 0.0);
    dbl (Setting::wide);
    CHECK_THAT (r.get ("wideAmount"), WithinAbs (0.3, 0.006));

    r.set ("outPush", 0.8);
    dbl (Setting::clip);
    CHECK (r.get ("outPush") == 0.0);
    dbl (Setting::clip);
    CHECK_THAT (r.get ("outPush"), WithinAbs (0.8, 0.006));

    // layer: the three MIX lanes at their default dB, the switches as they were
    r.set ("mixHitDb", -20.0);
    r.set ("mixSampleDb", 3.0);
    r.set ("mixNoiseDb", -40.0);
    r.set ("mixNoiseOn", 1.0);
    dbl (Setting::layer);
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-8.0, 1e-4));
    CHECK_THAT (r.get ("mixSampleDb"), WithinAbs (-8.0, 1e-4));
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-6.0, 1e-4));
    CHECK (r.get ("mixNoiseOn") == 1.0);
    CHECK (r.get ("mixHitOn") == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_double_click_off_and_back_from_the_start")
{
    // Nothing remembered yet: the first double-click on an off icon switches it on at the page's last value.
    Rig r;
    auto dbl = [&r] (Setting s) { Pointer m (r.bar.icon (s)); m.doubleClick (centreOf (r.bar.icon (s))); };
    dbl (Setting::dirt);
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (60.0, 0.11));
    dbl (Setting::filter);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (-0.5, 0.002));
    dbl (Setting::wide);
    CHECK_THAT (r.get ("wideAmount"), WithinAbs (0.5, 0.006));
    dbl (Setting::clip);
    CHECK_THAT (r.get ("outPush"), WithinAbs (0.4, 0.006));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_double_click_is_one_gesture_and_closes_the_open_panel")
{
    Rig r;
    auto& dirt = r.bar.icon (Setting::dirt);
    r.set ("dirtAmount", 50.0);
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("dirtAmount");
    param->addListener (&log);
    Pointer m (dirt);
    m.doubleClick (centreOf (dirt));
    param->removeListener (&log);
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (r.editBegins == 1);
    CHECK (r.panelCount (Setting::dirt) == 1);   // the first tap only

    // The panel is open (the owner called setOpen after the tap): the double-click closes it and resets.
    dirt.setOpen (true);
    m.doubleClick (centreOf (dirt));
    CHECK (r.panelCount (Setting::dirt) == 3);   // tap, then close (the toggle), plus the first tap of this double-click
    CHECK (r.get ("dirtAmount") == 50.0);
}

// ---------------------------------------------------------------------------------------------------- Esc and arrows

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_escape_restores_the_start_value_and_ends_the_gesture")
{
    Rig r;
    auto& dirt = r.bar.icon (Setting::dirt);
    r.set ("dirtAmount", 30.0);
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("dirtAmount");
    param->addListener (&log);

    Pointer m (dirt);
    m.down (centreOf (dirt));
    m.dragBy (0.0f, -60.0f);
    CHECK (r.get ("dirtAmount") > 50.0);
    CHECK (dirt.isDragging());
    CHECK (dirt.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (r.get ("dirtAmount") == 30.0);
    CHECK_FALSE (dirt.isDragging());
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);

    // the hand is still down: more moves and the release change nothing and do not tap
    m.dragBy (0.0f, -60.0f);
    m.up (centreOf (dirt), 1, true);
    param->removeListener (&log);
    CHECK (r.get ("dirtAmount") == 30.0);
    CHECK (r.panelCount (Setting::dirt) == 0);
    CHECK (log.begins == 1);

    // Esc without a drag is not ours
    CHECK_FALSE (dirt.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (dirt.cancelDrag());

    // the next drag works
    dragIcon (dirt, 0.0f, -18.0f);
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (40.0, 0.11));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_escape_restores_every_axis")
{
    Rig r;
    auto esc = [&r] (Setting s, float dy) {
        auto& ic = r.bar.icon (s);
        Pointer m (ic);
        m.down (centreOf (ic));
        m.dragBy (0.0f, dy);
        REQUIRE (ic.isDragging());
        CHECK (ic.cancelDrag());   // the editor routes Esc here
        m.up (centreOf (ic), 1, true);
    };
    r.set ("wave", 1.0);
    esc (Setting::wave, -60.0f);
    CHECK (r.get ("wave") == 1.0);

    r.set ("glideMs", 250.0);
    esc (Setting::glide, 220.0f);   // would switch it off
    CHECK (r.get ("glideMode") == 1.0);
    CHECK (r.get ("glideMs") == 250.0);

    r.set ("filterAmount", -0.4);
    esc (Setting::filter, -200.0f);
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (-0.4, 0.0006));

    r.set ("wideAmount", 0.2);
    esc (Setting::wide, -100.0f);
    CHECK_THAT (r.get ("wideAmount"), WithinAbs (0.2, 0.006));

    r.set ("outPush", 0.2);
    esc (Setting::clip, -100.0f);
    CHECK_THAT (r.get ("outPush"), WithinAbs (0.2, 0.006));

    r.set ("mixNoiseDb", -20.0);
    esc (Setting::layer, -100.0f);
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-20.0, 1e-4));
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-8.0, 1e-4));
    CHECK_THAT (r.get ("mixSampleDb"), WithinAbs (-8.0, 1e-4));
    CHECK (r.panels.empty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_arrow_keys_step_one_gesture_each")
{
    Rig r;
    const auto up = juce::KeyPress (juce::KeyPress::upKey);
    const auto down = juce::KeyPress (juce::KeyPress::downKey);
    const auto sUp = juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys (juce::ModifierKeys::shiftModifier), 0);

    auto& dirt = r.bar.icon (Setting::dirt);
    r.set ("dirtAmount", 30.0);
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("dirtAmount");
    param->addListener (&log);
    CHECK (dirt.keyPressed (up));
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (35.0, 0.11));
    CHECK (dirt.keyPressed (sUp));   // a fifth of the step
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (36.0, 0.11));
    CHECK (dirt.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (41.0, 0.11));
    CHECK (dirt.keyPressed (down));
    CHECK (dirt.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK_THAT (r.get ("dirtAmount"), WithinAbs (31.0, 0.11));
    param->removeListener (&log);
    CHECK (log.begins == 5);
    CHECK (log.ends == 5);
    CHECK (r.editBegins == 5);
    CHECK_FALSE (dirt.keyPressed (juce::KeyPress ('x')));

    auto& wave = r.bar.icon (Setting::wave);
    CHECK (wave.keyPressed (up));
    CHECK (r.get ("wave") == 1.0);
    CHECK (wave.keyPressed (up));
    CHECK (wave.keyPressed (up));
    CHECK (wave.keyPressed (up));
    CHECK (r.get ("wave") == 3.0);
    CHECK (wave.keyPressed (down));
    CHECK (r.get ("wave") == 2.0);

    auto& glide = r.bar.icon (Setting::glide);
    const double u0 = bd::uimath::uOfG (90.0);
    CHECK (glide.keyPressed (up));
    CHECK (r.get ("glideMs") == glideMsFor (u0 + 0.04));

    // filter: a step leaves zero (no snap)
    auto& f = r.bar.icon (Setting::filter);
    CHECK (f.keyPressed (up));
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (0.05, 0.0006));
    CHECK (f.keyPressed (down));
    CHECK (f.keyPressed (down));
    CHECK_THAT (r.get ("filterAmount"), WithinAbs (-0.05, 0.0006));

    auto& l = r.bar.icon (Setting::layer);
    CHECK (l.keyPressed (up));   // u 0.05 above noise -6: +1.3 dB to all three
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-4.7, 1e-4));
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-6.7, 1e-4));
}

// ---------------------------------------------------------------------------------------------------- PLAY

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_play_click_toggles_note_and_trigger_without_a_panel")
{
    Rig r;
    auto& play = r.bar.icon (Setting::play);
    CHECK (r.get ("playStyle") == 1.0);   // note

    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("playStyle");
    param->addListener (&log);
    clickIcon (play);
    CHECK (r.get ("playStyle") == 0.0);
    clickIcon (play);
    CHECK (r.get ("playStyle") == 1.0);
    param->removeListener (&log);
    CHECK (log.begins == 2);   // one gesture per click
    CHECK (log.ends == 2);
    CHECK (r.editBegins == 2);
    CHECK (r.panels.empty());

    // the keyboard: Return is a click
    CHECK (play.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (r.get ("playStyle") == 0.0);
    CHECK (r.panels.empty());

    // a few px of shake is still a click (< 4)
    {
        Pointer m (play);
        m.down (centreOf (play));
        m.drag (centreOf (play) + juce::Point<float> (0.0f, -3.0f));
        m.up (centreOf (play) + juce::Point<float> (0.0f, -3.0f));
    }
    CHECK (r.get ("playStyle") == 1.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_play_double_click_is_one_toggle_and_drag_does_nothing")
{
    Rig r;
    auto& play = r.bar.icon (Setting::play);
    {
        Pointer m (play);
        m.doubleClick (centreOf (play));
    }
    CHECK (r.get ("playStyle") == 0.0);   // exactly one toggle, no reset to note
    CHECK (r.panels.empty());

    // drag: nothing changes, nothing is touched, no panel
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("playStyle");
    param->addListener (&log);
    const int begins = r.editBegins;
    dragIcon (play, 0.0f, -100.0f);
    dragIcon (play, 80.0f, 0.0f);
    dragIcon (play, 0.0f, 100.0f);
    param->removeListener (&log);
    CHECK (r.get ("playStyle") == 0.0);
    CHECK (log.begins == 0);
    CHECK (log.values == 0);
    CHECK (r.editBegins == begins);
    CHECK (r.panels.empty());
    CHECK_FALSE (play.isDragging());

    // Esc does nothing for PLAY either
    CHECK_FALSE (play.cancelDrag());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_play_arrows_set_note_and_trigger")
{
    Rig r;
    auto& play = r.bar.icon (Setting::play);
    CHECK (play.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (r.get ("playStyle") == 0.0);
    CHECK (play.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (r.get ("playStyle") == 1.0);
    CHECK (r.panels.empty());
}

// ---------------------------------------------------------------------------------------------------- states and readouts

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_states_off_hover_on_open_dim")
{
    Rig r;
    auto& dirt = r.bar.icon (Setting::dirt);
    const auto ev = Pointer (dirt).ev ({ 5.0f, 5.0f }, false, 1, false);

    CHECK (dirt.look().state == IconLook::off);
    dirt.mouseEnter (ev);
    CHECK (dirt.look().state == IconLook::hover);
    dirt.mouseExit (ev);
    r.set ("dirtAmount", 20.0);
    CHECK (dirt.look().state == IconLook::on);
    CHECK_THAT (static_cast<double> (dirt.look().amount), WithinAbs (0.2, 0.002));
    dirt.mouseEnter (ev);
    CHECK (dirt.look().state == IconLook::on);   // an icon that is on stays on under the hand
    dirt.setOpen (true);
    CHECK (dirt.look().state == IconLook::open);
    dirt.setOpen (false);

    // glide: dim in trigger (S:1272)
    auto& glide = r.bar.icon (Setting::glide);
    CHECK (glide.look().state == IconLook::on);
    r.set ("playStyle", 0.0);
    CHECK (glide.look().state == IconLook::dim);
    r.set ("playStyle", 1.0);
    r.set ("glideMode", 0.0);
    CHECK (glide.look().state == IconLook::off);

    // wave and play are always on
    CHECK (r.bar.icon (Setting::wave).look().state == IconLook::on);
    CHECK (r.bar.icon (Setting::play).look().state == IconLook::on);

    // layer: on when a MIX lane of tick, sample (with a file), noise sounds
    auto& layer = r.bar.icon (Setting::layer);
    CHECK (layer.look().state == IconLook::off);
    r.set ("mixNoiseOn", 1.0);
    CHECK (layer.look().state == IconLook::on);
    r.set ("mixNoiseDb", -60.0);
    CHECK (layer.look().state == IconLook::off);
    r.set ("mixSampleOn", 1.0);   // no file: silent
    CHECK (layer.look().state == IconLook::off);
    r.set ("mixHitOn", 1.0);
    CHECK (layer.look().state == IconLook::on);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_level_hairline_per_icon")
{
    Rig r;
    auto lvOf = [&r] (Setting s) { auto a = makeAxis (s, r.ctx, {}); return a.level ? a.level() : Axis::Level {}; };

    r.set ("dirtAmount", 40.0);
    CHECK_THAT (static_cast<double> (lvOf (Setting::dirt).w), WithinAbs (0.32, 1e-5));   // 80 % * 0.4
    CHECK_THAT (static_cast<double> (lvOf (Setting::dirt).x), WithinAbs (0.1, 1e-5));

    r.set ("filterAmount", -0.5);   // low-pass: from the centre to the left (S:1875)
    CHECK_THAT (static_cast<double> (lvOf (Setting::filter).x), WithinAbs (0.3, 1e-5));
    CHECK_THAT (static_cast<double> (lvOf (Setting::filter).w), WithinAbs (0.2, 1e-5));
    r.set ("filterAmount", 0.5);    // high-pass: to the right
    CHECK_THAT (static_cast<double> (lvOf (Setting::filter).x), WithinAbs (0.5, 1e-5));
    CHECK_THAT (static_cast<double> (lvOf (Setting::filter).w), WithinAbs (0.2, 1e-5));

    r.set ("wideAmount", 0.5);
    CHECK_THAT (static_cast<double> (lvOf (Setting::wide).w), WithinAbs (0.4, 1e-5));
    r.set ("outPush", 1.0);
    CHECK_THAT (static_cast<double> (lvOf (Setting::clip).w), WithinAbs (0.8, 1e-5));

    // glide: only while on and in note
    CHECK (lvOf (Setting::glide).w > 0.0f);
    r.set ("playStyle", 0.0);
    CHECK (lvOf (Setting::glide).w == 0.0f);
    r.set ("playStyle", 1.0);
    r.set ("glideMode", 0.0);
    CHECK (lvOf (Setting::glide).w == 0.0f);

    // wave and play have none
    CHECK_FALSE (static_cast<bool> (makeAxis (Setting::wave, r.ctx, {}).level));
    CHECK_FALSE (static_cast<bool> (makeAxis (Setting::play, r.ctx, {}).level));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_readout_strings")
{
    Rig r;
    auto say = [&r] (Setting s, double u) { return makeAxis (s, r.ctx, {}).readout (u).toStdString(); };

    CHECK (say (Setting::dirt, 0.5) == "dirt 50");
    CHECK (say (Setting::dirt, 0.0) == "dirt 0");
    CHECK (say (Setting::wave, 0.0) == "sine");
    CHECK (say (Setting::wave, 1.4) == "triangle");
    CHECK (say (Setting::wave, 2.6) == "square");
    CHECK (say (Setting::play, 1.0) == "note");
    CHECK (say (Setting::play, 0.0) == "trigger");

    // the master stages use the core label (master.js:419-426)
    bd::master::MasterSettings ms;
    ms.filter.amount = -0.5;
    CHECK (say (Setting::filter, -0.5) == "filter " + bd::uimath::labelOf (bd::uimath::Stage::filter, ms));
    CHECK (say (Setting::filter, -0.5).substr (0, 10) == "filter LP ");
    CHECK (say (Setting::filter, 0.5).substr (0, 10) == "filter HP ");
    CHECK (say (Setting::filter, 0.0) == "filter off");
    CHECK (say (Setting::wide, 0.0) == "wide mono");
    CHECK (say (Setting::wide, 0.5) == "wide 50%");
    ms.out.push = 1.0;
    CHECK (say (Setting::clip, 1.0) == "clip " + bd::uimath::labelOf (bd::uimath::Stage::out, ms));
    CHECK (say (Setting::clip, 1.0).substr (0, 6) == "clip +");

    // glide
    r.set ("glideMode", 0.0);
    CHECK (say (Setting::glide, -0.1) == "glide off");
    r.set ("glideMode", 1.0);
    r.set ("glideMs", 120.0);
    CHECK (say (Setting::glide, 0.5) == "glide 120 ms");
    r.set ("glideSync", 1.0);
    r.set ("glideNote", 7.0);
    CHECK (say (Setting::glide, 0.5) == "glide 1/8");

    // layer says how far this gesture moved the three MIX lanes
    {
        auto a = makeAxis (Setting::layer, r.ctx, {});
        a.begin();
        a.setU (a.getU() + 30.0 / 180.0);   // noise -6 -> -2.1
        CHECK (a.readout (a.getU()).toStdString() == "layers +3.9 dB");
        a.setU (bd::plugin::ui::MixStrip::hFrac (-10.0));
        CHECK (a.readout (a.getU()).toStdString() == "layers -4.0 dB");
        a.setU (0.0);
        CHECK (a.readout (a.getU()).toStdString() == "layers off");
        a.cancel();
    }
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-6.0, 1e-4));
}

// Step 4: the bar is the 4x2 grid (210 px high), so the plate of a first-row icon fits in the bar and lives there; a
// second-row icon has no room under it in the bar and its plate goes to the host (rewritten from "the bar is only 96 px
// high, the plate is always in the host").
TEST_CASE_METHOD (PluginTestFixture, "ui_icons_readout_plate_lives_under_the_icon_while_dragging")
{
    Rig r;
    const int barKids = r.bar.getNumChildComponents();
    CHECK (r.host.getNumChildComponents() == 1);   // the bar

    auto plateCheck = [] (juce::Component& parent, juce::Component& icon) {
        auto* plate = parent.getChildComponent (parent.getNumChildComponents() - 1);
        const auto ib = parent.getLocalArea (&icon, icon.getLocalBounds());
        CHECK (plate->getY() == ib.getBottom() + 2);   // S:1408
        CHECK (std::abs (plate->getBounds().getCentreX() - ib.getCentreX()) <= 1);
        CHECK (plate->getHeight() > 15);
        CHECK (plate->getWidth() > 14);
        CHECK (parent.getLocalBounds().contains (plate->getBounds()));
    };

    // first row (dirt): in the bar
    auto& dirt = r.bar.icon (Setting::dirt);
    Pointer m (dirt);
    m.down (centreOf (dirt));
    m.dragBy (0.0f, -40.0f);
    REQUIRE (r.bar.getNumChildComponents() == barKids + 1);
    CHECK (r.host.getNumChildComponents() == 1);
    plateCheck (r.bar, dirt);
    m.up (centreOf (dirt), 1, true);
    CHECK (r.bar.getNumChildComponents() == barKids);   // gone with the release

    // and with Esc
    m.down (centreOf (dirt));
    m.dragBy (0.0f, -40.0f);
    CHECK (r.bar.getNumChildComponents() == barKids + 1);
    dirt.cancelDrag();
    CHECK (r.bar.getNumChildComponents() == barKids);
    m.up (centreOf (dirt), 1, true);

    // second row (filter): no room under it in the bar, the host has it
    auto& filter = r.bar.icon (Setting::filter);
    Pointer m2 (filter);
    m2.down (centreOf (filter));
    m2.dragBy (0.0f, -40.0f);
    REQUIRE (r.host.getNumChildComponents() == 2);
    CHECK (r.bar.getNumChildComponents() == barKids);
    plateCheck (r.host, filter);
    m2.up (centreOf (filter), 1, true);
    CHECK (r.host.getNumChildComponents() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_hover_repaints_only_the_icon_bounds")
{
    Rig r;
    auto& dirt = r.bar.icon (Setting::dirt);
    std::vector<juce::Rectangle<int>> rects;
    int others = 0;
    dirt.repaintHookForTest = [&rects] (const juce::Rectangle<int>& rc) { rects.push_back (rc); };
    for (auto s : { Setting::play, Setting::wave, Setting::glide, Setting::filter, Setting::wide, Setting::clip, Setting::layer })
        r.bar.icon (s).repaintHookForTest = [&others] (const juce::Rectangle<int>&) { ++others; };
    for (auto f : { Flat::snap, Flat::undo, Flat::redo, Flat::play, Flat::help })
        r.bar.flat (f).repaintHookForTest = [&others] (const juce::Rectangle<int>&) { ++others; };

    const auto ev = Pointer (dirt).ev ({ 5.0f, 5.0f }, false, 1, false);
    dirt.mouseEnter (ev);
    REQUIRE (rects.size() == 1);
    CHECK (rects[0] == dirt.getLocalBounds());
    dirt.mouseEnter (ev);   // no change, no repaint
    CHECK (rects.size() == 1);
    dirt.mouseExit (ev);
    REQUIRE (rects.size() == 2);
    CHECK (rects[1] == dirt.getLocalBounds());
    CHECK (rects[1].getWidth() < r.bar.getWidth() / 4);

    // a host change of its own parameter repaints that icon only
    rects.clear();
    r.set ("dirtAmount", 33.0);
    CHECK_FALSE (rects.empty());
    for (const auto& rc : rects)
        CHECK (rc == dirt.getLocalBounds());
    CHECK (others == 0);

    // a drag repaints the icon bounds only (the plate has its own component)
    rects.clear();
    dragIcon (dirt, 0.0f, -30.0f);
    CHECK_FALSE (rects.empty());
    for (const auto& rc : rects)
        CHECK (rc == dirt.getLocalBounds());
    CHECK (others == 0);

    // a flat button too
    std::vector<juce::Rectangle<int>> frects;
    auto& snap = r.bar.flat (Flat::snap);
    snap.repaintHookForTest = [&frects] (const juce::Rectangle<int>& rc) { frects.push_back (rc); };
    snap.mouseEnter (ev);
    r.bar.setSnap (true);
    REQUIRE (frects.size() == 2);
    for (const auto& rc : frects)
        CHECK (rc == snap.getLocalBounds());
}

// ---------------------------------------------------------------------------------------------------- TopBar

// Step 4 (mockup v10 toph, part4.html:150): the row 8 : 5 with a divider became a 4x2 grid of 93x96 cells plus five
// 52x38 buttons in the logo line; the old case "ui_icons_topbar_layout_8_to_5_with_a_divider" is rewritten to these numbers.
TEST_CASE_METHOD (PluginTestFixture, "ui_icons_topbar_grid_4x2_and_buttons_in_the_logo_line")
{
    Rig r;
    auto& b = r.bar;
    CHECK (b.getBounds() == juce::Rectangle<int> (26, 461, 408, 210));
    for (int i = 0; i < 8; ++i)
    {
        auto& ic = b.icon (static_cast<Setting> (i));
        const auto inFrame = ic.getBounds() + b.getPosition();
        // cell: left = 26 + (i % 4) * 105, top = 452 + 9 + (i / 4) * 114, 93 x 96; the icon 88 high, 4 px under the top
        CHECK (inFrame.getX() == 26 + (i % 4) * 105);
        CHECK (inFrame.getY() == 461 + (i / 4) * 114 + 4);
        CHECK (inFrame.getWidth() == 93);
        CHECK (inFrame.getHeight() == TopBar::iconH);
        CHECK (frame::iconCell (i).contains (inFrame));
        CHECK (frame::iconCell (i) == juce::Rectangle<int> (26 + (i % 4) * 105, 461 + (i / 4) * 114, 93, 96));
    }
    // the mockup's two control points (VISUAL.md:1527, toph = top + 96): play 26,461 and layers 341,575
    CHECK (frame::iconCell (static_cast<int> (Setting::play)).getPosition() == juce::Point<int> (26, 461));
    CHECK (frame::iconCell (static_cast<int> (Setting::layer)).getPosition() == juce::Point<int> (341, 575));
    // the icons are inside the left block and above the snapshots
    for (int i = 0; i < 8; ++i)
    {
        CHECK (frame::leftBlock().contains (frame::iconCell (i)));
        CHECK (frame::iconCell (i).getBottom() <= frame::snapBlock().getY());
    }

    // the buttons: x = 1000 + i * 52, y 0, 52 x 38 (snap 1000,0, help 1208,0)
    CHECK (b.buttons().getBounds() == juce::Rectangle<int> (1000, 0, 260, 38));
    int i = 0;
    for (auto f : { Flat::snap, Flat::undo, Flat::redo, Flat::play, Flat::help })
    {
        const auto inFrame = b.flat (f).getBounds() + b.buttons().getPosition();
        CHECK (inFrame == juce::Rectangle<int> (1000 + i * 52, 0, 52, 38));
        CHECK (inFrame == frame::button (i));
        CHECK (b.flat (f).getParentComponent() == &b.buttons());
        ++i;
    }
    CHECK (frame::buttonRow().getRight() <= frame::w - frame::padX);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_topbar_flat_buttons_undo_redo_disabled_snap_play_help")
{
    Rig r;
    int snaps = 0, undos = 0, redos = 0, helps = 0;
    std::vector<bool> plays;
    r.bar.onSnap = [&] { ++snaps; };
    r.bar.onUndo = [&] { ++undos; };
    r.bar.onRedo = [&] { ++redos; };
    r.bar.onHelp = [&] { ++helps; };
    r.bar.onPlay = [&] (bool d) { plays.push_back (d); };

    auto click = [] (juce::Component& c) { Pointer m (c); m.down (centreOf (c)); m.up (centreOf (c)); };

    // at the ends of the history both are dis and do nothing
    CHECK (r.bar.flat (Flat::undo).look().state == IconLook::dis);
    CHECK (r.bar.flat (Flat::redo).look().state == IconLook::dis);
    click (r.bar.flat (Flat::undo));
    click (r.bar.flat (Flat::redo));
    CHECK (undos == 0);
    CHECK (redos == 0);

    r.bar.setUndoState (true, false);
    CHECK (r.bar.flat (Flat::undo).look().state != IconLook::dis);
    CHECK (r.bar.flat (Flat::redo).look().state == IconLook::dis);
    click (r.bar.flat (Flat::undo));
    click (r.bar.flat (Flat::redo));
    CHECK (undos == 1);
    CHECK (redos == 0);
    r.bar.setUndoState (true, true);
    click (r.bar.flat (Flat::redo));
    CHECK (redos == 1);

    // snap: a click calls onSnap, the owner sets the state
    click (r.bar.flat (Flat::snap));
    CHECK (snaps == 1);
    CHECK (r.bar.flat (Flat::snap).look().state == IconLook::off);
    r.bar.setSnap (true);
    CHECK (r.bar.flat (Flat::snap).look().state == IconLook::on);

    // play: down on press, up on release
    {
        Pointer m (r.bar.flat (Flat::play));
        m.down (centreOf (r.bar.flat (Flat::play)));
        REQUIRE (plays.size() == 1);
        CHECK (plays[0]);
        m.up (centreOf (r.bar.flat (Flat::play)));
    }
    REQUIRE (plays.size() == 2);
    CHECK_FALSE (plays[1]);

    // help: a click, and an underline while its panel is open
    click (r.bar.flat (Flat::help));
    CHECK (helps == 1);
    r.bar.setHelpOpen (true);
    CHECK (r.bar.flat (Flat::help).look().state == IconLook::open);
    r.bar.setHelpOpen (false);

    // a release away from the button is not a click
    {
        auto& c = r.bar.flat (Flat::snap);
        Pointer m (c);
        m.down (centreOf (c));
        m.up ({ -50.0f, -50.0f });
    }
    CHECK (snaps == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_topbar_setopen_marks_one_icon")
{
    Rig r;
    r.bar.setOpen (Setting::filter);
    for (int i = 0; i < 8; ++i)
        CHECK (r.bar.icon (static_cast<Setting> (i)).isOpen() == (static_cast<Setting> (i) == Setting::filter));
    r.bar.setOpen (Setting::wide);
    CHECK_FALSE (r.bar.icon (Setting::filter).isOpen());
    CHECK (r.bar.icon (Setting::wide).isOpen());
    r.bar.setOpen (std::nullopt);
    CHECK_FALSE (r.bar.icon (Setting::wide).isOpen());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_topbar_glyph_fn_gets_state_and_a_26_to_14_box")
{
    Rig r;
    std::vector<IconLook> looks;
    std::vector<juce::Rectangle<float>> boxes;
    r.bar.setGlyphs ([&] (juce::Graphics&, juce::Rectangle<float> box, const IconLook& lk) { boxes.push_back (box); looks.push_back (lk); },
                     [] (juce::Graphics&, Flat, juce::Rectangle<float>, const IconLook&) {});
    r.set ("dirtAmount", 50.0);
    juce::Image img (juce::Image::ARGB, frame::iconGrid().getWidth(), frame::iconGrid().getHeight(), true);
    juce::Graphics g (img);
    r.bar.paintEntireComponent (g, false);
    REQUIRE (boxes.size() == 8);
    for (const auto& b : boxes)
    {
        CHECK_THAT (static_cast<double> (b.getWidth() / b.getHeight()), WithinAbs (26.0 / 14.0, 0.01));
        CHECK (b.getWidth() <= 108.01f);
    }
    CHECK (looks[static_cast<std::size_t> (Setting::dirt)].state == IconLook::on);
    CHECK_THAT (static_cast<double> (looks[static_cast<std::size_t> (Setting::dirt)].amount), WithinAbs (0.5, 1e-4));
}

// ---------------------------------------------------------------------------------------------------- the picture

TEST_CASE_METHOD (PluginTestFixture, "ui_icons_png_of_the_bar")
{
    struct Host final : juce::Component
    {
        void paint (juce::Graphics& g) override { g.fillAll (grey::bg); }
    };

    auto p = makeProcessor();
    Host host;
    Animator anim (host);
    UiContext ctx { *p, anim, {}, {} };
    TopBar bar (ctx);
    host.addAndMakeVisible (bar);
    host.addAndMakeVisible (bar.buttons());
    bar.setBounds (frame::iconGrid());
    bar.buttons().setBounds (frame::buttonRow());
    setPlain (*p, "dirtAmount", 40.0);
    setPlain (*p, "filterAmount", -0.5);
    setPlain (*p, "wideAmount", 0.5);
    setPlain (*p, "outPush", 0.7);
    setPlain (*p, "noiseLevel", 0.6);
    bar.setUndoState (true, false);
    bar.setSnap (true);
    bar.setOpen (Setting::dirt);

    const auto f1 = bd::test::ui_support::renderToPng (host, frame::w, frame::h, 1.0f, "ui_icons_bar_1x");
    const auto f2 = bd::test::ui_support::renderToPng (host, frame::w, frame::h, 2.0f, "ui_icons_bar_2x");
    CHECK (f1.existsAsFile());
    CHECK (f2.existsAsFile());
    CHECK (f1.getSize() > 1000);
    CHECK (f2.getSize() > f1.getSize());
}
