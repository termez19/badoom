#include "plugin/ui/WaveLayer.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr double kSp = 48.0;   // samples per ms of the WaveView (S:808 SP)

    int scaleMilliOf (float s) noexcept { return static_cast<int> (std::lround (static_cast<double> (s) * 1000.0)); }

    // One point of the polyline of the wave: its place, the signal value and the ms it belongs to (heat, plates).
    struct Pt
    {
        float x, y, v;
        std::uint32_t ms;
    };

    // ---- grid canvas: one byte per pixel, the grey of the page is the value ------------------------------------

    struct Canvas
    {
        std::uint8_t* data;
        int stride, ox, oy, w, h;
        double s;

        // Fills the logical rectangle [x0, x1) x [y0, y1) with value v (replace, like the page's opaque greys),
        // at least one pixel thick, clipped to the canvas.
        void fill (double x0, double y0, double x1, double y1, std::uint8_t v) const noexcept
        {
            int px0 = static_cast<int> (std::lround (x0 * s)) - ox, px1 = static_cast<int> (std::lround (x1 * s)) - ox;
            int py0 = static_cast<int> (std::lround (y0 * s)) - oy, py1 = static_cast<int> (std::lround (y1 * s)) - oy;
            px1 = std::max (px1, px0 + 1);
            py1 = std::max (py1, py0 + 1);
            px0 = std::clamp (px0, 0, w);
            px1 = std::clamp (px1, 0, w);
            py0 = std::clamp (py0, 0, h);
            py1 = std::clamp (py1, 0, h);
            for (int y = py0; y < py1; ++y)
                std::fill (data + static_cast<std::ptrdiff_t> (y) * stride + px0, data + static_cast<std::ptrdiff_t> (y) * stride + px1, v);
        }
        // The page's hline / vline at the pixel row / column r (S:644-645: coordinate = round + 0.5, 1 px wide).
        void hline (double x0, double x1, double row, std::uint8_t v) const noexcept { fill (x0, row, x1, row + 1.0, v); }
        void vline (double col, double y0, double y1, std::uint8_t v) const noexcept { fill (col, y0, col + 1.0, y1, v); }
    };

    // Makes a one byte mask of the logical rectangle r at scale s: `lines` writes pixels, `words` draws text (the
    // Graphics has the logical transform; colour = white with the grey as alpha).
    template <typename Lines, typename Words>
    juce::Image makeMask (const juce::Rectangle<int>& r, float s, juce::Point<int>& origin, Lines&& lines, Words&& words)
    {
        const int ox = static_cast<int> (std::lround (static_cast<double> (r.getX()) * s));
        const int oy = static_cast<int> (std::lround (static_cast<double> (r.getY()) * s));
        const int w = static_cast<int> (std::lround (static_cast<double> (r.getWidth()) * s)) + 1;
        const int h = static_cast<int> (std::lround (static_cast<double> (r.getHeight()) * s)) + 1;
        origin = { ox, oy };
        juce::Image img (juce::Image::SingleChannel, w, h, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
            lines (Canvas { bd.data, bd.lineStride, ox, oy, w, h, static_cast<double> (s) });
        }
        {
            juce::Graphics g (img);
            g.addTransform (juce::AffineTransform::scale (s).translated (static_cast<float> (-ox), static_cast<float> (-oy)));
            g.setFont (mono (9.0f));
            words (g);
        }
        // The mask is drawn every frame: as premultiplied white (a, a, a, a) of a native image it is a plain blit; a one byte
        // alpha mask goes through a clip-to-mask fill that costs about four times more.
        juce::Image out (juce::Image::ARGB, w, h, false, juce::NativeImageType());
        {
            const juce::Image::BitmapData src (img, juce::Image::BitmapData::readOnly);
            juce::Image::BitmapData dst (out, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < h; ++y)
            {
                const auto* in = src.getLinePointer (y);
                auto* px = reinterpret_cast<juce::PixelARGB*> (dst.getLinePointer (y));
                for (int x = 0; x < w; ++x)
                    px[x].setARGB (in[x], in[x], in[x], in[x]);
            }
        }
        return out;
    }

    void word (juce::Graphics& g, const juce::String& text, double x, double y, std::uint8_t grey, bool centred)
    {
        g.setColour (juce::Colour::fromRGBA (255, 255, 255, grey));
        const float fx = static_cast<float> (x), fy = static_cast<float> (y);
        if (centred)
            g.drawText (text, juce::Rectangle<float> (fx - 40.0f, fy - 6.0f, 80.0f, 12.0f), juce::Justification::centred, false);
        else
            g.drawText (text, juce::Rectangle<float> (fx, fy - 6.0f, 60.0f, 12.0f), juce::Justification::centredLeft, false);
    }

    // The pitch lines of the page (S:663).
    constexpr double kPitchHz[] = { 50, 100, 200, 500, 1000, 2000 };

    // What the stage draws of a view (C6): the played picture; a view without it (an old or a hand-made one) shows raw.
    const std::vector<float>& signalOf (const bd::WaveView& v) noexcept { return v.played.empty() ? v.raw : v.played; }
    double signalEndMs (const bd::WaveView& v) noexcept
    {
        return v.played.empty() ? v.lenMs : (v.playedEndMs > 0.0 ? v.playedEndMs : static_cast<double> (v.played.size()) / kSp);
    }

    // The time step of the mockup grid (part3:44): the first of these that is at least 80 px wide.
    double tophStepMs (const bd::uimath::StageGeom& g)
    {
        for (const double st : { 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0 })
            if (st / g.V * (g.PR - g.PL) >= 80.0)
                return st;
        return 1000.0;
    }

    juce::String pitchText (double f)
    {
        if (f >= 1000)
            return juce::String (static_cast<int> (f / 1000)) + "k" + (f == 2000 ? " Hz" : "");
        return juce::String (static_cast<int> (f));
    }

    // ---- additive layers --------------------------------------------------------------------------------------

    inline std::uint8_t sat (int v) noexcept { return static_cast<std::uint8_t> (v > 255 ? 255 : v); }

    // The 'lighter' blend of the page: premultiplied channels added, saturating. src goes into dst where they overlap.
    void addInto (juce::Image& dst, juce::Point<int> dstOrigin, const GlowImage& src)
    {
        if (! dst.isValid() || ! src.image.isValid())
            return;
        const juce::Rectangle<int> a (dstOrigin.x, dstOrigin.y, dst.getWidth(), dst.getHeight());
        const juce::Rectangle<int> b (src.origin.x, src.origin.y, src.image.getWidth(), src.image.getHeight());
        const auto r = a.getIntersection (b);
        if (r.isEmpty())
            return;
        juce::Image::BitmapData d (dst, juce::Image::BitmapData::readWrite);
        juce::Image::BitmapData s (src.image, juce::Image::BitmapData::readOnly);
        for (int y = r.getY(); y < r.getBottom(); ++y)
        {
            auto* dp = reinterpret_cast<juce::PixelARGB*> (d.getLinePointer (y - dstOrigin.y)) + (r.getX() - dstOrigin.x);
            const auto* sp = reinterpret_cast<const juce::PixelARGB*> (s.getLinePointer (y - src.origin.y)) + (r.getX() - src.origin.x);
            for (int x = 0; x < r.getWidth(); ++x)
            {
                if (sp[x].getAlpha() == 0)
                    continue;
                dp[x].setARGB (sat (dp[x].getAlpha() + sp[x].getAlpha()), sat (dp[x].getRed() + sp[x].getRed()),
                               sat (dp[x].getGreen() + sp[x].getGreen()), sat (dp[x].getBlue() + sp[x].getBlue()));
            }
        }
    }

    juce::Path pathOf (const std::vector<Pt>& p)
    {
        juce::Path path;
        if (p.size() < 2)
            return path;
        path.preallocateSpace (static_cast<int> (3 * p.size() + 3));
        path.startNewSubPath (p[0].x, p[0].y);
        for (std::size_t i = 1; i < p.size(); ++i)
            path.lineTo (p[i].x, p[i].y);
        return path;
    }

    // The parts of the polyline where on(j) holds, as separate runs (page strokeRuns, S:1931).
    template <typename On>
    juce::Path runsOf (const std::vector<Pt>& p, On&& on)
    {
        juce::Path path;
        bool open = false;
        bool any = false;
        for (std::size_t j = 0; j < p.size(); ++j)
        {
            if (on (j))
            {
                if (open)
                    path.lineTo (p[j].x, p[j].y);
                else
                {
                    path.startNewSubPath (p[j].x, p[j].y);
                    open = true;
                }
                any = true;
            }
            else
                open = false;
        }
        if (! any)
            path.clear();
        return path;
    }

    // One hot step: one layer of a stroke with its blur, in the colour c (the page's torn style: white 0.6, bloom 1).
    void addHot (juce::Image& dst, juce::Point<int> origin, const juce::Path& path, juce::Colour c, GlowLayer layer, float scale)
    {
        if (path.isEmpty())
            return;
        const GlowRecipe r { { { layer, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } } }, 1 };
        addInto (dst, origin, GlowCache::bake (path, c, r, scale));
    }
}

