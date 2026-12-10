// W4-C: the CLIP panel as a loupe (PLAN v3.1 sec. 1, mockup part5g.html variant B). The handles move their own parameters, the modes
// read shave / squash / both in lowercase, the panel fits the 382 x 380 slot, and the loupe finds the loudest period of a view.
// PNGs for a human to look at are written by ui_b3b_clip_png (test_ui_panels_cw.cpp); nothing here compares pixels.
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelClip.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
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
        // Gestures of this parameter: begin and end balanced; `n` complete ones.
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

    // A kick-like raw: a 50 Hz sine falling off over 300 ms, with one louder period (0.9) at 40 ms; the loudest input peak is
    // inDb (before the push). 48 kHz.
    std::shared_ptr<const bd::WaveView> kickView (float inDb = -1.0f, bool withIn = true)
    {
        auto v = std::make_shared<bd::WaveView>();
        const int n = 48 * 300;
        v->raw.resize (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const double t = i / 48000.0;
            double a = 0.5 * std::exp (-t * 6.0);
            if (t >= 0.040 && t < 0.060)
                a = 0.9;
            v->raw[static_cast<size_t> (i)] = static_cast<float> (a * std::sin (2.0 * 3.141592653589793 * 50.0 * t));
        }
        if (withIn)
            v->inPeakDb = { inDb, inDb - 3.0f };
        v->lenMs = 300;
        return v;
    }

    bool lower (const juce::String& s)
    {
        return s.replace ("dB", "db") == s.replace ("dB", "db").toLowerCase();   // units stay as they are (dB, ms)
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_handles_move_their_own_params")
{
    Env e;
    for (const char* id : { "outPush", "outCeiling", "outKnee", "outRelease", "outMode" })
        e.watch (id);
    PanelClip p (e.ctx);
    p.setView (kickView());
    auto& cv = p.canvas();
    setPlain (*e.proc, "outMode", 2);   // both: all four handles
    setPlain (*e.proc, "outPush", 0.4);
    setPlain (*e.proc, "outCeiling", -6.0);
    setPlain (*e.proc, "outKnee", 0.5);
    setPlain (*e.proc, "outRelease", 100.0);

    const auto base = [&] (const char* id) { return e.counts[id]->begins; };
    const int b0 = base ("outPush"), c0 = base ("outCeiling"), k0 = base ("outKnee"), r0 = base ("outRelease");

    // push: the wave grip, up = more
    const double push0 = getPlain (*e.proc, "outPush");
    auto h = handleOf (cv, PanelClip::push);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y - 20 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outPush") > push0);
    CHECK (e.counts["outPush"]->begins == b0 + 1);
    CHECK (e.counts["outCeiling"]->begins == c0);
    CHECK (e.counts["outKnee"]->begins == k0);
    CHECK (e.counts["outRelease"]->begins == r0);

    // the yellow line: up = the ceiling goes up (louder allowed)
    const double ceil0 = getPlain (*e.proc, "outCeiling");
    h = handleOf (cv, PanelClip::ceiling);
    cv.press ({ 120.0f, h.y });
    cv.move ({ 120.0f, h.y - 8 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outCeiling") > ceil0);
    CHECK (e.counts["outCeiling"]->begins == c0 + 1);
    CHECK (e.counts["outPush"]->begins == b0 + 1);

    // the edge of the soft zone: down = a longer knee
    const double knee0 = getPlain (*e.proc, "outKnee");
    h = handleOf (cv, PanelClip::knee);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x, h.y + 8 }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outKnee") > knee0);
    CHECK (e.counts["outKnee"]->begins == k0 + 1);

    // the tail of the strip: sideways = release; one pixel is 1 / ppms ms
    const double rel0 = getPlain (*e.proc, "outRelease");
    h = handleOf (cv, PanelClip::release);
    REQUIRE (h.x < 335.0f);
    cv.press ({ h.x, h.y });
    cv.move ({ h.x + static_cast<float> (40.0 * p.loupe().ppms()), h.y }, false);
    cv.release();
    CHECK (getPlain (*e.proc, "outRelease") == Approx (rel0 + 40.0).margin (1.5));
    CHECK (e.counts["outRelease"]->begins == r0 + 1);

    // the mode was not touched by any of them
    e.expectGestures (0, "outMode");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_mode_labels_are_shave_squash_both")
{
    Env e;
    PanelClip p (e.ctx);
    CHECK (std::string (PanelClip::modeName (0)) == "shave");
    CHECK (std::string (PanelClip::modeName (1)) == "squash");
    CHECK (std::string (PanelClip::modeName (2)) == "both");
    for (int m = 0; m < 3; ++m)
    {
        INFO (m);
        setPlain (*e.proc, "outMode", m);   // the parameter is the old one: clip, limit, both = 0, 1, 2
        CHECK (p.modes().selected() == m);
        CHECK (lower (juce::String (PanelClip::modeName (m))));
        CHECK (lower (p.modes().blurbShown()));
        CHECK (lower (stripEmph (p.readout())));
    }
    // the same names reach the parameter by the row: shave = clip (0), squash = limit (1)
    p.modes().click (1);
    CHECK (getPlain (*e.proc, "outMode") == Approx (1.0));
    p.modes().click (0);
    CHECK (getPlain (*e.proc, "outMode") == Approx (0.0));
    CHECK (p.getName() == "clip");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_fits_the_slot_382_by_380")
{
    Env e;
    PanelClip p (e.ctx);
    CHECK (PanelClip::kContentW == 382);
    CHECK (PanelClip::kContentH <= 380);
    CHECK (p.getWidth() == 420);               // the slot 420 x 432
    CHECK (p.getHeight() <= 432);
    const auto area = p.contentBounds();
    CHECK (area.getWidth() == 382);
    CHECK (area.getHeight() <= 380);
    for (const juce::Component* c : { static_cast<const juce::Component*> (&p.canvas()), static_cast<const juce::Component*> (&p.modes()) })
    {
        const auto b = c->getBounds();
        CHECK (b.getX() >= area.getX());
        CHECK (b.getRight() <= area.getRight());
        CHECK (b.getY() >= area.getY());
        CHECK (b.getBottom() <= area.getBottom());
    }
    CHECK (p.canvas().getWidth() == 382);
    CHECK (p.canvas().getHeight() == 252);
    CHECK (PanelClip::kHintTop + 14 <= PanelClip::kContentH);   // the hint line under the row is inside, too

    // every handle lies inside the picture, in all modes and at the extremes of the values
    for (const int mode : { 0, 1, 2 })
        for (const double ceil : { -12.0, -0.3, 0.0 })
            for (const double rel : { 10.0, 500.0 })
            {
                setPlain (*e.proc, "outMode", mode);
                setPlain (*e.proc, "outCeiling", ceil);
                setPlain (*e.proc, "outRelease", rel);
                setPlain (*e.proc, "outKnee", 1.0);
                for (const auto& h : p.canvas().handles())
                {
                    INFO (h.id);
                    CHECK (h.y >= 0.0f);
                    CHECK (h.y <= 252.0f);
                    CHECK (h.x >= 0.0f);
                    CHECK (h.x <= 382.0f);
                    if (h.kind == PicHandle::Kind::hline)
                        CHECK (h.a1 <= 382.0f);
                }
            }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_loupe_is_the_loudest_period")
{
    const auto view = kickView (-1.0f);
    const auto L = PanelClip::analyse (*view);
    REQUIRE (L.ok);
    CHECK (L.hasIn);
    CHECK (L.inPeakDb == Approx (-1.0));                       // the loudest input peak, loudest first
    CHECK (L.outPeakDb == Approx (20.0 * std::log10 (0.9)).margin (0.05));
    // the loudest half-wave lies in 40 .. 60 ms, with the window round it
    CHECK (L.peakMs >= 40.0);
    CHECK (L.peakMs < 60.0);
    CHECK (L.z0 <= static_cast<int> (L.peakMs * 48.0));
    CHECK (L.z1 >= static_cast<int> (L.peakMs * 48.0));
    CHECK (L.i0 <= L.z0);
    CHECK (L.i1 >= L.z1);
    CHECK ((L.z1 - L.z0 + 1) == Approx (480.0).margin (2.0));  // half a period of 50 Hz
    CHECK (L.spanMs >= 120.0);
    CHECK (L.spanMs <= 400.0);
    REQUIRE (L.out.size() > 100);
    for (const auto& pt : L.out)
    {
        CHECK (pt.x >= 0.0f);
        CHECK (pt.x <= 340.0f);
    }
    // the strip places the peak by time: x = ms x 340 / span
    CHECK (L.peakX() == Approx (L.peakMs * 340.0 / L.spanMs));

    // no input peaks: the ghost cannot be made, the real wave still can
    const auto noIn = PanelClip::analyse (*kickView (-1.0f, false));
    CHECK (noIn.ok);
    CHECK_FALSE (noIn.hasIn);

    // silence and a nearly empty view: nothing to draw
    bd::WaveView silent;
    silent.raw.assign (4800, 0.0f);
    CHECK_FALSE (PanelClip::analyse (silent).ok);
    CHECK_FALSE (PanelClip::analyse (bd::WaveView {}).ok);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_cut_follows_the_push_and_reaches_the_readout")
{
    Env e;
    PanelClip p (e.ctx);
    CHECK (p.cutDb() < 0.0);            // no sound yet: unknown
    p.setView (kickView (-3.0f));       // input -3 dB, out peak -0.9 dB
    const double out = 20.0 * std::log10 (0.9);
    setPlain (*e.proc, "outPush", 0.0);
    CHECK (p.cutDb() == Approx (0.0).margin (1e-6));   // the output is louder than the input: nothing cut (never negative)
    setPlain (*e.proc, "outPush", 1.0);                 // +18 dB: the ghost peaks at +15 dB, out stays at -0.9
    CHECK (p.cutDb() == Approx (-3.0 + 18.0 - out).margin (0.01));
    CHECK (stripEmph (p.readout()).contains ("cut 15.9 dB"));
    setPlain (*e.proc, "outPush", 0.0);
    CHECK (stripEmph (p.readout()).contains ("cut 0 dB"));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_clip4_paints_with_and_without_a_sound")
{
    Env e;
    PanelClip p (e.ctx);
    for (const int mode : { 0, 1, 2 })
    {
        setPlain (*e.proc, "outMode", mode);
        setPlain (*e.proc, "outPush", 0.6);
        p.setView (nullptr);   // no sound yet
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 1.0f, "ui_clip4_nosound_" + std::to_string (mode)).existsAsFile());
        p.setView (kickView());
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 1.0f, "ui_clip4_kick_" + std::to_string (mode)).existsAsFile());
        p.setView (kickView (-1.0f, false));   // without input peaks: only the wave
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), 2.0f, "ui_clip4_noin_" + std::to_string (mode) + "@2x").existsAsFile());
    }
    // a new view = a new loupe
    p.setView (kickView());
    const auto s1 = p.loupe().serial;
    p.setView (kickView());
    CHECK (p.loupe().serial != s1);
}
