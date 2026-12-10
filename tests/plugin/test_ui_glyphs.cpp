// B2-C: the glyphs of the icon row (plugin/ui/Glyphs.h). Logic without pixels where possible; the sheets are PNGs for
// human review (never compared by pixels).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/Glyphs.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;

namespace
{
    constexpr Setting kAllSettings[] = { Setting::play, Setting::wave, Setting::glide, Setting::dirt,
                                         Setting::filter, Setting::wide, Setting::clip, Setting::layer };
    constexpr IconLook::State kAllStates[] = { IconLook::off, IconLook::hover, IconLook::on, IconLook::open, IconLook::dim, IconLook::dis };
    const char* const kStateNames[] = { "off", "hover", "on", "open", "dim", "dis" };

    juce::Image blackImage (int w, int h)
    {
        juce::Image img (juce::Image::ARGB, w, h, true, juce::NativeImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        return img;
    }

    bool inside (const juce::Path& p, float w, float h)
    {
        const auto b = p.getBounds();
        return b.getX() >= -0.01f && b.getY() >= -0.01f && b.getRight() <= w + 0.01f && b.getBottom() <= h + 0.01f;
    }

    std::vector<float> points (const juce::Path& p)
    {
        std::vector<float> v;
        for (juce::Path::Iterator it (p); it.next();)
        {
            v.push_back (it.x1);
            v.push_back (it.y1);
        }
        return v;
    }

    int litPixels (const juce::Image& img, juce::Rectangle<int> r, int minChannel = 24)
    {
        int n = 0;
        for (int y = std::max (0, r.getY()); y < std::min (img.getHeight(), r.getBottom()); ++y)
            for (int x = std::max (0, r.getX()); x < std::min (img.getWidth(), r.getRight()); ++x)
            {
                const auto c = img.getPixelAt (x, y);
                if (std::max ({ c.getRed(), c.getGreen(), c.getBlue() }) >= minChannel)
                    ++n;
            }
        return n;
    }

    juce::File writePng (const juce::Image& img, const juce::String& name)
    {
        auto file = bd::test::ui_support::snapshotDir().getChildFile (name + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat png;
        if (! out.openedOk() || ! png.writeImageToStream (img, out))
            file.deleteFile();
        return file;
    }

    GlyphInput inputOf (double dirtA, int ch, double filterA, double wide, double push, bd::master::MasterSettings::Mode mode, double knee)
    {
        GlyphInput in;
        in.dirt.amount = dirtA;
        in.dirt.character = ch;
        in.filter.amount = filterA;
        in.wideAmount = wide;
        in.clip.push = push;
        in.clip.mode = mode;
        in.clip.knee = knee;
        return in;
    }
}

TEST_CASE ("ui_glyphs_fit_is_80_percent_capped_at_108_with_aspect_26_14")
{
    const auto a = glyphFit ({ 0.0f, 0.0f, 88.6f, 88.0f });
    CHECK (a.getWidth() == Catch::Approx (88.6f * 0.8f));
    CHECK (a.getHeight() == Catch::Approx (a.getWidth() * 14.0f / 26.0f));
    CHECK (a.getCentre().x == Catch::Approx (44.3f));
    CHECK (a.getCentre().y == Catch::Approx (44.0f));
    const auto b = glyphFit ({ 10.0f, 0.0f, 300.0f, 90.0f });
    CHECK (b.getWidth() == Catch::Approx (108.0f));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_page_paths_and_live_rules")
{
    GlyphInput in;

    // PLAY / WAVE / GLIDE choose a path by value (S:1267, 1180, 1265)
    in.playStyle = 0;
    const auto trig = points (settingGlyphPath (Setting::play, in));
    in.playStyle = 1;
    const auto note = points (settingGlyphPath (Setting::play, in));
    CHECK (trig != note);
    CHECK (trig.size() == 12);   // M2 12 H9 V2 H12 V12 H24: 6 points of x/y
    CHECK (note.size() == 12);
    CHECK (note[0] == 2.0f);
    CHECK (note[1] == 12.0f);

    std::vector<std::vector<float>> waves;
    for (int w = 0; w < 4; ++w)
    {
        in.wave = w;
        waves.push_back (points (settingGlyphPath (Setting::wave, in)));
    }
    for (std::size_t i = 0; i < 4; ++i)
        for (std::size_t j = i + 1; j < 4; ++j)
            CHECK (waves[i] != waves[j]);

    std::vector<std::vector<float>> glides;
    for (int m = 0; m < 3; ++m)
    {
        in.glideMode = m;
        glides.push_back (points (settingGlyphPath (Setting::glide, in)));
    }
    CHECK (glides[0] != glides[1]);
    CHECK (glides[1] != glides[2]);
    CHECK (glides[0] != glides[2]);

    // an out-of-range index is clamped, not a crash
    in.wave = 9;
    CHECK (points (settingGlyphPath (Setting::wave, in)) == waves[3]);
    in.wave = -4;
    CHECK (points (settingGlyphPath (Setting::wave, in)) == waves[0]);

    // DIRT off shows amount 0.6 (S:1454); on = max(a, .3)
    GlyphInput d;
    d.dirt.amount = 0.0;
    const auto off = points (settingGlyphPath (Setting::dirt, d));
    d.dirt.amount = 0.6;
    CHECK (points (settingGlyphPath (Setting::dirt, d)) == off);
    d.dirt.amount = 0.1;
    const auto low = points (settingGlyphPath (Setting::dirt, d));
    d.dirt.amount = 0.3;
    CHECK (points (settingGlyphPath (Setting::dirt, d)) == low);   // below .3 the glyph stays at .3
    CHECK (off.size() == 2 * 73);

    // FILTER off shows the shape it returns to (S:1513), 41 points
    GlyphInput f;
    f.filter.amount = 0.0;
    f.filter.lastAmount = -0.5;
    const auto fOff = points (settingGlyphPath (Setting::filter, f));
    f.filter.amount = -0.5;
    CHECK (points (settingGlyphPath (Setting::filter, f)) == fOff);
    CHECK (fOff.size() == 2 * 41);
    f.filter.amount = 0.5;
    CHECK (points (settingGlyphPath (Setting::filter, f)) != fOff);
    // a low-pass falls to the right, a high-pass rises to the right (y grows downwards)
    f.filter.amount = -0.8;
    auto lp = points (settingGlyphPath (Setting::filter, f));
    CHECK (lp[2 * 40 + 1] > lp[1]);
    f.filter.amount = 0.8;
    auto hp = points (settingGlyphPath (Setting::filter, f));
    CHECK (hp[2 * 40 + 1] < hp[1]);

    // WIDE: narrow sheaf = 3 rays (axis and the two outer ones), the fan = 5 rays (S:1517-1522)
    GlyphInput w;
    w.wideAmount = 0.0;
    CHECK (points (settingGlyphPath (Setting::wide, w)).size() == 3 * 2 * 2);
    w.wideAmount = 1.0;
    CHECK (points (settingGlyphPath (Setting::wide, w)).size() == 5 * 2 * 2);

    // CLIP: 41 points; limit uses k = .05, the others .9 * knee; more push flattens the top more (S:1523-1529)
    GlyphInput c;
    c.clip.push = 0.0;
    c.clip.mode = bd::master::MasterSettings::Mode::limit;
    const auto c0 = points (settingGlyphPath (Setting::clip, c));
    CHECK (c0.size() == 2 * 41);
    c.clip.push = 1.0;
    const auto c1 = points (settingGlyphPath (Setting::clip, c));
    CHECK (c0 != c1);
    c.clip.mode = bd::master::MasterSettings::Mode::clip;
    c.clip.knee = 0.9;
    CHECK (points (settingGlyphPath (Setting::clip, c)) != c1);
    // at rest the top of the sine is a little flat (never reads as the WAVE sine): peak 0.8 * 1.5 = 1.2 > 1 - k
    c.clip.push = 0.0;
    c.clip.mode = bd::master::MasterSettings::Mode::limit;
    const float yTop = 7.0f - 5.5f;
    float minY = 99.0f;
    for (std::size_t i = 1; i < c0.size(); i += 2)
        minY = std::min (minY, c0[i]);
    CHECK (minY == Catch::Approx (yTop).margin (0.11f));   // clipped to 1.0 -> y = 7 - 5.5
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_paths_stay_inside_the_box_for_extreme_values")
{
    using Mode = bd::master::MasterSettings::Mode;
    int n = 0;

    for (const double a : { -3.0, 0.0, 0.05, 0.3, 1.0, 7.0 })
        for (int ch = -1; ch <= 6; ++ch)
        {
            GlyphInput in;
            in.dirt.amount = a;
            in.dirt.character = ch;
            in.dirt.fine = { -9.0, 9.0, -9.0, 9.0, 9.0 };
            CHECK (inside (settingGlyphPath (Setting::dirt, in), kGlyphW, kGlyphH));
            in.dirt.fine = { 9.0, -9.0, 9.0, -9.0, -9.0 };
            CHECK (inside (settingGlyphPath (Setting::dirt, in), kGlyphW, kGlyphH));
            ++n;
        }

    for (const double a : { -5.0, -1.0, -0.5, -0.0001, 0.0, 0.0001, 0.5, 1.0, 5.0 })
        for (const int slope : { 12, 24 })
            for (const double res : { -1.0, 0.0, 0.9, 3.0 })
            {
                GlyphInput in;
                in.filter.amount = a;
                in.filter.slope = slope;
                in.filter.res = res;
                CHECK (inside (settingGlyphPath (Setting::filter, in), kGlyphW, kGlyphH));
                ++n;
            }

    for (const double a : { -2.0, 0.0, 0.01, 0.4, 0.5, 1.0, 9.0 })
    {
        GlyphInput in;
        in.wideAmount = a;
        CHECK (inside (settingGlyphPath (Setting::wide, in), kGlyphW, kGlyphH));
        ++n;
    }

    for (const double push : { -1.0, 0.0, 0.5, 1.0, 4.0 })
        for (const auto mode : { Mode::clip, Mode::limit, Mode::both })
            for (const double knee : { -1.0, 0.0, 0.35, 1.0, 5.0 })
            {
                GlyphInput in;
                in.clip.push = push;
                in.clip.mode = mode;
                in.clip.knee = knee;
                CHECK (inside (settingGlyphPath (Setting::clip, in), kGlyphW, kGlyphH));
                ++n;
            }

    GlyphInput in;
    for (const auto s : kAllSettings)
        CHECK (inside (settingGlyphPath (s, in), kGlyphW, kGlyphH));
    for (const auto b : { Button::snap, Button::undo, Button::redo, Button::play, Button::help })
        CHECK (inside (buttonGlyphPath (b), kGlyphW, kGlyphH));

    for (int ch = 0; ch < 6; ++ch)
        for (const double a : { 0.0, 0.5, 1.0, 9.0 })
        {
            const bd::dirt::Fine ext { 9.0, 9.0, 9.0, 9.0, 9.0 };
            CHECK (inside (dirtCharacterGlyphPath (static_cast<bd::dirt::Character> (ch), a), kCharGlyphW, kCharGlyphH));
            CHECK (inside (dirtCharacterGlyphPath (static_cast<bd::dirt::Character> (ch), a, &ext), kCharGlyphW, kCharGlyphH));
            ++n;
        }
    CHECK (n > 200);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_dirt_glyph_differs_between_characters")
{
    std::vector<std::vector<float>> p;
    for (int ch = 0; ch < 6; ++ch)
        p.push_back (points (dirtCharacterGlyphPath (static_cast<bd::dirt::Character> (ch), 1.0)));
    for (std::size_t i = 0; i < p.size(); ++i)
    {
        CHECK (p[i].size() == 2 * 73);
        for (std::size_t j = i + 1; j < p.size(); ++j)
            CHECK (p[i] != p[j]);
    }

    // the amount changes the shape; amount 0 is the clean sine; the same input gives the same shape
    const auto clean = points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 0.0));
    CHECK (clean != points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 1.0)));
    CHECK (points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 1.0)) == points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 1.0)));

    // the fine controls change it as well (the icon is live)
    bd::dirt::Fine f = bd::dirt::characterDef (bd::dirt::Character::Torn).def;
    const auto before = points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 1.0, &f));
    f.bite = std::clamp (f.bite + 0.3, 0.0, 1.0);
    f.breakup = std::clamp (f.breakup - 0.4, 0.0, 1.0);
    CHECK (before != points (dirtCharacterGlyphPath (bd::dirt::Character::Torn, 1.0, &f)));

    // the icon glyph of the row (26 x 14) differs between characters too
    std::vector<std::vector<float>> q;
    for (int ch = 0; ch < 6; ++ch)
    {
        GlyphInput in;
        in.dirt.amount = 1.0;
        in.dirt.character = ch;
        in.dirt.fine = bd::dirt::characterDef (static_cast<bd::dirt::Character> (ch)).def;
        q.push_back (points (settingGlyphPath (Setting::dirt, in)));
    }
    for (std::size_t i = 0; i < q.size(); ++i)
        for (std::size_t j = i + 1; j < q.size(); ++j)
            CHECK (q[i] != q[j]);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_cache_hit_does_not_grow_cache_bytes")
{
    clearGlyphCaches();
    const auto base = cacheBytes();

    auto img = blackImage (400, 200);
    GlyphInput in = inputOf (0.7, 3, -0.6, 0.6, 0.8, bd::master::MasterSettings::Mode::both, 0.5);
    const juce::Rectangle<float> box { 10.0f, 20.0f, 90.0f, 88.0f };

    const auto drawAll = [&] (juce::Graphics& g)
    {
        for (const auto s : kAllSettings)
            drawSettingGlyph (g, s, box, in, { IconLook::on, 0.7f });
        for (const auto b : { Button::snap, Button::undo, Button::redo, Button::play, Button::help })
            drawButtonGlyph (g, b, box, { IconLook::on, 0.0f });
        drawDirtCharacterGlyph (g, bd::dirt::Character::Snarl, { 0.0f, 0.0f, 60.0f, 24.0f }, true);
    };

    juce::Graphics g1 (img);
    drawAll (g1);
    const auto first = cacheBytes();
    const auto s1 = glyphCacheStats();
    CHECK (first > base);
    CHECK (s1.glowImages == 14);   // 8 settings + 5 buttons + 1 character
    CHECK (s1.glowBytes == first - base);

    // the same input again: no bake, no path build, no new byte
    drawAll (g1);
    drawAll (g1);
    const auto s2 = glyphCacheStats();
    CHECK (cacheBytes() == first);
    CHECK (s2.glowBakes == s1.glowBakes);
    CHECK (s2.pathBuilds == s1.pathBuilds);
    CHECK (s2.glowImages == s1.glowImages);

    // another place for a cell of the same size: still the same images (the Graphics is translated)
    {
        juce::Graphics g2 (img);
        for (const auto s : kAllSettings)
            drawSettingGlyph (g2, s, box.translated (150.0f, 33.5f), in, { IconLook::on, 0.7f });
    }
    CHECK (glyphCacheStats().glowBakes == s1.glowBakes);
    CHECK (cacheBytes() == first);

    // states without a glow cost nothing
    {
        juce::Graphics g3 (img);
        for (const auto st : { IconLook::off, IconLook::hover, IconLook::dim, IconLook::dis })
            for (const auto s : kAllSettings)
                drawSettingGlyph (g3, s, box, in, { st, 0.0f });
    }
    CHECK (cacheBytes() == first);

    // a new physical scale is a new bake (and only then)
    {
        juce::Graphics g4 (img);
        g4.addTransform (juce::AffineTransform::scale (2.0f));
        drawSettingGlyph (g4, Setting::wave, box, in, { IconLook::on, 0.0f });
        const auto bakes = glyphCacheStats().glowBakes;
        CHECK (bakes == s1.glowBakes + 1);
        drawSettingGlyph (g4, Setting::wave, box, in, { IconLook::on, 0.0f });
        CHECK (glyphCacheStats().glowBakes == bakes);
    }

    clearGlyphCaches();
    CHECK (cacheBytes() == base);
    CHECK (glyphCacheStats().paths == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_dirt_drag_bakes_a_few_glows_not_one_per_frame")
{
    clearGlyphCaches();
    auto img = blackImage (200, 120);
    juce::Graphics g (img);
    // a drag over the whole amount in 1/200 steps, four times up and down (the stroke path is exact per value: a
    // sweep of 200 values does not fit the 96 paths of the LRU, so it is built again; the glow is baked per 4 %)
    const auto t0 = std::chrono::steady_clock::now();
    for (int rep = 0; rep < 4; ++rep)
        for (int i = 1; i <= 200; ++i)
        {
            GlyphInput in;
            in.dirt.amount = i / 200.0;
            drawSettingGlyph (g, Setting::dirt, { 0.0f, 0.0f, 100.0f, 80.0f }, in, { IconLook::on, 0.0f });
        }
    const double perFrame = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count() / 800.0;
    const auto s = glyphCacheStats();
    std::printf ("ui_glyphs drag: %.3f ms per frame (800 frames, 1x), %d glow bakes, %d path builds, glow bytes %zu\n", perFrame, s.glowBakes,
                 s.pathBuilds, s.glowBytes);
    CHECK (s.glowBakes <= 26);   // one per 4 % of amount, however long the drag
    CHECK (s.glowImages <= 26);
    CHECK (s.paths <= 96);
    CHECK (s.pathBuilds <= 800 + 26);
    CHECK (perFrame < 20.0);

    // a value seen a moment ago is not built again
    const auto before = glyphCacheStats().pathBuilds;
    GlyphInput in;
    in.dirt.amount = 0.9;
    drawSettingGlyph (g, Setting::dirt, { 0.0f, 0.0f, 100.0f, 80.0f }, in, { IconLook::on, 0.0f });
    drawSettingGlyph (g, Setting::dirt, { 0.0f, 0.0f, 100.0f, 80.0f }, in, { IconLook::on, 0.0f });
    CHECK (glyphCacheStats().pathBuilds <= before + 1);
    clearGlyphCaches();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_states_colour_and_glow")
{
    clearGlyphCaches();
    const juce::Rectangle<float> box { 0.0f, 0.0f, 110.0f, 60.0f };
    const auto fit = glyphFit (box).toNearestInt().expanded (30, 20);

    const auto render = [&] (Setting s, IconLook::State st)
    {
        auto img = blackImage (110, 60);
        juce::Graphics g (img);
        GlyphInput in;
        in.dirt.amount = 0.8;
        in.filter.amount = -0.6;
        in.wideAmount = 0.6;
        in.clip.push = 0.6;
        drawSettingGlyph (g, s, box, in, { st, 0.0f });
        return img;
    };

    const auto brightest = [] (const juce::Image& img)
    {
        int best = 0;
        juce::Colour col;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
            {
                const auto c = img.getPixelAt (x, y);
                const int m = c.getRed() + c.getGreen() + c.getBlue();
                if (m > best)
                {
                    best = m;
                    col = c;
                }
            }
        return col;
    };

    for (const auto s : { Setting::wave, Setting::glide, Setting::wide, Setting::layer })
    {
        const auto off = render (s, IconLook::off), on = render (s, IconLook::on), dis = render (s, IconLook::dis), hov = render (s, IconLook::hover);
        const auto hue = colourOf (s);
        // the lit icon shows (close to) its colour: the core stroke is the colour itself
        const auto c = brightest (on);
        CHECK (std::abs (static_cast<int> (c.getRed()) - hue.getRed()) <= 40);
        CHECK (std::abs (static_cast<int> (c.getGreen()) - hue.getGreen()) <= 40);
        CHECK (std::abs (static_cast<int> (c.getBlue()) - hue.getBlue()) <= 40);
        // the grey icon is grey (#4a4a4a, no glow): every pixel's channels are equal
        const auto go = brightest (off);
        CHECK (go.getRed() == go.getGreen());
        CHECK (go.getGreen() == go.getBlue());
        CHECK (go.getRed() <= 0x4a);
        CHECK (go.getRed() >= 0x38);
        const auto gd = brightest (dis);
        CHECK (gd.getRed() <= 0x2a);
        CHECK (gd.getRed() >= 0x20);
        // the glow lights pixels around the stroke that the grey one leaves black
        CHECK (litPixels (on, fit.expanded (20, 20), 6) > litPixels (off, fit.expanded (20, 20), 6));
        // hover is darker than on and brighter than the dis grey
        const auto ch = brightest (hov);
        CHECK (ch.getRed() + ch.getGreen() + ch.getBlue() < c.getRed() + c.getGreen() + c.getBlue());
    }
    clearGlyphCaches();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_glyphs_sheets_every_glyph_in_every_state")
{
    using Mode = bd::master::MasterSettings::Mode;
    clearGlyphCaches();

    struct Row
    {
        const char* name;
        std::vector<std::pair<std::string, GlyphInput>> variants;
        Setting s;
    };
    std::vector<Row> rows;

    {
        Row r { "play", {}, Setting::play };
        for (int i = 0; i < 2; ++i)
        {
            GlyphInput in;
            in.playStyle = i;
            r.variants.emplace_back (i ? "note" : "trigger", in);
        }
        rows.push_back (r);
    }
    {
        Row r { "wave", {}, Setting::wave };
        const char* names[] = { "sine", "triangle", "saw", "square" };
        for (int i = 0; i < 4; ++i)
        {
            GlyphInput in;
            in.wave = i;
            r.variants.emplace_back (names[i], in);
        }
        rows.push_back (r);
    }
    {
        Row r { "glide", {}, Setting::glide };
        const char* names[] = { "off", "legato", "always" };
        for (int i = 0; i < 3; ++i)
        {
            GlyphInput in;
            in.glideMode = i;
            r.variants.emplace_back (names[i], in);
        }
        rows.push_back (r);
    }
    for (const int ch : { 0, 2, 5 })
        for (const double a : { 0.0, 0.3, 1.0 })
        {
            if (a == 0.0)
                rows.push_back ({ "dirt", {}, Setting::dirt });
            GlyphInput in;
            in.dirt.amount = a;
            in.dirt.character = ch;
            in.dirt.fine = bd::dirt::characterDef (static_cast<bd::dirt::Character> (ch)).def;
            rows.back().variants.emplace_back (std::string ("ch") + std::to_string (ch) + " a" + std::to_string (static_cast<int> (a * 100)), in);
        }
    {
        Row r { "filter", {}, Setting::filter };
        for (const double a : { -1.0, -0.5, 0.0, 0.5, 1.0 })
        {
            GlyphInput in;
            in.filter.amount = a;
            in.filter.slope = a == 1.0 ? 24 : 12;
            in.filter.res = a == -1.0 ? 0.9 : 0.0;
            r.variants.emplace_back (std::to_string (a), in);
        }
        rows.push_back (r);
    }
    {
        Row r { "wide", {}, Setting::wide };
        for (const double a : { 0.0, 0.25, 0.5, 1.0 })
        {
            GlyphInput in;
            in.wideAmount = a;
            r.variants.emplace_back (std::to_string (a), in);
        }
        rows.push_back (r);
    }
    {
        Row r { "clip", {}, Setting::clip };
        for (const auto& [push, mode, knee] : { std::tuple { 0.0, Mode::limit, 0.35 }, std::tuple { 1.0, Mode::limit, 0.35 },
                                                std::tuple { 0.5, Mode::clip, 0.45 }, std::tuple { 1.0, Mode::both, 1.0 } })
        {
            GlyphInput in;
            in.clip.push = push;
            in.clip.mode = mode;
            in.clip.knee = knee;
            r.variants.emplace_back (std::to_string (push), in);
        }
        rows.push_back (r);
    }
    rows.push_back ({ "layer", { { "layer", GlyphInput {} } }, Setting::layer });

    constexpr int cellW = 100, cellH = 46, labelW = 74, head = 24;
    for (const float scale : { 1.0f, 2.0f })
    {
        int total = 0;
        for (const auto& r : rows)
            total += static_cast<int> (r.variants.size());
        const int buttonRows = 5, charRows = 6;
        const int rowsN = total + buttonRows + charRows + 2;
        const int W = labelW + 6 * cellW + 10, H = head + rowsN * cellH + 10;
        auto img = blackImage (static_cast<int> (W * scale), static_cast<int> (H * scale));
        {
            juce::Graphics g (img);
            g.addTransform (juce::AffineTransform::scale (scale));
            g.setColour (grey::t2);
            g.setFont (mono (10.0f));
            for (int c = 0; c < 6; ++c)
                g.drawText (kStateNames[c], labelW + c * cellW, 4, cellW, 14, juce::Justification::centred);

            int y = head;
            for (const auto& r : rows)
                for (const auto& [label, in] : r.variants)
                {
                    g.setColour (grey::t3);
                    g.setFont (mono (9.0f));
                    g.drawText (juce::String (r.name) + " " + juce::String (label), 2, y, labelW - 4, cellH, juce::Justification::centredLeft);
                    for (int c = 0; c < 6; ++c)
                        drawSettingGlyph (g, r.s, { static_cast<float> (labelW + c * cellW), static_cast<float> (y), static_cast<float> (cellW),
                                                    static_cast<float> (cellH) }, in, { kAllStates[c], 0.0f });
                    y += cellH;
                }

            const char* bnames[] = { "snap", "undo", "redo", "play", "help" };
            for (int b = 0; b < buttonRows; ++b)
            {
                g.setColour (grey::t3);
                g.setFont (mono (9.0f));
                g.drawText (bnames[b], 2, y, labelW - 4, cellH, juce::Justification::centredLeft);
                for (int c = 0; c < 6; ++c)
                    drawButtonGlyph (g, static_cast<Button> (b), { static_cast<float> (labelW + c * cellW), static_cast<float> (y),
                                                                    static_cast<float> (cellW), static_cast<float> (cellH) }, { kAllStates[c], 0.0f });
                y += cellH;
            }

            const char* cnames[] = { "ember", "fist", "torn", "snarl", "disrespect", "damn" };
            for (int ch = 0; ch < charRows; ++ch)
            {
                g.setColour (grey::t3);
                g.setFont (mono (9.0f));
                g.drawText (cnames[ch], 2, y, labelW - 4, cellH, juce::Justification::centredLeft);
                // off, hover, on (the three looks of a panel button) at the page size 40 x 16 and then at 2x
                for (int c = 0; c < 3; ++c)
                    drawDirtCharacterGlyph (g, static_cast<bd::dirt::Character> (ch), { static_cast<float> (labelW + c * cellW), static_cast<float> (y),
                                                                                       static_cast<float> (cellW), static_cast<float> (cellH) },
                                            c == 2, 0.5, nullptr, c == 1);
                y += cellH;
            }
        }

        // every cell has ink (the sheet is not empty) and the PNG is written
        int emptyCells = 0, cells = 0;
        {
            int y = head;
            for (const auto& r : rows)
                for (std::size_t v = 0; v < r.variants.size(); ++v)
                {
                    for (int c = 0; c < 6; ++c)
                    {
                        ++cells;
                        const juce::Rectangle<int> cell (static_cast<int> ((labelW + c * cellW) * scale), static_cast<int> (y * scale),
                                                         static_cast<int> (cellW * scale), static_cast<int> (cellH * scale));
                        if (litPixels (img, cell, 20) == 0)
                            ++emptyCells;
                    }
                    y += cellH;
                }
        }
        CHECK (emptyCells == 0);
        CHECK (cells == total * 6);
        const auto file = writePng (img, scale == 1.0f ? "ui_glyphs_sheet_1x" : "ui_glyphs_sheet_2x");
        CHECK (file.existsAsFile());
        CHECK (file.getSize() > 2000);
    }
    clearGlyphCaches();
}
