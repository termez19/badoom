// W2-A: the shared frame of the spectrum pictures (plugin/ui/SpecFrame.h) draws bit for bit what the panels' own copies
// drew. The old bodies of PanelFilter, LayerSample, LayerNoise and PanelLayer are repeated here in their old form (the
// panels still own theirs until they move to the shared frame, W3); old and new are drawn into two software ARGB images of
// one size and the bytes are compared row by row. PanelWide only takes the axis maths and the point table is its own.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/ui/DrawUtil.h"
#include "plugin/ui/LayerNoise.h"
#include "plugin/ui/LayerSample.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PanelWide.h"
#include "plugin/ui/SpecFrame.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

using namespace bd::test::plugin_support;
namespace spec = bd::plugin::ui::spec;
namespace draw = bd::plugin::ui::draw;
using bd::plugin::ui::clampD;
using bd::plugin::ui::jsRound;
using bd::plugin::ui::mono;
namespace grey = bd::plugin::ui::grey;

namespace
{
    constexpr int kImgW = 400, kImgH = 200;

    using Painter = std::function<void (juce::Graphics&)>;

    juce::Image render (const Painter& paint)
    {
        juce::Image img (juce::Image::ARGB, kImgW, kImgH, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        paint (g);
        return img;
    }

    int litPixels (const juce::Image& img)
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readOnly);
        int n = 0;
        for (int y = 0; y < d.height; ++y)
            for (int x = 0; x < d.width; ++x)
            {
                const auto c = d.getPixelColour (x, y);
                n += (c.getRed() | c.getGreen() | c.getBlue()) != 0 ? 1 : 0;
            }
        return n;
    }

    // true when both pictures are byte-equal and not blank (a blank pair would prove nothing)
    bool same (const Painter& oldWay, const Painter& newWay)
    {
        const auto a = render (oldWay), b = render (newWay);
        juce::Image::BitmapData da (a, juce::Image::BitmapData::readOnly), db (b, juce::Image::BitmapData::readOnly);
        if (litPixels (a) == 0)
            return false;
        for (int y = 0; y < kImgH; ++y)
            if (std::memcmp (da.getLinePointer (y), db.getLinePointer (y), static_cast<size_t> (kImgW) * 4u) != 0)
                return false;
        return true;
    }

    std::uint64_t bitsOf (double v)
    {
        std::uint64_t b = 0;
        std::memcpy (&b, &v, sizeof b);
        return b;
    }

    // ---- the old copies: the helpers of the panels ---------------------------------------------------------------------

    void oldVline (juce::Graphics& g, int x, float y0, float y1) { g.fillRect (static_cast<float> (x), y0, 1.0f, y1 - y0); }
    void oldHline (juce::Graphics& g, float x0, float x1, int y) { g.fillRect (x0, static_cast<float> (y), x1 - x0, 1.0f); }

    // PanelFilter.cpp:75 / LayerSample.cpp:42: right, centred and left (the caller's j is mapped to the drawn one), w 80
    void oldLabelFilterSample (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 80.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f),
                    j == juce::Justification::right ? juce::Justification::centredRight
                    : j == juce::Justification::centred ? juce::Justification::centred
                                                        : juce::Justification::centredLeft,
                    false);
    }

    // LayerNoise.cpp:56 / PanelLayer.cpp:51: j is the drawn one, w 110
    void oldLabelNoiseLayer (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 110.0f;
        const float left = j == juce::Justification::centredRight ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    // ---- the old copies: the axes ----------------------------------------------------------------------------------------

    // PanelFilter.cpp:118 and :120 (kPicW 384, kT 6, kB 170, kTopDb 15, kBotDb -39)
    double oldFilterX (double hz) { return std::log (hz / 20.0) / std::log (1000.0) * 384; }
    double oldFilterY (double db) { return 6.0 + (15.0 - db) / (15.0 - -39.0) * (170.0 - 6.0); }
    // LayerSample.cpp:124 and :126 (kWidth 382, kSpecT 6, kSpecB 76, 15 / -39)
    double oldSampleX (double hz) { return std::log (hz / 20.0) / std::log (1000.0) * 382; }
    double oldSampleY (double db) { return 6.0 + (15.0 - db) / (15.0 - -39.0) * (76.0 - 6.0); }
    // LayerNoise.cpp:108 and :118 (kWidth 382, kTop 6, kBase 128, 12 / -36)
    double oldNoiseX (double hz) { return std::log (clampD (hz, 20.0, 20000.0) / 20.0) / std::log (1000.0) * 382; }
    double oldNoiseY (double db) { return 6.0 + (12.0 - db) / (12.0 - -36.0) * (128.0 - 6.0); }
    // PanelWide.cpp:71 (kX0 16, kX1 358)
    double oldWideX (double hz) { return 16.0 + std::log (hz / 20.0) / std::log (1000.0) * (358.0 - 16.0); }

    const spec::Axes kFilter { 0.0, 6.0, 384.0, 170.0, 15.0, -39.0 };
    const spec::Axes kSample { 0.0, 6.0, 382.0, 76.0, 15.0, -39.0 };
    const spec::Axes kNoise { 0.0, 6.0, 382.0, 128.0, 12.0, -36.0 };
    const spec::Axes kWide { 16.0, 0.0, 358.0 - 16.0, 0.0, 0.0, 0.0 };

    // ---- the old copies: the grid, the labels, the dB rows ------------------------------------------------------------

    template <class XOf>
    void oldGrid (juce::Graphics& g, XOf xOf, float top, float bot)
    {
        for (double dec = 10.0; dec <= 10000.0; dec *= 10.0)
            for (int m = 1; m <= 9; ++m)
            {
                const double f = dec * m;
                if (f < 20.0 || f > 20000.0)
                    continue;
                g.setColour (m == 1 ? grey::line2 : grey::line4);
                oldVline (g, static_cast<int> (jsRound (xOf (f))), top, bot);
            }
    }

    // PanelFilter.cpp:483-512
    void oldFilterFrame (juce::Graphics& g)
    {
        const float w = 384.0f, top = 6.0f, bot = 170.0f;
        oldGrid (g, oldFilterX, top, bot);
        g.setFont (mono (9.0f));
        g.setColour (grey::t3);
        constexpr double kLabelHz[] = { 100.0, 1000.0, 10000.0 };
        constexpr const char* kLabelTxt[] = { "100", "1k", "10k" };
        for (int i = 0; i < 3; ++i)
            oldLabelFilterSample (g, kLabelTxt[i], static_cast<float> (jsRound (oldFilterX (kLabelHz[i]))), bot + 12.0f, juce::Justification::centred);
        oldLabelFilterSample (g, "20", 0.0f, bot + 12.0f, juce::Justification::left);
        oldLabelFilterSample (g, "20k", w, bot + 12.0f, juce::Justification::right);
        for (int db : { 12, 0, -12, -24, -36 })
        {
            const int y = static_cast<int> (jsRound (oldFilterY (db)));
            g.setColour (db == 0 ? grey::dim : grey::line3);
            oldHline (g, 0.0f, w, y);
            g.setColour (juce::Colour (0xff444444));
            oldLabelFilterSample (g, juce::String (db > 0 ? "+" : "") + juce::String (db), w - 3.0f, static_cast<float> (y) + 0.5f - 7.0f, juce::Justification::right);
        }
    }

    // LayerSample.cpp:601-632 (with a frame of the given height: the real one is 70 px, so the +12 caption is hidden)
    void oldSampleFrame (juce::Graphics& g, float top, float bot)
    {
        const float w = 382.0f;
        auto yOf = [top, bot] (double db) { return top + (15.0 - db) / (15.0 - -39.0) * (bot - top); };
        oldGrid (g, oldSampleX, top, bot);
        g.setFont (mono (9.0f));
        g.setColour (juce::Colour (0xff555555));
        constexpr double kLabelHz[] = { 100.0, 1000.0, 10000.0 };
        constexpr const char* kLabelTxt[] = { "100", "1k", "10k" };
        for (int i = 0; i < 3; ++i)
            oldLabelFilterSample (g, kLabelTxt[i], static_cast<float> (jsRound (oldSampleX (kLabelHz[i]))), bot + 12.0f, juce::Justification::centred);
        oldLabelFilterSample (g, "20", 0.0f, bot + 12.0f, juce::Justification::left);
        oldLabelFilterSample (g, "20k", w, bot + 12.0f, juce::Justification::right);
        for (int db : { 12, 0, -12, -24, -36 })
        {
            const int y = static_cast<int> (jsRound (yOf (db)));
            g.setColour (db == 0 ? grey::dim : grey::line3);
            oldHline (g, 0.0f, w, y);
            if (db == 12 && bot - top < 100.0f)
                continue;
            g.setColour (juce::Colour (0xff444444));
            oldLabelFilterSample (g, juce::String (db > 0 ? "+" : "") + juce::String (db), w - 3.0f, static_cast<float> (db == 12 ? y + 7 : y - 7), juce::Justification::right);
        }
    }

    // LayerNoise.cpp:703-727 and PanelLayer.cpp:502-527 (both texts are the same; the label helper is each panel's own)
    template <class Label>
    void oldNoiseLayerFrame (juce::Graphics& g, Label label, double (*xOf) (double), double (*yOf) (double))
    {
        const float w = 382.0f, top = 6.0f, base = 128.0f;
        oldGrid (g, xOf, top, base);
        g.setFont (mono (9.0f));
        g.setColour (grey::t3);
        label (g, "100", static_cast<float> (jsRound (xOf (100.0))), base + 12.0f, juce::Justification::centred);
        label (g, "1k", static_cast<float> (jsRound (xOf (1000.0))), base + 12.0f, juce::Justification::centred);
        label (g, "10k", static_cast<float> (jsRound (xOf (10000.0))), base + 12.0f, juce::Justification::centred);
        label (g, "20", 0.0f, base + 12.0f, juce::Justification::centredLeft);
        label (g, "20k", w, base + 12.0f, juce::Justification::centredRight);
        for (int db : { 12, 0, -12, -24, -36 })
        {
            const int y = static_cast<int> (jsRound (yOf (db)));
            g.setColour (db == 0 ? grey::dim : grey::line3);
            oldHline (g, 0.0f, w, y);
            g.setColour (juce::Colour (0xff444444));
            label (g, juce::String (db > 0 ? "+" : "") + juce::String (db), w - 3.0f, static_cast<float> (y) + (db == 12 ? 7.0f : -7.0f) + 0.5f,
                   juce::Justification::centredRight);
        }
    }

    // ---- the new way: the frame of a panel through spec:: ----------------------------------------------------------------

    void newFrame (juce::Graphics& g, const spec::Axes& a, juce::Colour hzColour, draw::LabelBox box, const spec::DbRowStyle& rows)
    {
        spec::drawDecadeGrid (g, a);
        g.setFont (mono (9.0f));
        spec::drawHzLabels (g, a, hzColour, box);
        spec::drawDbRows (g, a, { 12, 0, -12, -24, -36 }, rows);
    }

    // ---- the sound's spectrum: a fixed curve that goes above the top, below the bottom and in between ------------------

    double testDb (int i)
    {
        return -6.0 + 30.0 * std::sin (i * 0.11) - 20.0 * std::cos (i * 0.037) - (i > 150 ? 40.0 : 0.0) + (i % 17) * 0.5;
    }

    // the old area bodies
    // PanelFilter.cpp:521 and LayerSample.cpp:645 (n = 161 both, the lambda takes the dB of a point)
    template <class Fn, class YOf>
    void oldArea (juce::Graphics& g, float w, float bot, Fn fn, YOf yOf, juce::Colour col, float alpha)
    {
        auto X = [w] (int i) { return static_cast<float> (i) / 160.0f * w; };
        juce::Path p;
        p.startNewSubPath (0.0f, bot);
        for (int i = 0; i <= 160; ++i)
            p.lineTo (X (i), std::min (bot, static_cast<float> (yOf (fn (i)))));
        p.lineTo (w, bot);
        p.closeSubPath();
        g.setColour (col.withAlpha (alpha));
        g.fillPath (p);
    }
}