double WaveLayer::thicknessOf (const bd::uimath::StageGeom& g) noexcept
{
    return std::clamp (g.pxPerMs() / 0.8, 0.45, 1.0);   // part3:21 (C9): a wide picture is not as dense
}

// ---- keys -------------------------------------------------------------------------------------------------------

bool WaveLayer::GeomKey::sameFrame (const GeomKey& o) const noexcept
{
    return W == o.W && H == o.H && PL == o.PL && PR == o.PR && PT == o.PT && PB == o.PB && WB == o.WB && ST == o.ST;
}

bool WaveLayer::GeomKey::operator== (const GeomKey& o) const noexcept
{
    return sameFrame (o) && V == o.V;
}

WaveLayer::GeomKey WaveLayer::keyOf (const bd::uimath::StageGeom& g) const noexcept
{
    return { g.W, g.H, g.PL, g.PR, g.PT, g.PB, g.WB, g.ST, g.V };
}

// ---- component --------------------------------------------------------------------------------------------------

WaveLayer::WaveLayer (UiContext& ctx) : ctx_ (ctx)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
}

WaveLayer::~WaveLayer() = default;   // the CacheBytesTokens give the bytes back

std::size_t WaveLayer::gridBytes() const noexcept { return frame_.token.bytes() + time_.token.bytes(); }
std::size_t WaveLayer::waveBytes() const noexcept { return wave_.token.bytes() + core_.token.bytes(); }
std::size_t WaveLayer::bytesHeld() const noexcept { return gridBytes() + waveBytes(); }

