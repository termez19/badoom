#include "plugin/ui/HandleArt.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui::HandleArt
{

namespace
{
    constexpr float kTwoPi = 6.2831853f;

    float defaultRadius (Shape s) noexcept { return s == Shape::dot ? 1.8f : 3.5f; }

    // One chevron pointing along (dx, dy) with its tip at distance `tip` from the centre (the page's chev()).
    juce::Path chevron (float dx, float dy, float tip, float s)
    {
        const float x = dx * tip, y = dy * tip;
        const float bx = x - dx * s * 0.8f, by = y - dy * s * 0.8f;
        juce::Path p;
        p.startNewSubPath (bx - dy * s, by + dx * s);
        p.lineTo (x, y);
        p.lineTo (bx + dy * s, by - dx * s);
        return p;
    }

    std::uint64_t keyOf (int what, State st, Shape sh, float r0) noexcept
    {
        return (static_cast<std::uint64_t> (what) << 40) ^ (static_cast<std::uint64_t> (st) << 32) ^ (static_cast<std::uint64_t> (sh) << 36)
               ^ static_cast<std::uint64_t> (std::bit_cast<std::uint32_t> (r0));
    }

    float gapOf (Shape sh, State st, float r0) noexcept
    {
        const float base = sh == Shape::diamond ? r0 + 1.5f : r0;
        return base + (st == State::drag ? 7.0f : st == State::hover ? 4.0f : 2.6f);
    }

    bool shows (Axis want, Axis axis, Axis a) noexcept
    {
        if (want == Axis::none)
            return false;
        return (want == Axis::xy || want == a) && (axis == Axis::xy || axis == a);
    }
}

juce::Colour contrastOf (juce::Colour c) noexcept
{
    const float r = c.getFloatRed(), g = c.getFloatGreen(), b = c.getFloatBlue();
    const float mx = std::max ({ r, g, b }), mn = std::min ({ r, g, b }), d = mx - mn;
    if (d <= 0.08f)
        return juce::Colours::white;
    float hu = mx == r ? std::fmod ((g - b) / d + 6.0f, 6.0f) : mx == g ? (b - r) / d + 2.0f : (r - g) / d + 4.0f;
    hu = std::fmod (hu * 60.0f + 180.0f, 360.0f);
    const float s = 0.85f, l = 0.6f;
    const float q = (1.0f - std::abs (2.0f * l - 1.0f)) * s;
    const float x = q * (1.0f - std::abs (std::fmod (hu / 60.0f, 2.0f) - 1.0f));
    const float m = l - q / 2.0f;
    const float t[6][3] = { { q, x, 0 }, { x, q, 0 }, { 0, q, x }, { 0, x, q }, { x, 0, q }, { q, 0, x } };
    const int k = static_cast<int> (std::floor (hu / 60.0f)) % 6;
    return juce::Colour::fromFloatRGBA (t[k][0] + m, t[k][1] + m, t[k][2] + m, 1.0f);
}

juce::MouseCursor::StandardCursorType cursorFor (Axis axis) noexcept
{
    switch (axis)
    {
        case Axis::x: return juce::MouseCursor::LeftRightResizeCursor;
        case Axis::y: return juce::MouseCursor::UpDownResizeCursor;
        case Axis::xy:
        case Axis::none: break;
    }
    return juce::MouseCursor::UpDownLeftRightResizeCursor;
}

float reach (float r0) noexcept
{
    return r0 + 7.0f + 3.6f * 1.8f + 20.0f;   // gap + chevron + the glow of 12 (3 sigma = 18) and a margin
}

void drawHandle (juce::Graphics& g, juce::Point<float> pos, Axis axis, juce::Colour colour, State st, Shape shape,
                 Axis activeAxis, bool off, GlowCache& cache, float r0In, bool innerDot)
{
    const bool hov = st == State::hover, drag = st == State::drag;
    const float r0 = r0In < 0.0f ? defaultRadius (shape) : r0In;
    const auto hc = off ? juce::Colour (hov || drag ? 0xffc4c4c4 : 0xff858585) : contrastOf (colour);

    g.saveState();
    g.addTransform (juce::AffineTransform::translation (pos.x, pos.y));

    // the chevrons: a dark underlay (readable on the bright wave), the glow sprite, the stroke
    {
        const Axis want = drag ? activeAxis : axis;
        const float s = hov ? 3.6f : 3.0f;
        const float tip = gapOf (shape, st, r0) + s * 0.8f;
        const float lw = hov || drag ? 1.7f : 1.4f;
        const GlowRecipe rec { { { { drag ? 12.0f : hov ? 9.0f : 6.0f, lw, drag ? 0.9f : hov ? 0.75f : 0.55f, 0.0f } } }, 1 };
        struct Dir { float dx, dy; Axis a; };
        const Dir dirs[4] = { { 1, 0, Axis::x }, { -1, 0, Axis::x }, { 0, -1, Axis::y }, { 0, 1, Axis::y } };
        for (int i = 0; i < 4; ++i)
        {
            if (! shows (want, axis, dirs[i].a))
                continue;
            const auto p = chevron (dirs[i].dx, dirs[i].dy, tip, s);
            g.setColour (juce::Colours::black.withAlpha (0.8f));
            g.strokePath (p, juce::PathStrokeType (3.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (! off)
                cache.draw (g, p, hc, rec, keyOf (i, st, shape, r0));
            g.setColour (hc.withAlpha (drag || hov ? 1.0f : 0.85f));
            g.strokePath (p, juce::PathStrokeType (lw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // the halo of the centre and the glow of its fill: one baked sprite per state
    if (! off)
    {
        juce::Path halo;
        halo.addEllipse (-r0 * 0.5f, -r0 * 0.5f, r0, r0);
        const float a = drag ? 0.55f : hov ? 0.45f : 0.32f;
        const GlowRecipe rec { { { { drag ? 18.0f : hov ? 14.0f : 10.0f, r0 * 1.2f, a, 0.0f }, { 5.0f, r0, a * 0.8f, 0.0f } } }, 2 };
        cache.draw (g, halo, hc, rec, keyOf (4, st, shape, r0));
    }

    // the centre: the colour, a thin dark outline, a hot near-white core
    juce::Path body;
    if (shape == Shape::diamond)
    {
        const float q = drag ? r0 + 1.5f : (hov ? r0 + 1.5f : r0) + 1.0f;
        body.startNewSubPath (0, -q);
        body.lineTo (q, 0);
        body.lineTo (0, q);
        body.lineTo (-q, 0);
        body.closeSubPath();
    }
    else
    {
        const float r = shape == Shape::dot ? (hov || drag ? r0 + 1.6f : r0 + 0.8f) : (drag ? r0 + 1.0f : hov ? r0 + 1.5f : r0);
        body.addEllipse (-r, -r, 2.0f * r, 2.0f * r);
    }
    g.setColour (hc);
    g.fillPath (body);
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.strokePath (body, juce::PathStrokeType (1.0f));
    if (innerDot && shape != Shape::dot)
    {
        g.setColour (off ? juce::Colour (0xff444444) : juce::Colours::black);   // part4:84: the hold node has a dark dot, no bright core
        g.fillEllipse (-1.8f, -1.8f, 3.6f, 3.6f);
    }
    else if (! off)
    {
        const float cr = shape == Shape::dot ? 1.0f : 1.6f;
        g.setColour (mixWhite (hc, 0.7f));
        g.fillEllipse (-cr, -cr, 2.0f * cr, 2.0f * cr);
    }
    if (drag && shape == Shape::ring)
    {
        g.setColour (hc.withAlpha (0.7f));
        g.drawEllipse (-(r0 + 4.5f), -(r0 + 4.5f), 2.0f * (r0 + 4.5f), 2.0f * (r0 + 4.5f), 1.0f);
    }
    g.restoreState();
}

} // namespace bd::plugin::ui::HandleArt
