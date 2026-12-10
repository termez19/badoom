// B3-A: the FILTER and WIDE panels (PanelFilter, PanelWide). Logic without pixels (handle <-> parameter both ways, defaults,
// Esc, arrows, rows, readouts); PNGs of each panel at @1 and @2 with the spectrum of a real render go to build/ui-snapshots.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/master/master_dsp.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/ui_math.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PanelWide.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
    // A UiContext with counters for the history hooks, and a counter of the host gestures of some parameters.
    struct Env
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        int begins = 0, ends = 0;
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };

        double plain (const char* id) const
        {
            auto* p = proc->apvts.getParameter (id);
            return static_cast<double> (p->convertFrom0to1 (p->getValue()));
        }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
    };

    struct GestureCount final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0, changes = 0;
        void parameterValueChanged (int, float) override { ++changes; }
        void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
    };

    struct Watch
    {
        Watch (Env& e, const char* id) : param (e.proc->apvts.getParameter (id)) { param->addListener (&count); }
        ~Watch() { param->removeListener (&count); }
        juce::RangedAudioParameter* param;
        GestureCount count;
    };

    // The sound of the root note as the worker builds it: buildPreMaster + finishTake + makeWaveView.
    std::shared_ptr<const bd::WaveView> realView (const bd::SoundSpec& spec, std::uint64_t generation)
    {
        bd::PreMaster pm = bd::buildPreMaster (spec, 0);
        if (spec.dirt.amount <= 0)
        {
            pm.loopIsH = true;
            std::vector<float>().swap (pm.loopMain);
        }
        const auto take = bd::finishTake (pm, spec.master);
        const auto made = bd::makeWaveView (*take, pm, spec);
        auto copy = std::make_shared<bd::WaveView> (*made);
        copy->generation = generation;
        return copy;
    }

    const bd::Preset& factory (const char* name)
    {
        for (const auto& p : bd::factoryPresets())
            if (p.name == name)
                return p;
        FAIL ("no factory preset " << name);
        return bd::factoryPresets().front();
    }

    juce::String plainText (const juce::String& marked) { return stripEmph (marked); }

    double cutoffOf (double amount) { return bd::master::cutoff (amount).hz; }

    void setFilter (Env& e, double amount, double res, int slope, bool keepSub = false)
    {
        e.set ("filterAmount", amount);
        e.set ("filterRes", res);
        e.set ("filterSlope", slope == 24 ? 1.0 : 0.0);
        e.set ("filterKeepSub", keepSub ? 1.0 : 0.0);
    }

    double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
}

