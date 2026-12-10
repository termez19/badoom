// B4-A: the editor wiring of the top half (logo line, icon row, panels, presets, help, history, snap, play button).
// Logic without pixels; PNGs of the editor for human review go to build/ui-snapshots (never compared).
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/HelpPanel.h"
#include "plugin/ui/Logo.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/PresetPanel.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/TopBar.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::plugin::ui::Editor;
using bd::plugin::ui::Flat;
using bd::plugin::ui::IconLook;
using bd::plugin::ui::Setting;

namespace
{
    // A fresh preset folder per test (nothing of the user's folder is read or written).
    struct PresetDir
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("zz_ui_wire1_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        PresetDir() { Editor::setPresetDirectoryForTest (root.getChildFile ("presets")); }
        ~PresetDir()
        {
            Editor::setPresetDirectoryForTest ({});
            root.deleteRecursively();
        }
    };

    struct Fixture : PluginTestFixture
    {
        PresetDir dir;
    };

    std::unique_ptr<Editor, CloseEditor> openEditor (bd::plugin::Processor& p)
    {
        auto ed = openEditorAs<Editor> (p);
        REQUIRE (ed != nullptr);
        return ed;
    }

    juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, int clicks = 1, bool dragged = false)
    {
        const auto t = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &c, &c, t, pos, t, clicks, dragged);
    }

    void tapAt (juce::Component& c, juce::Point<float> p)
    {
        c.mouseDown (mouse (c, p));
        c.mouseUp (mouse (c, p));
    }

    void tap (juce::Component& c)
    {
        tapAt (c, c.getLocalBounds().getCentre().toFloat());
    }

    void press (juce::Component& c, bool down)
    {
        const auto p = c.getLocalBounds().getCentre().toFloat();
        if (down)
            c.mouseDown (mouse (c, p));
        else
            c.mouseUp (mouse (c, p));
    }

    float runBlock (bd::plugin::Processor& p)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();
        juce::MidiBuffer midi;
        p.processBlock (buffer, midi);
        return std::max (buffer.getMagnitude (0, 0, 512), buffer.getMagnitude (1, 0, 512));
    }

    template <typename Cond>
    bool waitFor (Cond cond)
    {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        while (! cond())
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        return true;
    }

    bool undoEnabled (Editor& ed) { return ed.topBar().flat (Flat::undo).isEnabledButton(); }
    bool redoEnabled (Editor& ed) { return ed.topBar().flat (Flat::redo).isEnabledButton(); }

    const char* nameOf (Setting s)
    {
        switch (s)
        {
            case Setting::play: return "play";
            case Setting::wave: return "wave";
            case Setting::glide: return "glide";
            case Setting::dirt: return "dirt";
            case Setting::filter: return "filter";
            case Setting::wide: return "wide";
            case Setting::clip: return "clip";
            case Setting::layer: return "layer";
        }
        return "?";
    }
}

