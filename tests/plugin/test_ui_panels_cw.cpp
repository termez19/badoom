// B3-B: the CLIP and WAVE panels. Logic without pixels (handle <-> parameter maps both ways, defaults, Esc, arrows, one gesture
// per drag, readouts); PNGs of both panels at @1 and @2 for a human to look at (never compared, PLAN C9).
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelClip.h"
#include "plugin/ui/PanelWave.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
    // Host gestures per parameter.
    struct GestureCount : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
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
        // Every watched parameter got `n` complete host gestures (begin and end balanced).
        void expectGestures (int n, const char* id)
        {
            INFO (id);
            CHECK (counts[id]->begins == n);
            CHECK (counts[id]->ends == n);
        }
    };

    PicHandle handleOf (PicCanvas& c, int id)
    {
        for (const auto& h : c.handles())
            if (h.id == id)
                return h;
        FAIL ("no handle " << id);
        return {};
    }

    // Where to press a handle (the tip of a line sits at its right end; a point on the line is x = 170).
    juce::Point<float> at (const PicHandle& h)
    {
        if (h.kind == PicHandle::Kind::hline)
            return { 170.0f, h.y };
        return { h.x, h.y };
    }

    // The sound of the root note as the worker builds it: buildPreMaster + finishTake + makeWaveView.
    std::shared_ptr<const bd::WaveView> realView (const bd::SoundSpec& spec)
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
        copy->generation = 1;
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
}

