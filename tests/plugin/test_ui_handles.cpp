// C10: the look of the handles (HandleArt) and the way PicCanvas uses it. Pixels are read from small black images at @2.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/HandleArt.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
namespace ha = bd::plugin::ui::HandleArt;

namespace
{
    constexpr int kSide = 120;       // logical px of the test image
    constexpr float kScale = 2.0f;

    juce::Image blackImage()
    {
        const int n = static_cast<int> (kSide * kScale);
        juce::Image img (juce::Image::ARGB, n, n, true, juce::NativeImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        return img;
    }

    // One handle in the middle of a black image.
    juce::Image render (GlowCache& cache, ha::Axis axis, ha::State st, ha::Shape shape, ha::Axis act, bool off, juce::Colour panel)
    {
        auto img = blackImage();
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (kScale));
        ha::drawHandle (g, { kSide * 0.5f, kSide * 0.5f }, axis, panel, st, shape, act, off, cache);
        return img;
    }

    int diffCount (const juce::Image& a, const juce::Image& b)
    {
        int n = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                n += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
        return n;
    }

    int channelDist (juce::Colour a, juce::Colour b)
    {
        return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue());
    }

    // Pixels of `c` (within 45 of it) in a logical rectangle around the centre: x0..x1, y0..y1 are offsets from the centre.
    int countColour (const juce::Image& img, juce::Colour c, float x0, float y0, float x1, float y1)
    {
        int n = 0;
        const float mid = kSide * 0.5f;
        for (int y = static_cast<int> ((mid + y0) * kScale); y < static_cast<int> ((mid + y1) * kScale); ++y)
            for (int x = static_cast<int> ((mid + x0) * kScale); x < static_cast<int> ((mid + x1) * kScale); ++x)
                n += channelDist (img.getPixelAt (x, y), c) < 45 ? 1 : 0;
        return n;
    }

    double ms (std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
    {
        return std::chrono::duration<double, std::milli> (b - a).count();
    }

    float hueDeg (juce::Colour c) { return c.getHue() * 360.0f; }

    float hueGap (float a, float b)
    {
        const float d = std::fabs (a - b);
        return std::min (d, 360.0f - d);
    }

    struct Env
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        UiContext ctx { *proc, anim, [] {}, [] {} };
    };
}

TEST_CASE ("ui_handles_contrast_colour_is_hue_plus_180")
{
    const auto red = juce::Colour (0xffe03030);
    const auto c = ha::contrastOf (red);
    CHECK (hueGap (hueDeg (c), hueDeg (red) + 180.0f) < 2.0f);
    CHECK (hueGap (hueDeg (c), 180.0f) < 4.0f);   // red goes to cyan
    CHECK (c.getRed() < c.getBlue());
    CHECK (c.getSaturation() > 0.5f);

    for (const juce::uint32 argb : { 0xff3060f0u, 0xfff0a020u, 0xff40d070u, 0xffd040c0u })
    {
        const auto src = juce::Colour (argb);
        const auto out = ha::contrastOf (src);
        INFO (argb);
        CHECK (hueGap (hueDeg (out), hueDeg (src) + 180.0f) < 2.0f);
    }

    // white and grey have no hue: the answer has none either (the same value in all three channels)
    for (const auto grey : { juce::Colours::white, juce::Colour (0xff808080), juce::Colour (0xff202020) })
    {
        const auto out = ha::contrastOf (grey);
        CHECK (out.getRed() == out.getGreen());
        CHECK (out.getGreen() == out.getBlue());
    }
}

TEST_CASE ("ui_handles_cursor_follows_the_axis")
{
    CHECK (ha::cursorFor (ha::Axis::x) == juce::MouseCursor::LeftRightResizeCursor);
    CHECK (ha::cursorFor (ha::Axis::y) == juce::MouseCursor::UpDownResizeCursor);
    CHECK (ha::cursorFor (ha::Axis::xy) == juce::MouseCursor::UpDownLeftRightResizeCursor);
}