TEST_CASE ("spec::pointHz and the table are the old pow, bit for bit, for all 161 points", "[specframe]")
{
    const auto& t = spec::pointHzTable();
    REQUIRE (t.size() == 161u);
    for (int i = 0; i < 161; ++i)
    {
        const double old = 20.0 * std::pow (1000.0, i / 160.0);   // LayerNoise.cpp:67, PanelLayer.cpp:61, PanelFilter.cpp:66
        REQUIRE (bitsOf (t[static_cast<size_t> (i)]) == bitsOf (old));
        REQUIRE (bitsOf (spec::pointHz (i)) == bitsOf (old));
    }
    // the same object every call (computed once)
    REQUIRE (&spec::pointHzTable() == &t);
    REQUIRE (t.front() == 20.0);
    REQUIRE (t.back() > 19999.0);
}

TEST_CASE ("spec::Axes give the old xOfHz / yOfDb of every panel, bit for bit", "[specframe]")
{
    for (int k = 0; k <= 2000; ++k)
    {
        const double hz = 20.0 * std::pow (1000.0, k / 2000.0), db = 20.0 - 70.0 * k / 2000.0;
        REQUIRE (bitsOf (kFilter.xOfHz (hz)) == bitsOf (oldFilterX (hz)));
        REQUIRE (bitsOf (kFilter.yOfDb (db)) == bitsOf (oldFilterY (db)));
        REQUIRE (bitsOf (kSample.xOfHz (hz)) == bitsOf (oldSampleX (hz)));
        REQUIRE (bitsOf (kSample.yOfDb (db)) == bitsOf (oldSampleY (db)));
        REQUIRE (bitsOf (kNoise.xOfHz (hz)) == bitsOf (oldNoiseX (hz)));   // in range the clamp changes nothing
        REQUIRE (bitsOf (kNoise.yOfDb (db)) == bitsOf (oldNoiseY (db)));
        REQUIRE (bitsOf (kWide.xOfHz (hz)) == bitsOf (oldWideX (hz)));

        // and the panels' own statics (they keep their signatures; their bodies may call the frame later)
        using namespace bd::plugin::ui;
        REQUIRE (bitsOf (kFilter.xOfHz (hz)) == bitsOf (PanelFilter::xOfHz (hz)));
        REQUIRE (bitsOf (kFilter.yOfDb (db)) == bitsOf (PanelFilter::yOfDb (db)));
        REQUIRE (bitsOf (kSample.xOfHz (hz)) == bitsOf (LayerSample::xOfHz (hz)));
        REQUIRE (bitsOf (kSample.yOfDb (db)) == bitsOf (LayerSample::yOfDb (db)));
        REQUIRE (bitsOf (kNoise.xOfHz (hz)) == bitsOf (LayerNoise::xOfHz (hz)));
        REQUIRE (bitsOf (kNoise.yOfDb (db)) == bitsOf (LayerNoise::yOfDb (db)));
        REQUIRE (bitsOf (kWide.xOfHz (hz)) == bitsOf (PanelWide::xOfHz (hz)));
    }
    // LayerNoise::xOfHz clamps hz first; the caller keeps the clamp when it moves to the frame
    for (double hz : { 1.0, 10.0, 19.9, 20000.1, 50000.0 })
        REQUIRE (bitsOf (kNoise.xOfHz (clampD (hz, 20.0, 20000.0))) == bitsOf (oldNoiseX (hz)));
}

