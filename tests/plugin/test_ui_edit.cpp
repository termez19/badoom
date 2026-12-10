// CurveEdit (PLAN v3.1 C2, C9, C10; mockup part3.html:164-354): the editing rules of the stage as a pure model. The v4 amp
// envelope (attack, extra dots, hold, release, release points, bends) and the free pitch dots. No pixels, no components.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/dsp/curves.h"
#include "core/env_fit.h"
#include "core/sound_spec.h"
#include "plugin/ui/CurveEdit.h"

using bd::Dot;
using bd::plugin::ui::CurveEdit;
using bd::uimath::StageGeom;
using Catch::Approx;
using Env = CurveEdit::Env;
using Kind = CurveEdit::Hit::Kind;
using P = juce::Point<float>;

namespace
{
    // attack 2 ms 100 %, one extra dot 200 ms 90 %, hold 500 ms 40 %, release 300 ms; the picture ends at
    // 500 + 300 = 800 ms (no held stretch).
    CurveEdit::State baseState()
    {
        CurveEdit::State s;
        s.pitch = { { 0, 300, 0 }, { 80, 100, 0.3 }, { 600, 50, 0 } };
        s.amp = { { 0, 0, -0.2 }, { 2, 1, 0 }, { 200, 0.9, -0.5 }, { 500, 0.4, 0 } };
        s.hold = 3;
        s.relMs = 300;
        s.relC = -0.3;
        s.length = 600;
        return s;
    }

    // 5 extra dots: the most there may be
    CurveEdit::State fullState()
    {
        auto s = baseState();
        s.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 100, 0.9, 0 }, { 150, 0.8, 0 }, { 200, 0.7, 0 }, { 250, 0.6, 0 }, { 300, 0.5, 0 }, { 500, 0.4, 0 } };
        s.hold = 7;
        return s;
    }

    double rnd (double t) { return t < 10 ? std::floor (t * 10 + 0.5) / 10 : std::floor (t + 0.5); }
    double lvl (double g) { return std::clamp (std::floor (g * 100 + 0.5) / 100, 0.0, 1.0); }
    double dz (double v, double d) { return std::abs (v) <= d ? 0.0 : v - (v < 0 ? -d : d); }

    struct Rig
    {
        CurveEdit ce;
        StageGeom g;
        explicit Rig (const CurveEdit::State& s = baseState(), bool trigger = false)
        {
            ce.setTrigger (trigger);
            ce.setState (s);
            g.setBounds (1240, 394);   // the stage of the frame 1280x896 (C9)
            g.setViewMs (ce.picEndMs() / 0.9);                // part3:11: the axis fits the picture
            ce.setGeom (g);
        }
        static P pt (juce::Point<double> q) { return { float (q.x), float (q.y) }; }
        P pos (Env e, int i) const { return pt (ce.dotPos (e, i)); }
        P rel() const { return pt (ce.rHandlePos()); }
        P relPt (int i) const { return pt (ce.relPtPos (i)); }
        P bend (int i) const { return pt (*ce.bendPos (Env::amp, i)); }
        P line (double t) const { return { float (g.xOf (t)), float (ce.envY (ce.ampAt (t))) }; }
        double ppm() const { return g.pxPerMs(); }
        double ap() const { return g.ampPx() * CurveEdit::kOutline; }
        // press at `from`, drag by (dx, dy) in `steps` moves, release; returns the last drag change
        CurveEdit::Change gesture (P from, float dx, float dy, CurveEdit::Mods m = {}, int steps = 1, bool* step = nullptr)
        {
            ce.press (from, m);
            CurveEdit::Change last;
            for (int s = 1; s <= steps; ++s)
                last = ce.drag ({ from.x + dx * float (s) / float (steps), from.y + dy * float (s) / float (steps) }, m);
            const bool st = ce.release();
            if (step)
                *step = st;
            return last;
        }
    };
}

// ---------------------------------------------------------------- the model and its geometry

TEST_CASE ("ui_edit_state_hold_is_the_last_dot_and_shown_is_the_state")
{
    Rig r;
    CHECK (r.ce.state().hold == 3);
    CHECK (r.ce.shownAmp() == r.ce.state().amp);
    CHECK (r.ce.extraCount() == 1);
    CHECK (r.ce.holdMs() == 500);
    CHECK (r.ce.picEndMs() == Approx (500 + 300));   // no held stretch (owner v11c)
    auto s = baseState();
    s.hold = 1;   // a wrong mark is ignored: the hold is the last dot
    r.ce.setState (s);
    CHECK (r.ce.state().hold == 3);
    // fewer than 3 amp dots is not a v4 envelope: ignored
    s.amp = { { 0, 0, 0 }, { 500, 0.4, 0 } };
    r.ce.setState (s);
    CHECK (r.ce.state().amp.size() == 4);
}

TEST_CASE ("ui_edit_v4_handles_are_drawn_at_0_9_of_the_wave_and_r_on_the_zero_line")
{
    Rig r;
    CHECK (r.ce.dotPos (Env::amp, 1).y == Approx (r.g.yOfG (0.9)));
    CHECK (r.ce.dotPos (Env::amp, 3).y == Approx (r.g.yOfG (0.36)));
    CHECK (r.ce.dotPos (Env::pitch, 1).y == Approx (r.g.yOfF (100)));
    CHECK (r.ce.rHandlePos().x == Approx (r.g.xOf (800)));
    CHECK (r.ce.rHandlePos().y == Approx (r.g.zeroY()));
    Rig t (baseState(), true);   // trigger: the same picture as the note now (no held stretch)
    CHECK (t.ce.rHandlePos().x == Approx (t.g.xOf (800)));
}

TEST_CASE ("ui_edit_v4_bends_sit_in_the_middle_and_short_or_flat_segments_have_none")
{
    Rig r;
    CHECK_FALSE (r.ce.bendPos (Env::amp, 0));   // 0 -> attack is 2 ms: too short
    REQUIRE (r.ce.bendPos (Env::amp, 2));
    const auto b2 = *r.ce.bendPos (Env::amp, 2);
    CHECK (b2.x == Approx (r.g.xOf (350)));
    CHECK (b2.y == Approx (r.ce.envY (0.9 - 0.5 * bd::dsp::curveY (0.5, -0.5))));
    REQUIRE (r.ce.bendPos (Env::amp, 3));   // the release: from the hold to 0, its bend is cr
    const auto b3 = *r.ce.bendPos (Env::amp, 3);
    CHECK (b3.x == Approx (r.g.xOf (650)));   // the middle of the release 500..800
    CHECK (b3.y == Approx (r.ce.envY (0.4 * (1 - bd::dsp::curveY (0.5, -0.3)))));
    auto s = baseState();
    s.amp[1].t = 60;   // a long attack has its ca bend
    Rig a (s);
    CHECK (a.ce.bendPos (Env::amp, 0));
    s.amp[2].v = 0.99;   // attack 1 -> 0.99: flat
    Rig f (s);
    CHECK_FALSE (f.ce.bendPos (Env::amp, 1));
    CHECK_FALSE (r.ce.bendPos (Env::pitch, 1));
}

TEST_CASE ("ui_edit_extra_dot_outside_attack_and_hold_is_hidden_but_kept")
{
    auto s = baseState();
    s.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 200, 0.9, 0 }, { 600, 0.5, 0 }, { 500, 0.4, 0 } };   // 600 > ts (host moved ts)
    Rig r (s);
    CHECK (r.ce.visible (Env::amp, 2));
    CHECK_FALSE (r.ce.visible (Env::amp, 3));
    CHECK_FALSE (r.ce.visible (Env::amp, 0));   // the origin is not a handle
    const auto h = r.ce.hitTest (r.pos (Env::amp, 3), {});
    CHECK_FALSE ((h.kind == Kind::dot && h.env == Env::amp && h.index == 3));
    // the sustain goes left down to the shown neighbour + 1.1 ms (it must stay strictly inside to play), the hidden dot
    // stays in the state
    r.gesture (r.pos (Env::amp, 4), -1000, 0, {}, 4);
    CHECK (r.ce.state().amp[4].t == Approx (201.1));
    CHECK (r.ce.state().amp.size() == 5);
    CHECK (r.ce.state().amp[3].t == 600);
}

