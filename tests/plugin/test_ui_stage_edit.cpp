// StageEditor (PLAN v3.1 C2, C9, C10; W8-A): the mouse, the keys, the numbers of the top row, the plates and the help on the
// stage. The logic runs on synthesised mouse events sent straight to the component (no window, no message loop); the model
// rules themselves are tested in test_ui_edit.cpp. The editor sits over a StageView of the plugin's stage size (the Toph
// geometry, 1240x394), as Editor stacks them, so the numbers and the bands are hit where StageView draws them.
// PNGs for human review (never compared) go to build/ui-snapshots.
//
// W8-A rewrite: the S mark, the R pill (time | curve), the length / end handle and the edge scroll are gone (v4: the hold is
// the sustain dot, the release is always a time, the length follows the sustain, C2); the release time and the attack /
// sustain numbers go to the env* rows. The old cases that tested those now test what replaced them (named below).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/sound_spec.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using bd::uimath::StageGeom;
using Catch::Approx;

namespace
{
    constexpr int kW = 1240, kH = 394;   // frame::stage() of v3.1

    struct Rig
    {
        // Most cases mean the old drum (4 amp dots, hold 1200 ms at 0, release 100 ms): the step 4 default is put on the
        // processor before the editor reads it. Rig (false) keeps the step 5 default (Start 808: attack 0.5 ms, hold 400 ms 25%,
        // release 500 ms, no extra points): its release slope is long and loud enough for release points.
        static std::unique_ptr<bd::plugin::Processor> makeRigProc (bool step4)
        {
            auto q = makeProcessor();
            if (step4)
                putStep4Default (*q);
            return q;
        }
        std::unique_ptr<bd::plugin::Processor> proc;
        juce::Component host;
        Animator anim { host };
        int begins = 0, ends = 0;
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };
        StageView view { ctx };
        StageEditor ed { ctx };
        StageGeom geom;
        std::vector<bool> live;

        explicit Rig (bool step4 = true) : proc (makeRigProc (step4))
        {
            anim.setManualClock (true);
            view.onViewChanged = [this] (const StageGeom& g, bool easing) {
                ed.setGeom (g, easing);
                geom = g;
            };
            view.setSize (kW, kH);
            ed.setSize (kW, kH);
            ed.setStageView (&view);
            sync();
            ed.onLive = [this] (bool on) { live.push_back (on); };
        }

        // The stage view gets the spec as it plays (as Editor feeds it) and its view ease runs out.
        void sync()
        {
            const auto spec = proc->currentSpec();
            view.setCurves (spec);
            view.setLength (spec.length);
            view.setTrigger (ed.model().trigger());
            for (int i = 0; i < 30; ++i)
                anim.tickForTest (16.0);
            ed.setGeom (view.geom());
            geom = view.geom();
        }

