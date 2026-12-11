// The frame of a spectrum picture (20 Hz .. 20 kHz on a log axis, a dB scale up the side) that FILTER, the sample layer and
// the two noise panels kept as copies: the maths of the axes, the table of the 161 points, the decade grid, the Hz labels,
// the dB rows and the grey area of the sound's own spectrum. One home: bd::plugin::ui::spec. Colours, label boxes and the
// few differences between the panels are parameters (nothing is read from the panels). Message thread only.
#pragma once

#include <array>
#include <cmath>
#include <initializer_list>

#include <juce_graphics/juce_graphics.h>

#include "plugin/ui/DrawUtil.h"

namespace bd::plugin::ui::spec
{

// Points of the spectrum curves: 20 Hz .. 20 kHz in 160 steps (FILTER, the sample layer, the noise panels).
inline constexpr int kPoints = 161;

// The frame: the picture's left edge L and width W (px), the top T and bottom B of the scale (px), the dB at the top and at
// the bottom. Plain numbers in double, so the panel's int and double constants give the same values as before.
// xOfHz replaces PanelFilter::xOfHz (L 0), LayerSample::xOfHz (L 0), PanelWide::xOfHz (L = kX0, W = kX1 - kX0) and the body
// of LayerNoise::xOfHz (that one also clamps hz to 20 .. 20000 first: the caller keeps the clamp, it is not part of the frame).
// yOfDb replaces PanelFilter::yOfDb, LayerSample::yOfDb and LayerNoise::yOfDb.
struct Axes
{
    double L, T, W, B;
    double topDb, botDb;

    double xOfHz (double hz) const { return L + std::log (hz / 20.0) / std::log (1000.0) * W; }
    double yOfDb (double db) const { return T + (topDb - db) / (topDb - botDb) * (B - T); }
};

// ---- the 161 points ----------------------------------------------------------------------------------------------------

// 20 * 1000^(i / 160): the frequency of point i. Replaces pointHz of LayerNoise.cpp:67 and PanelLayer.cpp:61 (a pow per call).
double pointHz (int i);

// All 161 of them, computed once with the same formula (bit equal to pointHz). Replaces pointsHz () of PanelFilter.cpp:62
// (a std::vector with the same formula) and the pow inside the loops of LayerSample.cpp:631 and the noise panels.
// NOT PanelWide::pointsHz (PanelWide.cpp:28): that one has 121 points, 20 * 1000^(i / 120), another table.
const std::array<double, kPoints>& pointHzTable();

// ---- the grid ----------------------------------------------------------------------------------------------------------

// One vertical bar per decade step (20 Hz .. 20 kHz, the 1 of each decade in line2, the others in line4) from T to B at
// the rounded x. Replaces the loops of PanelFilter.cpp:483, LayerSample.cpp:601, LayerNoise.cpp:703, PanelLayer.cpp:502.
void drawDecadeGrid (juce::Graphics& g, const Axes& a);

// The captions 100 / 1k / 10k (centred on their bar) and 20 (left edge) / 20k (right edge) under the frame, at B + 12 px.
// Colour and box are the panel's (the font is set by the caller: mono 9). Replaces PanelFilter.cpp:496,
// LayerSample.cpp:612, LayerNoise.cpp:713 and PanelLayer.cpp:513.
void drawHzLabels (juce::Graphics& g, const Axes& a, juce::Colour colour, draw::LabelBox box);

// How the dB rows are drawn. The line of a row is grey::dim at 0 dB, grey::line3 elsewhere, across the width W.
// The caption sits at the right edge (W - 3) and is centredRight; its middle is float (y) + dy + half, where dy is
// topDy for the first row of the list (+12 dB) and rowDy for the others, y the rounded row.
struct DbRowStyle
{
    juce::Colour labelColour;
    draw::LabelBox box;
    float rowDy;                // caption offset of the rows below the top one (-7: above the line)
    float topDy;                // caption offset of the first row (-7 like the rest, or +7: below the line)
    float half;                 // added to every caption position (0.0 or 0.5)
    float hideTopBelowPx = 0.0f; // the first row has a line but no caption when B - T < this (the sample layer: 100)
};

// Replaces the dB loops of PanelFilter.cpp:505, LayerSample.cpp:622, LayerNoise.cpp:719 and PanelLayer.cpp:518.
void drawDbRows (juce::Graphics& g, const Axes& a, std::initializer_list<int> rows, const DbRowStyle& style);

// ---- the sound's own spectrum ------------------------------------------------------------------------------------------

// A closed area from the bottom up to the curve of dbAt (0) ... dbAt (n - 1), spread over the width as i / 160 (n = 161:
// the whole width), the top clipped to the bottom B, filled with colour at alpha. Replaces the grey area of PanelLayer.cpp:534,
// LayerNoise.cpp:737 (white, 0.09), PanelFilter.cpp:521 area () (white 0.09 and the response over it), LayerSample.cpp:645
// area () (white 0.07 and the cut one). dbAt returns the dB of point i as a double. The caller sets the clip.
template <class DbAt>
void fillSoundArea (juce::Graphics& g, const Axes& a, int n, DbAt&& dbAt, juce::Colour colour, float alpha)
{
    const float w = static_cast<float> (a.W), bot = static_cast<float> (a.B), x0 = static_cast<float> (a.L);
    juce::Path p;
    p.startNewSubPath (x0, bot);
    for (int i = 0; i < n; ++i)
        p.lineTo (x0 + static_cast<float> (i) / 160.0f * w, std::min (bot, static_cast<float> (a.yOfDb (dbAt (i)))));
    p.lineTo (x0 + w, bot);
    p.closeSubPath();
    g.setColour (colour.withAlpha (alpha));
    g.fillPath (p);
}

} // namespace bd::plugin::ui::spec
