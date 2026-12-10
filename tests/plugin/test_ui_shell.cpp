#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PlayInfo.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/HelpPanel.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PresetPanel.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/Logo.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/TopBar.h"
#include "plugin/ui/WindowChrome.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::plugin::ui::Editor;

static_assert (std::is_trivially_copyable_v<bd::plugin::PlayInfo>);

namespace
{
    std::unique_ptr<Editor, CloseEditor> openEditor (bd::plugin::Processor& p)
    {
        auto ed = openEditorAs<Editor> (p);
        REQUIRE (ed != nullptr);
        return ed;
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_editor_opens_and_closes")
{
    auto p = makeProcessor();
    {
        auto ed = openEditor (*p);
        CHECK (p->getActiveEditor() == ed.get());
        CHECK (ed->getWidth() == Editor::kDefaultW);
        CHECK (ed->getHeight() == Editor::kDefaultH);
        CHECK (ed->isResizable());
        CHECK (ed->frame().getWidth() == 1280);
        CHECK (ed->frame().getHeight() == 896);   // step 4: mockup v10 toph (was 800)
        CHECK (ed->scale() == 1120.0f / 1280.0f);
        CHECK (! p->uiSize().isSet());   // the default size is not a user choice
    }
    CHECK (p->getActiveEditor() == nullptr);

    // Again, twice: nothing left behind by the first editor.
    for (int i = 0; i < 2; ++i)
    {
        auto ed = openEditor (*p);
        CHECK (p->getActiveEditor() == ed.get());
    }
    CHECK (p->getActiveEditor() == nullptr);
}

// Step 4: the frame is 1280x896, so the lock is 10:7 and the limits 960x672 .. 2560x1792 (was 16:10, 960x600 ..
// 2560x1600; the case "ui_shell_constrainer_keeps_16_10_and_limits" is rewritten to the new aspect).
TEST_CASE_METHOD (PluginTestFixture, "ui_shell_constrainer_keeps_10_7_and_limits")
{
    CHECK (Editor::kMinW == 960);
    CHECK (Editor::kMinH == 672);
    CHECK (Editor::kDefaultW == 1120);
    CHECK (Editor::kDefaultH == 784);
    CHECK (Editor::kMaxW == 2560);
    CHECK (Editor::kMaxH == 1792);
    for (const auto& wh : { std::pair { Editor::kMinW, Editor::kMinH }, std::pair { Editor::kDefaultW, Editor::kDefaultH },
                            std::pair { Editor::kMaxW, Editor::kMaxH } })
        CHECK (wh.first * 7 == wh.second * 10);

    auto p = makeProcessor();
    auto ed = openEditor (*p);

    const int asks[12][2] = { { 100, 100 }, { 960, 672 }, { 960, 600 }, { 1000, 1000 }, { 1920, 600 }, { 1280, 896 },
                              { 1280, 800 }, { 1700, 1100 }, { 2560, 1792 }, { 4000, 3000 }, { 3000, 500 }, { 1111, 777 } };
    for (const auto& a : asks)
    {
        INFO ("ask " << a[0] << "x" << a[1]);
        const auto r = ed->constrained (a[0], a[1]);
        CHECK (r.getWidth() >= Editor::kMinW);
        CHECK (r.getWidth() <= Editor::kMaxW);
        CHECK (r.getHeight() >= Editor::kMinH);
        CHECK (r.getHeight() <= Editor::kMaxH);
        CHECK (std::abs (r.getWidth() * 7 - r.getHeight() * 10) <= 10);   // 10:7 within 1 px of rounding

        ed->setSize (r.getWidth(), r.getHeight());
        const float expect = std::min (static_cast<float> (r.getWidth()) / 1280.0f,
                                       static_cast<float> (r.getHeight()) / 896.0f);
        CHECK (ed->scale() == expect);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_size_reaches_processor")
{
    auto p = makeProcessor();
    {
        auto ed = openEditor (*p);
        ed->setSize (1600, 1120);   // 10:7 (was 1600x1000 at 16:10)
        CHECK (p->uiSize().w == 1600);
        CHECK (p->uiSize().h == 1120);
    }
    // The next editor opens at the saved size.
    auto ed = openEditor (*p);
    CHECK (ed->getWidth() == 1600);
    CHECK (ed->getHeight() == 1120);

    // A saved size off the limits/aspect is constrained when the editor opens.
    ed.reset();
    p->setUiSize (5000, 1000);
    ed = openEditor (*p);
    CHECK (ed->getWidth() <= Editor::kMaxW);
    CHECK (ed->getHeight() <= Editor::kMaxH);
    CHECK (std::abs (ed->getWidth() * 7 - ed->getHeight() * 10) <= 10);

    // A size saved by step 3 (16:10) opens at 10:7 inside the limits.
    ed.reset();
    p->setUiSize (1600, 1000);
    ed = openEditor (*p);
    CHECK (ed->getWidth() >= Editor::kMinW);
    CHECK (ed->getHeight() <= Editor::kMaxH);
    CHECK (std::abs (ed->getWidth() * 7 - ed->getHeight() * 10) <= 10);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_mono_is_jetbrains_mono")
{
    namespace ui = bd::plugin::ui;
    const auto f = ui::mono (13.0f);
    CHECK (f.getTypefaceName().containsIgnoreCase ("JetBrains Mono"));
    CHECK (f.getTypefacePtr() == ui::monoTypeface (400));

    const auto regular = ui::monoTypeface (400);
    const auto bold = ui::monoTypeface (700);
    REQUIRE (regular != nullptr);
    REQUIRE (bold != nullptr);
    CHECK (bold->getName().containsIgnoreCase ("JetBrains Mono"));
    CHECK (ui::monoTypeface (700) == bold);   // cached

    // The variable 'wght' axis (JUCE 9): each weight is its own clone configured with that weight.
    const juce::FontFeatureTag wght { "wght" };
    const auto& axes = regular->getSupportedVariables();
    const bool hasAxis = std::find (axes.begin(), axes.end(), wght) != axes.end();
    std::printf ("ui_shell font: wght axis %s\n", hasAxis ? "supported" : "not supported");
    if (hasAxis)
    {
        CHECK (bold != regular);
        bool found = false;
        for (const auto& v : bold->getConfiguredVariables())
            if (v.tag == wght)
            {
                found = true;
                CHECK (v.value == 700.0f);
            }
        CHECK (found);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_theme_values")
{
    namespace ui = bd::plugin::ui;
    CHECK (ui::colourOf (ui::Hue::wave) == juce::Colour (0xffff0000));
    CHECK (ui::colourOf (ui::Setting::clip) == juce::Colour (0xffffe600));
    CHECK (ui::colourOf (ui::Setting::layer) == juce::Colour (0xff7a6cff));
    CHECK (ui::colourOf (ui::Hue::pitch) == juce::Colour (0xff00e1ff));
    // mixWhite like S:620: round (v + (255 - v) * k).
    CHECK (ui::mixWhite (juce::Colour (0xff7dff00), 0.4f) == juce::Colour (0xffb1ff66));
    // Step 4, mockup v10 toph (VISUAL.md:1495-1528; was 1280x800 with the stage 20,144 1240x644).
    CHECK (ui::frame::w == 1280);
    CHECK (ui::frame::h == 896);
    CHECK (ui::frame::aspect == 1280.0f / 896.0f);
    CHECK (ui::frame::stage() == juce::Rectangle<int> (20, 44, 1240, 394));
    CHECK (ui::frame::logoLine() == juce::Rectangle<int> (20, 0, 1240, 38));
    CHECK (ui::frame::leftBlock() == juce::Rectangle<int> (20, 452, 420, 432));
    CHECK (ui::frame::iconGrid() == juce::Rectangle<int> (26, 461, 408, 210));
    CHECK (ui::frame::iconRow() == ui::frame::iconGrid());
    CHECK (ui::frame::snapBlock() == juce::Rectangle<int> (21, 679, 418, 204));
    CHECK (ui::frame::slot() == juce::Rectangle<int> (454, 452, 420, 432));
    CHECK (ui::frame::mix() == juce::Rectangle<int> (888, 452, 372, 432));
    CHECK (ui::frame::buttonRow() == juce::Rectangle<int> (1000, 0, 260, 38));
    CHECK (ui::frame::button (0) == juce::Rectangle<int> (1000, 0, 52, 38));
    CHECK (ui::frame::button (4) == juce::Rectangle<int> (1208, 0, 52, 38));
    // gaps of 14 between the three blocks, the band ends 12 px above the frame bottom, 14 px under the stage
    CHECK (ui::frame::slot().getX() - ui::frame::leftBlock().getRight() == 14);
    CHECK (ui::frame::mix().getX() - ui::frame::slot().getRight() == 14);
    CHECK (ui::frame::mix().getRight() == ui::frame::stage().getRight());
    CHECK (ui::frame::slot().getBottom() == 884);
    CHECK (ui::frame::slot().getY() - ui::frame::stage().getBottom() == 14);
    CHECK (ui::frame::leftBlock().contains (ui::frame::snapBlock()));

    const bd::plugin::PlayInfo info;
    CHECK (info.hits == 0u);
    CHECK (! info.held);
    CHECK (info.semi == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_snapshots_empty_editor")
{
    auto p = makeProcessor();
    auto ed = openEditor (*p);

    const auto a = renderToPng (*ed, 1120, 784, 1.0f, "ui_shell_empty_1120x784@1");
    REQUIRE (a.existsAsFile());
    const auto b = renderToPng (*ed, 1280, 896, 2.0f, "ui_shell_empty_1280x896@2");
    REQUIRE (b.existsAsFile());

    const auto img = juce::ImageFileFormat::loadFrom (b);
    CHECK (img.getWidth() == 2560);
    CHECK (img.getHeight() == 1792);
    // Black background, the stage placeholder line drawn at its logical place (x = 20 -> 40 physical).
    CHECK (img.getPixelAt (5, 5).getBrightness() < 0.01f);
    CHECK (img.getPixelAt (41, 800).getBrightness() > 0.02f);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_open_time")
{
    auto p = makeProcessor();
    double best = 1.0e9;
    for (int i = 0; i < 5; ++i)
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        auto ed = openEditor (*p);
        const auto img = renderImage (*ed, Editor::kDefaultW, Editor::kDefaultH, 2.0f);
        const double t1 = juce::Time::getMillisecondCounterHiRes();
        CHECK (img.isValid());
        best = std::min (best, t1 - t0);
    }
    std::printf ("ui_shell editor open (construct + first paint 1120x784 @2): best of 5 = %.2f ms\n", best);
    CHECK (best < 1000.0);
}

// PLAN C9: the slot shows one panel always and nothing in the frame moves when any of the eight panels (seven settings
// and help) opens in it: the icon grid, the buttons, the logo line, the stage layers keep their rects; the panel sits
// at the slot top, centred in its 420 px (part4.html:168-170).
TEST_CASE_METHOD (PluginTestFixture, "ui_shell_rects_stay_when_every_panel_opens_in_the_slot")
{
    namespace ui = bd::plugin::ui;
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto& host = ed->panelHost();

    // WAVE at the start
    REQUIRE (host.slotPanel() == ed->panelFor (ui::Setting::wave));
    CHECK (host.slot() == ui::frame::slot());

    std::vector<std::pair<juce::Component*, juce::Rectangle<int>>> parts;
    for (int i = 0; i < ed->frame().getNumChildComponents(); ++i)
    {
        auto* c = ed->frame().getChildComponent (i);
        if (c != &host)
            parts.push_back ({ c, c->getBounds() });
    }
    REQUIRE (parts.size() >= 10);   // logo, name line, icon grid, buttons, four stage layers, MIX, snapshots (W9-A)
    const auto hostRect = host.getBounds();

    auto checkStill = [&] (const char* what) {
        INFO (what);
        for (const auto& [c, r] : parts)
            CHECK (c->getBounds() == r);
        CHECK (host.getBounds() == hostRect);
        CHECK (ed->topBar().getBounds() == ui::frame::iconGrid());
        CHECK (ed->topBar().buttons().getBounds() == ui::frame::buttonRow());
        for (int i = 0; i < 8; ++i)
            CHECK (ed->iconBounds (static_cast<ui::Setting> (i)).getPosition() == ui::frame::iconCell (i).getPosition() + juce::Point<int> (0, ui::TopBar::iconTop));
        CHECK (ed->helpBounds() == ui::frame::button (4));
        CHECK (ed->mixStrip().getBounds() == ui::frame::mix());
        CHECK (ed->snapBlock().getBounds() == ui::frame::snapBlock());
    };
    auto checkSlot = [&] (ui::Panel& panel, const char* what) {
        INFO (what << " " << panel.getWidth() << "x" << panel.getHeight());
        CHECK (host.slotPanel() == &panel);
        CHECK (panel.isVisible());
        CHECK (! panel.framed());
        CHECK (panel.getY() == ui::frame::slot().getY());
        CHECK (panel.getX() == ui::frame::slot().getX() + static_cast<int> (std::floor ((420.0 - panel.getWidth()) * 0.5 + 0.5)));
        CHECK (std::abs (panel.getBounds().getCentreX() - ui::frame::slot().getCentreX()) <= 1);
        std::printf ("ui_shell slot: %s outer %d x %d\n", what, panel.getWidth(), panel.getHeight());
    };

    checkStill ("start");
    checkSlot (*ed->panelFor (ui::Setting::wave), "wave");
    for (auto s : { ui::Setting::wave, ui::Setting::glide, ui::Setting::dirt, ui::Setting::filter, ui::Setting::wide,
                    ui::Setting::clip, ui::Setting::layer })
    {
        REQUIRE (ed->testHooks().openPanel (s));
        auto& panel = *ed->panelFor (s);
        checkSlot (panel, panel.getName().toRawUTF8());
        checkStill (panel.getName().toRawUTF8());
        int shown = 0;
        for (int i = 0; i < host.getNumChildComponents(); ++i)
            shown += host.getChildComponent (i)->isVisible() ? 1 : 0;
        CHECK (shown == 1);   // one panel at a time
    }
    ed->testHooks().openHelp();
    checkSlot (ed->helpPanel(), "help");
    checkStill ("help");
    CHECK (! ed->testHooks().openPanel (ui::Setting::play));   // PLAY has no panel: the slot keeps help
    CHECK (host.slotPanel() == &ed->helpPanel());
}

// W9-A (PLAN 1, C9, C11): MIX at 888,452 372x432 and the snapshots at 21,679 418x204, both in the Frame, visible, the sizes of
// the components themselves; they share nothing with the stage, the slot, the icon grid or each other.
TEST_CASE_METHOD (PluginTestFixture, "ui_shell_mix_and_snapshot_rects")
{
    namespace ui = bd::plugin::ui;
    auto p = makeProcessor();
    auto ed = openEditor (*p);
    auto& mix = ed->mixStrip();
    auto& snaps = ed->snapBlock();

    CHECK (mix.getBounds() == juce::Rectangle<int> (888, 452, 372, 432));
    CHECK (mix.getBounds() == ui::frame::mix());
    CHECK (mix.getWidth() == ui::MixStrip::kW);
    CHECK (mix.getHeight() == ui::MixStrip::kH);
    CHECK (snaps.getBounds() == juce::Rectangle<int> (21, 679, 418, 204));
    CHECK (snaps.getBounds() == ui::frame::snapBlock());
    CHECK (snaps.getWidth() == ui::SnapBlock::kW);
    CHECK (snaps.getHeight() == ui::SnapBlock::kH);
    CHECK (mix.getParentComponent() == &ed->frame());
    CHECK (snaps.getParentComponent() == &ed->frame());
    CHECK (mix.isVisible());
    CHECK (snaps.isVisible());

    for (const auto& r : { ui::frame::stage(), ui::frame::slot(), ui::frame::iconGrid() })
    {
        CHECK_FALSE (mix.getBounds().intersects (r));
        CHECK_FALSE (snaps.getBounds().intersects (r));
    }
    CHECK_FALSE (mix.getBounds().intersects (snaps.getBounds()));
    CHECK (ui::frame::leftBlock().contains (snaps.getBounds()));
    CHECK (mix.getBottom() == ui::frame::bandY + ui::frame::bandH);
    CHECK (snaps.getBottom() == ui::frame::bandY + ui::frame::bandH - 1);

    // The open panel host lies over them (it spans the frame) but lets their presses through.
    const auto mixAt = ui::frame::mix().getCentre();
    const auto snapAt = ui::frame::snapBlock().getCentre();
    CHECK (ed->frame().getComponentAt (mixAt) == &mix);
    CHECK (ed->frame().getComponentAt (snapAt) == &snaps);
}

// W10-A (PLAN v3.1 C13): only the Standalone has the window chrome (dots, gear, window handle) in the logo line; the logo and the
// preset name start after it (WindowChrome::logoX). The plugin in a DAW has none of it and keeps the page place of the logo.
namespace
{
    // A processor the way the Standalone wrapper makes it (wrapperType_Standalone), back to the plain type at the end.
    std::unique_ptr<bd::plugin::Processor> makeStandaloneProcessor()
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        auto p = makeProcessor();
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        return p;
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_plugin_logo_line_has_no_window_chrome")
{
    namespace ui = bd::plugin::ui;
    auto p = makeProcessor();
    CHECK (p->wrapperType != juce::AudioProcessor::wrapperType_Standalone);
    auto ed = openEditor (*p);
    CHECK_FALSE (ed->isStandalone());
    CHECK (ed->windowChrome() == nullptr);
    CHECK (ui::WindowChrome::findIn (*ed) == nullptr);
    // the logo and the name sit at the page places
    CHECK (ed->logo().getBounds() == Editor::logoBounds());
    CHECK (ed->logo().getBounds() == Editor::logoBounds (false));
    CHECK (ed->logo().getBounds().getX() == ui::frame::padX - ui::Logo::kPadX);
    CHECK (ed->nameLine().getBounds() == Editor::nameLineBounds());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_shell_standalone_logo_is_moved_right_and_the_chrome_has_the_gear")
{
    namespace ui = bd::plugin::ui;
    auto p = makeStandaloneProcessor();
    REQUIRE (p->wrapperType == juce::AudioProcessor::wrapperType_Standalone);
    auto ed = openEditor (*p);
    CHECK (ed->isStandalone());
    auto* chrome = ed->windowChrome();
    REQUIRE (chrome != nullptr);
    CHECK (ui::WindowChrome::findIn (*ed) == chrome);
    CHECK (chrome->getParentComponent() == &ed->frame());
    CHECK (chrome->isVisible());
    CHECK (chrome->getBounds() == ui::WindowChrome::bounds());

    // the logo box starts at logoX, after the dots and the gear; the preset name follows the logo as before (20 px gap)
    CHECK (ed->logo().getBounds() == Editor::logoBounds (true));
    CHECK (ed->logo().getBounds().getX() == ui::WindowChrome::logoX - ui::Logo::kPadX);
    CHECK (ed->logo().getBounds().getX() > Editor::logoBounds (false).getX());
    CHECK (ed->nameLine().getBounds() == Editor::nameLineBounds (true));
    CHECK (ed->nameLine().getX() - Editor::nameLineBounds (false).getX() == ui::WindowChrome::logoX - ui::frame::padX);
    CHECK (ed->logo().getRight() - ui::Logo::kPadX <= ed->nameLine().getX());

    // the gear (and the dots) lie left of the logo box and do not overlap it
    const auto gear = ui::WindowChrome::partBounds (ui::WindowChrome::Part::settings);
    CHECK_FALSE (gear.isEmpty());
    CHECK (gear.getRight() <= ui::WindowChrome::logoX);
    CHECK (chrome->partAt (gear.getCentre()) == ui::WindowChrome::Part::settings);

    // behind the logo, the name and the buttons of the line: they take their clicks, the chrome the empty places
    auto& frame = ed->frame();
    const auto index = [&] (juce::Component& c) { return frame.getIndexOfChildComponent (&c); };
    CHECK (index (*chrome) < index (ed->logo()));
    CHECK (index (*chrome) < index (ed->nameLine()));
    CHECK (index (*chrome) < index (ed->topBar().buttons()));
    CHECK (frame.getComponentAt (gear.getCentre()) == chrome);
    CHECK (frame.getComponentAt (ed->logo().getBounds().getCentre()) == &ed->logo());
    CHECK (frame.getComponentAt (juce::Point<int> (ui::WindowChrome::logoX + ui::Logo::kW + 5, 3)) == chrome);   // empty place: the handle
}
