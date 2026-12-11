// The look of the page (ref-page/synth-fine.html, "S:NNN" = its line) for every UI component: colours, greys, the
// JetBrains Mono font and the logical frame metrics. Message thread only.
#pragma once

#include <cstdint>

#include <juce_graphics/juce_graphics.h>

namespace bd::plugin::ui
{

// The settings of the icon row, in page order, plus LAYER (new in the plugin).
enum class Setting { play, wave, glide, dirt, filter, wide, clip, layer };

// One neon colour per setting and per curve (S:616).
enum class Hue { play, wave, glide, dirt, filter, wide, clip, layer, amp, pitch };

juce::Colour colourOf (Hue) noexcept;
juce::Colour colourOf (Setting) noexcept;
Hue hueOf (Setting) noexcept;

// Greys (S:9-10, facts-1 sec. 2).
namespace grey
{
    inline const juce::Colour bg      { 0xff000000 };   // logical background
    inline const juce::Colour t1      { 0xffe6e6e6 };   // text, values, flat buttons
    inline const juce::Colour t2      { 0xff7d7d7d };
    inline const juce::Colour t3      { 0xff555555 };   // captions
    inline const juce::Colour iconOff { 0xff4a4a4a };   // icon off
    inline const juce::Colour hover   { 0xff9a9a9a };   // hover of a grey icon
    inline const juce::Colour dim     { 0xff2a2a2a };   // dim / disabled icon
    inline const juce::Colour dis     { 0xff333333 };   // not available
    inline const juce::Colour line    { 0xff262626 };   // hairlines, panel border, separator
    inline const juce::Colour line2   { 0xff1c1c1c };
    inline const juce::Colour line3   { 0xff111111 };
    inline const juce::Colour line4   { 0xff0d0d0d };
    inline const juce::Colour frame   { 0xff161616 };   // #app outline (S:263), placeholder lines
    // Literals that were repeated in the panels (step 6 W1-J; the panels move to these names in W2/W3).
    inline const juce::Colour axis      { 0xff444444 };   // axis lines, quiet text, head grey ('#444'); 10 files
    inline const juce::Colour offLine   { 0xff5a5a5a };   // a line or mark of a switched-off part; 5 files
    inline const juce::Colour lineHi    { 0xff3a3a3a };   // a brighter hairline, a plain (not live) mark; 6 files
    inline const juce::Colour offHandle { 0xff6a6a6a };   // an off handle, a muted label; 3 files
}

// Mix with white like the page (S:620): each channel v + (255 - v) * k, rounded; alpha kept.
juce::Colour mixWhite (juce::Colour c, float k) noexcept;

// JetBrains Mono from the plugin's binary data. px = CSS font-size (em size, logical px); weight 100..800 on the
// variable 'wght' axis (JUCE 9 Typeface::cloneWithVariableSettings; one clone per weight, cached).
juce::Font mono (float px, int weight = 400);
juce::Typeface::Ptr monoTypeface (int weight = 400);

// The name font of a mode row and of the DIRT panel: mono 11 px with 0.06 em extra kerning. Replaces nameFont of
// ModeRow.cpp:16 and PanelDirt.cpp:20 (the locals go away with the panels, W2-D).
inline juce::Font modeNameFont() { return mono (11.0f).withExtraKerningFactor (0.06f); }

// The logical frame of the mockup v10 'toph' (VISUAL.md:1495-1528, mockup-src-v2/part4.html:147-175): 1280x896. The
// logo line 38 px on top (logo and preset name on the left, the five buttons snap / undo / redo / play / help on the
// right), the stage 20,44 1240x394 under it, then the console band y 452..884: the left block 420x432 (the eight
// setting icons as a 4x2 grid, the snapshots under them), the settings slot 420x432 (always one panel) and MIX 372x432.
namespace frame
{
    inline constexpr int w = 1280, h = 896;
    inline constexpr float aspect = 1280.0f / 896.0f;   // 10:7
    inline constexpr int padX = 20;             // side padding of the logo line (S:206-211)
    inline constexpr int logoH = 38;
    // The step 3 header (logo line + one icon row). Kept for the API; nothing is laid out with headerH any more.
    inline constexpr int iconRowH = 96, headerH = logoH + iconRowH;
    inline constexpr int stageX = 20, stageY = 44, stageW = 1240, stageH = 394;

    // The console band (lay().band, part4.html:151).
    inline constexpr int bandY = 452, bandH = 432;
    inline constexpr int leftX = 20, leftW = 420;     // #lbox: icons + snapshots (part1.html:120)
    inline constexpr int slotX = 454, slotW = 420;    // #insp: the settings slot (part1.html:122)
    inline constexpr int mixX = 888, mixW = 372;      // mixLay() in the band (VISUAL.md:1515)
    // The icon grid (iconPos, part4.html:150): cell 93x96, left = 26 + (i % 4) * 105, top = band + 9 + (i / 4) * 114.
    inline constexpr int iconX0 = 26, iconY0 = bandY + 9, iconCellW = 93, iconCellH = 96, iconStepX = 105, iconStepY = 114;
    // The snapshot block (part5h place(): left 21, top = band + 432 - 1 - 204).
    inline constexpr int snapX = 21, snapY = bandY + bandH - 1 - 204, snapW = 418, snapH = 204;
    // The buttons in the logo line (iconPos: left = 1000 + i * 52, top 0; #app.band .ic.btn 52x38).
    inline constexpr int buttonX0 = 1000, buttonW = 52, buttonH = 38, buttonCount = 5;

    inline juce::Rectangle<int> bounds()   { return { 0, 0, w, h }; }
    inline juce::Rectangle<int> logoLine() { return { padX, 0, w - 2 * padX, logoH }; }
    inline juce::Rectangle<int> stage()    { return { stageX, stageY, stageW, stageH }; }   // 20,44,1240,394
    // The eight setting icons: 26,461 408x210 (cells of iconCell()).
    inline juce::Rectangle<int> iconGrid()
    {
        return { iconX0, iconY0, 3 * iconStepX + iconCellW, iconStepY + iconCellH };
    }
    // The old name of the icon area (step 3: the row under the logo line); now the grid.
    inline juce::Rectangle<int> iconRow()  { return iconGrid(); }
    // Cell i (0..7, the order of Setting) in frame coordinates.
    inline juce::Rectangle<int> iconCell (int i)
    {
        return { iconX0 + (i % 4) * iconStepX, iconY0 + (i / 4) * iconStepY, iconCellW, iconCellH };
    }
    inline juce::Rectangle<int> leftBlock() { return { leftX, bandY, leftW, bandH }; }   // 20,452 420x432
    inline juce::Rectangle<int> snapBlock() { return { snapX, snapY, snapW, snapH }; }   // 21,679 418x204
    inline juce::Rectangle<int> slot()      { return { slotX, bandY, slotW, bandH }; }   // 454,452 420x432
    inline juce::Rectangle<int> mix()       { return { mixX, bandY, mixW, bandH }; }     // 888,452 372x432
    // The five buttons of the logo line: 1000,0 260x38; button i = 1000 + i * 52.
    inline juce::Rectangle<int> buttonRow() { return { buttonX0, 0, buttonCount * buttonW, buttonH }; }
    inline juce::Rectangle<int> button (int i) { return { buttonX0 + i * buttonW, 0, buttonW, buttonH }; }
}

// How an icon of the row is drawn (S:43-53, 94-100).
struct IconLook
{
    enum State { off, hover, on, open, dim, dis };
    State state = off;
    float amount = 0.0f;   // 0..1, the level hairline and the glyph strength
};

} // namespace bd::plugin::ui
