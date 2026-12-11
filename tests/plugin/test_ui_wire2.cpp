// B5-A: the editor wiring of the stage (WaveLayer, StageView, FxLayer, StageEditor), the play state, file drops, the
// space key and the idle rule (PLAN 6: 0 frames). Logic without pixels; PNGs for human review go to build/ui-snapshots.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "support/wav_build.h"
#include "core/preset.h"
#include "plugin/PluginProcessor.h"
#include "plugin/SpecParams.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/FxLayer.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/PresetPanel.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/WaveLayer.h"

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::plugin::ui::CurveEdit;
using bd::plugin::ui::Editor;
using bd::plugin::ui::MixStrip;

namespace
{
    struct Fixture : PluginTestFixture
    {
        bd::test::ui_harness::PresetDir dir { "zz_ui_wire2_" };
    };

    std::unique_ptr<Editor, CloseEditor> openEditor (bd::plugin::Processor& p)
    {
        return openEditorChecked<Editor> (p);
    }

    float runBlock (bd::plugin::Processor& p)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();
        juce::MidiBuffer midi;
        p.processBlock (buffer, midi);
        return std::max (buffer.getMagnitude (0, 0, 512), buffer.getMagnitude (1, 0, 512));
    }

    // The runner has no message loop: on the Mac the main run loop is run by hand (callAsync posts there).
    constexpr bool kCanPump = JUCE_MAC != 0;
    void pump ([[maybe_unused]] int ms)
    {
#if JUCE_MAC
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, static_cast<double> (ms) / 1000.0, false);
#endif
    }

    template <typename Cond>
    bool waitFor (Cond cond, bool pumpLoop = false)
    {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        while (! cond())
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            if (pumpLoop)
                pump (2);
            else
                std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        return true;
    }

    // The worker renders after a parameter or curve change: poll until a new view is out, then tell the editor.
    // An older render may still be on its way: the view counts as settled when it did not change for 300 ms.
    void settleView (bd::plugin::Processor& p)
    {
        const auto old = p.waveView();
        p.pollParams();
        waitFor ([&] { return p.waveView() != nullptr && p.waveView() != old; });
        auto last = p.waveView();
        auto since = std::chrono::steady_clock::now();
        waitFor ([&] {
            p.pollParams();
            if (p.waveView() != last)
            {
                last = p.waveView();
                since = std::chrono::steady_clock::now();
            }
            return std::chrono::steady_clock::now() - since > std::chrono::milliseconds (300);
        });
        p.pollUiForTest();
    }

    juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, juce::Point<float> down, bool dragged,
                            juce::ModifierKeys mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier))
    {
        return bd::test::ui_harness::mouseEvent (c, pos, down, dragged, mods);
    }

    using bd::test::wavBytes;

    // A file in the test's folder with the given bytes.
    juce::File writeFile (const bd::test::ui_harness::PresetDir& d, const juce::String& name, const std::string& bytes)
    {
        d.root.createDirectory();
        auto f = d.root.getChildFile (name);
        f.replaceWithData (bytes.data(), bytes.size());
        return f;
    }

    std::string shotName (const char* state, float s)
    {
        return std::string ("ui_wire2_") + state + "-1280x896@" + std::to_string (static_cast<int> (s));
    }
}

TEST_CASE_METHOD (Fixture, "ui_wire2_idle_is_zero_frames")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    auto& anim = ed->animator();
    anim.setManualClock (true);
    p->pollUiForTest();

    // The stage is wired: the wave, the curves, the geometry.
    CHECK (ed->stageView().geom().W > 300.0);
    CHECK (ed->stageView().getBounds() == bd::plugin::ui::frame::stage());
    CHECK (ed->waveLayer().getBounds() == bd::plugin::ui::frame::stage());
    CHECK (ed->stageEditor().model().shownAmp().size() == p->curves().amp.size());

    // 3 s of simulated time, no notes, no edits (the processor's 30 ms timer included): no frame at all.
    for (int i = 0; i < 180; ++i)
    {
        if (i % 2 == 0)
            p->pollUiForTest();
        anim.tickForTest (1000.0 / 60.0);
    }
    CHECK (anim.framesForTest() == 0);
    CHECK_FALSE (anim.running());
    CHECK_FALSE (anim.hasAttachmentForTest());
    CHECK_FALSE (ed->fxLayer().wantsFrames());
    CHECK_FALSE (ed->stageView().playWantedForTest());
    CHECK (ed->stageEditor().message().empty());   // the StageEditor timer runs only for a message
}