bool WaveLayer::geomUsable() const noexcept
{
    return haveGeom_ && geom_.PR - geom_.PL >= 50.0 && geom_.V > 0.0 && geom_.H >= 200.0 && geom_.PB > geom_.PT;
}

// The clip of the wave on the page (S:696): PL - 1, PT - 14, PR - PL + 2, WB - PT + 28.
juce::Rectangle<float> WaveLayer::waveClip() const noexcept
{
    return { static_cast<float> (geom_.PL - 1.0), static_cast<float> (geom_.PT - 14.0), static_cast<float> (geom_.PR - geom_.PL + 2.0),
             static_cast<float> (geom_.WB - geom_.PT + 28.0) };
}

void WaveLayer::setView (std::shared_ptr<const bd::WaveView> view)
{
    if (view == view_)
        return;
    view_ = std::move (view);
    if (view_ == nullptr)
    {
        wave_.reset();
        core_.reset();
    }
    repaint();
}

void WaveLayer::setGeom (const bd::uimath::StageGeom& geom, bool easing)
{
    geom_ = geom;
    haveGeom_ = true;
    easing_ = easing;
    repaint();
}

void WaveLayer::setLength (double ms)
{
    if (ms == lengthMs_)
        return;
    lengthMs_ = ms;
    repaint();
}

void WaveLayer::setLive (bool on)
{
    if (on == live_)
        return;
    live_ = on;
    if (on)
        wave_.reset();   // the glow image is rebuilt in full after the drag
    else
        core_.reset();
    repaint();
}

