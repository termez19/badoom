// B2-E, v3.1 W5-C: StageView (the Toph stage of mockup v10: the pitch over the lower half of the wave, the envelope as heard
// with its handles, bands and numbers, the playhead, the view ease to the end of the picture / 0.9). The logic runs without
// pixels (geometry, handles, repaint rects, frames, callbacks); pixels only for "a handle is where the geometry says" and
// for the PNGs of human review (PLAN C9). Rewritten for 1240 x 394 (W5-C): the stage of step 3 (1240 x 644, page formulas,
// glow curves, grey dots past the end) is gone.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/dsp/curves.h"
#include "core/release_curve.h"
#include "core/sound_spec.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
using bd::plugin::PlayInfo;
using bd::uimath::StageGeom;

namespace
{
    constexpr int kW = 1240, kH = 394;   // the stage of the Toph layout (PLAN 1, C9)

    struct Rig
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        UiContext ctx { *proc, anim, {}, {} };
        StageView view { ctx };

        Rig()
        {
            anim.setManualClock (true);
            view.setSize (kW, kH);   // the stage of mockup v10 (PLAN C9)
        }
    };

    struct MotionGuard
    {
        explicit MotionGuard (bool reduced) { setMotionReducedForTest (reduced); }
        ~MotionGuard() { setMotionReducedForTest (std::nullopt); }
    };

    // PLAN C9 at 1240 x 394, written out (not through StageGeom): PT 36 WB 338 zero 187 ap 143 ST 368 PB 368 FT 195 FB 334.
    struct TophNumbers
    {
        double W = kW, H = kH, PL = 20, PR = 1176, PT = 36, PB = 368, WB = 338, ST = 368, zero = 187, ap = 143, FT = 195, FB = 334;
        double xOf (double t, double V) const { return PL + t / V * (PR - PL); }
        double envY (double g) const { return zero - g * 0.9 * ap; }
        double yOfF (double f) const
        {
            const double u = std::clamp (std::log (std::clamp (f, 20.0, 2000.0) / 20.0) / std::log (100.0), 0.0, 1.0);
            return FB - (FB - FT) * u;
        }
    };

    // An envelope of C2: attack 5 ms at 1, a dot at 200 ms, the sustain dot at 400 ms and 0.4, release 150 ms.
    bd::SoundSpec envSpec()
    {
        auto s = bd::factory808();
        s.amp = { { 0.0, 0.0, 0.0 }, { 5.0, 1.0, -0.2 }, { 200.0, 0.6, -0.3 }, { 400.0, 0.4, 0.0 } };
        s.ampHold = 3;
        s.release.mode = bd::SoundSpec::Release::Mode::time;
        s.release.ms = 150.0;
        s.release.c = -0.3;
        return s;
    }

    const StageView::Handle* findHandle (const StageView& v, StageView::Kind k, int index)
    {
        for (const auto& h : v.handles())
            if (h.kind == k && h.index == index)
                return &h;
        return nullptr;
    }

    // How many pixels around p (a square of +-r) are lit (alpha > 40).
    int litAround (const juce::Image& img, juce::Point<float> p, int r, float scale = 1.0f)
    {
        int n = 0;
        const int cx = static_cast<int> (std::floor (p.x * scale)), cy = static_cast<int> (std::floor (p.y * scale));
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx)
                if (img.getPixelAt (cx + dx, cy + dy).getAlpha() > 40)
                    ++n;
        return n;
    }

    // A black stage with the view over it, as the editor shows it.
    struct BlackStage : juce::Component
    {
        explicit BlackStage (juce::Component& child) { addAndMakeVisible (child); }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    };

    double ms (std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
    {
        return std::chrono::duration<double, std::milli> (b - a).count();
    }

    bool near (juce::Colour c, juce::Colour want, int tol)
    {
        return std::abs (c.getRed() - want.getRed()) <= tol && std::abs (c.getGreen() - want.getGreen()) <= tol && std::abs (c.getBlue() - want.getBlue()) <= tol;
    }

    // How many pixels of the rect are lit (alpha > 40).
    int litIn (const juce::Image& img, juce::Rectangle<float> r)
    {
        int n = 0;
        for (int y = static_cast<int> (r.getY()); y < static_cast<int> (std::ceil (r.getBottom())); ++y)
            for (int x = static_cast<int> (r.getX()); x < static_cast<int> (std::ceil (r.getRight())); ++x)
                if (img.getPixelAt (x, y).getAlpha() > 40)
                    ++n;
        return n;
    }

    PlayInfo sounding (double hitMs, bool held = false, double upMs = 0.0)
    {
        PlayInfo p;
        p.hits = 1;
        p.hitMs = hitMs;
        p.upMs = upMs;
        p.held = held;
        p.sounding = true;
        return p;
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_geometry_toph_1240x394_and_the_axis_fits_the_picture")
{
    Rig r;
    MotionGuard mg (true);   // no ease: the view is set at once
    const auto spec = envSpec();
    r.view.setCurves (spec);
    r.view.setLength (410.0);
    const TophNumbers tn;
    const auto& g = r.view.geom();

    CHECK (g.W == tn.W);
    CHECK (g.H == tn.H);
    CHECK (g.PL == tn.PL);
    CHECK (g.PR == tn.PR);
    CHECK (g.PT == tn.PT);
    CHECK (g.PB == tn.PB);
    CHECK (g.WB == tn.WB);
    CHECK (g.ST == tn.ST);
    CHECK (g.zeroY() == tn.zero);
    CHECK (g.ampPx() == tn.ap);
    CHECK (g.FT == tn.FT);
    CHECK (g.FB == tn.FB);

    // note: V = (ts + r) / 0.9, no held stretch (owner v11c: the line goes attack -> hold, the release starts at hold)
    CHECK (r.view.picEndMs() == 400.0 + 150.0);
    CHECK (g.V == (400.0 + 150.0) / 0.9);
    for (const double t : { 0.0, 5.0, 400.0, 800.0 })
        CHECK (std::abs (g.xOf (t) - tn.xOf (t, g.V)) < 1e-9);
    for (const double f : { 20.0, 55.0, 440.0, 2000.0 })
        CHECK (std::abs (g.yOfF (f) - tn.yOfF (f)) < 1e-9);
    CHECK (std::abs (r.view.envY (0.4) - tn.envY (0.4)) < 1e-9);

    // trigger: the same picture
    r.view.setTrigger (true);
    CHECK (g.V == (400.0 + 150.0) / 0.9);

    // a quiet hold level has no plateau either (it used to fade in with the level)
    r.view.setTrigger (false);
    auto quiet = spec;
    quiet.amp[3].v = 0.02;
    r.view.setCurves (quiet);
    CHECK (g.V == (400.0 + 150.0) / 0.9);

    // the legacy length is no longer the axis
    r.view.setLength (2000.0);
    CHECK (g.V == (400.0 + 150.0) / 0.9);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_envelope_level_is_the_heard_shape")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setCurves (envSpec());
    const double ku = 400.0;   // the release starts at hold: no held stretch
    CHECK (r.view.envLevelAt (0.0) == 0.0);
    CHECK (std::abs (r.view.envLevelAt (5.0) - 1.0) < 1e-9);       // the attack peak
    CHECK (std::abs (r.view.envLevelAt (200.0) - 0.6) < 1e-9);     // the extra dot
    CHECK (std::abs (r.view.envLevelAt (400.0) - 0.4) < 1e-9);     // the hold dot: the line ends here and the release begins
    CHECK (r.view.envLevelAt (399.0) > 0.4);                       // still falling toward hold
    CHECK (r.view.envLevelAt (ku + 1.0) < 0.4);                    // no plateau: it falls at once
    CHECK (r.view.envLevelAt (ku + 75.0) < 0.4);                   // the release falls
    CHECK (r.view.envLevelAt (ku + 75.0) > 0.0);
    CHECK (r.view.envLevelAt (ku + 149.9) < 0.01);                 // the half cosine to 0
    CHECK (r.view.envLevelAt (ku + 150.0) == 0.0);                 // exactly 0 at the end
    CHECK (r.view.envLevelAt (ku + 500.0) == 0.0);

    // the release is the bend of the voice: hold level x bd::relK (drawn = heard), with and without extra points
    for (const bool pts : { false, true })
    {
        auto sp = envSpec();
        if (pts)
            sp.release.pts = { { 0.3, 0.5, 0.2 }, { 0.7, 0.2, -0.1 } };
        r.view.setCurves (sp);
        for (const double u : { 0.05, 0.3, 0.45, 0.7, 0.9, 0.98 })
            CHECK (r.view.envLevelAt (ku + u * 150.0) == Catch::Approx (0.4 * bd::relK (u, sp.release.c, sp.release.pts)).margin (1e-12));
    }

    // a hold level of 0 ends at the hold point (part2:39)
    auto drum = envSpec();
    drum.amp[3].v = 0.0;
    r.view.setCurves (drum);
    CHECK (r.view.envLevelAt (400.0) == 0.0);
    CHECK (r.view.envLevelAt (399.0) > 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_handles_are_where_the_geometry_says")
{
    Rig r;
    MotionGuard mg (true);
    const auto spec = envSpec();
    r.view.setCurves (spec);
    const auto& g = r.view.geom();
    const double ku = 400.0;

    using K = StageView::Kind;
    using HandleArt::Axis;
    using HandleArt::Shape;
    const auto* at = findHandle (r.view, K::attack, 1);
    const auto* mid = findHandle (r.view, K::mid, 2);
    const auto* sus = findHandle (r.view, K::hold, 3);
    const auto* rel = findHandle (r.view, K::release, 3);
    REQUIRE (at != nullptr);
    REQUIRE (mid != nullptr);
    REQUIRE (sus != nullptr);
    REQUIRE (rel != nullptr);
    CHECK (std::abs (at->pos.x - static_cast<float> (g.xOf (5.0))) < 1e-3f);
    CHECK (std::abs (at->pos.y - static_cast<float> (r.view.envY (1.0))) < 1e-3f);
    CHECK (at->axis == Axis::xy);
    CHECK (at->shape == Shape::ring);
    CHECK (at->r0 == 5.5f);                 // the three that always stay are large (v11c)
    CHECK (mid->r0 == 3.0f);                // an extra dot is small
    CHECK (mid->shape == Shape::ring);
    CHECK (std::abs (sus->pos.x - static_cast<float> (g.xOf (400.0))) < 1e-3f);
    CHECK (std::abs (sus->pos.y - static_cast<float> (r.view.envY (0.4))) < 1e-3f);
    CHECK (sus->r0 == 5.5f);
    CHECK (std::abs (rel->pos.x - static_cast<float> (g.xOf (ku + 150.0))) < 1e-3f);
    CHECK (rel->pos.y == static_cast<float> (g.zeroY()));
    CHECK (rel->axis == Axis::x);           // the release moves sideways only
    CHECK (rel->shape == Shape::diamond);
    CHECK (rel->r0 == 5.5f);
    CHECK (rel->pos.x == static_cast<float> (g.xOf (ku + 150.0)));   // far from hold: not moved aside
    // the bends: the attack curve, the two segments and the release; all move up / down only
    int bends = 0;
    for (const auto& h : r.view.handles())
        if (h.kind == K::bend)
        {
            ++bends;
            CHECK (h.axis == Axis::y);
        }
    CHECK (bends == 3);   // 0 -> attack is 5 ms wide: too short to bend (part3:185)

    // pixels: the handle is lit where it is, not 40 px to the side
    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (litAround (img, sus->pos, 2) >= 9);
    CHECK (img.getPixelAt (static_cast<int> (at->pos.x), static_cast<int> (at->pos.y)).getBrightness() > 0.5f);   // the bright core of a ring
    CHECK (img.getPixelAt (static_cast<int> (sus->pos.x), static_cast<int> (sus->pos.y)).getBrightness() < 0.2f);   // hold: a dark dot inside
    CHECK (img.getPixelAt (static_cast<int> (sus->pos.x + 4.0f), static_cast<int> (sus->pos.y)).getBrightness() > 0.4f);
    CHECK (litAround (img, sus->pos + juce::Point<float> (40.0f, -40.0f), 2) == 0);
    for (const auto& p : spec.pitch)
        if (p.t <= r.view.picEndMs())
        {
            const auto* ph = findHandle (r.view, K::pitch, static_cast<int> (&p - spec.pitch.data()));
            REQUIRE (ph != nullptr);
            CHECK (std::abs (ph->pos.y - static_cast<float> (g.yOfF (p.v))) < 1e-3f);
        }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_dot_states_drive_the_handles_and_hits_prefer_the_envelope")
{
    Rig r;
    MotionGuard mg (true);
    auto spec = envSpec();
    r.view.setCurves (spec);
    // a pitch dot right under the release handle, at the end of the picture
    spec.pitch.back().t = r.view.picEndMs();
    spec.pitch.back().v = 60.0;
    r.view.setCurves (spec);
    using K = StageView::Kind;
    const auto* rel = findHandle (r.view, K::release, 3);
    const auto* pd = findHandle (r.view, K::pitch, static_cast<int> (spec.pitch.size()) - 1);
    REQUIRE (rel != nullptr);
    REQUIRE (pd != nullptr);
    const auto relPos = rel->pos, pitchPos = pd->pos;
    CHECK (std::abs (relPos.x - pitchPos.x) < 1e-3f);

    // the nearest handle wins; a tie goes to the envelope (C9)
    CHECK (r.view.handleAt (relPos, 8.0f).kind == K::release);
    CHECK (r.view.handleAt (pitchPos, 8.0f).kind == K::pitch);
    const auto mid = juce::Point<float> (relPos.x, (relPos.y + pitchPos.y) * 0.5f);
    CHECK (r.view.handleAt (mid, 100.0f).kind == K::release);
    CHECK (r.view.handleAt ({ 600.0f, 60.0f }, 6.0f).kind == K::none);

    // hover / drag of a handle: more of it lights up, the drag lights only the active way
    const auto* sus = findHandle (r.view, K::hold, 3);
    REQUIRE (sus != nullptr);
    const auto susPos = sus->pos;
    const auto rest = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    StageView::DotStates st;
    st.env.kind = K::hold;
    st.env.index = 3;
    st.env.state = HandleArt::State::hover;
    r.view.setDotStates (st);
    const auto hover = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (litAround (hover, susPos, 14, 2.0f) > litAround (rest, susPos, 14, 2.0f));
    st.env.state = HandleArt::State::drag;
    st.env.active = HandleArt::Axis::y;
    r.view.setDotStates (st);
    const auto drag = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (litAround (drag, susPos, 14, 2.0f) != litAround (hover, susPos, 14, 2.0f));

    // the dot states of the step 3 editor still show (amp[i] = 2: selected = the drag look, both ways)
    st.env.active = HandleArt::Axis::xy;
    r.view.setDotStates (st);
    const auto dragXY = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    StageView::DotStates old;
    old.amp[3] = 2;
    r.view.setDotStates (old);
    const auto sel = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (litAround (sel, susPos, 14, 2.0f) == litAround (dragXY, susPos, 14, 2.0f));
    CHECK (litAround (sel, susPos, 14, 2.0f) != litAround (rest, susPos, 14, 2.0f));

    // a hot number and a hot band rebuild the cached picture once
    const int builds = r.view.staticBuildsForTest();
    old.num = 4;
    old.band = 3;
    r.view.setDotStates (old);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (r.view.staticBuildsForTest() == builds + 1);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (r.view.staticBuildsForTest() == builds + 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_numbers_on_top_and_bands_under_the_wave")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setCurves (envSpec());
    const auto& g = r.view.geom();
    const auto nums = r.view.numRects();
    for (std::size_t i = 0; i < nums.size(); ++i)
    {
        CHECK (nums[i].getCentreY() == Catch::Approx (16.5).margin (1.0));   // the row at y 16 (part3:251)
        CHECK (nums[i].getX() >= static_cast<float> (g.W - 420.0));
        CHECK (nums[i].getRight() <= static_cast<float> (g.W));
        if (i > 0)
            CHECK (nums[i].getX() > nums[i - 1].getRight());
    }
    const auto bands = r.view.bandRects();
    for (std::size_t i = 0; i < bands.size(); ++i)
    {
        CHECK (bands[i].getY() > static_cast<float> (g.WB));
        CHECK (bands[i].getBottom() <= static_cast<float> (g.PB) + 1.0f);
        if (i > 0)
            CHECK (bands[i].getX() >= bands[i - 1].getRight() + 8.0f);   // never on top of each other (part3:124)
    }
    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (litAround (img, nums[0].getCentre(), 3) > 0);
    CHECK (litAround (img, bands[3].getCentre(), 3) > 0);
    CHECK (litIn (img, bands[2]) > 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_the_sound_ends_at_the_sustain_point_when_the_sustain_is_0")
{
    // P1: the pitch line is drawn to the end of the sound (part3:36 endMs = the length of the buffer): the end of the release,
    // but with a sustain of 0 the sustain point (the release after it is silence, the sound has ended there)
    Rig r;
    MotionGuard mg (true);
    auto spec = envSpec();
    r.view.setCurves (spec);
    CHECK (r.view.soundEndMs() == r.view.picEndMs());   // 0.4 sustain: the release is heard

    spec.amp.back().v = 0.0;
    r.view.setCurves (spec);
    CHECK (r.view.soundEndMs() == 400.0);
    CHECK (r.view.picEndMs() == 400.0 + 150.0);   // the picture (the envelope line and its release dot) still goes on to the end of the release
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_nothing_after_the_end_of_the_picture")
{
    Rig r;
    MotionGuard mg (true);
    auto spec = envSpec();
    spec.pitch.back().t = 2900.0;   // past the end of the picture
    spec.pitch.back().v = 100.0;
    // an extra dot past the sustain dot is not played (C2), so not drawn
    spec.amp = { { 0.0, 0.0, 0.0 }, { 5.0, 1.0, -0.2 }, { 200.0, 0.6, -0.3 }, { 400.0, 0.4, 0.0 }, { 450.0, 0.2, 0.0 } };
    spec.ampHold = 3;
    r.view.setCurves (spec);
    using K = StageView::Kind;
    CHECK (findHandle (r.view, K::pitch, static_cast<int> (spec.pitch.size()) - 1) == nullptr);
    CHECK (findHandle (r.view, K::mid, 4) == nullptr);
    CHECK (findHandle (r.view, K::hold, 4) == nullptr);
    // an extra dot outside (ta + 1, ts - 1) is skipped too
    spec.amp = { { 0.0, 0.0, 0.0 }, { 5.0, 1.0, -0.2 }, { 5.5, 0.6, -0.3 }, { 400.0, 0.4, 0.0 } };
    r.view.setCurves (spec);
    CHECK (findHandle (r.view, K::mid, 2) == nullptr);
    for (const auto& h : r.view.handles())
        CHECK (h.pos.x <= static_cast<float> (r.view.geom().xOf (r.view.picEndMs())) + 1e-3f);

    // nothing is drawn right of the end of the picture but the release node with its name and the numbers
    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int xe = static_cast<int> (std::ceil (r.view.geom().xOf (r.view.picEndMs()))) + 30;   // the name pill of release is 23 px wide each way
    int lit = 0;
    for (int y = static_cast<int> (r.view.geom().PT); y < static_cast<int> (r.view.geom().WB); ++y)
        for (int x = xe; x < kW; ++x)
            if (img.getPixelAt (x, y).getAlpha() > 40)
                ++lit;
    CHECK (lit == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_playhead_repaint_rect_is_thin_and_moves")
{
    Rig r;
    r.view.setLength (1200.0);
    r.view.setThMs (200.0);

    r.view.setPlay (sounding (1000.0), 1000.0);
    REQUIRE (r.view.headForTest().has_value());
    CHECK (r.anim.running());
    CHECK (r.view.playWantedForTest());

    int moved = 0;
    const auto x0 = r.view.geom().xOf (*r.view.headForTest());
    for (int i = 0; i < 20; ++i)
    {
        r.anim.tickForTest (16.0);
        const auto& rects = r.view.playRepaintsForTest();
        if (rects.empty())
            continue;
        ++moved;
        REQUIRE (rects.size() <= 2);   // the old and the new line
        for (const auto& rc : rects)
        {
            CHECK (rc.getWidth() <= 4);
            CHECK (rc.getWidth() >= 1);
            CHECK (rc.getHeight() <= static_cast<int> (r.view.geom().PB - r.view.geom().PT) + 4);
        }
    }
    CHECK (moved >= 15);   // about 1 px per ms, 16 ms a frame: it moves every frame
    CHECK (r.view.geom().xOf (*r.view.headForTest()) > x0 + 100.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_playhead_pixels_white_1px_at_the_head")
{
    Rig r;
    r.view.setLength (1200.0);
    r.view.setPlay (sounding (0.0), 300.0);   // 300 ms into the take
    REQUIRE (r.view.headForTest().has_value());
    CHECK (*r.view.headForTest() == 300.0);

    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int x = static_cast<int> (std::floor (r.view.geom().xOf (300.0) + 0.5));
    const int y = static_cast<int> (r.view.geom().PT) + 5;   // above the curves
    CHECK (near (img.getPixelAt (x, y), juce::Colour (0xffe6e6e6), 2));
    CHECK (img.getPixelAt (x - 2, y).getAlpha() == 0);
    CHECK (img.getPixelAt (x + 2, y).getAlpha() == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_head_position_rules")
{
    constexpr double th = 200.0, len = 1000.0;
    PlayInfo p = sounding (100.0);

    CHECK_FALSE (StageView::headPosition (PlayInfo {}, 500.0, th, len).has_value());          // silent
    CHECK (*StageView::headPosition (p, 100.0, th, len) == 0.0);
    CHECK (*StageView::headPosition (p, 50.0, th, len) == 0.0);                               // before the start: 0 (S:1000)
    CHECK (*StageView::headPosition (p, 400.0, th, len) == 300.0);                            // wall speed
    CHECK_FALSE (StageView::headPosition (p, 1100.0, th, len).has_value());                   // at the length: over (S:1004)

    p = sounding (100.0, true);                                                               // the key is down in the hold
    CHECK (*StageView::headPosition (p, 200.0, th, len) == 100.0);                            // not there yet
    CHECK (*StageView::headPosition (p, 900.0, th, len) == th);                               // waits at th

    p = sounding (100.0, false, 600.0);                                                       // key up after 500 ms: from th
    CHECK (*StageView::headPosition (p, 650.0, th, len) == th + 50.0);
    CHECK_FALSE (StageView::headPosition (p, 600.0 + len, th, len).has_value());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_held_playhead_waits_without_frames")
{
    Rig r;
    MotionGuard mg (false);
    r.view.setLength (1200.0);
    r.view.setThMs (200.0);

    r.view.setPlay (sounding (0.0, true), 150.0);
    CHECK (r.anim.running());                 // still on its way to the hold point
    r.anim.tickForTest (16.0);
    r.view.setPlay (sounding (0.0, true), 5000.0);
    REQUIRE (r.view.headForTest().has_value());
    CHECK (*r.view.headForTest() == 200.0);   // waits at th
    CHECK_FALSE (r.view.playWantedForTest());
    CHECK_FALSE (r.anim.running());           // the held head is still: 0 frames

    const int frames = r.anim.framesForTest();
    for (int i = 0; i < 10; ++i)
        r.anim.tickForTest (16.0);
    CHECK (r.anim.framesForTest() == frames);

    // key up: it goes on from th
    r.view.setPlay (sounding (0.0, false, 5000.0), 5050.0);
    CHECK (r.anim.running());
    CHECK (*r.view.headForTest() == 250.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_animator_released_when_not_sounding_and_at_the_end")
{
    Rig r;
    r.view.setLength (400.0);
    CHECK_FALSE (r.anim.running());

    r.view.setPlay (sounding (0.0), 10.0);
    CHECK (r.anim.running());
    r.view.setPlay (PlayInfo {}, 20.0);   // silent
    CHECK_FALSE (r.anim.running());
    const int frames = r.anim.framesForTest();
    for (int i = 0; i < 10; ++i)
        r.anim.tickForTest (16.0);
    CHECK (r.anim.framesForTest() == frames);   // 0 frames when not sounding

    // it runs to the length and lets go by itself, without another setPlay
    r.view.setPlay (sounding (0.0), 0.0);
    CHECK (r.anim.running());
    for (int i = 0; i < 40 && r.anim.running(); ++i)
        r.anim.tickForTest (16.0);
    CHECK_FALSE (r.anim.running());
    CHECK_FALSE (r.view.headForTest().has_value());
    const int after = r.anim.framesForTest();
    for (int i = 0; i < 10; ++i)
        r.anim.tickForTest (16.0);
    CHECK (r.anim.framesForTest() == after);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_view_ease_220ms_cubic_out_one_final_callback")
{
    Rig r;
    MotionGuard mg (false);
    r.view.setLength (1200.0);   // the first length sets the view at once

    int easingCalls = 0, finalCalls = 0;
    std::vector<double> spans;
    r.view.onViewChanged = [&] (const StageGeom& g, bool easing)
    {
        if (easing)
            ++easingCalls;
        else
            ++finalCalls;
        spans.push_back (g.V);
    };

    const double v0 = 1200.0 / 0.9, v1 = 600.0 / 0.9;
    r.view.setLength (600.0);
    CHECK (r.view.easing());
    CHECK (r.anim.running());
    CHECK (finalCalls == 0);

    r.anim.tickForTest (110.0);   // u = 0.5: cubic-out e = 1 - 0.5^3 = 0.875 (S:612)
    CHECK (spans.back() == v0 + (v1 - v0) * 0.875);
    CHECK (easingCalls == 1);
    CHECK (finalCalls == 0);

    for (int i = 0; i < 20 && r.view.easing(); ++i)
        r.anim.tickForTest (16.0);
    CHECK_FALSE (r.view.easing());
    CHECK (finalCalls == 1);               // the false call, once per ease
    CHECK (spans.back() == v1);
    CHECK (r.view.geom().V == v1);
    CHECK_FALSE (r.anim.running());        // the Animator is let go after the ease

    const int frames = r.anim.framesForTest();
    for (int i = 0; i < 10; ++i)
        r.anim.tickForTest (16.0);
    CHECK (r.anim.framesForTest() == frames);
    CHECK (finalCalls == 1);

    // monotonic from v0 to v1
    for (std::size_t i = 1; i < spans.size(); ++i)
        CHECK (spans[i] <= spans[i - 1] + 1e-9);
    CHECK (std::all_of (spans.begin(), spans.end(), [&] (double v) { return v <= v0 && v >= v1; }));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_view_ease_restarts_from_where_it_is")
{
    Rig r;
    MotionGuard mg (false);
    r.view.setLength (1200.0);
    int finalCalls = 0;
    r.view.onViewChanged = [&] (const StageGeom&, bool easing) { if (! easing) ++finalCalls; };

    r.view.setLength (600.0);
    r.anim.tickForTest (100.0);
    const double mid = r.view.geom().V;
    r.view.setLength (1000.0);   // changes its mind half way: starts from the current span, no jump
    CHECK (r.view.geom().V == mid);
    for (int i = 0; i < 20 && r.view.easing(); ++i)
        r.anim.tickForTest (16.0);
    CHECK (finalCalls == 1);
    CHECK (r.view.geom().V == 1000.0 / 0.9);
    CHECK_FALSE (r.anim.running());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_reduced_motion_no_ease")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setLength (1200.0);
    int easingCalls = 0, finalCalls = 0;
    r.view.onViewChanged = [&] (const StageGeom&, bool easing) { ++(easing ? easingCalls : finalCalls); };

    r.view.setLength (600.0);
    CHECK_FALSE (r.view.easing());
    CHECK_FALSE (r.anim.running());
    CHECK (r.view.geom().V == 600.0 / 0.9);   // at once (S:609)
    CHECK (easingCalls == 0);
    CHECK (finalCalls == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_same_length_no_callback_and_no_frames")
{
    Rig r;
    MotionGuard mg (false);
    r.view.setLength (1200.0);
    int calls = 0;
    r.view.onViewChanged = [&] (const StageGeom&, bool) { ++calls; };
    r.view.setLength (1200.0);
    CHECK (calls == 0);
    CHECK_FALSE (r.anim.running());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_live_freezes_the_axis_until_the_hand_lets_go")
{
    Rig r;
    MotionGuard mg (false);
    auto spec = envSpec();
    r.view.setCurves (spec);
    const double v0 = r.view.geom().V;
    int calls = 0;
    r.view.onViewChanged = [&] (const StageGeom&, bool) { ++calls; };

    // part3:330-332: while a hand drags, the axis holds still (the release can be pulled past the right edge)
    r.view.setLive (true);
    spec.release.ms = 600.0;
    r.view.setCurves (spec);
    CHECK (r.view.geom().V == v0);
    CHECK_FALSE (r.view.easing());
    CHECK (calls == 0);
    const auto* rel = findHandle (r.view, StageView::Kind::release, 3);
    REQUIRE (rel != nullptr);
    CHECK (rel->pos.x > static_cast<float> (r.view.geom().PR));

    // let go: one ease to the new picture, one final callback
    r.view.setLive (false);
    CHECK (r.view.easing());
    for (int i = 0; i < 30 && r.view.easing(); ++i)
        r.anim.tickForTest (16.0);
    CHECK_FALSE (r.view.easing());
    CHECK (r.view.geom().V == r.view.picEndMs() / 0.9);
    CHECK (calls >= 2);
    CHECK_FALSE (r.anim.running());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_setcurves_same_values_no_rebuild")
{
    Rig r;
    MotionGuard mg (true);
    const auto spec = envSpec();
    r.view.setCurves (spec);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int built = r.view.staticBuildsForTest();
    CHECK (built == 1);
    r.view.setCurves (spec);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built);

    auto moved = spec;
    moved.amp[2].t += 10.0;
    r.view.setCurves (moved);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 1);

    auto rel = moved;
    rel.release.c = 0.4;   // the release curve alone also counts
    r.view.setCurves (rel);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_cache_bytes_are_freed_with_the_view")
{
    const auto before = cacheBytes();
    {
        Rig r;
        const auto spec = bd::factory808();
        r.view.setCurves (spec);
        r.view.setLength (bd::effectiveLength (spec));
        (void) bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
        CHECK (cacheBytes() > before);
    }
    CHECK (cacheBytes() == before);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_png_factory_curves_and_held_playhead")
{
    Rig r;
    r.view.setCurves (envSpec());
    r.view.setLength (410.0);
    BlackStage black (r.view);

    StageView::DotStates st;
    st.env.kind = StageView::Kind::hold;   // a hand on the sustain dot
    st.env.index = 3;
    st.env.state = HandleArt::State::hover;
    st.pitch[2] = 1;
    st.num = 2;
    r.view.setDotStates (st);

    for (const float scale : { 1.0f, 2.0f })
    {
        const auto name = std::string ("ui_stage_factory_x") + (scale == 1.0f ? "1" : "2");
        const auto file = bd::test::ui_support::renderToPng (black, kW, kH, scale, name);
        CHECK (file.existsAsFile());
        CHECK (file.getSize() > 2000);
    }

    // the playhead waiting at the hold point: the play colour with a glow
    r.view.setThMs (400.0);
    r.view.setPlay (sounding (0.0, true), 4000.0);
    REQUIRE (r.view.headForTest().has_value());
    CHECK (*r.view.headForTest() == 400.0);
    const auto held = bd::test::ui_support::renderToPng (black, kW, kH, 2.0f, "ui_stage_held_playhead_x2");
    CHECK (held.existsAsFile());

    // the glow is lit around the line: pixels to the side of the head are not black
    const auto img = bd::test::ui_support::renderImage (black, kW, kH, 2.0f);
    const int hx = static_cast<int> (std::floor (r.view.geom().xOf (400.0) + 0.5));
    const int y = static_cast<int> (r.view.geom().PT) + 10;
    const auto on = img.getPixelAt (hx * 2, y * 2), side = img.getPixelAt ((hx + 6) * 2, y * 2);
    CHECK (on.getGreen() > 150);       // play #00ffa2
    CHECK (side.getGreen() > 5);       // the glow
    CHECK (side.getGreen() < on.getGreen());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_timing_full_paint_and_playhead_frame_1280x896_x2")
{
    Rig r;
    r.view.setCurves (envSpec());
    r.view.setLength (410.0);
    r.view.setThMs (400.0);

    // the editor: a 1280x896 frame, the stage 1240x394 on top (PLAN 1, C9)
    juce::Component frame;
    frame.setSize (1280, 896);
    frame.addAndMakeVisible (r.view);
    r.view.setBounds (20, 48, kW, kH);

    const float scale = 2.0f;
    juce::Image img (juce::Image::ARGB, 2560, 1792, true, juce::NativeImageType());

    // cold: the first full paint builds the cached picture and the handle sprites
    auto t0 = std::chrono::steady_clock::now();
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        frame.paintEntireComponent (g, true);
    }
    const double cold = ms (t0, std::chrono::steady_clock::now());
    const int builds = r.view.staticBuildsForTest();

    double bestFull = 1e9;
    for (int i = 0; i < 5; ++i)
    {
        const auto a = std::chrono::steady_clock::now();
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        frame.paintEntireComponent (g, true);
        bestFull = std::min (bestFull, ms (a, std::chrono::steady_clock::now()));
    }

    // a playhead frame: only the thin rects of the line are painted
    r.view.setPlay (sounding (0.0), 300.0);
    REQUIRE (r.view.headForTest().has_value());
    const auto rects = r.view.playRepaintsForTest();
    REQUIRE_FALSE (rects.empty());
    double bestHead = 1e9;
    for (int i = 0; i < 5; ++i)
    {
        const auto a = std::chrono::steady_clock::now();
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        juce::RectangleList<int> clip;
        for (const auto& rc : rects)
            clip.add (rc + r.view.getPosition());
        g.reduceClipRegion (clip);
        frame.paintEntireComponent (g, true);
        bestHead = std::min (bestHead, ms (a, std::chrono::steady_clock::now()));
    }

    std::fprintf (stderr, "[ui_stage timing 1280x896 @2] cold full paint %.2f ms, full paint best of 5 %.2f ms, playhead frame best of 5 %.3f ms (static builds %d, cache %zu bytes)\n",
                  cold, bestFull, bestHead, r.view.staticBuildsForTest(), r.view.cacheBytesForTest());
    CHECK (builds == 1);
    CHECK (r.view.staticBuildsForTest() == builds);   // nothing rebuilt while repainting or moving the head
    CHECK (bestHead < bestFull);
}

namespace
{
    // The spec of the new envelope tests: no pitch curve (nothing else is drawn near the nodes), v11c Start 808 like numbers.
    bd::SoundSpec holdSpec (double holdLevel = 0.4, double relMs = 150.0)
    {
        auto s = envSpec();
        s.pitch.clear();
        s.amp = { { 0.0, 0.0, -0.35 }, { 5.0, 1.0, 0.0 }, { 400.0, holdLevel, 0.0 } };
        s.ampHold = 2;
        s.release.ms = relMs;
        return s;
    }

    // The alpha of the pixel at p (the pill of a name is black at .72, the text is on top of it).
    int alphaAt (const juce::Image& img, float x, float y) { return img.getPixelAt (static_cast<int> (std::floor (x)), static_cast<int> (std::floor (y))).getAlpha(); }

    // The left padding of the dark pill of a name over a node: 4 px left of the text (part3:112).
    juce::Point<float> pillPad (const StageView& v, const StageView::Handle& h, const char* name, bool below)
    {
        const float w = juce::GlyphArrangement::getStringWidth (mono (9.0f), name);
        const float lx = std::clamp (h.pos.x - w / 2.0f, 4.0f, static_cast<float> (v.geom().W) - 8.0f - w);
        return { lx - 2.0f, below ? h.pos.y + 21.0f : h.pos.y - 21.0f };
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_names_on_dark_pills_over_the_three_nodes_extra_dots_have_none")
{
    Rig r;
    MotionGuard mg (true);
    auto spec = holdSpec();
    spec.amp = { { 0.0, 0.0, -0.35 }, { 5.0, 1.0, 0.0 }, { 150.0, 0.7, 0.0 }, { 400.0, 0.4, 0.0 } };   // one extra dot on the fall
    spec.ampHold = 3;
    r.view.setCurves (spec);
    using K = StageView::Kind;
    const auto* at = findHandle (r.view, K::attack, 1);
    const auto* mid = findHandle (r.view, K::mid, 2);
    const auto* hold = findHandle (r.view, K::hold, 3);
    const auto* rel = findHandle (r.view, K::release, 3);
    REQUIRE ((at && mid && hold && rel));
    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);

    // the dark pill (alpha .72 = 184) is left of each name; the extra dot has none
    for (const auto& [h, name] : { std::pair { at, "attack" }, std::pair { hold, "hold" }, std::pair { rel, "release" } })
    {
        const auto p = pillPad (r.view, *h, name, false);
        CHECK (std::abs (alphaAt (img, p.x, p.y) - 184) <= 3);
    }
    const auto m = pillPad (r.view, *mid, "hold", false);
    CHECK (alphaAt (img, m.x, m.y) == 0);
    // the names are in the line colour: the text pixels over the node are lit
    CHECK (litAround (img, { hold->pos.x, hold->pos.y - 21.0f }, 5) > 20);

    // the old letters and the dashed sustain level with its label are gone: nothing right of the hold dot on its own level
    int lit = 0;
    const int y = static_cast<int> (std::floor (r.view.envY (0.4)));
    for (int yy = y - 1; yy <= y + 1; ++yy)
        for (int x = static_cast<int> (hold->pos.x) + 30; x < static_cast<int> (hold->pos.x) + 90; ++x)
            if (img.getPixelAt (x, yy).getAlpha() > 40)
                ++lit;
    CHECK (lit == 0);

    // hot: the name is white, so the pill carries brighter text (more lit pixels with a hand on the node)
    StageView::DotStates st;
    st.env = { K::hold, 3, HandleArt::State::hover, HandleArt::Axis::none };
    r.view.setDotStates (st);
    const auto hot = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    int white = 0;
    for (int dy = -8; dy <= 8; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
            if (hot.getPixelAt (static_cast<int> (hold->pos.x) + dx, static_cast<int> (hold->pos.y) - 21 + dy).getBrightness() > 0.9f)
                ++white;
    CHECK (white > 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_release_stands_18px_right_of_hold_with_its_name_under_it_when_close")
{
    Rig r;
    MotionGuard mg (true);
    using K = StageView::Kind;
    {
        auto spec = holdSpec (0.02, 0.5);   // hold near 0, the shortest release: the two nodes would be one on top of the other
        r.view.setCurves (spec);
        const auto* hold = findHandle (r.view, K::hold, 2);
        const auto* rel = findHandle (r.view, K::release, 2);
        REQUIRE ((hold && rel));
        CHECK (std::abs (rel->pos.x - (hold->pos.x + 18.0f)) < 1e-3f);
        CHECK (rel->pos.y == static_cast<float> (r.view.geom().zeroY()));
        const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
        const auto below = pillPad (r.view, *rel, "release", true), above = pillPad (r.view, *rel, "release", false);
        CHECK (std::abs (alphaAt (img, below.x, below.y) - 184) <= 3);   // the name is under the node
        CHECK (alphaAt (img, above.x + 46.0f, above.y) == 0);            // nothing above it, right of the pill of hold
        // the safety note of a release under 3 ms, one line lower than usual
        CHECK (litAround (img, { rel->pos.x + 30.0f, rel->pos.y + 36.0f }, 4) > 0);
    }
    {
        r.view.setCurves (holdSpec (0.4, 150.0));   // far from each other: where the line says
        const auto* rel = findHandle (r.view, K::release, 2);
        REQUIRE (rel != nullptr);
        CHECK (rel->pos.x == static_cast<float> (r.view.geom().xOf (400.0 + 150.0)));
        const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
        const auto under = pillPad (r.view, *rel, "release", true), up = pillPad (r.view, *rel, "release", false);
        CHECK (std::abs (alphaAt (img, up.x, up.y) - 184) <= 3);   // the name is above the node
        CHECK (alphaAt (img, under.x, under.y) < 100);             // nothing under it
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_release_points_sit_on_the_slope_like_relK_and_their_bends_too")
{
    Rig r;
    MotionGuard mg (true);
    auto spec = holdSpec();
    spec.release.c = -0.3;
    spec.release.pts = { { 0.3, 0.5, 0.2 }, { 0.7, 0.2, -0.1 } };
    r.view.setCurves (spec);
    const auto& g = r.view.geom();
    using K = StageView::Kind;
    const auto* p0 = findHandle (r.view, K::relPoint, 0);
    const auto* p1 = findHandle (r.view, K::relPoint, 1);
    REQUIRE ((p0 && p1));
    CHECK (findHandle (r.view, K::relPoint, 2) == nullptr);
    CHECK (std::abs (p0->pos.x - static_cast<float> (g.xOf (400.0 + 0.3 * 150.0))) < 1e-3f);
    CHECK (std::abs (p0->pos.y - static_cast<float> (r.view.envY (0.4 * 0.5))) < 1e-3f);
    CHECK (std::abs (p1->pos.x - static_cast<float> (g.xOf (400.0 + 0.7 * 150.0))) < 1e-3f);
    CHECK (std::abs (p1->pos.y - static_cast<float> (r.view.envY (0.4 * 0.2))) < 1e-3f);
    CHECK (p0->r0 == 3.0f);   // small, like an extra dot of the fall
    // the line passes through them: drawn = heard
    CHECK (r.view.envLevelAt (400.0 + 0.3 * 150.0) == Catch::Approx (0.4 * 0.5).margin (1e-9));
    CHECK (r.view.envLevelAt (400.0 + 0.7 * 150.0) == Catch::Approx (0.4 * 0.2).margin (1e-9));

    // the bends: the first segment (the sustain index = release.c), then one per point
    auto bendAt = [&] (int index) { return findHandle (r.view, K::bend, index); };
    const auto* b0 = bendAt (3 - 1);   // the hold index of this spec is 2
    const auto* b1 = bendAt (StageView::kRelBendBase + 0);
    const auto* b2 = bendAt (StageView::kRelBendBase + 1);
    REQUIRE ((b0 && b1 && b2));
    const double mid1 = bd::dsp::curveY (0.5, 0.2);
    CHECK (std::abs (b1->pos.x - static_cast<float> (g.xOf (400.0 + 0.5 * 150.0))) < 1e-3f);
    CHECK (std::abs (b1->pos.y - static_cast<float> (r.view.envY (0.4 * (0.5 + (0.2 - 0.5) * mid1)))) < 1e-3f);
    CHECK (b0->axis == HandleArt::Axis::y);
    CHECK (b2->axis == HandleArt::Axis::y);

    // a point at rest is a small hollow ring: black inside, lit round it; hot it becomes a handle with a halo
    const auto rest = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (rest.getPixelAt (static_cast<int> (p0->pos.x * 2.0f), static_cast<int> (p0->pos.y * 2.0f)).getBrightness() < 0.3f);
    CHECK (rest.getPixelAt (static_cast<int> ((p0->pos.x + 4.0f) * 2.0f), static_cast<int> (p0->pos.y * 2.0f)).getAlpha() > 100);
    StageView::DotStates st;
    st.env = { K::relPoint, 0, HandleArt::State::hover, HandleArt::Axis::none };
    r.view.setDotStates (st);
    const auto hot = bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (litAround (hot, p0->pos, 14, 2.0f) > litAround (rest, p0->pos, 14, 2.0f));

    // points count in "same values = no work" and in a change
    const int built = r.view.staticBuildsForTest();
    r.view.setCurves (spec);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (r.view.staticBuildsForTest() == built);
    auto moved = spec;
    moved.release.pts[0].k = 0.6;
    r.view.setCurves (moved);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 2.0f);
    CHECK (r.view.staticBuildsForTest() == built + 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_readout_and_bands_say_attack_hold_release")
{
    Rig r;
    MotionGuard mg (true);
    auto spec = bd::factory808();
    spec.amp = { { 0.0, 0.0, -0.35 }, { 0.5, 1.0, 0.0 }, { 400.0, 0.25, 0.0 } };
    spec.ampHold = 2;
    spec.release.ms = 500.0;
    r.view.setCurves (spec);
    const auto nums = r.view.numRects();
    const auto bands = r.view.bandRects();
    // "attack 0.5 ms 100%   hold 400 ms 25%   release 500 ms": five numbers on a row, the words between them
    const auto font = mono (9.0f);
    const float wAttack = juce::GlyphArrangement::getStringWidth (font, "attack "), wHold = juce::GlyphArrangement::getStringWidth (font, "hold ");
    CHECK (nums[0].getX() == Catch::Approx (static_cast<float> (r.view.geom().W - 420.0) + wAttack - 2.0f).margin (0.01));
    const float gapHold = nums[2].getX() - nums[1].getRight();
    CHECK (gapHold > wHold + 10.0f);                      // 14 px between the groups and the word "hold "
    CHECK (gapHold < wHold + 25.0f);                      // ("sustain at " was longer)
    // the bands: attack, the fall with no words, hold at its point, release after it (no "decay")
    CHECK (bands[2].getX() < bands[3].getX());
    const auto img = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (litIn (img, bands[0]) > 0);
    CHECK (litIn (img, bands[1]) == 0);   // the fall has no words
    CHECK (litIn (img, bands[2]) > 0);
    CHECK (litIn (img, bands[3]) > 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_limit_marks_the_number_green_with_min_or_max_under_it")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setCurves (holdSpec());
    const auto nums = r.view.numRects();
    auto belowLit = [&] (const juce::Image& img, std::size_t i)
    {
        int n = 0;
        for (int y = static_cast<int> (16) + 10; y <= static_cast<int> (16) + 19; ++y)
            for (int x = static_cast<int> (nums[i].getX()); x < static_cast<int> (nums[i].getRight()) + 6; ++x)
                if (img.getPixelAt (x, y).getAlpha() > 40)
                    ++n;
        return n;
    };
    const auto plain = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int built = r.view.staticBuildsForTest();
    CHECK (belowLit (plain, 4) <= 12);   // only the dotted line under the number

    r.view.setEnvLimit (4, -1);   // the release time is at its minimum
    const auto min = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 1);
    CHECK (belowLit (min, 4) > belowLit (plain, 4) + 8);          // the word "min" under the number
    CHECK (belowLit (min, 0) == belowLit (plain, 0));             // the other numbers stay as they were

    r.view.setEnvLimit (4, 1);    // max: another word, a rebuild
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 2);
    r.view.setEnvLimit (4, 1);    // the same: nothing to do
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 2);

    r.view.setEnvLimit (5, 1);    // the edge of the picture: no number to mark, the mark goes
    const auto edge = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (belowLit (edge, 4) == belowLit (plain, 4));
    r.view.setEnvLimit (2, 1);    // hold time at max
    const auto hold = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (belowLit (hold, 2) > belowLit (plain, 2) + 8);
    CHECK (belowLit (hold, 4) == belowLit (plain, 4));
    r.view.setEnvLimit (-1, 0);   // clears
    const auto cleared = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (belowLit (cleared, 2) == belowLit (plain, 2));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_hint_line_rest_text_and_a_message_that_does_not_rebuild_the_picture")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setCurves (holdSpec());
    auto hintLit = [&] (const juce::Image& img)
    {
        int n = 0;
        for (int y = 8; y < 24; ++y)
            for (int x = 20; x < kW - 430; ++x)
                if (img.getPixelAt (x, y).getAlpha() > 40)
                    ++n;
        return n;
    };
    const auto rest = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int built = r.view.staticBuildsForTest();
    const int restLit = hintLit (rest);
    CHECK (restLit > 100);   // "attack how fast, how loud · hold ... · release ..."

    r.view.setHintMessage ("release cannot go below 0.5 ms");
    const auto msg = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built);   // the cached picture stays
    CHECK (hintLit (msg) != restLit);
    CHECK (hintLit (msg) > 20);

    r.view.setHintMessage ("release cannot go below 0.5 ms");   // the same message: nothing
    r.view.setHintMessage ({});                                  // empty = the resting text again
    const auto back = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built);
    CHECK (hintLit (back) == restLit);

    // trigger has its own words (with "hold"); the mark at hold is part of the cached picture
    r.view.setTrigger (true);
    const auto trig = bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built + 1);
    CHECK (hintLit (trig) != restLit);
    const int hx = static_cast<int> (std::round (r.view.geom().xOf (400.0)));
    int mark = 0;
    for (int y = static_cast<int> (r.view.geom().PT) + 2; y < static_cast<int> (r.view.geom().WB) - 2; ++y)
        if (trig.getPixelAt (hx, y).getAlpha() > 0)
            ++mark;
    CHECK (mark > 20);   // the dashed line from the top to the bands
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stage_a_held_note_does_not_rebuild_the_picture")
{
    Rig r;
    MotionGuard mg (true);
    r.view.setCurves (holdSpec());
    r.view.setLength (410.0);
    r.view.setThMs (400.0);
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    const int built = r.view.staticBuildsForTest();
    r.view.setPlay (sounding (0.0, true), 4000.0);   // the head waits at hold with the key down
    REQUIRE (r.view.headForTest().has_value());
    (void) bd::test::ui_support::renderImage (r.view, kW, kH, 1.0f);
    CHECK (r.view.staticBuildsForTest() == built);   // no dashed sustain line any more: nothing changes with the key
}