TEST_CASE_METHOD (Fixture, "ui_wire2_preview_note_runs_the_animator_and_it_stops")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    setPlain (*p, "dirtAmount", 70.0);   // dust while it plays
    settleView (*p);
    auto ed = openEditor (*p);
    auto& anim = ed->animator();
    anim.setManualClock (true);
    p->pollUiForTest();
    REQUIRE_FALSE (anim.running());

    // A held note (the default style is "note"): the playhead runs to the hold point and waits there.
    p->previewNote (true);
    runBlock (*p);
    REQUIRE (p->playInfo().held);
    p->pollUiForTest();
    CHECK (anim.running());
    for (int i = 0; i < 30; ++i)
        anim.tickForTest (1000.0 / 60.0);
    CHECK (ed->stageView().headForTest().has_value());
    CHECK (anim.running());   // the editor watches for the key up

    // The key up is not reported by the processor: the frames see it and the head goes on.
    p->previewNote (false);
    runBlock (*p);
    REQUIRE_FALSE (p->playInfo().held);
    anim.tickForTest (1000.0 / 60.0);
    CHECK (ed->stageView().playWantedForTest());

    const int framesAtUp = anim.framesForTest();
    double t = 0;
    while (anim.running() && t < 10000.0)
    {
        anim.tickForTest (1000.0 / 60.0);
        t += 1000.0 / 60.0;
    }
    CHECK_FALSE (anim.running());    // after the sound end and the dust: no frames
    CHECK (anim.framesForTest() > framesAtUp);
    CHECK (t < 1200.0 + 1400.0 + 1000.0);   // length + the longest dust life + margin
    CHECK_FALSE (ed->stageView().headForTest().has_value());
    CHECK (ed->fxLayer().dustCount() == 0);
    CHECK (ed->fxLayer().spawnedForTest() > 0);
    const int frames = anim.framesForTest();
    for (int i = 0; i < 60; ++i)
        anim.tickForTest (1000.0 / 60.0);
    CHECK (anim.framesForTest() == frames);
}

TEST_CASE_METHOD (Fixture, "ui_wire2_space_plays_while_held")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    const auto hits0 = p->playInfo().hits;
    CHECK (ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
    CHECK (ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));   // a key repeat: no second note
    runBlock (*p);
    CHECK (p->playInfo().held);
    CHECK (p->playInfo().hits == hits0 + 1);
    // The space key is not down on this machine now: the key state change ends the note.
    ed->keyStateChanged (false);
    runBlock (*p);
    CHECK_FALSE (p->playInfo().held);
    CHECK (p->playInfo().hits == hits0 + 1);
}

TEST_CASE_METHOD (Fixture, "ui_wire2_stage_edit_reaches_the_processor_as_one_undo_step")
{
    auto p = makeProcessor();
    putStep4Default (*p);   // amp[2] must be a middle dot (the old drum); in the step 5 default it is the hold, a parameter
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    auto& se = ed->stageEditor();
    const auto before = p->curves();
    REQUIRE (before.amp.size() >= 3);
    const auto steps0 = ed->history().undoCount();
    const auto v0 = p->curvesVersion();

    // Drag amp dot 2 up by 60 px, in small steps like a hand. Since W3-A the fresh curves are the v4 form of the factory (PLAN
    // v3.1 C4): amp[1] is the attack at 0.5 ms and gain 1 (on top of the zero dot, nothing to drag up), amp[2] the dot at 200 ms.
    const auto& g = ed->stageView().geom();
    const juce::Point<float> at (static_cast<float> (g.xOf (before.amp[2].t)), static_cast<float> (ed->stageView().envY (before.amp[2].v)));
    se.mouseMove (mouse (se, at, at, false, {}));
    se.mouseDown (mouse (se, at, at, false));
    for (int i = 1; i <= 6; ++i)
    {
        se.mouseDrag (mouse (se, at + juce::Point<float> (0.0f, -10.0f * static_cast<float> (i)), at, true));
        if (i == 3)
        {
            CHECK (ed->waveLayer().live());   // core stroke only while the hand moves
        }
    }
    se.mouseUp (mouse (se, at + juce::Point<float> (0.0f, -60.0f), at, true));
    CHECK_FALSE (ed->waveLayer().live());

    const auto after = p->curves();
    CHECK (after.amp[2].v > before.amp[2].v);
    CHECK (p->curvesVersion() != v0);
    CHECK (ed->history().undoCount() == steps0 + 1);

    // The listener hands the new curves to the stage (only because the version moved).
    p->pollUiForTest();
    CHECK (ed->stageEditor().model().shownAmp()[2].v == after.amp[2].v);

    REQUIRE (ed->history().undo());
    p->pollUiForTest();
    CHECK (p->curves().amp[2].v == before.amp[2].v);
    CHECK (ed->stageEditor().model().shownAmp()[2].v == before.amp[2].v);
}