// ---------------------------------------------------------------- hit test (C9)

TEST_CASE ("ui_edit_hit_attack_extra_hold_release_and_pitch_handles")
{
    Rig r;
    for (int i : { 1, 2, 3 })
    {
        const auto h = r.ce.hitTest (r.pos (Env::amp, i), {});
        CHECK (h.kind == Kind::dot);
        CHECK (h.env == Env::amp);
        CHECK (h.index == i);
        CHECK (h.direct);
    }
    CHECK (r.ce.permanent (Env::amp, 1));
    CHECK_FALSE (r.ce.permanent (Env::amp, 2));
    CHECK (r.ce.permanent (Env::amp, 3));
    CHECK (r.ce.hitTest (r.rel(), {}).kind == Kind::rHandle);
    for (int i : { 0, 1, 2 })
    {
        const auto h = r.ce.hitTest (r.pos (Env::pitch, i), {});
        CHECK (h.kind == Kind::dot);
        CHECK (h.env == Env::pitch);
        CHECK (h.index == i);
    }
}

TEST_CASE ("ui_edit_hit_handle_reach_is_12_px")
{
    Rig r;
    const P a = r.pos (Env::amp, 3);   // the sustain dot; nothing else is near it
    CHECK (r.ce.hitTest ({ a.x, a.y - 11.9f }, {}).kind == Kind::dot);
    CHECK (r.ce.hitTest ({ a.x + 11.9f, a.y }, {}).kind == Kind::dot);
    CHECK (r.ce.hitTest ({ a.x, a.y - 12.5f }, {}).kind != Kind::dot);
}

TEST_CASE ("ui_edit_hit_nearest_handle_wins_and_a_tie_goes_to_the_envelope")
{
    // the sustain dot at level 0 lies on the zero line (y 187), a pitch dot of 2000 Hz at the top of the pitch zone (FT 195)
    auto s = baseState();
    s.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 300, 0, 0 } };
    s.pitch = { { 0, 300, 0 }, { 300, 2000, 0 }, { 600, 50, 0 } };
    Rig r (s);
    const float x = float (r.g.xOf (300));
    REQUIRE (r.g.zeroY() == Approx (187));
    REQUIRE (r.g.yOfF (2000) == Approx (195));
    const auto envDot = r.ce.hitTest ({ x, 187.0f }, {});   // the envelope dot at level 0: the envelope
    CHECK (envDot.kind == Kind::dot);
    CHECK (envDot.env == Env::amp);
    CHECK (envDot.index == 2);
    const auto pitchDot = r.ce.hitTest ({ x, 195.0f }, {});   // the pitch dot near the zero line: the pitch
    CHECK (pitchDot.kind == Kind::dot);
    CHECK (pitchDot.env == Env::pitch);
    CHECK (pitchDot.index == 1);
    CHECK (r.ce.hitTest ({ x, 192.0f }, {}).env == Env::pitch);   // 3 px to the pitch dot, 5 to the envelope
    CHECK (r.ce.hitTest ({ x, 190.0f }, {}).env == Env::amp);
    const auto tie = r.ce.hitTest ({ x, 191.0f }, {});   // 4 px to both
    CHECK (tie.kind == Kind::dot);
    CHECK (tie.env == Env::amp);
}

TEST_CASE ("ui_edit_hit_bends_after_the_handles")
{
    Rig r;
    const auto h = r.ce.hitTest (r.bend (2), {});
    CHECK (h.kind == Kind::bend);
    CHECK (h.env == Env::amp);
    CHECK (h.index == 2);
    const auto hr = r.ce.hitTest (r.bend (3), {});
    CHECK (hr.kind == Kind::bend);
    CHECK (hr.index == 3);   // the release bend (cr)
    const P b = r.bend (2);
    CHECK (r.ce.hitTest ({ b.x, b.y - 8.9f }, {}).kind == Kind::bend);
}

TEST_CASE ("ui_edit_hit_line_between_attack_and_hold_within_8_px")
{
    Rig r;
    const P on = r.line (120);
    const auto h = r.ce.hitTest (on, {});
    CHECK (h.kind == Kind::line);
    CHECK (h.env == Env::amp);
    CHECK (h.t == Approx (120).margin (0.01));
    CHECK (r.ce.hitTest ({ on.x, on.y + 7.5f }, {}).kind == Kind::line);
    CHECK (r.ce.hitTest ({ on.x, on.y - 9.0f }, {}).kind == Kind::none);
    // after the sustain the line is the held sustain / the release: no dots there
    CHECK (r.ce.hitTest ({ float (r.g.xOf (650)), float (r.ce.envY (0.4)) }, {}).kind != Kind::line);
}

TEST_CASE ("ui_edit_hit_pitch_line_is_a_bend_empty_below_zero_is_pitch_above_is_nothing")
{
    Rig r;
    const float x = float (r.g.xOf (300));
    const auto onPitch = r.ce.hitTest ({ x, float (r.g.yOfF (r.ce.pitchAt (300))) }, {});
    CHECK (onPitch.kind == Kind::bend);
    CHECK (onPitch.env == Env::pitch);
    CHECK (onPitch.index == 1);
    const auto below = r.ce.hitTest ({ x, 220.0f }, {});
    CHECK (below.kind == Kind::empty);
    CHECK (below.env == Env::pitch);
    CHECK (r.ce.hitTest ({ x, 160.0f }, {}).kind == Kind::none);   // above zero, off the line
    CHECK (r.ce.hitTest ({ 3.0f, 3.0f }, {}).kind == Kind::none);
    // Alt: any pitch segment is a bend (as before)
    const auto alt = r.ce.hitTest ({ x, 220.0f }, { false, true });
    CHECK (alt.kind == Kind::bend);
    CHECK (alt.env == Env::pitch);
}

TEST_CASE ("ui_edit_amp_at_is_the_core_envelope_level")
{
    Rig r;
    for (double t = -5; t <= 1500; t += 0.37)
        CHECK (r.ce.ampAt (t) == bd::envLevel (r.ce.shownAmp(), t));
}

// ---------------------------------------------------------------- insert and remove (C2)

TEST_CASE ("ui_edit_double_click_on_the_line_adds_an_extra_dot_and_the_line_does_not_move")
{
    Rig r;
    std::vector<double> before;
    for (int k = 0; k <= 200; ++k)
        before.push_back (r.ce.ampAt (k * 3.0));
    const auto c = r.ce.doubleClick (r.line (300), {});   // not 350: the bend handle sits there
    REQUIRE (c.changed);
    REQUIRE (c.amp.size() == 5);
    CHECK (c.amp[3].t == Approx (300).margin (1e-9));   // rounded to 1 ms
    CHECK (c.curves);
    CHECK_FALSE (c.attackMs);
    CHECK_FALSE (c.holdMs);
    CHECK_FALSE (c.holdLevel);
    CHECK (c.hold == 4);
    for (int k = 0; k <= 200; ++k)
        CHECK (r.ce.ampAt (k * 3.0) == Approx (before[size_t (k)]).margin (1e-9));
    // the bend is split exactly: cL + cR = c
    CHECK (c.amp[2].c + c.amp[3].c == Approx (-0.5).margin (1e-12));
    REQUIRE (r.ce.selection());
    CHECK (r.ce.selection()->index == 3);
}

TEST_CASE ("ui_edit_a_sixth_dot_on_the_fall_is_not_added")
{
    Rig r (fullState());
    REQUIRE (r.ce.extraCount() == 5);
    const auto c = r.ce.doubleClick (r.line (450), {});
    CHECK_FALSE (c.changed);
    CHECK (c.message == CurveEdit::kFallMsg);   // 5 on the fall (the release still has room: 5 of 6 in all)
    CHECK (r.ce.state().amp.size() == 8);
    const auto c2 = r.ce.insertAt (Env::amp, 450);
    CHECK_FALSE (c2.changed);
    CHECK (c2.message == CurveEdit::kFallMsg);
}