TEST_CASE_METHOD (Fixture, "ui_wire1_editor_opens_with_default_instance")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    CHECK (ed->getWidth() == Editor::kDefaultW);
    CHECK (ed->topBar().isVisible());
    // Step 4 (C9): the icon grid in the console, the buttons in the logo line, WAVE in the slot from the start (was: the
    // icon row under the logo line, no panel open).
    CHECK (ed->topBar().getBounds() == bd::plugin::ui::frame::iconGrid());
    CHECK (ed->topBar().buttons().getBounds() == bd::plugin::ui::frame::buttonRow());
    CHECK (ed->topBar().buttons().isVisible());
    CHECK (ed->logo().getBounds() == Editor::logoBounds());
    CHECK (ed->nameLine().getBounds() == Editor::nameLineBounds());
    CHECK_FALSE (ed->logo().getBounds().intersects (bd::plugin::ui::frame::buttonRow()));
    CHECK_FALSE (ed->nameLine().getBounds().intersects (bd::plugin::ui::frame::buttonRow()));
    CHECK (ed->panelHost().isOpen());
    CHECK (ed->panelHost().slotPanel() == ed->panelFor (Setting::wave));
    CHECK (ed->panelHost().popup() == nullptr);
    CHECK (ed->topBar().icon (Setting::wave).isOpen());
    CHECK (ed->presets().currentName() == "Start 808");
    CHECK_FALSE (ed->presets().edited());
    CHECK_FALSE (undoEnabled (*ed));
    CHECK_FALSE (redoEnabled (*ed));

    // The glyph inputs follow the parameters (defaults: note style, legato glide, dirt torn at 0).
    const auto& in = ed->glyphInput();
    CHECK (in.playStyle == 1);
    CHECK (in.glideMode == 1);
    CHECK (in.dirt.character == 2);
    CHECK (in.dirt.amount == 0.0);
    setPlain (*p, "dirtAmount", 40.0);
    setPlain (*p, "filterSlope", 1.0);
    setPlain (*p, "filterAmount", 0.3);
    setPlain (*p, "filterAmount", 0.0);
    CHECK (std::abs (in.dirt.amount - 0.4) < 1e-6);
    CHECK (in.filter.slope == 24);
    CHECK (in.filter.amount == 0.0);
    CHECK (std::abs (in.filter.lastAmount - 0.3) < 1e-6);
    CHECK (ed->presets().edited());   // a host change of a parameter marks the preset edited
}

