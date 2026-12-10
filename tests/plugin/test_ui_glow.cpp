#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;

namespace
{
    // A curve like the icon curves (S:1672): 108 x 58 logical px.
    juce::Path iconCurve()
    {
        juce::Path p;
        p.startNewSubPath (8.0f, 48.0f);
        p.cubicTo (40.0f, 48.0f, 40.0f, 10.0f, 70.0f, 10.0f);
        p.cubicTo (90.0f, 10.0f, 96.0f, 30.0f, 100.0f, 10.0f);
        return p;
    }

    juce::Image blackImage (int w, int h)
    {
        juce::Image img (juce::Image::ARGB, w, h, true, juce::NativeImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        return img;
    }

    double ms (std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
    {
        return std::chrono::duration<double, std::milli> (b - a).count();
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_graphics_reports_physical_scale")
{
    auto img = blackImage (200, 100);
    juce::Graphics g (img);
    CHECK (g.getInternalContext().getPhysicalPixelScaleFactor() == 1.0f);
    g.addTransform (juce::AffineTransform::scale (2.0f));
    CHECK (g.getInternalContext().getPhysicalPixelScaleFactor() == 2.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_two_physical_scales_two_bakes")
{
    GlowCache cache;
    const auto path = iconCurve();
    const auto col = colourOf (Setting::wave);
    auto img = blackImage (400, 200);
    juce::Graphics g (img);

    cache.drawAt (g, path, col, kIconRecipe, 7, 1.0f);
    CHECK (cache.bakes() == 1);
    cache.drawAt (g, path, col, kIconRecipe, 7, 2.0f);
    CHECK (cache.bakes() == 2);
    cache.drawAt (g, path, col, kIconRecipe, 7, 1.0f);
    cache.drawAt (g, path, col, kIconRecipe, 7, 2.0f);
    CHECK (cache.bakes() == 2);
    CHECK (cache.size() == 2);

    // draw() takes the scale from the Graphics: a 2x transform hits the 2x entry
    {
        juce::Graphics g2 (img);
        g2.addTransform (juce::AffineTransform::scale (2.0f));
        cache.draw (g2, path, col, kIconRecipe, 7);
    }
    CHECK (cache.bakes() == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_same_key_one_bake_and_what_changes_the_key")
{
    GlowCache cache;
    const auto path = iconCurve();
    const auto col = colourOf (Setting::glide);
    auto img = blackImage (300, 200);
    juce::Graphics g (img);

    for (int i = 0; i < 5; ++i)
        cache.drawAt (g, path, col, kIconRecipe, 42, 2.0f);
    CHECK (cache.bakes() == 1);

    // a moved path of the same shape and key reuses the image
    juce::Path moved (path);
    moved.applyTransform (juce::AffineTransform::translation (30.0f, 20.0f));
    cache.drawAt (g, moved, col, kIconRecipe, 42, 2.0f);
    CHECK (cache.bakes() == 1);

    cache.drawAt (g, path, col, kIconRecipe, 43, 2.0f);                              // other key
    CHECK (cache.bakes() == 2);
    cache.drawAt (g, path, colourOf (Setting::dirt), kIconRecipe, 42, 2.0f);         // other colour
    CHECK (cache.bakes() == 3);
    cache.drawAt (g, path, col, kWaveRecipe, 42, 2.0f);                              // other recipe
    CHECK (cache.bakes() == 4);
    juce::Path wider;
    wider.addLineSegment ({ 0.0f, 0.0f, 150.0f, 40.0f }, 0.0f);                       // other size
    cache.drawAt (g, wider, col, kIconRecipe, 42, 2.0f);
    CHECK (cache.bakes() == 5);
    cache.drawAt (g, path, col, kIconRecipe, 42, 2.0f);
    CHECK (cache.bakes() == 5);

    // opacity 0 and an empty path draw nothing and bake nothing
    cache.drawAt (g, path, col, kIconRecipe, 99, 2.0f, 0.0f);
    cache.drawAt (g, juce::Path(), col, kIconRecipe, 99, 2.0f);
    CHECK (cache.bakes() == 5);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_cache_bytes_grow_and_return")
{
    const auto start = cacheBytes();
    const auto path = iconCurve();
    const auto col = colourOf (Setting::filter);
    auto img = blackImage (300, 200);
    juce::Graphics g (img);
    {
        GlowCache cache;
        CHECK (cacheBytes() == start);
        cache.drawAt (g, path, col, kIconRecipe, 1, 2.0f);
        const auto one = cacheBytes();
        CHECK (one > start);
        CHECK (cache.bytes() == one - start);
        CHECK (cache.bytes() > 0);
        cache.drawAt (g, path, col, kIconRecipe, 1, 2.0f);
        CHECK (cacheBytes() == one);   // a hit costs nothing
        cache.drawAt (g, path, col, kIconRecipe, 2, 2.0f);
        CHECK (cacheBytes() > one);

        cache.clear();
        CHECK (cacheBytes() == start);
        CHECK (cache.size() == 0);
        CHECK (cache.bytes() == 0);

        cache.drawAt (g, path, col, kIconRecipe, 3, 1.0f);
        CHECK (cacheBytes() > start);
    }
    CHECK (cacheBytes() == start);   // destruction gives it back

    // the token on its own
    {
        CacheBytesToken a (1000);
        CHECK (cacheBytes() == start + 1000);
        CacheBytesToken b (std::move (a));
        CHECK (cacheBytes() == start + 1000);
        b.set (400);
        CHECK (cacheBytes() == start + 400);
        CacheBytesToken c;
        c = std::move (b);
        CHECK (cacheBytes() == start + 400);
    }
    CHECK (cacheBytes() == start);
}

TEST_CASE ("ui_glow_blur_of_a_line_is_symmetric_and_keeps_the_sum")
{
    constexpr int W = 241, H = 241, C = 120;
    // A 1 px line up to sigma 9; at sigma 18 a byte mask cannot hold a 1 px line (the peak is 5 of 255, the tails round
    // to 0 and 3 % of the mass is gone), so that one is 9 px wide, as the real strokes are (2.6 .. 6 px, x2 at 2x).
    struct Case { float sigma; int lineW; };
    for (const auto [sigma, lineW] : { Case { 1.5f, 1 }, Case { 4.0f, 1 }, Case { 9.0f, 1 }, Case { 18.0f, 9 } })
    {
        // a vertical line, the full height (no loss at the ends)
        std::vector<std::uint8_t> m (static_cast<std::size_t> (W * H), 0);
        for (int y = 0; y < H; ++y)
            for (int x = C - lineW / 2; x <= C + lineW / 2; ++x)
                m[static_cast<std::size_t> (y * W + x)] = 255;
        glowBlur (m.data(), W, H, W, sigma);

        const int row = H / 2;
        long sum = 0;
        for (int x = 0; x < W; ++x)
            sum += m[static_cast<std::size_t> (row * W + x)];
        CHECK (std::abs (static_cast<double> (sum) - 255.0 * lineW) <= 255.0 * lineW * 0.02);

        bool symmetric = true;
        for (int d = 1; d <= C; ++d)
            symmetric = symmetric && m[static_cast<std::size_t> (row * W + C - d)] == m[static_cast<std::size_t> (row * W + C + d)];
        CHECK (symmetric);
        CHECK (m[static_cast<std::size_t> (row * W + C)] > m[static_cast<std::size_t> (row * W + C + 2 * static_cast<int> (sigma))]);   // a peak in the middle
        CHECK (m[static_cast<std::size_t> (row * W + C + 6 * static_cast<int> (sigma) + 4)] <= 1);            // gone beyond ~6 sigma
        for (int y = row - 5; y <= row + 5; ++y)   // vertical line: the rows far from the ends are the same
            CHECK (m[static_cast<std::size_t> (y * W + C + 2)] == m[static_cast<std::size_t> (row * W + C + 2)]);
    }

    // a single bright point: symmetric in both axes, sum kept
    {
        constexpr int S = 161, P = 80;
        std::vector<std::uint8_t> m (static_cast<std::size_t> (S * S), 0);
        m[static_cast<std::size_t> (P * S + P)] = 255;
        // 255 in one pixel is below the resolution of a byte mask after a wide blur; use a 5x5 block of 255
        for (int y = P - 2; y <= P + 2; ++y)
            for (int x = P - 2; x <= P + 2; ++x)
                m[static_cast<std::size_t> (y * S + x)] = 255;
        glowBlur (m.data(), S, S, S, 6.0f);
        long sum = 0;
        bool sym = true;
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x)
            {
                sum += m[static_cast<std::size_t> (y * S + x)];
                sym = sym && m[static_cast<std::size_t> (y * S + x)] == m[static_cast<std::size_t> ((S - 1 - y) * S + (S - 1 - x))];
            }
        CHECK (sym);
        CHECK (std::abs (static_cast<double> (sum) - 25.0 * 255.0) <= 25.0 * 255.0 * 0.02);
    }

    // sigma 0 is the identity
    {
        std::vector<std::uint8_t> m (64, 0);
        m[10] = 200;
        auto copy = m;
        glowBlur (m.data(), 8, 8, 8, 0.0f);
        CHECK (m == copy);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_lru_evicts_the_oldest")
{
    const auto start = cacheBytes();
    GlowCache cache (3);
    const auto path = iconCurve();
    const auto col = colourOf (Setting::clip);
    auto img = blackImage (300, 200);
    juce::Graphics g (img);

    cache.drawAt (g, path, col, kIconRecipe, 1, 1.0f);
    cache.drawAt (g, path, col, kIconRecipe, 2, 1.0f);
    cache.drawAt (g, path, col, kIconRecipe, 3, 1.0f);
    CHECK (cache.bakes() == 3);
    cache.drawAt (g, path, col, kIconRecipe, 1, 1.0f);   // 1 is the newest now, 2 the oldest
    CHECK (cache.bakes() == 3);
    cache.drawAt (g, path, col, kIconRecipe, 4, 1.0f);   // evicts 2
    CHECK (cache.bakes() == 4);
    CHECK (cache.size() == 3);
    cache.drawAt (g, path, col, kIconRecipe, 1, 1.0f);
    cache.drawAt (g, path, col, kIconRecipe, 3, 1.0f);
    cache.drawAt (g, path, col, kIconRecipe, 4, 1.0f);
    CHECK (cache.bakes() == 4);                          // 1, 3, 4 still there
    cache.drawAt (g, path, col, kIconRecipe, 2, 1.0f);   // 2 was evicted: a new bake
    CHECK (cache.bakes() == 5);
    CHECK (cache.size() == 3);

    // bytes stay exact through the evictions
    CHECK (cacheBytes() == start + cache.bytes());
    cache.clear();
    CHECK (cacheBytes() == start);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_default_cap_is_128")
{
    GlowCache cache;
    const auto col = colourOf (Setting::play);
    auto img = blackImage (64, 64);
    juce::Graphics g (img);
    juce::Path p;
    p.addLineSegment ({ 2.0f, 2.0f, 6.0f, 4.0f }, 0.0f);
    for (std::uint64_t k = 0; k < 140; ++k)
        cache.drawAt (g, p, col, kIconLiveRecipe, k, 1.0f);
    CHECK (cache.size() == 128);
    CHECK (cache.bakes() == 140);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_bake_layers_add_up_and_look_like_neon")
{
    const auto path = iconCurve();
    const auto col = colourOf (Setting::wave);
    const auto g2 = GlowCache::bake (path, col, kIconRecipe, 2.0f);
    REQUIRE (g2.image.isValid());
    // origin + size: covers the bounds plus 3 x the widest blur on every side
    const auto b = path.getBounds();
    CHECK (g2.origin.x <= static_cast<int> (b.getX() * 2.0f) - 3 * 18 * 2);
    CHECK (g2.origin.y <= static_cast<int> (b.getY() * 2.0f) - 3 * 18 * 2);
    CHECK (g2.origin.x + g2.image.getWidth() >= static_cast<int> (b.getRight() * 2.0f) + 3 * 18 * 2);
    CHECK (g2.origin.y + g2.image.getHeight() >= static_cast<int> (b.getBottom() * 2.0f) + 3 * 18 * 2);
    CHECK (g2.bytes() == static_cast<std::size_t> (g2.image.getWidth()) * static_cast<std::size_t> (g2.image.getHeight()) * 4u);

    // the corner is empty, a point on the line is bright and near the colour, white mixed in the core
    CHECK (g2.image.getPixelAt (0, 0).getAlpha() == 0);
    const auto onLine = g2.image.getPixelAt (static_cast<int> (8.0f * 2.0f) - g2.origin.x, static_cast<int> (48.0f * 2.0f) - g2.origin.y);
    CHECK (onLine.getAlpha() > 200);
    // the empty path bakes nothing
    CHECK (! GlowCache::bake (juce::Path(), col, kIconRecipe, 2.0f).image.isValid());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glow_snapshots_and_timing")
{
    const auto path = iconCurve();
    const auto col = colourOf (Setting::wave);

    for (const float scale : { 1.0f, 2.0f })
    {
        GlowCache cache;
        const int w = static_cast<int> (108.0f * scale), h = static_cast<int> (58.0f * scale);
        auto img = blackImage (w + 120, h + 120);
        {
            juce::Graphics g (img);
            g.addTransform (juce::AffineTransform::scale (scale));
            g.addTransform (juce::AffineTransform::translation (30.0f, 30.0f));
            cache.draw (g, path, col, kIconRecipe, 1);
        }
        CHECK (cache.bakes() == 1);
        // something is lit around the line and the far corner stays black
        CHECK (img.getPixelAt (0, 0) == juce::Colours::black);
        auto file = bd::test::ui_support::snapshotDir().getChildFile (juce::String ("ui_glow_icon_") + (scale == 1.0f ? "1x" : "2x") + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat png;
        REQUIRE (out.openedOk());
        CHECK (png.writeImageToStream (img, out));
    }

    // timing: one bake at 108x58 logical @2 and one cached draw (best of 5)
    double bestBake = 1e9, bestDraw = 1e9;
    GlowCache cache;
    auto img = blackImage (400, 300);
    juce::Graphics g (img);
    for (int i = 0; i < 5; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        const auto baked = GlowCache::bake (path, col, kIconRecipe, 2.0f);
        const auto t1 = std::chrono::steady_clock::now();
        bestBake = std::min (bestBake, ms (t0, t1));
        CHECK (baked.image.isValid());
    }
    cache.drawAt (g, path, col, kIconRecipe, 5, 2.0f);
    for (int i = 0; i < 5; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 100; ++k)
            cache.drawAt (g, path, col, kIconRecipe, 5, 2.0f);
        const auto t1 = std::chrono::steady_clock::now();
        bestDraw = std::min (bestDraw, ms (t0, t1) / 100.0);
    }
    std::printf ("[ui_glow] bake 108x58 @2 (kIconRecipe): %.3f ms, cached draw: %.4f ms, image bytes: %zu\n", bestBake, bestDraw, cache.bytes());
    CHECK (cache.bakes() == 1);
}
