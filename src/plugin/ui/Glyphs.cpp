#include "plugin/ui/Glyphs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "core/ui_math.h"

namespace bd::plugin::ui
{

namespace
{
    // ---- the shapes the page keeps as svg path strings -------------------------------------------------------------

    constexpr const char* kPlayPaths[]  = { "M2 12H9V2H12V12H24", "M2 12H5V2H21V12H24" };                                     // S:1267 trigger, note
    constexpr const char* kWavePaths[]  = { "M1 7C5 0 9 0 13 7S21 14 25 7", "M1 7L7 1L19 13L25 7", "M2 2L12 12V2L22 12V2",
                                            "M1 2H7V12H13V2H19V12H25" };                                                     // S:1180
    constexpr const char* kGlidePaths[] = { "M1 11H10M16 3H25", "M1 11H4C7 11 8 3 12 3H14C18 3 18 11 22 11H25", "M1 12C9 12 8 2 25 2" };   // S:1265
    // LAYER: the glyph of the mockup B1-G (A, "hit and noise tail": a spike, then noise dying away). The page has no LAYER.
    constexpr const char* kLayerPath = "M1 7H3L4 1L5.2 13L6.4 3.5L7.6 10.5L9 5L10.5 9.3L12.2 6L14 8.6L16 6.5L18.5 7.8H25";
    constexpr const char* kButtonPaths[] = {
        "M1 7H25M4.5 3.5V10.5M12.5 3.5V10.5M20.5 3.5V10.5",                                   // snap  S:282
        "M6 1L1.5 5L6 9M1.5 5H15Q24 5 24 12",                                                  // undo  S:283
        "M20 1L24.5 5L20 9M24.5 5H11Q2 5 2 12",                                                // redo  S:284
        "M8 1.5L19 7L8 12.5Z",                                                                 // play  S:285
        "M9.5 4.5Q9.5 1.5 13 1.5Q16.5 1.5 16.5 4.5Q16.5 6.5 13 8V9.5M13 12.3V12.6",             // help  S:286
    };

    int clampInt (int v, int lo, int hi) noexcept { return std::min (std::max (v, lo), hi); }

    // JS toFixed(1) of a coordinate: the page writes its paths with one decimal (S:1441, 1515, 1520, 1528).
    float r1 (double v) noexcept { return static_cast<float> (std::round (v * 10.0) / 10.0); }

    // ---- hashing of the value keys ---------------------------------------------------------------------------------

    struct Hasher
    {
        std::uint64_t h = 1469598103934665603ull;

        Hasher& add (std::uint64_t v) noexcept
        {
            for (int i = 0; i < 8; ++i)
            {
                h ^= (v >> (8 * i)) & 0xffu;
                h *= 1099511628211ull;
            }
            return *this;
        }

        Hasher& addInt (long long v) noexcept { return add (static_cast<std::uint64_t> (v)); }
        Hasher& addVal (double v) noexcept { return addInt (std::llround (v * 10000.0)); }   // 1e-4: float jitter of a parameter is one key
    };