TEST_CASE ("ui_handles_rest_hover_drag_differ")
{
    const auto panel = juce::Colour (0xffe03030);
    for (const auto shape : { ha::Shape::ring, ha::Shape::dot, ha::Shape::diamond })
    {
        GlowCache cache;
        const auto rest = render (cache, ha::Axis::xy, ha::State::rest, shape, ha::Axis::none, false, panel);
        const auto hover = render (cache, ha::Axis::xy, ha::State::hover, shape, ha::Axis::none, false, panel);
        const auto drag = render (cache, ha::Axis::xy, ha::State::drag, shape, ha::Axis::xy, false, panel);
        INFO (static_cast<int> (shape));
        CHECK (diffCount (rest, hover) > 50);
        CHECK (diffCount (hover, drag) > 50);
        CHECK (diffCount (rest, drag) > 50);
        // something is lit, the corner stays black
        CHECK (rest.getPixelAt (0, 0) == juce::Colours::black);
        CHECK (rest.getPixelAt (kSide, kSide).getBrightness() > 0.3f);
    }
    // the same call twice paints the same pixels
    GlowCache cache;
    const auto a = render (cache, ha::Axis::xy, ha::State::hover, ha::Shape::ring, ha::Axis::none, false, panel);
    const auto b = render (cache, ha::Axis::xy, ha::State::hover, ha::Shape::ring, ha::Axis::none, false, panel);
    CHECK (diffCount (a, b) == 0);
    // off is grey: no coloured pixel
    const auto off = render (cache, ha::Axis::xy, ha::State::rest, ha::Shape::ring, ha::Axis::none, true, panel);
    int coloured = 0;
    for (int y = 0; y < off.getHeight(); ++y)
        for (int x = 0; x < off.getWidth(); ++x)
        {
            const auto p = off.getPixelAt (x, y);
            coloured += channelDist (p, juce::Colour::greyLevel (p.getBrightness())) > 12 ? 1 : 0;
        }
    CHECK (coloured == 0);
}

TEST_CASE ("ui_handles_drag_burns_only_the_chevrons_of_its_way")
{
    const auto panel = juce::Colour (0xffe03030);
    const auto hc = ha::contrastOf (panel);
    GlowCache cache;
    // a ring r 3.5 dragged: the chevron tips are at 10.5 + 2.4 = 12.9 px from the centre, the chevron is 3 px wide
    const auto dragX = render (cache, ha::Axis::xy, ha::State::drag, ha::Shape::ring, ha::Axis::x, false, panel);
    const auto dragY = render (cache, ha::Axis::xy, ha::State::drag, ha::Shape::ring, ha::Axis::y, false, panel);
    const auto dragXY = render (cache, ha::Axis::xy, ha::State::drag, ha::Shape::ring, ha::Axis::xy, false, panel);

    const auto above = [&] (const juce::Image& i) { return countColour (i, hc, -4.0f, -16.0f, 4.0f, -9.0f); };
    const auto below = [&] (const juce::Image& i) { return countColour (i, hc, -4.0f, 9.0f, 4.0f, 16.0f); };
    const auto left = [&] (const juce::Image& i) { return countColour (i, hc, -16.0f, -4.0f, -9.0f, 4.0f); };
    const auto right = [&] (const juce::Image& i) { return countColour (i, hc, 9.0f, -4.0f, 16.0f, 4.0f); };

    // by x: the x arrows burn, nothing at the y arrows
    CHECK (left (dragX) > 5);
    CHECK (right (dragX) > 5);
    CHECK (above (dragX) == 0);
    CHECK (below (dragX) == 0);
    // by y: the other way round
    CHECK (above (dragY) > 5);
    CHECK (below (dragY) > 5);
    CHECK (left (dragY) == 0);
    CHECK (right (dragY) == 0);
    // diagonal: all four
    CHECK (above (dragXY) > 5);
    CHECK (left (dragXY) > 5);

    // a handle that can only go along x never shows y arrows, whatever is asked
    const auto xOnly = render (cache, ha::Axis::x, ha::State::drag, ha::Shape::dot, ha::Axis::xy, false, panel);
    CHECK (above (xOnly) == 0);
    CHECK (below (xOnly) == 0);
    CHECK (right (xOnly) > 3);
    // a drag that has not chosen a way: no arrows at all
    const auto none = render (cache, ha::Axis::xy, ha::State::drag, ha::Shape::ring, ha::Axis::none, false, panel);
    CHECK (left (none) == 0);
    CHECK (above (none) == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_handles_frame_at_2x_is_cheap")
{
    const auto panel = juce::Colour (0xffe03030);
    GlowCache cache;
    auto img = blackImage();
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (kScale));
    const auto frame = [&]
    {
        ha::drawHandle (g, { 60.0f, 60.0f }, ha::Axis::xy, panel, ha::State::drag, ha::Shape::ring, ha::Axis::xy, false, cache);
        ha::drawHandle (g, { 30.0f, 30.0f }, ha::Axis::x, panel, ha::State::hover, ha::Shape::dot, ha::Axis::x, false, cache);
    };
    frame();   // the bakes
    const int bakes = cache.bakes();
    double best = 1e9;
    for (int i = 0; i < 5; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 50; ++k)
            frame();
        best = std::min (best, ms (t0, std::chrono::steady_clock::now()) / 50.0);
    }
    std::printf ("[ui_handles] two handles @2, cached: %.4f ms per frame\n", best);
    CHECK (cache.bakes() == bakes);   // no blur and no bake per frame
    CHECK (best / 2.0 < 0.2);         // one handle
}

