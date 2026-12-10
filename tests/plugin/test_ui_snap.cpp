// W7-B: the snapshots (PLAN v3.1 C11, C15). Save / hold / let go / take (one undo step) / clear, the waiting cell '…', the
// automatic 'before' of an opened panel and the memory of five snapshots. The processor renders the root on the calling
// thread (renderNow) and the block gets its view by setView, as the editor does on every new view.
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/History.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;

namespace
{
    struct Rig
    {
        Rig() : proc (makeProcessor()), anim (host), ctx { *proc, anim, {}, {} }, history (*proc), snap (ctx)
        {
            ctx.beginEdit = [this] { history.begin(); };
            ctx.endEdit = [this] { history.end(); };
            snap.onShowView = [this] (std::shared_ptr<const bd::WaveView> v) { shown.push_back (std::move (v)); };
            render();
        }

        ~Rig() { proc->collectPreview(); }

        // What the editor does after a change: the 30 ms poll, the root render, the new view to the block.
        void render()
        {
            proc->pollParams();
            REQUIRE (proc->takeStore().renderNow (0));
            view = proc->waveView();
            REQUIRE (view != nullptr);
            REQUIRE (view->generation == proc->takeStore().generation());
            snap.setView (view);
        }

        void set (const char* id, double v) { setPlain (*proc, id, v); }
        // Another sound: the dirt is in the root take (a new render, a new view), the release only in the voice.
        void sound (double dirt, double relMs)
        {
            set ("dirtAmount", dirt);
            set ("envReleaseMs", relMs);
        }
        double get (const char* id) { return getPlain (*proc, id); }

        // Plays one block (the preview requests are taken at its start) and returns the peak of the output.
        float block()
        {
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            buf.clear();
            proc->processBlock (buf, midi);
            return buf.getMagnitude (0, 512);
        }

        std::unique_ptr<bd::plugin::Processor> proc;
        juce::Component host;
        Animator anim;
        UiContext ctx;
        History history;
        SnapBlock snap;
        std::shared_ptr<const bd::WaveView> view;
        std::vector<std::shared_ptr<const bd::WaveView>> shown;
    };

