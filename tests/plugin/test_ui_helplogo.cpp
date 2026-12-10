// B3-I: HelpPanel (the page's help lines for the plugin) and Logo (the live mini wave). Logic without pixels where it can be
// (lines, sizes, cache counts, bytes); a few pixel checks; PNGs for a human to look at (never compared, PLAN C9).
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/wave_view.h"
#include "plugin/ui/DragOut.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/HelpPanel.h"
#include "plugin/ui/Logo.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PresetPanel.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::plugin::ui::DragOut;
using bd::plugin::ui::Editor;
using bd::plugin::ui::HelpPanel;
using bd::plugin::ui::Logo;
using bd::plugin::ui::Panel;

namespace
{
    // A WaveView with only the levels, from a decaying sine (what the logo reads).
    std::shared_ptr<const bd::WaveView> synthView (std::uint64_t generation, double hz = 60.0, double ms = 400.0, float gain = 0.8f)
    {
        auto v = std::make_shared<bd::WaveView>();
        v->generation = generation;
        v->lenMs = ms;
        const int n = static_cast<int> (ms * 48.0);
        std::vector<float> s (static_cast<std::size_t> (n));
        for (int i = 0; i < n; ++i)
            s[static_cast<std::size_t> (i)] = gain * static_cast<float> (std::sin (6.283185307 * hz * i / 48000.0) * std::exp (-3.0 * i / n));
        constexpr int steps[3] = { 8, 64, 512 };
        for (int k = 0; k < 3; ++k)
        {
            auto& l = v->levels[static_cast<std::size_t> (k)];
            l.step = steps[k];
            for (int i = 0; i < n; i += l.step)
            {
                float mn = 1e9f, mx = -1e9f;
                for (int j = i; j < std::min (n, i + l.step); ++j)
                {
                    mn = std::min (mn, s[static_cast<std::size_t> (j)]);
                    mx = std::max (mx, s[static_cast<std::size_t> (j)]);
                }
                l.mn.push_back (mn);
                l.mx.push_back (mx);
            }
        }
        return v;
    }

    // The sound of the root note as the worker builds it (as in test_ui_wave).
    std::shared_ptr<const bd::WaveView> realView (const char* preset, std::uint64_t generation)
    {
        const bd::Preset* p = nullptr;
        for (const auto& f : bd::factoryPresets())
            if (f.name == preset)
                p = &f;
        if (p == nullptr)
        {
            FAIL ("no factory preset " << preset);
            return nullptr;
        }
        bd::PreMaster pm = bd::buildPreMaster (p->spec, 0);
        if (p->spec.dirt.amount <= 0)
        {
            pm.loopIsH = true;
            std::vector<float>().swap (pm.loopMain);
        }
        const auto take = bd::finishTake (pm, p->spec.master);
        const auto made = bd::makeWaveView (*take, pm, p->spec);
        auto copy = std::make_shared<bd::WaveView> (*made);
        copy->generation = generation;
        return copy;
    }

    juce::Image target (int w, int h, float scale)
    {
        return juce::Image (juce::Image::ARGB, juce::roundToInt (static_cast<float> (w) * scale), juce::roundToInt (static_cast<float> (h) * scale),
                            true, juce::NativeImageType());
    }

    void paintInto (Logo& l, juce::Image& img, float scale)
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        l.paintAt (g, scale);
    }

    int litPixels (const juce::Image& img)
    {
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        int n = 0;
        for (int y = 0; y < bd.height; ++y)
            for (int x = 0; x < bd.width; ++x)
                if (bd.getPixelColour (x, y).getAlpha() > 8)
                    ++n;
        return n;
    }

    struct OnBlack : juce::Component
    {
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    };
}

