// W1-A: the shared drawing helpers (plugin/ui/DrawUtil.h) draw bit for bit what the panels' own copies drew. Every copy
// is repeated here in its old form (the panels still own theirs until they move to the shared ones); old and new are drawn
// into two software ARGB images of one size and the bytes are compared row by row.
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/ui/DrawUtil.h"
#include "plugin/ui/Theme.h"

using namespace bd::test::plugin_support;
namespace draw = bd::plugin::ui::draw;
using bd::plugin::ui::mono;

namespace
{
    constexpr int kW = 360, kH = 80;

    using Painter = std::function<void (juce::Graphics&)>;

    juce::Image render (const Painter& paint)
    {
        juce::Image img (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.setColour (juce::Colours::white);
        g.setFont (mono (9.0f));
        paint (g);
        return img;
    }

    int litPixels (const juce::Image& img)
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readOnly);
        int n = 0;
        for (int y = 0; y < d.height; ++y)
            for (int x = 0; x < d.width; ++x)
                n += d.getPixelColour (x, y).getAlpha() != 0 ? 1 : 0;
        return n;
    }

    // true when both pictures are byte-equal and not blank (a blank pair would prove nothing)
    bool same (const Painter& oldWay, const Painter& newWay, bool mustDraw = true)
    {
        const auto a = render (oldWay), b = render (newWay);
        juce::Image::BitmapData da (a, juce::Image::BitmapData::readOnly), db (b, juce::Image::BitmapData::readOnly);
        if (mustDraw && litPixels (a) == 0)
            return false;
        for (int y = 0; y < kH; ++y)
            if (std::memcmp (da.getLinePointer (y), db.getLinePointer (y), static_cast<size_t> (kW) * 4u) != 0)
                return false;
        return true;
    }

    // ---- the old copies ----------------------------------------------------------------------------------------------

    void oldVline (juce::Graphics& g, int x, float y0, float y1) { g.fillRect (static_cast<float> (x), y0, 1.0f, y1 - y0); }
    void oldHline (juce::Graphics& g, float x0, float x1, int y) { g.fillRect (x0, static_cast<float> (y), x1 - x0, 1.0f); }

    // LayerSample.cpp:42, PanelFilter.cpp:77 (j = right / centred / left)
    void oldLabelSample (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 80.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f),
                    j == juce::Justification::right ? juce::Justification::centredRight
                    : j == juce::Justification::centred ? juce::Justification::centred
                                                        : juce::Justification::centredLeft,
                    false);
    }

    // LayerNoise.cpp:56, PanelLayer.cpp:51
    void oldLabelNoise (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 110.0f;
        const float left = j == juce::Justification::centredRight ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    // PanelWide.cpp:39
    void oldTextWide (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, float w = 150.0f)
    {
        float left = x;
        if (j == juce::Justification::centredRight)
            left = x - w;
        else if (j == juce::Justification::centred)
            left = x - w * 0.5f;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    // PanelWave.cpp:105 (without the colour and font lines)
    void oldTextWave (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, float w = 200.0f)
    {
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    // PanelClip.cpp:73 (without the colour and font lines)
    void oldLabelClip (juce::Graphics& g, const juce::String& text, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 160.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (text, juce::Rectangle<float> (left, yMid - 7.0f, w, 14.0f), j, false);
    }

    // StageView.cpp:41
    void oldStageText (juce::Graphics& g, const juce::String& s, double x, double y, bool centred)
    {
        const float fx = static_cast<float> (x), fy = static_cast<float> (y);
        if (centred)
            g.drawText (s, juce::Rectangle<float> (fx - 80.0f, fy - 6.0f, 160.0f, 12.0f), juce::Justification::centred, false);
        else
            g.drawText (s, juce::Rectangle<float> (fx, fy - 6.0f, 400.0f, 12.0f), juce::Justification::centredLeft, false);
    }

    // WaveLayer.cpp:91 (without the colour line)
    void oldWord (juce::Graphics& g, const juce::String& text, double x, double y, bool centred)
    {
        const float fx = static_cast<float> (x), fy = static_cast<float> (y);
        if (centred)
            g.drawText (text, juce::Rectangle<float> (fx - 40.0f, fy - 6.0f, 80.0f, 12.0f), juce::Justification::centred, false);
        else
            g.drawText (text, juce::Rectangle<float> (fx, fy - 6.0f, 60.0f, 12.0f), juce::Justification::centredLeft, false);
    }

    // PanelClip.cpp:83 (the fill) and PanelWave.cpp:114 (the fill)
    void oldPlateClip (juce::Graphics& g, const juce::String& text, float x, float yMid, bool alignRight)
    {
        const float w = juce::GlyphArrangement::getStringWidth (mono (9.0f), text);
        const float x0 = alignRight ? x - w : x;
        g.setColour (juce::Colours::black.withAlpha (0.72f));
        g.fillRect (x0 - 3.0f, yMid - 7.0f, w + 6.0f, 14.0f);
    }
    void oldPlateWave (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        const float w = juce::GlyphArrangement::getStringWidth (mono (9.0f), s);
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRect (left - 3.0f, yMid - 6.0f, w + 6.0f, 12.0f);
    }

    // PanelClip.cpp:109 = PanelWave.cpp:123
    void oldPolyline (juce::Path& p, const std::vector<juce::Point<float>>& pts)
    {
        for (size_t i = 0; i < pts.size(); ++i)
        {
            if (i == 0)
                p.startNewSubPath (pts[i]);
            else
                p.lineTo (pts[i]);
        }
    }

    // PanelWide.cpp:49
    juce::Path oldPolylineXY (const std::vector<float>& xs, const std::vector<float>& ys)
    {
        juce::Path p;
        for (size_t i = 0; i < xs.size(); ++i)
            if (i == 0)
                p.startNewSubPath (xs[i], ys[i]);
            else
                p.lineTo (xs[i], ys[i]);
        return p;
    }

    // MixStrip.cpp:50, 137; PanelClip.cpp:101
    void oldDotted (juce::Graphics& g, float x0, float x1, float y, float on, float off)
    {
        const float yy = std::floor (y);
        for (float x = x0; x < x1; x += on + off)
            g.fillRect (x, yy, std::min (on, x1 - x), 1.0f);
    }
    void oldDashedRect (juce::Graphics& g, juce::Rectangle<float> r, float on, float off)
    {
        oldDotted (g, r.getX(), r.getRight(), r.getY(), on, off);
        oldDotted (g, r.getX(), r.getRight(), r.getBottom() - 1.0f, on, off);
        for (float y = r.getY(); y < r.getBottom(); y += on + off)
        {
            g.fillRect (r.getX(), y, 1.0f, std::min (on, r.getBottom() - y));
            g.fillRect (r.getRight() - 1.0f, y, 1.0f, std::min (on, r.getBottom() - y));
        }
    }
    void oldDashedH (juce::Graphics& g, double y, float x1)
    {
        const float yy = static_cast<float> (std::floor (y));
        for (float x = 0.0f; x < x1; x += 5.0f)
            g.fillRect (x, yy, std::min (2.0f, x1 - x), 1.0f);
    }

    // PanelWide.cpp:60, PanelDirt.cpp:891, PanelWave.cpp:682, PanelLayer.cpp:1075, LayerNoise.cpp:795, StageEditor.cpp:1399
    void oldDashedFill (juce::Graphics& g, const juce::Path& p, float thickness, float on, float off)
    {
        const float dashes[] = { on, off };
        juce::Path d;
        juce::PathStrokeType (thickness).createDashedStroke (d, p, dashes, 2);
        g.fillPath (d);
    }
    void oldDashedFillStroke (juce::Graphics& g, const juce::Path& p, const juce::PathStrokeType& st, float on, float off)
    {
        juce::Path dashed;
        const float dash[] = { on, off };
        st.createDashedStroke (dashed, p, dash, 2);
        g.fillPath (dashed);
    }

    // PanelDirt.cpp:94
    std::vector<juce::String> oldWrapDirt (const juce::String& text, const juce::Font& font, float width)
    {
        std::vector<juce::String> lines;
        juce::StringArray words;
        words.addTokens (text, " ", "");
        words.removeEmptyStrings();
        juce::String cur;
        for (auto w : words)
        {
            const auto next = cur.isEmpty() ? w : cur + " " + w;
            if (cur.isNotEmpty() && juce::GlyphArrangement::getStringWidth (font, next) > width)
            {
                lines.push_back (cur);
                cur = w;
            }
            else
                cur = next;
        }
        if (cur.isNotEmpty())
            lines.push_back (cur);
        return lines;
    }

    // PanelWave.cpp:29
    std::vector<juce::String> oldWrapWave (const juce::Font& f, const juce::String& text, float w)
    {
        std::vector<juce::String> out;
        juce::StringArray words;
        words.addTokens (text, " ", "");
        juce::String cur;
        for (const auto& word : words)
        {
            const auto t = cur.isEmpty() ? word : cur + " " + word;
            if (juce::GlyphArrangement::getStringWidth (f, t) > w && cur.isNotEmpty())
            {
                out.push_back (cur);
                cur = word;
            }
            else
                cur = t;
        }
        if (cur.isNotEmpty())
            out.push_back (cur);
        return out;
    }

    juce::Path wobblyPath()
    {
        juce::Path p;
        p.startNewSubPath (6.0f, 40.0f);
        p.cubicTo (60.0f, 2.0f, 120.0f, 78.0f, 200.0f, 30.0f);
        p.quadraticTo (260.0f, 5.0f, 340.0f, 50.0f);
        return p;
    }

    std::vector<juce::Point<float>> somePoints()
    {
        return { { 4.0f, 60.0f }, { 30.5f, 20.25f }, { 77.0f, 44.0f }, { 120.75f, 10.0f }, { 200.0f, 70.5f }, { 333.3f, 33.3f } };
    }

    const juce::Justification kJs[] = { juce::Justification::left,        juce::Justification::right,       juce::Justification::centred,
                                        juce::Justification::centredLeft, juce::Justification::centredRight };
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_vline_hline_same_bytes", "[drawutil]")
{
    CHECK (same ([] (juce::Graphics& g) { oldVline (g, 17, 3.0f, 71.5f); oldHline (g, 5.5f, 300.0f, 40); },
                 [] (juce::Graphics& g) { draw::vline (g, 17, 3.0f, 71.5f); draw::hline (g, 5.5f, 300.0f, 40); }));
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_label_all_variants_same_bytes", "[drawutil]")
{
    const juce::String texts[] = { "440 Hz", "-12 dB", "attack", "" };
    const float xs[] = { 10.0f, 150.5f, 330.0f };
    const draw::LabelBox box80 { 80.0f, 12.0f, 6.0f }, box110 { 110.0f, 12.0f, 6.0f }, box150 { 150.0f, 12.0f, 6.0f },
        box200 { 200.0f, 12.0f, 6.0f }, box160 { 160.0f, 14.0f, 7.0f }, box160s { 160.0f, 12.0f, 6.0f },
        box400 { 400.0f, 12.0f, 6.0f }, box80w { 80.0f, 12.0f, 6.0f }, box60 { 60.0f, 12.0f, 6.0f };

    for (const auto& s : texts)
        for (const float x : xs)
        {
            const float y = 20.0f + x * 0.1f;
            // LayerSample, PanelFilter: right / centred / left become centredRight / centred / centredLeft at the call
            CHECK (same ([&] (juce::Graphics& g) { oldLabelSample (g, s, x, y, juce::Justification::right); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centredRight, box80); },
                         s.isNotEmpty()));
            CHECK (same ([&] (juce::Graphics& g) { oldLabelSample (g, s, x, y, juce::Justification::centred); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centred, box80); }, s.isNotEmpty()));
            CHECK (same ([&] (juce::Graphics& g) { oldLabelSample (g, s, x, y, juce::Justification::left); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centredLeft, box80); }, s.isNotEmpty()));

            // LayerNoise, PanelLayer, PanelWide: j straight through (centredRight, centred, centredLeft)
            for (const auto j : { juce::Justification::centredRight, juce::Justification::centred, juce::Justification::centredLeft })
            {
                CHECK (same ([&] (juce::Graphics& g) { oldLabelNoise (g, s, x, y, j); },
                             [&] (juce::Graphics& g) { draw::label (g, s, x, y, j, box110); }, s.isNotEmpty()));
                CHECK (same ([&] (juce::Graphics& g) { oldTextWide (g, s, x, y, j); },
                             [&] (juce::Graphics& g) { draw::label (g, s, x, y, j, box150); }, s.isNotEmpty()));
                CHECK (same ([&] (juce::Graphics& g) { oldTextWide (g, s, x, y, j, 90.0f); },
                             [&] (juce::Graphics& g) { draw::label (g, s, x, y, j, { 90.0f, 12.0f, 6.0f }); }, s.isNotEmpty()));
            }

            // PanelWave, PanelClip: left / right / centred straight through
            for (const auto j : { juce::Justification::left, juce::Justification::right, juce::Justification::centred })
            {
                CHECK (same ([&] (juce::Graphics& g) { oldTextWave (g, s, x, y, j); },
                             [&] (juce::Graphics& g) { draw::label (g, s, x, y, j, box200); }, s.isNotEmpty()));
                CHECK (same ([&] (juce::Graphics& g) { oldLabelClip (g, s, x, y, j); },
                             [&] (juce::Graphics& g) { draw::label (g, s, x, y, j, box160); }, s.isNotEmpty()));
            }

            // StageView::text and WaveLayer::word
            CHECK (same ([&] (juce::Graphics& g) { oldStageText (g, s, x, y, true); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centred, box160s); }, s.isNotEmpty()));
            CHECK (same ([&] (juce::Graphics& g) { oldStageText (g, s, x, y, false); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centredLeft, box400); }, s.isNotEmpty()));
            CHECK (same ([&] (juce::Graphics& g) { oldWord (g, s, x, y, true); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centred, box80w); }, s.isNotEmpty()));
            CHECK (same ([&] (juce::Graphics& g) { oldWord (g, s, x, y, false); },
                         [&] (juce::Graphics& g) { draw::label (g, s, x, y, juce::Justification::centredLeft, box60); }, s.isNotEmpty()));
        }
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_plate_same_bytes", "[drawutil]")
{
    const juce::String s = "peak 0.0 dB";
    const float w = juce::GlyphArrangement::getStringWidth (mono (9.0f), s);
    for (const bool right : { false, true })
    {
        const float x = 150.0f, y = 30.0f, x0 = right ? x - w : x;
        CHECK (same ([&] (juce::Graphics& g) { oldPlateClip (g, s, x, y, right); },
                     [&] (juce::Graphics& g) { draw::plate (g, { x0 - 3.0f, y - 7.0f, w + 6.0f, 14.0f }, 0.72f); }));
    }
    for (const auto j : { juce::Justification::left, juce::Justification::right, juce::Justification::centred })
    {
        const float x = 150.0f, y = 30.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        CHECK (same ([&] (juce::Graphics& g) { oldPlateWave (g, s, x, y, j); },
                     [&] (juce::Graphics& g) { draw::plate (g, { left - 3.0f, y - 6.0f, w + 6.0f, 12.0f }, 0.8f); }));
    }
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_polyline_and_pathOf_same_path_and_pixels", "[drawutil]")
{
    const auto pts = somePoints();
    juce::Path a, b;
    oldPolyline (a, pts);
    draw::polyline (b, pts);
    CHECK (a.toString() == b.toString());
    CHECK_FALSE (a.isEmpty());
    juce::Path e1, e2;
    oldPolyline (e1, {});
    draw::polyline (e2, {});
    CHECK (e1.toString() == e2.toString());

    std::vector<float> xs, ys;
    for (const auto& p : pts)
    {
        xs.push_back (p.x);
        ys.push_back (p.y);
    }
    const auto viaPathOf = draw::pathOf (static_cast<int> (pts.size()), [&] (int i) { return pts[static_cast<size_t> (i)]; });
    CHECK (oldPolylineXY (xs, ys).toString() == viaPathOf.toString());
    CHECK (a.toString() == viaPathOf.toString());
    CHECK (draw::pathOf (0, [] (int) { return juce::Point<float>(); }).isEmpty());
    CHECK (draw::pathOf (1, [] (int) { return juce::Point<float> (3.0f, 4.0f); }).toString()
           == oldPolylineXY ({ 3.0f }, { 4.0f }).toString());

    CHECK (same ([&] (juce::Graphics& g) { g.strokePath (a, juce::PathStrokeType (1.5f)); },
                 [&] (juce::Graphics& g) { g.strokePath (viaPathOf, juce::PathStrokeType (1.5f)); }));
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_dots_and_dashes_same_bytes", "[drawutil]")
{
    // MixStrip::dotted, dashedRect; PanelClip::dashedH = dottedH (0, x1, floor (y), 2, 3)
    for (const auto& [on, off] : { std::pair { 2.0f, 4.0f }, std::pair { 4.0f, 4.0f }, std::pair { 1.5f, 2.5f } })
    {
        CHECK (same ([&] (juce::Graphics& g) { oldDotted (g, 7.25f, 311.5f, 33.7f, on, off); },
                     [&] (juce::Graphics& g) { draw::dottedH (g, 7.25f, 311.5f, 33.7f, on, off); }));
        CHECK (same ([&] (juce::Graphics& g) { oldDashedRect (g, { 10.5f, 8.5f, 300.0f, 61.0f }, on, off); },
                     [&] (juce::Graphics& g) { draw::dashedRect (g, { 10.5f, 8.5f, 300.0f, 61.0f }, on, off); }));
    }
    for (const double y : { 12.0, 12.6, 40.99 })
        CHECK (same ([&] (juce::Graphics& g) { oldDashedH (g, y, 303.0f); },
                     [&] (juce::Graphics& g) { draw::dottedH (g, 0.0f, 303.0f, static_cast<float> (std::floor (y)), 2.0f, 3.0f); }));

    const auto p = wobblyPath();
    for (const auto& [on, off, th] : { std::tuple { 2.0f, 3.0f, 1.0f }, std::tuple { 4.0f, 4.0f, 1.0f }, std::tuple { 3.0f, 3.0f, 2.5f } })
        CHECK (same ([&] (juce::Graphics& g) { oldDashedFill (g, p, th, on, off); },
                     [&] (juce::Graphics& g) { draw::dashedStroke (g, p, th, { on, off }); }));

    const juce::PathStrokeType st (1.8f, juce::PathStrokeType::mitered, juce::PathStrokeType::square);
    CHECK (same ([&] (juce::Graphics& g) { oldDashedFillStroke (g, p, st, 3.0f, 3.0f); },
                 [&] (juce::Graphics& g) { draw::dashedStroke (g, p, st, { 3.0f, 3.0f }); }));

    juce::Path r;
    r.addRectangle (juce::Rectangle<float> (12.5f, 10.5f, 200.0f, 40.0f));
    CHECK (same ([&] (juce::Graphics& g) { oldDashedFill (g, r, 1.0f, 4.0f, 4.0f); },
                 [&] (juce::Graphics& g) { draw::dashedStroke (g, r, 1.0f, { 4.0f, 4.0f }); }));
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_wrapWords_same_lines", "[drawutil]")
{
    const juce::String texts[] = {
        "",
        "one",
        "crest: sideways = lean left / right, up / down = shape sub: up / down = level, sideways = octave",
        "  leading and  double   spaces  in the middle  ",
        "averyveryveryverylongwordthatdoesnotfitanywhere short",
        "a b c d e f g h i j k l m n o p q r s t u v w x y z",
    };
    const juce::Font fonts[] = { mono (9.0f), mono (11.0f, 700) };
    for (const auto& t : texts)
        for (const auto& f : fonts)
            for (const float w : { 0.0f, 20.0f, 60.0f, 111.5f, 200.0f, 400.0f, 5000.0f })
            {
                CHECK (draw::wrapWords (f, t, w, true) == oldWrapDirt (t, f, w));
                CHECK (draw::wrapWords (f, t, w, false) == oldWrapWave (f, t, w));
            }
    // the text really wraps (not all one-liners)
    CHECK (draw::wrapWords (fonts[0], texts[2], 111.5f, true).size() > 2);
}

TEST_CASE_METHOD (PluginTestFixture, "drawutil_cachedSvgPath_parsed_once_same_shape", "[drawutil]")
{
    static const char kA[] = "M2 12H9V2H12V12H24";
    static const char kB[] = "M1 7C5 0 9 0 13 7S21 14 25 7";
    const auto& a1 = draw::cachedSvgPath (kA);
    const auto& a2 = draw::cachedSvgPath (kA);
    const auto& b1 = draw::cachedSvgPath (kB);
    CHECK (&a1 == &a2);
    CHECK (&a1 != &b1);
    CHECK (a1.toString() == juce::Drawable::parseSVGPath (kA).toString());
    CHECK (b1.toString() == juce::Drawable::parseSVGPath (kB).toString());
    CHECK_FALSE (a1.isEmpty());
    // the earlier reference stays valid after more shapes were added
    CHECK (a1.toString() == juce::Drawable::parseSVGPath (kA).toString());
}
