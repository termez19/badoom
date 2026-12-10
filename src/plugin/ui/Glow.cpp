#include "plugin/ui/Glow.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>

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

    // One box blur of radius r over n bytes (zero outside), rounded. in and out must not overlap.
    void box1d (const std::uint8_t* in, std::uint8_t* out, int n, int r) noexcept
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

    // The three passes in ping-pong between line and tmp (both n bytes); the result ends in line.
    void blurLine (std::uint8_t* line, std::uint8_t* tmp, int n, const std::array<int, 3>& rad) noexcept
    {
        box1d (line, tmp, n, rad[0]);
        box1d (tmp, line, n, rad[1]);
        box1d (line, tmp, n, rad[2]);
        std::copy (tmp, tmp + n, line);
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

    std::vector<std::uint8_t> a (static_cast<std::size_t> (std::max (w, h))), b (a.size());

    for (int y = 0; y < h; ++y)
    {
        auto* row = mask + static_cast<std::ptrdiff_t> (y) * stride;
        if (std::all_of (row, row + w, [] (std::uint8_t v) { return v == 0; }))
            continue;
        blurLine (row, b.data(), w, rad);
    }

    // Columns: gather, blur, scatter. Neighbouring columns share the cache lines of the gather.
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
        blurLine (a.data(), b.data(), h, rad);
        for (int y = 0; y < h; ++y)
            mask[static_cast<std::ptrdiff_t> (y) * stride + x] = a[static_cast<std::size_t> (y)];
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

} // namespace bd::plugin::ui