void WaveLayer::setShake (float dx, float dy)
{
    if (dx == shakeX_ && dy == shakeY_)
        return;
    shakeX_ = dx;
    shakeY_ = dy;
    repaint();
}

// ---- grid -------------------------------------------------------------------------------------------------------

// The frame: the axes, the pitch scale and its words, the unit (S:655-668). Independent of the view range.
void WaveLayer::buildFrame (float s)
{
    const auto& g = geom_;
    // mockup v10 (part3:43-50): the border, the zero line and the bottom line out to PR + 20, the pitch lines with
    // their words (a word only when it is more than 11 px from the last one drawn, " Hz" on the top one), the unit.
    const juce::Rectangle<int> r (0, 0, static_cast<int> (g.W), static_cast<int> (g.H));
    const double z = std::round (g.zeroY());
    frame_.image = makeMask (
        r, s, frame_.origin,
        [&] (const Canvas& c)
        {
            c.hline (0.0, g.W, 0.0, 0x16);   // the border, strokeRect (0.5, 0.5, W - 1, H - 1)
            c.hline (0.0, g.W, g.H - 1.0, 0x16);
            c.vline (0.0, 0.0, g.H, 0x16);
            c.vline (g.W - 1.0, 0.0, g.H, 0x16);
            for (const double f : kPitchHz)
                c.hline (g.PL, g.PR + 20.0, std::round (g.yOfF (f)), 0x11);
            c.hline (g.PL, g.PR + 20.0, z, 0x1c);
            c.hline (g.PL, g.PR + 20.0, g.PB, 0x1c);
        },
        [&] (juce::Graphics& gr)
        {
            word (gr, "ms", g.PR + 8.0, g.PB + 14.0, 0x44, false);
            std::vector<std::pair<double, double>> labs;
            double lastY = -1e9;
            for (const double f : kPitchHz)
            {
                const double y = std::round (g.yOfF (f)) + 0.5;
                if (labs.empty() || std::abs (y - lastY) > 11.0)
                {
                    labs.emplace_back (f, y);
                    lastY = y;
                }
            }
            for (std::size_t i = 0; i < labs.size(); ++i)
            {
                const double f = labs[i].first;
                const juce::String t = f >= 1000 ? juce::String (static_cast<int> (f / 1000)) + "k" : juce::String (static_cast<int> (f));
                word (gr, t + (i + 1 == labs.size() ? " Hz" : ""), g.PR + 8.0, labs[i].second, 0x44, false);
            }
            labelsForTest_.clear();
            for (const auto& l : labs)
                labelsForTest_.push_back (l.first);
        });
    frame_.geom = keyOf (g);
    frame_.scaleMilli = scaleMilliOf (s);
    frame_.token.set (static_cast<std::size_t> (frame_.image.getWidth()) * static_cast<std::size_t> (frame_.image.getHeight()) * 4u);
    ++gridBuilds_;
}

// The time axis: one line per step, its number under the stage.
void WaveLayer::buildTime (float s)
{
    const auto& g = geom_;
    // mockup v10 (part3:44-46): a line per step from PT to PB and its number under PB; no end mark (the picture ends
    // where the sound ends).
    const int x0 = std::max (0, static_cast<int> (std::floor (g.PL)) - 16), x1 = std::min (static_cast<int> (g.W), static_cast<int> (std::ceil (g.PR)) + 18);
    const int y0 = std::max (0, static_cast<int> (std::floor (g.PT)) - 2), y1 = std::min (static_cast<int> (g.H), static_cast<int> (std::ceil (g.PB)) + 22);
    const juce::Rectangle<int> r (x0, y0, x1 - x0, y1 - y0);
    const double ts = tophStepMs (g);
    time_.image = makeMask (
        r, s, time_.origin,
        [&] (const Canvas& c)
        {
            for (double t = 0; t <= g.V + 1e-6; t += ts)
            {
                const double x = std::round (g.xOf (t));
                if (x + 0.5 > g.PR + 1.0)
                    break;
                c.vline (x, g.PT, g.PB, 0x11);
            }
        },
        [&] (juce::Graphics& gr)
        {
            for (double t = 0; t <= g.V + 1e-6; t += ts)
            {
                const double x = std::round (g.xOf (t)) + 0.5;
                if (x > g.PR + 1.0)
                    break;
                word (gr, juce::String (static_cast<int> (std::lround (t))), x, g.PB + 14.0, 0x44, true);
            }
        });
    time_.geom = keyOf (g);
    time_.scaleMilli = scaleMilliOf (s);
    time_.token.set (static_cast<std::size_t> (time_.image.getWidth()) * static_cast<std::size_t> (time_.image.getHeight()) * 4u);
    ++gridBuilds_;
}