TEST_CASE_METHOD (Fixture, "ui_wire2_drop_wav_loads_the_sample")
{
    if (! kCanPump)
        SKIP ("no run loop to pump on this platform");
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    REQUIRE (p->layerSample() == nullptr);
    const auto f = writeFile (dir, "zz_ui_wire2_kick.wav", wavBytes());
    const auto steps0 = ed->history().undoCount();

    ed->fileDragEnter ({ f.getFullPathName() }, 10, 10);
    CHECK (ed->dropOverlayShown());
    ed->filesDropped ({ f.getFullPathName() }, 10, 10);
    CHECK_FALSE (ed->dropOverlayShown());
    CHECK (ed->panelHost().current() == &ed->layerPanel());   // its lines show the name or the error

    REQUIRE (waitFor ([&] { return p->layerSample() != nullptr; }, true));
    // W8-B: the LAYERS panel loads with Enables::mixSample (LayerSample.cpp:236): the MIX track "sample" goes on, the legacy hitSource stays.
    CHECK (getPlain (*p, "mixSampleOn") == 1.0);   // off -> on
    CHECK (getPlain (*p, "hitSource") == 0.0);
    CHECK (ed->history().undoCount() == steps0 + 1);
}

TEST_CASE_METHOD (Fixture, "ui_wire2_drop_json_imports_and_loads_one_preset")
{
    if (! kCanPump)
        SKIP ("no run loop to pump on this platform");
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto preset = bd::factoryPresets()[1];   // Knock
    preset.name = "Dropped Knock";
    const auto f = writeFile (dir, "zz_ui_wire2_preset.json", bd::presetToJson (preset));

    ed->filesDropped ({ f.getFullPathName() }, 10, 10);
    REQUIRE (waitFor ([&] { return ed->presets().currentName() == "Dropped Knock"; }, true));
    CHECK_FALSE (ed->presets().currentIsFactory());
    // a preset without the env mark is moved to v4 on load (fitEnv, PLAN v3.1 C4, W3-A)
    CHECK (p->curves().amp == bd::plugin::fromSpec4 (preset.spec).curves.amp);
}

TEST_CASE_METHOD (Fixture, "ui_wire2_drop_other_file_is_refused")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    const auto f = writeFile (dir, "zz_ui_wire2_notes.txt", "hello");
    const auto v0 = p->curvesVersion();
    const auto steps0 = ed->history().undoCount();
    const auto serial0 = ed->presets().messageSerial();

    CHECK (ed->isInterestedInFileDrag ({ f.getFullPathName() }));
    ed->filesDropped ({ f.getFullPathName() }, 10, 10);
    CHECK (ed->presets().messageSerial() == serial0 + 1);
    CHECK (ed->presets().message() == Editor::refusedDropText());
    CHECK (p->curvesVersion() == v0);
    CHECK (ed->history().undoCount() == steps0);
    // step 4: nothing new opens (no popup; the slot keeps WAVE of the start; was "no panel open")
    CHECK (ed->panelHost().popup() == nullptr);
    CHECK (ed->panelHost().slotPanel() == ed->panelFor (bd::plugin::ui::Setting::wave));
}