// ---- help panel ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_help_has_the_plugin_lines_and_no_keyboard_notes")
{
    const auto has = [&] (const char* key, const char* text)
    {
        for (const auto& l : HelpPanel::lines())
            if (l.key.containsIgnoreCase (key) && l.text.containsIgnoreCase (text))
                return true;
        return false;
    };
    // the new lines
    CHECK (has ("mix lane", "click glyph = mute"));
    CHECK (has ("logo", "your DAW (.wav)"));
    CHECK (has ("right-click a point", "remove it"));
    CHECK (has ("drag release", "release time"));
    CHECK (has ("small dots", "bend the loudness"));
    CHECK (has (".wav", "layer sample"));
    CHECK (has ("play", "click switches note / trigger"));
    // the page's lines that stay (S:294)
    CHECK (has ("double-click", "add or remove a point"));
    CHECK (has ("alt-drag", "bend the pitch line"));
    CHECK (has ("shift", "fine, in any drag"));
    CHECK (has ("icons", "click = menu, drag = value, double-click = default"));
    CHECK (has ("preset name", "click = list, drag = step"));
    CHECK (has ("drop a .json file", "import presets"));
    CHECK (HelpPanel::lines().size() == 13);

    // C14: every word of the help is lower case (the page's key names too), the .json / .wav / DAW names being the only upper case
    for (const auto& l : HelpPanel::lines())
    {
        INFO ("line: " << l.key << " | " << l.text);
        CHECK (l.key == l.key.toLowerCase());
        const auto t = l.text.replace ("DAW", "daw").replace ("(S)", "(s)");   // a name and a key
        CHECK (t == t.toLowerCase());
    }

    // no computer-keyboard note, no octave keys, no space bar
    for (const auto& l : HelpPanel::lines())
    {
        INFO ("line: " << l.key << " | " << l.text);
        CHECK_FALSE (l.key.containsIgnoreCase ("a w s e"));
        CHECK_FALSE (l.key.containsIgnoreCase ("space"));
        CHECK_FALSE (l.text.containsIgnoreCase ("play notes"));
        CHECK_FALSE (l.text.containsIgnoreCase ("octave"));
        CHECK_FALSE (l.text.containsIgnoreCase ("z x"));
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_help_panel_is_440_wide_and_holds_every_row")
{
    HelpPanel p;
    CHECK (p.getName() == "help");
    CHECK (p.getWidth() == 440);
    CHECK (HelpPanel::kOuterW == 440);
    CHECK (p.contentBounds().getWidth() == Panel::contentWFor (440));
    // 21 px rows: the content height is exactly the rows drawn; a long text wraps, so rows >= lines
    CHECK (p.rowCount() >= static_cast<int> (HelpPanel::lines().size()));
    CHECK (p.contentBounds().getHeight() == p.rowCount() * HelpPanel::kRowH);
    CHECK (p.getHeight() == Panel::outerH (p.rowCount() * HelpPanel::kRowH));
    // step 4: help opens in the settings slot (420x432 under the stage); it is not taller than the slot (was: not
    // taller than the 800 px frame minus the header 134)
    CHECK (p.getHeight() <= bd::plugin::ui::frame::slot().getHeight());
    // it takes no children (a text panel)
    CHECK (p.getNumChildComponents() == 0);
}

// ---- logo ------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_is_120x26_takes_the_mouse_and_has_a_tooltip")
{
    // C12: the logo is the handle of the drag-out of the .wav (was: no mouse, no tooltip, owner Q2). It still is not a
    // drag container: the drag goes out through DragOut.
    Logo l;
    CHECK (l.getWidth() == 120);
    CHECK (l.getHeight() == 26);
    bool onSelf = false, onChildren = true;
    l.getInterceptsMouseClicks (onSelf, onChildren);
    CHECK (onSelf);
    CHECK_FALSE (onChildren);
    CHECK (dynamic_cast<juce::SettableTooltipClient*> (&l) != nullptr);
    CHECK (l.getTooltip() == Logo::hintText (false));   // no view yet
    CHECK (l.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::DraggingHandCursor));
    CHECK (dynamic_cast<juce::DragAndDropContainer*> (&l) == nullptr);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_cache_rebuilds_only_on_a_new_generation_or_scale")
{
    Logo l;
    auto img1 = target (120, 26, 1.0f);
    auto img2 = target (120, 26, 2.0f);
    l.setView (synthView (1));
    CHECK (l.builds() == 0);   // nothing is built until it is drawn
    paintInto (l, img1, 1.0f);
    CHECK (l.builds() == 1);
    paintInto (l, img1, 1.0f);
    paintInto (l, img1, 1.0f);
    CHECK (l.builds() == 1);
    // the same generation in another object: the picture stays
    l.setView (synthView (1, 90.0));
    paintInto (l, img1, 1.0f);
    CHECK (l.builds() == 1);
    // the same pointer again
    const auto v2 = synthView (2);
    l.setView (v2);
    l.setView (v2);
    paintInto (l, img1, 1.0f);
    CHECK (l.builds() == 2);
    paintInto (l, img1, 1.0f);
    CHECK (l.builds() == 2);
    // a new scale
    paintInto (l, img2, 2.0f);
    CHECK (l.builds() == 3);
    paintInto (l, img2, 2.0f);
    CHECK (l.builds() == 3);
    // a bounds change moves the blit, builds nothing
    l.setBounds (-10, -4, 140, 34);
    paintInto (l, img2, 2.0f);
    CHECK (l.builds() == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_bytes_go_through_the_counter_and_come_back")
{
    const auto start = bd::plugin::ui::cacheBytes();
    {
        Logo l;
        l.setView (synthView (1));
        auto img = target (120, 26, 2.0f);
        paintInto (l, img, 2.0f);
        const auto b2 = l.bytesHeld();
        CHECK (b2 == static_cast<std::size_t> (280) * 68 * 4u);   // (120 + 20) x (26 + 8) logical px at x2, 4 bytes
        CHECK (bd::plugin::ui::cacheBytes() - start == b2);
        auto img1 = target (120, 26, 1.0f);
        paintInto (l, img1, 1.0f);
        CHECK (l.bytesHeld() == b2 / 4);   // one picture at a time
        CHECK (bd::plugin::ui::cacheBytes() - start == l.bytesHeld());
        l.setView (nullptr);
        CHECK (l.bytesHeld() == 0);
        CHECK (bd::plugin::ui::cacheBytes() == start);
        l.setView (synthView (2));
        paintInto (l, img1, 1.0f);
        CHECK (l.bytesHeld() > 0);
    }
    CHECK (bd::plugin::ui::cacheBytes() == start);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_empty_views_paint_without_a_crash")
{
    Logo l;
    auto img = target (120, 26, 1.0f);
    paintInto (l, img, 1.0f);   // no view at all
    CHECK (litPixels (img) == 0);
    CHECK (l.builds() == 0);

    l.setView (std::make_shared<bd::WaveView>());   // no levels
    paintInto (l, img, 1.0f);
    CHECK (litPixels (img) == 0);
    CHECK (l.bytesHeld() == 0);

    auto odd = std::make_shared<bd::WaveView>();   // a level with one entry and one with mismatched sizes
    odd->generation = 5;
    odd->levels[0].step = 8;
    odd->levels[0].mn = { -0.5f };
    odd->levels[0].mx = { 0.5f };
    odd->levels[1].step = 64;
    odd->levels[1].mn = { -0.5f, -0.2f };
    odd->levels[1].mx = { 0.5f };
    l.setView (odd);
    paintInto (l, img, 1.0f);
    paintInto (l, img, 1.0f);

    const auto silent = synthView (6, 60.0, 100.0, 0.0f);   // all zero: a flat line, no division by zero
    l.setView (silent);
    auto img2 = target (120, 26, 2.0f);
    paintInto (l, img2, 2.0f);
    CHECK (litPixels (img2) > 0);

    // a view of a few samples only (shorter than the columns)
    auto tiny = std::make_shared<bd::WaveView> (*synthView (7, 60.0, 0.2));
    l.setView (tiny);
    paintInto (l, img, 1.0f);

    l.setView (nullptr);
    img = target (120, 26, 1.0f);
    paintInto (l, img, 1.0f);
    CHECK (litPixels (img) == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_draws_the_wave_in_the_wave_colour_inside_its_box")
{
    Logo l;
    l.setView (synthView (1));
    auto img = target (120, 26, 1.0f);
    paintInto (l, img, 1.0f);
    CHECK (litPixels (img) > 100);   // two edges over 120 columns, plus the body

    // the colour is the wave hue (not grey): the strongest pixel leans to red
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
    int best = 0;
    juce::Colour c;
    for (int y = 0; y < bd.height; ++y)
        for (int x = 0; x < bd.width; ++x)
            if (const auto p = bd.getPixelColour (x, y); p.getAlpha() > best)
            {
                best = p.getAlpha();
                c = p;
            }
    CHECK (best > 100);
    CHECK (c.getRed() > c.getBlue());

    // the wave is normalised to its own peak: a quiet sound fills the same band as a loud one
    const auto band = [&] (float gain)
    {
        Logo q;
        q.setView (synthView (1, 60.0, 400.0, gain));
        auto im = target (120, 26, 1.0f);
        paintInto (q, im, 1.0f);
        juce::Image::BitmapData b (im, juce::Image::BitmapData::readOnly);
        int top = b.height, bottom = -1;
        for (int y = 0; y < b.height; ++y)
            for (int x = 0; x < b.width; ++x)
                if (b.getPixelColour (x, y).getAlpha() > 100)
                {
                    top = std::min (top, y);
                    bottom = std::max (bottom, y);
                }
        return std::make_pair (top, bottom);
    };
    CHECK (band (0.05f) == band (0.9f));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_snapshots")
{
    const auto sound = realView ("Start 808", 1);
    REQUIRE (sound != nullptr);

    {
        HelpPanel p;
        OnBlack back;
        back.addAndMakeVisible (p);
        p.setTopLeftPosition (10, 10);
        const int w = p.getWidth() + 20, h = p.getHeight() + 20;
        back.setSize (w, h);
        CHECK (renderToPng (back, w, h, 1.0f, "ui_helplogo_help_x1").existsAsFile());
        CHECK (renderToPng (back, w, h, 2.0f, "ui_helplogo_help_x2").existsAsFile());
    }
    {
        Logo l;
        OnBlack back;
        back.addAndMakeVisible (l);
        l.setView (sound);
        l.setBounds (10, 8, 140, 34);   // the page's canvas: the glow is not cut
        back.setSize (160, 50);
        CHECK (renderToPng (back, 160, 50, 1.0f, "ui_helplogo_logo_x1").existsAsFile());
        const auto b1 = l.bytesHeld();
        CHECK (renderToPng (back, 160, 50, 2.0f, "ui_helplogo_logo_x2").existsAsFile());
        CHECK (l.bytesHeld() > 3 * b1);   // the on-screen renderer's scale was taken from the Graphics
        CHECK (l.builds() == 2);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_long_sound_edge_is_the_envelope")
{
    // S:1310: 50 Hz over 1200 ms = 0.5 cycle per logical column -> each column is widened by 0.6 cycle on each side.
    // Without that the top edge zigzags between column phases; with it, it follows the decay.
    const auto roughness = [] (double finalHz) {
        Logo l;
        l.setFinalHz (finalHz);
        l.setView (synthView (1, 50.0, 1200.0));
        auto img = target (140, 34, 2.0f);
        paintInto (l, img, 2.0f);
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        int prev = -1, dir = 0, turns = 0;
        for (int x = 0; x < bd.width; ++x)
        {
            int top = -1;
            for (int y = 0; y < bd.height && top < 0; ++y)
                if (bd.getPixelColour (x, y).getAlpha() > 120)
                    top = y;
            if (top < 0)
                continue;
            if (prev >= 0 && top != prev)
            {
                const int d = top > prev ? 1 : -1;
                if (dir != 0 && d != dir)
                    ++turns;   // the edge changed direction: a zigzag tooth
                dir = d;
            }
            prev = top;
        }
        return turns;
    };
    const auto rough = roughness (0.0);
    const auto smooth = roughness (50.0);
    INFO ("top edge direction changes: without " << rough << ", with " << smooth);
    CHECK (smooth * 3 < rough);

    // a new final pitch rebuilds the picture once, the same one does not
    Logo l;
    auto img = target (120, 26, 1.0f);
    l.setView (synthView (1, 50.0, 1200.0));
    paintInto (l, img, 1.0f);
    CHECK (l.builds() == 1);
    l.setFinalHz (50.0);
    paintInto (l, img, 1.0f);
    CHECK (l.builds() == 2);
    l.setFinalHz (50.0);
    paintInto (l, img, 1.0f);
    CHECK (l.builds() == 2);
}

// W10-A (C12): in the built Editor the logo takes the mouse (the handle of the drag-out), shows the hint, and learns the preset name
// and the root note for the file name; a press and a move of more than 4 px start the drag with the written file.
TEST_CASE_METHOD (PluginTestFixture, "ui_helplogo_logo_in_the_editor_takes_the_drag")
{
    namespace ui = bd::plugin::ui;
    auto p = makeProcessor();
    auto ed = openEditorAs<Editor> (*p);
    REQUIRE (ed != nullptr);
    auto& logo = ed->logo();

    // the logo box takes the mouse at its centre of the frame, with the hand cursor and a hint
    const auto centre = logo.getBounds().getCentre();
    CHECK (ed->frame().getComponentAt (centre) == &logo);
    CHECK (logo.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::DraggingHandCursor));
    CHECK (logo.getTooltip().isNotEmpty());   // the hint: "preparing..." or the drag text, by whether the root is already rendered

    // a played view: the hint says it can be dragged; the drag (not the press) writes the file named by the preset and the root key
    auto v = std::make_shared<bd::WaveView>();
    v->generation = 1;
    v->lenMs = 100.0;
    v->playedEndMs = 100.0;
    v->played.assign (4800, 0.0f);
    for (std::size_t i = 0; i + 1 < v->played.size(); ++i)
        v->played[i] = 0.5f * static_cast<float> (std::sin (0.1 * static_cast<double> (i)) * (1.0 - static_cast<double> (i) / 4800.0));
    logo.setView (v);
    CHECK (logo.getTooltip() == Logo::hintText (true));

    // R1: the drag folder of the test is a temp one (never ~/Music), the file is written only when the drag starts
    const auto oldRoot = DragOut::rootOverride();
    const auto scratch = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("zz_R1_" + juce::String (juce::Random::getSystemRandom().nextInt64()));
    DragOut::setRootOverride (scratch);

    auto old = DragOut::startFn();
    int calls = 0;
    juce::StringArray sent;
    DragOut::startFn() = [&] (const juce::StringArray& f, bool, juce::Component*) { ++calls; sent = f; return true; };

    const auto event = [&] (juce::Point<float> pos, juce::Point<float> down, bool dragged)
    {
        const auto t = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &logo,
                                 &logo, t, down, t, 1, dragged);
    };
    const juce::Point<float> down (60.0f, 17.0f);
    logo.mouseDown (event (down, down, false));
    CHECK (logo.dragFile() == juce::File());
    logo.mouseDrag (event (down + juce::Point<float> (3.0f, 0.0f), down, true));
    CHECK (calls == 0);
    logo.mouseDrag (event (down + juce::Point<float> (8.0f, 0.0f), down, true));
    CHECK (calls == 1);
    const auto file = logo.dragFile();
    REQUIRE (file.existsAsFile());
    CHECK (file.getParentDirectory() == scratch);
    // badoom-<preset>-a1-100ms-<yyyymmdd-hhmmss>.wav: the preset part is the editor's preset name
    const auto stem = DragOut::fileName (juce::String::fromUTF8 (ed->presets().currentName().c_str()), "a1", 100.0, juce::Time())
                          .upToFirstOccurrenceOf ("-100ms-", true, false);
    CHECK (file.getFileName().startsWith (stem));
    CHECK (file.getFileName().startsWith ("badoom-"));
    CHECK (file.getFileName().contains ("-a1-100ms-"));
    CHECK (file.getFileName().endsWith (".wav"));
    REQUIRE (sent.size() == 1);
    CHECK (sent[0] == file.getFullPathName());
    logo.mouseUp (event (down, down, true));

    DragOut::startFn() = old;
    DragOut::setRootOverride (oldRoot);
    scratch.deleteRecursively();
}