void WaveLayer::drawMask (juce::Graphics& g, const Mask& m, double stretch) const
{
    const float s = static_cast<float> (m.scaleMilli) / 1000.0f;
    auto t = juce::AffineTransform::scale (1.0f / s).translated (static_cast<float> (m.origin.x) / s, static_cast<float> (m.origin.y) / s);
    if (stretch != 1.0)   // the time axis moves with the view range: stretched about the left edge
        t = t.followedBy (juce::AffineTransform (static_cast<float> (stretch), 0.0f, static_cast<float> (geom_.PL * (1.0 - stretch)), 0.0f, 1.0f, 0.0f));
    g.setColour (juce::Colours::white);   // full opacity: the image is drawn with the opacity of the current fill
    g.drawImageTransformed (m.image, t, false);
}

// ---- wave -------------------------------------------------------------------------------------------------------

bool WaveLayer::picFits (const Pic& p, float scale) const noexcept
{
    return p.built && p.view == view_.get() && p.generation == (view_ != nullptr ? view_->generation : 0)
           && p.scaleMilli == scaleMilliOf (scale) && p.geom.sameFrame (keyOf (geom_));
}

// The wave band image: body, neon, heat. core = only the core stroke from the levels (a drag).
void WaveLayer::buildPic (Pic& out, float s, bool core)
{
    out.reset();
    const auto& v = *view_;
    const auto& g = geom_;
    out.built = true;
    out.view = view_.get();
    out.generation = v.generation;
    out.geom = keyOf (g);
    out.scaleMilli = scaleMilliOf (s);
    ++waveBuilds_;

    // the image covers the clip of the page
    const auto clip = waveClip();
    const int cx0 = static_cast<int> (std::floor (static_cast<double> (clip.getX()) * s));
    const int cy0 = static_cast<int> (std::floor (static_cast<double> (clip.getY()) * s));
    const int cx1 = static_cast<int> (std::ceil (static_cast<double> (clip.getRight()) * s));
    const int cy1 = static_cast<int> (std::ceil (static_cast<double> (clip.getBottom()) * s));
    out.origin = { cx0, cy0 };
    const auto& sig = signalOf (v);
    lastWaveX_ = -1.0;
    if (sig.empty() || cx1 <= cx0 || cy1 <= cy0)
        return;

    // the polyline: levels while a bin is at most half a physical pixel, else the raw samples (S:623 trace)
    const double ppmPhys = g.pxPerMs() * static_cast<double>(s);
    const double pps = ppmPhys / kSp;   // physical px per sample
    const double tMax = std::min (signalEndMs (v), g.tOf (g.PR + 4.0));
    const std::size_t nLimit = std::min (sig.size(), static_cast<std::size_t> (std::max (0.0, std::ceil (tMax * kSp))));
    if (nLimit < 2)
        return;
    const double pk = std::pow (10.0, static_cast<double> (v.peakDb) / 20.0);
    const double fit = pk > 0.96 ? 0.96 / pk : 1.0;   // S:811
    // the mockup draws the samples as they are (part3:24 yOf (buf[i]))
    const double z = g.zeroY(), amp = g.ampPx() * fit;

    int lvl = -1;
    for (int k = 2; k >= 0; --k)
    {
        const auto& l = v.levels[static_cast<std::size_t> (k)];
        if (l.step > 0 && ! l.mn.empty() && l.mn.size() == l.mx.size() && static_cast<double> (l.step) * pps <= 0.5)
        {
            lvl = k;
            break;
        }
    }
    if (lvl < 0 && core)   // a drag draws from the levels only: the finest one
    {
        const auto& l = v.levels[0];
        if (l.step > 0 && ! l.mn.empty() && l.mn.size() == l.mx.size())
            lvl = 0;
    }

    std::vector<Pt> pts;
    if (lvl >= 0)
    {
        const auto& l = v.levels[static_cast<std::size_t> (lvl)];
        const std::size_t step = static_cast<std::size_t> (l.step);
        const std::size_t nb = std::min (l.mn.size(), (nLimit + step - 1) / step);
        pts.reserve (2 * nb);
        for (std::size_t i = 0; i < nb; ++i)
        {
            const double tc = (static_cast<double> (i) + 0.5) * static_cast<double> (step) / kSp;
            const float x = static_cast<float> (g.xOf (tc));
            const auto ms = static_cast<std::uint32_t> (i * step / static_cast<std::size_t> (kSp));
            const float hi = l.mx[i], lo = l.mn[i];
            const float a1 = (i & 1u) ? lo : hi, a2 = (i & 1u) ? hi : lo;   // zig-zag: no jump between bins
            pts.push_back ({ x, static_cast<float> (z - static_cast<double> (a1) * amp), a1, ms });
            pts.push_back ({ x, static_cast<float> (z - static_cast<double> (a2) * amp), a2, ms });
        }
    }
    else
    {
        const std::size_t stride = static_cast<std::size_t> (std::max (1.0, std::floor (1.0 / (3.0 * pps))));
        pts.reserve (nLimit / stride + 2);
        const auto put = [&] (std::size_t i)
        {
            const float val = sig[i];
            pts.push_back ({ static_cast<float> (g.xOf (static_cast<double> (i) / kSp)), static_cast<float> (z - static_cast<double> (val) * amp), val,
                             static_cast<std::uint32_t> (i / static_cast<std::size_t> (kSp)) });
        };
        for (std::size_t i = 0; i < nLimit; i += stride)
            put (i);
        if ((nLimit - 1) % stride != 0)
            put (nLimit - 1);
    }
    const juce::Path path = pathOf (pts);
    if (path.isEmpty())
        return;
    lastWaveX_ = static_cast<double> (pts.back().x);

    out.image = juce::Image (juce::Image::ARGB, cx1 - cx0, cy1 - cy0, true, juce::NativeImageType());
    out.token.set (static_cast<std::size_t> (out.image.getWidth()) * static_cast<std::size_t> (out.image.getHeight()) * 4u);

    const auto neon = colourOf (Hue::wave);
    const float k = static_cast<float> (thicknessOf (g));
    if (core)
    {
        // the core stroke alone: no halo, no glow (S:696 the light neon of a drag)
        const GlowRecipe r { { { { 0.0f, 2.25f * k, 1.0f, 0.0f }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } } }, 1 };
        addInto (out.image, out.origin, GlowCache::bake (path, neon, r, s));
        return;
    }
    {
        // part3:22-27 waveLine (lw 1.5): halo blur 16 s, width 4.5 s, alpha .4; core blur 8 s, width 2.25 s; s = the thinness
        const GlowRecipe r { { { { 16.0f * k, 4.5f * k, 0.4f, 0.0f }, { 8.0f * k, 2.25f * k, 1.0f, 0.0f }, { 0, 0, 0, 0 } } }, 2 };
        addInto (out.image, out.origin, GlowCache::bake (path, neon, r, s));
    }

    // the hot overlay (S:1937-1978): three heat steps in the colour of the dirt, then the flat tops as plates
    const auto& heat = v.heatMs;
    if (heat.empty())
        return;
    const auto dirt = colourOf (Hue::dirt);
    const auto heatAt = [&] (std::size_t j) { return heat[std::min<std::size_t> (heat.size() - 1, pts[j].ms)]; };
    constexpr float kWhite = 0.6f;   // the torn style of the page (white 0.6, bloom 1), the character is not in the view
    addHot (out.image, out.origin, runsOf (pts, [&] (std::size_t j) { return heatAt (j) >= 0.2f; }), dirt, { 34.0f, 4.5f, 0.3f, 0.0f }, s);
    addHot (out.image, out.origin, runsOf (pts, [&] (std::size_t j) { return heatAt (j) >= 0.45f; }), dirt, { 18.0f, 2.4f, 0.7f, 0.35f * kWhite }, s);
    addHot (out.image, out.origin, runsOf (pts, [&] (std::size_t j) { return heatAt (j) >= 0.7f; }), dirt, { 8.0f, 1.5f, 1.0f, 0.85f * kWhite }, s);
    if (! v.biteMs.empty())
    {
        const auto plate = [&] (std::size_t j) -> float
        {
            const std::size_t m = pts[j].ms;
            if (m >= v.biteMs.size() || m >= v.topMs.size() || m >= v.botMs.size())
                return 0.0f;
            const float b = v.biteMs[m], val = pts[j].v;
            const bool top = val > 0.0f && v.topMs[m] > 0.0f && val >= 0.9f * v.topMs[m];
            const bool bot = val < 0.0f && v.botMs[m] < 0.0f && val <= 0.9f * v.botMs[m];
            return (b > 0.08f && (top || bot)) ? std::max (b, 0.01f) : 0.0f;
        };
        addHot (out.image, out.origin, runsOf (pts, [&] (std::size_t j) { return plate (j) > 0.5f; }), juce::Colours::white, { 12.0f, 2.2f, 0.8f, 0.0f }, s);
        addHot (out.image, out.origin, runsOf (pts, [&] (std::size_t j) { const float b = plate (j); return b > 0.0f && b <= 0.5f; }), dirt,
                { 0.0f, 1.6f, 0.7f, 0.7f }, s);
    }
}

