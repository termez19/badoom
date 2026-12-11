#include "plugin/ui/Glow.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    std::atomic<std::size_t>& counter() noexcept
    {
        static std::atomic<std::size_t> c { 0 };
        return c;
    }

    // Where the image of a path sits: physical pixel origin and size. Margin = 3 x the widest blur plus half the
    // widest stroke (the Gaussian is 3 sigma = 1.5 blur wide, the 3 box passes stay inside).
    struct Layout
    {
        int ox, oy, w, h, margin;
    };

    Layout layoutOf (const juce::Path& path, const GlowRecipe& r, float scale) noexcept
    {
        float maxBlur = 0.0f, maxW = 0.0f;
        for (int i = 0; i < r.n; ++i)
        {
            maxBlur = std::max (maxBlur, r.l[static_cast<std::size_t> (i)].blur);
            maxW = std::max (maxW, r.l[static_cast<std::size_t> (i)].strokeW);
        }
        const int m = static_cast<int> (std::ceil (3.0f * maxBlur * scale + 0.5f * maxW * scale)) + 2;
        const auto b = path.getBounds();
        const int x0 = static_cast<int> (std::floor (b.getX() * scale));
        const int y0 = static_cast<int> (std::floor (b.getY() * scale));
        const int x1 = static_cast<int> (std::ceil (b.getRight() * scale));
        const int y1 = static_cast<int> (std::ceil (b.getBottom() * scale));
        return { x0 - m, y0 - m, x1 - x0 + 2 * m, y1 - y0 + 2 * m, m };
    }

    std::uint64_t hashRecipe (const GlowRecipe& r) noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        const auto mix = [&h] (std::uint32_t v) { h = (h ^ v) * 1099511628211ull; };
        mix (static_cast<std::uint32_t> (r.n));
        for (int i = 0; i < r.n; ++i)
        {
            const auto& l = r.l[static_cast<std::size_t> (i)];
            mix (std::bit_cast<std::uint32_t> (l.blur));
            mix (std::bit_cast<std::uint32_t> (l.strokeW));
            mix (std::bit_cast<std::uint32_t> (l.alpha));
            mix (std::bit_cast<std::uint32_t> (l.white));
        }
        return h;
    }

    // The blur works on kLanes neighbouring lines at once: a tile keeps element i of line l at [i * kLanes + l], so one step
    // of the sliding window is the same add, subtract and divide on kLanes bytes in a row (the compiler makes vector code of
    // it) and the memory is read in order whether the lines are rows or columns.
    constexpr int kLanes = 16;

    // (sum + half) / win. Without a divide: x * ceil (2^32 / win) >> 32 is exact while x * win < 2^32 (x <= 255 * win + half,
    // so win <= 255 is enough; checked for every win and x). Wider windows (a huge sigma) keep the divide.
    template <bool Fast>
    inline std::uint8_t divWin (std::uint32_t sum, std::uint32_t half, std::uint32_t win, std::uint64_t mul) noexcept
    {
        const std::uint32_t x = sum + half;
        if constexpr (Fast)
            return static_cast<std::uint8_t> ((static_cast<std::uint64_t> (x) * mul) >> 32);
        else
            return static_cast<std::uint8_t> (x / win);
    }

    // One box blur of radius r over the n steps of a tile (zero outside), rounded. in and out must not overlap.
    template <bool Fast>
    void boxLanesT (const std::uint8_t* in, std::uint8_t* out, int n, int r) noexcept
    {
        const std::uint32_t win = static_cast<std::uint32_t> (2 * r + 1), half = win / 2;
        const std::uint64_t mul = Fast ? ((1ull << 32) + win - 1) / win : 0ull;
        std::uint32_t sum[kLanes] = {};
        for (int i = 0; i <= std::min (r, n - 1); ++i)
            for (int l = 0; l < kLanes; ++l)
                sum[l] += in[i * kLanes + l];
        for (int x = 0; x < n; ++x)
        {
            for (int l = 0; l < kLanes; ++l)
                out[x * kLanes + l] = divWin<Fast> (sum[l], half, win, mul);
            const int add = x + r + 1, sub = x - r;
            if (add < n)
                for (int l = 0; l < kLanes; ++l)
                    sum[l] += in[add * kLanes + l];
            if (sub >= 0)
                for (int l = 0; l < kLanes; ++l)
                    sum[l] -= in[sub * kLanes + l];
        }
    }

    void boxLanes (const std::uint8_t* in, std::uint8_t* out, int n, int r) noexcept
    {
        if (r <= 0)
            std::copy (in, in + static_cast<std::ptrdiff_t> (n) * kLanes, out);
        else if (2 * r + 1 <= 255)
            boxLanesT<true> (in, out, n, r);
        else
            boxLanesT<false> (in, out, n, r);
    }

    // The three passes over a tile of n steps, ping-pong between a and b; the result ends in b. Only the steps that can
    // change are blurred: from the first non-empty step minus the three radii to the last plus the three radii (a box
    // blur of zeros is zero, so the rest stays as it is). Returns that span [from, to) of steps, {0, 0} for an empty tile.
    struct Span
    {
        int from, to;
    };

    Span blurTile (std::uint8_t* a, std::uint8_t* b, int n, const std::array<int, 3>& rad) noexcept
    {
        static_assert (kLanes == 16);
        const auto empty = [a] (int i)
        {
            std::uint64_t x[2];
            std::memcpy (x, a + static_cast<std::ptrdiff_t> (i) * kLanes, sizeof x);
            return (x[0] | x[1]) == 0;
        };
        int lo = 0, hi = n - 1;
        while (lo < n && empty (lo))
            ++lo;
        if (lo == n)
            return { 0, 0 };
        while (empty (hi))
            --hi;
        const int reach = rad[0] + rad[1] + rad[2];
        const int from = std::max (0, lo - reach), to = std::min (n, hi + 1 + reach);
        auto* sa = a + static_cast<std::ptrdiff_t> (from) * kLanes;
        auto* sb = b + static_cast<std::ptrdiff_t> (from) * kLanes;
        boxLanes (sa, sb, to - from, rad[0]);
        boxLanes (sb, sa, to - from, rad[1]);
        boxLanes (sa, sb, to - from, rad[2]);
        return { from, to };
    }

    // Premultiplied add of one layer into the ARGB image: coverage 0..255 of the layer -> channels.
    struct Lut
    {
        std::array<std::uint8_t, 256> a, r, g, b;

        Lut (juce::Colour c, float alpha)
        {
            const float f = alpha * c.getFloatAlpha();
            for (int v = 0; v < 256; ++v)
            {
                const float k = f * static_cast<float> (v) / 255.0f;
                const auto q = [k] (float ch) { return static_cast<std::uint8_t> (std::clamp (std::lround (k * ch), 0l, 255l)); };
                const auto i = static_cast<std::size_t> (v);
                a[i] = q (255.0f);
                r[i] = q (static_cast<float> (c.getRed()));
                g[i] = q (static_cast<float> (c.getGreen()));
                b[i] = q (static_cast<float> (c.getBlue()));
            }
        }
    };

    inline std::uint8_t sat (int v) noexcept
    {
        return static_cast<std::uint8_t> (v > 255 ? 255 : v);
    }
}