TEST_CASE_METHOD (Fixture, "ui_wire2_hooks_play_at_and_drop_overlay")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    REQUIRE (ed->testHooks().loadFactory ("Knock"));
    settleView (*p);

    // playAt: the shake of a dirty kick (Knock: ember 0.18) right after the hit, the same every run.
    ed->testHooks().playAt (20.0);
    const double now = ed->animator().nowMs();
    const float px = ed->fxLayer().shakePx (now);
    CHECK (px > bd::plugin::ui::kShakeFloorPx);
    CHECK (ed->stageView().headForTest().has_value());

    auto p2 = makeProcessor();
    REQUIRE (waitFor ([&] { return p2->waveView() != nullptr; }));
    auto ed2 = openEditor (*p2);
    p2->pollUiForTest();
    REQUIRE (ed2->testHooks().loadFactory ("Knock"));
    settleView (*p2);
    ed2->testHooks().playAt (20.0);
    CHECK (ed2->fxLayer().shakePx (ed2->animator().nowMs()) == Catch::Approx (px).epsilon (1e-4));

    CHECK (ed->testHooks().hoverDot (CurveEdit::Env::amp, 1));
    CHECK_FALSE (ed->testHooks().hoverDot (CurveEdit::Env::pitch, 99));

    ed->testHooks().dropOverlay (true);
    CHECK (ed->dropOverlayShown());
    ed->testHooks().dropOverlay (false);
    CHECK_FALSE (ed->dropOverlayShown());
}

TEST_CASE_METHOD (Fixture, "ui_wire2_snapshots")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();

    for (const float s : { 1.0f, 2.0f })
    {
        // S / R on the default sound, the pointer over the held amp dot
        ed->testHooks().hoverDot (CurveEdit::Env::amp, 2);
        CHECK (renderToPng (*ed, 1280, 896, s, shotName ("sr-default", s)).existsAsFile());

        ed->testHooks().dropOverlay (true);
        CHECK (renderToPng (*ed, 1280, 896, s, shotName ("drop-overlay", s)).existsAsFile());
        ed->testHooks().dropOverlay (false);
    }

    // dust: a dirty kick 160 ms after the hit
    REQUIRE (ed->testHooks().loadFactory ("Blown Cone"));
    settleView (*p);
    ed->testHooks().playAt (160.0);
    CHECK (ed->fxLayer().dustCount() > 0);
    for (const float s : { 1.0f, 2.0f })
        CHECK (renderToPng (*ed, 1280, 896, s, shotName ("dust", s)).existsAsFile());

    // shake: a dirty kick 15 ms after the hit (the shake runs all the time the sound lasts)
    REQUIRE (ed->testHooks().loadFactory ("Knock"));
    settleView (*p);
    ed->testHooks().playAt (15.0);
    CHECK (ed->fxLayer().shakePx (ed->animator().nowMs()) > bd::plugin::ui::kShakeFloorPx);
    for (const float s : { 1.0f, 2.0f })
        CHECK (renderToPng (*ed, 1280, 896, s, shotName ("shake", s)).existsAsFile());
}

// W9-A (PLAN C6, rules W2-B): a move of R plays the private root take again at the new release (bd::withRelease on the
// editor's view worker): no render (the store's generation and the processor's root view stay), the picture of the stage,
// MIX and the snapshots gets the new release and its end; the playhead ends there.
TEST_CASE_METHOD (Fixture, "ui_wire2_release_move_replays_the_picture_without_a_render")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    const auto root = p->waveView();
    const auto v0 = ed->currentView();
    REQUIRE (v0 != nullptr);
    CHECK (ed->stageWaveView() == v0);
    const auto gen0 = p->takeStore().generation();
    const auto jobs0 = ed->viewJobsForTest();
    const double r0 = getPlain (*p, "envReleaseMs");
    CHECK (v0->playedOpts.relMs == Catch::Approx (r0).margin (0.05));

    // The hand moves R by 600 ms in steps (the StageEditor writes envReleaseMs through its binding as the hand moves).
    for (int i = 1; i <= 6; ++i)
        setPlain (*p, "envReleaseMs", r0 + 100.0 * i);
    REQUIRE (ed->settleViewsForTest());
    const auto v1 = ed->currentView();
    REQUIRE (v1 != nullptr);
    CHECK (v1 != v0);
    CHECK (v1->playedOpts.relMs == Catch::Approx (r0 + 600.0).margin (0.05));
    CHECK (v1->playedEndMs > v0->playedEndMs + 500.0);
    CHECK (v1->generation == v0->generation);
    CHECK (ed->viewJobsForTest() > jobs0);
    CHECK (ed->stageWaveView() == v1);
    // P1: the readout in the logo line follows the length as played ("A1 · N ms", mockup v10)
    CHECK (ed->frame().readout() == juce::String::fromUTF8 ("A1 \xc2\xb7 ") + juce::String (juce::roundToInt (v1->playedEndMs)) + " ms");

    // No render: the processor keeps its root view and its store generation after a poll.
    p->pollParams();
    p->pollUiForTest();
    CHECK (p->takeStore().generation() == gen0);
    CHECK (p->waveView() == root);
    CHECK (ed->currentView() == v1);

    // The playhead of MIX and the stage ends at the end of the new picture.
    ed->testHooks().playAt (v0->playedEndMs + 100.0);
    CHECK (ed->fxLayer().playheadAt (ed->animator().nowMs()) > v0->playedEndMs);

    // Back: the same release again is the root view itself, no job.
    const auto jobs1 = ed->viewJobsForTest();
    setPlain (*p, "envReleaseMs", r0);
    REQUIRE (ed->settleViewsForTest());
    CHECK (ed->currentView() == root);
    CHECK (ed->viewJobsForTest() == jobs1);
}