void WaveLayer::drawPic (juce::Graphics& g, const Pic& p, double stretch, float s) const
{
    if (! p.image.isValid())
        return;
    const juce::Graphics::ScopedSaveState state (g);
    // the shake moves the picture by whole physical pixels: a fractional shift makes the blit resample the whole band
    g.addTransform (juce::AffineTransform::translation (std::round (shakeX_ * s) / s, std::round (shakeY_ * s) / s));
    g.reduceClipRegion (waveClip().getSmallestIntegerContainer());
    auto t = juce::AffineTransform::scale (1.0f / s).translated (static_cast<float> (p.origin.x) / s, static_cast<float> (p.origin.y) / s);
    if (stretch != 1.0)
        t = t.followedBy (juce::AffineTransform (static_cast<float> (stretch), 0.0f, static_cast<float> (geom_.PL * (1.0 - stretch)), 0.0f, 1.0f, 0.0f));
    g.drawImageTransformed (p.image, t, false);
}

// ---- paint ------------------------------------------------------------------------------------------------------

void WaveLayer::paint (juce::Graphics& g)
{
    paintAt (g, static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor()));
}

void WaveLayer::paintAt (juce::Graphics& g, float s)
{
    if (! geomUsable() || ! (s > 0.0f))
        return;
    const auto key = keyOf (geom_);
    const int sm = scaleMilliOf (s);

    // the frame never depends on the view range
    if (! frame_.image.isValid() || frame_.scaleMilli != sm || ! frame_.geom.sameFrame (key))
        buildFrame (s);
    drawMask (g, frame_, 1.0);

    // the time axis: stretched while the range eases, built once after
    {
        const bool sameFrame = time_.image.isValid() && time_.scaleMilli == sm && time_.geom.sameFrame (key);
        const bool exact = sameFrame && time_.geom.V == key.V;
        double k = 1.0;
        if (! exact)
        {
            if (sameFrame && easing_)
                k = time_.geom.V / key.V;
            else
                buildTime (s);
        }
        drawMask (g, time_, k);
    }

    if (view_ == nullptr)
        return;
    Pic& pic = live_ ? core_ : wave_;
    const bool fits = picFits (pic, s);
    const bool exact = fits && pic.geom.V == key.V;
    double k = 1.0;
    if (! exact)
    {
        if (fits && easing_)
            k = pic.geom.V / key.V;
        else
            buildPic (pic, s, live_);
    }
    drawPic (g, pic, k, s);
}

} // namespace bd::plugin::ui
