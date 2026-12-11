// The blur of the glow (glowBlur) against the first version of it, kept here as the reference: the 3-pass box blur with a
// divide per pixel and the columns blurred one by one. Every faster version must give the same bytes (tag [glowblur]).
#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "plugin/ui/Glow.h"

using bd::plugin::ui::glowBlur;
using bd::plugin::ui::glowBoxRadii;

namespace
{
// ---- the reference: the code of Glow.cpp before the speed-ups ----

void refBox1d (const std::uint8_t* in, std::uint8_t* out, int n, int r)
{
    if (r <= 0)
    {
        std::copy (in, in + n, out);
        return;
    }
    const std::uint32_t win = static_cast<std::uint32_t> (2 * r + 1), half = win / 2;
    std::uint32_t sum = 0;
    for (int i = 0; i <= std::min (r, n - 1); ++i)
        sum += in[i];
    for (int x = 0; x < n; ++x)
    {
        out[x] = static_cast<std::uint8_t> ((sum + half) / win);
        const int add = x + r + 1, sub = x - r;
        if (add < n)
            sum += in[add];
        if (sub >= 0)
            sum -= in[sub];
    }
}

void refBlurLine (std::uint8_t* line, std::uint8_t* tmp, int n, const std::array<int, 3>& rad)
{
    refBox1d (line, tmp, n, rad[0]);
    refBox1d (tmp, line, n, rad[1]);
    refBox1d (line, tmp, n, rad[2]);
    std::copy (tmp, tmp + n, line);
}

void refGlowBlur (std::uint8_t* mask, int w, int h, int stride, float sigma)
{
    const auto rad = glowBoxRadii (sigma);
    if (rad[0] + rad[1] + rad[2] == 0 || w <= 0 || h <= 0)
        return;

    std::vector<std::uint8_t> a (static_cast<std::size_t> (std::max (w, h))), b (a.size());

    for (int y = 0; y < h; ++y)
    {
        auto* row = mask + static_cast<std::ptrdiff_t> (y) * stride;
        if (std::all_of (row, row + w, [] (std::uint8_t v) { return v == 0; }))
            continue;
        refBlurLine (row, b.data(), w, rad);
    }
    for (int x = 0; x < w; ++x)
    {
        std::uint8_t any = 0;
        for (int y = 0; y < h; ++y)
        {
            a[static_cast<std::size_t> (y)] = mask[static_cast<std::ptrdiff_t> (y) * stride + x];
            any |= a[static_cast<std::size_t> (y)];
        }
        if (any == 0)
            continue;
        refBlurLine (a.data(), b.data(), h, rad);
        for (int y = 0; y < h; ++y)
            mask[static_cast<std::ptrdiff_t> (y) * stride + x] = a[static_cast<std::size_t> (y)];
    }
}

// A random mask: `fill` per cent of the pixels set, some of them full 255 (like a stroke), some rows left empty.
// The padding after each row (stride > w) holds a marker that the blur must not touch.
struct Mask
{
    int w, h, stride;
    std::vector<std::uint8_t> px;
};

Mask randomMask (std::mt19937& rng, int w, int h, int pad, int fill)
{
    Mask m { w, h, w + pad, {} };
    m.px.assign (static_cast<std::size_t> (m.stride) * static_cast<std::size_t> (h), 0xA5);
    for (int y = 0; y < h; ++y)
    {
        const bool empty = rng() % 4 == 0;
        for (int x = 0; x < w; ++x)
        {
            std::uint8_t v = 0;
            if (! empty && static_cast<int> (rng() % 100) < fill)
                v = (rng() % 3 == 0) ? 255 : static_cast<std::uint8_t> (rng() % 256);
            m.px[static_cast<std::size_t> (y) * static_cast<std::size_t> (m.stride) + static_cast<std::size_t> (x)] = v;
        }
    }
    return m;
}
}   // namespace

TEST_CASE ("ui_glowblur_same_bytes_as_the_reference_on_random_masks", "[glowblur]")
{
    std::mt19937 rng (20241210u);
    // the box radii of the three passes reach 0..20 for these sigmas (checked below)
    int maxRadius = 0;
    int checked = 0;
    const int sizes[][2] = { { 1, 1 }, { 3, 2 }, { 7, 300 }, { 300, 7 }, { 17, 19 }, { 64, 64 }, { 129, 65 }, { 40, 120 }, { 211, 97 } };
    for (const auto& s : sizes)
        for (float sigma = 0.0f; sigma <= 24.0f; sigma += 0.75f)
        {
            const auto rad = glowBoxRadii (sigma);
            for (int r : rad)
                maxRadius = std::max (maxRadius, r);
            for (int fill : { 2, 30, 100 })
            {
                const int pad = (checked % 3) * 5;
                auto a = randomMask (rng, s[0], s[1], pad, fill);
                auto b = a;
                refGlowBlur (a.px.data(), a.w, a.h, a.stride, sigma);
                glowBlur (b.px.data(), b.w, b.h, b.stride, sigma);
                REQUIRE (a.px == b.px);   // the whole buffer, the padding included
                ++checked;
            }
        }
    CHECK (maxRadius >= 20);
    CHECK (checked > 400);
}

TEST_CASE ("ui_glowblur_same_bytes_on_a_stroke_and_on_the_corners", "[glowblur]")
{
    // a one pixel line, a full block and the four corners: the edges of the window (zero outside)
    const int w = 90, h = 70;
    for (float sigma : { 0.2f, 0.5f, 1.5f, 4.0f, 7.0f, 14.0f, 21.0f })
    {
        Mask m { w, h, w, std::vector<std::uint8_t> (static_cast<std::size_t> (w * h), 0) };
        for (int x = 0; x < w; ++x)
            m.px[static_cast<std::size_t> (35 * w + x)] = 255;
        for (int y = 10; y < 25; ++y)
            for (int x = 60; x < 80; ++x)
                m.px[static_cast<std::size_t> (y * w + x)] = 255;
        for (int c : { 0, w - 1, (h - 1) * w, h * w - 1 })
            m.px[static_cast<std::size_t> (c)] = 255;
        auto a = m, b = m;
        refGlowBlur (a.px.data(), w, h, w, sigma);
        glowBlur (b.px.data(), w, h, w, sigma);
        REQUIRE (a.px == b.px);
    }
}

TEST_CASE ("ui_glowblur_empty_and_flat_masks", "[glowblur]")
{
    for (int v : { 0, 1, 255 })
    {
        Mask m { 50, 40, 50, std::vector<std::uint8_t> (2000, static_cast<std::uint8_t> (v)) };
        auto a = m, b = m;
        refGlowBlur (a.px.data(), 50, 40, 50, 6.0f);
        glowBlur (b.px.data(), 50, 40, 50, 6.0f);
        REQUIRE (a.px == b.px);
    }
}

TEST_CASE ("ui_glowblur_same_bytes_with_a_window_wider_than_255", "[glowblur]")
{
    // sigma 100 and more: the box is 255 and wider (the faster divide is for narrower windows only), and wider than the mask
    std::mt19937 rng (7u);
    for (float sigma : { 100.0f, 150.0f, 170.0f, 260.0f })
        for (const auto& s : { std::pair { 40, 30 }, std::pair { 600, 20 }, std::pair { 20, 600 } })
        {
            auto a = randomMask (rng, s.first, s.second, 3, 40);
            auto b = a;
            refGlowBlur (a.px.data(), a.w, a.h, a.stride, sigma);
            glowBlur (b.px.data(), b.w, b.h, b.stride, sigma);
            REQUIRE (a.px == b.px);
        }
}