// Review step4 (should-1): a long dirty sound has its stems built on the worker; a move of the release curve alone (the root
// stays the old one) plays the take again from the view WITH the stems: the picture keeps them, no flat lines come back.
TEST_CASE_METHOD (Fixture, "ui_wire2_release_curve_move_keeps_the_stems_of_a_long_dirty_sound")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    setPlain (*p, "envSustainMs", 2400.0);
    setPlain (*p, "dirtAmount", 60.0);
    settleView (*p);
    p->pollUiForTest();
    REQUIRE (p->waveView() != nullptr);
    REQUIRE (p->waveView()->stemsPending);   // the root of a long dirty sound has no stems yet
    REQUIRE (ed->settleViewsForTest());
    const auto v0 = ed->currentView();
    REQUIRE (v0 != nullptr);
    REQUIRE_FALSE (v0->stemsPending);

    // Only c of the release moves: the processor renders nothing new, the editor plays the take again.
    const auto cur = p->curves();
    p->setCurves (cur.pitch, cur.amp, cur.ampHold, cur.release.c + 0.2);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    const auto v1 = ed->currentView();
    REQUIRE (v1 != nullptr);
    CHECK (v1 != v0);
    CHECK_FALSE (v1->stemsPending);
}

// Owner 2026-12-11: a drag of one lane in MIX made all its waves flash. Each step renders a long dirty sound again, its
// stems come from the worker a moment later; until then MIX and the LAYERS tabs keep the last stems, never flat lines.
TEST_CASE_METHOD (Fixture, "ui_wire2_mix_level_change_keeps_the_last_stems_until_the_new_ones")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    setPlain (*p, "envSustainMs", 2400.0);
    setPlain (*p, "dirtAmount", 60.0);
    settleView (*p);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    const auto v0 = ed->currentView();
    REQUIRE (v0 != nullptr);
    REQUIRE_FALSE (v0->stemsPending);
    CHECK (ed->stemsViewForTest() == v0);
    const auto body0 = ed->mixStrip().columnForTest (MixStrip::body, 100);
    REQUIRE (body0.hi > 0.0f);

    // one step of a drag in MIX: the sub lane a little louder, a new root without stems yet
    setPlain (*p, "mixSubDb", getPlain (*p, "mixSubDb") + 1.0);
    settleView (*p);
    p->pollUiForTest();
    REQUIRE (p->waveView() != v0);
    REQUIRE (p->waveView()->stemsPending);
    CHECK (ed->currentView()->stemsPending);       // the stage and the rest have the new take at once
    CHECK (ed->stemsViewForTest() == v0);          // MIX keeps the last stems
    CHECK_FALSE (ed->mixStrip().stemsPending());
    CHECK (ed->mixStrip().columnForTest (MixStrip::body, 100).hi == body0.hi);

    // the stems come: MIX takes them
    REQUIRE (ed->settleViewsForTest());
    CHECK_FALSE (ed->currentView()->stemsPending);
    CHECK (ed->stemsViewForTest() == ed->currentView());
    CHECK (ed->stemsViewForTest() != v0);
}