TEST_CASE ("ui_edit_attack_hold_and_release_always_stay")
{
    Rig r;
    const auto before = r.ce.state();
    for (const P p : { r.pos (Env::amp, 1), r.pos (Env::amp, 3), r.rel() })
    {
        const auto c = r.ce.doubleClick (p, {});
        CHECK_FALSE (c.changed);
        CHECK (c.message == CurveEdit::kPermMsg);
        const auto d = r.ce.deleteAt (p);
        CHECK_FALSE (d.changed);
        CHECK (d.message == CurveEdit::kPermMsg);
    }
    for (int i : { 0, 1, 3 })
    {
        const auto c = r.ce.removeDot (Env::amp, i);
        CHECK_FALSE (c.changed);
        CHECK (c.message == CurveEdit::kPermMsg);
    }
    // the key: the selected attack
    r.ce.press (r.pos (Env::amp, 1), {});
    r.ce.release();
    const auto k = r.ce.key (CurveEdit::Key::del, {});
    CHECK_FALSE (k.changed);
    CHECK (k.message == CurveEdit::kPermMsg);
    CHECK (r.ce.state() == before);
}

TEST_CASE ("ui_edit_an_extra_dot_goes_by_double_click_or_del_and_the_bends_add_up")
{
    auto s = baseState();
    s.amp = { { 0, 0, 0 }, { 2, 1, -0.4 }, { 200, 0.9, -0.3 }, { 500, 0.4, 0 } };
    Rig r (s);
    const auto c = r.ce.doubleClick (r.pos (Env::amp, 2), {});
    REQUIRE (c.changed);
    REQUIRE (c.amp.size() == 3);
    CHECK (c.amp[1].c == Approx (-0.7));
    CHECK (c.hold == 2);
    CHECK (c.curves);
    CHECK_FALSE (r.ce.selection());
    Rig r2 (s);
    const auto d = r2.ce.deleteAt (r2.pos (Env::amp, 2));
    CHECK (d.changed);
    CHECK (d.amp.size() == 3);
    Rig r3 (s);   // Del on the selected extra dot
    r3.ce.press (r3.pos (Env::amp, 2), {});
    r3.ce.release();
    CHECK (r3.ce.key (CurveEdit::Key::del, {}).amp.size() == 3);
    // the sum is clamped to -1..1
    s.amp[1].c = -0.8;
    s.amp[2].c = -0.7;
    Rig r4 (s);
    CHECK (r4.ce.removeDot (Env::amp, 2).amp[1].c == Approx (-1));
}

TEST_CASE ("ui_edit_insert_then_remove_is_the_original")
{
    Rig r;
    const auto s0 = r.ce.state();
    const auto c = r.ce.doubleClick (r.line (300), {});
    REQUIRE (c.changed);
    const auto d = r.ce.removeDot (Env::amp, 3);
    REQUIRE (d.changed);
    REQUIRE (d.amp.size() == s0.amp.size());
    for (size_t i = 0; i < d.amp.size(); ++i)
    {
        CHECK (d.amp[i].t == s0.amp[i].t);
        CHECK (d.amp[i].v == s0.amp[i].v);
        CHECK (d.amp[i].c == Approx (s0.amp[i].c).margin (1e-12));
    }
}

TEST_CASE ("ui_edit_double_click_on_a_bend_makes_it_straight")
{
    Rig r;
    const auto c = r.ce.doubleClick (r.bend (2), {});
    CHECK (c.changed);
    CHECK (c.amp[2].c == 0);
    CHECK (c.curves);
    const auto cr = r.ce.doubleClick (r.bend (3), {});
    CHECK (cr.changed);
    CHECK (cr.relC == 0);
    CHECK (cr.curves);
    auto s = baseState();
    s.amp[1].t = 60;   // ca
    Rig a (s);
    CHECK (a.ce.doubleClick (a.bend (0), {}).amp[0].c == 0);
}


// ---------------------------------------------------------------- drags (part3 dragTo, tLim)

TEST_CASE ("ui_edit_drag_attack_moves_time_and_peak_within_its_limits")
{
    Rig r;
    const auto c = r.gesture (r.pos (Env::amp, 1), 50, 0);
    CHECK (r.ce.state().amp[1].t == Approx (rnd (2 + dz (50, 3) / r.ppm())));
    REQUIRE (c.attackMs);
    CHECK (*c.attackMs == r.ce.state().amp[1].t);
    CHECK_FALSE (c.attackLevel);
    CHECK_FALSE (c.curves);
    CHECK_FALSE (c.holdMs);
    Rig lo;
    lo.gesture (lo.pos (Env::amp, 1), -500, 900);   // left and down to the floor
    CHECK (lo.ce.state().amp[1].t == Approx (CurveEdit::kAttackMin));
    CHECK (lo.ce.state().amp[1].v == Approx (CurveEdit::kAttackLevelMin));
    Rig hi;
    hi.gesture (hi.pos (Env::amp, 1), 900, 0);   // right: just over 1 ms before the next dot (SpecParams keeps it if > 1 ms)
    CHECK (hi.ce.state().amp[1].t == Approx (198.9));
    auto s = baseState();
    s.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 2900, 0.4, 0 } };
    Rig cap (s);
    cap.gesture (cap.pos (Env::amp, 1), 1200, 0, {}, 4);
    CHECK (cap.ce.state().amp[1].t <= CurveEdit::kAttackMax);
}

TEST_CASE ("ui_edit_drag_level_is_in_the_0_9_scale_and_rounded_to_1_percent")
{
    Rig r;
    const auto c = r.gesture (r.pos (Env::amp, 2), 0, -30);
    CHECK (r.ce.state().amp[2].v == Approx (lvl (0.9 + dz (30, 2) / r.ap())));
    CHECK (r.ce.state().amp[2].t == 200);   // inside the x dead zone: the time stays
    CHECK (c.curves);   // an extra dot is a curves change
    CHECK_FALSE (c.attackMs);
    Rig f;
    f.gesture (f.pos (Env::amp, 2), 0, 900);
    CHECK (f.ce.state().amp[2].v == 0);
    Rig shift;   // Shift: 5 x finer
    shift.gesture (shift.pos (Env::amp, 2), 0, 50, { true, false });
    CHECK (shift.ce.state().amp[2].v == Approx (lvl (0.9 - dz (10, 2) / shift.ap())));
}

TEST_CASE ("ui_edit_drag_extra_dot_stays_over_1_ms_from_its_neighbours")
{
    // the engine plays an extra dot only strictly inside (ta + 1, ts - 1) (SpecParams.cpp specFromValues4): 1.1 ms to the
    // attack and the sustain, 1 ms between extra dots
    Rig r;
    r.gesture (r.pos (Env::amp, 2), 2000, 0, {}, 4);
    CHECK (r.ce.state().amp[2].t == Approx (498.9));
    Rig l;
    l.gesture (l.pos (Env::amp, 2), -2000, 0, {}, 4);
    CHECK (l.ce.state().amp[2].t == Approx (3.1));
    Rig f (fullState());
    f.gesture (f.pos (Env::amp, 3), 2000, 0, {}, 4);
    CHECK (f.ce.state().amp[3].t == Approx (199));
}

TEST_CASE ("ui_edit_drag_hold_changes_the_hold_and_stays_on_the_frozen_axis")
{
    Rig r;
    const auto c = r.gesture (r.pos (Env::amp, 3), 40, -30);
    CHECK (r.ce.state().amp[3].t == Approx (rnd (500 + dz (40, 3) / r.ppm())));
    CHECK (r.ce.state().amp[3].v == Approx (lvl (0.4 + dz (30, 2) / r.ap())));
    REQUIRE (c.holdMs);
    REQUIRE (c.holdLevel);
    CHECK_FALSE (c.curves);
    CHECK (c.hold == 3);
    Rig far;
    const double slack = std::floor (500 + 0.98 * far.g.V - far.ce.picEndMs());
    far.gesture (far.pos (Env::amp, 3), 3000, 0, {}, 6);
    CHECK (far.ce.state().amp[3].t == Approx (std::min (CurveEdit::kHoldMax, slack)));
    Rig l;
    l.gesture (l.pos (Env::amp, 3), -3000, 0, {}, 6);
    CHECK (l.ce.state().amp[3].t == Approx (201.1));
}