        static juce::Point<float> toF (juce::Point<double> p) { return { float (p.x), float (p.y) }; }
        juce::Point<float> ampDot (int i) const { return toF (ed.model().dotPos (CurveEdit::Env::amp, i)); }
        juce::Point<float> pitchDot (int i) const { return toF (ed.model().dotPos (CurveEdit::Env::pitch, i)); }
        juce::Point<float> relDot() const { return toF (ed.model().rHandlePos()); }
        juce::Point<float> num (int k) const { return view.numRects()[size_t (k)].getCentre(); }
        juce::Point<float> band (int k) const { return view.bandRects()[size_t (k)].getCentre(); }
        int ampCount() const { return int (proc->curves().amp.size()); }
        int last() const { return ampCount() - 1; }
        // A point on the envelope line between the attack and the next dot, away from the bend handle in the middle.
        juce::Point<float> linePoint() const
        {
            const auto& a = ed.model().state().amp;
            const double t = a[1].t + (a[2].t - a[1].t) * 0.3;
            return { float (geom.xOf (t)), float (ed.model().envY (ed.model().ampAt (t))) };
        }
        // A point on the release slope at share u of the release time.
        juce::Point<float> relLinePoint (double u) const
        {
            const auto& m = ed.model();
            return { float (geom.xOf (m.holdMs() + u * m.state().relMs)), float (m.envY (m.relLevelAt (u))) };
        }
        juce::Point<float> relPt (int i) const { return toF (ed.model().relPtPos (i)); }
        std::size_t relCount() const { return proc->curves().release.pts.size(); }
    };

    // A pointer on the editor: the MouseEvents JUCE would send.
    struct Pointer
    {
        explicit Pointer (juce::Component& comp) : c (comp) {}
        juce::Component& c;
        juce::Point<float> downPos;
        juce::Time t = juce::Time::getCurrentTime();

        juce::MouseEvent ev (juce::Point<float> p, int flags, int clicks, bool dragged) const
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (flags), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &c, &c, t, downPos, t, clicks, dragged);
        }
        static constexpr int kLeft = juce::ModifierKeys::leftButtonModifier;
        static constexpr int kShift = juce::ModifierKeys::shiftModifier;
        static constexpr int kRight = juce::ModifierKeys::rightButtonModifier;

        void move (juce::Point<float> p, int flags = 0) { c.mouseMove (ev (p, flags, 0, false)); }
        void down (juce::Point<float> p, int flags = kLeft, int clicks = 1) { downPos = p; c.mouseDown (ev (p, flags, clicks, false)); }
        void drag (juce::Point<float> p, int flags = kLeft) { c.mouseDrag (ev (p, flags, 1, true)); }
        void up (juce::Point<float> p, int flags = 0, int clicks = 1, bool dragged = false) { c.mouseUp (ev (p, flags, clicks, dragged)); }
        // Press, move by (dx, dy) in steps of 10 px, stay pressed.
        void dragBy (float dx, float dy, int flags = kLeft)
        {
            const auto start = downPos;
            const int n = std::max (1, int (std::ceil (std::max (std::abs (dx), std::abs (dy)) / 10.0f)));
            for (int i = 1; i <= n; ++i)
                drag (start + juce::Point<float> (dx * float (i) / float (n), dy * float (i) / float (n)), flags);
        }
        void doubleClick (juce::Point<float> p)
        {
            down (p, kLeft, 1);
            up (p, 0, 1);
            down (p, kLeft, 2);
            up (p, 0, 2);
            c.mouseDoubleClick (ev (p, kLeft, 2, false));
        }
    };

    bool hasUpper (const std::string& s)
    {
        return std::any_of (s.begin(), s.end(), [] (unsigned char ch) { return std::isupper (ch) != 0; });
    }
    bool noOldWords (const StageEditor::Plate& p)   // v11c: the middle node is "hold" (the host IDs keep envSustain*)
    {
        const auto bad = [] (const std::string& s) { return s.find ("sustain") != std::string::npos || s.find ("decay") != std::string::npos; };
        return ! bad (p.head) && ! bad (p.hint) && std::none_of (p.lines.begin(), p.lines.end(), bad);
    }
    bool lowercase (const StageEditor::Plate& p)
    {
        if (hasUpper (p.head) || hasUpper (p.hint))
            return false;
        return std::none_of (p.lines.begin(), p.lines.end(), hasUpper);
    }

    bool press (StageEditor& e, int code, int flags = 0, juce::juce_wchar ch = 0)
    {
        return e.keyPressed (juce::KeyPress (code, juce::ModifierKeys (flags), ch));
    }
    void select (Rig& r, juce::Point<float> p)
    {
        Pointer m (r.ed);
        m.down (p);
        m.up (p);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_double_click_adds_a_dot_and_removes_it")
{
    Rig r;
    Pointer m (r.ed);
    const int n0 = r.ampCount();
    const auto v0 = r.proc->curvesVersion();
    const auto mid = r.linePoint();
    REQUIRE (r.ed.overAt (mid).hit.kind == CurveEdit::Hit::Kind::line);
    m.move (mid);
    CHECK (r.proc->curvesVersion() == v0);   // a hover sends nothing
    CHECK (r.ed.plateText() == "the line");
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::pointer);
    m.doubleClick (mid);
    CHECK (r.ampCount() == n0 + 1);
    CHECK (r.proc->curvesVersion() > v0);
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);

    // the new dot is selected and sits at the click time: double-click on it removes it again
    const auto s = r.ed.model().selection();
    REQUIRE (s.has_value());
    CHECK (s->env == CurveEdit::Env::amp);
    m.doubleClick (r.ampDot (s->index));
    CHECK (r.ampCount() == n0);
    CHECK (r.begins == 2);
    CHECK (r.ends == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_first_dot_stays_and_says_so_for_3000_ms")
{
    Rig r;
    Pointer m (r.ed);
    const auto v0 = r.proc->curvesVersion();
    const int n0 = r.ampCount();
    const std::string msg = CurveEdit::kPermMsg;
    for (const auto p : { r.ampDot (1), r.ampDot (r.last()), r.relDot() })   // attack, hold, release
    {
        m.move (p);
        m.doubleClick (p);
        CHECK (r.ampCount() == n0);
        CHECK (r.proc->curvesVersion() == v0);
        CHECK (r.begins == 0);
        CHECK (r.ed.message() == msg);
        CHECK (r.ed.plateText() == msg);
        CHECK (r.ed.hintForTest() == msg);   // the hint line of the stage says it too
    }
    // v11c: a message stays 3 s (was 1.1 s), then the hint line rests again
    r.anim.tickForTest (2900);
    CHECK (r.ed.message() == msg);
    CHECK (r.ed.hintForTest() == msg);
    r.anim.tickForTest (150);
    CHECK (r.ed.message().empty());
    m.move (r.ampDot (1));
    CHECK (r.ed.hintForTest().empty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_drag_applies_live_and_is_one_gesture")
{
    Rig r;
    Pointer m (r.ed);
    const auto before = r.proc->curves().amp;
    const auto p = r.ampDot (2);
    m.down (p);
    CHECK (r.begins == 0);   // a press alone changes nothing
    CHECK (r.live.empty());
    auto v = r.proc->curvesVersion();
    int versionSteps = 0, moves = 0;
    for (int i = 1; i <= 8; ++i)
    {
        m.drag (p + juce::Point<float> (-3.0f * float (i), -4.0f * float (i)));
        ++moves;
        if (r.proc->curvesVersion() != v)
        {
            ++versionSteps;
            v = r.proc->curvesVersion();
        }
    }
    CHECK (versionSteps >= 2);          // live: the processor follows the hand
    CHECK (versionSteps <= moves);      // and never more than once per move
    CHECK (r.begins == 1);
    CHECK (r.ends == 0);
    REQUIRE (r.live.size() == 1);
    CHECK (r.live[0]);
    CHECK (r.ed.liveForTest());
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::move);   // C10: the cursor of the handle's axis (xy)
    // the handle in the hand burns in the way it goes now (up more than sideways)
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::mid);
    CHECK (r.ed.dotStatesForTest().env.state == HandleArt::State::drag);
    CHECK (r.ed.dotStatesForTest().env.active == HandleArt::Axis::y);

    // a drag that does not move changes nothing more
    const auto vNow = r.proc->curvesVersion();
    m.drag (p + juce::Point<float> (-24.0f, -32.0f));
    CHECK (r.proc->curvesVersion() == vNow);

    m.up (p + juce::Point<float> (-24.0f, -32.0f), 0, 1, true);
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    REQUIRE (r.live.size() == 2);
    CHECK_FALSE (r.live[1]);
    const auto after = r.proc->curves().amp;
    REQUIRE (after.size() == before.size());
    CHECK (after[2].t < before[2].t);   // left
    CHECK (after[2].v > before[2].v);   // up (louder)
    CHECK (r.ed.model().state().amp == after);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_shift_drags_fine")
{
    double dtNormal = 0, dtFine = 0;
    for (int fine = 0; fine < 2; ++fine)
    {
        Rig r;
        Pointer m (r.ed);
        const double t0 = r.proc->curves().amp[2].t;
        const auto p = r.ampDot (2);
        const int fl = Pointer::kLeft | (fine ? Pointer::kShift : 0);
        m.down (p, fl);
        m.dragBy (50.0f, 0.0f, fl);
        m.up (p + juce::Point<float> (50.0f, 0.0f), fine ? Pointer::kShift : 0, 1, true);
        (fine ? dtFine : dtNormal) = r.proc->curves().amp[2].t - t0;
    }
    CHECK (dtNormal > 30.0);
    CHECK (dtFine > 0.0);
    CHECK (dtFine < dtNormal / 4.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_hover_never_sets_curves_and_shows_states")
{
    Rig r;
    Pointer m (r.ed);
    const auto v0 = r.proc->curvesVersion();
    const double at0 = getPlain (*r.proc, "envAttackMs");
    for (int x = 4; x < kW; x += 7)
        for (int y = 2; y < kH; y += 13)
            m.move ({ float (x), float (y) });
    CHECK (r.proc->curvesVersion() == v0);
    CHECK (getPlain (*r.proc, "envAttackMs") == at0);
    CHECK (r.begins == 0);

    // a dot: state 1, the hot handle of StageView in hover, the move cursor
    m.move (r.ampDot (2));
    CHECK (r.ed.dotStatesForTest().amp[2] == 1);
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::mid);
    CHECK (r.ed.dotStatesForTest().env.index == 2);
    CHECK (r.ed.dotStatesForTest().env.state == HandleArt::State::hover);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::move);
    m.move (r.ampDot (1));
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::attack);
    m.move (r.ampDot (r.last()));
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::hold);
    // the release: sideways only
    m.move (r.relDot());
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::release);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::ew);
    // the line: no ghost (a double-click adds), the pointer
    m.move (r.linePoint());
    CHECK_FALSE (r.ed.dotStatesForTest().ghost.on);
    CHECK (r.ed.dotStatesForTest().amp[2] == 0);
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::none);
    // a number: up / down
    m.move (r.num (0));
    CHECK (r.ed.dotStatesForTest().num == 0);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::ns);
    // a band word (the fall, band 1, has no words and no hit)
    m.move (r.band (2));
    CHECK (r.ed.dotStatesForTest().band == 2);
    CHECK (r.ed.dotStatesForTest().num == -1);
    m.move (r.band (1));
    CHECK (r.ed.dotStatesForTest().band == -1);
    // the end of the sound is no handle in v4
    CHECK_FALSE (r.ed.dotStatesForTest().endHot);
    // leaving clears everything
    m.c.mouseExit (m.ev ({ 5.0f, 5.0f }, 0, 0, false));
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::normal);
    CHECK (r.ed.plateText().empty());
    CHECK (r.ed.dotStatesForTest().band == -1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_selection_shows_in_dot_states_and_goes_to_the_stage_view")
{
    Rig r;
    Pointer m (r.ed);
    const auto p = r.ampDot (1);
    m.move (p);
    m.down (p);
    m.up (p);
    CHECK (r.ed.dotStatesForTest().amp[1] == 3);   // selected + hover
    m.move ({ 700.0f, 40.0f });
    CHECK (r.ed.dotStatesForTest().amp[1] == 2);   // selected only
    CHECK (r.begins == 0);                          // selecting is not an edit
    // a click on nothing deselects
    const juce::Point<float> nothing (700.0f, float (r.geom.WB) - 6.0f);
    m.down (nothing);
    m.up (nothing);
    CHECK (r.ed.dotStatesForTest().amp[1] == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_plate_text_and_flip_at_the_edges")
{
    // W8-A rewrite: the plate of the mockup (part3 plateText): what the thing is, a line or two how it works, a hint.
    Rig r;
    Pointer m (r.ed);
    m.move (r.ampDot (1));
    auto pl = r.ed.plate();
    CHECK (pl.head.rfind ("attack  ", 0) == 0);
    CHECK (pl.head.find (" ms") != std::string::npos);
    CHECK (pl.head.find ('%') != std::string::npos);
    CHECK (pl.hint == "drag  /  always stays");
    REQUIRE_FALSE (pl.lines.empty());
    auto box = r.ed.plateRect();
    const auto d = r.ampDot (1);
    CHECK (box.getX() > d.x);   // right of the dot, below it (part3: +14, +14)
    CHECK (box.getY() > d.y);

    m.move (r.ampDot (2));
    CHECK (r.ed.plate().head.rfind ("point  ", 0) == 0);   // v11c: an extra point is a "point", not a "dot"
    CHECK (r.ed.plate().hint == "drag  /  double-click or del: remove");
    m.move (r.ampDot (r.last()));
    CHECK (r.ed.plate().head.rfind ("hold  ", 0) == 0);
    const auto bend = r.ed.model().bendPos (CurveEdit::Env::amp, 2);
    REQUIRE (bend.has_value());
    m.move (Rig::toF (*bend));
    CHECK (r.ed.plate().head.rfind ("bend of the fall  ", 0) == 0);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::ns);

    // the release handle sits near the right edge (the axis is the picture / 0.9): the plate goes to its left
    const auto rp = r.relDot();
    m.move (rp);
    pl = r.ed.plate();
    REQUIRE (getPlain (*r.proc, "envReleaseMs") == Approx (100.0));
    CHECK (pl.head == "release  100 ms");
    box = r.ed.plateRect();
    CHECK (box.getRight() <= float (kW) - 4.0f + 0.01f);
    CHECK (box.getRight() < rp.x);

    // a number: the plate hangs under the row; a band: the plate stands on the band
    m.move (r.num (4));
    CHECK (r.ed.plate().head == "release  100 ms");
    CHECK (r.ed.plate().hint == "drag up / down  /  double-click: default");
    CHECK (r.ed.plateRect().getY() >= 28.0f);
    m.move (r.band (0));
    CHECK (r.ed.plate().head.rfind ("attack  ", 0) == 0);
    CHECK (r.ed.plateRect().getBottom() == Approx (r.geom.WB - 12.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_every_envelope_plate_is_lowercase")
{
    Rig r;
    Pointer m (r.ed);
    std::vector<juce::Point<float>> at { r.ampDot (1), r.ampDot (2), r.ampDot (r.last()), r.relDot(), r.linePoint(),
                                         { float (kW) - 20.0f, 18.0f } };
    for (int i = 0; i < r.ampCount(); ++i)
        if (const auto b = r.ed.model().bendPos (CurveEdit::Env::amp, i))
            at.push_back (Rig::toF (*b));
    for (int k = 0; k < 5; ++k)
        at.push_back (r.num (k));
    for (int k = 0; k < 4; ++k)
        if (k != 1)   // the fall has no words and no plate
            at.push_back (r.band (k));
    for (int trig = 0; trig < 2; ++trig)
    {
        r.ed.setTrigger (trig == 1);
        for (const auto p : at)
        {
            m.move (p);
            const auto pl = r.ed.plate();
            CHECK_FALSE (pl.empty());
            CHECK (lowercase (pl));
            CHECK (noOldWords (pl));
        }
    }
    // the help too: every line lowercase, "hold" and no "sustain" / "decay", in both styles
    for (int trig = 0; trig < 2; ++trig)
    {
        r.ed.setTrigger (trig == 1);
        r.ed.setHelp (true);
        CHECK (r.ed.helpOpen());
        const auto lines = r.ed.helpLinesForTest();
        CHECK_FALSE (lines.empty());
        bool hold = false;
        for (const auto& l : lines)
        {
            CHECK_FALSE (hasUpper (l));
            CHECK (l.find ("sustain") == std::string::npos);
            CHECK (l.find ("decay") == std::string::npos);
            hold = hold || l.find ("hold") != std::string::npos;
        }
        CHECK (hold);
        r.ed.setHelp (false);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_release_plates_follow_the_mockup_v11c")
{
    // part3:250-259: the release point says "point  +<ms>  <%>", a bend of the release is "bend of the release", the release
    // slope line is "the line" with the count of extra points, the hold plate in the note style has a second line.
    Rig r (false);
    Pointer m (r.ed);
    const auto line = r.relLinePoint (0.3);
    m.move (line);
    CHECK (r.ed.plate().head == "the line");
    REQUIRE_FALSE (r.ed.plate().lines.empty());
    CHECK (r.ed.plate().lines[0] == "double-click: add a point here (up to 6 extra, now 0).");
    m.doubleClick (line);
    REQUIRE (r.relCount() == 1);
    m.move (r.relPt (0));
    REQUIRE (r.ed.hoverForTest().hit.kind == CurveEdit::Hit::Kind::rPoint);
    auto pl = r.ed.plate();
    const auto& st = r.ed.model().state();
    const auto& rp = st.relPts[0];
    const double ms = std::round (rp.u * st.relMs);
    CHECK (pl.head.rfind ("point  +", 0) == 0);
    CHECK (pl.head.find (" ms  ") != std::string::npos);
    CHECK (pl.head.back() == '%');
    CHECK (pl.head == "point  +" + std::to_string (static_cast<long long> (ms)) + " ms  "
                          + std::to_string (static_cast<long long> (std::llround (st.amp.back().v * rp.k * 100.0))) + "%");
    CHECK (pl.hint == "drag  /  double-click or del: remove");
    CHECK (lowercase (pl));
    // the hold dot: two lines in the note style, one in trigger
    m.move (r.ampDot (r.last()));
    CHECK (r.ed.plate().lines.size() == 2);
    r.ed.setTrigger (true);
    m.move (r.ampDot (r.last()));
    CHECK (r.ed.plate().lines.size() == 1);
    // the plates of the release handle and the hold number
    m.move (r.relDot());
    CHECK (r.ed.plate().hint == "drag sideways  /  always stays");
    m.move (r.num (2));
    CHECK (r.ed.plate().head.rfind ("hold  ", 0) == 0);
    m.move (r.num (3));
    CHECK (r.ed.plate().head.rfind ("hold level  ", 0) == 0);
    // the fall: no hit
    CHECK (r.view.bandRects()[1].isEmpty());
    CHECK (r.ed.overAt (r.band (1)).kind != StageEditor::Over::Kind::band);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_hold_drag_keeps_to_the_frozen_axis_and_leaves_the_length")
{
    // W8-A rewrite of ui_stageedit_end_drag_changes_the_length_and_the_edge_scroll_grows_it (step 5 W4-A: renamed, the end
    // handle and the edge scroll it named are long gone): there is no length edit in v4 (C2: the length follows the hold).
    // The hold dot pulled past the right edge keeps to the frozen axis (part3:315) and is one edit; the legacy length row is
    // never touched (its host ID is still envSustainMs).
    Rig r;
    Pointer m (r.ed);
    const double len0 = getPlain (*r.proc, "length");
    const double ts0 = r.ed.model().state().amp.back().t;
    const double cap = std::floor (ts0 + 0.98 * r.geom.V - r.ed.model().picEndMs());
    const auto s0 = r.ampDot (r.last());
    m.move (s0);
    m.down (s0);
    m.dragBy (float (r.geom.PR) + 40.0f - s0.x, 0.0f);
    const double ts1 = r.ed.model().state().amp.back().t;
    CHECK (ts1 > ts0);
    CHECK (ts1 <= std::max (ts0, cap) + 1e-9);
    m.up ({ float (r.geom.PR) + 40.0f, s0.y }, 0, 1, true);
    CHECK_FALSE (r.anim.running());
    CHECK (getPlain (*r.proc, "envSustainMs") == Approx (ts1).margin (0.051));
    CHECK (r.proc->curves().amp.back().t == ts1);
    CHECK (getPlain (*r.proc, "length") == len0);
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_outside_curves_wait_for_the_drag_end")
{
    Rig r;
    Pointer m (r.ed);
    const auto p = r.ampDot (2);
    m.down (p);
    m.dragBy (-20.0f, 0.0f);
    const auto during = r.ed.model().state().amp;
    // somebody else loads curves while the hand is down
    auto other = r.proc->curves();
    other.amp = { { 0, 0, 0 }, { 3, 1, 0 }, { 300, 0.5, -0.2 }, { 900, 0.1, 0 } };
    r.ed.setCurves (other);
    CHECK (r.ed.model().state().amp == during);   // not replaced under the hand
    m.up (p + juce::Point<float> (-20.0f, 0.0f), 0, 1, true);
    CHECK (r.ed.model().state().amp == r.proc->curves().amp);   // the processor is the truth at the end
    // outside the drag the model follows, and nothing is sent back; the attack, the sustain and the release are the env*
    // rows' (C2), the curves give the extra dots and the bends
    const auto v = r.proc->curvesVersion();
    r.ed.setCurves (other);
    auto want = other.amp;
    want[1].t = getPlain (*r.proc, "envAttackMs");
    want[1].v = getPlain (*r.proc, "envAttackLevel");
    want.back().t = std::max (getPlain (*r.proc, "envSustainMs"), want[1].t + 1.0);
    want.back().v = getPlain (*r.proc, "envSustainLevel");
    CHECK (r.ed.model().state().amp == want);
    CHECK (r.proc->curvesVersion() == v);
    // a host change of an env* row reaches the model without any edit of ours
    const int b0 = r.begins;
    setPlain (*r.proc, "envAttackLevel", 0.5);
    CHECK (r.ed.model().state().amp[1].v == Approx (0.5).margin (0.001));
    setPlain (*r.proc, "envReleaseMs", 333.0);
    CHECK (r.ed.model().state().relMs == Approx (333.0).margin (0.1));
    CHECK (r.begins == b0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_right_click_on_an_amp_dot_opens_the_menu_for_that_dot")
{
    Rig r;
    std::vector<int> opened;
    r.ed.menuOverrideForTest = [&] (int i) { opened.push_back (i); };
    Pointer m (r.ed);
    const auto v0 = r.proc->curvesVersion();
    m.down (r.ampDot (2), Pointer::kRight);
    m.up (r.ampDot (2));
    REQUIRE (opened.size() == 1);
    CHECK (opened[0] == 2);
    // ctrl + left button is the same click on the mac (isPopupMenu)
    const int ctrlLeft = Pointer::kLeft | juce::ModifierKeys::ctrlModifier;
    if (juce::ModifierKeys (ctrlLeft).isPopupMenu())
    {
        m.down (r.ampDot (1), ctrlLeft);
        m.up (r.ampDot (1));
        REQUIRE (opened.size() == 2);
        CHECK (opened[1] == 1);
    }
    // not on a dot, not on a pitch dot: no menu
    const auto n = opened.size();
    m.down ({ 600.0f, float (r.geom.WB) - 6.0f }, Pointer::kRight);
    m.up ({ 600.0f, float (r.geom.WB) - 6.0f });
    m.down (r.pitchDot (1), Pointer::kRight);
    m.up (r.pitchDot (1));
    CHECK (opened.size() == n);
    // a menu changes nothing by itself and starts no edit; the dot is selected
    CHECK (r.proc->curvesVersion() == v0);
    CHECK (r.begins == 0);
    REQUIRE (r.ed.model().selection().has_value());
    CHECK (r.ed.model().dragging() == false);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_menu_removes_only_an_extra_dot")
{
    // W8-A (was ui_stageedit_menu_items_hold_no_hold_remove): the S items are gone (v4: the hold is the sustain dot, C2);
    // the menu has one item. An extra dot goes as one edit, the attack, the sustain and the origin stay.
    Rig r;
    const int n0 = r.ampCount();
    REQUIRE (n0 >= 4);   // the factory sound has extra dots
    const auto v0 = r.proc->curvesVersion();
    r.ed.menuResult (StageEditor::menuNone, 2);
    CHECK (r.proc->curvesVersion() == v0);
    r.ed.menuResult (StageEditor::menuRemove, 2);
    CHECK (r.ampCount() == n0 - 1);
    CHECK (r.proc->curves().ampHold == n0 - 2);
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    const auto before = r.proc->curves().amp;
    for (int i : { 0, 1, r.ampCount() - 1 })
    {
        r.ed.menuResult (StageEditor::menuRemove, i);
        CHECK (r.proc->curves().amp == before);
        CHECK (r.ed.message() == std::string (CurveEdit::kPermMsg));
    }
    CHECK (r.begins == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_release_point_added_by_double_click_removed_by_double_click_del_and_menu")
{
    // v11c (step 5 W4-A): extra points on the release slope. A double-click on the slope adds one (one step, it goes to the
    // processor with the curves), a double-click, Del on the hover or the menu removes it (one step each).
    Rig r (false);
    Pointer m (r.ed);
    REQUIRE (r.relCount() == 0);
    const auto line = r.relLinePoint (0.3);
    const auto o = r.ed.overAt (line);
    REQUIRE (o.kind == StageEditor::Over::Kind::model);
    REQUIRE (o.hit.kind == CurveEdit::Hit::Kind::rLine);
    m.move (line);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::pointer);
    const auto v0 = r.proc->curvesVersion();
    m.doubleClick (line);
    REQUIRE (r.relCount() == 1);
    CHECK (r.proc->curves().release.pts == r.ed.model().state().relPts);
    CHECK (r.proc->curves().release.pts[0].u == Approx (0.3).margin (0.02));
    CHECK (r.proc->curvesVersion() > v0);
    CHECK (r.ampCount() == 3);   // the fall is not touched
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);

    // the point under the hand: hot as a release point in StageView, Del removes it
    const auto pt = r.relPt (0);
    m.move (pt);
    REQUIRE (r.ed.hoverForTest().hit.kind == CurveEdit::Hit::Kind::rPoint);
    CHECK (r.ed.dotStatesForTest().env.kind == StageView::Kind::relPoint);
    CHECK (r.ed.dotStatesForTest().env.index == 0);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::move);
    CHECK (press (r.ed, juce::KeyPress::deleteKey));
    CHECK (r.relCount() == 0);
    CHECK (r.begins == 2);
    CHECK (r.ends == 2);

    // again, and a double-click on it removes it
    m.doubleClick (line);
    REQUIRE (r.relCount() == 1);
    m.doubleClick (r.relPt (0));
    CHECK (r.relCount() == 0);
    CHECK (r.begins == 4);

    // again, and the menu: a right-click on the point opens it for that point, "remove point" removes it
    m.doubleClick (line);
    REQUIRE (r.relCount() == 1);
    std::vector<int> opened;
    r.ed.menuOverrideForTest = [&] (int i) { opened.push_back (i); };
    m.down (r.relPt (0), Pointer::kRight);
    m.up (r.relPt (0));
    REQUIRE (opened.size() == 1);
    CHECK (opened[0] == StageEditor::kMenuRel);
    CHECK (r.begins == 5);   // the menu itself changes nothing
    r.ed.menuResult (StageEditor::menuNone, opened[0]);
    CHECK (r.relCount() == 1);
    r.ed.menuResult (StageEditor::menuRemove, opened[0]);
    CHECK (r.relCount() == 0);
    CHECK (r.begins == 6);
    CHECK (r.ends == 6);
    r.ed.menuResult (StageEditor::menuRemove, StageEditor::kMenuRel);   // no such point any more: nothing
    CHECK (r.begins == 6);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_hold_double_click_says_it_stays_for_3000_ms")
{
    // v11c: the hold (like the attack and the release) never goes; a double-click or Del on it only answers, in the hint line
    // too, for 3 s.
    Rig r (false);
    Pointer m (r.ed);
    const auto v0 = r.proc->curvesVersion();
    const auto h = r.ampDot (r.last());
    m.move (h);
    REQUIRE (r.ed.hoverForTest().hit.kind == CurveEdit::Hit::Kind::dot);
    m.doubleClick (h);
    CHECK (r.ampCount() == 3);
    CHECK (r.proc->curvesVersion() == v0);
    CHECK (r.begins == 0);
    const std::string msg = CurveEdit::kPermMsg;
    CHECK (r.ed.message() == msg);
    CHECK (r.ed.hintForTest() == msg);
    r.anim.tickForTest (2990);
    m.move (h);
    CHECK (r.ed.message() == msg);
    CHECK (r.ed.hintForTest() == msg);
    r.anim.tickForTest (20);
    m.move (h);
    CHECK (r.ed.message().empty());
    CHECK (r.ed.hintForTest().empty());
    // Del says the same
    CHECK (press (r.ed, juce::KeyPress::deleteKey));
    CHECK (r.ed.hintForTest() == msg);
    CHECK (r.proc->curvesVersion() == v0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_far_release_push_marks_the_limit_until_the_mouse_up")
{
    // v11c: a drag that pushes against a limit hands it to StageView (the number of the top row turns green, min / max under
    // it); the mark goes with the hand. Here the release pulled far (40 px) below its 0.5 ms minimum.
    Rig r (false);
    Pointer m (r.ed);
    const auto p = r.relDot();
    const float toMin = float (r.ed.model().rXOf (r.ed.model().state().relMs) - r.ed.model().rXOf (CurveEdit::kRelMin));
    REQUIRE (toMin > 0.0f);
    CHECK (r.ed.limitForTest() == std::pair<int, int> (-1, 0));
    m.move (p);
    m.down (p);
    m.dragBy (-10.0f, 0.0f);   // inside the range: no mark
    CHECK (r.ed.limitForTest() == std::pair<int, int> (-1, 0));
    m.dragBy (-(toMin + 40.0f), 0.0f);
    CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (CurveEdit::kRelMin).margin (0.051));
    CHECK (r.ed.limitForTest() == std::pair<int, int> (4, -1));
    // the words of the limit (W4-C, part3:347) are in the hint line while the hand pushes ...
    const std::string words = "release cannot go below 0.5 ms: the shortest fade without a click";
    CHECK (r.ed.hintForTest() == words);
    m.up (p + juce::Point<float> (-(toMin + 40.0f), 0.0f), 0, 1, true);
    CHECK (r.ed.limitForTest() == std::pair<int, int> (-1, 0));
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    // ... they stay after the mouse up, and the hint line rests again 3000 ms after the last push
    CHECK (r.ed.hintForTest() == words);
    r.anim.tickForTest (2900);
    CHECK (r.ed.hintForTest() == words);
    r.anim.tickForTest (150);
    m.move (r.ampDot (1));
    CHECK (r.ed.hintForTest().empty());

    // Esc clears it too
    const auto p2 = r.relDot();
    m.down (p2);
    m.dragBy (-60.0f, 0.0f);
    CHECK (r.ed.limitForTest() == std::pair<int, int> (4, -1));
    CHECK (press (r.ed, juce::KeyPress::escapeKey));
    CHECK (r.ed.limitForTest() == std::pair<int, int> (-1, 0));
    m.up (p2, 0, 1, true);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_r_drag_changes_the_release_time_and_shape")
{
    // W8-A rewrite: the release handle moves sideways only (its shape is the cr bend dot) and writes envReleaseMs; it sits on
    // the zero line at ts + plat + r and always stays.
    Rig r;
    Pointer m (r.ed);
    const double rel0 = getPlain (*r.proc, "envReleaseMs");
    const double legacy0 = getPlain (*r.proc, "ampRelMs");
    const double c0 = r.proc->curves().release.c;
    const auto p = r.relDot();
    CHECK (p.y == Approx (r.geom.zeroY()));
    m.move (p);
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::ew);
    m.down (p);
    m.dragBy (-30.0f, -20.0f);   // left: the axis is frozen during the drag, the release may not push the picture off it
    CHECK (r.ed.dotStatesForTest().env.active == HandleArt::Axis::x);
    m.up (p + juce::Point<float> (-30.0f, -20.0f), 0, 1, true);
    const double rel1 = getPlain (*r.proc, "envReleaseMs");
    CHECK (rel1 < rel0 - 20.0);
    CHECK (r.proc->curves().release.c == c0);   // y does nothing
    CHECK (getPlain (*r.proc, "ampRelMs") == legacy0);
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    CHECK (r.ed.model().state().relMs == Approx (rel1).margin (0.051));
    CHECK (r.proc->curves().ampHold == r.ampCount() - 1);

    // Shift fine
    const auto p2 = r.relDot();
    m.down (p2, Pointer::kLeft | Pointer::kShift);
    m.dragBy (-20.0f, 0.0f, Pointer::kLeft | Pointer::kShift);
    m.up (p2, Pointer::kShift, 1, true);
    CHECK (rel1 - getPlain (*r.proc, "envReleaseMs") > 0.0);
    CHECK (rel1 - getPlain (*r.proc, "envReleaseMs") < 10.0);

    // double-click: the release always stays
    const double rel2 = getPlain (*r.proc, "envReleaseMs");
    const int b = r.begins;
    m.doubleClick (r.relDot());
    CHECK (getPlain (*r.proc, "envReleaseMs") == rel2);
    CHECK (r.begins == b);
    CHECK (r.ed.message() == std::string (CurveEdit::kPermMsg));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_numbers_drag_as_one_step_and_double_click_puts_the_start_808_default")
{
    // W8-A rewrite of ui_stageedit_pill_toggles_the_release_mode_and_curve_mode_dims_r (step 5 W4-A: renamed, the pill is
    // gone since v4; the defaults are the Start 808 of 2026-12-10). The numbers of the top row: each one drags up / down as
    // one history step on its env* row, a double-click puts its default back.
    Rig r;
    Pointer m (r.ed);
    REQUIRE (getPlain (*r.proc, "envAttackMs") == Approx (0.5));
    // attack ms: up = longer (exp)
    m.move (r.num (0));
    m.down (r.num (0));
    CHECK (r.ed.numDraggingForTest());
    CHECK (r.begins == 0);
    m.dragBy (0.0f, -50.0f);
    CHECK (r.begins == 1);
    CHECK (r.ends == 0);
    CHECK (r.ed.liveForTest());
    CHECK (r.ed.dotStatesForTest().num == 0);
    m.up (r.num (0) + juce::Point<float> (0.0f, -50.0f), 0, 1, true);
    CHECK_FALSE (r.ed.numDraggingForTest());
    CHECK (r.ends == 1);
    CHECK_FALSE (r.ed.liveForTest());
    CHECK (getPlain (*r.proc, "envAttackMs") == Approx (std::round (0.5 * std::exp (2.0) * 10.0) / 10.0).margin (0.051));
    CHECK (r.proc->curves().amp[1].t == r.ed.model().state().amp[1].t);   // the picture follows (curves() carries amp)
    r.sync();

    // the hold level: 1 per 200 px
    m.move (r.num (3));
    m.down (r.num (3));
    m.dragBy (0.0f, -40.0f);
    m.up (r.num (3) + juce::Point<float> (0.0f, -40.0f), 0, 1, true);
    CHECK (getPlain (*r.proc, "envSustainLevel") == Approx (0.2).margin (0.001));
    CHECK (r.begins == 2);
    CHECK (r.ends == 2);
    r.sync();

    // the release: down = shorter
    m.move (r.num (4));
    m.down (r.num (4));
    m.dragBy (0.0f, 30.0f);
    m.up (r.num (4) + juce::Point<float> (0.0f, 30.0f), 0, 1, true);
    CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (std::round (100.0 * std::exp (-0.9))).margin (0.051));
    CHECK (r.begins == 3);
    r.sync();

    // the attack peak never under 1%; the attack time never past the next dot
    m.move (r.num (1));
    m.down (r.num (1));
    m.dragBy (0.0f, 400.0f);
    m.up (r.num (1), 0, 1, true);
    CHECK (getPlain (*r.proc, "envAttackLevel") == Approx (0.01).margin (0.0005));
    r.sync();
    m.move (r.num (0));
    m.down (r.num (0));
    m.dragBy (0.0f, -300.0f);
    m.up (r.num (0), 0, 1, true);
    CHECK (getPlain (*r.proc, "envAttackMs") <= r.proc->curves().amp[2].t - 1.0 + 0.051);
    r.sync();

    // double-click: the default (one step each)
    const int b = r.begins;
    m.doubleClick (r.num (1));
    CHECK (getPlain (*r.proc, "envAttackLevel") == Approx (1.0));
    m.doubleClick (r.num (4));
    CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (500.0));
    CHECK (r.begins == b + 2);
    CHECK (r.ends == r.begins);

    // all five on the three nodes of the step 5 sound, moved away first: attack 0.5 ms 100%, hold 400 ms 25%, release 500 ms
    Rig q (false);
    Pointer n (q.ed);
    REQUIRE (q.ampCount() == 3);
    setPlain (*q.proc, "envAttackMs", 7.0);
    setPlain (*q.proc, "envAttackLevel", 0.6);
    setPlain (*q.proc, "envSustainMs", 900.0);
    setPlain (*q.proc, "envSustainLevel", 0.7);
    setPlain (*q.proc, "envReleaseMs", 1500.0);
    q.sync();
    for (int k = 0; k < 5; ++k)
        n.doubleClick (q.num (k));
    CHECK (getPlain (*q.proc, "envAttackMs") == Approx (0.5).margin (0.051));
    CHECK (getPlain (*q.proc, "envAttackLevel") == Approx (1.0).margin (0.0005));
    CHECK (getPlain (*q.proc, "envSustainMs") == Approx (400.0).margin (0.051));
    CHECK (getPlain (*q.proc, "envSustainLevel") == Approx (0.25).margin (0.0005));
    CHECK (getPlain (*q.proc, "envReleaseMs") == Approx (500.0).margin (0.051));
    CHECK (q.begins == 5);
    CHECK (q.ends == 5);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_trigger_style_dims_the_marks")
{
    // W8-A rewrite: the S / R tags are gone (StageView draws the handles). Owner v11c: no held stretch in either style, the
    // release node sits at the same x in note and trigger; the trigger flag still flips and the plates say so.
    Rig r;
    setPlain (*r.proc, "envSustainLevel", 0.6);
    const double x0 = r.ed.model().rHandlePos().x;
    r.ed.setTrigger (true);
    CHECK (r.ed.model().trigger());
    CHECK (r.ed.model().rHandlePos().x == Approx (x0));
    r.sync();
    Pointer m (r.ed);
    m.move (r.band (2));
    CHECK (r.ed.plate().head.rfind ("hold  ", 0) == 0);   // v11c: the same words in both styles
    m.move (r.relDot());
    REQUIRE_FALSE (r.ed.plate().lines.empty());
    CHECK (r.ed.plate().lines[0].rfind ("trigger:", 0) == 0);
    r.ed.setTrigger (false);
    CHECK_FALSE (r.ed.model().trigger());
    CHECK (r.ed.model().rHandlePos().x == Approx (x0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_help_opens_on_the_question_mark_and_any_click_closes_it")
{
    Rig r;
    Pointer m (r.ed);
    const auto q = r.ed.helpButtonRect().getCentre();
    m.move (q);
    CHECK (r.ed.hoverForTest().kind == StageEditor::Over::Kind::q);
    CHECK (r.ed.plateText() == "how the envelope works");
    CHECK (r.ed.cursorForTest() == StageEditor::Cursor::pointer);
    CHECK (r.ed.helpRect().isEmpty());
    m.down (q);
    m.up (q);
    CHECK (r.ed.helpOpen());
    const auto box = r.ed.helpRect();
    CHECK_FALSE (box.isEmpty());
    CHECK (box.getX() >= 0.0f);
    CHECK (box.getRight() <= float (kW));
    CHECK (r.ed.plateText().empty());   // no plate over the help
    // while it is open, a press on a dot only closes it (nothing moves)
    const auto v0 = r.proc->curvesVersion();
    m.down (r.ampDot (2));
    m.dragBy (-30.0f, -30.0f);
    m.up (r.ampDot (2), 0, 1, true);
    CHECK_FALSE (r.ed.helpOpen());
    CHECK (r.proc->curvesVersion() == v0);
    CHECK (r.begins == 0);
    // Esc closes it too
    r.ed.setHelp (true);
    CHECK (r.ed.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (r.ed.helpOpen());
    CHECK_FALSE (r.ed.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));   // then Esc is the host's again
}

// ---------------------------------------------------------------- PNGs for a human (never compared)

namespace
{
    struct BlackStage : juce::Component
    {
        BlackStage (juce::Component& a, juce::Component& b)
        {
            addAndMakeVisible (a);
            addAndMakeVisible (b);
        }
        void resized() override
        {
            for (auto* c : getChildren())
                c->setBounds (getLocalBounds());
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_png_s_and_r_time_curve_trigger_and_hover")
{
    // W8-A rewrite: the plates, the numbers, the help and the trigger style over the stage view (no S / R tags, no pill).
    Rig r;
    BlackStage stage { r.view, r.ed };
    stage.setSize (kW, kH);
    r.sync();
    Pointer m (r.ed);
    const auto png = [&] (const std::string& name, float scale) { CHECK (renderToPng (stage, kW, kH, scale, name).existsAsFile()); };
    png ("stageedit-rest@1", 1.0f);
    m.move (r.relDot());
    png ("stageedit-hover-release@1", 1.0f);
    m.move (r.ampDot (1));
    png ("stageedit-hover-attack@1", 1.0f);
    png ("stageedit-hover-attack@2", 2.0f);
    m.move (r.num (2));
    png ("stageedit-hover-number@1", 1.0f);
    m.move (r.band (1));
    png ("stageedit-hover-band@1", 1.0f);
    m.move (r.linePoint());
    png ("stageedit-hover-line@1", 1.0f);
    m.c.mouseExit (m.ev ({ 5.0f, 5.0f }, 0, 0, false));
    r.ed.setHelp (true);
    png ("stageedit-help@1", 1.0f);
    png ("stageedit-help@2", 2.0f);
    r.ed.setHelp (false);
    r.ed.setTrigger (true);
    r.sync();
    r.ed.setHelp (true);
    png ("stageedit-help-trigger@1", 1.0f);
}

// ---------------------------------------------------------------- the keyboard


TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_keys_need_a_selection_and_the_focus_request")
{
    Rig r;
    CHECK (r.ed.getWantsKeyboardFocus());
    const auto v0 = r.proc->curvesVersion();
    CHECK_FALSE (press (r.ed, juce::KeyPress::upKey));
    CHECK_FALSE (press (r.ed, juce::KeyPress::deleteKey));
    CHECK_FALSE (press (r.ed, 's', 0, 's'));
    CHECK_FALSE (press (r.ed, juce::KeyPress::escapeKey));   // not ours when nothing is dragged
    CHECK (r.proc->curvesVersion() == v0);
    CHECK (r.begins == 0);
    select (r, r.ampDot (1));
    CHECK_FALSE (press (r.ed, juce::KeyPress::upKey, juce::ModifierKeys::commandModifier));   // the host's shortcut
    CHECK_FALSE (press (r.ed, 'x', 0, 'x'));
    CHECK (r.begins == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_arrows_nudge_the_selected_dot_and_shift_is_fine")
{
    // The dot at 820 ms, 0.32 (amp[3]: the v4 factory is attack 0.5 ms, 200 ms 0.9, 820 ms 0.32, sustain 1200 ms)
    Rig r;
    select (r, r.ampDot (3));
    const auto a0 = r.proc->curves().amp[3];
    CHECK (press (r.ed, juce::KeyPress::rightKey));
    CHECK (r.proc->curves().amp[3].t == Approx (a0.t + 1.0));
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    CHECK (press (r.ed, juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier));
    CHECK (r.proc->curves().amp[3].t == Approx (a0.t + 0.9));
    CHECK (r.begins == 2);
    CHECK (press (r.ed, juce::KeyPress::upKey));
    CHECK (r.proc->curves().amp[3].v > a0.v);
    CHECK (press (r.ed, juce::KeyPress::downKey));
    CHECK (r.proc->curves().amp[3].v == Approx (a0.v).epsilon (1e-9));

    // a pitch dot: a semitone per arrow
    select (r, r.pitchDot (1));
    const double f0 = r.proc->curves().pitch[1].v;
    CHECK (press (r.ed, juce::KeyPress::upKey));
    CHECK (r.proc->curves().pitch[1].v > f0 * 1.05);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_delete_and_backspace_remove_and_the_first_dot_stays")
{
    Rig r;
    Pointer m (r.ed);
    const int n0 = r.ampCount();
    REQUIRE (n0 >= 5);   // the factory sound has two extra dots
    // part3 keydown: Del on the handle under the pointer, no selection needed
    m.move (r.ampDot (2));
    REQUIRE_FALSE (r.ed.model().selection().has_value());
    CHECK (press (r.ed, juce::KeyPress::deleteKey));
    CHECK (r.ampCount() == n0 - 1);
    CHECK (r.begins == 1);
    // the selected dot when the pointer is on nothing
    select (r, r.ampDot (2));
    m.move ({ 700.0f, float (r.geom.WB) - 6.0f });
    CHECK (press (r.ed, juce::KeyPress::backspaceKey));
    CHECK (r.ampCount() == n0 - 2);
    // the attack and the release under the pointer: refused, said, nothing sent
    const auto v = r.proc->curvesVersion();
    for (const auto p : { r.ampDot (1), r.relDot() })
    {
        m.move (p);
        CHECK (press (r.ed, juce::KeyPress::deleteKey));
        CHECK (r.ampCount() == n0 - 2);
        CHECK (r.proc->curvesVersion() == v);
        CHECK (r.ed.message() == std::string (CurveEdit::kPermMsg));
        CHECK (r.ed.plateText() == std::string (CurveEdit::kPermMsg));
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_escape_during_a_drag_restores_the_start")
{
    Rig r;
    Pointer m (r.ed);
    const auto before = r.proc->curves();
    const auto p = r.ampDot (2);
    m.down (p);
    m.dragBy (-30.0f, -30.0f);
    REQUIRE (r.proc->curves().amp != before.amp);
    REQUIRE (r.ed.liveForTest());
    CHECK (press (r.ed, juce::KeyPress::escapeKey));
    CHECK (r.proc->curves().amp == before.amp);
    CHECK (r.proc->curves().pitch == before.pitch);
    CHECK (r.ed.model().state().amp == before.amp);
    CHECK_FALSE (r.ed.liveForTest());
    CHECK (r.begins == 1);
    CHECK (r.ends == 1);
    REQUIRE (r.live.size() == 2);
    // the hand is still down: more moves and the release change nothing
    m.drag (p + juce::Point<float> (-60.0f, -50.0f));
    m.up (p + juce::Point<float> (-60.0f, -50.0f), 0, 1, true);
    CHECK (r.proc->curves().amp == before.amp);
    CHECK (r.ends == 1);

    // the sustain dot: it and its env* row come back
    const double st0 = getPlain (*r.proc, "envSustainMs");
    const auto e0 = r.ampDot (r.last());
    m.move (e0);
    m.down (e0);
    m.dragBy (-80.0f, 0.0f);
    REQUIRE (getPlain (*r.proc, "envSustainMs") != st0);
    CHECK (press (r.ed, juce::KeyPress::escapeKey));
    CHECK (r.proc->curves().amp == before.amp);
    CHECK (getPlain (*r.proc, "envSustainMs") == Approx (st0).margin (0.051));
    m.up (e0, 0, 1, true);

    // the release handle
    const double rel0 = getPlain (*r.proc, "envReleaseMs");
    const auto rp = r.relDot();
    m.down (rp);
    m.dragBy (-30.0f, 0.0f);
    REQUIRE (getPlain (*r.proc, "envReleaseMs") != rel0);
    CHECK (press (r.ed, juce::KeyPress::escapeKey));
    CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (rel0).margin (0.051));
    m.up (rp, 0, 1, true);

    // a number of the top row
    const double sl0 = getPlain (*r.proc, "envSustainLevel");
    m.move (r.num (3));
    m.down (r.num (3));
    m.dragBy (0.0f, -60.0f);
    REQUIRE (getPlain (*r.proc, "envSustainLevel") != sl0);
    CHECK (press (r.ed, juce::KeyPress::escapeKey));
    CHECK (getPlain (*r.proc, "envSustainLevel") == Approx (sl0).margin (0.0005));
    CHECK_FALSE (r.ed.numDraggingForTest());
    m.drag (r.num (3) + juce::Point<float> (0.0f, -90.0f));
    m.up (r.num (3), 0, 1, true);
    CHECK (getPlain (*r.proc, "envSustainLevel") == Approx (sl0).margin (0.0005));
    CHECK (r.begins == r.ends);
}

// L6 (owner 2026-12-10): the hold and the release go right in one gesture. The hand past the right edge grows the axis
// (x1.5 a second, frames only while it grows), the node follows the edge up to the limit (hold 3000 ms, hold + release
// 4000 ms), the number turns green and the hint line names the limit; the whole gesture is one history step.
TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_one_gesture_drags_the_hold_and_the_release_to_the_sound_limit")
{
    const auto tickUntilStill = [] (Rig& r) {
        int n = 0;
        while (r.ed.growingForTest() && n < 2000)
        {
            r.anim.tickForTest (16.0);
            ++n;
        }
        return n;
    };
    // the hold: Start 808 (attack 0.5 ms, hold 400 ms, release 500 ms) -> the hold stops at 3000 ms
    {
        Rig r (false);
        Pointer m (r.ed);
        REQUIRE (getPlain (*r.proc, "envSustainMs") == Approx (400).margin (0.051));
        REQUIRE (getPlain (*r.proc, "envReleaseMs") == Approx (500).margin (0.051));
        const double v0 = r.geom.V;
        const auto h = r.ampDot (r.last());
        m.move (h);
        m.down (h);
        m.dragBy (float (r.geom.PR) + 40.0f - h.x, 0.0f);
        CHECK (r.ed.growingForTest());
        CHECK (r.anim.running());
        const int frames = tickUntilStill (r);
        CHECK (frames > 10);
        CHECK (frames < 2000);
        CHECK (r.geom.V > v0);
        CHECK (r.ed.model().state().amp.back().t == Approx (CurveEdit::kHoldMax));
        CHECK (r.ed.limitForTest() == std::pair<int, int> (2, 1));
        CHECK (r.ed.hintForTest() == CurveEdit::kHoldMsg);
        CHECK_FALSE (r.ed.growingForTest());
        m.up ({ float (r.geom.PR) + 40.0f, h.y }, 0, 1, true);
        CHECK (getPlain (*r.proc, "envSustainMs") == Approx (CurveEdit::kHoldMax).margin (0.051));
        CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (500).margin (0.051));
        CHECK (r.begins == 1);
        CHECK (r.ends == 1);
    }
    // the hold with a long release (1500 ms): it stops at 4000 - 1500, the sound limit is named
    {
        Rig r (false);
        setPlain (*r.proc, "envReleaseMs", 1500.0);
        r.sync();
        Pointer m (r.ed);
        const auto h = r.ampDot (r.last());
        m.move (h);
        m.down (h);
        m.dragBy (float (r.geom.PR) + 40.0f - h.x, 0.0f);
        tickUntilStill (r);
        CHECK (r.ed.model().state().amp.back().t == Approx (CurveEdit::kSoundMax - 1500));
        CHECK (r.ed.hintForTest() == CurveEdit::kSoundMsg);
        m.up ({ float (r.geom.PR) + 40.0f, h.y }, 0, 1, true);
        CHECK (getPlain (*r.proc, "envSustainMs") == Approx (2500).margin (0.051));
        CHECK (r.ends == 1);
    }
    // the release: from 500 ms to 4000 - 400 in one gesture
    {
        Rig r (false);
        Pointer m (r.ed);
        const auto p = r.relDot();
        m.move (p);
        m.down (p);
        m.dragBy (float (r.geom.PR) + 40.0f - p.x, 0.0f);
        CHECK (r.ed.growingForTest());
        tickUntilStill (r);
        CHECK (r.ed.model().state().relMs == Approx (CurveEdit::kSoundMax - 400));
        CHECK (r.ed.model().picEndMs() == Approx (CurveEdit::kSoundMax));
        CHECK (r.ed.limitForTest() == std::pair<int, int> (4, 1));
        CHECK (r.ed.hintForTest() == CurveEdit::kSoundMsg);
        m.up ({ float (r.geom.PR) + 40.0f, p.y }, 0, 1, true);
        CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (3600).margin (0.051));
        CHECK (getPlain (*r.proc, "envSustainMs") == Approx (400).margin (0.051));
        CHECK (r.begins == 1);
        CHECK (r.ends == 1);
        CHECK_FALSE (r.ed.growingForTest());
    }
}

// L6: the hand back inside stops the growth (the node is under the hand on the grown axis); Esc during a growing drag puts
// the start back and stops it.
TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_axis_growth_stops_inside_and_escape_restores_the_start")
{
    {
        Rig r (false);
        Pointer m (r.ed);
        const auto h = r.ampDot (r.last());
        m.move (h);
        m.down (h);
        m.dragBy (float (r.geom.PR) + 40.0f - h.x, 0.0f);
        for (int i = 0; i < 30; ++i)
            r.anim.tickForTest (16.0);
        REQUIRE (r.ed.growingForTest());
        // inside, with the whole picture (hold + release 500) on the axis now: the growth stops, the hold is under the hand
        const float x = float (r.geom.xOf (0.98 * r.geom.V - 500 - 60));
        m.drag ({ x, h.y });
        CHECK_FALSE (r.ed.growingForTest());
        const double v = r.geom.V;
        for (int i = 0; i < 10; ++i)
            r.anim.tickForTest (16.0);
        CHECK (r.geom.V == v);
        CHECK (r.ed.model().state().amp.back().t == Approx (r.geom.tOf (x - (x > h.x ? 3 : -3))).margin (1.01));
        m.up ({ x, h.y }, 0, 1, true);
        CHECK (r.begins == 1);
        CHECK (r.ends == 1);
    }
    {
        Rig r (false);
        Pointer m (r.ed);
        const auto before = r.proc->curves();
        const auto h = r.ampDot (r.last());
        m.move (h);
        m.down (h);
        m.dragBy (float (r.geom.PR) + 40.0f - h.x, 0.0f);
        for (int i = 0; i < 40; ++i)
            r.anim.tickForTest (16.0);
        REQUIRE (getPlain (*r.proc, "envSustainMs") > 500);
        CHECK (press (r.ed, juce::KeyPress::escapeKey));
        CHECK_FALSE (r.ed.growingForTest());
        CHECK (getPlain (*r.proc, "envSustainMs") == Approx (400).margin (0.051));
        CHECK (r.proc->curves().amp == before.amp);
        CHECK (r.begins == 1);
        CHECK (r.ends == 1);
        m.up ({ float (r.geom.PR) + 40.0f, h.y }, 0, 1, true);
        CHECK (r.ends == 1);
    }
}

// L6: an old project with a sound longer than 4 s (hold 2800 + release 1500) opens as it was and its numbers are not cut;
// a number drag may lower it, not make it longer.
TEST_CASE_METHOD (PluginTestFixture, "ui_stageedit_old_long_sound_opens_without_a_cut")
{
    auto src = makeProcessor();
    setPlain (*src, "envSustainMs", 2800.0);
    setPlain (*src, "envReleaseMs", 1500.0);
    const auto bytes = stateBytes (*src);
    Rig r (false);
    loadBytes (*r.proc, bytes);
    r.sync();
    CHECK (getPlain (*r.proc, "envSustainMs") == Approx (2800).margin (0.051));
    CHECK (getPlain (*r.proc, "envReleaseMs") == Approx (1500).margin (0.051));
    CHECK (r.ed.model().state().amp.back().t == Approx (2800).margin (0.051));
    CHECK (r.ed.model().state().relMs == Approx (1500).margin (0.051));
    CHECK (r.ed.model().picEndMs() == Approx (4300).margin (0.11));
    // the hold number dragged up: it stays (it may not grow), dragged down: it goes down
    Pointer m (r.ed);
    m.down (r.num (2));
    m.drag (r.num (2) + juce::Point<float> (0.0f, -60.0f));
    CHECK (getPlain (*r.proc, "envSustainMs") == Approx (2800).margin (0.051));
    m.drag (r.num (2) + juce::Point<float> (0.0f, 20.0f));
    CHECK (getPlain (*r.proc, "envSustainMs") < 2800);
    m.up (r.num (2) + juce::Point<float> (0.0f, 20.0f), 0, 1, true);
    // the release number up from a fresh sound stops at 4000 - hold
    Rig f (false);
    Pointer n (f.ed);
    n.down (f.num (4));
    n.drag (f.num (4) + juce::Point<float> (0.0f, -400.0f));
    n.up (f.num (4) + juce::Point<float> (0.0f, -400.0f), 0, 1, true);
    CHECK (getPlain (*f.proc, "envReleaseMs") == Approx (CurveEdit::kSoundMax - 400).margin (0.051));
}