// ---- cacheBytes -----------------------------------------------------------------------------------------------

std::size_t cacheBytes() noexcept
{
    return counter().load (std::memory_order_relaxed);
}

CacheBytesToken::CacheBytesToken (std::size_t bytes) noexcept : held (bytes)
{
    counter().fetch_add (held, std::memory_order_relaxed);
}

CacheBytesToken::CacheBytesToken (CacheBytesToken&& o) noexcept : held (o.held)
{
    o.held = 0;
}

CacheBytesToken& CacheBytesToken::operator= (CacheBytesToken&& o) noexcept
{
    if (this != &o)
    {
        set (0);
        held = o.held;
        o.held = 0;
    }
    return *this;
}

CacheBytesToken::~CacheBytesToken()
{
    counter().fetch_sub (held, std::memory_order_relaxed);
}

void CacheBytesToken::set (std::size_t bytes) noexcept
{
    if (bytes >= held)
        counter().fetch_add (bytes - held, std::memory_order_relaxed);
    else
        counter().fetch_sub (held - bytes, std::memory_order_relaxed);
    held = bytes;
}

// ---- blur -----------------------------------------------------------------------------------------------------

std::array<int, 3> glowBoxRadii (float sigma) noexcept
{
    if (! (sigma >= 0.3f))
        return { 0, 0, 0 };
    constexpr float n = 3.0f;
    const float s2 = sigma * sigma;
    int wl = static_cast<int> (std::floor (std::sqrt (12.0f * s2 / n + 1.0f)));
    if (wl % 2 == 0)
        --wl;
    wl = std::max (wl, 1);
    const int wu = wl + 2;
    const float wlf = static_cast<float> (wl);
    const int m = static_cast<int> (std::lround ((12.0f * s2 - n * wlf * wlf - 4.0f * n * wlf - 3.0f * n) / (-4.0f * wlf - 4.0f)));
    std::array<int, 3> out {};
    for (int i = 0; i < 3; ++i)
        out[static_cast<std::size_t> (i)] = ((i < m ? wl : wu) - 1) / 2;
    return out;
}