TEST_CASE ("ui_edit_drag_release_is_sideways_only_and_clamped")
{
    Rig r;
    bool step = false;
    const auto c = r.gesture (r.rel(), 40, -60, {}, 1, &step);
    CHECK (step);
    CHECK (r.ce.state().relMs == Approx (rnd (300 + dz (40, 3) / r.ppm())));
    REQUIRE (c.relMs);
    CHECK (r.ce.state().relC == -0.3);   // y does nothing
    CHECK_FALSE (c.curves);
    Rig up;
    up.gesture (up.rel(), 0, -60, {}, 1, &step);
    CHECK_FALSE (step);
    CHECK (up.ce.state() == baseState());
    Rig lo;
    lo.gesture (lo.rel(), -2000, 0, {}, 4);
    CHECK (lo.ce.state().relMs == Approx (CurveEdit::kRelMin));
    Rig hi;
    const double slack = std::floor (300 + 0.98 * hi.g.V - hi.ce.picEndMs());
    hi.gesture (hi.rel(), 3000, 0, {}, 4);
    CHECK (hi.ce.state().relMs == Approx (slack));
}

TEST_CASE ("ui_edit_drag_bend_follows_the_hand_rounds_and_snaps_straight")
{
    Rig r;
    const auto c = r.gesture (r.bend (2), 0, -20);
    const double p = bd::dsp::curveY (0.5, -0.5) + dz (20, 2) / r.ap() / -0.5;
    const double want = std::floor (std::clamp (2 * std::log (1 / p - 1) / 10, -1.0, 1.0) * 100 + 0.5) / 100;
    CHECK (r.ce.state().amp[2].c == Approx (want));
    CHECK (c.curves);
    CHECK_FALSE (c.holdMs);
    // the release: drag down = the level falls sooner
    Rig rr;
    rr.gesture (rr.bend (3), 0, 15);
    CHECK (rr.ce.state().relC < -0.3);
    // a bend near 0 snaps to straight
    auto s = baseState();
    s.amp[2].c = 0;
    Rig z (s);
    z.gesture (z.bend (2), 0, -2.3f);   // 0.3 px past the dead zone
    CHECK (z.ce.state().amp[2].c == 0);
}

TEST_CASE ("ui_edit_one_gesture_is_one_step_and_esc_restores_the_start")
{
    Rig r;
    bool step = false;
    r.gesture (r.pos (Env::amp, 2), 30, -30, {}, 5, &step);
    CHECK (step);
    Rig click;
    click.gesture (click.pos (Env::amp, 2), 1, 1, {}, 1, &step);   // inside the dead zone
    CHECK_FALSE (step);
    CHECK (click.ce.state() == baseState());
    Rig esc;
    const P from = esc.pos (Env::amp, 3);
    esc.ce.press (from, {});
    esc.ce.drag ({ from.x + 80, from.y - 40 }, {});
    CHECK_FALSE (esc.ce.state() == baseState());
    const auto c = esc.ce.cancel();
    CHECK (c.changed);
    CHECK (esc.ce.state() == baseState());
    CHECK_FALSE (esc.ce.dragging());
}

TEST_CASE ("ui_edit_press_on_the_line_or_empty_starts_no_gesture")
{
    Rig r;
    r.ce.press (r.line (120), {});
    CHECK_FALSE (r.ce.dragging());
    r.ce.press ({ float (r.g.xOf (300)), 220.0f }, {});
    CHECK_FALSE (r.ce.dragging());
}

// ---------------------------------------------------------------- pitch: free dots as before

TEST_CASE ("ui_edit_drag_pitch_is_log_and_snaps_to_notes_with_snap_or_alt")
{
    Rig r;
    r.gesture (r.pos (Env::pitch, 1), 0, -40);
    const double want = r.g.fOfY (r.g.yOfF (100) - dz (40, 2));
    CHECK (r.ce.state().pitch[1].v == Approx (want).margin (1e-3));
    Rig r2;
    r2.ce.setSnap (true);
    r2.gesture (r2.pos (Env::pitch, 1), 0, -40);
    CHECK (r2.ce.state().pitch[1].v == Approx (CurveEdit::snapHz (want)).margin (1e-3));
    Rig r3;
    const auto c = r3.gesture (r3.pos (Env::pitch, 1), 0, -40, { false, true });
    CHECK (r3.ce.state().pitch[1].v == Approx (CurveEdit::snapHz (want)).margin (1e-3));
    CHECK (c.curves);
    CHECK_FALSE (c.attackMs);
}

TEST_CASE ("ui_edit_pitch_double_click_empty_inserts_at_the_cursor_and_on_the_line_keeps_the_curve")
{
    Rig r;
    const float x = float (r.g.xOf (300));
    const auto c = r.ce.doubleClick ({ x, 220.0f }, {});
    REQUIRE (c.changed);
    REQUIRE (c.pitch.size() == 4);
    CHECK (c.pitch[2].t == Approx (r.g.tOf (x)).margin (1e-3));
    CHECK (c.pitch[2].v == Approx (r.g.fOfY (220)).margin (1e-6));
    CHECK (c.amp == baseState().amp);
    Rig l;
    const double f300 = l.ce.pitchAt (300);
    const auto d = l.ce.doubleClick ({ x, float (l.g.yOfF (f300)) }, {});
    REQUIRE (d.pitch.size() == 4);
    CHECK (d.pitch[2].v == Approx (f300).margin (1e-3));
    for (double t : { 100.0, 250.0, 450.0, 580.0 })
        CHECK (l.ce.pitchAt (t) == Approx (Rig().ce.pitchAt (t)).margin (1e-6));
    Rig f;
    const auto first = f.ce.doubleClick (f.pos (Env::pitch, 0), {});
    CHECK_FALSE (first.changed);
    CHECK (first.message == "the first dot stays");
    CHECK (f.ce.doubleClick (f.pos (Env::pitch, 1), {}).pitch.size() == 2);
}

TEST_CASE ("ui_edit_pitch_dots_after_the_end_of_the_picture_are_hidden")
{
    auto s = baseState();
    s.pitch = { { 0, 300, 0 }, { 80, 100, 0 }, { 1500, 50, 0 } };   // the picture ends at 1050
    Rig r (s);
    CHECK_FALSE (r.ce.visible (Env::pitch, 2));
    CHECK (r.ce.visible (Env::pitch, 1));
}

// ---------------------------------------------------------------- keys

TEST_CASE ("ui_edit_key_arrows_nudge_the_selected_dot_within_its_limits")
{
    Rig r;
    r.ce.press (r.pos (Env::amp, 2), {});
    r.ce.release();
    auto c = r.ce.key (CurveEdit::Key::right, {});
    CHECK (r.ce.state().amp[2].t == Approx (201));
    CHECK (c.curves);
    r.ce.key (CurveEdit::Key::left, { true, false });
    CHECK (r.ce.state().amp[2].t == Approx (200.9));
    r.ce.key (CurveEdit::Key::down, {});
    CHECK (r.ce.state().amp[2].v == Approx (0.9 * std::pow (10.0, -1.0 / 20)));
    Rig a;
    a.ce.press (a.pos (Env::amp, 1), {});
    a.ce.release();
    a.ce.key (CurveEdit::Key::left, {});
    c = a.ce.key (CurveEdit::Key::left, {});
    CHECK (a.ce.state().amp[1].t == Approx (CurveEdit::kAttackMin));
    REQUIRE (c.attackMs);
    a.ce.key (CurveEdit::Key::up, {});
    CHECK (a.ce.state().amp[1].v == 1);
    Rig none;
    CHECK_FALSE (none.ce.key (CurveEdit::Key::right, {}).changed);
}

// ---------------------------------------------------------------- state in

TEST_CASE ("ui_edit_set_from_reads_a_v4_spec_and_fits_an_old_one")
{
    bd::SoundSpec sp;
    sp.pitch = baseState().pitch;
    sp.amp = baseState().amp;
    sp.ampHold = 3;
    sp.env = 1;
    sp.release.ms = 250;
    sp.release.c = -0.4;
    CurveEdit ce;
    ce.setFrom (sp);
    CHECK (ce.state().amp == sp.amp);
    CHECK (ce.state().hold == 3);
    CHECK (ce.state().relMs == 250);
    CHECK (ce.state().relC == -0.4);
    bd::SoundSpec old;
    old.pitch = sp.pitch;
    old.amp = { { 0, 1, 0 }, { 200, 0.9, -0.5 }, { 1200, 0, 0 } };
    old.ampHold = -1;
    old.env = 0;
    old.length = 1200;
    const bd::EnvFit fit = bd::fitEnv (old);
    CurveEdit ce2;
    ce2.setFrom (old);
    CHECK (ce2.state().amp == fit.amp);
    CHECK (ce2.state().hold == int (fit.amp.size()) - 1);
    CHECK (ce2.state().relMs == fit.release.ms);
}