TEST_CASE ("spec frame: FILTER grid, labels and dB rows", "[specframe]")
{
    const spec::DbRowStyle rows { grey::axis, { 80.0f, 12.0f, 6.0f }, -7.0f, -7.0f, 0.5f };
    REQUIRE (same ([] (juce::Graphics& g) { oldFilterFrame (g); },
                   [&] (juce::Graphics& g) { newFrame (g, kFilter, grey::t3, { 80.0f, 12.0f, 6.0f }, rows); }));
}

TEST_CASE ("spec frame: sample layer grid, labels and dB rows (the +12 caption hidden in a low frame, shown in a tall one)", "[specframe]")
{
    const spec::DbRowStyle rows { grey::axis, { 80.0f, 12.0f, 6.0f }, -7.0f, 7.0f, 0.0f, 100.0f };
    REQUIRE (same ([] (juce::Graphics& g) { oldSampleFrame (g, 6.0f, 76.0f); },
                   [&] (juce::Graphics& g) { newFrame (g, kSample, juce::Colour (0xff555555), { 80.0f, 12.0f, 6.0f }, rows); }));

    // a taller frame (the 12 dB row keeps its caption): the old body with the same limit, another bottom
    const spec::Axes tall { 0.0, 6.0, 382.0, 150.0, 15.0, -39.0 };
    REQUIRE (same ([] (juce::Graphics& g) { oldSampleFrame (g, 6.0f, 150.0f); },
                   [&] (juce::Graphics& g) { newFrame (g, tall, juce::Colour (0xff555555), { 80.0f, 12.0f, 6.0f }, rows); }));
}

