#include "plugin/ui/MixStrip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "plugin/ui/HandleArt.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr const char* kDbId[MixStrip::kLanes] = { "mixBodyDb", "mixHitDb", "mixSampleDb", "mixNoiseDb", "mixSubDb" };
    constexpr const char* kOnId[MixStrip::kLanes] = { "mixBodyOn", "mixHitOn", "mixSampleOn", "mixNoiseOn", "mixSubOn" };
    constexpr const char* kName[MixStrip::kLanes] = { "body", "tick", "sample", "noise", "sub" };

    // The glyphs of the lanes (part7.html MG: sine, tick, sample, noise, sub), the page's viewBox 26 x 14.
    constexpr const char* kGlyph[MixStrip::kLanes] = {
        "M1 7C5 0 9 0 13 7S21 14 25 7",
        "M1 12H10L11.5 2L13 12H25",
        "M3 7V7.6M6 4.5V9.5M9 2.5V11.5M12 5.5V8.5M15 1V14M18 4V10M21 3V11M24 5.5V8.5",
        "M1 7L3 4L4.5 10L6 2L8 12L9.5 5L11.5 9L13 6L15 8L17 6.5L19 7.5L22 7L27 7",
        "M1 3C7 3 8 11 13 11S19 3 25 3",
    };

    const juce::Path& glyphPath (int lane)
    {
        static const std::array<juce::Path, MixStrip::kLanes> paths = [] {
            std::array<juce::Path, MixStrip::kLanes> p;
            for (int i = 0; i < MixStrip::kLanes; ++i)
                p[static_cast<std::size_t> (i)] = juce::Drawable::parseSVGPath (kGlyph[i]);
            return p;
        }();
        return paths[static_cast<std::size_t> (lane)];
    }

    juce::String fmtDb (double db)
    {
        if (db <= -60.0)
            return "off";
        return (db > 0.0 ? "+" : "") + juce::String (db, 1);
    }

    double round1 (double v) noexcept { return std::round (v * 10.0) / 10.0; }

    // A dotted horizontal line at y (a 1 px line made of dashes; part7 setLineDash [2,4] and so on).
    void dotted (juce::Graphics& g, float x0, float x1, float y, float on, float off)
    {
        const float yy = std::floor (y);
        for (float x = x0; x < x1; x += on + off)
            g.fillRect (x, yy, std::min (on, x1 - x), 1.0f);
    }

    // The body and the two edge ribbons of a lane wave, made as one native image and blitted (the same shape as two path fills,
    // which cost over 0.9 ms of the 1 ms of C15 in the CoreGraphics rasteriser): column coverage, 4 samples across a physical
    // pixel column, exact on the rows. The edges are the polylines through (wx + x, yt[x]) and (wx + x, yb[x]); body = the
    // region between them grown by 1.4 px (alpha 0.18 * al), ribbons = the edges +- 0.7 px (alpha al), the same colour, so
    // the premultiplied pixel is colour * the combined alpha. top / bottom (logical) bound the rows that are kept.
    void drawWaveBand (juce::Graphics& g, float wx, const float* yt, const float* yb, int n, juce::Colour col, float al, float top, float bottom)
    {
        const float s = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
        if (n < 2 || ! (s > 0.0f))
            return;
        const int cx0 = static_cast<int> (std::floor (wx * s)), cx1 = static_cast<int> (std::ceil ((wx + static_cast<float> (n - 1)) * s));
        const int py0 = static_cast<int> (std::floor (top * s)), py1 = static_cast<int> (std::ceil (bottom * s));
        const int w = cx1 - cx0, h = py1 - py0;
        if (w <= 0 || h <= 0)
            return;
        juce::Image img (juce::Image::ARGB, w, h, true, juce::NativeImageType());
        {
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
            constexpr int kSub = 4;
            const float cr = col.getFloatRed(), cg = col.getFloatGreen(), cb = col.getFloatBlue();
            std::vector<float> body (static_cast<std::size_t> (h)), rib (static_cast<std::size_t> (h));
            // the overlap of the interval [a, b] (physical rows from py0) with the pixel row r
            const auto addInterval = [h] (std::vector<float>& cov, float a, float b, float wgt)
            {
                a = std::max (a, 0.0f);
                b = std::min (b, static_cast<float> (h));
                if (! (b > a))
                    return;
                const int r0 = static_cast<int> (a), r1 = std::min (h - 1, static_cast<int> (b));
                for (int r = r0; r <= r1; ++r)
                {
                    const float lo = std::max (a, static_cast<float> (r)), hi = std::min (b, static_cast<float> (r + 1));
                    if (hi > lo)
                        cov[static_cast<std::size_t> (r)] += (hi - lo) * wgt;
                }
            };
            for (int c = 0; c < w; ++c)
            {
                std::fill (body.begin(), body.end(), 0.0f);
                std::fill (rib.begin(), rib.end(), 0.0f);
                bool any = false;
                for (int j = 0; j < kSub; ++j)
                {
                    const float x = (static_cast<float> (cx0 + c) + (static_cast<float> (j) + 0.5f) / static_cast<float> (kSub)) / s - wx;
                    if (x < 0.0f || x > static_cast<float> (n - 1))
                        continue;
                    const int i = std::min (static_cast<int> (x), n - 2);
                    const float f = x - static_cast<float> (i);
                    const float t = yt[i] + (yt[i + 1] - yt[i]) * f, b = yb[i] + (yb[i + 1] - yb[i]) * f;
                    const float ps = static_cast<float> (py0);
                    const float wgt = 1.0f / static_cast<float> (kSub);
                    addInterval (body, (t - 1.4f) * s - ps, (b + 1.4f) * s - ps, wgt);
                    if (t + 0.7f >= b - 0.7f)   // the two ribbons meet: one band
                        addInterval (rib, (t - 0.7f) * s - ps, (b + 0.7f) * s - ps, wgt);
                    else
                    {
                        addInterval (rib, (t - 0.7f) * s - ps, (t + 0.7f) * s - ps, wgt);
                        addInterval (rib, (b - 0.7f) * s - ps, (b + 0.7f) * s - ps, wgt);
                    }
                    any = true;
                }
                if (! any)
                    continue;
                for (int r = 0; r < h; ++r)
                {
                    const float cb_ = std::min (1.0f, body[static_cast<std::size_t> (r)]), cr_ = std::min (1.0f, rib[static_cast<std::size_t> (r)]);
                    if (cb_ <= 0.0f && cr_ <= 0.0f)
                        continue;
                    const float ab = 0.18f * al * cb_, ar = al * cr_;
                    const float a = ar + (1.0f - ar) * ab;
                    auto* px = reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (c, r));
                    px->setARGB (static_cast<std::uint8_t> (std::lround (a * 255.0f)), static_cast<std::uint8_t> (std::lround (cr * a * 255.0f)),
                                 static_cast<std::uint8_t> (std::lround (cg * a * 255.0f)), static_cast<std::uint8_t> (std::lround (cb * a * 255.0f)));
                }
            }
        }
        g.setOpacity (1.0f);   // the image carries its own alpha; the opacity of the current fill would scale it
        g.drawImageTransformed (img, juce::AffineTransform::scale (1.0f / s).translated (static_cast<float> (cx0) / s, static_cast<float> (py0) / s), false);
    }

    void dashedRect (juce::Graphics& g, juce::Rectangle<float> r, float on, float off)
    {
        dotted (g, r.getX(), r.getRight(), r.getY(), on, off);
        dotted (g, r.getX(), r.getRight(), r.getBottom() - 1.0f, on, off);
        for (float y = r.getY(); y < r.getBottom(); y += on + off)
        {
            g.fillRect (r.getX(), y, 1.0f, std::min (on, r.getBottom() - y));
            g.fillRect (r.getRight() - 1.0f, y, 1.0f, std::min (on, r.getBottom() - y));
        }
    }
}