TEST_CASE ("ui_edit_set_state_is_ignored_during_a_gesture")
{
    Rig r;
    r.ce.press (r.pos (Env::amp, 2), {});
    auto other = baseState();
    other.relMs = 900;
    r.ce.setState (other);
    CHECK (r.ce.state().relMs == 300);
    r.ce.release();
    r.ce.setState (other);
    CHECK (r.ce.state().relMs == 900);
}

// ---------------------------------------------------------------- text

TEST_CASE ("ui_edit_text_formats_of_the_page")
{
    CHECK (CurveEdit::fmtMs (12.34) == "12.3 ms");
    CHECK (CurveEdit::fmtMs (250.4) == "250 ms");
    CHECK (CurveEdit::fmtMs (5) == "5 ms");
    CHECK (CurveEdit::fmtDb (1) == "0.0 dB");
    CHECK (CurveEdit::fmtDb (0) == "-inf dB");
    CHECK (CurveEdit::fmtDb (0.5) == "-6.0 dB");
    CHECK (CurveEdit::fmtHz (55) == "55.0 Hz");
    CHECK (CurveEdit::fmtHz (440) == "440 Hz");
    CHECK (CurveEdit::fmtHz (1500) == "1.50 kHz");
    CHECK (CurveEdit::noteOf (440) == "A4");
    CHECK (CurveEdit::noteOf (55) == "A1");
    CHECK (CurveEdit::noteOf (450) == "A4 +39");
    CHECK (CurveEdit::snapHz (450) == Approx (440));
}

TEST_CASE ("ui_edit_readout_strings_at_the_cursor")
{
    Rig r;
    CHECK (r.ce.readout (r.pos (Env::amp, 2), {}) == "200 ms   -0.9 dB");
    CHECK (r.ce.readout (r.pos (Env::amp, 1), {}) == "2 ms   0.0 dB");
    CHECK (r.ce.readout (r.pos (Env::pitch, 1), {}).rfind ("80 ms   100 Hz   G2", 0) == 0);
    CHECK (r.ce.readout (r.rel(), {}) == "R 300 ms");
    CHECK (r.ce.readout (r.bend (2), {}) == "bend -50");
    CHECK (r.ce.readout (r.bend (3), {}) == "bend -30");
    CHECK (r.ce.readout (r.line (300), {}) == CurveEdit::fmtMs (300) + "   " + CurveEdit::fmtDb (r.ce.ampAt (300)));
    CHECK (r.ce.readout ({ 3.0f, 3.0f }, {}).empty());
}

// ---------------------------------------------------------------- v11c: the release slope, the cap, the limit flag

namespace
{
    // baseState with two release points: u 0.3 at 70 % of the hold level, u 0.6 at 30 %
    CurveEdit::State relState()
    {
        auto s = baseState();
        s.relPts = { { 0.3, 0.7, -0.2 }, { 0.6, 0.3, 0.1 } };
        return s;
    }

    // the release share at u of a state (the very function the voice runs)
    double kOf (const CurveEdit::State& s, double u) { return bd::relK (u, s.relC, s.relPts); }

    P relLine (const Rig& r, double u)   // a point on the release slope at share u
    {
        const auto& s = r.ce.state();
        return { float (r.g.xOf (s.amp.back().t + u * s.relMs)), float (r.ce.envY (r.ce.relLevelAt (u))) };
    }
}

TEST_CASE ("ui_edit_default_state_is_start_808_b")
{
    CurveEdit ce;
    const auto& s = ce.state();
    REQUIRE (s.amp.size() == 3);
    CHECK (s.amp[0].c == Approx (-0.35));
    CHECK (s.amp[1].t == Approx (0.5));
    CHECK (s.amp[1].v == Approx (1.0));
    CHECK (s.amp[2].t == Approx (400));
    CHECK (s.amp[2].v == Approx (0.25));
    CHECK (s.relMs == Approx (500));
    CHECK (s.relC == Approx (-0.3));
    CHECK (s.relPts.empty());
    CHECK (s.hold == 2);
}

TEST_CASE ("ui_edit_release_node_stands_at_hold_plus_release_and_points_ride_on_it")
{
    Rig r (relState());
    CHECK (r.ce.picEndMs() == Approx (500 + 300));
    CHECK (r.ce.rHandlePos().x == Approx (r.g.xOf (800)));
    CHECK (r.ce.rXOf (300) == Approx (r.g.xOf (800)));
    CHECK (r.ce.relMsOfX (r.g.xOf (700)) == Approx (200).margin (1e-6));
    CHECK (r.ce.relCount() == 2);
    CHECK (r.ce.extraAll() == 3);
    const auto q = r.ce.relPtPos (1);
    CHECK (q.x == Approx (r.g.xOf (500 + 0.6 * 300)));
    CHECK (q.y == Approx (r.ce.envY (0.4 * 0.3)));
    CHECK (r.ce.relPtPos (2) == juce::Point<double>());
    // the same picture in trigger (the style does not move the release)
    Rig t (relState(), true);
    CHECK (t.ce.rHandlePos().x == Approx (t.g.xOf (800)));
}

TEST_CASE ("ui_edit_hit_release_line_within_8_px_and_its_conditions")
{
    Rig r;
    const P on = relLine (r, 0.25);   // not at 0.5: the bend dot of the single segment sits there
    auto h = r.ce.hitTest (on, {});
    CHECK (h.kind == Kind::rLine);
    CHECK (h.env == Env::amp);
    CHECK (h.u == Approx (0.25).margin (0.01));
    CHECK (h.t == Approx (575).margin (0.5));
    CHECK (r.ce.hitTest ({ on.x, on.y + 7.5f }, {}).kind == Kind::rLine);
    CHECK (r.ce.hitTest ({ on.x, on.y - 9.0f }, {}).kind == Kind::none);
    // u must be inside (0.03, 0.97)
    CHECK (r.ce.hitTest (relLine (r, 0.02), {}).kind != Kind::rLine);
    CHECK (r.ce.hitTest (relLine (r, 0.985), {}).kind != Kind::rLine);
    // a release narrower than 24 px has no line
    auto narrow = baseState();
    narrow.relMs = 10;
    Rig n (narrow);
    CHECK (n.ce.hitTest (relLine (n, 0.25), {}).kind != Kind::rLine);
}

TEST_CASE ("ui_edit_hit_release_line_needs_a_hold_level_of_3_percent")
{
    auto s = baseState();
    s.amp.back().v = 0.02;
    Rig r (s);
    CHECK (r.ce.hitTest (relLine (r, 0.25), {}).kind != Kind::rLine);
}

TEST_CASE ("ui_edit_double_click_on_the_release_slope_adds_a_point_and_the_line_stays")
{
    Rig r;
    const auto before = r.ce.state();
    const auto c = r.ce.doubleClick (relLine (r, 0.25), {});
    REQUIRE (c.changed);
    CHECK (c.message.empty());
    CHECK (c.curves);
    REQUIRE (c.relPts.size() == 1);
    CHECK (c.relPts[0].u == Approx (0.25).margin (0.01));
    CHECK (r.ce.relCount() == 1);
    CHECK (r.ce.extraCount() == 1);   // the fall is untouched: still one extra dot
    CHECK (r.ce.state().amp == before.amp);
    // the slope is the same line (relInsert splits the bend; only the rounding may move it)
    for (double u = 0.0; u <= 1.0001; u += 0.05)
        CHECK (kOf (r.ce.state(), u) == Approx (kOf (before, u)).margin (0.01));
    // no env* parameter moved
    CHECK_FALSE (c.holdMs);
    CHECK_FALSE (c.holdLevel);
    CHECK_FALSE (c.relMs);
}