    // ---- the neon of an icon: CSS drop-shadow(0 0 3px c) drop-shadow(0 0 8px c at 70 %) (S:94-97). A CSS blur length is the
    // standard deviation, the recipe's blur is the canvas shadowBlur = twice that (see Glow.h).
    constexpr GlowRecipe iconGlow (float strokeW) noexcept
    {
        return { { { { 16.0f, strokeW, 0.7f, 0.0f }, { 6.0f, strokeW, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
    }
    constexpr GlowRecipe kIconCss = iconGlow (1.6f);
    constexpr GlowRecipe kCharCss = iconGlow (1.3f);

    // The dirt icon burns with the amount (S:1457): drop-shadow(0 0 (1.5 + 2.5a)px dirt) drop-shadow(0 0 (4 + 12a)px dirt at .45 + .55a).
    GlowRecipe dirtGlow (double a) noexcept
    {
        const auto f = static_cast<float> (a);
        return { { { { 2.0f * (4.0f + 12.0f * f), 1.6f, 0.45f + 0.55f * f, 0.0f }, { 2.0f * (1.5f + 2.5f * f), 1.6f, 1.0f, 0.0f },
                      { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
    }

    // ---- the caches ------------------------------------------------------------------------------------------------

    class Store final : private juce::DeletedAtShutdown
    {
    public:
        Store() = default;
        ~Store() override { clearSingletonInstance(); }

        struct PathEntry
        {
            std::uint64_t key = 0, stamp = 0;
            juce::Path path;
        };

        static constexpr std::size_t kMaxPaths = 96;
        static constexpr std::size_t kMaxGlows = 64;   // a dirt glow at 2x is up to ~1 MB: 64 images stay under ~64 MB, a lit row is ~20

        // The cached path for `key`, built by `make` on a miss. The reference is valid until the next call.
        template <typename Make>
        const juce::Path& path (std::uint64_t key, Make&& make)
        {
            for (auto& e : paths)
                if (e.key == key)
                {
                    e.stamp = ++clock;
                    return e.path;
                }
            ++builds;
            if (paths.size() >= kMaxPaths)
            {
                auto oldest = std::min_element (paths.begin(), paths.end(), [] (const PathEntry& a, const PathEntry& b) { return a.stamp < b.stamp; });
                *oldest = PathEntry {};
                if (&*oldest != &paths.back())
                    *oldest = std::move (paths.back());
                paths.pop_back();
            }
            PathEntry e;
            e.key = key;
            e.stamp = ++clock;
            e.path = make();
            paths.push_back (std::move (e));
            return paths.back().path;
        }

        GlowCache glow { kMaxGlows };
        std::vector<PathEntry> paths;
        std::uint64_t clock = 0;
        int builds = 0;

        JUCE_DECLARE_SINGLETON_INLINE (Store, false)
    };

    Store& store() { return *Store::getInstance(); }

    // ---- paths -----------------------------------------------------------------------------------------------------

    const juce::Path& staticPath (const char* svg)
    {
        // The constant shapes: parsed once, never freed (a handful of tiny paths).
        static std::vector<std::pair<const char*, juce::Path>> list;
        for (auto& [k, p] : list)
            if (k == svg)
                return p;
        list.emplace_back (svg, juce::Drawable::parseSVGPath (svg));
        return list.back().second;
    }

    enum Kind : int { kPlay, kWave, kGlide, kDirt, kFilter, kWide, kClip, kLayer, kButton, kChar };

    // S:1437-1441 glyph0: the dirt on a sine as a polyline, w x h viewBox.
    juce::Path dirtPath (const dirt::DirtParams& p, float w, float h)
    {
        const auto y = uimath::dirtGlyph (p, 72);
        const double a = uimath::glyphScale (h);
        juce::Path path;
        const int n = static_cast<int> (y.size()) - 1;
        for (int j = 0; j <= n; ++j)
        {
            const float px = r1 (1.0 + static_cast<double> (j) / n * (w - 2.0f));
            const float py = r1 (h / 2.0 - y[static_cast<std::size_t> (j)] * a);
            if (j == 0)
                path.startNewSubPath (px, py);
            else
                path.lineTo (px, py);
        }
        return path;
    }

    dirt::DirtParams dirtParamsOf (double amount, int character, const dirt::Fine& f)
    {
        dirt::DirtParams p;
        p.amount = std::clamp (amount, 0.0, 1.0);
        p.character = static_cast<dirt::Character> (clampInt (character, 0, dirt::kCharacterCount - 1));
        p.tone = std::clamp (f.tone, -1.0, 1.0);
        p.bite = std::clamp (f.bite, 0.0, 1.0);
        p.bias = std::clamp (f.bias, 0.0, 1.0);
        p.breakup = std::clamp (f.breakup, 0.0, 1.0);
        p.sub = std::clamp (f.sub, 0.0, 1.0);
        return p;
    }

    Hasher dirtKey (Kind k, const dirt::DirtParams& p)
    {
        return Hasher {}.addInt (k).addVal (p.amount).addInt (static_cast<int> (p.character))
            .addVal (p.tone).addVal (p.bite).addVal (p.bias).addVal (p.breakup).addVal (p.sub);
    }

    // S:1512-1516 filterGlyph: the real response curve, 20 Hz to 20 kHz, 41 points. The page's call passes no keepSub.
    juce::Path filterPath (double amount, int slope, double res)
    {
        constexpr int N = 41;
        std::vector<double> freqs (N);
        for (int i = 0; i < N; ++i)
            freqs[static_cast<std::size_t> (i)] = 20.0 * std::pow (1000.0, static_cast<double> (i) / 40.0);   // S:1511 FQ

        master::MasterSettings::Filter f;
        f.amount = std::clamp (amount, -1.0, 1.0);
        f.slope = slope;
        f.res = std::clamp (res, 0.0, 0.9);
        const auto db = uimath::filterResponseDb (f, freqs);

        const double w = kGlyphW, h = kGlyphH, y0 = h * 0.28, k = h * 0.58 / 24.0;
        juce::Path path;
        for (int i = 0; i < N; ++i)
        {
            const float px = r1 (1.0 + static_cast<double> (i) / 40.0 * (w - 2.0));
            const float py = r1 (std::clamp (y0 - db[static_cast<std::size_t> (i)] * k, 1.0, h - 1.5));
            if (i == 0)
                path.startNewSubPath (px, py);
            else
                path.lineTo (px, py);
        }
        return path;
    }

    // S:1517-1522 wideGlyph: a beam from one point, a sheaf = mono, a fan of five rays as the width grows.
    juce::Path widePath (double a)
    {
        const double w = kGlyphW, h = kGlyphH, x0 = w / 2, y0 = h - 0.5, R = h - 1.5, r0 = 3.0;
        const double A = (20.0 + 46.0 * a) * 3.141592653589793 / 180.0;
        juce::Path path;
        for (const double k : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        {
            const double t = A * k, sn = std::sin (t), cs = std::cos (t);
            const double r1v = (k == 0.0 || std::fabs (k) == 1.0) ? R : r0 + (R * 0.78 - r0) * std::min (1.0, a * 2.5);
            if (r1v - r0 < 0.6)
                continue;
            path.startNewSubPath (r1 (x0 + r0 * sn), r1 (y0 - r0 * cs));
            path.lineTo (r1 (x0 + r1v * sn), r1 (y0 - r1v * cs));
        }
        return path;
    }

    // S:1523-1529 clipGlyph: one cycle of a sine, pushed into the clip curve.
    juce::Path clipPath (double push, double k)
    {
        const double w = kGlyphW, h = kGlyphH, g = 1.5 + 2.5 * push, a = h / 2 - 1.5;
        juce::Path path;
        for (int i = 0; i <= 40; ++i)
        {
            const float px = r1 (1.0 + static_cast<double> (i) / 40.0 * (w - 2.0));
            const float py = r1 (h / 2 - uimath::clipCurve (0.8 * g * std::sin (2 * 3.141592653589793 * i / 40.0), k) * a);
            if (i == 0)
                path.startNewSubPath (px, py);
            else
                path.lineTo (px, py);
        }
        return path;
    }

    // S:1525: k = limit ? 0.05 : 0.9 * knee
    double clipK (const GlyphInput::Clip& c) noexcept
    {
        return c.mode == master::MasterSettings::Mode::limit ? 0.05 : 0.9 * std::clamp (c.knee, 0.0, 1.0);
    }

    // The cache key and the amount the dirt icon is built with (S:1454: on = max(a, .3), off = .6).
    dirt::DirtParams dirtIconParams (const GlyphInput::Dirt& d)
    {
        const double a = std::clamp (d.amount, 0.0, 1.0);
        return dirtParamsOf (a > 0.0 ? std::max (a, 0.3) : 0.6, d.character, d.fine);
    }

    // The path (viewBox 26 x 14) and its value key of a setting.
    struct Shape
    {
        juce::Path path;
        std::uint64_t key = 0;
    };

    Shape shapeOf (Setting s, const GlyphInput& in)
    {
        auto& st = store();
        switch (s)
        {
            case Setting::play:
            {
                const int i = clampInt (in.playStyle, 0, 1);
                return { staticPath (kPlayPaths[i]), Hasher {}.addInt (kPlay).addInt (i).h };
            }
            case Setting::wave:
            {
                const int i = clampInt (in.wave, 0, 3);
                return { staticPath (kWavePaths[i]), Hasher {}.addInt (kWave).addInt (i).h };
            }
            case Setting::glide:
            {
                const int i = clampInt (in.glideMode, 0, 2);
                return { staticPath (kGlidePaths[i]), Hasher {}.addInt (kGlide).addInt (i).h };
            }
            case Setting::dirt:
            {
                const auto p = dirtIconParams (in.dirt);
                const auto key = dirtKey (kDirt, p).h;
                return { st.path (key, [&] { return dirtPath (p, kGlyphW, kGlyphH); }), key };
            }
            case Setting::filter:
            {
                const double a = in.filter.amount != 0.0 ? in.filter.amount : in.filter.lastAmount;   // S:1513
                const int slope = in.filter.slope >= 18 ? 24 : 12;
                const auto key = Hasher {}.addInt (kFilter).addVal (a).addInt (slope).addVal (in.filter.res).h;
                return { st.path (key, [&] { return filterPath (a, slope, in.filter.res); }), key };
            }
            case Setting::wide:
            {
                const double a = std::clamp (in.wideAmount, 0.0, 1.0);
                const auto key = Hasher {}.addInt (kWide).addVal (a).h;
                return { st.path (key, [&] { return widePath (a); }), key };
            }
            case Setting::clip:
            {
                const double push = std::clamp (in.clip.push, 0.0, 1.0), k = clipK (in.clip);
                const auto key = Hasher {}.addInt (kClip).addVal (push).addVal (k).h;
                return { st.path (key, [&] { return clipPath (push, k); }), key };
            }
            case Setting::layer:
                return { staticPath (kLayerPath), Hasher {}.addInt (kLayer).h };
        }
        return {};
    }

    // ---- colours and states ----------------------------------------------------------------------------------------

    // color-mix(in srgb, c 55%, #2a2a2a) (S:44)
    juce::Colour hoverOf (juce::Colour c) noexcept
    {
        const auto m = [] (juce::uint8 v) { return static_cast<juce::uint8> (std::lround (0.55 * v + 0.45 * 0x2a)); };
        return juce::Colour (m (c.getRed()), m (c.getGreen()), m (c.getBlue()));
    }

    struct Paint
    {
        juce::Colour stroke;
        bool glow = false;
    };

    Paint paintOf (juce::Colour hue, IconLook::State st) noexcept
    {
        switch (st)
        {
            case IconLook::off:   return { grey::iconOff, false };
            case IconLook::hover: return { hoverOf (hue), false };
            case IconLook::on:
            case IconLook::open:  return { hue, true };
            case IconLook::dim:
            case IconLook::dis:   return { grey::dim, false };
        }
        return { grey::iconOff, false };
    }

    // Strokes the shape (viewBox vbW wide) scaled into `fit`, with the glow under it when asked. The path goes to the glow
    // cache in the local coordinates of the glyph, the Graphics is translated, so one baked image serves every cell.
    void paintShape (juce::Graphics& g, const juce::Path& unit, juce::Rectangle<float> fit, float vbW, float strokeW, juce::Colour stroke,
                     const GlowRecipe* glow, juce::Colour glowColour, std::uint64_t valueKey, const juce::Path* glowUnit = nullptr)
    {
        if (unit.isEmpty() || fit.isEmpty())
            return;
        const float s = fit.getWidth() / vbW;
        juce::Path p (unit);
        p.applyTransform (juce::AffineTransform::scale (s));

        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::translation (fit.getX(), fit.getY()));
        if (glow != nullptr)
        {
            const auto key = Hasher {}.add (valueKey).addInt (std::lround (fit.getWidth() * 8.0f)).h;
            if (glowUnit != nullptr)   // the glow of a neighbouring value (baked per step), the stroke stays exact
            {
                juce::Path gp (*glowUnit);
                gp.applyTransform (juce::AffineTransform::scale (s));
                store().glow.draw (g, gp, glowColour, *glow, key);
            }
            else
                store().glow.draw (g, p, glowColour, *glow, key);
        }
        g.setColour (stroke);
        g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

// ---- public -----------------------------------------------------------------------------------------------------

juce::Rectangle<float> glyphFit (juce::Rectangle<float> box) noexcept
{
    const float w = std::min (box.getWidth() * 0.8f, 108.0f);   // S:210-217
    return juce::Rectangle<float> (w, w * kGlyphH / kGlyphW).withCentre (box.getCentre());
}

juce::Path settingGlyphPath (Setting s, const GlyphInput& in)
{
    return shapeOf (s, in).path;
}

juce::Path buttonGlyphPath (Button b)
{
    return staticPath (kButtonPaths[clampInt (static_cast<int> (b), 0, 4)]);
}

juce::Path dirtCharacterGlyphPath (dirt::Character c, double amount, const dirt::Fine* fine)
{
    const auto p = dirtParamsOf (amount, static_cast<int> (c), fine != nullptr ? *fine : dirt::characterDef (c).def);
    return store().path (dirtKey (kChar, p).h, [&] { return dirtPath (p, kCharGlyphW, kCharGlyphH); });
}

void drawSettingGlyph (juce::Graphics& g, Setting s, juce::Rectangle<float> box, const GlyphInput& in, const IconLook& look)
{
    const auto fit = glyphFit (box);
    const auto shape = shapeOf (s, in);
    const auto hue = colourOf (s);

    // DIRT burns with the amount (S:1455-1458): the stroke goes whiter, the glow bigger and brighter.
    if (s == Setting::dirt && in.dirt.amount > 0.0 && (look.state == IconLook::on || look.state == IconLook::open))
    {
        const double a = std::clamp (in.dirt.amount, 0.0, 1.0);
        // The glow is baked per 4 % of amount, from the shape at that step (a blur hides the difference), not per frame of a
        // drag: a bake of a big dirt glow is the one costly thing here. The stroke itself is exact.
        const double qa = std::round (a * 25.0) / 25.0;
        auto qd = in.dirt;
        qd.amount = qa;
        const auto qp = dirtIconParams (qd);
        const auto qkey = dirtKey (kDirt, qp).h;
        const juce::Path qpath = store().path (qkey, [&] { return dirtPath (qp, kGlyphW, kGlyphH); });
        const auto recipe = dirtGlow (qa);
        const auto stroke = mixWhite (hue, static_cast<float> (0.7 * a * a));
        paintShape (g, shape.path, fit, kGlyphW, 1.6f, stroke, &recipe, hue, qkey, &qpath);
        return;
    }

    const auto p = paintOf (hue, look.state);
    paintShape (g, shape.path, fit, kGlyphW, 1.6f, p.stroke, p.glow ? &kIconCss : nullptr, hue, shape.key);
}

void drawButtonGlyph (juce::Graphics& g, Button b, juce::Rectangle<float> box, const IconLook& look)
{
    const auto fit = glyphFit (box);
    const auto hue = b == Button::snap ? colourOf (Hue::pitch) : grey::t1;   // S:169
    const auto p = paintOf (hue, look.state);
    const auto key = Hasher {}.addInt (kButton).addInt (static_cast<int> (b)).h;
    paintShape (g, buttonGlyphPath (b), fit, kGlyphW, 1.6f, p.stroke, p.glow ? &kIconCss : nullptr, hue, key);
}

void drawDirtCharacterGlyph (juce::Graphics& g, dirt::Character c, juce::Rectangle<float> box, bool on, double amount,
                             const dirt::Fine* fine, bool hover)
{
    const float s = std::min (box.getWidth() / kCharGlyphW, box.getHeight() / kCharGlyphH);
    if (! (s > 0.0f))
        return;
    const auto fit = juce::Rectangle<float> (kCharGlyphW * s, kCharGlyphH * s).withCentre (box.getCentre());

    const auto p = dirtParamsOf (amount, static_cast<int> (c), fine != nullptr ? *fine : dirt::characterDef (c).def);
    const auto key = dirtKey (kChar, p).h;
    const auto& path = store().path (key, [&] { return dirtPath (p, kCharGlyphW, kCharGlyphH); });

    const auto hue = colourOf (Setting::dirt);
    const auto stroke = on ? hue : hover ? grey::hover : grey::iconOff;   // S:183-184
    paintShape (g, path, fit, kCharGlyphW, 1.3f, stroke, on ? &kCharCss : nullptr, hue, key);
}

GlyphCacheStats glyphCacheStats()
{
    auto& st = store();
    return { st.paths.size(), st.glow.size(), st.glow.bytes(), st.builds, st.glow.bakes() };
}

void clearGlyphCaches()
{
    auto& st = store();
    st.glow.clear();
    st.paths.clear();
}

} // namespace bd::plugin::ui
