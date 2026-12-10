// The look of a handle for every picture and the stage (mockup part4.html hpair / drawHandle): a ring, dot or diamond
// of the contrast colour of the panel, with a dark outline, a near-white core, neon halo, and chevrons that tell the
// way it moves. The neon is baked sprites of GlowCache (never a blur per frame). Message thread only.
//
//  - rest: dim chevrons with a soft glow; hover: brighter, bigger; drag: only the chevrons of the direction the handle
//    goes now (activeAxis) burn;
//  - the colour is the colour of the panel; the contrast pair (hue + 180 deg) is made here, callers pass the panel colour;
//  - off = grey, no glow (the thing it sets is off).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Glow.h"

namespace bd::plugin::ui::HandleArt
{

enum class Axis { x, y, xy, none };            // none: nothing moves yet (a drag that has not chosen a way)
enum class State { rest, hover, drag };
enum class Shape { ring, dot, diamond };

// Hue + 180 deg of c at saturation .85, lightness .6 (red -> cyan). A grey or nearly grey c (low saturation) gives white.
juce::Colour contrastOf (juce::Colour c) noexcept;

// The cursor of a handle that moves along `axis`: LeftRight / UpDown / AllScroll (xy, none).
juce::MouseCursor::StandardCursorType cursorFor (Axis axis) noexcept;

// Draws one handle centred at pos. axis = what the handle can do; activeAxis = what it does now (read while State::drag).
// colour = the colour of the panel. r0 < 0: the default radius of the shape (3.5, dot 1.8). The sprites live in `cache`
// (the caller owns it: it is freed with the component). innerDot (the hold node of the stage, mockup part4:84): a small dark
// dot in the middle instead of the near-white core.
void drawHandle (juce::Graphics& g, juce::Point<float> pos, Axis axis, juce::Colour colour, State state, Shape shape,
                 Axis activeAxis, bool off, GlowCache& cache, float r0 = -1.0f, bool innerDot = false);

// The square around a handle that drawHandle can touch (chevrons and their glow), for repaint().
float reach (float r0 = 3.5f) noexcept;

} // namespace bd::plugin::ui::HandleArt