void glowBlur (std::uint8_t* mask, int w, int h, int stride, float sigma)
{
    const auto rad = glowBoxRadii (sigma);
    if (rad[0] + rad[1] + rad[2] == 0 || w <= 0 || h <= 0)
        return;

    const auto lanes = static_cast<std::size_t> (kLanes);
    std::vector<std::uint8_t> a (static_cast<std::size_t> (std::max (w, h)) * lanes), b (a.size());
    const auto at = [mask, stride] (int y, int x) { return mask + static_cast<std::ptrdiff_t> (y) * stride + x; };

    // Rows, kLanes at a time: the tile holds them transposed. A tile of empty rows stays empty.
    for (int y0 = 0; y0 < h; y0 += kLanes)
    {
        const int hb = std::min (kLanes, h - y0);
        for (int l = 0; l < kLanes; ++l)
        {
            if (l < hb)
            {
                const auto* s = at (y0 + l, 0);
                for (int i = 0; i < w; ++i)
                    a[static_cast<std::size_t> (i) * lanes + static_cast<std::size_t> (l)] = s[i];
            }
            else
                for (int i = 0; i < w; ++i)
                    a[static_cast<std::size_t> (i) * lanes + static_cast<std::size_t> (l)] = 0;
        }
        const auto span = blurTile (a.data(), b.data(), w, rad);
        for (int l = 0; l < hb; ++l)
        {
            auto* d = at (y0 + l, 0);
            for (int i = span.from; i < span.to; ++i)
                d[i] = b[static_cast<std::size_t> (i) * lanes + static_cast<std::size_t> (l)];
        }
    }

    // Columns, kLanes at a time: a tile is kLanes neighbouring columns, so the lines are read in order.
    for (int x0 = 0; x0 < w; x0 += kLanes)
    {
        const int wb = std::min (kLanes, w - x0);
        for (int y = 0; y < h; ++y)
        {
            auto* d = &a[static_cast<std::size_t> (y) * lanes];
            const auto* s = at (y, x0);
            std::copy (s, s + wb, d);
            std::fill (d + wb, d + kLanes, std::uint8_t { 0 });
        }
        const auto span = blurTile (a.data(), b.data(), h, rad);
        for (int y = span.from; y < span.to; ++y)
        {
            const auto* s = &b[static_cast<std::size_t> (y) * lanes];
            std::copy (s, s + wb, at (y, x0));
        }
    }
}

// ---- bake -----------------------------------------------------------------------------------------------------

std::size_t GlowImage::bytes() const noexcept
{
    return image.isValid() ? static_cast<std::size_t> (image.getWidth()) * static_cast<std::size_t> (image.getHeight()) * 4u : 0u;
}