struct MixStrip::Lanes
{
    std::array<std::unique_ptr<ParamBinding>, kLanes> db, on;
};

MixStrip::MixStrip (UiContext& ctx) : ctx_ (ctx), lanes_ (std::make_unique<Lanes>())
{
    for (int i = 0; i < kLanes; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        lanes_->db[k] = std::make_unique<ParamBinding> (ctx.proc, kDbId[i], [this, i] { invalidateLane (i); });
        lanes_->on[k] = std::make_unique<ParamBinding> (ctx.proc, kOnId[i], [this, i] { invalidateLane (i); });
    }
    setWantsKeyboardFocus (true);
    setOpaque (false);
    setSize (kW, kH);
}

MixStrip::~MixStrip() = default;

// ---------------------------------------------------------------------------------------------------------- values

double MixStrip::hFrac (double db) noexcept
{
    return db <= -60.0 ? 0.0 : db >= 0.0 ? 0.75 + 0.25 * db / 12.0 : 0.75 * std::pow (10.0, db / 30.0);
}

double MixStrip::dbOfFrac (double f) noexcept
{
    return f <= 0.02 ? -60.0 : f >= 0.75 ? (f - 0.75) / 0.25 * 12.0 : 30.0 * std::log10 (f / 0.75);
}

double MixStrip::db (int lane) const { return lanes_->db[static_cast<std::size_t> (lane)]->plain(); }

