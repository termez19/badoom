// The glyphs of the icon row and of the DIRT panel, drawn like the page (ref-page/synth-fine.html, "S:NNN" = its line),
// live from the current values: PLAY, WAVE, GLIDE, DIRT, FILTER, WIDE, CLIP, LAYER, the flat buttons (snap, undo, redo,
// play, help) and the six dirt characters. All shapes live in the page's viewBox 26 x 14 (characters 40 x 16) and are
// scaled to the box; the stroke stays 1.6 px on screen (non-scaling-stroke, S:210-217). Message thread only.
//
// Caches (static, shared by all editors of the process, counted in ui::cacheBytes()): the value-dependent paths per
// value key (an LRU of 96) and the neon glow images in one GlowCache (key = value key + box size, colour, physical scale).
// Drawing the same input twice bakes and allocates nothing the second time.
#pragma once

#include <cstddef>
#include <cstdint>

#include <juce_graphics/juce_graphics.h>

#include "core/dirt_params.h"
#include "core/master/master_settings.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

// Every value a glyph looks at. A glyph reads only its own fields; the rest is ignored.
struct GlyphInput
{
    int playStyle = 1;      // 0 trigger, 1 note (S:1267)
    int wave = 0;           // 0 sine, 1 triangle, 2 saw, 3 square (S:1180)
    int glideMode = 1;      // 0 off, 1 legato, 2 always (S:1265); the dim look in trigger style comes from IconLook

    struct Dirt
    {
        double amount = 0.0;                                // 0..1; 0 = off (the glyph then shows amount 0.6, S:1454)
        int character = 2;                                  // dirt::Character index, 0..5
        dirt::Fine fine { 0.0, 0.7, 0.3, 0.55, 0.45 };      // the fine controls (defaults of torn)
    } dirt;

    struct Filter
    {
        double amount = 0.0;    // -1 (low-pass) .. +1 (high-pass); 0 = off, the glyph then shows `lastAmount` in grey (S:1513)
        int slope = 12;         // 12 or 24 dB/oct
        double res = 0.0;       // 0..0.9
        double lastAmount = -0.5;   // where it returns to (S:1503)
    } filter;

    double wideAmount = 0.0;    // 0..1 (S:1517)

    struct Clip
    {
        double push = 0.0;      // 0..1
        master::MasterSettings::Mode mode = master::MasterSettings::Mode::limit;
        double knee = 0.35;     // 0..1
    } clip;

    struct Layer
    {
        double noiseLevel = 0.0;    // 0..1
        int hitSource = 0;          // 0 off, 1 click, 2 sample
    } layer;
};

enum class Button { snap, undo, redo, play, help };

// The glyph of one icon of the row inside `box` (the whole icon cell): drawn at min(80 % of the width, 108 px) wide, aspect
// 26:14, centred (S:210-217). look.state picks the colour (off #4a4a4a, hover 55 % colour, on/open colour with glow,
// dim/dis #2a2a2a). The level hairline (IconLook.amount) and the line under an open icon are not part of the glyph.
void drawSettingGlyph (juce::Graphics& g, Setting s, juce::Rectangle<float> box, const GlyphInput& in, const IconLook& look);

// snap, undo, redo, play, help (S:282-286). Same box rule. Colours: snap = pitch colour, the others #e6e6e6 (S:169);
// off grey, hover 55 %, on / open colour + glow, dim / dis #2a2a2a.
void drawButtonGlyph (juce::Graphics& g, Button b, juce::Rectangle<float> box, const IconLook& look);

// One dirt character of the DIRT panel grid (S:1443-1449, 1461-1462): the character's own fine controls on the test sine at
// `amount` (the page passes max(amount, 0.5)), viewBox 40 x 16 fitted into `box`, stroke 1.3 (S:187). off = #4a4a4a, hover
// #9a9a9a (S:183), on = dirt colour with glow. fine == nullptr = the defaults of that character.
void drawDirtCharacterGlyph (juce::Graphics& g, dirt::Character c, juce::Rectangle<float> box, bool on, double amount = 0.5,
                             const dirt::Fine* fine = nullptr, bool hover = false);

// The shapes in the page viewBox (setting glyphs 26 x 14, characters 40 x 16), exposed for tests and for callers that need
// the geometry. Value-dependent ones come from the path cache.
inline constexpr float kGlyphW = 26.0f, kGlyphH = 14.0f;
inline constexpr float kCharGlyphW = 40.0f, kCharGlyphH = 16.0f;
juce::Path settingGlyphPath (Setting s, const GlyphInput& in);
juce::Path buttonGlyphPath (Button b);
juce::Path dirtCharacterGlyphPath (dirt::Character c, double amount, const dirt::Fine* fine = nullptr);

// The rectangle (in the box) the setting glyph is drawn into.
juce::Rectangle<float> glyphFit (juce::Rectangle<float> box) noexcept;

// What the caches hold (tests) and a way to free them (an editor may call it on close).
struct GlyphCacheStats
{
    std::size_t paths = 0, glowImages = 0, glowBytes = 0;
    int pathBuilds = 0, glowBakes = 0;   // totals since start
};
GlyphCacheStats glyphCacheStats();
void clearGlyphCaches();

} // namespace bd::plugin::ui
