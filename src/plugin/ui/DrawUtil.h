// Small drawing helpers that the panels kept as private copies (hairlines, labels, plates, polylines, dashes, word wrap,
// cached svg paths). One home: bd::plugin::ui::draw. The names differ from the panels' own anonymous-namespace helpers on
// purpose (the same name in ui:: would make a call ambiguous). Message thread only; no state except the svg path cache.
#pragma once

#include <vector>

#include <juce_graphics/juce_graphics.h>

namespace bd::plugin::ui::draw
{

// ---- hairlines ---------------------------------------------------------------------------------------------------------

// A 1 px vertical / horizontal bar. Replaces the identical vline / hline of LayerSample, LayerNoise, PanelLayer, PanelFilter.
inline void vline (juce::Graphics& g, int x, float y0, float y1) { g.fillRect (static_cast<float> (x), y0, 1.0f, y1 - y0); }
inline void hline (juce::Graphics& g, float x0, float x1, int y) { g.fillRect (x0, static_cast<float> (y), x1 - x0, 1.0f); }

// ---- text --------------------------------------------------------------------------------------------------------------

// The box a label is drawn in: width, height, and dy = how far the box top lies above yMid (the box is centred on yMid when
// dy == h / 2). One value per panel keeps the panels' own widths (80, 110, 150, 160, 200 px ...).
struct LabelBox
{
    float w, h, dy;
};

// Text with the middle of its box on yMid; x is the right edge (j has the right flag), the middle (horizontally centred) or
// the left edge (otherwise). Draws with j as given; colour and font are the caller's. Replaces the label / text copies of
// LayerSample, PanelFilter, LayerNoise, PanelLayer, PanelWide, PanelWave, PanelClip, StageView::text, WaveLayer::word.
void label (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, LabelBox box);

// A translucent black rectangle behind text (alpha of the black). Replaces the fill inside plate() of PanelClip and PanelWave.
void plate (juce::Graphics& g, juce::Rectangle<float> r, float alpha);

// ---- paths -------------------------------------------------------------------------------------------------------------

// Adds the points as a line: startNewSubPath at the first, lineTo the rest. Replaces polyline() of PanelClip and PanelWave.
void polyline (juce::Path& p, const std::vector<juce::Point<float>>& pts);

// A path through pointAt (0) ... pointAt (n - 1), pointAt returns juce::Point<float>. Replaces the hand loops with an
// "if (i == 0) startNewSubPath else lineTo" (PanelWide::polyline, the glyph and curve loops). Empty path when n <= 0.
template <class PointAt>
juce::Path pathOf (int n, PointAt&& pointAt)
{
    juce::Path p;
    for (int i = 0; i < n; ++i)
    {
        const juce::Point<float> pt = pointAt (i);
        if (i == 0)
            p.startNewSubPath (pt);
        else
            p.lineTo (pt);
    }
    return p;
}

// The path parsed from an svg path string, once. The key is the pointer: pass string literals / static arrays only.
// Moved from Glyphs.cpp (staticPath); replaces svg() / parseSVGPath in PanelLayer and two more panels.
const juce::Path& cachedSvgPath (const char* svg);

// ---- dashes ------------------------------------------------------------------------------------------------------------

struct Dash
{
    float on, off;
};

// A dotted horizontal line made of 1 px high rectangles (no anti-aliased stroke): from x0 to x1 at floor (y). Replaces
// MixStrip::dotted and PanelClip::dashedH (= dottedH (g, 0, x1, float (floor (y)), 2, 3); floor on the double first).
void dottedH (juce::Graphics& g, float x0, float x1, float y, float on, float off);

// A dotted 1 px frame of r. Replaces MixStrip::dashedRect.
void dashedRect (juce::Graphics& g, juce::Rectangle<float> r, float on, float off);

// Strokes path as a dash pattern and fills it with the current colour. Replaces createDashedStroke + fillPath in PanelWide
// ({2,3}), PanelDirt ({2,3}), PanelWave ({2,3}), PanelLayer ({4,4}), LayerNoise ({3,3}), StageEditor ({3,3}, own stroke type).
void dashedStroke (juce::Graphics& g, const juce::Path& path, float thickness, Dash d);
void dashedStroke (juce::Graphics& g, const juce::Path& path, const juce::PathStrokeType& stroke, Dash d);

// ---- words -------------------------------------------------------------------------------------------------------------

// The words of text split into lines of at most width px (by font), at single spaces. dropEmpty drops empty tokens
// (PanelDirt::wrapWords: true; PanelWave::wrapLines: false). Replaces both.
std::vector<juce::String> wrapWords (const juce::Font& font, const juce::String& text, float width, bool dropEmpty);

} // namespace bd::plugin::ui::draw