bool MixStrip::isOn (int lane) const
{
    return lanes_->on[static_cast<std::size_t> (lane)]->plain() >= 0.5 && db (lane) > -60.0;
}

const char* MixStrip::laneName (int lane) noexcept { return kName[std::clamp (lane, 0, kLanes - 1)]; }

juce::Colour MixStrip::laneColour (int lane) noexcept
{
    switch (lane)
    {
        case Lane::body:   return colourOf (Hue::wave);
        case Lane::tick:   return mixWhite (colourOf (Hue::layer), 0.4f);   // part6.html LCOL, variant A
        case Lane::sample: return colourOf (Hue::layer);
        case Lane::noise:  return juce::Colour (0xff5a46ff);
        default:           return juce::Colour (0xffb30000);
    }
}

juce::Rectangle<int> MixStrip::laneRect (int lane) noexcept { return { 0, kHeader + lane * kLaneH, kW, kLaneH }; }
juce::Rectangle<int> MixStrip::waveRect (int lane) noexcept { return { kWaveX, kHeader + lane * kLaneH, kWaveW, kLaneH }; }
juce::Rectangle<int> MixStrip::glyphRect (int lane) noexcept { return { 0, kHeader + lane * kLaneH, kGlyphW, kLaneH }; }

int MixStrip::laneAt (juce::Point<int> p) noexcept
{
    if (p.x < 0 || p.x >= kW || p.y < kHeader)
        return -1;
    const int i = (p.y - kHeader) / kLaneH;
    return i < kLanes ? i : -1;
}

// ------------------------------------------------------------------------------------------------------- the view

void MixStrip::rebuildPeaks()
{
    axisMs_ = 0.0;
    for (auto& p : peaks_)
    {
        p.hi.assign (static_cast<std::size_t> (kWaveW), 0.0f);
        p.lo.assign (static_cast<std::size_t> (kWaveW), 0.0f);
    }
    if (view_ == nullptr)
        return;
    std::size_t longest = 0;
    for (const auto& s : view_->stems)
        longest = std::max (longest, std::min (s.topMs.size(), s.botMs.size()));
    axisMs_ = std::max ({ view_->playedEndMs, static_cast<double> (longest), 1.0 });

    for (int lane = 0; lane < kLanes; ++lane)
    {
        const auto& s = view_->stems[static_cast<std::size_t> (lane)];
        const std::size_t n = std::min (s.topMs.size(), s.botMs.size());
        float pk = 1e-9f;
        for (std::size_t i = 0; i < n; ++i)
            pk = std::max ({ pk, std::abs (s.topMs[i]), std::abs (s.botMs[i]) });
        if (n == 0 || pk < 1e-6f)
            continue;
        auto& out = peaks_[static_cast<std::size_t> (lane)];
        for (int x = 0; x < kWaveW; ++x)
        {
            const double a = static_cast<double> (x) / kWaveW, b = static_cast<double> (x + 1) / kWaveW;   // time = square root axis
            const std::size_t i0 = static_cast<std::size_t> (std::floor (a * a * axisMs_));
            const std::size_t i1 = std::min (n, std::max (i0 + 1, static_cast<std::size_t> (std::floor (b * b * axisMs_))));
            float hi = 0.0f, lo = 0.0f;
            for (std::size_t i = i0; i < i1; ++i)
            {
                hi = std::max (hi, s.topMs[i]);
                lo = std::min (lo, s.botMs[i]);
            }
            out.hi[static_cast<std::size_t> (x)] = hi / pk;
            out.lo[static_cast<std::size_t> (x)] = lo / pk;
        }
    }
}