    juce::Point<int> centre (int index) { return SnapBlock::cellRect (index).getCentre(); }
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_geometry_is_the_block_418x204")
{
    CHECK (SnapBlock::kW == frame::snapW);
    CHECK (SnapBlock::kH == frame::snapH);
    // part5h-below.html:157-170: four cells 89x82 at y 22 over 382 px from x 18, before 232 and now 142 at y 112.
    CHECK (SnapBlock::cellRect (0) == juce::Rectangle<int> (18, 22, 89, 82));
    CHECK (SnapBlock::cellRect (3) == juce::Rectangle<int> (311, 22, 89, 82));
    CHECK (SnapBlock::cellRect (SnapBlock::before) == juce::Rectangle<int> (18, 112, 232, 66));
    CHECK (SnapBlock::cellRect (SnapBlock::now) == juce::Rectangle<int> (258, 112, 142, 66));
    for (int i = 0; i < SnapBlock::kSlots; ++i)
        CHECK (SnapBlock::cellRect (i).getRight() <= SnapBlock::kX0 + SnapBlock::kPW);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_save_hold_let_go_take_clear")
{
    Rig r;
    const double rel0 = r.get ("envReleaseMs");

    // Save: a click on an empty cell keeps the current sound (its values and its root view with the take).
    r.snap.press (centre (1));
    REQUIRE (r.snap.has (1));
    CHECK_FALSE (r.snap.waiting (1));
    CHECK (r.snap.flashing (1));
    CHECK (r.snap.viewOf (1) == r.view);
    REQUIRE (r.snap.viewOf (1)->take != nullptr);
    CHECK (r.history.undoCount() == 0);   // saving is not an edit

    // Another sound.
    r.sound (40.0, rel0 + 150.0);
    r.render();
    CHECK (r.snap.viewOf (1) != r.view);

    // Hold: the second voice plays the snapshot's take, the stage gets its view; the sound itself does not move.
    r.snap.press (centre (1));
    CHECK (r.snap.held() == 1);
    REQUIRE (r.shown.size() == 1);
    CHECK (r.shown.back() == r.snap.viewOf (1));
    float peak = 0.0f;
    for (int i = 0; i < 8; ++i)
        peak = std::max (peak, r.block());
    CHECK (peak > 0.05f);
    CHECK (r.get ("envReleaseMs") == rel0 + 150.0);
    CHECK (r.history.undoCount() == 0);

    // Let go: the stage is back on the current sound, the second voice releases to 0.
    r.snap.release();
    CHECK (r.snap.held() == SnapBlock::none);
    REQUIRE (r.shown.size() == 2);
    CHECK (r.shown.back() == nullptr);
    // The release is the snapshot's (rel0), not the current one (rel0 + 150): silent within rel0 and a block.
    int quiet = 0;
    while (r.block() > 0.0f && quiet < 400)
        ++quiet;
    const double tailMs = quiet * 512.0 / 48.0;
    CHECK (tailMs <= rel0 + 512.0 / 48.0 + 1.0);
    CHECK (tailMs >= rel0 - 512.0 / 48.0 - 1.0);
    CHECK (r.block() == 0.0f);
    r.proc->collectPreview();

    // Take (double click): the snapshot's values, one undo step that brings the other sound back.
    r.snap.doubleClick (centre (1));
    CHECK (r.get ("envReleaseMs") == rel0);
    CHECK (r.get ("dirtAmount") == 0.0);
    CHECK (r.history.undoCount() == 1);
    CHECK (History::sameSnapshot (*r.snap.snapshotOf (1), r.proc->captureSnapshot()));
    REQUIRE (r.history.undo());
    CHECK (r.get ("envReleaseMs") == rel0 + 150.0);
    CHECK (r.get ("dirtAmount") == 40.0);
    // Taking the same sound twice records no step.
    r.snap.take (1);
    r.snap.take (1);
    CHECK (r.history.undoCount() == 1);

    // Clear: the x of the cell.
    r.snap.press (SnapBlock::clearRect (1).getCentre());
    CHECK_FALSE (r.snap.has (1));
    CHECK_FALSE (r.snap.hold (1));
    CHECK_FALSE (r.snap.take (1));
    CHECK_FALSE (r.snap.clear (1));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_hold_and_take_in_one_double_click")
{
    // The mouse of a double click: down (hold), up (let go), down (hold), double click (take), up.
    Rig r;
    r.snap.save (0);
    r.sound (30.0, r.get ("envReleaseMs") + 80.0);
    r.render();
    const auto p = centre (0);
    r.snap.press (p);
    r.snap.release();
    r.snap.press (p);
    r.snap.doubleClick (p);
    CHECK (r.snap.held() == SnapBlock::none);   // the take lets the held cell go
    r.snap.release();
    CHECK (r.history.undoCount() == 1);
    CHECK (History::sameSnapshot (*r.snap.snapshotOf (0), r.proc->captureSnapshot()));
    REQUIRE (r.shown.size() == 4);
    CHECK (r.shown.back() == nullptr);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_waiting_cell_gets_its_view_when_the_root_is_rendered")
{
    Rig r;
    // The sound changed, its root is not rendered yet: the cell waits ('…') and cannot be heard.
    r.set ("dirtAmount", 20.0);
    r.proc->pollParams();
    CHECK (r.view->generation != r.proc->takeStore().generation());
    r.snap.save (2);
    CHECK (r.snap.has (2));
    CHECK (r.snap.waiting (2));
    CHECK_FALSE (r.snap.hold (2));
    // An old view does not fill it; the root of its generation does.
    r.snap.setView (r.view);
    CHECK (r.snap.waiting (2));
    REQUIRE (r.proc->takeStore().renderNow (0));
    r.view = r.proc->waveView();
    r.snap.setView (r.view);
    CHECK_FALSE (r.snap.waiting (2));
    CHECK (r.snap.viewOf (2) == r.view);
    CHECK (r.snap.hold (2));
    r.snap.letGo();

    // A sound that never rendered (another change came first) is lost: the cell is empty again.
    r.set ("dirtAmount", 50.0);
    r.proc->pollParams();
    r.snap.save (3);
    REQUIRE (r.snap.waiting (3));
    r.set ("dirtAmount", 70.0);
    r.render();
    CHECK_FALSE (r.snap.has (3));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_before_follows_the_opened_panel")
{
    Rig r;
    CHECK_FALSE (r.snap.has (SnapBlock::before));
    CHECK (r.snap.beforeName().isEmpty());

    r.snap.onPanelOpened ("WAVE");
    REQUIRE (r.snap.has (SnapBlock::before));
    CHECK (r.snap.beforeName() == "before wave");
    CHECK (r.snap.sameAsNow());
    CHECK (r.snap.viewOf (SnapBlock::before) == r.view);

    // Editing in the panel: before stays, it is no longer the current sound.
    const double rel0 = r.get ("envReleaseMs");
    r.sound (60.0, rel0 + 100.0);
    r.render();
    CHECK_FALSE (r.snap.sameAsNow());
    CHECK (r.snap.hold (SnapBlock::before));
    CHECK (r.shown.back() == r.snap.viewOf (SnapBlock::before));
    r.snap.letGo();

    // Opening another panel takes the current sound again.
    const auto old = r.snap.viewOf (SnapBlock::before);
    r.snap.onPanelOpened ("dirt");
    CHECK (r.snap.beforeName() == "before dirt");
    CHECK (r.snap.viewOf (SnapBlock::before) == r.view);
    CHECK (r.snap.viewOf (SnapBlock::before) != old);
    CHECK (r.snap.sameAsNow());

    // Taking before is one step; back to the same sound: 'same as now'.
    r.sound (0.0, rel0);
    r.render();
    CHECK_FALSE (r.snap.sameAsNow());
    const auto steps = r.history.undoCount();
    CHECK (r.snap.take (SnapBlock::before));
    CHECK (r.history.undoCount() == steps + 1);
    CHECK (r.get ("envReleaseMs") == rel0 + 100.0);
    CHECK (r.get ("dirtAmount") == 60.0);
    CHECK (r.snap.sameAsNow());
    // A change from outside (undo) and refresh: 'same as now' again checked.
    REQUIRE (r.history.undo());
    r.snap.refresh();
    CHECK_FALSE (r.snap.sameAsNow());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_memory_of_five_snapshots_is_under_20_mb")
{
    Rig r;
    // Five different long sounds (the views differ, nothing is shared): four slots and before. No dirt: the stems are built
    // at once (a dirty sound over 1.5 s keeps them for later, PLAN C6), the larger view.
    for (int i = 0; i < 5; ++i)
    {
        r.set ("envSustainMs", 2900.0 - 100.0 * i);
        r.render();
        if (i < SnapBlock::kSlots)
            REQUIRE (r.snap.save (i));
        else
            r.snap.onPanelOpened ("wave");
    }
    for (int i = 0; i <= SnapBlock::before; ++i)
        REQUIRE (r.snap.viewOf (i) != nullptr);
    const auto bytes = r.snap.memoryBytes();
    std::printf ("ui_snap memory: 5 snapshots %.2f MB (%.0f ms of played sound each at most)\n",
                 static_cast<double> (bytes) / (1024.0 * 1024.0), r.view->playedEndMs);
    CHECK (bytes > 0);
    CHECK (bytes < std::size_t (20) << 20);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_snap_look_png")
{
    Rig r;
    r.snap.save (0);
    r.sound (35.0, r.get ("envReleaseMs") + 300.0);
    r.render();
    r.snap.save (2);
    r.snap.onPanelOpened ("wave");
    r.snap.hold (0);
    const auto file = bd::test::ui_support::renderToPng (r.snap, SnapBlock::kW, SnapBlock::kH, 2.0f, "ui_snap_block");
    CHECK (file.existsAsFile());
    r.snap.letGo();
}