// W9-A (PLAN C11): a held snapshot shows its own WaveView on the stage (the current sound stays the current view of MIX and
// the rest); let go: the stage shows the current sound again. A take is one history step.
TEST_CASE_METHOD (Fixture, "ui_wire2_held_snapshot_shows_its_view_on_the_stage")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    auto& sb = ed->snapBlock();
    REQUIRE (sb.save (0));
    REQUIRE_FALSE (sb.waiting (0));
    const auto snapView = sb.viewOf (0);
    REQUIRE (snapView != nullptr);
    CHECK (snapView == ed->currentView());   // the snapshot keeps the view the stage shows

    // Another sound: R longer (a new current view, no render).
    setPlain (*p, "envReleaseMs", getPlain (*p, "envReleaseMs") + 700.0);
    REQUIRE (ed->settleViewsForTest());
    const auto now = ed->currentView();
    REQUIRE (now != snapView);
    CHECK (ed->stageWaveView() == now);

    REQUIRE (sb.hold (0));
    CHECK (ed->stageWaveView() == snapView);
    CHECK (ed->currentView() == now);
    sb.letGo();
    CHECK (ed->stageWaveView() == now);

    // Take it: one step; the release comes back, so does the picture.
    const auto steps0 = ed->history().undoCount();
    REQUIRE (sb.take (0));
    CHECK (ed->history().undoCount() == steps0 + 1);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    CHECK (ed->currentView()->playedOpts.relMs == Catch::Approx (snapView->playedOpts.relMs).margin (0.05));
    CHECK (ed->stageWaveView() == ed->currentView());
}

// Step 5 W4-B (drawn = heard): the extra points of the release reach the view worker. The white wave (played) ends where the
// green line ends (StageView picEnd) and bends along the points; a change of the points alone is a new job (sameRelease false),
// the same points are not (the view is the one already shown).
TEST_CASE_METHOD (Fixture, "ui_wire2_release_points_play_the_white_wave_like_the_green_line")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    const auto root = p->waveView();
    const auto v0 = ed->currentView();
    REQUIRE (v0 != nullptr);
    CHECK (v0->playedOpts.relPts.empty());
    const auto gen0 = p->takeStore().generation();

    // One point set through the processor, the rest of the curves as they are.
    const auto cur = p->curves();
    const std::vector<bd::RelPt> pts { { 0.4, 0.15, 0.0 } };
    const auto jobs0 = ed->viewJobsForTest();
    p->setCurves (cur.pitch, cur.amp, cur.ampHold, cur.release.c, pts);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    const auto v1 = ed->currentView();
    REQUIRE (v1 != nullptr);
    CHECK (v1 != v0);
    CHECK (v1->playedOpts.relPts == pts);
    CHECK (ed->viewJobsForTest() > jobs0);
    CHECK (ed->stageWaveView() == v1);
    CHECK (p->takeStore().generation() == gen0);   // no render, the processor keeps its root
    CHECK (p->waveView() == root);

    // The white wave ends where the green line does; its samples differ from the no-point wave inside the release.
    const double picEnd = ed->stageView().picEndMs();
    REQUIRE (picEnd > 0.0);
    CHECK (std::abs (v1->playedEndMs - picEnd) < 5.0);
    CHECK (std::abs (v1->playedEndMs - v0->playedEndMs) < 5.0);
    const auto from = static_cast<std::size_t> (v1->thMs * 48.0) + 48u;
    const auto to = std::min (v0->played.size(), v1->played.size());
    REQUIRE (to > from);
    double diff = 0.0;
    for (std::size_t i = from; i < to; ++i)
        diff = std::max (diff, static_cast<double> (std::abs (v1->played[i] - v0->played[i])));
    CHECK (diff > 1e-3);

    // The same points again: no job, the same view. Other points: a new job.
    const auto jobs1 = ed->viewJobsForTest();
    p->setCurves (cur.pitch, cur.amp, cur.ampHold, cur.release.c, pts);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    CHECK (ed->viewJobsForTest() == jobs1);
    CHECK (ed->currentView() == v1);
    p->setCurves (cur.pitch, cur.amp, cur.ampHold, cur.release.c, { { 0.6, 0.3, 0.0 } });
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    CHECK (ed->viewJobsForTest() > jobs1);
    CHECK (ed->currentView() != v1);

    // The points removed: back to the root view (the plain release), no job.
    const auto jobs2 = ed->viewJobsForTest();
    p->setCurves (cur.pitch, cur.amp, cur.ampHold, cur.release.c);
    p->pollUiForTest();
    REQUIRE (ed->settleViewsForTest());
    CHECK (ed->currentView() == root);
    CHECK (ed->viewJobsForTest() == jobs2);
}