// ======================================================================= CLIP
// W4-C: the loupe panel (PLAN v3.1 sec. 1). The handle <-> parameter maps are checked without a view: the loupe is then empty, the
// strip runs 0..250 ms with the loudest peak at 0, so the release node sits at release * 1.36 px.

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_panel_shape")
{
    Env e;
    PanelClip p (e.ctx);
    CHECK (p.getName() == "clip");
    CHECK (p.getWidth() == Panel::outerW (PanelClip::kContentW));
    CHECK (p.getHeight() == Panel::outerH (PanelClip::kContentH));
    CHECK (p.canvas().getWidth() == 382);
    CHECK (p.canvas().getHeight() == 252);
    CHECK (p.canvas().getY() == p.contentBounds().getY() + 8);   // the picture 8 px under the head
    CHECK (p.modes().getY() == p.canvas().getBottom() + 12);     // the row of modes 12 px under it
    CHECK (p.modes().count() == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_handles_follow_params")
{
    Env e;
    PanelClip p (e.ctx);
    setPlain (*e.proc, "outPush", 0.5);
    setPlain (*e.proc, "outCeiling", -6.0);
    setPlain (*e.proc, "outKnee", 0.5);
    setPlain (*e.proc, "outRelease", 120.0);
    setPlain (*e.proc, "outMode", 2);   // both: every handle is there

    const double c = std::pow (10.0, -6.0 / 20.0);   // the ceiling as amplitude
    const auto push = handleOf (p.canvas(), PanelClip::push);   // the grip of the wave, on the zero line
    CHECK (push.x == Approx (PanelClip::kPushGripX));
    CHECK (push.y == Approx (95.0f));
    CHECK (push.main);
    CHECK_FALSE (push.off);
    CHECK (PicCanvas::axisOf (push) == HandleArt::Axis::y);

    const auto top = handleOf (p.canvas(), PanelClip::ceiling);   // two lines, mirrored round the zero line
    const auto low = handleOf (p.canvas(), PanelClip::ceilingLow);
    CHECK (top.kind == PicHandle::Kind::hline);
    CHECK (top.y == Approx (95.0 - c * 73.6).margin (1e-3));
    CHECK (low.y == Approx (95.0 + c * 73.6).margin (1e-3));
    CHECK (top.a0 == 0.0f);
    CHECK (top.a1 == Approx (PanelClip::kCeilingGripX));

    const auto knee = handleOf (p.canvas(), PanelClip::knee);   // the lower edge of the soft zone: ceiling x (1 - 0.9 knee)
    CHECK (knee.x == Approx (PanelClip::kKneeX));
    CHECK (knee.y == Approx (95.0 - c * (1.0 - 0.45) * 73.6).margin (1e-3));
    CHECK (PicCanvas::axisOf (knee) == HandleArt::Axis::y);

    const auto rel = handleOf (p.canvas(), PanelClip::release);   // on the strip, 120 ms at 340 / 250 px per ms
    CHECK (rel.x == Approx (120.0 * 340.0 / 250.0).margin (1e-3));
    CHECK (rel.y == Approx (200.0f));
    CHECK (PicCanvas::axisOf (rel) == HandleArt::Axis::x);

    // push 0: the grip is grey (the stage is off)
    setPlain (*e.proc, "outPush", 0.0);
    CHECK (handleOf (p.canvas(), PanelClip::push).off);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_modes_hide_handles_and_follow_param")
{
    Env e;
    PanelClip p (e.ctx);
    const auto hidden = [&] (int id) { return handleOf (p.canvas(), id).hidden; };

    setPlain (*e.proc, "outMode", 0);   // shave: no release
    CHECK_FALSE (hidden (PanelClip::knee));
    CHECK (hidden (PanelClip::release));
    CHECK (p.modes().selected() == 0);
    CHECK (p.modes().blurbShown() == "shave the tops: louder, a little grit");

    setPlain (*e.proc, "outMode", 1);   // squash: no knee
    CHECK (hidden (PanelClip::knee));
    CHECK_FALSE (hidden (PanelClip::release));
    CHECK (p.modes().selected() == 1);
    CHECK (p.modes().blurbShown() == "turn the loud part down: clean");

    setPlain (*e.proc, "outMode", 2);   // both: everything
    CHECK_FALSE (hidden (PanelClip::knee));
    CHECK_FALSE (hidden (PanelClip::release));
    CHECK (p.modes().selected() == 2);
    CHECK (p.modes().blurbShown() == "shave a little, then turn down");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_mode_row_click_sets_param_one_gesture")
{
    Env e;
    e.watch ("outMode");
    PanelClip p (e.ctx);
    p.modes().click (2);
    CHECK (getPlain (*e.proc, "outMode") == Approx (2.0));
    CHECK (p.modes().selected() == 2);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    e.expectGestures (1, "outMode");
    p.modes().click (0);
    CHECK (getPlain (*e.proc, "outMode") == Approx (0.0));
    CHECK (p.modes().selected() == 0);
    e.expectGestures (2, "outMode");
    CHECK (p.modes().buttonBounds (0).getX() < p.modes().buttonBounds (1).getX());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_drag_wave_is_push")
{
    Env e;
    e.watch ("outPush");
    e.watch ("outCeiling");
    e.watch ("outKnee");
    PanelClip p (e.ctx);
    setPlain (*e.proc, "outPush", 0.2);   // 3.6 dB
    auto& cv = p.canvas();
    const int pushBegins = e.counts["outPush"]->begins;

    // the grip: 1 px up = 0.2 dB more; 50 px up in three moves = one gesture, +10 dB -> 13.6 dB = 0.755
    const auto h = handleOf (cv, PanelClip::push);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y - 10 }, false);
    cv.move ({ h.x, h.y - 30 }, false);
    cv.move ({ h.x, h.y - 50 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.755).margin (0.006));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (e.counts["outPush"]->begins == pushBegins + 1);
    CHECK (e.counts["outPush"]->ends == pushBegins + 1);
    e.expectGestures (0, "outCeiling");   // untouched parameters get no gesture
    e.expectGestures (0, "outKnee");
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-0.3).margin (1e-6));

    // never past 0 .. 1
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y - 2000 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outPush") == Approx (1.0).margin (1e-6));
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y + 4000 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.0).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_empty_place_is_relative_and_shift_is_fine")
{
    Env e;
    PanelClip p (e.ctx);
    setPlain (*e.proc, "outPush", 0.5);   // 9 dB
    auto& cv = p.canvas();
    // press far from every handle: the wave does not jump to the mouse
    cv.press ({ 150, 100 });
    CHECK (cv.heldId() == PanelClip::push);
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.5).margin (1e-6));
    // Shift: 50 px of mouse = 10 px of wave (x 0.2) = 2 dB: 11 dB = 0.611 -> 0.61
    cv.move ({ 150, 50 }, true);
    cv.release();
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.61).margin (0.006));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_drag_knee_and_release_and_ceiling")
{
    Env e;
    PanelClip p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "outMode", 2);
    setPlain (*e.proc, "outPush", 0.5);
    setPlain (*e.proc, "outCeiling", -6.0);
    setPlain (*e.proc, "outKnee", 0.5);
    setPlain (*e.proc, "outRelease", 120.0);

    // knee: 10 px down = the soft zone gets longer: (1 - 10.288 / 73.6 / 0.5012) / 0.9 = 0.80
    auto knee = handleOf (cv, PanelClip::knee);
    cv.press ({ knee.x, knee.y });
    cv.move ({ knee.x + 30.0f, knee.y + 10.0f }, false);   // dx does nothing
    cv.release();
    CHECK (getPlain (*e.proc, "outKnee") == Approx (0.80).margin (0.006));

    // release: 40.8 px sideways = 30 ms more at 1.36 px per ms
    auto rel = handleOf (cv, PanelClip::release);
    cv.press ({ rel.x, rel.y });
    cv.move ({ rel.x + 40.8f, rel.y + 30.0f }, false);   // dy does nothing
    cv.release();
    CHECK (getPlain (*e.proc, "outRelease") == Approx (150.0).margin (1.0));
    rel = handleOf (cv, PanelClip::release);
    cv.press ({ rel.x, rel.y });
    cv.move ({ rel.x + 5000.0f, rel.y }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outRelease") == Approx (500.0).margin (1e-6));
    rel = handleOf (cv, PanelClip::release);
    cv.press ({ rel.x, rel.y });
    cv.move ({ rel.x - 5000.0f, rel.y }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outRelease") == Approx (10.0).margin (1e-6));

    // the top ceiling line: press away from the nodes, 12 px down = -6 dB -> -9.4 dB
    auto line = handleOf (cv, PanelClip::ceiling);
    cv.press ({ 150.0f, line.y });
    CHECK (cv.heldId() == PanelClip::ceiling);
    cv.move ({ 150.0f, line.y + 12.0f }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-9.4).margin (1e-6));
    // push is not touched by the line
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.5).margin (1e-6));

    // the mirrored line is the same value the other way round: 12 px up = the same -9.4 from -6
    setPlain (*e.proc, "outCeiling", -6.0);
    auto low = handleOf (cv, PanelClip::ceilingLow);
    cv.press ({ 150.0f, low.y });
    CHECK (cv.heldId() == PanelClip::ceilingLow);
    cv.move ({ 150.0f, low.y - 12.0f }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-9.4).margin (1e-6));

    // the ceiling stays in -12 .. 0 dB
    line = handleOf (cv, PanelClip::ceiling);
    cv.press ({ 150.0f, line.y });
    cv.move ({ 150.0f, line.y - 500.0f }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (0.0).margin (1e-6));
    line = handleOf (cv, PanelClip::ceiling);
    cv.press ({ 150.0f, line.y });
    cv.move ({ 150.0f, line.y + 500.0f }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-12.0).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_double_click_defaults")
{
    Env e;
    PanelClip p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "outMode", 2);
    setPlain (*e.proc, "outPush", 0.5);
    setPlain (*e.proc, "outCeiling", -5.0);
    setPlain (*e.proc, "outKnee", 0.8);
    setPlain (*e.proc, "outRelease", 200.0);
    e.begins = e.ends = 0;

    cv.doubleClick (at (handleOf (cv, PanelClip::knee)));
    CHECK (getPlain (*e.proc, "outKnee") == Approx (0.35).margin (1e-6));
    cv.doubleClick (at (handleOf (cv, PanelClip::release)));
    CHECK (getPlain (*e.proc, "outRelease") == Approx (60.0).margin (1e-6));
    cv.doubleClick (at (handleOf (cv, PanelClip::ceiling)));
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-0.3).margin (1e-6));
    setPlain (*e.proc, "outCeiling", -5.0);
    cv.doubleClick (at (handleOf (cv, PanelClip::ceilingLow)));
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-0.3).margin (1e-6));
    CHECK (e.begins == 4);
    CHECK (e.ends == 4);

    // the wave: push off, and back to where it was; an empty place counts as the wave
    cv.doubleClick (at (handleOf (cv, PanelClip::push)));
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.0).margin (1e-6));
    cv.doubleClick ({ 5, 100 });
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.5).margin (1e-6));
    // off at the start (nothing remembered): back to 0.4
    setPlain (*e.proc, "outPush", 0.0);
    PanelClip q (e.ctx);
    q.canvas().doubleClick ({ 5, 100 });
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.4).margin (0.006));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_esc_puts_the_start_values_back")
{
    Env e;
    e.watch ("outPush");
    e.watch ("outCeiling");
    e.watch ("outKnee");
    e.watch ("outRelease");
    PanelClip p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "outMode", 2);
    setPlain (*e.proc, "outPush", 0.3);
    setPlain (*e.proc, "outCeiling", -2.0);
    const double push0 = getPlain (*e.proc, "outPush");

    const auto h = handleOf (cv, PanelClip::push);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y - 40 }, false);
    CHECK (std::abs (getPlain (*e.proc, "outPush") - push0) > 0.05);
    CHECK (cv.cancelGesture());
    CHECK (getPlain (*e.proc, "outPush") == Approx (push0).margin (1e-5));
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-2.0).margin (1e-5));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (e.counts["outPush"]->begins == e.counts["outPush"]->ends);
    CHECK_FALSE (cv.cancelGesture());   // nothing in the hand any more

    // the same for the knee, the release and both lines
    for (const int id : { static_cast<int> (PanelClip::knee), static_cast<int> (PanelClip::release), static_cast<int> (PanelClip::ceiling),
                          static_cast<int> (PanelClip::ceilingLow) })
    {
        const double knee0 = getPlain (*e.proc, "outKnee"), rel0 = getPlain (*e.proc, "outRelease"),
                     ceil0 = getPlain (*e.proc, "outCeiling");
        const auto hh = handleOf (cv, id);
        const auto from = at (hh);
        cv.press (from);
        cv.move ({ from.x + 25, from.y + 25 }, false);
        CHECK (cv.cancelGesture());
        CHECK (getPlain (*e.proc, "outKnee") == Approx (knee0).margin (1e-5));
        CHECK (getPlain (*e.proc, "outRelease") == Approx (rel0).margin (1e-5));
        CHECK (getPlain (*e.proc, "outCeiling") == Approx (ceil0).margin (1e-5));
    }
    CHECK (e.counts["outKnee"]->begins == e.counts["outKnee"]->ends);
    CHECK (e.counts["outRelease"]->begins == e.counts["outRelease"]->ends);
    CHECK (e.counts["outCeiling"]->begins == e.counts["outCeiling"]->ends);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_arrows")
{
    Env e;
    PanelClip p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "outPush", 0.5);
    setPlain (*e.proc, "outCeiling", -6.0);
    e.begins = e.ends = 0;

    CHECK (cv.arrow (0, 1, false));    // up: ceiling + 0.5
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-5.5).margin (1e-5));
    CHECK (cv.arrow (0, -1, true));    // Shift down: - 0.1
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (-5.6).margin (1e-5));
    CHECK (cv.arrow (1, 0, false));    // right: push + 0.05
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.55).margin (1e-5));
    CHECK (cv.arrow (-1, 0, true));    // Shift left: push - 0.01
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.54).margin (1e-5));
    CHECK (e.begins == 4);
    CHECK (e.ends == 4);

    setPlain (*e.proc, "outCeiling", 0.0);
    CHECK (cv.arrow (0, 1, false));    // at the top: stays
    CHECK (getPlain (*e.proc, "outCeiling") == Approx (0.0).margin (1e-6));
    setPlain (*e.proc, "outPush", 0.0);
    CHECK (cv.arrow (-1, 0, false));   // at 0: stays
    CHECK (getPlain (*e.proc, "outPush") == Approx (0.0).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_readouts")
{
    Env e;
    PanelClip p (e.ctx);

    // no sound yet: no cut part
    setPlain (*e.proc, "outPush", 0.0);
    CHECK (plainText (p.readout()) == "+0.0 dB   ceiling -0.3");
    setPlain (*e.proc, "outPush", 0.5);
    setPlain (*e.proc, "outCeiling", -3.0);
    CHECK (plainText (p.readout()) == "+9.0 dB   ceiling -3.0");
    setPlain (*e.proc, "outPush", 1.0);
    setPlain (*e.proc, "outCeiling", -12.0);
    CHECK (plainText (p.readout()) == "+18.0 dB   ceiling -12.0");

    // the values are the marked parts
    CHECK (p.readout().contains (juce::String::charToString (emphBegin)));
    CHECK (PanelClip::readoutOf (0.0, 0.0, 2.54) == emph ("+0.0") + " dB   ceiling " + emph ("0.0") + "   cut " + emph ("2.5") + " dB");
    CHECK (plainText (PanelClip::readoutOf (0.5, -3.0, 0.01)) == "+9.0 dB   ceiling -3.0   cut 0 dB");
    CHECK (plainText (PanelClip::readoutOf (0.5, -3.0, -1.0)) == "+9.0 dB   ceiling -3.0");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_pure_maps")
{
    for (const double db : { -12.0, -6.3, -0.3, 0.0 })
    {
        const double c = PanelClip::ampOfDb (db);
        CHECK (PanelClip::ceilingOfTopY (PanelClip::yOfAmp (c)) == Approx (db).margin (0.051));   // 0.1 dB steps
        CHECK (PanelClip::ceilingOfLowY (PanelClip::kMid + c * PanelClip::kPpu) == Approx (db).margin (0.051));
        for (const double k : { 0.0, 0.35, 1.0 })
            CHECK (PanelClip::kneeOfY (PanelClip::yOfAmp (PanelClip::zoneLevel (k, db)), db) == Approx (k).margin (0.006));
    }
    CHECK (PanelClip::ampOfDb (0.0) == Approx (1.0));
    CHECK (PanelClip::yOfAmp (1.0) == Approx (95.0 - 73.6));
    CHECK (PanelClip::pushOfDb (9.0) == Approx (0.5));
    CHECK (PanelClip::pushOfDb (-5.0) == Approx (0.0));
    CHECK (PanelClip::pushOfDb (25.0) == Approx (1.0));
    CHECK (PanelClip::zoneLevel (0.0, -6.0) == Approx (PanelClip::ampOfDb (-6.0)));   // knee 0: no soft zone
    CHECK (PanelClip::zoneLevel (1.0, 0.0) == Approx (0.1));
    CHECK (std::string (PanelClip::modeName (0)) == "shave");
    CHECK (std::string (PanelClip::modeName (1)) == "squash");
    CHECK (std::string (PanelClip::modeName (2)) == "both");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_clip_png")
{
    Env e;
    PanelClip p (e.ctx);
    p.setView (realView (factory ("Concrete").spec));   // the real sound of a kick under the loupe
    REQUIRE (p.getHeight() > 0);
    struct Shot { int mode; double push, ceiling, knee, release; const char* name; };
    for (const Shot s : { Shot { 0, 0.55, -3.0, 0.5, 60.0, "shave" }, Shot { 1, 0.3, -1.0, 0.35, 120.0, "squash" },
                          Shot { 2, 0.75, -6.0, 0.35, 250.0, "both" }, Shot { 1, 0.0, -0.3, 0.35, 60.0, "off" } })
    {
        setPlain (*e.proc, "outMode", s.mode);
        setPlain (*e.proc, "outPush", s.push);
        setPlain (*e.proc, "outCeiling", s.ceiling);
        setPlain (*e.proc, "outKnee", s.knee);
        setPlain (*e.proc, "outRelease", s.release);
        for (const float scale : { 1.0f, 2.0f })
        {
            const auto f = renderToPng (p, p.getWidth(), p.getHeight(), scale,
                                        std::string ("ui_b3b_clip_") + s.name + (scale == 1.0f ? "@1x" : "@2x"));
            CHECK (f.existsAsFile());
        }
    }
    // the hand: a held wave with its plate
    setPlain (*e.proc, "outMode", 2);
    setPlain (*e.proc, "outPush", 0.55);
    setPlain (*e.proc, "outCeiling", -3.0);
    const auto h = handleOf (p.canvas(), PanelClip::push);
    p.canvas().press ({ h.x, h.y });
    p.canvas().move ({ h.x, h.y - 12 }, false);
    CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3b_clip_drag@2x").existsAsFile());
    p.canvas().release();
}

// ======================================================================= WAVE
// ======================================================================= WAVE
// Rewritten for W5-D (PLAN v3.1 sec. 1, C7, C10): the panel is the "sculpt" of mockup v10 (382 x 200 picture, a crest handle and a
// sub handle, ModeRow of shapes). The old cases measured the 264 x 166 picture with one sub node over the host rows subOn / subDb
// (not heard any more); the same checks now run on the new geometry and on mixSubOn / mixSubDb / subOct. The new crest is in
// test_ui_wave4.cpp.

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_panel_shape")
{
    using W = PanelWave;
    Env e;
    PanelWave p (e.ctx);
    CHECK (p.getName() == "wave");
    CHECK (p.getWidth() == Panel::outerW (382));
    CHECK (p.canvas().getWidth() == 382);
    CHECK (p.canvas().getHeight() == 200);
    CHECK (p.modes().getY() == p.contentBounds().getY() + W::kRowTop);
    // mockup v10: the row is the buttons only (its line of words moved under the picture), so the picture is 6 px under it, not 8 under the old row
    CHECK (p.canvas().getY() == p.modes().getBottom() + 6);
    CHECK (p.modes().count() == 4);
    for (int i = 0; i < 4; ++i)
        CHECK (p.modes().indexAt (p.modes().buttonBounds (i).getCentre()) == i);
    // mockup v10 (part5b-wave BL.A): the resting words under the picture say both the crest and the sub, in one text (two lines when drawn)
    CHECK (p.modes().blurbShown() == juce::String::fromUTF8 ("crest: sideways = lean left / right, up / down = shape \xc2\xb7 sub: up / down = level, sideways = octave"));
    p.modes().setHover (2);
    CHECK (p.modes().blurbShown() == "saw: bright, every harmonic");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_shape_buttons")
{
    Env e;
    e.watch ("wave");
    e.watch ("waveBend");
    PanelWave p (e.ctx);
    CHECK (p.modes().selected() == 0);
    p.modes().click (3);
    CHECK (getPlain (*e.proc, "wave") == Approx (3.0));
    CHECK (p.modes().selected() == 3);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    e.expectGestures (1, "wave");
    e.expectGestures (0, "waveBend");   // a bend that is 0 already is not touched
    setPlain (*e.proc, "wave", 1);   // the host changes it: the row follows
    CHECK (p.modes().selected() == 1);
    p.modes().click (2);
    CHECK (getPlain (*e.proc, "wave") == Approx (2.0));
    CHECK (getPlain (*e.proc, "waveBend") == Approx (-1.0));   // the saw is shown as bend -1
    CHECK (plainText (p.readout()).startsWith ("saw"));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_handle_follows_params")
{
    using W = PanelWave;
    Env e;
    PanelWave p (e.ctx);
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -12.0);
    setPlain (*e.proc, "subOct", 1);   // -1 octave: the sub is twice as long
    // x = 40 + 40 * 2 = 120, y = 148 - 32 * 24 / 36 = 126.67
    auto h = handleOf (p.canvas(), W::sub);
    CHECK (h.x == Approx (120.0f).margin (1e-3));
    CHECK (h.y == Approx (126.6667f).margin (1e-2));
    CHECK_FALSE (h.main);   // the pointer is over the separator line: the crest is the main handle ...
    p.setPointerY (170.0f);
    CHECK (handleOf (p.canvas(), W::sub).main);   // ... under it the sub
    CHECK_FALSE (handleOf (p.canvas(), W::crest).main);
    CHECK_FALSE (h.off);

    setPlain (*e.proc, "subOct", 2);   // -2
    CHECK (handleOf (p.canvas(), W::sub).x == Approx (200.0f).margin (1e-3));
    setPlain (*e.proc, "subOct", 0);
    CHECK (handleOf (p.canvas(), W::sub).x == Approx (80.0f).margin (1e-3));
    setPlain (*e.proc, "mixSubDb", 0.0);
    CHECK (handleOf (p.canvas(), W::sub).y == Approx (116.0f).margin (1e-3));   // the 0 dB line
    setPlain (*e.proc, "mixSubDb", 6.0);                                         // louder than the picture shows: the top
    CHECK (handleOf (p.canvas(), W::sub).y == Approx (116.0f).margin (1e-3));
    setPlain (*e.proc, "mixSubDb", -36.0);
    CHECK (handleOf (p.canvas(), W::sub).y == Approx (148.0f).margin (1e-3));

    setPlain (*e.proc, "mixSubDb", -6.0);
    setPlain (*e.proc, "mixSubOn", 0);   // muted in the mix: a grey ring on the flat line
    h = handleOf (p.canvas(), W::sub);
    CHECK (h.off);
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -60.0);   // -60 dB = off as well
    CHECK (handleOf (p.canvas(), W::sub).off);

    // the crest follows the bend
    setPlain (*e.proc, "waveBend", 0.5);
    CHECK (handleOf (p.canvas(), W::crest).x == Approx (40.0 + 160.0 * 0.375).margin (1e-3));
    CHECK (handleOf (p.canvas(), W::crest).y == Approx (26.0f));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_pure_maps")
{
    using W = PanelWave;
    CHECK (W::octaveOfX (80.0) == 0);
    CHECK (W::octaveOfX (96.5) == 0);
    CHECK (W::octaveOfX (96.7) == -1);   // 1.414 of the shortest stretch
    CHECK (W::octaveOfX (152.0) == -1);
    CHECK (W::octaveOfX (153.3) == -2);   // 2.83
    CHECK (W::octaveOfX (500.0) == -2);
    CHECK (W::octaveOfX (0.0) == 0);       // left of the first stop: still the first
    CHECK (W::onOfY (153.0));
    CHECK_FALSE (W::onOfY (153.01));
    CHECK (W::dbOfY (148.0) == Approx (-36.0));
    CHECK (W::dbOfY (116.0) == Approx (0.0));
    CHECK (W::dbOfY (132.0) == Approx (-18.0));
    CHECK (W::dbOfY (60.0) == Approx (0.0));       // above the 0 dB line: 0
    CHECK (W::dbOfY (152.0) == Approx (-36.0));    // under the floor: -36
    CHECK (W::stretch (0) == 1.0);
    CHECK (W::stretch (-1) == 2.0);
    CHECK (W::stretch (-2) == 4.0);
    CHECK (W::amp (false, -6.0) == 0.0);
    CHECK (W::amp (true, 0.0) == Approx (32.0));
    CHECK (W::amp (true, -36.0) == Approx (0.0));
    CHECK (W::amp (true, 6.0) == Approx (32.0));    // clamped
    // the shapes at known phases
    CHECK (W::shapeAt (0, 0.25) == Approx (1.0).margin (1e-4));
    CHECK (W::shapeAt (1, 0.0) == Approx (0.0).margin (1e-9));
    CHECK (W::shapeAt (1, 0.25) == Approx (1.0));
    CHECK (W::shapeAt (2, 0.0) == Approx (1.0));
    CHECK (W::shapeAt (2, 0.75) == Approx (-0.5));
    CHECK (W::shapeAt (3, 0.25) == 1.0);
    CHECK (W::shapeAt (3, 0.75) == -1.0);
    // both ways: node <-> (on, level, octave)
    for (const int oct : { 0, -1, -2 })
        for (const double db : { -36.0, -20.5, -6.0, 0.0 })
        {
            const auto n = W::nodeOf (true, db, oct);
            CHECK (W::octaveOfX (n.x) == oct);
            CHECK (W::onOfY (n.y));
            CHECK (W::dbOfY (n.y) == Approx (db).margin (0.051));
        }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_drag_sub_maps_to_params")
{
    using W = PanelWave;
    Env e;
    e.watch ("mixSubOn");
    e.watch ("mixSubDb");
    e.watch ("subOct");
    e.watch ("wave");
    e.watch ("waveBend");
    PanelWave p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -6.0);
    setPlain (*e.proc, "subOct", 0);
    const int octBegins = e.counts["subOct"]->begins, dbBegins = e.counts["mixSubDb"]->begins, onBegins = e.counts["mixSubOn"]->begins;

    const auto h = handleOf (cv, W::sub);   // (80, 121.333)
    REQUIRE (h.x == Approx (80.0f).margin (1e-3));
    REQUIRE (h.y == Approx (121.333f).margin (1e-2));
    cv.press ({ h.x, h.y });
    cv.move ({ h.x + 10, h.y + 3 }, false);
    cv.move ({ h.x + 30, h.y + 8 }, false);
    cv.release();
    // x 110: 1.75 of the stretch -> -1 octave; y 129.33 -> (148 - 129.33) / 32 = 0.5833 -> -36 + 21 = -15
    CHECK (getPlain (*e.proc, "subOct") == Approx (1.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-15.0).margin (0.06));
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (1.0));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (e.counts["subOct"]->begins == octBegins + 1);
    CHECK (e.counts["subOct"]->ends == octBegins + 1);
    CHECK (e.counts["mixSubDb"]->begins == dbBegins + 1);
    CHECK (e.counts["mixSubDb"]->ends == dbBegins + 1);
    CHECK (e.counts["mixSubOn"]->begins == onBegins);   // it stayed on: no gesture
    e.expectGestures (0, "wave");
    e.expectGestures (0, "waveBend");

    // the node follows the value
    const auto after = handleOf (cv, W::sub);
    CHECK (after.x == Approx (120.0f).margin (1e-3));
    CHECK (after.y == Approx (129.333f).margin (0.2));

    // down to the floor = off (y > 153), the level stays where it was
    cv.press ({ after.x, after.y });
    cv.move ({ after.x, after.y + 40 }, false);
    CHECK (cv.live());
    cv.release();
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (0.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-15.0).margin (0.06));
    CHECK (handleOf (cv, W::sub).off);

    // off: the node starts under the floor (y 154); 30 px up = y 124 -> on again at (148 - 124) / 32 = 0.75 -> -9
    const auto off = handleOf (cv, W::sub);
    cv.press ({ off.x, off.y });
    cv.move ({ off.x, off.y - 30 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (1.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-9.0).margin (0.06));

    // the far corners: an empty place in the lower half moves the sub, relative to the mouse
    p.setPointerY (150.0f);
    cv.press ({ 300, 180 });
    cv.move ({ 300, -300 }, false);
    cv.move ({ -400, -300 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (0.0).margin (1e-6));
    CHECK (getPlain (*e.proc, "subOct") == Approx (0.0));   // x clamped at the first stop: octave 0
    cv.press ({ 300, 180 });
    cv.move ({ 700, 300 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "subOct") == Approx (2.0));   // x clamped at the last stop: -2
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (0.0)); // y clamped under the floor: off
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_shift_is_fine")
{
    Env e;
    PanelWave p (e.ctx);
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -18.0);
    setPlain (*e.proc, "subOct", 0);
    auto& cv = p.canvas();
    const auto h = handleOf (cv, PanelWave::sub);   // y = 148 - 16 = 132
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y - 28.0f }, true);   // 28 px of mouse with Shift = 5.6 px: y 126.4
    cv.release();
    // (148 - 126.4) / 32 = 0.675 -> -36 + 24.3 = -11.7
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-11.7).margin (0.06));
    CHECK (getPlain (*e.proc, "subOct") == Approx (0.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_double_click_toggles_sub")
{
    Env e;
    e.watch ("mixSubOn");
    PanelWave p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -12.0);
    e.begins = e.ends = 0;
    const int b0 = e.counts["mixSubOn"]->begins;
    cv.doubleClick (at (handleOf (cv, PanelWave::sub)));
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (0.0));
    p.setPointerY (170.0f);          // the pointer is in the lower half: an empty place counts as the sub (the main handle)
    cv.doubleClick ({ 300, 180 });
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (1.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-12.0).margin (1e-5));   // the level is kept
    CHECK (e.begins == 2);
    CHECK (e.ends == 2);
    CHECK (e.counts["mixSubOn"]->begins == b0 + 2);
    CHECK (e.counts["mixSubOn"]->ends == b0 + 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_arrows")
{
    Env e;
    PanelWave p (e.ctx);
    auto& cv = p.canvas();
    p.setPointerY (170.0f);   // the sub is the main handle
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -6.0);
    setPlain (*e.proc, "subOct", 0);
    e.begins = e.ends = 0;

    CHECK (cv.arrow (0, 1, false));   // up: +1 dB
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-5.0).margin (1e-5));
    CHECK (cv.arrow (0, -1, true));   // Shift down: -0.1
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-5.1).margin (1e-5));
    CHECK (cv.arrow (1, 0, false));   // right: an octave lower
    CHECK (getPlain (*e.proc, "subOct") == Approx (1.0));
    CHECK (cv.arrow (1, 0, false));
    CHECK (getPlain (*e.proc, "subOct") == Approx (2.0));
    CHECK (cv.arrow (1, 0, false));   // the end
    CHECK (getPlain (*e.proc, "subOct") == Approx (2.0));
    CHECK (cv.arrow (-1, 0, false));  // left: higher
    CHECK (getPlain (*e.proc, "subOct") == Approx (1.0));
    CHECK (e.begins == 6);
    CHECK (e.ends == 6);

    setPlain (*e.proc, "mixSubOn", 0);   // up turns it on
    CHECK (cv.arrow (0, 1, false));
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (1.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-4.1).margin (1e-5));
    setPlain (*e.proc, "mixSubDb", 0.0);
    CHECK (cv.arrow (0, 1, false));   // at 0 dB: stays
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (0.0).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_esc_puts_the_start_values_back")
{
    Env e;
    e.watch ("mixSubOn");
    e.watch ("mixSubDb");
    e.watch ("subOct");
    PanelWave p (e.ctx);
    auto& cv = p.canvas();
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -9.0);
    setPlain (*e.proc, "subOct", 1);
    const auto h = handleOf (cv, PanelWave::sub);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x + 90, h.y + 60 }, false);   // other octave, and off
    CHECK (getPlain (*e.proc, "subOct") == Approx (2.0));
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (0.0));
    CHECK (cv.cancelGesture());
    CHECK (getPlain (*e.proc, "mixSubOn") == Approx (1.0));
    CHECK (getPlain (*e.proc, "mixSubDb") == Approx (-9.0).margin (1e-5));
    CHECK (getPlain (*e.proc, "subOct") == Approx (1.0));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    for (const char* id : { "mixSubOn", "mixSubDb", "subOct" })
        CHECK (e.counts[id]->begins == e.counts[id]->ends);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_readouts")
{
    Env e;
    PanelWave p (e.ctx);
    CHECK (plainText (p.readout()) == "sine   sub -6.0 dB   0 oct");   // the defaults

    setPlain (*e.proc, "wave", 1);
    setPlain (*e.proc, "mixSubDb", -20.5);
    setPlain (*e.proc, "subOct", 1);
    CHECK (plainText (p.readout()) == "triangle   sub -20.5 dB   -1 oct");

    setPlain (*e.proc, "waveBend", 0.4);   // the lean, lowercase, r = right
    CHECK (plainText (p.readout()) == "triangle   lean 40% r   sub -20.5 dB   -1 oct");
    setPlain (*e.proc, "waveBend", -0.25);
    CHECK (plainText (p.readout()) == "triangle   lean 25% l   sub -20.5 dB   -1 oct");

    setPlain (*e.proc, "wave", 3);   // a square ignores the lean
    setPlain (*e.proc, "mixSubOn", 0);
    CHECK (plainText (p.readout()) == "square   sub off");

    setPlain (*e.proc, "wave", 2);   // the saw: bend -1 whatever the parameter says
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -36.0);
    setPlain (*e.proc, "subOct", 2);
    CHECK (plainText (p.readout()) == "saw   lean 100% l   sub -36.0 dB   -2 oct");
    CHECK (p.readout().contains (juce::String::charToString (emphBegin)));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3b_wave_png")
{
    Env e;
    PanelWave p (e.ctx);
    struct Shot { int wave; double bend; bool on; double db; int oct; const char* name; };
    for (const Shot s : { Shot { 0, 0.0, true, -6.0, 0, "sine" }, Shot { 1, 0.4, true, -18.0, 1, "triangle_lean" },
                          Shot { 2, -1.0, true, -3.0, 2, "saw" }, Shot { 3, 0.0, false, -6.0, 0, "square_off" } })
    {
        setPlain (*e.proc, "wave", s.wave);
        setPlain (*e.proc, "waveBend", s.bend);
        setPlain (*e.proc, "mixSubOn", s.on ? 1 : 0);
        setPlain (*e.proc, "mixSubDb", s.db);
        setPlain (*e.proc, "subOct", s.oct);
        for (const float scale : { 1.0f, 2.0f })
        {
            const auto f = renderToPng (p, p.getWidth(), p.getHeight(), scale,
                                        std::string ("ui_b3b_wave_") + s.name + (scale == 1.0f ? "@1x" : "@2x"));
            CHECK (f.existsAsFile());
        }
    }
    // the hand: the held crest with its words, and the held sub with its plate
    setPlain (*e.proc, "wave", 0);
    setPlain (*e.proc, "waveBend", 0.0);
    setPlain (*e.proc, "mixSubOn", 1);
    setPlain (*e.proc, "mixSubDb", -6.0);
    setPlain (*e.proc, "subOct", 0);
    const auto c = handleOf (p.canvas(), PanelWave::crest);
    p.canvas().press ({ c.x, c.y });
    p.canvas().move ({ c.x + 20, c.y - 8 }, false);
    CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3b_wave_drag_crest@2x").existsAsFile());
    p.canvas().release();
    const auto h = handleOf (p.canvas(), PanelWave::sub);
    p.canvas().press ({ h.x, h.y });
    p.canvas().move ({ h.x + 20, h.y + 8 }, false);
    CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_b3b_wave_drag_sub@2x").existsAsFile());
    p.canvas().release();
}
