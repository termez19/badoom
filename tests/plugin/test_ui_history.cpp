// B3-H: the undo / redo history (PLAN 3.12). Logic only, no pixels: one step per gesture over the processor's snapshots.
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/sample.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/History.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using bd::plugin::ui::History;
namespace ui = bd::plugin::ui;

namespace
{
std::shared_ptr<const bd::LayerSample> historySample (std::size_t frames = 4800)
{
    std::vector<float> pcm (frames);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = 0.5f * std::sin (0.05f * static_cast<float> (i));
    return bd::makeSample (48000, bd::f32ToB64 (pcm), "history", bd::kMaxSampleFrames);
}

// One whole gesture: begin, edit, end.
template <typename Edit>
void gesture (History& h, Edit edit)
{
    h.begin();
    edit();
    h.end();
}
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "ui_history_param_undo_redo")
{
    auto p = makeProcessor();
    History h (*p);
    int notified = 0;
    h.setOnChange ([&notified] { ++notified; });

    REQUIRE_FALSE (h.canUndo());
    REQUIRE_FALSE (h.canRedo());
    REQUIRE_FALSE (h.undo());
    REQUIRE_FALSE (h.redo());

    const double before = getPlain (*p, "dirtAmount");
    gesture (h, [&] { setPlain (*p, "dirtAmount", 35.0); });
    const double after = getPlain (*p, "dirtAmount");
    REQUIRE (after != before);
    REQUIRE (h.canUndo());
    REQUIRE_FALSE (h.canRedo());
    REQUIRE (notified == 1);

    REQUIRE (h.undo());
    REQUIRE (getPlain (*p, "dirtAmount") == before);
    REQUIRE_FALSE (h.canUndo());
    REQUIRE (h.canRedo());
    REQUIRE (notified == 2);

    REQUIRE (h.redo());
    REQUIRE (getPlain (*p, "dirtAmount") == after);
    REQUIRE (h.canUndo());
    REQUIRE_FALSE (h.canRedo());
    REQUIRE (notified == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_one_step_per_gesture_and_new_step_clears_redo")
{
    auto p = makeProcessor();
    History h (*p);

    gesture (h, [&] {
        setPlain (*p, "dirtAmount", 10.0);
        setPlain (*p, "dirtAmount", 20.0);
        setPlain (*p, "length", 700.0);
    });
    REQUIRE (h.undoCount() == 1);
    gesture (h, [&] { setPlain (*p, "wave", 2.0); });
    REQUIRE (h.undoCount() == 2);

    REQUIRE (h.undo());
    REQUIRE (h.canRedo());
    gesture (h, [&] { setPlain (*p, "subOn", 0.0); });   // a new step: the redo stack goes
    REQUIRE_FALSE (h.canRedo());
    REQUIRE (h.undoCount() == 2);

    REQUIRE (h.undo());
    REQUIRE (h.undo());
    REQUIRE (getPlain (*p, "dirtAmount") == 0.0);
    REQUIRE_FALSE (h.canUndo());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_nested_gestures_record_once")
{
    auto p = makeProcessor();
    History h (*p);
    h.begin();
    setPlain (*p, "dirtAmount", 10.0);
    h.begin();
    setPlain (*p, "length", 700.0);
    h.end();
    REQUIRE (h.gestureOpen());
    REQUIRE (h.undoCount() == 0);   // the inner end() records nothing
    h.end();
    REQUIRE_FALSE (h.gestureOpen());
    REQUIRE (h.undoCount() == 1);
    h.end();                        // unbalanced: ignored
    REQUIRE (h.undoCount() == 1);

    REQUIRE (h.undo());
    REQUIRE (getPlain (*p, "dirtAmount") == 0.0);
    REQUIRE (getPlain (*p, "length") != 700.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_curves_change")
{
    auto p = makeProcessor();
    History h (*p);
    const auto c0 = p->curves();
    auto c = c0;
    c.pitch[0].v += 37.0;
    gesture (h, [&] { p->setCurves (c.pitch, c.amp, c0.ampHold, c0.release.c); });
    REQUIRE (h.undoCount() == 1);

    // The mark and c count too.
    gesture (h, [&] { p->setCurves (c.pitch, c.amp, 1, 0.42); });
    REQUIRE (h.undoCount() == 2);

    REQUIRE (h.undo());
    REQUIRE (p->curves().ampHold == c0.ampHold);
    REQUIRE (p->curves().pitch[0].v == c.pitch[0].v);
    REQUIRE (h.undo());
    REQUIRE (p->curves().pitch[0].v == c0.pitch[0].v);
    REQUIRE (h.redo());
    REQUIRE (p->curves().pitch[0].v == c.pitch[0].v);
    REQUIRE (h.redo());
    REQUIRE (p->curves().ampHold == 1);
    REQUIRE (p->curves().release.c == 0.42);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_sample_load_and_clear")
{
    auto p = makeProcessor();
    History h (*p);
    const auto sample = historySample();
    REQUIRE (p->curves().layer.hit.sample == nullptr);

    gesture (h, [&] { p->setLayerSample (sample); });
    REQUIRE (h.undoCount() == 1);
    gesture (h, [&] { p->clearLayerSample(); });
    REQUIRE (h.undoCount() == 2);
    REQUIRE (p->curves().layer.hit.sample == nullptr);

    REQUIRE (h.undo());
    REQUIRE (p->curves().layer.hit.sample == sample);   // the same object, not a copy
    REQUIRE (h.undo());
    REQUIRE (p->curves().layer.hit.sample == nullptr);
    REQUIRE (h.redo());
    REQUIRE (p->curves().layer.hit.sample == sample);

    // Another sample is a step even when the numbers are the same.
    gesture (h, [&] { p->setLayerSample (historySample()); });
    REQUIRE (h.undoCount() == 2);
    REQUIRE (p->curves().layer.hit.sample != sample);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_201_steps_keep_200")
{
    auto p = makeProcessor();
    History h (*p);
    for (int i = 1; i <= 201; ++i)
        gesture (h, [&] { setPlain (*p, "length", 100.0 + static_cast<double> (i)); });
    REQUIRE (h.undoCount() == 200);

    int undone = 0;
    while (h.undo())
        ++undone;
    REQUIRE (undone == 200);
    // The oldest step (100 -> 101) is gone: the last undo lands on 101, not on the start value.
    REQUIRE (getPlain (*p, "length") == 101.0);
    int redone = 0;
    while (h.redo())
        ++redone;
    REQUIRE (redone == 200);
    REQUIRE (getPlain (*p, "length") == 301.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_identical_gesture_records_nothing")
{
    auto p = makeProcessor();
    History h (*p);
    int notified = 0;
    h.setOnChange ([&notified] { ++notified; });

    gesture (h, [] {});
    gesture (h, [&] { setPlain (*p, "length", getPlain (*p, "length")); });
    gesture (h, [&] {   // out and back inside one gesture
        setPlain (*p, "dirtAmount", 50.0);
        setPlain (*p, "dirtAmount", 0.0);
    });
    const auto c = p->curves();
    gesture (h, [&] { p->setCurves (c.pitch, c.amp, c.ampHold, c.release.c); });
    REQUIRE (h.undoCount() == 0);
    REQUIRE_FALSE (h.canUndo());
    REQUIRE (notified == 0);

    // A step that is dropped also leaves the redo stack alone.
    gesture (h, [&] { setPlain (*p, "dirtAmount", 20.0); });
    REQUIRE (h.undo());
    gesture (h, [] {});
    REQUIRE (h.canRedo());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_undo_blocked_during_a_gesture")
{
    auto p = makeProcessor();
    History h (*p);
    gesture (h, [&] { setPlain (*p, "dirtAmount", 20.0); });
    REQUIRE (h.undo());
    gesture (h, [&] { setPlain (*p, "length", 700.0); });   // clears redo
    gesture (h, [&] { setPlain (*p, "dirtAmount", 30.0); });
    REQUIRE (h.undo());                                       // redo has one step now

    h.begin();
    setPlain (*p, "wave", 2.0);
    REQUIRE_FALSE (h.undo());
    REQUIRE_FALSE (h.redo());
    REQUIRE (getPlain (*p, "wave") == 2.0);   // nothing was applied
    REQUIRE (getPlain (*p, "dirtAmount") == 0.0);
    h.end();
    REQUIRE (h.undo());                       // free again
    REQUIRE (getPlain (*p, "wave") != 2.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_200_snapshots_share_the_sample")
{
    auto p = makeProcessor();
    History h (*p);
    const auto big = historySample (48000 * 3);   // 3 s
    REQUIRE (big != nullptr);
    const long base = big.use_count();            // this variable only
    p->setLayerSample (big);
    const long withProcessor = big.use_count();
    REQUIRE (withProcessor > base);

    for (int i = 1; i <= 200; ++i)
        gesture (h, [&] { setPlain (*p, "length", 100.0 + static_cast<double> (i)); });
    REQUIRE (h.undoCount() == 200);
    // 200 steps with a before and an after each (the before of a step is held by a snapshot too): every one shares the pointer.
    REQUIRE (big.use_count() >= withProcessor + 400);
    REQUIRE (p->curves().layer.hit.sample == big);

    // The pointer is the same object in every state, so nothing was copied (a copy would give a different pointer).
    while (h.undo())
        REQUIRE (p->curves().layer.hit.sample == big);
}

// ---------------------------------------------------------------- the stage editor over the history (W8-A, PLAN v3.1 C2)

namespace
{
// A StageEditor over a StageView of the stage size, its UiContext opening and closing steps of a History (as Editor wires it).
struct StageRig
{
    std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
    History history { *proc };
    juce::Component host;
    ui::Animator anim { host };
    ui::UiContext ctx { *proc, anim, [this] { history.begin(); }, [this] { history.end(); } };
    ui::StageView view { ctx };
    ui::StageEditor ed { ctx };

    StageRig()
    {
        anim.setManualClock (true);
        view.onViewChanged = [this] (const bd::uimath::StageGeom& g, bool easing) { ed.setGeom (g, easing); };
        view.setSize (1240, 394);
        ed.setSize (1240, 394);
        ed.setStageView (&view);
        const auto spec = proc->currentSpec();
        view.setCurves (spec);
        view.setLength (spec.length);
        for (int i = 0; i < 30; ++i)
            anim.tickForTest (16.0);
        ed.setGeom (view.geom());
    }

    juce::MouseEvent ev (juce::Point<float> p, juce::Point<float> down, bool pressed, bool dragged)
    {
        const auto t = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p,
                                 juce::ModifierKeys (pressed ? juce::ModifierKeys::leftButtonModifier : 0), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &ed, &ed, t, down, t, 1, dragged);
    }
    // Press at `at`, move by (dx, dy) in n steps, `beforeUp` sees the state with the button still down, then let go.
    template <typename Check>
    void gestureAt (juce::Point<float> at, float dx, float dy, int n, Check beforeUp)
    {
        ed.mouseMove (ev (at, at, false, false));
        ed.mouseDown (ev (at, at, true, false));
        juce::Point<float> p = at;
        for (int i = 1; i <= n; ++i)
        {
            p = at + juce::Point<float> (dx * float (i) / float (n), dy * float (i) / float (n));
            ed.mouseDrag (ev (p, at, true, true));
        }
        beforeUp();
        ed.mouseUp (ev (p, at, false, true));
    }
};
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "ui_history_stage_dot_drag_is_one_step_at_the_mouse_up")
{
    StageRig r;
    const auto before = r.proc->curves();
    const auto q = r.ed.model().dotPos (ui::CurveEdit::Env::amp, 2);
    const juce::Point<float> at (static_cast<float> (q.x), static_cast<float> (q.y));
    r.gestureAt (at, -20.0f, -40.0f, 8, [&] {
        CHECK (r.proc->curves().amp != before.amp);   // live: the processor follows the hand
        CHECK (r.history.undoCount() == 0);           // but no step is written while the hand is down
        CHECK_FALSE (r.history.undo());               // and undo waits for the end of the gesture
    });
    REQUIRE (r.history.undoCount() == 1);             // the mouse up: exactly one step
    const auto after = r.proc->curves();
    REQUIRE (after.amp != before.amp);
    REQUIRE (r.history.undo());
    CHECK (r.proc->curves().amp == before.amp);
    REQUIRE (r.history.redo());
    CHECK (r.proc->curves().amp == after.amp);

    // the sustain dot moves an env* row and the curves together: still one step, undone as one
    const double st0 = getPlain (*r.proc, "envSustainMs");
    const auto amp0 = r.proc->curves().amp;
    const auto s = r.ed.model().dotPos (ui::CurveEdit::Env::amp, static_cast<int> (amp0.size()) - 1);
    r.gestureAt ({ static_cast<float> (s.x), static_cast<float> (s.y) }, -60.0f, 0.0f, 6, [] {});
    REQUIRE (r.history.undoCount() == 2);
    REQUIRE (getPlain (*r.proc, "envSustainMs") < st0);
    REQUIRE (r.history.undo());
    CHECK (getPlain (*r.proc, "envSustainMs") == st0);
    CHECK (r.proc->curves().amp == amp0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_stage_number_drag_is_one_step")
{
    StageRig r;
    const double rel0 = getPlain (*r.proc, "envReleaseMs");
    const auto at = r.view.numRects()[4].getCentre();   // the release number of the top row
    r.gestureAt (at, 0.0f, -60.0f, 12, [&] {
        CHECK (getPlain (*r.proc, "envReleaseMs") > rel0);
        CHECK (r.history.undoCount() == 0);
    });
    REQUIRE (r.history.undoCount() == 1);
    const double rel1 = getPlain (*r.proc, "envReleaseMs");
    REQUIRE (r.history.undo());
    CHECK (getPlain (*r.proc, "envReleaseMs") == rel0);
    REQUIRE (r.history.redo());
    CHECK (getPlain (*r.proc, "envReleaseMs") == rel1);

    // a press on a number that does not move writes nothing
    r.gestureAt (r.view.numRects()[0].getCentre(), 0.0f, 0.0f, 1, [] {});
    CHECK (r.history.undoCount() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_history_release_point_add_and_remove_are_one_step_each")
{
    // v11c (step 5 W4-A): a release point is part of the curves, so its double-click is one step and undo brings back the
    // release exactly (no points, then the point).
    StageRig r;
    REQUIRE (r.proc->curves().release.pts.empty());
    const auto& m = r.ed.model();
    const auto g = r.view.geom();
    const auto line = juce::Point<float> (static_cast<float> (g.xOf (m.holdMs() + 0.3 * m.state().relMs)),
                                          static_cast<float> (m.envY (m.relLevelAt (0.3))));
    REQUIRE (r.ed.overAt (line).hit.kind == ui::CurveEdit::Hit::Kind::rLine);
    const auto before = r.proc->curves();
    const auto dbl = [&] (juce::Point<float> p) {
        r.ed.mouseMove (r.ev (p, p, false, false));
        r.ed.mouseDown (r.ev (p, p, true, false));
        r.ed.mouseUp (r.ev (p, p, false, false));
        r.ed.mouseDoubleClick (r.ev (p, p, true, false));
    };
    dbl (line);
    REQUIRE (r.proc->curves().release.pts.size() == 1);
    REQUIRE (r.history.undoCount() == 1);
    const auto added = r.proc->curves();
    REQUIRE (r.history.undo());
    CHECK (r.proc->curves().release.pts == before.release.pts);
    CHECK (r.proc->curves().release.c == before.release.c);
    r.ed.setCurves (r.proc->curves());   // as Editor does when curvesVersion moves
    CHECK (r.ed.model().state().relPts.empty());
    REQUIRE (r.history.redo());
    CHECK (r.proc->curves().release.pts == added.release.pts);
    r.ed.setCurves (r.proc->curves());
    REQUIRE (r.ed.model().state().relPts == added.release.pts);

    // remove it (Del on the hover): one step, undone as one
    const auto pt = r.ed.model().relPtPos (0);
    const juce::Point<float> at (static_cast<float> (pt.x), static_cast<float> (pt.y));
    r.ed.mouseMove (r.ev (at, at, false, false));
    REQUIRE (r.ed.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
    CHECK (r.proc->curves().release.pts.empty());
    REQUIRE (r.history.undoCount() == 2);
    REQUIRE (r.history.undo());
    CHECK (r.proc->curves().release.pts == added.release.pts);
    CHECK (r.proc->curves().release.c == added.release.c);
}