TEST_CASE ("spec frame: noise layer and layer panel grid, labels and dB rows", "[specframe]")
{
    const spec::DbRowStyle rows { grey::axis, { 110.0f, 12.0f, 6.0f }, -7.0f, 7.0f, 0.5f };
    const auto paintNew = [&] (juce::Graphics& g) { newFrame (g, kNoise, grey::t3, { 110.0f, 12.0f, 6.0f }, rows); };
    // LayerNoise.cpp:703 (its own xOfHz / yOfDb / label)
    REQUIRE (same ([] (juce::Graphics& g) { oldNoiseLayerFrame (g, oldLabelNoiseLayer, oldNoiseX, oldNoiseY); }, paintNew));
    // PanelLayer.cpp:502 (the same text, its own copy of the label, LayerNoise's axes)
    REQUIRE (same ([] (juce::Graphics& g) { oldNoiseLayerFrame (g, oldLabelNoiseLayer, bd::plugin::ui::LayerNoise::xOfHz, bd::plugin::ui::LayerNoise::yOfDb); },
                   paintNew));
}

TEST_CASE ("spec::fillSoundArea is the old area of FILTER, the sample layer, LayerNoise and PanelLayer", "[specframe]")
{
    using bd::plugin::ui::LayerNoise;
    const auto dbAt = [] (int i) { return testDb (i); };
    const auto dbCut = [] (int i) { return testDb (i) - 9.0 * std::sin (i * 0.2); };

    // PanelFilter.cpp:521: white 0.09 and the response over it in the panel's colour 0.3
    REQUIRE (same (
        [&] (juce::Graphics& g) {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (0, 0, 384, 170);
            oldArea (g, 384.0f, 170.0f, dbAt, oldFilterY, juce::Colours::white, 0.09f);
            oldArea (g, 384.0f, 170.0f, dbCut, oldFilterY, juce::Colour (0xff3a7bd5), 0.3f);
        },
        [&] (juce::Graphics& g) {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (0, 0, 384, 170);
            spec::fillSoundArea (g, kFilter, 161, dbAt, juce::Colours::white, 0.09f);
            spec::fillSoundArea (g, kFilter, 161, dbCut, juce::Colour (0xff3a7bd5), 0.3f);
        }));

    // LayerSample.cpp:645: white 0.07, the cut area 0.14 (off) or 0.26; 161 points (kPoints), the same lines
    for (float alpha : { 0.14f, 0.26f })
        REQUIRE (same (
            [&] (juce::Graphics& g) {
                oldArea (g, 382.0f, 76.0f, dbAt, oldSampleY, juce::Colours::white, 0.07f);
                oldArea (g, 382.0f, 76.0f, dbCut, oldSampleY, juce::Colour (0xffe0a030), alpha);
            },
            [&] (juce::Graphics& g) {
                spec::fillSoundArea (g, kSample, spec::kPoints, dbAt, juce::Colours::white, 0.07f);
                spec::fillSoundArea (g, kSample, spec::kPoints, dbCut, juce::Colour (0xffe0a030), alpha);
            }));

    // LayerNoise.cpp:737 and PanelLayer.cpp:534: the grey area, white 0.09 (the loop of the old one, written out)
    const auto oldGrey = [&] (juce::Graphics& g, double (*yOf) (double)) {
        const float w = 382.0f, base = 128.0f;
        auto X = [w] (int i) { return static_cast<float> (i) / 160.0f * w; };
        juce::Path p;
        p.startNewSubPath (0.0f, base);
        for (int i = 0; i <= 160; ++i)
            p.lineTo (X (i), std::min (base, static_cast<float> (yOf (testDb (i)))));
        p.lineTo (w, base);
        p.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.09f));
        g.fillPath (p);
    };
    const auto newGrey = [&] (juce::Graphics& g) { spec::fillSoundArea (g, kNoise, 161, dbAt, juce::Colours::white, 0.09f); };
    REQUIRE (same ([&] (juce::Graphics& g) { oldGrey (g, oldNoiseY); }, newGrey));
    REQUIRE (same ([&] (juce::Graphics& g) { oldGrey (g, LayerNoise::yOfDb); }, newGrey));
}