void MixStrip::setView (std::shared_ptr<const bd::WaveView> v)
{
    if (v == view_)
        return;
    view_ = std::move (v);
    rebuildPeaks();
    invalidate ({ 0, 0, kW, kH });
}

MixStrip::Column MixStrip::columnForTest (int lane, int x) const
{
    const auto& p = peaks_[static_cast<std::size_t> (std::clamp (lane, 0, kLanes - 1))];
    const auto i = static_cast<std::size_t> (std::clamp (x, 0, kWaveW - 1));
    return { p.hi[i], p.lo[i] };
}

double MixStrip::xOfMs (double ms) const noexcept
{
    return axisMs_ <= 0.0 ? 0.0 : std::sqrt (std::clamp (ms / axisMs_, 0.0, 1.0)) * kWaveW;
}

void MixStrip::setPlayhead (double ms)
{
    if (ms == playMs_)
        return;
    const bool wasOn = playMs_ >= 0.0, isOn = ms >= 0.0;
    const int oldX = wasOn ? static_cast<int> (std::lround (xOfMs (playMs_))) : -1;
    const int newX = isOn ? static_cast<int> (std::lround (xOfMs (ms))) : -1;
    playMs_ = ms;
    if (oldX == newX)
        return;   // the same pixel column: nothing to draw
    const int h = kLanes * kLaneH;
    if (wasOn)
        invalidate ({ kWaveX + oldX - 1, kHeader, 3, h });
    if (isOn)
        invalidate ({ kWaveX + newX - 1, kHeader, 3, h });
}

void MixStrip::setSampleLoaded (bool loaded)
{
    if (loaded == sampleLoaded_)
        return;
    sampleLoaded_ = loaded;
    invalidateLane (Lane::sample);
}

void MixStrip::setDropOver (bool over)
{
    if (over == dropOver_)
        return;
    dropOver_ = over;
    invalidateLane (Lane::sample);
}

void MixStrip::refresh() { invalidate ({ 0, 0, kW, kH }); }

void MixStrip::invalidate (const juce::Rectangle<int>& r)
{
    if (repaintHookForTest)
        repaintHookForTest (r);
    repaint (r);
}

void MixStrip::invalidateLane (int lane)
{
    invalidate (laneRect (lane));
    if (hot_ >= 0 && lane == hot_ && ! plate_.isEmpty())
        invalidate (plate_.expanded (1));   // the plate shows this lane's value
}

// ---------------------------------------------------------------------------------------------------------- paint

juce::String MixStrip::plateText (int lane, bool dragging) const
{
    const bool on = isOn (lane);
    if (dragging)
        return juce::String (laneName (lane)) + " " + (on ? fmtDb (db (lane)) + " dB" : juce::String ("off"));
    return on ? fmtDb (db (lane)) + " dB" : juce::String ("off") + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 tap the icon"));
}