TEST_CASE ("ui_edit_a_release_point_goes_by_double_click_or_del_and_the_line_stays")
{
    const auto s0 = relState();
    {
        Rig r (s0);
        const auto c = r.ce.doubleClick (r.relPt (0), {});
        REQUIRE (c.changed);
        CHECK (c.relPts.size() == 1);
        CHECK (c.curves);
        // the bends of the two segments around the point add up into the one that leaves the previous point (relRemove)
        CHECK (r.ce.state().relC == Approx (-0.5));   // -0.3 + -0.2
        CHECK (r.ce.state().relPts[0].u == Approx (0.6));
    }
    {
        Rig r (s0);
        const auto d = r.ce.deleteAt (r.relPt (1));
        REQUIRE (d.changed);
        REQUIRE (d.relPts.size() == 1);
        CHECK (d.relPts[0].u == Approx (0.3));
    }
    {
        // add then remove: the original slope back
        Rig r;
        const auto before = r.ce.state();
        r.ce.doubleClick (relLine (r, 0.25), {});
        REQUIRE (r.ce.relCount() == 1);
        r.ce.doubleClick (r.relPt (0), {});
        CHECK (r.ce.relCount() == 0);
        for (double u = 0.0; u <= 1.0001; u += 0.1)
            CHECK (kOf (r.ce.state(), u) == Approx (kOf (before, u)).margin (0.02));
    }
}

TEST_CASE ("ui_edit_extra_points_cap_is_6_in_all_and_5_on_the_fall")
{
    // 3 on the fall + 3 on the release: 6 in all, nothing more anywhere
    auto s = baseState();
    s.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 100, 0.9, 0 }, { 150, 0.8, 0 }, { 200, 0.7, 0 }, { 500, 0.4, 0 } };
    s.hold = 5;
    s.relPts = { { 0.2, 0.8, 0 }, { 0.5, 0.5, 0 }, { 0.8, 0.2, 0 } };
    {
        Rig r (s);
        REQUIRE (r.ce.extraAll() == 6);
        const auto c = r.ce.doubleClick (r.line (450), {});
        CHECK_FALSE (c.changed);
        CHECK (c.message == CurveEdit::kExtraMsg);
        const auto c2 = r.ce.doubleClick (relLine (r, 0.25), {});
        CHECK_FALSE (c2.changed);
        CHECK (c2.message == CurveEdit::kExtraMsg);
        const auto c3 = r.ce.insertRelAt (0.25);
        CHECK_FALSE (c3.changed);
        CHECK (c3.message == CurveEdit::kExtraMsg);
        CHECK (r.ce.state() == s);
    }
    // 5 on the fall: the fall is full (its own message), the release takes the 6th point and then it is full
    {
        Rig r (fullState());
        REQUIRE (r.ce.extraAll() == 5);
        const auto c = r.ce.insertAt (Env::amp, 450);
        CHECK_FALSE (c.changed);
        CHECK (c.message == CurveEdit::kFallMsg);
        const auto c2 = r.ce.doubleClick (relLine (r, 0.3), {});
        CHECK (c2.changed);
        CHECK (r.ce.extraAll() == 6);
        const auto c3 = r.ce.insertAt (Env::amp, 450);
        CHECK (c3.message == CurveEdit::kExtraMsg);
        CHECK (std::string (CurveEdit::kExtraMsg) == "up to 6 extra points");
        CHECK (std::string (CurveEdit::kFallMsg) == "up to 5 points before hold");
    }
    // 1 on the fall, a release point: removing a fall dot frees the cap for the release
    {
        auto t = s;
        t.amp = { { 0, 0, 0 }, { 2, 1, 0 }, { 200, 0.9, 0 }, { 500, 0.4, 0 } };
        t.hold = 3;
        t.relPts = { { 0.1, 0.9, 0 }, { 0.2, 0.8, 0 }, { 0.3, 0.7, 0 }, { 0.4, 0.6, 0 }, { 0.5, 0.5, 0 } };
        Rig r (t);
        CHECK (r.ce.extraAll() == 6);
        CHECK (r.ce.doubleClick (relLine (r, 0.8), {}).message == CurveEdit::kExtraMsg);
        REQUIRE (r.ce.removeDot (Env::amp, 2).changed);
        CHECK (r.ce.doubleClick (relLine (r, 0.8), {}).changed);
    }
}

TEST_CASE ("ui_edit_main_nodes_cannot_be_deleted_with_the_release_points_around")
{
    Rig r (relState());
    const auto before = r.ce.state();
    for (const P p : { r.pos (Env::amp, 1), r.pos (Env::amp, 3), r.rel() })
    {
        CHECK (r.ce.doubleClick (p, {}).message == CurveEdit::kPermMsg);
        CHECK (r.ce.deleteAt (p).message == CurveEdit::kPermMsg);
    }
    CHECK (std::string (CurveEdit::kPermMsg) == "attack, hold and release always stay");
    CHECK (r.ce.state() == before);
}

TEST_CASE ("ui_edit_drag_a_release_point_keeps_the_gap_and_k_in_0_to_1")
{
    Rig r (relState());
    const auto before = r.ce.state();
    bool step = false;
    // far right: stops 0.03 before the next point
    r.gesture (r.relPt (0), 2000, 0, {}, 4, &step);
    CHECK (step);
    CHECK (r.ce.state().relPts[0].u == Approx (0.6 - bd::kRelGap).margin (1e-9));
    CHECK (r.ce.state().relPts[0].k == Approx (0.7));
    CHECK (r.ce.state().amp == before.amp);
    // far left: 0.03 from the start
    r.gesture (r.relPt (0), -2000, 0, {}, 4);
    CHECK (r.ce.state().relPts[0].u == Approx (bd::kRelGap).margin (1e-9));
    // the last point far right: 0.03 before the end
    r.gesture (r.relPt (1), 2000, 0, {}, 4);
    CHECK (r.ce.state().relPts[1].u == Approx (1 - bd::kRelGap).margin (1e-9));
    // up and down: k stays inside 0..1
    r.gesture (r.relPt (1), 0, -2000, {}, 4);
    CHECK (r.ce.state().relPts[1].k == Approx (1.0));
    r.gesture (r.relPt (1), 0, 2000, {}, 4);
    CHECK (r.ce.state().relPts[1].k == Approx (0.0));
    // a bend and the order are untouched
    CHECK (r.ce.state().relPts[0].c == Approx (-0.2));
    CHECK (r.ce.state().relPts[0].u < r.ce.state().relPts[1].u);
}

TEST_CASE ("ui_edit_drag_a_release_point_follows_the_hand_and_esc_restores")
{
    Rig r (relState());
    const auto before = r.ce.state();
    const P p0 = r.relPt (0);
    r.ce.press (p0, {});
    const auto c = r.ce.drag ({ p0.x + 30.0f, p0.y + 10.0f }, {});
    REQUIRE (c.changed);
    CHECK (c.curves);
    const double ex = dz (30, 3), ey = dz (-10, 2);
    CHECK (c.relPts[0].u == Approx (std::floor ((0.3 + ex / r.ppm() / 300) * 1000 + 0.5) / 1000).margin (1e-9));
    CHECK (c.relPts[0].k == Approx (std::floor ((0.7 + ey / (r.ap() * 0.4)) * 100 + 0.5) / 100).margin (1e-9));
    CHECK (c.limit.which == -1);
    const auto e = r.ce.cancel();
    CHECK (e.changed);
    CHECK (r.ce.state() == before);
}