TEST_CASE_METHOD (PluginTestFixture, "ui_handles_pic_canvas_default_axes_and_cursor")
{
    Env env;
    PicCanvas pic (env.ctx, 300, 200);

    PicHandle node, hl, vl;
    node.id = 0; node.kind = PicHandle::Kind::node; node.x = 50; node.y = 50;
    hl.id = 1; hl.kind = PicHandle::Kind::hline; hl.y = 120; hl.a0 = 0; hl.a1 = 250;
    vl.id = 2; vl.kind = PicHandle::Kind::vline; vl.x = 200; vl.a0 = 0; vl.a1 = 90;
    CHECK (PicCanvas::axisOf (node) == ha::Axis::xy);
    CHECK (PicCanvas::axisOf (hl) == ha::Axis::y);
    CHECK (PicCanvas::axisOf (vl) == ha::Axis::x);

    PicHandle own = node;
    own.axis = ha::Axis::x;
    CHECK (PicCanvas::axisOf (own) == ha::Axis::x);

    PicHandle custom = vl;
    custom.id = 3;
    custom.x = 150;
    custom.cursor = juce::MouseCursor::UpDownResizeCursor;   // the panel's own cursor wins
    pic.handles = [=] { return std::vector<PicHandle> { node, hl, vl, custom }; };

    pic.setHover ({ 50, 50 });
    CHECK (pic.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor));
    pic.setHover ({ 100, 120 });
    CHECK (pic.hoverId() == 1);
    CHECK (pic.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::UpDownResizeCursor));
    pic.setHover ({ 200, 40 });
    CHECK (pic.hoverId() == 2);
    CHECK (pic.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::LeftRightResizeCursor));
    pic.setHover ({ 150, 40 });
    CHECK (pic.hoverId() == 3);
    CHECK (pic.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::UpDownResizeCursor));
    pic.clearHover();
    CHECK (pic.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::DraggingHandCursor));

    // a drag by x draws no y arrows of the node; the sprites are counted and freed with the canvas
    const auto before = cacheBytes();
    pic.setSize (300, 200);
    pic.press ({ 50, 50 });
    pic.move ({ 80, 51 }, false);
    const auto img = bd::test::ui_support::renderImage (pic, 300, 200, 2.0f);
    CHECK (img.isValid());
    CHECK (pic.cacheBytesHeld() > 0);
    CHECK (cacheBytes() > before);
    pic.release();
}