// ================================================================================== FILTER

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_axes_and_page_constants")
{
    using F = PanelFilter;
    // S:1549: x = 20 Hz .. 20 kHz on 384 px, y = +15 .. -39 dB on 6 .. 170
    CHECK (F::xOfHz (20.0) == Approx (0.0).margin (1e-9));
    CHECK (F::xOfHz (20000.0) == Approx (384.0));
    CHECK (F::xOfHz (632.4555320336759) == Approx (192.0));
    for (double hz : { 20.0, 80.0, 440.0, 2000.0, 20000.0 })
        CHECK (F::hzOfX (F::xOfHz (hz)) == Approx (hz).epsilon (1e-9));
    CHECK (F::hzOfX (-30.0) == Approx (20.0));       // clamped to the picture
    CHECK (F::hzOfX (900.0) == Approx (20000.0));
    CHECK (F::yOfDb (15.0) == Approx (6.0));
    CHECK (F::yOfDb (-39.0) == Approx (170.0));
    CHECK (F::yOfDb (0.0) == Approx (6.0 + 15.0 / 54.0 * 164.0));
    for (double db : { 12.0, 0.0, -12.0, -24.0, -36.0 })
        CHECK (F::dbOfY (F::yOfDb (db)) == Approx (db).margin (1e-9));

    // Panel box: 420 wide like the page (S:171), head 20, picture 384 x 190
    Env env;
    PanelFilter p (env.ctx);
    CHECK (p.getWidth() == 420);
    CHECK (p.pic().getWidth() == 384);
    CHECK (p.pic().getHeight() == 190);
    CHECK (p.pic().getY() == p.contentBounds().getY() + 8);   // the picture is 8 px under the head (S:176)
    CHECK (p.modes().getY() == p.pic().getBottom() + 8);
    CHECK (p.modes().count() == 5);
    CHECK (p.getName() == "filter");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_resonance_from_height_and_set_xy")
{
    using F = PanelFilter;
    for (int slope : { 12, 24 })
    {
        CHECK (F::peakDb (slope, 0.9) > F::peakDb (slope, 0.4));
        CHECK (F::peakDb (slope, 0.4) > F::peakDb (slope, 0.0));
        // the peak of a resonance, asked back by its height (S:1555-1569)
        for (double r : { 0.0, 0.1, 0.25, 0.4, 0.62, 0.9 })
            CHECK (F::resFor (slope, F::yOfDb (F::peakDb (slope, r))) == Approx (r).margin (0.011));
        CHECK (F::resFor (slope, F::kT) == Approx (0.9));          // above the highest peak
        CHECK (F::resFor (slope, F::kB) == Approx (0.0));          // below the flattest curve
        CHECK (std::fmod (F::resFor (slope, 60.0) * 100.0, 1.0) == Approx (0.0).margin (1e-9));   // whole hundredths
    }

    // fSetXY (S:1570-1574)
    const double x192 = 192.0;   // 632.455 Hz
    auto lp = F::setXY (true, 12, 0.3, x192, F::yOfDb (0.0), false);
    CHECK (lp.amount == Approx (-std::log (20000.0 / 632.4555320336759) / std::log (250.0)).margin (0.0006));   // 0.001 grid
    CHECK (F::setXY (true, 12, 0.3, 384.0, 100.0, false).amount == 0.0);     // the right edge of a low-pass = off
    CHECK (F::setXY (true, 12, 0.3, 380.0, 100.0, false).amount == 0.0);     // |amount| < 0.03 = 0
    CHECK (F::setXY (false, 12, 0.3, 0.0, 100.0, false).amount == 0.0);      // the left edge of a high-pass = off
    CHECK (F::setXY (false, 12, 0.3, 384.0, 100.0, false).amount == Approx (1.0));   // HP travel ends at 2 kHz
    CHECK (F::setXY (false, 12, 0.3, 150.0, 100.0, false).amount
           == Approx (std::log (20.0 * std::pow (1000.0, 150.0 / 384.0) / 20.0) / std::log (100.0)).margin (0.0006));   // 296 Hz
    // the arrows keep the resonance
    CHECK (F::setXY (true, 24, 0.37, x192, 12.0, true).res == Approx (0.37));
    // a low-pass cutoff never goes under 80 Hz
    CHECK (F::setXY (true, 12, 0.0, 10.0, 100.0, false).amount == Approx (-1.0));
    // the amount is never -0
    CHECK_FALSE (std::signbit (F::setXY (true, 12, 0.0, 384.0, 100.0, false).amount));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_readouts_and_hz_text")
{
    using F = PanelFilter;
    CHECK (F::fmtHz (1264.911) == "1.26 kHz");
    CHECK (F::fmtHz (1000.0) == "1.00 kHz");
    CHECK (F::fmtHz (1125.0) == "1.13 kHz");   // JS toFixed: a tie goes up (1.125 is exact)
    CHECK (F::fmtHz (20000.0) == "20.00 kHz");
    CHECK (F::fmtHz (200.0) == "200 Hz");
    CHECK (F::fmtHz (99.96) == "100.0 Hz");     // under 100: one decimal, as the page's toFixed (1)
    CHECK (F::fmtHz (31.6228) == "31.6 Hz");

    Env env;
    PanelFilter p (env.ctx);
    // 1: default, off, low-pass remembered
    CHECK (plainText (p.readout()) == "lp   off");
    // 2: a low-pass with resonance and the steep slope
    setFilter (env, -0.5, 0.4, 24);
    CHECK (plainText (p.readout()) == "lp   1.26 kHz   res 40   24 dB");
    // 3: a high-pass
    setFilter (env, 0.5, 0.0, 12);
    CHECK (plainText (p.readout()) == "hp   200 Hz   res 0   12 dB");
    // 4: a low high-pass
    setFilter (env, 0.1, 0.9, 12);
    CHECK (plainText (p.readout()) == "hp   31.7 Hz   res 90   12 dB");   // 20 x 100^0.1 = 31.69
    // the values are the emphasized parts (S:1643): LP, number, res, slope; "off" alone when off
    CHECK (F::readoutFor (-0.5, true, 1264.9, 0.4, 24) == emph ("lp") + "   " + emph ("1.26") + " kHz   res " + emph ("40") + "   " + emph ("24") + " dB");
    CHECK (F::readoutFor (0.0, false, 20.0, 0.0, 12) == juce::String ("hp   ") + emph ("off"));
    // the type is remembered when it goes off: a high-pass off reads HP
    setFilter (env, 0.0, 0.0, 12);
    CHECK (plainText (p.readout()) == "hp   off");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_node_follows_the_parameters")
{
    using F = PanelFilter;
    Env env;
    PanelFilter p (env.ctx);

    // off: the node parks at the right edge (low-pass), on the 0 dB line, 5 px in
    auto n = p.nodePos();
    CHECK (n.x == Approx (379.0));
    CHECK (n.y == Approx (F::yOfDb (0.0)));

    // on the curve at the cutoff
    setFilter (env, -0.5, 0.4, 24);
    n = p.nodePos();
    bd::master::MasterSettings::Filter f;
    f.amount = -0.5; f.slope = 24; f.res = 0.4; f.keepSub = false;
    const double hz = cutoffOf (-0.5);
    CHECK (p.cutoffHz() == Approx (hz));
    CHECK (n.x == Approx (F::xOfHz (hz)).margin (1e-3));
    CHECK (n.y == Approx (std::clamp (F::yOfDb (bd::uimath::filterResponseDb (f, { hz })[0]), 6.0, 170.0)).margin (1e-3));
    CHECK (n.y < F::yOfDb (F::peakDb (24, 0.0)));   // a resonance lifts it over the flat one

    // a high-pass off waits at the left edge
    setFilter (env, 0.3, 0.0, 12);
    CHECK (p.nodePos().x == Approx (F::xOfHz (cutoffOf (0.3))).margin (1e-3));
    setFilter (env, 0.0, 0.0, 12);
    CHECK_FALSE (p.lowPass());
    CHECK (p.nodePos().x == Approx (5.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_drag_maps_the_node_to_the_parameters_and_back")
{
    using F = PanelFilter;
    Env env;
    PanelFilter p (env.ctx);
    setFilter (env, -0.5, 0.4, 24);
    Watch wa (env, "filterAmount"), wr (env, "filterRes");

    // pressed on the node: it stays under the hand, a move of dx moves the cutoff by dx px (S:1647)
    const auto n = p.nodePos();
    const double slopeNow = 24, resNow = env.plain ("filterRes");
    p.pic().press (n);
    CHECK (p.pic().heldId() == F::kNodeId);
    p.pic().move (n + juce::Point<float> (40.0f, 0.0f), false);
    const auto expect = F::setXY (true, static_cast<int> (slopeNow), resNow, n.x + 40.0, F::yOfDb (F::peakDb (24, resNow)), false);
    CHECK (env.plain ("filterAmount") == Approx (expect.amount).margin (0.0006));
    CHECK (env.plain ("filterRes") == Approx (resNow).margin (0.011));
    CHECK (env.begins == 1);
    p.pic().move (n + juce::Point<float> (60.0f, -20.0f), false);   // a second move, one gesture
    const auto expect2 = F::setXY (true, 24, resNow, n.x + 60.0, F::yOfDb (F::peakDb (24, resNow)) - 20.0, false);
    CHECK (env.plain ("filterAmount") == Approx (expect2.amount).margin (0.0006));
    CHECK (env.plain ("filterRes") == Approx (expect2.res).margin (0.011));
    CHECK (env.plain ("filterRes") > resNow);   // up = more resonance
    p.pic().release();
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK (wa.count.begins == 1);   // one host gesture per parameter and drag
    CHECK (wa.count.ends == 1);
    CHECK (wr.count.begins == 1);
    CHECK (wr.count.ends == 1);

    // and back: the node is where the parameters say
    const auto m = p.nodePos();
    CHECK (m.x == Approx (F::xOfHz (p.cutoffHz())).margin (1e-3));

    // an empty place moves the node relative; it does not jump to the mouse (S:1688)
    setFilter (env, -0.5, 0.4, 24);
    const double a0 = env.plain ("filterAmount");
    p.pic().press ({ 30.0f, 150.0f });
    p.pic().move ({ 30.0f, 150.0f }, false);
    CHECK (env.plain ("filterAmount") == Approx (a0));   // no motion, no change
    p.pic().move ({ 38.0f, 150.0f }, false);
    const auto step = F::setXY (true, 24, 0.4, F::xOfHz (cutoffOf (-0.5)) + 8.0, F::yOfDb (F::peakDb (24, 0.4)) + 0.0, false);
    CHECK (env.plain ("filterAmount") > a0);   // right = a higher cutoff = less low-pass
    CHECK (env.plain ("filterAmount") == Approx (step.amount).margin (0.0006));
    p.pic().release();

    // Shift: steps times 0.2
    setFilter (env, -0.5, 0.4, 24);
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (50.0f, 0.0f), true);
    const auto fine = F::setXY (true, 24, 0.4, F::xOfHz (cutoffOf (-0.5)) + 10.0, F::yOfDb (F::peakDb (24, 0.4)), false);
    CHECK (env.plain ("filterAmount") == Approx (fine.amount).margin (0.0006));
    p.pic().release();

    // dragging to the right edge = off, and the filter stays a low-pass
    setFilter (env, -0.5, 0.4, 24);
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (500.0f, 0.0f), false);
    CHECK (env.plain ("filterAmount") == 0.0);
    CHECK (p.lowPass());
    p.pic().release();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_default_double_click_and_type_memory")
{
    Env env;
    PanelFilter p (env.ctx);

    // off at first: double-click goes back to where it was (the page's default -0.5)
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("filterAmount") == Approx (-0.5));
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    // and off again
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("filterAmount") == 0.0);

    // a high-pass: off and back keeps its place and its type
    env.set ("filterAmount", 0.62);
    p.pic().doubleClick ({ 100.0f, 100.0f });   // an empty place = the main handle (S:1695)
    CHECK (env.plain ("filterAmount") == 0.0);
    CHECK_FALSE (p.lowPass());
    CHECK (plainText (p.readout()).startsWith ("hp"));
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("filterAmount") == Approx (0.62));

    // a drag in the picture changes the remembered place: back goes to the dragged value
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (-30.0f, 0.0f), false);
    p.pic().release();
    const double dragged = env.plain ("filterAmount");
    CHECK (dragged < 0.62);
    p.pic().doubleClick (p.nodePos());
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("filterAmount") == Approx (dragged));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_esc_puts_the_start_values_back")
{
    Env env;
    PanelFilter p (env.ctx);
    setFilter (env, -0.5, 0.4, 24);
    Watch wa (env, "filterAmount"), wr (env, "filterRes");
    const double a0 = env.plain ("filterAmount"), r0 = env.plain ("filterRes");

    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (70.0f, -40.0f), false);
    CHECK (env.plain ("filterAmount") != Approx (a0));
    CHECK (p.pic().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (env.plain ("filterAmount") == Approx (a0));
    CHECK (env.plain ("filterRes") == Approx (r0));
    CHECK (wa.count.begins == 1);   // the host sees one closed gesture
    CHECK (wa.count.ends == 1);
    CHECK (wr.count.begins == 1);
    CHECK (wr.count.ends == 1);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK_FALSE (p.pic().dragging());
    // Esc with nothing in the hand is not taken (the host closes the panel)
    CHECK_FALSE (p.pic().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    // a press without a move opens no gesture
    p.pic().press (p.nodePos());
    p.pic().release();
    CHECK (wa.count.begins == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_arrows_step_resonance_and_cutoff")
{
    using F = PanelFilter;
    Env env;
    PanelFilter p (env.ctx);
    setFilter (env, -0.5, 0.4, 24);
    const auto key = [&] (int code, bool shift = false) {
        return p.pic().keyPressed (juce::KeyPress (code, shift ? juce::ModifierKeys::shiftModifier : juce::ModifierKeys::noModifiers, 0));
    };

    // up / down = resonance +-0.05 (Shift 0.01), clamped 0 .. 0.9
    CHECK (key (juce::KeyPress::upKey));
    CHECK (env.plain ("filterRes") == Approx (0.45));
    CHECK (key (juce::KeyPress::downKey, true));
    CHECK (env.plain ("filterRes") == Approx (0.44));
    env.set ("filterRes", 0.88);
    CHECK (key (juce::KeyPress::upKey));
    CHECK (env.plain ("filterRes") == Approx (0.9));
    env.set ("filterRes", 0.02);
    CHECK (key (juce::KeyPress::downKey));
    CHECK (env.plain ("filterRes") == Approx (0.0));
    CHECK (env.plain ("filterAmount") == Approx (-0.5));   // only the resonance moved

    // left / right = the cutoff by 8 px (Shift 1.6), the resonance stays
    env.set ("filterRes", 0.4);
    const double x0 = F::xOfHz (cutoffOf (-0.5));
    CHECK (key (juce::KeyPress::rightKey));
    CHECK (env.plain ("filterAmount") == Approx (F::setXY (true, 24, 0.4, x0 + 8.0, 0.0, true).amount).margin (0.0006));
    CHECK (env.plain ("filterRes") == Approx (0.4));
    setFilter (env, -0.5, 0.4, 24);
    CHECK (key (juce::KeyPress::leftKey, true));
    CHECK (env.plain ("filterAmount") == Approx (F::setXY (true, 24, 0.4, x0 - 1.6, 0.0, true).amount).margin (0.0006));
    CHECK (env.begins == 6);
    CHECK (env.ends == 6);   // one complete edit per key (S:1652)

    // arrows to the right edge turn a low-pass off, as the drag does
    setFilter (env, -0.9, 0.0, 12);
    for (int i = 0; i < 60; ++i)
        key (juce::KeyPress::rightKey);
    CHECK (env.plain ("filterAmount") == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_row_type_slope_keep_sub_and_blurbs")
{
    Env env;
    PanelFilter p (env.ctx);
    auto& row = p.modes();
    setFilter (env, -0.5, 0.2, 12);
    CHECK (row.isOn (0));
    CHECK_FALSE (row.isOn (1));
    CHECK (row.isOn (2));
    CHECK_FALSE (row.isOn (3));
    CHECK_FALSE (row.isOn (4));

    // keep sub is dim on a low-pass and a click does nothing there (S:1604)
    row.click (4);
    CHECK (env.plain ("filterKeepSub") == 0.0);

    // low -> high: the cutoff stays where it is in Hz as far as the new travel goes (S:1575)
    const double hz = cutoffOf (-0.5);   // 1265 Hz: inside the high-pass travel (20..2000)
    row.click (1);
    CHECK_FALSE (p.lowPass());
    CHECK (row.isOn (1));
    CHECK_FALSE (row.isOn (0));
    CHECK (env.plain ("filterAmount") > 0.0);
    CHECK (cutoffOf (env.plain ("filterAmount")) == Approx (hz).epsilon (0.003));
    CHECK (env.begins == 2);   // the dead click on keep sub and this one: one edit each

    // keep sub works on a high-pass and is not greyed
    row.click (4);
    CHECK (env.plain ("filterKeepSub") == 1.0);
    CHECK (row.isOn (4));
    row.click (4);
    CHECK (env.plain ("filterKeepSub") == 0.0);

    // 12 | 24
    row.click (3);
    CHECK (env.plain ("filterSlope") == 1.0);
    CHECK (row.isOn (3));
    CHECK_FALSE (row.isOn (2));
    row.click (2);
    CHECK (env.plain ("filterSlope") == 0.0);

    // back to a low-pass: a cutoff above the low-pass floor of 80 Hz keeps its Hz
    row.click (0);
    CHECK (p.lowPass());
    CHECK (cutoffOf (env.plain ("filterAmount")) == Approx (hz).epsilon (0.003));

    // a cutoff past the travel of the other type goes to its end: HP at 20 kHz-ish does not exist
    env.set ("filterAmount", -0.04);   // 20000 * (80/20000)^0.04 = 16 kHz
    row.click (1);
    CHECK (env.plain ("filterAmount") == Approx (1.0).margin (0.006));   // beyond the 2 kHz end of the high-pass

    // the type is remembered while the filter is off: switching it off-state only changes the memory
    env.set ("filterAmount", 0.0);
    const double before = env.plain ("filterAmount");
    row.click (0);
    CHECK (env.plain ("filterAmount") == before);
    CHECK (p.lowPass());
    CHECK (row.isOn (0));
    CHECK (p.nodePos().x == Approx (379.0));   // a low-pass waits at the right edge
    row.click (1);
    CHECK_FALSE (p.lowPass());
    CHECK (p.nodePos().x == Approx (5.0));

    // blurbs: the default one under the row, the button's words while hovered (S:1597-1608)
    CHECK (row.blurbShown() == "grab the node: left or right = cutoff, up or down = resonance");
    row.setHover (0);
    CHECK (row.blurbShown() == "low-pass: takes the highs away, above the node");
    row.setHover (1);
    CHECK (row.blurbShown() == "high-pass: takes the lows away, below the node");
    row.setHover (2);
    CHECK (row.blurbShown() == "gentle slope, 12 dB per octave");
    row.setHover (3);
    CHECK (row.blurbShown() == "steep slope, 24 dB per octave");
    row.setHover (4);
    CHECK (row.blurbShown() == "the high-pass leaves the lows under about 90 Hz alone");
    row.setHover (-1);
    CHECK (row.blurbShown() == "grab the node: left or right = cutoff, up or down = resonance");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_filter_hint_plate_and_host_changes_follow")
{
    Env env;
    PanelFilter p (env.ctx);
    setFilter (env, -0.5, 0.4, 24);
    // a change from the host (automation, preset) is on the head and the row without the panel doing anything
    CHECK (plainText (p.readout()) == "lp   1.26 kHz   res 40   24 dB");
    env.set ("filterAmount", 0.5);
    CHECK_FALSE (p.modes().isOn (0));
    CHECK (p.modes().isOn (1));
    CHECK_FALSE (p.modes().buttonBounds (4).isEmpty());
    // the plate near the node while it is held (S:1651)
    env.set ("filterAmount", -0.5);
    const auto handles = p.pic().handles();
    REQUIRE (handles.size() == 1);
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (1.0f, 0.0f), false);
    const auto h = p.pic().handles()[0];
    CHECK (h.hint().isNotEmpty());
    CHECK (h.hint().startsWith ("1."));
    CHECK (h.hint().contains ("res 40"));
    p.pic().release();
    env.set ("filterAmount", 0.0);
    CHECK (p.pic().handles()[0].hint() == "off");
    CHECK (p.pic().handles()[0].off);
}

// ================================================================================== WIDE (the frequency fan, W4-D)

namespace
{
    // Fixed answer about reduced motion, so the fold of the mono check is the same everywhere.
    struct MotionOn
    {
        explicit MotionOn (bool reduced) { setMotionReducedForTest (reduced); }
        ~MotionOn() { setMotionReducedForTest (std::nullopt); }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_wide_axes_and_constants")
{
    using W = PanelWide;
    // the axis: 20 Hz .. 20 kHz on x0 = 16 .. x1 = 358, log
    CHECK (W::xOfHz (20.0) == Approx (16.0));
    CHECK (W::xOfHz (20000.0) == Approx (358.0));
    CHECK (W::xOfHz (632.455532) == Approx (16.0 + 0.5 * 342.0).margin (0.01));
    for (double hz : { 20.0, 300.0, 1500.0, 8000.0, 20000.0 })
        CHECK (W::hzOfX (W::xOfHz (hz)) == Approx (hz).epsilon (1e-9));
    CHECK (W::hzOfX (-50.0) == Approx (20.0));      // clamped
    CHECK (W::hzOfX (900.0) == Approx (20000.0));
    CHECK (W::halfLine (0.0) == Approx (0.6));
    CHECK (W::halfLine (1.0) == Approx (1.7));
    CHECK (W::fanEdgeHz (1500.0) == Approx (3000.0));
    CHECK (W::fanEdgeHz (8000.0) == Approx (W::hzOfX (W::kX1 - 22.0)));   // the edge handle stays on the picture

    // the xy point: x = the crossover in steps of 10 Hz (300 .. 8000), up = the width (H / 2 px = 100 %)
    auto s = W::setPoint (W::xOfHz (2000.0), W::kH * 0.25);
    CHECK (s.xover == Approx (2000.0).margin (10.0));
    CHECK (s.amount == Approx (0.5));
    s = W::setPoint (W::xOfHz (50.0), -30.0);      // left of 300 Hz and below the line: the ends of the travel
    CHECK (s.xover == Approx (300.0));
    CHECK (s.amount == 0.0);
    s = W::setPoint (W::xOfHz (15000.0), 500.0);
    CHECK (s.xover == Approx (8000.0));
    CHECK (s.amount == Approx (1.0));
    CHECK (W::amountFromEdge (W::kH * 0.5) == Approx (0.5));   // an edge goes the whole H
    CHECK (W::amountFromEdge (999.0) == Approx (1.0));
    CHECK (W::amountFromEdge (-4.0) == 0.0);

    // arrows: left / right = the crossover, up / down = the width
    s = W::keyStep (0.5, 1500, 1, 0, false);
    CHECK (s.xover == Approx (1780));   // 1500 x 2^(1/4) = 1783.8
    CHECK (s.amount == Approx (0.5));
    s = W::keyStep (0.5, 1500, -1, 0, true);
    CHECK (s.xover == Approx (1460));   // 1500 x 2^(-1/24) = 1457.4, in steps of 10
    s = W::keyStep (0.5, 1500, 0, 1, false);
    CHECK (s.amount == Approx (0.55));
    CHECK (s.xover == Approx (1500));
    s = W::keyStep (0.5, 1500, 0, -1, true);
    CHECK (s.amount == Approx (0.49));
    s = W::keyStep (0.98, 7900, 1, 1, false);
    CHECK (s.amount == Approx (1.0));
    CHECK (s.xover == Approx (8000));
    s = W::keyStep (0.02, 310, -1, -1, false);
    CHECK (s.amount == Approx (0.0));
    CHECK (s.xover == Approx (300));

    CHECK (W::hzK (1500) == "1.5k");
    CHECK (W::hzK (8000) == "8.0k");
    CHECK (W::hzK (12000) == "12k");
    CHECK (W::hzK (850) == "850");
    CHECK (W::hzK (300) == "300");

    Env env;
    PanelWide p (env.ctx);
    CHECK (p.getWidth() == 420);                       // 382 of content in the 420 px slot
    CHECK (p.contentBounds().getWidth() == 382);
    CHECK (p.contentBounds().getHeight() <= 380);      // the slot is 432 high: 380 + the head and the padding
    CHECK (p.getHeight() <= 432);
    CHECK (p.pic().getWidth() == 382);
    CHECK (p.pic().getHeight() == 200);
    CHECK (p.getName() == "wide");
    CHECK (p.modes().count() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_wide_readouts")
{
    using W = PanelWide;
    CHECK (plainText (W::readoutFor (0.55, 1500)) == "width 55   mono below 1.5k");
    CHECK (plainText (W::readoutFor (0.0, 8000)) == "width 0   mono below 8.0k");
    CHECK (plainText (W::readoutFor (1.0, 300)) == "width 100   mono below 300");
    CHECK (W::readoutFor (0.5, 1500) == "width " + emph ("50") + "   mono below " + emph ("1.5k"));

    Env env;
    PanelWide p (env.ctx);
    CHECK (plainText (p.readout()) == "width 0   mono below 1.5k");   // the defaults: width 0, crossover 1500
    env.set ("wideAmount", 0.5);
    CHECK (plainText (p.readout()) == "width 50   mono below 1.5k");
    env.set ("wideXover", 3200);
    env.set ("wideAmount", 0.37);
    CHECK (plainText (p.readout()) == "width 37   mono below 3.2k");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_wide_esc_arrows_and_reset")
{
    using W = PanelWide;
    Env env;
    PanelWide p (env.ctx);
    env.set ("wideAmount", 0.7);
    env.set ("wideXover", 4000);

    // double-click on the point (or an empty place, or an edge) = the default: no width, 1500 Hz, one history step
    const int b0 = env.begins;
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("wideAmount") == 0.0);
    CHECK (env.plain ("wideXover") == Approx (1500));
    CHECK (env.begins == b0 + 1);
    CHECK (env.ends == env.begins);
    env.set ("wideAmount", 0.7);
    env.set ("wideXover", 4000);
    p.pic().doubleClick ({ 60.0f, 150.0f });
    CHECK (env.plain ("wideAmount") == 0.0);
    CHECK (env.plain ("wideXover") == Approx (1500));
    env.set ("wideAmount", 0.7);
    env.set ("wideXover", 4000);
    const auto top = p.edgePos (true);
    p.pic().doubleClick ({ top.x + 40.0f, top.y });
    CHECK (env.plain ("wideAmount") == 0.0);
    CHECK (env.plain ("wideXover") == Approx (1500));

    // Esc in a drag of the point puts both values back
    env.set ("wideAmount", 0.5);
    env.set ("wideXover", 1500);
    Watch wa (env, "wideAmount"), wx (env, "wideXover");
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (30.0f, -10.0f), false);
    CHECK (env.plain ("wideXover") != Approx (1500));
    CHECK (p.pic().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (env.plain ("wideAmount") == Approx (0.5));
    CHECK (env.plain ("wideXover") == Approx (1500));
    CHECK (wa.count.begins == 1);
    CHECK (wa.count.ends == 1);
    CHECK (wx.count.begins == 1);
    CHECK (wx.count.ends == 1);

    // arrows: left / right = the crossover, up / down = the width; one complete edit per key
    const auto key = [&] (int code, bool shift = false) {
        return p.pic().keyPressed (juce::KeyPress (code, shift ? juce::ModifierKeys::shiftModifier : juce::ModifierKeys::noModifiers, 0));
    };
    const int b1 = env.begins;
    CHECK (key (juce::KeyPress::upKey));
    CHECK (env.plain ("wideAmount") == Approx (0.55));
    CHECK (key (juce::KeyPress::downKey, true));
    CHECK (env.plain ("wideAmount") == Approx (0.54));
    CHECK (key (juce::KeyPress::rightKey));
    CHECK (env.plain ("wideXover") == Approx (1780).margin (1.0));
    CHECK (key (juce::KeyPress::leftKey, true));
    CHECK (env.plain ("wideXover") == Approx (1780.0 * std::pow (2.0, -1.0 / 24.0)).margin (10.0));
    CHECK (env.begins == b1 + 4);
    CHECK (env.ends == env.begins);
    (void) W::kPointId;
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_wide_mono_check_button")
{
    MotionOn motion (false);
    Env env;
    env.anim.setManualClock (true);
    PanelWide p (env.ctx);
    auto& row = p.modes();
    REQUIRE (row.count() == 1);
    CHECK_FALSE (row.isOn (0));
    CHECK (env.plain ("wideMonoCheck") == 0.0);
    env.set ("wideAmount", 0.6);
    const auto openTop = p.edgePos (true);

    row.click (0);
    CHECK (env.plain ("wideMonoCheck") == 1.0);
    CHECK (row.isOn (0));
    CHECK (p.monoCheck());
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    // the fan folds in 150 ms, frames only while it moves
    CHECK (env.anim.running());
    CHECK (p.fold() == 0.0);
    env.anim.tickForTest (50.0);
    CHECK (p.fold() > 0.0);
    CHECK (p.fold() < 1.0);
    env.anim.tickForTest (50.0);
    env.anim.tickForTest (50.0);
    env.anim.tickForTest (50.0);
    CHECK (p.fold() == 1.0);
    CHECK_FALSE (env.anim.running());                 // idle again: 0 frames
    CHECK (p.edgePos (true).y > openTop.y + 10.0f);   // the edge came down to the line
    CHECK (p.edgePos (true).y < PanelWide::kCy);
    // the parameter is untouched by the fold
    CHECK (env.plain ("wideAmount") == Approx (0.6));

    // open again
    row.click (0);
    CHECK (env.plain ("wideMonoCheck") == 0.0);
    CHECK_FALSE (row.isOn (0));
    for (int i = 0; i < 5; ++i)
        env.anim.tickForTest (50.0);
    CHECK (p.fold() == 0.0);
    CHECK (p.edgePos (true).y == Approx (openTop.y));
    CHECK_FALSE (env.anim.running());

    // from the host; with reduced motion it is at once
    {
        MotionOn reduced (true);
        env.set ("wideMonoCheck", 1.0);
        CHECK (row.isOn (0));
        CHECK (p.fold() == 1.0);
        CHECK_FALSE (env.anim.running());
        env.set ("wideMonoCheck", 0.0);
        CHECK (p.fold() == 0.0);
    }

    // words
    CHECK (row.blurbShown() == "drag the point: sideways = mono below, up / down = width");
    row.setHover (0);
    CHECK (row.blurbShown() == "listen to left + right added together. a listening aid: it is never saved in the file");
    row.setHover (-1);
    CHECK (row.blurbShown() == "drag the point: sideways = mono below, up / down = width");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_wide_scope_shows_the_sound")
{
    Env env;
    PanelWide p (env.ctx);
    const auto view = realView (factory ("Start 808").spec, 1);
    CHECK (p.cloudCountForTest() == 0);               // no view: no dots
    p.setView (view);
    env.set ("wideAmount", 0.5);
    CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 1.0f, "ui_wide4_scope").getSize() > 3000);
    CHECK (p.cloudCountForTest() > 500);
}

// ================================================================================== pictures

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_png_filter_1x_2x_real_spectrum_and_cache")
{
    Env env;
    const auto before = cacheBytes();
    const auto view = realView (factory ("Start 808").spec, 1);
    // the spectrum of a real render: its loudest place is -6 dB (the page's shift is in already)
    const float peak = *std::max_element (view->specDb.begin(), view->specDb.end());
    CHECK (peak == Approx (-6.0f).margin (0.01f));
    {
        PanelFilter p (env.ctx);
        p.setView (view);
        setFilter (env, -0.55, 0.45, 24);

        for (float scale : { 1.0f, 2.0f })
        {
            const auto name = std::string ("ui_b3a_filter_lp_") + (scale == 1.0f ? "1x" : "2x");
            const auto f = renderToPng (p, p.getWidth(), p.getHeight(), scale, name);
            INFO (f.getFullPathName().toStdString());
            CHECK (f.existsAsFile());
            CHECK (f.getSize() > 3000);
        }
        CHECK (p.glow().bakes() == 2);       // one image per physical scale, once
        CHECK (p.glow().bytes() > 0);
        CHECK (cacheBytes() >= before + p.glow().bytes());
        // the same values drawn again do not bake again
        renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_filter_lp_2x");
        CHECK (p.glow().bakes() == 2);
    }
    CHECK (cacheBytes() == before);   // freed with the panel
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_png_filter_states")
{
    Env env;
    const auto view = realView (factory ("Start 808").spec, 1);
    PanelFilter p (env.ctx);
    p.setView (view);
    const auto png = [&] (const char* name) {
        for (float scale : { 1.0f, 2.0f })
        {
            const auto f = renderToPng (p, p.getWidth(), p.getHeight(), scale, std::string (name) + (scale == 1.0f ? "_1x" : "_2x"));
            INFO (f.getFullPathName().toStdString());
            CHECK (f.existsAsFile());
            CHECK (f.getSize() > 3000);
        }
    };

    setFilter (env, 0.0, 0.0, 12);
    p.pic().setHover (p.nodePos());
    png ("ui_b3a_filter_off_hover");
    p.pic().clearHover();

    setFilter (env, 0.48, 0.2, 12, true);   // a high-pass with keep sub lit
    png ("ui_b3a_filter_hp_keepsub");

    setFilter (env, -0.5, 0.7, 24);
    p.modes().setHover (3);
    png ("ui_b3a_filter_lp_res70");
    p.modes().setHover (-1);

    // a node in the hand: the lit disc, the plate, no halo
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (6.0f, -4.0f), false);
    CHECK (p.pic().live());
    png ("ui_b3a_filter_held");
    const int bakesLive = p.glow().bakes();
    // the live curve is baked again for each new value (no halo, 2 layers), at most once per move
    p.pic().move (p.nodePos() + juce::Point<float> (6.0f, 0.0f), false);
    renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_filter_held_2x");
    CHECK (p.glow().bakes() >= bakesLive);
    p.pic().release();

    // no spectrum (no view yet): the curve alone
    p.setView (nullptr);
    setFilter (env, -0.5, 0.0, 12);
    png ("ui_b3a_filter_no_view");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_png_wide_1x_2x_real_spectrum_and_cache")
{
    MotionOn motion (true);   // no fold animation: the pictures are of the state itself
    Env env;
    const auto before = cacheBytes();
    const auto view = realView (factory ("Start 808").spec, 1);
    {
        PanelWide p (env.ctx);
        p.setView (view);
        env.set ("wideAmount", 0.62);
        env.set ("wideXover", 1500);
        for (float scale : { 1.0f, 2.0f })
        {
            const auto f = renderToPng (p, p.getWidth(), p.getHeight(), scale, std::string ("ui_b3a_wide_62_") + (scale == 1.0f ? "1x" : "2x"));
            INFO (f.getFullPathName().toStdString());
            CHECK (f.existsAsFile());
            CHECK (f.getSize() > 3000);
        }
        CHECK (p.glow().bakes() == 2);
        CHECK (cacheBytes() >= before + p.glow().bytes());

        env.set ("wideAmount", 0.0);   // mono: the fan is one thin line
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_wide_mono_2x").existsAsFile());
        env.set ("wideAmount", 1.0);
        env.set ("wideXover", 400);
        env.set ("wideMonoCheck", 1.0);   // folded to grey
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 1.0f, "ui_b3a_wide_full_1x").existsAsFile());
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_wide_full_2x").existsAsFile());
        env.set ("wideMonoCheck", 0.0);

        // the point in the hand and an edge hovered
        env.set ("wideAmount", 0.45);
        env.set ("wideXover", 3000);
        p.pic().press (p.nodePos());
        p.pic().move (p.nodePos() + juce::Point<float> (4.0f, -3.0f), false);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_wide_held_2x").existsAsFile());
        p.pic().release();
        const auto top = p.edgePos (true);
        p.pic().setHover ({ top.x + 40.0f, top.y + 1.0f });
        CHECK (p.pic().hoverId() == PanelWide::kTopEdgeId);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3a_wide_edge_hover_2x").existsAsFile());
    }
    CHECK (cacheBytes() == before);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3a_live_drag_cost")
{
    // A drag re-bakes the curve glow on each move (no halo). Measured here (Release): the numbers go to the report; the test
    // fails only if the picture alone takes more than 16 ms per move on average (a frame at 60 Hz).
    Env env;
    const auto view = realView (factory ("Start 808").spec, 1);
    PanelFilter p (env.ctx);
    p.setView (view);
    setFilter (env, -0.5, 0.4, 24);
    for (float scale : { 1.0f, 2.0f })
    {
        renderImage (p.pic(), 384, 190, scale);   // warm up
        p.pic().press (p.nodePos());
        constexpr int kMoves = 40;
        double worst = 0, total = 0;
        const int bakes0 = p.glow().bakes();
        for (int i = 1; i <= kMoves; ++i)
        {
            p.pic().move (juce::Point<float> (p.nodePos().x + (i % 2 ? 3.0f : -2.0f), p.nodePos().y), false);
            const double t0 = nowMs();
            renderImage (p.pic(), 384, 190, scale);
            const double ms = nowMs() - t0;
            worst = std::max (worst, ms);
            total += ms;
        }
        p.pic().release();
        std::fprintf (stderr, "[ui_b3a] filter picture during a drag at @%.0f: render avg %.2f ms, worst %.2f ms, %d bakes in %d moves\n",
                      static_cast<double> (scale), total / kMoves, worst, p.glow().bakes() - bakes0, kMoves);
#ifdef NDEBUG   // the limit is for the Release build; Debug is unoptimised and only prints the numbers
        CHECK (total / kMoves < 16.0);
#endif
    }
}