TEST_CASE ("ui_edit_release_bends_belong_to_the_segments_between_the_points")
{
    Rig r (relState());
    const int n = int (r.ce.state().amp.size());   // 4: indexes 0..2 fall, 3 = cr, 4 = leaves point 0, 5 = leaves point 1
    REQUIRE (r.ce.bendPos (Env::amp, n - 1));
    REQUIRE (r.ce.bendPos (Env::amp, n));
    REQUIRE (r.ce.bendPos (Env::amp, n + 1));
    CHECK_FALSE (r.ce.bendPos (Env::amp, n + 2));
    // the middle of the first release segment: from (0, hold level) to point 0, bent by cr
    const auto b0 = *r.ce.bendPos (Env::amp, n - 1);
    CHECK (b0.x == Approx (r.g.xOf (500 + 0.15 * 300)));
    CHECK (b0.y == Approx (r.ce.envY (0.4 + (0.4 * 0.7 - 0.4) * bd::dsp::curveY (0.5, -0.3))));
    // the segment that leaves point 0 uses the c of that point
    const auto b1 = *r.ce.bendPos (Env::amp, n);
    CHECK (b1.y == Approx (r.ce.envY (0.4 * 0.7 + (0.4 * 0.3 - 0.4 * 0.7) * bd::dsp::curveY (0.5, -0.2))));
    // the hit test finds it, a drag changes only that c, a double-click makes it straight
    CHECK (r.ce.hitTest (Rig::pt (b1), {}).kind == Kind::bend);
    CHECK (r.ce.hitTest (Rig::pt (b1), {}).index == n);
    const auto before = r.ce.state();
    r.gesture (Rig::pt (b1), 0, -30);
    CHECK (r.ce.state().relPts[0].c != before.relPts[0].c);
    CHECK (r.ce.state().relPts[1] == before.relPts[1]);
    CHECK (r.ce.state().relC == before.relC);
    CHECK (r.ce.state().amp == before.amp);
    const auto c = r.ce.doubleClick (Rig::pt (*r.ce.bendPos (Env::amp, n)), {});
    CHECK (c.changed);
    CHECK (r.ce.state().relPts[0].c == 0);
    // cr is still the first segment's bend
    r.gesture (Rig::pt (*r.ce.bendPos (Env::amp, n - 1)), 0, 30);
    CHECK (r.ce.state().relC != before.relC);
}

TEST_CASE ("ui_edit_release_point_readout_and_set_from")
{
    Rig r (relState());
    CHECK (r.ce.readout (r.relPt (0), {}) == CurveEdit::fmtMs (500 + 0.3 * 300) + "   " + CurveEdit::fmtDb (0.4 * 0.7));
    CHECK (r.ce.readout (relLine (r, 0.7), {}).find (" ms") != std::string::npos);
    bd::SoundSpec sp;
    sp.env = 1;
    sp.pitch = { { 0, 300, 0 }, { 400, 50, 0 } };
    sp.amp = { { 0, 0, 0 }, { 0.5, 1, 0 }, { 400, 0.25, 0 } };
    sp.release.ms = 500;
    sp.release.c = -0.3;
    sp.release.pts = { { 0.4, 0.5, 0.1 } };
    sp.length = 600;
    CurveEdit ce;
    ce.setFrom (sp);
    REQUIRE (ce.state().relPts.size() == 1);
    CHECK (ce.state().relPts[0].u == Approx (0.4));
    CHECK (ce.state().relMs == Approx (500));
}

TEST_CASE ("ui_edit_limit_flag_names_the_clamp_that_bites")
{
    // the release below 0.5 ms: {4, -1}
    {
        Rig r;
        r.ce.press (r.rel(), {});
        const auto c = r.ce.drag ({ r.rel().x - 2000.0f, r.rel().y }, {});
        r.ce.release();
        CHECK (c.limit.which == 4);
        CHECK (c.limit.side == -1);
        CHECK (c.limit.text == "release cannot go below 0.5 ms: the shortest fade without a click");
        CHECK (r.ce.state().relMs == Approx (CurveEdit::kRelMin));
    }
    // L6: the release past the sound limit (hold 500 + release <= 4000) on a wide axis: {4, +1}, the words of the limit
    {
        auto s = baseState();
        s.relMs = 3400;
        Rig r (s);
        r.g.setViewMs (60000);
        r.ce.setGeom (r.g);
        r.ce.press (r.rel(), {});
        const auto c = r.ce.drag ({ r.rel().x + 400.0f, r.rel().y }, {});
        r.ce.release();
        CHECK (c.limit.which == 4);
        CHECK (c.limit.side == 1);
        CHECK (c.limit.text == CurveEdit::kSoundMsg);
        CHECK (r.ce.state().relMs == Approx (CurveEdit::kSoundMax - 500));
    }
    // an old release already past the sound limit (hold 500 + 3900 > 4000) is not pulled back: it stays, the sound limit is named;
    // at 4000 ms the release limit of its own is named
    for (const double rel0 : { 3900.0, 4000.0 })
    {
        auto s = baseState();
        s.relMs = rel0;
        Rig r (s);
        r.g.setViewMs (60000);
        r.ce.setGeom (r.g);
        r.ce.press (r.rel(), {});
        const auto c = r.ce.drag ({ r.rel().x + 400.0f, r.rel().y }, {});
        r.ce.release();
        CHECK (c.limit.which == 4);
        CHECK (c.limit.side == 1);
        CHECK (c.limit.text == (rel0 >= CurveEdit::kRelEnvMax ? std::string ("release cannot go above 4000 ms") : std::string (CurveEdit::kSoundMsg)));
        CHECK (r.ce.state().relMs == Approx (rel0));
    }
    // the attack below 0.5 ms: {0, -1}; the attack peak over 100 %: {1, +1} and under 1 %: {1, -1}
    for (const auto& q : std::vector<std::array<float, 4>> { { -2000, 0, 0, -1 }, { 0, -2000, 1, 1 }, { 0, 2000, 1, -1 } })
    {
        Rig r;
        const P a = r.pos (Env::amp, 1);
        r.ce.press (a, {});
        const auto c = r.ce.drag ({ a.x + q[0], a.y + q[1] }, {});
        r.ce.release();
        CHECK (c.limit.which == int (q[2]));
        CHECK (c.limit.side == int (q[3]));
    }
    // the hold level at 0 %: {3, -1}
    {
        Rig r;
        const P h = r.pos (Env::amp, 3);
        r.ce.press (h, {});
        const auto c = r.ce.drag ({ h.x, h.y + 3000.0f }, {});
        r.ce.release();
        CHECK (c.limit.which == 3);
        CHECK (c.limit.side == -1);
    }
    // nothing bites: no flag
    {
        Rig r;
        const P h = r.pos (Env::amp, 3);
        r.ce.press (h, {});
        const auto c = r.ce.drag ({ h.x + 20.0f, h.y - 10.0f }, {});
        r.ce.release();
        CHECK (c.limit.which == -1);
        CHECK (c.limit.side == 0);
    }
}