GlowImage GlowCache::bake (const juce::Path& path, juce::Colour c, const GlowRecipe& r, float scale)
{
    GlowImage out;
    out.scale = scale;
    if (path.isEmpty() || r.n <= 0 || ! (scale > 0.0f))
        return out;

    const auto lay = layoutOf (path, r, scale);
    out.origin = { lay.ox, lay.oy };
    out.image = juce::Image (juce::Image::ARGB, lay.w, lay.h, true, juce::NativeImageType());

    const auto toMask = juce::AffineTransform::scale (scale).translated (static_cast<float> (-lay.ox), static_cast<float> (-lay.oy));
    juce::Path placed (path);
    placed.applyTransform (toMask);

    juce::Image sharp (juce::Image::SingleChannel, lay.w, lay.h, true, juce::SoftwareImageType());
    juce::Image soft (juce::Image::SingleChannel, lay.w, lay.h, true, juce::SoftwareImageType());
    juce::Image::BitmapData dst (out.image, juce::Image::BitmapData::readWrite);

    for (int i = 0; i < r.n; ++i)
    {
        const auto& layer = r.l[static_cast<std::size_t> (i)];
        const auto colour = layer.white > 0.0f ? mixWhite (c, layer.white) : c;
        const Lut lut (colour, layer.alpha);

        sharp.clear (sharp.getBounds());   // the images are reused for the next layer
        {
            juce::Graphics g (sharp);
            g.setColour (juce::Colours::white);
            g.strokePath (placed, juce::PathStrokeType (layer.strokeW * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const bool blurred = layer.blur > 0.0f;
        {
            juce::Image::BitmapData sd (sharp, juce::Image::BitmapData::readOnly);
            if (blurred)
            {
                juce::Image::BitmapData bd (soft, juce::Image::BitmapData::readWrite);
                for (int y = 0; y < lay.h; ++y)
                    std::copy (sd.getLinePointer (y), sd.getLinePointer (y) + lay.w, bd.getLinePointer (y));
                glowBlur (bd.data, lay.w, lay.h, bd.lineStride, 0.5f * layer.blur * scale);
            }
            juce::Image::BitmapData bd (soft, juce::Image::BitmapData::readOnly);

            for (int y = 0; y < lay.h; ++y)
            {
                const auto* s0 = sd.getLinePointer (y);
                const auto* s1 = bd.getLinePointer (y);
                auto* px = reinterpret_cast<juce::PixelARGB*> (dst.getLinePointer (y));
                for (int x = 0; x < lay.w; ++x)
                {
                    const int v = std::min (255, static_cast<int> (s0[x]) + (blurred ? static_cast<int> (s1[x]) : 0));
                    if (v == 0)
                        continue;
                    const auto vi = static_cast<std::size_t> (v);
                    px[x].setARGB (sat (px[x].getAlpha() + lut.a[vi]), sat (px[x].getRed() + lut.r[vi]),
                                   sat (px[x].getGreen() + lut.g[vi]), sat (px[x].getBlue() + lut.b[vi]));
                }
            }
        }
    }
    return out;
}

// ---- cache ----------------------------------------------------------------------------------------------------

GlowCache::GlowCache (std::size_t maxEntries) : maxCount (std::max<std::size_t> (1, maxEntries)) {}

GlowCache::~GlowCache() = default;

void GlowCache::clear()
{
    entries.clear();   // the tokens give the bytes back
    held = 0;
}

void GlowCache::draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, float opacity)
{
    drawAt (g, path, c, r, key, g.getInternalContext().getPhysicalPixelScaleFactor(), opacity);
}

void GlowCache::drawAt (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, float scale, float opacity)
{
    if (path.isEmpty() || r.n <= 0 || ! (scale > 0.0f) || ! (opacity > 0.0f))
        return;

    const auto lay = layoutOf (path, r, scale);
    const auto recipeHash = hashRecipe (r);
    const int scaleMilli = static_cast<int> (std::lround (scale * 1000.0f));
    const auto argb = c.getARGB();

    Entry* hit = nullptr;
    for (auto& e : entries)
        if (e.key == key && e.recipe == recipeHash && e.argb == argb && e.scaleMilli == scaleMilli && e.w == lay.w && e.h == lay.h)
        {
            hit = &e;
            break;
        }

    if (hit == nullptr)
    {
        Entry e;
        e.key = key;
        e.recipe = recipeHash;
        e.argb = argb;
        e.scaleMilli = scaleMilli;
        e.w = lay.w;
        e.h = lay.h;
        e.img = bake (path, c, r, scale);
        ++bakeCount;
        if (! e.img.image.isValid())
            return;
        if (entries.size() >= maxCount)
        {
            auto oldest = std::min_element (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b) { return a.stamp < b.stamp; });
            held -= oldest->token.bytes();
            if (&*oldest != &entries.back())
                *oldest = std::move (entries.back());
            entries.pop_back();
        }
        e.token = CacheBytesToken (e.img.bytes());
        held += e.token.bytes();
        entries.push_back (std::move (e));
        hit = &entries.back();
    }
    hit->stamp = ++clock;

    const juce::Graphics::ScopedSaveState state (g);
    g.setOpacity (std::min (opacity, 1.0f));
    g.drawImageTransformed (hit->img.image, juce::AffineTransform::scale (1.0f / scale).translated (static_cast<float> (lay.ox) / scale, static_cast<float> (lay.oy) / scale), false);
}

// ---- GlowSlot -------------------------------------------------------------------------------------------------------

void GlowSlot::draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, int recipeId)
{
    if (path.isEmpty())
        return;
    const float scale = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
    const int milli = juce::roundToInt (scale * 1000.0f);
    if (! valid_ || key != key_ || c.getARGB() != argb_ || milli != scaleMilli_ || recipeId != recipeId_)
    {
        img_ = GlowCache::bake (path, c, r, scale);
        key_ = key;
        argb_ = c.getARGB();
        scaleMilli_ = milli;
        recipeId_ = recipeId;
        valid_ = img_.image.isValid();
        token_.set (img_.bytes());
        ++bakes_;
    }
    if (! valid_)
        return;
    g.drawImageTransformed (img_.image,
                            juce::AffineTransform::scale (1.0f / scale).translated (static_cast<float> (img_.origin.x) / scale,
                                                                                   static_cast<float> (img_.origin.y) / scale),
                            false);
}

void drawNeon (juce::Graphics& g, GlowCache& cache, const juce::Path& path, juce::Colour c, bool live, bool off, float alpha,
               std::uint64_t key)
{
    if (path.isEmpty())
        return;
    if (off)   // S:1670: a plain grey line
    {
        g.setColour (juce::Colour (0xff5a5a5a));
        g.strokePath (path, juce::PathStrokeType (1.0f));
        return;
    }
    cache.draw (g, path, c, live ? kIconLiveRecipe : kIconRecipe, key, alpha);
}

} // namespace bd::plugin::ui