// Step 4 (C9): a tap shows the panel in the fixed slot; nothing closes it (a second tap, Esc, a press outside); help
// takes the slot too; the preset list stays a popup over it (closed by its name, Esc, a press outside). Rewritten from
// "the panel sits under its icon, the same icon again closes it, Esc closes it".
TEST_CASE_METHOD (Fixture, "ui_wire1_icon_tap_opens_its_panel_play_toggles")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto& bar = ed->topBar();
    auto& host = ed->panelHost();
    const auto slot = bd::plugin::ui::frame::slot();

    for (int i = 1; i < 8; ++i)
    {
        const auto s = static_cast<Setting> (i);
        INFO (nameOf (s));
        auto* panel = ed->panelFor (s);
        REQUIRE (panel != nullptr);
        tap (bar.icon (s));
        CHECK (host.current() == panel);
        CHECK (host.slotPanel() == panel);
        CHECK (bar.icon (s).isOpen());
        CHECK (bar.icon (s).look().state == IconLook::open);
        // the panel sits at the top of the slot, centred in it
        CHECK (panel->getY() == slot.getY());
        CHECK (std::abs (panel->getBounds().getCentreX() - slot.getCentreX()) <= 1);
        for (int j = 1; j < 8; ++j)
            if (j != i)
                CHECK_FALSE (bar.icon (static_cast<Setting> (j)).isOpen());
    }
    // the same icon again keeps its panel
    tap (bar.icon (Setting::layer));
    CHECK (host.slotPanel() == ed->panelFor (Setting::layer));
    CHECK (bar.icon (Setting::layer).isOpen());
    // a press outside keeps it
    CHECK_FALSE (host.handlePress ({ 5, 5 }));
    CHECK_FALSE (host.handlePress (bd::plugin::ui::frame::stage().getCentre()));
    CHECK (host.slotPanel() == ed->panelFor (Setting::layer));

    // PLAY: no panel, a click toggles note / trigger as one history step; the slot keeps its panel
    CHECK (ed->panelFor (Setting::play) == nullptr);
    CHECK_FALSE (ed->testHooks().openPanel (Setting::play));
    CHECK (getPlain (*p, "playStyle") == 1.0);
    tap (bar.icon (Setting::play));
    CHECK (host.slotPanel() == ed->panelFor (Setting::layer));
    CHECK (getPlain (*p, "playStyle") == 0.0);
    CHECK (ed->glyphInput().playStyle == 0);
    CHECK (ed->history().undoCount() == 1);
    tap (bar.icon (Setting::play));
    CHECK (getPlain (*p, "playStyle") == 1.0);

    // help takes the slot; a second tap keeps it
    tap (bar.flat (Flat::help));
    CHECK (host.slotPanel() == &ed->helpPanel());
    CHECK (bar.flat (Flat::help).look().state == IconLook::open);
    CHECK_FALSE (bar.icon (Setting::layer).isOpen());
    CHECK (ed->helpPanel().getY() == slot.getY());
    tap (bar.flat (Flat::help));
    CHECK (host.slotPanel() == &ed->helpPanel());
    CHECK (bar.flat (Flat::help).look().state == IconLook::open);

    // the preset list: a popup over the slot, the slot keeps help
    ed->testHooks().openPresets();
    CHECK (host.current() == &ed->presetPanel());
    CHECK (host.popup() == &ed->presetPanel());
    CHECK (host.slotPanel() == &ed->helpPanel());
    CHECK (ed->presetPanel().framed());
    CHECK (ed->nameLine().isOpen());
    CHECK (ed->presets().panelOpen());
    // the panel is centred under the name part
    const auto anchor = ed->presetAnchor();
    CHECK (std::abs (ed->presetPanel().getBounds().getCentreX() - anchor.getCentreX()) <= 1);
    CHECK (ed->presetPanel().getY() == anchor.getBottom() + bd::plugin::ui::PanelHost::kGap);
    tapAt (ed->nameLine(), ed->nameLine().nameRect().getCentre().toFloat());   // the name toggles its panel
    CHECK (host.popup() == nullptr);
    CHECK_FALSE (ed->nameLine().isOpen());
    CHECK (host.current() == &ed->helpPanel());

    // Esc: the slot panel stays (the editor does not take the key); with the preset list open Esc closes the list
    ed->testHooks().openPanel (Setting::dirt);
    CHECK_FALSE (ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (host.slotPanel() == ed->panelFor (Setting::dirt));
    CHECK (bar.icon (Setting::dirt).isOpen());
    ed->testHooks().openPresets();
    CHECK (ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (host.popup() == nullptr);
    CHECK_FALSE (ed->nameLine().isOpen());
    CHECK (host.slotPanel() == ed->panelFor (Setting::dirt));
    CHECK (bar.icon (Setting::dirt).isOpen());
    // a tap on an icon closes the list (as a press outside it would) and shows its panel
    ed->testHooks().openPresets();
    tap (bar.icon (Setting::wide));
    CHECK (host.popup() == nullptr);
    CHECK (host.slotPanel() == ed->panelFor (Setting::wide));
}

TEST_CASE_METHOD (Fixture, "ui_wire1_preset_load_is_one_undo_step")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    const double dirt0 = getPlain (*p, "dirtAmount");
    const double len0 = getPlain (*p, "length");

    ed->testHooks().openPresets();
    REQUIRE (ed->testHooks().loadFactory ("Blown Cone"));
    CHECK (ed->presets().currentName() == "Blown Cone");
    CHECK_FALSE (ed->presets().edited());
    const double dirt1 = getPlain (*p, "dirtAmount");
    CHECK ((dirt1 != dirt0 || getPlain (*p, "length") != len0));
    CHECK (ed->history().undoCount() == 1);
    CHECK (undoEnabled (*ed));
    CHECK_FALSE (redoEnabled (*ed));
    CHECK (ed->glyphInput().dirt.amount == std::clamp (dirt1 / 100.0, 0.0, 1.0));

    // one undo brings back the whole default sound
    tap (ed->topBar().flat (Flat::undo));
    CHECK (getPlain (*p, "dirtAmount") == dirt0);
    CHECK (getPlain (*p, "length") == len0);
    CHECK (ed->history().undoCount() == 0);
    CHECK_FALSE (undoEnabled (*ed));
    CHECK (redoEnabled (*ed));

    tap (ed->topBar().flat (Flat::redo));
    CHECK (getPlain (*p, "dirtAmount") == dirt1);
    CHECK (undoEnabled (*ed));
    CHECK_FALSE (redoEnabled (*ed));

    CHECK_FALSE (ed->testHooks().loadFactory ("No Such Preset"));
    CHECK (ed->history().undoCount() == 1);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_name_drag_switches_presets_in_one_undo_step")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto& line = ed->nameLine();
    const auto start = line.nameRect().getCentre().toFloat();
    const auto before = ed->presets().currentName();

    line.mouseDown (mouse (line, start));
    line.mouseDrag (mouse (line, start + juce::Point<float> (0.0f, -10.0f), 1, true));   // past the tap threshold
    line.mouseDrag (mouse (line, start + juce::Point<float> (0.0f, -75.0f), 1, true));   // about three presets up
    CHECK (ed->history().gestureOpen());                                                  // the drag holds one step open
    CHECK (ed->presets().currentName() != before);                                        // and the presets really switch
    line.mouseUp (mouse (line, start + juce::Point<float> (0.0f, -75.0f), 1, true));

    CHECK_FALSE (ed->history().gestureOpen());
    CHECK (ed->presets().currentName() != before);
    CHECK (ed->history().undoCount() == 1);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_closing_the_editor_frees_the_image_caches")
{
    auto p = makeProcessor();
    const auto start = bd::plugin::ui::cacheBytes();
    {
        auto ed = openEditor (*p);
        const auto img = bd::test::ui_support::renderImage (*ed, 1280, 896, 2.0f);   // warms the glyph and glow caches
        REQUIRE (img.isValid());
        CHECK (bd::plugin::ui::cacheBytes() > start);
    }
    CHECK (bd::plugin::ui::cacheBytes() == start);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_undo_redo_buttons_and_keys")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto& hooks = ed->testHooks();
    CHECK_FALSE (undoEnabled (*ed));

    // An icon drag is one history step; while it is held undo is refused.
    hooks.dragIcon (Setting::dirt, -60.0f);
    CHECK (ed->history().gestureOpen());
    const double held = getPlain (*p, "dirtAmount");
    CHECK (held > 0.0);
    CHECK (ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)));   // taken, but refused
    CHECK (getPlain (*p, "dirtAmount") == held);   // nothing undone during the drag
    hooks.releaseIcon();
    CHECK_FALSE (ed->history().gestureOpen());
    CHECK (ed->history().undoCount() == 1);
    CHECK (undoEnabled (*ed));

    // Cmd+Z, Shift+Cmd+Z, Cmd+Y
    CHECK (ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)));
    CHECK (getPlain (*p, "dirtAmount") == 0.0);
    CHECK_FALSE (undoEnabled (*ed));
    CHECK (redoEnabled (*ed));
    CHECK (ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
    CHECK (getPlain (*p, "dirtAmount") == held);
    CHECK (ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)));
    CHECK (ed->keyPressed (juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)));
    CHECK (getPlain (*p, "dirtAmount") == held);
    CHECK_FALSE (redoEnabled (*ed));

    // A disabled button does nothing.
    tap (ed->topBar().flat (Flat::redo));
    CHECK (getPlain (*p, "dirtAmount") == held);

    // Esc during an icon drag puts the start value back, no step.
    hooks.dragIcon (Setting::wide, -50.0f);
    CHECK (getPlain (*p, "wideAmount") > 0.0);
    CHECK (ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    hooks.releaseIcon();
    CHECK (getPlain (*p, "wideAmount") == 0.0);
    CHECK (ed->history().undoCount() == 1);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_snap_survives_save_and_load")
{
    auto p = makeProcessor();
    std::string bytes;
    {
        auto ed = openEditor (*p);
        auto& snap = ed->topBar().flat (Flat::snap);
        CHECK_FALSE (p->uiState().snap);
        CHECK (snap.look().state != IconLook::on);
        tap (snap);
        CHECK (p->uiState().snap);
        CHECK (snap.look().state == IconLook::on);
        CHECK (ed->history().undoCount() == 0);   // the switch is not a sound edit
        bytes = stateBytes (*p);
    }
    auto q = makeProcessor();
    CHECK_FALSE (q->uiState().snap);
    loadBytes (*q, bytes);
    CHECK (q->uiState().snap);
    auto ed2 = openEditor (*q);
    CHECK (ed2->topBar().flat (Flat::snap).look().state == IconLook::on);
    tap (ed2->topBar().flat (Flat::snap));
    CHECK_FALSE (q->uiState().snap);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_play_button_previews_the_note")
{
    auto p = makeProcessor();
    REQUIRE (p->takeStore().hasCurrent (0));
    auto ed = openEditor (*p);
    auto& play = ed->topBar().flat (Flat::play);
    const auto hits0 = p->playInfo().hits;

    press (play, true);
    CHECK (runBlock (*p) > 0.01f);
    auto info = p->playInfo();
    CHECK (info.hits == hits0 + 1);
    CHECK (info.held);
    press (play, false);
    runBlock (*p);
    CHECK_FALSE (p->playInfo().held);
    CHECK (p->playInfo().hits == hits0 + 1);

    // a held button is let go when the editor closes
    press (play, true);
    runBlock (*p);
    CHECK (p->playInfo().held);
    ed.reset();
    runBlock (*p);
    CHECK_FALSE (p->playInfo().held);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_listener_removed_when_editor_closes")
{
    auto p = makeProcessor();
    REQUIRE (p->takeStore().hasCurrent (0));
    auto ed = openEditor (*p);

    const auto n0 = Editor::uiListenerCallsForTest();
    p->previewNote (true);
    runBlock (*p);
    p->previewNote (false);
    runBlock (*p);
    p->pollUiForTest();
    const auto n1 = Editor::uiListenerCallsForTest();
    CHECK (n1 > n0);

    // the logo and the panels follow the processor's view
    REQUIRE (waitFor ([&] { p->pollUiForTest(); return p->waveView() != nullptr; }));
    p->pollUiForTest();

    ed.reset();
    const auto n2 = Editor::uiListenerCallsForTest();
    p->previewNote (true);
    runBlock (*p);
    p->previewNote (false);
    runBlock (*p);
    setPlain (*p, "dirtAmount", 30.0);
    p->pollParams();
    p->pollUiForTest();
    CHECK (Editor::uiListenerCallsForTest() == n2);
}

TEST_CASE_METHOD (Fixture, "ui_wire1_layer_panel_follows_undo")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    ed->testHooks().openPanel (Setting::layer);
    setPlain (*p, "hitSource", 1.0);   // the host switches the hit on: the open panel follows
    CHECK (ed->glyphInput().layer.hitSource == 1);
    REQUIRE (ed->testHooks().loadFactory ("Knock"));
    REQUIRE (ed->history().undo());
    p->pollUiForTest();
    CHECK (getPlain (*p, "hitSource") == 1.0);
    CHECK (ed->glyphInput().layer.hitSource == 1);
    CHECK (ed->panelHost().current() == &ed->layerPanel());
}

TEST_CASE_METHOD (Fixture, "ui_wire1_snapshots")
{
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();

    // step 4: the 10:7 frame (was 960x600 .. 2560x1600 at 16:10)
    const struct { int w, h; float s; } sizes[] = { { 960, 672, 1.0f }, { 1120, 784, 1.0f }, { 1280, 896, 1.0f },
                                                    { 1280, 896, 2.0f }, { 2560, 1792, 1.0f } };
    const auto name = [] (const char* state, int w, int h, float s) {
        return std::string ("ui_wire1_") + state + "-" + std::to_string (w) + "x" + std::to_string (h) + "@"
               + std::to_string (static_cast<int> (s));
    };
    for (const auto& z : sizes)
        CHECK (renderToPng (*ed, z.w, z.h, z.s, name ("default", z.w, z.h, z.s)).existsAsFile());

    for (int i = 1; i < 8; ++i)
    {
        const auto s = static_cast<Setting> (i);
        REQUIRE (ed->testHooks().openPanel (s));
        CHECK (renderToPng (*ed, 1280, 896, 1.0f, name (nameOf (s), 1280, 896, 1.0f)).existsAsFile());
    }
    ed->testHooks().openPresets();
    CHECK (renderToPng (*ed, 1280, 896, 1.0f, name ("presets", 1280, 896, 1.0f)).existsAsFile());
    ed->testHooks().openHelp();
    CHECK (renderToPng (*ed, 1280, 896, 1.0f, name ("help", 1280, 896, 1.0f)).existsAsFile());
    ed->panelHost().close();   // the slot keeps help (nothing to close but a popup)

    // a loaded preset and an icon drag with its readout
    REQUIRE (ed->testHooks().loadFactory ("Blown Cone"));
    ed->testHooks().dragIcon (Setting::dirt, -30.0f);
    CHECK (renderToPng (*ed, 1280, 896, 1.0f, name ("dirt-drag", 1280, 896, 1.0f)).existsAsFile());
    ed->testHooks().releaseIcon();
}

// W9-A (PLAN C9): a tap on the wave of a MIX lane shows the panel of its source in the slot: body and sub -> WAVE, tick,
// sample and noise -> LAYERS on that tab. Each new panel is a 'before' of the snapshots (C11, part5h-below.html:223);
// the same panel again takes nothing new. A tap on the glyph is the mute, not a panel.
TEST_CASE_METHOD (Fixture, "ui_wire1_mix_lane_tap_opens_its_panel_and_tab")
{
    using bd::plugin::ui::MixStrip;
    using bd::plugin::ui::PanelLayer;
    auto p = makeProcessor();
    REQUIRE (waitFor ([&] { return p->waveView() != nullptr; }));
    auto ed = openEditor (*p);
    p->pollUiForTest();
    auto& mix = ed->mixStrip();
    auto& host = ed->panelHost();
    auto& layers = ed->layerPanel();
    auto& snaps = ed->snapBlock();
    CHECK (mix.getBounds() == bd::plugin::ui::frame::mix());
    CHECK (snaps.beforeName() == "before wave");   // WAVE at the start is a 'before' too (the mockup v10 shot)
    CHECK (snaps.has (bd::plugin::ui::SnapBlock::before));

    // The sample lane opens its tab only with a file (else the tap asks for one: a chooser, not run here).
    mix.setSampleLoaded (true);
    const auto tapLane = [&mix] (int lane) {
        const auto at = MixStrip::waveRect (lane).getCentre().toFloat();
        mix.press (at);
        mix.release (at);
    };

    tapLane (MixStrip::tick);
    CHECK (host.slotPanel() == &layers);
    CHECK (layers.tab() == PanelLayer::tick);
    CHECK (ed->topBar().icon (Setting::layer).isOpen());
    CHECK (snaps.beforeName() == "before layers");

    tapLane (MixStrip::noise);
    CHECK (host.slotPanel() == &layers);
    CHECK (layers.tab() == PanelLayer::noise);
    tapLane (MixStrip::sample);
    CHECK (host.slotPanel() == &layers);
    CHECK (layers.tab() == PanelLayer::sample);

    REQUIRE (ed->testHooks().openPanel (Setting::dirt));
    CHECK (snaps.beforeName() == "before dirt");
    tapLane (MixStrip::body);
    CHECK (host.slotPanel() == ed->panelFor (Setting::wave));
    CHECK (ed->topBar().icon (Setting::wave).isOpen());
    CHECK (snaps.beforeName() == "before wave");
    tapLane (MixStrip::tick);
    tapLane (MixStrip::sub);
    CHECK (host.slotPanel() == ed->panelFor (Setting::wave));
    CHECK (layers.tab() == PanelLayer::tick);   // body / sub leave the tab of LAYERS as it was

    // The glyph is the mute: no panel changes, one history step.
    const auto steps0 = ed->history().undoCount();
    const double on0 = getPlain (*p, "mixNoiseOn");
    const auto g = MixStrip::glyphRect (MixStrip::noise).getCentre().toFloat();
    mix.press (g);
    mix.release (g);
    CHECK (host.slotPanel() == ed->panelFor (Setting::wave));
    CHECK (getPlain (*p, "mixNoiseOn") != on0);
    CHECK (ed->history().undoCount() == steps0 + 1);
}
