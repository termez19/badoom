// W6-C: the MIX strip (PLAN v3.1 section 1, C6, C15). The mouse events go straight into the gestures of the component, no
// window; the pixels are a PNG for a human and the timing of one lane repaint at scale 2.
#include <algorithm>
#include <ctime>
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
using Catch::Matchers::WithinAbs;

namespace
{
    struct GestureLog final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0, values = 0;
        void parameterValueChanged (int, float) override { ++values; }
        void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    };

    // A view with stems made by hand: lane i is a decaying wave of its own pitch, 1500 ms, top / bottom per 1 ms.
    std::shared_ptr<const bd::WaveView> fakeView (double ms = 1500.0)
    {
        auto v = std::make_shared<bd::WaveView>();
        v->lenMs = ms;
        v->playedEndMs = ms;
        v->peakDb = -3.0f;
        const auto n = static_cast<std::size_t> (ms);
        for (std::size_t lane = 0; lane < v->stems.size(); ++lane)
        {
            auto& s = v->stems[lane];
            s.topMs.assign (n, 0.0f);
            s.botMs.assign (n, 0.0f);
            if (lane == bd::WaveView::sample)
                continue;   // nothing to play
            for (std::size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i);
                const double env = std::exp (-t / (lane == bd::WaveView::tick ? 40.0 : 400.0));
                const double ph = std::sin (t * (0.2 + 0.07 * static_cast<double> (lane)));
                s.topMs[i] = static_cast<float> (std::max (0.05, env * (0.6 + 0.4 * ph)));
                s.botMs[i] = -static_cast<float> (std::max (0.05, env * (0.6 - 0.4 * ph)));
            }
        }
        return v;
    }

    // CPU time of this thread in ms: the machine may be busy (other builds), the wall clock then lies.
    double threadCpuMs()
    {
        timespec ts {};
        clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
        return static_cast<double> (ts.tv_sec) * 1e3 + static_cast<double> (ts.tv_nsec) * 1e-6;
    }

    struct Rig
    {
        Rig() : proc (makeProcessor()), anim (host), ctx { *proc, anim, {}, {} }, mix (ctx)
        {
            ctx.beginEdit = [this] { ++editBegins; };
            ctx.endEdit = [this] { ++editEnds; };
            mix.setBounds (frame::mix());
            mix.onOpen = [this] (int lane) { opened.push_back (lane); };
            mix.onLoadSample = [this] { ++loads; };
            mix.repaintHookForTest = [this] (const juce::Rectangle<int>& r) { repaints.push_back (r); };
            host.addAndMakeVisible (mix);
            host.setSize (frame::w, frame::h);
        }

        std::unique_ptr<bd::plugin::Processor> proc;
        juce::Component host;
        Animator anim;
        UiContext ctx;
        MixStrip mix;
        int editBegins = 0, editEnds = 0, loads = 0;
        std::vector<int> opened;
        std::vector<juce::Rectangle<int>> repaints;

        double get (const char* id) { return getPlain (*proc, id); }
        void set (const char* id, double v) { setPlain (*proc, id, v); }

        // Positions in the component's coordinates: the middle of the wave or of the glyph of a lane.
        static juce::Point<float> wavePoint (int lane) { return MixStrip::waveRect (lane).getCentre().toFloat(); }
        static juce::Point<float> glyphPoint (int lane) { return MixStrip::glyphRect (lane).getCentre().toFloat(); }

        void dragBy (juce::Point<float> from, float dy, int steps = 12, bool shift = false)
        {
            mix.press (from);
            for (int i = 1; i <= steps; ++i)
                mix.drag ({ from.x, from.y + dy * static_cast<float> (i) / static_cast<float> (steps) }, shift);
            mix.release ({ from.x, from.y + dy });
        }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_geometry_is_the_console_372x432")
{
    CHECK (frame::mix().getWidth() == MixStrip::kW);
    CHECK (frame::mix().getHeight() == MixStrip::kH);
    CHECK (MixStrip::kHeader + MixStrip::kLanes * MixStrip::kLaneH == MixStrip::kH);   // header 22 + five lanes of 82
    CHECK (MixStrip::laneRect (4).getBottom() == MixStrip::kH);
    CHECK (MixStrip::waveRect (0).getWidth() == 314);
    CHECK (MixStrip::laneAt ({ 100, 10 }) == -1);
    CHECK (MixStrip::laneAt ({ 100, 22 }) == 0);
    CHECK (MixStrip::laneAt ({ 100, 22 + 82 }) == 1);
    CHECK (MixStrip::laneAt ({ 100, 431 }) == 4);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_height_scale_matches_the_page")
{
    CHECK_THAT (MixStrip::hFrac (-60.0), WithinAbs (0.0, 1e-12));
    CHECK_THAT (MixStrip::hFrac (0.0), WithinAbs (0.75, 1e-12));
    CHECK_THAT (MixStrip::hFrac (12.0), WithinAbs (1.0, 1e-12));
    CHECK_THAT (MixStrip::hFrac (-30.0), WithinAbs (0.075, 1e-9));   // 0.75 * 10^(-1)
    for (double db : { -45.0, -30.0, -12.0, -3.0, 0.0, 6.0, 12.0 })
        CHECK_THAT (MixStrip::dbOfFrac (MixStrip::hFrac (db)), WithinAbs (db, 1e-9));
    CHECK (MixStrip::dbOfFrac (0.01) == -60.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_drag_changes_db_in_one_step")
{
    Rig r;
    GestureLog log;
    auto* param = r.proc->apvts.getParameter ("mixBodyDb");
    param->addListener (&log);
    REQUIRE_THAT (r.get ("mixBodyDb"), WithinAbs (0.0, 1e-6));

    r.dragBy (Rig::wavePoint (MixStrip::body), -6.0f);   // up
    param->removeListener (&log);
    const double up = r.get ("mixBodyDb");
    CHECK (up > 0.0);
    CHECK (up <= 12.0);
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (log.values >= 5);   // many moves, one gesture
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
    CHECK_FALSE (r.mix.dragging());
    CHECK (r.opened.empty());   // a drag is not a tap

    // the height under the hand is the level: one move of 6 px up on a lane of half 35 (x 0.95) from -6 dB (sub). The
    // movement before the 4 px threshold is not counted.
    r.dragBy (Rig::wavePoint (MixStrip::sub), -6.0f, 1);
    const double f = MixStrip::hFrac (-6.0) + 6.0 / (35.0 * 0.95);
    CHECK_THAT (r.get ("mixSubDb"), WithinAbs (MixStrip::dbOfFrac (f), 0.06));
    r.editBegins = r.editEnds = 1;

    // down to the floor: -60 = off
    r.dragBy (Rig::wavePoint (MixStrip::body), 400.0f, 30);
    CHECK (r.get ("mixBodyDb") == -60.0);
    CHECK_FALSE (r.mix.isOn (MixStrip::body));
    CHECK (r.editBegins == 2);
    CHECK (r.editEnds == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_drag_shift_is_fine")
{
    Rig a, b;
    a.dragBy (Rig::wavePoint (MixStrip::noise), -20.0f, 10, false);
    b.dragBy (Rig::wavePoint (MixStrip::noise), -20.0f, 10, true);
    const double da = std::abs (a.get ("mixNoiseDb") - (-6.0)), dbb = std::abs (b.get ("mixNoiseDb") - (-6.0));
    CHECK (da > 0.5);
    CHECK (dbb > 0.0);
    CHECK (dbb < da * 0.5);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_drag_up_turns_an_off_lane_on_in_the_same_step")
{
    Rig r;
    REQUIRE (r.get ("mixNoiseOn") == 0.0);   // the default: noise off
    GestureLog log;
    auto* on = r.proc->apvts.getParameter ("mixNoiseOn");
    on->addListener (&log);
    r.dragBy (Rig::wavePoint (MixStrip::noise), -15.0f);
    on->removeListener (&log);
    CHECK (r.get ("mixNoiseOn") == 1.0);
    CHECK (r.mix.isOn (MixStrip::noise));
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_drag_escape_puts_the_start_back")
{
    Rig r;
    r.mix.press (Rig::wavePoint (MixStrip::sub));
    for (int i = 1; i <= 8; ++i)
        r.mix.drag (Rig::wavePoint (MixStrip::sub) + juce::Point<float> (0.0f, -3.0f * static_cast<float> (i)), false);
    CHECK (r.get ("mixSubDb") > -6.0);
    CHECK (r.mix.cancelDrag());
    CHECK_THAT (r.get ("mixSubDb"), WithinAbs (-6.0, 1e-6));
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
    r.mix.release (Rig::wavePoint (MixStrip::sub));
    CHECK_THAT (r.get ("mixSubDb"), WithinAbs (-6.0, 1e-6));
    CHECK (r.opened.empty());
    CHECK_FALSE (r.mix.cancelDrag());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_mute_tap_on_the_glyph")
{
    Rig r;
    REQUIRE (r.get ("mixBodyOn") == 1.0);
    GestureLog log;
    auto* on = r.proc->apvts.getParameter ("mixBodyOn");
    on->addListener (&log);

    r.mix.press (Rig::glyphPoint (MixStrip::body));
    r.mix.release (Rig::glyphPoint (MixStrip::body));
    CHECK (r.get ("mixBodyOn") == 0.0);
    CHECK_FALSE (r.mix.isOn (MixStrip::body));
    CHECK_THAT (r.get ("mixBodyDb"), WithinAbs (0.0, 1e-6));   // the level stays
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
    CHECK (r.opened.empty());   // a glyph tap is not a panel tap

    r.mix.press (Rig::glyphPoint (MixStrip::body));
    r.mix.release (Rig::glyphPoint (MixStrip::body));
    on->removeListener (&log);
    CHECK (r.get ("mixBodyOn") == 1.0);
    CHECK (log.begins == 2);
    CHECK (log.ends == 2);

    // tick is off by default: a tap turns it on; a lane at -60 comes back with its default level
    r.set ("mixHitDb", -60.0);
    r.mix.press (Rig::glyphPoint (MixStrip::tick));
    r.mix.release (Rig::glyphPoint (MixStrip::tick));
    CHECK (r.get ("mixHitOn") == 1.0);
    CHECK_THAT (r.get ("mixHitDb"), WithinAbs (-8.0, 1e-6));

    // a drag that starts on the glyph does nothing
    const double before = r.get ("mixNoiseDb");
    r.dragBy (Rig::glyphPoint (MixStrip::noise), -30.0);
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (before, 1e-9));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_tap_on_the_wave_opens_the_lane")
{
    Rig r;
    for (int lane : { 0, 1, 3, 4 })
    {
        r.mix.press (Rig::wavePoint (lane));
        r.mix.release (Rig::wavePoint (lane));
    }
    CHECK (r.opened == std::vector<int> { 0, 1, 3, 4 });
    CHECK (r.loads == 0);
    CHECK (r.editBegins == 0);   // a tap on a wave changes nothing

    // a press that moves 3 px is still a tap, 5 px is a drag
    r.opened.clear();
    r.mix.press (Rig::wavePoint (0));
    r.mix.drag (Rig::wavePoint (0) + juce::Point<float> (0.0f, 3.0f), false);
    r.mix.release (Rig::wavePoint (0) + juce::Point<float> (0.0f, 3.0f));
    CHECK (r.opened.size() == 1);
    r.opened.clear();
    r.dragBy (Rig::wavePoint (0), 5.0f, 1);
    CHECK (r.opened.empty());

    // the second click of a double click is not a tap
    r.opened.clear();
    r.mix.press (Rig::wavePoint (3));
    r.mix.release (Rig::wavePoint (3), 2);
    CHECK (r.opened.empty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_sample_lane_without_file_calls_load")
{
    Rig r;
    r.mix.press (Rig::wavePoint (MixStrip::sample));
    r.mix.release (Rig::wavePoint (MixStrip::sample));
    r.mix.press (Rig::glyphPoint (MixStrip::sample));
    r.mix.release (Rig::glyphPoint (MixStrip::sample));
    CHECK (r.loads == 2);
    CHECK (r.opened.empty());
    CHECK (r.get ("mixSampleOn") == 0.0);

    r.mix.setSampleLoaded (true);
    r.mix.press (Rig::wavePoint (MixStrip::sample));
    r.mix.release (Rig::wavePoint (MixStrip::sample));
    CHECK (r.loads == 2);
    CHECK (r.opened == std::vector<int> { MixStrip::sample });
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_double_click_is_the_default")
{
    Rig r;
    r.set ("mixSubDb", 7.5);
    r.set ("mixSubOn", 0.0);
    r.mix.doubleClick (Rig::wavePoint (MixStrip::sub));
    CHECK_THAT (r.get ("mixSubDb"), WithinAbs (-6.0, 1e-6));
    CHECK (r.get ("mixSubOn") == 1.0);
    CHECK (r.editBegins == 1);
    CHECK (r.editEnds == 1);
    r.set ("mixBodyDb", -20.0);
    r.mix.doubleClick (Rig::glyphPoint (MixStrip::body));   // not on the glyph
    CHECK_THAT (r.get ("mixBodyDb"), WithinAbs (-20.0, 1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_wheel_and_arrows_step_the_lane")
{
    Rig r;
    r.mix.nudge (MixStrip::body, -0.5);
    CHECK_THAT (r.get ("mixBodyDb"), WithinAbs (-0.5, 1e-6));
    r.mix.setHot (MixStrip::noise, Rig::wavePoint (MixStrip::noise));
    CHECK (r.mix.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-5.9, 1e-4));
    CHECK (r.get ("mixNoiseOn") == 1.0);   // a change of the level turns the lane on
    CHECK (r.mix.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK_THAT (r.get ("mixNoiseDb"), WithinAbs (-6.0, 1e-6));
    CHECK (r.editBegins == 3);
    CHECK (r.editEnds == 3);
    r.set ("mixBodyDb", 12.0);
    r.mix.nudge (MixStrip::body, 5.0);
    CHECK (r.get ("mixBodyDb") == 12.0);   // the top of the range
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_host_change_repaints_the_lane")
{
    Rig r;
    r.repaints.clear();
    r.set ("mixNoiseDb", -20.0);
    REQUIRE_FALSE (r.repaints.empty());
    bool lane3 = false;
    for (const auto& rc : r.repaints)
        lane3 = lane3 || rc.intersects (MixStrip::laneRect (MixStrip::noise));
    CHECK (lane3);
    for (const auto& rc : r.repaints)
        CHECK_FALSE (rc.intersects (MixStrip::laneRect (MixStrip::body)));   // the other lanes are not drawn again
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_peaks_follow_the_stems_on_a_square_root_axis")
{
    Rig r;
    auto v = std::make_shared<bd::WaveView>();
    v->playedEndMs = 1600.0;
    v->peakDb = -6.0f;
    for (auto& s : v->stems)
    {
        s.topMs.assign (1600, 0.0f);
        s.botMs.assign (1600, 0.0f);
    }
    // body: full wave for the first 100 ms, a quarter of it for the rest
    auto& b = v->stems[bd::WaveView::body];
    for (std::size_t i = 0; i < 1600; ++i)
    {
        b.topMs[i] = i < 100 ? 1.0f : 0.25f;
        b.botMs[i] = i < 100 ? -0.5f : -0.125f;
    }
    r.mix.setView (v);
    CHECK_THAT (r.mix.axisMs(), WithinAbs (1600.0, 1e-9));
    // column x covers t = (x / 314)^2 * 1600 ms: x = 78 -> 98.7 ms (full), x = 80 -> 103.9 ms (a quarter)
    const auto c0 = r.mix.columnForTest (MixStrip::body, 20);
    CHECK_THAT (c0.hi, WithinAbs (1.0, 1e-6));
    CHECK_THAT (c0.lo, WithinAbs (-0.5, 1e-6));
    const auto c1 = r.mix.columnForTest (MixStrip::body, 200);
    CHECK_THAT (c1.hi, WithinAbs (0.25, 1e-6));
    CHECK_THAT (c1.lo, WithinAbs (-0.125, 1e-6));
    // the sqrt axis: the first 100 ms take 78 of 314 columns (a linear axis would give 20)
    int full = 0;
    for (int x = 0; x < MixStrip::kWaveW; ++x)
        full += r.mix.columnForTest (MixStrip::body, x).hi > 0.9f ? 1 : 0;
    CHECK (full >= 78);
    CHECK (full <= 82);
    // a silent lane stays flat
    CHECK (r.mix.columnForTest (MixStrip::noise, 100).hi == 0.0f);
    // the playhead column
    CHECK_THAT (r.mix.xOfMs (400.0), WithinAbs (157.0, 1e-9));   // sqrt(400 / 1600) * 314
    CHECK_THAT (r.mix.xOfMs (9999.0), WithinAbs (314.0, 1e-9));

    // a pending view: no stems, nothing to draw, the owner builds them
    auto p = std::make_shared<bd::WaveView>();
    p->stemsPending = true;
    p->playedEndMs = 800.0;
    r.mix.setView (p);
    CHECK (r.mix.stemsPending());
    CHECK (r.mix.columnForTest (MixStrip::body, 50).hi == 0.0f);
    r.mix.setView (nullptr);
    CHECK_FALSE (r.mix.stemsPending());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_playhead_repaints_a_thin_strip_and_idle_is_quiet")
{
    Rig r;
    r.mix.setView (fakeView());
    r.repaints.clear();
    r.mix.setPlayhead (-1.0);   // already none
    CHECK (r.repaints.empty());
    r.mix.setPlayhead (100.0);
    REQUIRE_FALSE (r.repaints.empty());
    for (const auto& rc : r.repaints)
        CHECK (rc.getWidth() <= 3);
    r.repaints.clear();
    r.mix.setPlayhead (100.0);   // the same time: no frame
    CHECK (r.repaints.empty());
    r.mix.setPlayhead (100.01);  // the same pixel column: no frame
    CHECK (r.repaints.empty());
    r.mix.setPlayhead (900.0);
    CHECK (r.repaints.size() == 2);   // where it was, where it is
    r.repaints.clear();
    r.mix.setPlayhead (-1.0);
    CHECK (r.repaints.size() == 1);
    r.repaints.clear();
    r.mix.setSampleLoaded (false);   // no change
    r.mix.setDropOver (false);
    CHECK (r.repaints.empty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_mix_look_png_and_lane_repaint_frame_at_2x")
{
    Rig r;
    r.mix.setView (fakeView());
    r.set ("mixHitOn", 1.0);
    r.set ("mixNoiseOn", 1.0);
    r.set ("mixNoiseDb", -14.0);
    r.mix.setPlayhead (300.0);
    r.mix.setHot (MixStrip::tick, Rig::wavePoint (MixStrip::tick));

    // The PNG for a human on the black of the console (the component itself is transparent).
    {
        juce::Image img (juce::Image::ARGB, MixStrip::kW * 2, MixStrip::kH * 2, true, juce::NativeImageType());
        {
            juce::Graphics g (img);
            g.fillAll (juce::Colours::black);
            g.addTransform (juce::AffineTransform::scale (2.0f));
            r.mix.paintEntireComponent (g, true);
        }
        auto file = bd::test::ui_support::snapshotDir().getChildFile ("ui_mix_strip.png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat png;
        CHECK (out.openedOk());
        CHECK (png.writeImageToStream (img, out));
    }

    // One lane repaint at the scale 2: the clip is the lane (the others are skipped), the native renderer.
    const float scale = 2.0f;
    juce::Image img (juce::Image::ARGB, MixStrip::kW * 2, MixStrip::kH * 2, true, juce::NativeImageType());
    auto frameMs = [&] (int lane) {
                std::vector<double> t;
        for (int i = 0; i < 120; ++i)
        {
            const double t0 = threadCpuMs();
            {
                juce::Graphics g (img);
                g.addTransform (juce::AffineTransform::scale (scale));
                g.reduceClipRegion (MixStrip::laneRect (lane));
                r.mix.paintEntireComponent (g, true);
            }
            if (i >= 20)   // the first frames bake the caches
                t.push_back (threadCpuMs() - t0);
        }
        std::sort (t.begin(), t.end());
        return t[t.size() / 2];
    };
    double worst = 0.0;
    for (int lane = 0; lane < MixStrip::kLanes; ++lane)
    {
        const double ms = frameMs (lane);
        WARN ("ui_mix lane " << MixStrip::laneName (lane) << " repaint @2, median cpu: " << ms << " ms");
        worst = std::max (worst, ms);
    }
#ifdef NDEBUG   // the limit is for the Release build; Debug is unoptimised and only prints the numbers (as test_ui_panels_fw.cpp)
    CHECK (worst <= 1.0);
#else
    (void) worst;
#endif
}