juce::Rectangle<int> MixStrip::plateRect (int lane, float y) const
{
    const auto text = plateText (lane, drag_.active);
    const float w = juce::GlyphArrangement::getStringWidth (mono (10.0f), text) + 12.0f;
    const int yy = static_cast<int> (std::clamp (y, 30.0f, static_cast<float> (kH - 30)));
    return { static_cast<int> (kW - w - 8.0f), yy - 21, static_cast<int> (std::ceil (w)), 16 };
}

void MixStrip::paintPlate (juce::Graphics& g)
{
    if (hot_ < 0)
        return;
    const auto r = plateRect (hot_, hotY_);
    plate_ = r;
    g.setColour (juce::Colours::black.withAlpha (0.9f));
    g.fillRect (r);
    g.setColour (grey::line);
    g.drawRect (r.toFloat().reduced (0.5f), 1.0f);
    g.setColour (grey::t1);
    g.setFont (mono (10.0f));
    g.drawText (plateText (hot_, drag_.active), r.withTrimmedLeft (6), juce::Justification::centredLeft, false);
}

void MixStrip::paintLane (juce::Graphics& g, int lane)
{
    const auto k = static_cast<std::size_t> (lane);
    const float top = static_cast<float> (kHeader + lane * kLaneH), H = static_cast<float> (kLaneH), mid = top + H * 0.5f;
    const float half = (H - 12.0f) * 0.5f;
    const bool hov = hot_ == lane, dragging = drag_.active && drag_.lane == lane;
    const bool on = isOn (lane);
    const double dB = db (lane);
    const auto col = laneColour (lane);
    const float wx = static_cast<float> (kWaveX), ww = static_cast<float> (kWaveW);

    if (hov || dragging)
    {
        g.setColour (grey::line4);
        g.fillRect (1.0f, top, static_cast<float> (kW - 2), H);
    }
    if (lane < kLanes - 1)
    {
        g.setColour (grey::line2);
        g.fillRect (6.0f, top + H, static_cast<float> (kW - 12), 1.0f);
    }

    // The glyph and the name
    {
        const float gx = 24.0f, gy = mid - 8.0f;
        const auto t = juce::AffineTransform::scale (28.0f / 26.0f, 15.0f / 14.0f).translated (gx - 14.0f, gy - 7.5f);
        const auto gc = on ? col : grey::t3;
        juce::Path p (glyphPath (lane));
        p.applyTransform (t);
        if (on)
        {
            g.setColour (gc.withAlpha (hov ? 0.25f : 0.12f));
            g.strokePath (p, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (gc.withAlpha (on ? 0.8f : 0.6f));
        g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (on ? (hov ? grey::t1 : grey::hover) : grey::t3);
        g.setFont (mono (9.0f));
        g.drawText (kName[lane], juce::Rectangle<float> (0.0f, mid + 7.0f, 48.0f, 14.0f), juce::Justification::centred, false);
    }

    // The wave.
    g.saveState();
    g.reduceClipRegion (juce::Rectangle<int> (kWaveX - 2, static_cast<int> (top) + 1, kWaveW + 4, kLaneH - 2));
    const bool emptySample = lane == Lane::sample && ! sampleLoaded_;
    if (! emptySample)
    {
        g.setColour (grey::line3.brighter (0.05f));
        dotted (g, wx, wx + ww, mid, 2.0f, 4.0f);
        g.setColour (grey::line);
        dotted (g, wx, wx + ww, mid - half * 0.75f, 3.0f, 4.0f);
        dotted (g, wx, wx + ww, mid + half * 0.75f, 3.0f, 4.0f);
    }

    if (emptySample)
    {
        g.setColour (dropOver_ ? col : grey::dis);
        dashedRect (g, { wx + 0.5f, top + 8.5f, ww - 1.0f, H - 17.0f }, 4.0f, 4.0f);
        g.setFont (mono (9.0f));
        g.setColour (grey::t2);
        g.drawText ("drop a .wav here", juce::Rectangle<float> (wx, mid - 14.0f, ww, 16.0f), juce::Justification::centred, false);
        g.setColour (grey::t3);
        g.drawText ("or tap to load", juce::Rectangle<float> (wx, mid, ww, 16.0f), juce::Justification::centred, false);
    }
    else if (! on)
    {
        g.setColour (grey::iconOff);
        dotted (g, wx, wx + ww, mid, 4.0f, 4.0f);
        g.setColour (grey::t3);
        g.setFont (mono (9.0f));
        g.drawText ("off", juce::Rectangle<float> (wx + ww - 44.0f, mid - 16.0f, 40.0f, 16.0f), juce::Justification::centredRight, false);
    }
    else
    {
        const float hh = half * static_cast<float> (hFrac (dB));
        const auto& pk = peaks_[k];
        std::array<float, static_cast<std::size_t> (kWaveW)> yt, yb;
        for (int x = 0; x < kWaveW; ++x)
        {
            yt[static_cast<std::size_t> (x)] = mid - std::max (0.5f, pk.hi[static_cast<std::size_t> (x)] * hh);
            yb[static_cast<std::size_t> (x)] = mid - std::min (-0.5f, pk.lo[static_cast<std::size_t> (x)] * hh);
        }
        const float al = hov || dragging ? 1.0f : 0.88f;
        drawWaveBand (g, wx, yt.data(), yb.data(), kWaveW, col, al, top + 1.0f, top + H - 1.0f);
    }
    g.restoreState();

    // The hint of the drag: a dotted line at the level and the handle with its up / down chevrons (part7 mixGrip).
    if ((hov || dragging) && on)
    {
        const float y = mid - half * static_cast<float> (hFrac (dB));
        g.setColour (col.withAlpha (0.4f));
        dotted (g, wx, wx + ww, y, 2.0f, 3.0f);
        // on whole physical pixels: the glow sprites of the handle are then plain blits, not resamples
        const float phys = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
        HandleArt::drawHandle (g, { wx + ww - 12.0f, std::round (y * phys) / phys }, HandleArt::Axis::y, col, dragging ? HandleArt::State::drag : HandleArt::State::hover,
                               HandleArt::Shape::dot, HandleArt::Axis::y, false, art_);
    }

    // The playhead.
    if (playMs_ >= 0.0)
    {
        const float x = std::round (wx + static_cast<float> (xOfMs (playMs_))) + 0.5f;
        g.setColour (juce::Colour (0xffe6e6e6).withAlpha (0.8f));
        g.fillRect (x - 0.5f, top + 3.0f, 1.0f, H - 6.0f);
    }

    // A file hovers over the sample lane (the frame lights even when a file is loaded).
    if (lane == Lane::sample && dropOver_ && sampleLoaded_)
    {
        g.setColour (col);
        g.drawRect (juce::Rectangle<float> (3.5f, top + 2.5f, static_cast<float> (kW) - 7.0f, H - 5.0f), 1.5f);
    }
}

void MixStrip::paint (juce::Graphics& g)
{
    const auto clip = g.getClipBounds();
    g.setColour (grey::frame);
    g.drawRect (juce::Rectangle<float> (0.5f, 0.5f, static_cast<float> (kW) - 1.0f, static_cast<float> (kH) - 1.0f), 1.0f);

    if (clip.getY() < kHeader)
    {
        g.setColour (grey::t1);
        g.setFont (mono (12.0f));
        g.drawText ("mix", juce::Rectangle<int> (12, 0, 60, kHeader), juce::Justification::centredLeft, false);
        const double pk = view_ != nullptr ? static_cast<double> (view_->peakDb) : -120.0;
        g.setColour (grey::t3);
        g.setFont (mono (9.0f));
        g.drawText ("sum " + (pk <= -60.0 ? juce::String ("off") : (pk > 0.0 ? "+" : "") + juce::String (pk, 1) + " dB"),
                    juce::Rectangle<int> (kW - 12 - 120, 0, 120, kHeader), juce::Justification::centredRight, false);
    }
    for (int i = 0; i < kLanes; ++i)
        if (laneRect (i).intersects (clip))
            paintLane (g, i);
    if (hot_ >= 0)
        paintPlate (g);
    else
        plate_ = {};
}

// ------------------------------------------------------------------------------------------------------- gestures

void MixStrip::setHot (int lane, juce::Point<float> p)
{
    const int old = hot_;
    const float oldY = hotY_;
    hot_ = lane;
    hotY_ = p.y;
    if (old != lane || (lane >= 0 && oldY != hotY_ && drag_.active))
    {
        // the lanes the plate and the hover touch, and where the plate was
        if (old >= 0)
            invalidateLane (old);
        if (! plate_.isEmpty())
            invalidate (plate_.expanded (1));
        plate_ = {};
        if (lane >= 0)
        {
            invalidateLane (lane);
            invalidate (plateRect (lane, hotY_).expanded (1));
        }
    }
}

void MixStrip::updateCursor (juce::Point<float> p)
{
    const int lane = laneAt (p.toInt());
    setMouseCursor (lane < 0 ? juce::MouseCursor::NormalCursor
                             : p.x < kGlyphW ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::UpDownResizeCursor);
}

void MixStrip::applyLevel (int lane, double newDb)
{
    const auto k = static_cast<std::size_t> (lane);
    const double d = std::clamp (round1 (newDb), -60.0, 12.0);
    lanes_->db[k]->set (d);
    if (d > -60.0 && lanes_->on[k]->plain() < 0.5)
    {
        if (! drag_.onTouched)
        {
            lanes_->on[k]->begin();
            drag_.onTouched = true;
        }
        lanes_->on[k]->set (1.0);
    }
    invalidateLane (lane);
}

void MixStrip::press (juce::Point<float> p)
{
    drag_ = {};
    const int lane = laneAt (p.toInt());
    if (lane < 0)
        return;
    drag_.pressed = true;
    drag_.lane = lane;
    drag_.glyph = p.x < kGlyphW;
    drag_.down = drag_.last = p;
    drag_.db0 = db (lane);
    drag_.on0 = lanes_->on[static_cast<std::size_t> (lane)]->plain();
    drag_.fr = hFrac (drag_.db0);
    hotY_ = p.y;
}

void MixStrip::drag (juce::Point<float> p, bool shift)
{
    if (! drag_.pressed || drag_.cancelled)
        return;
    const auto last = drag_.last;
    drag_.last = p;
    if (! drag_.moved)
    {
        if ((p - drag_.down).getDistanceFromOrigin() < static_cast<float> (tapPx))
            return;
        drag_.moved = true;
        if (drag_.glyph)
            return;   // a drag on the glyph does nothing
        drag_.active = true;
        ctx_.begin();
        lanes_->db[static_cast<std::size_t> (drag_.lane)]->begin();
        hot_ = drag_.lane;
    }
    if (! drag_.active)
        return;
    const float half = (static_cast<float> (kLaneH) - 12.0f) * 0.5f;
    const float k = shift ? kShiftK : 1.0f;
    drag_.fr = std::clamp (drag_.fr - static_cast<double> ((p.y - last.y) * k / (half * 0.95f)), 0.0, 1.0);
    applyLevel (drag_.lane, dbOfFrac (drag_.fr));
    setHot (drag_.lane, p);
    invalidate (plateRect (drag_.lane, hotY_).expanded (1));
    updateCursor (p);
}

void MixStrip::release (juce::Point<float> p, int clicks)
{
    if (! drag_.pressed)
        return;
    const auto d = drag_;
    drag_ = {};
    if (d.active)
    {
        lanes_->db[static_cast<std::size_t> (d.lane)]->end();
        if (d.onTouched)
            lanes_->on[static_cast<std::size_t> (d.lane)]->end();
        ctx_.end();
        invalidateLane (d.lane);
        setHot (laneAt (p.toInt()), p);
        return;
    }
    if (d.cancelled || d.moved || clicks != 1)
        return;   // the second click of a double click is not a tap
    tap (d.lane, d.glyph);
}

void MixStrip::tap (int lane, bool glyph)
{
    const auto k = static_cast<std::size_t> (lane);
    if (lane == Lane::sample && ! sampleLoaded_)
    {
        if (onLoadSample)
            onLoadSample();
        return;
    }
    if (! glyph)
    {
        if (onOpen)
            onOpen (lane);
        return;
    }
    // the mute: on / off; turning on a lane that sits at -60 brings its default level back
    ctx_.begin();
    const bool turnOn = ! isOn (lane);
    if (turnOn && db (lane) <= -60.0)
    {
        lanes_->db[k]->begin();
        lanes_->db[k]->set (lanes_->db[k]->def());
        lanes_->db[k]->end();
    }
    lanes_->on[k]->begin();
    lanes_->on[k]->set (turnOn ? 1.0 : 0.0);
    lanes_->on[k]->end();
    ctx_.end();
    invalidateLane (lane);
}

void MixStrip::doubleClick (juce::Point<float> p)
{
    const int lane = laneAt (p.toInt());
    if (lane < 0 || p.x < kGlyphW)
        return;
    const auto k = static_cast<std::size_t> (lane);
    ctx_.begin();
    lanes_->db[k]->reset();
    lanes_->on[k]->begin();
    lanes_->on[k]->set (1.0);
    lanes_->on[k]->end();
    ctx_.end();
    invalidateLane (lane);
}

bool MixStrip::cancelDrag()
{
    if (! drag_.active)
        return false;
    const auto k = static_cast<std::size_t> (drag_.lane);
    lanes_->db[k]->set (drag_.db0);
    if (drag_.onTouched)
    {
        lanes_->on[k]->set (drag_.on0);
        lanes_->on[k]->end();
    }
    lanes_->db[k]->end();
    ctx_.end();
    const int lane = drag_.lane;
    drag_.active = false;
    drag_.cancelled = true;
    drag_.onTouched = false;
    invalidateLane (lane);
    return true;
}

void MixStrip::nudge (int lane, double deltaDb)
{
    if (lane < 0 || lane >= kLanes)
        return;
    const auto k = static_cast<std::size_t> (lane);
    ctx_.begin();
    lanes_->db[k]->begin();
    lanes_->db[k]->set (std::clamp (round1 (db (lane) + deltaDb), -60.0, 12.0));
    lanes_->db[k]->end();
    if (lanes_->on[k]->plain() < 0.5)
    {
        lanes_->on[k]->begin();
        lanes_->on[k]->set (1.0);
        lanes_->on[k]->end();
    }
    ctx_.end();
    invalidateLane (lane);
}

void MixStrip::mouseMove (const juce::MouseEvent& e)
{
    if (drag_.pressed)
        return;
    setHot (laneAt (e.getPosition()), e.position);
    updateCursor (e.position);
}

void MixStrip::mouseExit (const juce::MouseEvent&)
{
    if (! drag_.pressed)
        setHot (-1, {});
}

void MixStrip::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    grabKeyboardFocus();
    press (e.position);
}

void MixStrip::mouseDrag (const juce::MouseEvent& e) { drag (e.position, e.mods.isShiftDown()); }

void MixStrip::mouseUp (const juce::MouseEvent& e) { release (e.position, e.getNumberOfClicks()); }

void MixStrip::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown())
        doubleClick (e.position);
}

void MixStrip::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int lane = laneAt (e.getPosition());
    if (lane < 0 || w.deltaY == 0.0f)
        return;
    nudge (lane, w.deltaY > 0.0f ? 0.5 : -0.5);
}

bool MixStrip::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
        return cancelDrag();
    if (drag_.pressed || hot_ < 0)
        return false;
    const int code = k.getKeyCode();
    if (code != juce::KeyPress::upKey && code != juce::KeyPress::downKey)
        return false;
    nudge (hot_, (code == juce::KeyPress::upKey ? 0.1 : -0.1) * (k.getModifiers().isShiftDown() ? 0.2 : 1.0));
    return true;
}

} // namespace bd::plugin::ui