// v11c part3 PUSH: a limit is named only when the pointer is more than 6 px past the clamped value (5 px: nothing, 7 px:
// named), each with its own which / side and a lowercase text.
TEST_CASE ("ui_edit_limit_is_named_only_after_a_6_px_push")
{
    using Setup = std::function<void (CurveEdit::State&, Rig&)>;
    // from: the handle to grab; dist: the px from it to the limit (set up front); axis 0 = x (+1 right), 1 = y (+1 down)
    struct Probe
    {
        const char* name;
        Setup setup;
        std::function<P (Rig&)> from;
        std::function<double (Rig&)> dist;
        int axis;
        int dir;
        int which, side;
        const char* word;
    };
    const auto flatState = [] (double attack, double hold, double rel) {
        auto s = baseState();
        s.amp = { { 0, 0, -0.2 }, { attack, 1, 0 }, { hold, 0.4, 0 } };
        s.hold = 2;
        s.relMs = rel;
        return s;
    };
    const auto ppm = [] (Rig& r) { return r.ppm(); };
    const double dead = 3, deadY = 2;   // the dead zones of a press (S:1048)
    std::vector<Probe> probes;
    probes.push_back ({ "attack time min", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 1); },
                        [&] (Rig& r) { return (2 - CurveEdit::kAttackMin) * ppm (r); }, 0, -1, 0, -1, "attack" });
    probes.push_back ({ "attack time max", [&] (auto& s, Rig&) { s = flatState (1990, 3000, 100); }, [] (Rig& r) { return r.pos (Env::amp, 1); },
                        [&] (Rig& r) { return (CurveEdit::kAttackMax - 1990) * ppm (r); }, 0, +1, 0, +1, "attack" });
    probes.push_back ({ "peak min", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 1); },
                        [&] (Rig& r) { return (1 - CurveEdit::kAttackLevelMin) * r.ap(); }, 1, +1, 1, -1, "peak" });
    probes.push_back ({ "peak max", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 1); },
                        [&] (Rig&) { return 0.0; }, 1, -1, 1, +1, "peak" });
    probes.push_back ({ "hold before the previous point", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 3); },
                        [&] (Rig& r) { return (500 - (200 + CurveEdit::kEnvGapMs + 0.1)) * ppm (r); }, 0, -1, 2, -1, "previous point" });
    probes.push_back ({ "hold before attack", [&] (auto& s, Rig&) { s = flatState (2, 500, 300); }, [] (Rig& r) { return r.pos (Env::amp, 2); },
                        [&] (Rig& r) { return (500 - (2 + CurveEdit::kEnvGapMs)) * ppm (r); }, 0, -1, 2, -1, "before attack" });
    probes.push_back ({ "hold max 3000", [&] (auto& s, Rig&) { s = flatState (2, 2990, 10); }, [] (Rig& r) { return r.pos (Env::amp, 2); },
                        [&] (Rig& r) { return (CurveEdit::kHoldMax - 2990) * ppm (r); }, 0, +1, 2, +1, "3000" });
    probes.push_back ({ "hold: the sound limit", [&] (auto& s, Rig&) { s = flatState (2, 2400, 1500); }, [] (Rig& r) { return r.pos (Env::amp, 2); },
                        [&] (Rig& r) { return (CurveEdit::kSoundMax - 1500 - 2400) * ppm (r); }, 0, +1, 2, +1, "cannot be longer than 4 s" });
    probes.push_back ({ "hold level 0", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 3); },
                        [&] (Rig& r) { return 0.4 * r.ap(); }, 1, +1, 3, -1, "0%" });
    probes.push_back ({ "hold level 100", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.pos (Env::amp, 3); },
                        [&] (Rig& r) { return 0.6 * r.ap(); }, 1, -1, 3, +1, "100%" });
    probes.push_back ({ "release min", [&] (auto& s, Rig&) { s = baseState(); }, [] (Rig& r) { return r.rel(); },
                        [&] (Rig& r) { return (300 - CurveEdit::kRelMin) * ppm (r); }, 0, -1, 4, -1, "release cannot go below 0.5 ms" });
    probes.push_back ({ "release: the sound limit", [&] (auto& s, Rig& r) { s = baseState(); s.relMs = 3400; r.g.setViewMs (60000); },
                        [] (Rig& r) { return r.rel(); }, [&] (Rig& r) { return (CurveEdit::kSoundMax - 500 - 3400) * ppm (r); }, 0, +1, 4, +1,
                        "cannot be longer than 4 s" });
    for (const auto& pr : probes)
    {
        INFO (pr.name);
        for (const double push : { 5.0, 7.0 })
        {
            auto s = baseState();
            Rig r;
            pr.setup (s, r);
            r.ce.setState (s);
            r.ce.setGeom (r.g);
            if (std::string (pr.name) != "release: the sound limit")
            {
                r.g.setViewMs (r.ce.picEndMs() / 0.9);
                r.ce.setGeom (r.g);
            }
            const P from = pr.from (r);
            const double go = (pr.dist (r) + push + (pr.axis == 0 ? dead : deadY)) * pr.dir;
            r.ce.press (from, {});
            const P to = pr.axis == 0 ? P { from.x + float (go), from.y } : P { from.x, from.y + float (go) };
            const auto c = r.ce.drag (to, {});
            r.ce.release();
            INFO ("push " << push);
            if (push < 6)
            {
                CHECK (c.limit.which == -1);
                CHECK (c.limit.text.empty());
            }
            else
            {
                CHECK (c.limit.which == pr.which);
                CHECK (c.limit.side == pr.side);
                CHECK (! c.limit.text.empty());
                CHECK (c.limit.text.find (pr.word) != std::string::npos);
                std::string low = c.limit.text;
                std::transform (low.begin(), low.end(), low.begin(), [] (unsigned char ch) { return char (std::tolower (ch)); });
                CHECK (low == c.limit.text);
            }
        }
    }
}

// L6: the right edge of the axis is no limit any more. A hold / release drag past it stops at 0.98 of the axis, names nothing
// and says pushingEdge; a grown axis (setGeom during the drag) keeps the node under the hand, follow() moves it to the new
// edge; the hand back inside: the node is where the hand is on the axis now and the push is over.
TEST_CASE ("ui_edit_edge_push_names_nothing_and_a_grown_axis_moves_the_node_with_the_edge")
{
    for (const bool release : { false, true })
    {
        INFO ((release ? "release" : "hold"));
        Rig r;   // hold 500, release 300
        const P from = release ? r.rel() : r.pos (Env::amp, 3);
        const auto value = [&] { return release ? r.ce.state().relMs : r.ce.state().amp.back().t; };
        const double fixed = release ? r.ce.holdMs() : r.ce.state().relMs;   // the part of the sound the drag leaves alone
        r.ce.press (from, {});
        const P out { float (r.g.PR + 30), from.y };
        auto c = r.ce.drag (out, {});
        CHECK (c.limit.which == -1);
        CHECK (c.limit.text.empty());
        CHECK (r.ce.pushingEdge());
        const double edge0 = value();
        CHECK (edge0 == Approx (std::floor (0.98 * r.g.V - fixed)));
        // the axis grows by half: the node follows the edge
        r.g.setViewMs (r.g.V * 1.5);
        r.ce.setGeom (r.g);
        c = r.ce.follow();
        CHECK (c.changed);
        CHECK (value() == Approx (std::floor (0.98 * r.g.V - fixed)));
        CHECK (value() > edge0);
        CHECK (r.ce.pushingEdge());
        // the hand back inside: the node is under it (the 3 px dead zone lags toward the press) on the grown axis, the push
        // is over
        const float x = float (r.g.xOf (1000));
        r.ce.drag ({ x, from.y }, {});
        CHECK_FALSE (r.ce.pushingEdge());
        const float lag = x > from.x ? 3.0f : -3.0f;
        CHECK (value() + (release ? fixed : 0.0) == Approx (r.g.tOf (x - lag)).margin (1.01));
        CHECK (r.ce.release());
        CHECK_FALSE (r.ce.pushingEdge());
    }
}

// L6: an edit keeps hold + release within 4000 ms (hold alone 3000); keys and numbers alike. An old sound already past it is
// not cut: hold 2800 + release 1500 stays as it is, a right key on the hold changes nothing, a left key lowers it.
TEST_CASE ("ui_edit_sound_limit_4000_and_an_old_longer_sound_is_not_cut")
{
    auto s = baseState();
    s.amp.back().t = 2800;
    s.relMs = 1500;
    Rig r (s);
    CHECK (r.ce.picEndMs() == Approx (4300));
    r.ce.press (r.pos (Env::amp, 3), {});
    r.ce.release();   // selects the hold
    auto c = r.ce.key (CurveEdit::Key::right, {});
    CHECK (r.ce.state().amp.back().t == Approx (2800));
    c = r.ce.key (CurveEdit::Key::left, {});
    CHECK (r.ce.state().amp.back().t == Approx (2799));
    // a drag of the hold to the right: it stays at 2799 (it may not grow), the sound limit is named
    r.g.setViewMs (60000);
    r.ce.setGeom (r.g);
    r.ce.press (r.pos (Env::amp, 3), {});
    c = r.ce.drag ({ r.pos (Env::amp, 3).x + 200.0f, r.pos (Env::amp, 3).y }, {});
    r.ce.release();
    CHECK (r.ce.state().amp.back().t == Approx (2799));
    CHECK (c.limit.text == CurveEdit::kSoundMsg);
    // a fresh sound: the hold stops at 4000 - release, the release at 4000 - hold
    Rig f;
    f.g.setViewMs (60000);
    f.ce.setGeom (f.g);
    f.ce.press (f.pos (Env::amp, 3), {});
    f.ce.drag ({ f.pos (Env::amp, 3).x + 400.0f, f.pos (Env::amp, 3).y }, {});
    f.ce.release();
    CHECK (f.ce.state().amp.back().t == Approx (CurveEdit::kHoldMax));   // release 300: the hold limit bites first
    f.ce.press (f.rel(), {});
    c = f.ce.drag ({ f.rel().x + 400.0f, f.rel().y }, {});
    f.ce.release();
    CHECK (f.ce.state().relMs == Approx (CurveEdit::kSoundMax - CurveEdit::kHoldMax));
    CHECK (f.ce.picEndMs() == Approx (CurveEdit::kSoundMax));
    CHECK (c.limit.which == 4);
    CHECK (c.limit.text == CurveEdit::kSoundMsg);
}
