#include "plugin/ui/Logo.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    // S:1313-1315: the body (alpha .06 is drawn separately), the glow edge (blur 6, width 1.8, alpha .5) and the core
    // (blur 2, width 1.1, mixWhite .1).
    constexpr GlowRecipe kLogoRecipe { { { { 6.0f, 1.8f, 0.5f, 0.0f }, { 2.0f, 1.1f, 1.0f, 0.1f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
    constexpr float kBodyAlpha = 0.06f;
    constexpr float kHalfH = 11.0f;   // S:1307 k = 11 / peak

    // The level to read for a column that spans `span` samples: the coarsest one whose step is not wider than the column.
    const bd::WaveView::Level* levelFor (const bd::WaveView& v, double span)
    {
        const bd::WaveView::Level* best = nullptr;
        for (const auto& l : v.levels)
        {
            if (l.step <= 0 || l.mn.empty() || l.mn.size() != l.mx.size())
                continue;
            if (best == nullptr || static_cast<double> (l.step) <= span)
                best = &l;
        }
        return best;
    }
}

Logo::Logo()
{
    setInterceptsMouseClicks (true, false);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setOpaque (false);
    setSize (kW, kH);
    refreshHint();
}

Logo::~Logo() = default;   // the CacheBytesToken gives the bytes back

juce::String Logo::hintText (bool ready)
{
    return ready ? juce::String ("drag me into your DAW (.wav)") : juce::String (juce::CharPointer_UTF8 ("preparing\xe2\x80\xa6"));
}

void Logo::refreshHint()
{
    setTooltip (hintText (DragOut::hasPlayed (view_.get())));
}

void Logo::setDragName (juce::String preset, juce::String note)
{
    dragPreset_ = std::move (preset);
    dragNote_ = std::move (note);
}

bool Logo::hitTest (int x, int y)
{
    // the canvas is larger than the wave box by the glow margin: only the box takes the mouse
    if (getWidth() >= kW + 2 * kPadX && getHeight() >= kH + 2 * kPadY)
        return juce::Rectangle<int> (kPadX, kPadY, kW, kH).contains (x, y);
    return juce::Component::hitTest (x, y);
}

void Logo::mouseEnter (const juce::MouseEvent&)
{
    if (tipWindow_ == nullptr)
        tipWindow_ = std::make_unique<juce::TooltipWindow> (nullptr, 600);
}

void Logo::prepareFile()
{
    dragFile_ = juce::File();
    if (! DragOut::hasPlayed (view_.get()))
        return;
    dragFile_ = DragOut::write (*view_, DragOut::dragRoot(),
                                DragOut::fileName (dragPreset_, dragNote_, view_->playedEndMs, juce::Time::getCurrentTime()));
}

void Logo::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    // a click alone writes nothing: the file is made in mouseDrag, when the drag really starts
    dragStarted_ = false;
    dragFile_ = juce::File();
}

void Logo::mouseDrag (const juce::MouseEvent& e)
{
    if (dragStarted_ || ! e.mods.isLeftButtonDown() || e.getDistanceFromDragStart() <= kDragPx)
        return;
    if (! dragFile_.existsAsFile())
        prepareFile();   // once per press, right before the drag starts (no played yet: nothing, the next move tries again)
    if (! dragFile_.existsAsFile())
        return;
    dragStarted_ = true;
    DragOut::startExternalDrag (juce::StringArray (dragFile_.getFullPathName()), this);
}

void Logo::mouseUp (const juce::MouseEvent&)
{
    dragStarted_ = false;
}

void Logo::setView (std::shared_ptr<const bd::WaveView> view)
{
    if (view == view_)
        return;
    const bool hadPicture = view_ != nullptr && image_.isValid();
    const bool newGeneration = view == nullptr || view_ == nullptr || view->generation != view_->generation;
    view_ = std::move (view);
    refreshHint();
    if (view_ == nullptr)
    {
        image_ = {};
        token_.set (0);
        dirty_ = true;
        repaint();
        return;
    }
    if (newGeneration || ! hadPicture)
        dirty_ = true;
    repaint();
}

void Logo::setFinalHz (double hz)
{
    if (! (hz > 0.0) || ! std::isfinite (hz))
        hz = 0.0;
    if (hz == finalHz_)
        return;
    finalHz_ = hz;
    dirty_ = true;
    repaint();
}

void Logo::paint (juce::Graphics& g)
{
    paintAt (g, g.getInternalContext().getPhysicalPixelScaleFactor());
}

void Logo::paintAt (juce::Graphics& g, float scale)
{
    if (view_ == nullptr || scale <= 0.0f)
        return;
    const int scaleMilli = juce::roundToInt (scale * 1000.0f);
    if (dirty_ || ! image_.isValid() || imageGen_ != view_->generation || imageScaleMilli_ != scaleMilli)
        build (scale);
    if (! image_.isValid())
        return;

    // the wave box is centred in the bounds, the canvas hangs over it by the padding
    const float ox = static_cast<float> (getWidth() - kW) * 0.5f - static_cast<float> (kPadX);
    const float oy = static_cast<float> (getHeight() - kH) * 0.5f - static_cast<float> (kPadY);
    const juce::Graphics::ScopedSaveState state (g);
    g.setOpacity (kOpacity);
    g.drawImageTransformed (image_, juce::AffineTransform::scale (1.0f / scale).translated (ox, oy), false);
}

void Logo::build (float scale)
{
    ++builds_;
    dirty_ = false;
    imageGen_ = view_->generation;
    imageScaleMilli_ = juce::roundToInt (scale * 1000.0f);
    image_ = {};
    token_.set (0);

    const auto& v = *view_;
    const auto* base = levelFor (v, 1.0);   // span 1: the finest level (the levels run finest first)
    if (base == nullptr)
        return;
    const double n = static_cast<double> (base->mn.size()) * base->step;   // samples covered
    const int cols = std::max (2, juce::roundToInt (static_cast<float> (kW) * scale));
    const double span = n / cols;
    // S:1310: when a column (of the 120 logical ones) holds more than 0.3 cycles of the final pitch, widen every column by
    // 0.6 cycle on each side: about 1.2 cycles per column, the edge is the envelope.
    constexpr double kSr = 48000.0;   // WaveView is 48 kHz
    const long long half = (finalHz_ > 0.0 && (n / static_cast<double> (kW) / kSr) * finalHz_ > 0.3)
                               ? static_cast<long long> (std::llround (kSr / finalHz_ * 0.6))
                               : 0;
    const auto total = static_cast<long long> (n);
    const auto* lv = levelFor (v, span);
    if (lv == nullptr)
        return;

    float pk = 0.0f;   // the peak of the whole take (every level holds the same extremes)
    for (std::size_t i = 0; i < lv->mn.size(); ++i)
        pk = std::max ({ pk, std::fabs (lv->mn[i]), std::fabs (lv->mx[i]) });
    const float k = pk > 1.0e-6f ? kHalfH / pk : 0.0f;
    const float yc = static_cast<float> (kPadY) + static_cast<float> (kH) * 0.5f;

    std::vector<float> hi (static_cast<std::size_t> (cols)), lo (static_cast<std::size_t> (cols));
    const int count = static_cast<int> (lv->mn.size());
    for (int x = 0; x < cols; ++x)
    {
        const auto c0 = static_cast<long long> (std::floor (x * span));
        const auto c1 = std::max (c0 + 1, static_cast<long long> (std::floor ((x + 1) * span)));
        const auto i0 = std::max (0LL, c0 - half);
        const auto i1 = std::max (i0 + 1, std::min (total, c1 + half));
        const int e0 = std::clamp (static_cast<int> (i0 / lv->step), 0, count - 1);
        const int e1 = std::clamp (static_cast<int> ((i1 + lv->step - 1) / lv->step), e0 + 1, count);
        float mx = -1.0e9f, mn = 1.0e9f;
        for (int e = e0; e < e1; ++e)
        {
            mx = std::max (mx, lv->mx[static_cast<std::size_t> (e)]);
            mn = std::min (mn, lv->mn[static_cast<std::size_t> (e)]);
        }
        const auto sx = static_cast<std::size_t> (x);
        hi[sx] = yc - mx * k;
        lo[sx] = std::max (yc - mn * k, hi[sx] + 1.0f / scale);   // S:1311 a column is at least one pixel high
    }

    const auto px = [&] (int x) { return static_cast<float> (kPadX) + (static_cast<float> (x) + 0.5f) / scale; };
    juce::Path edges, body;
    edges.startNewSubPath (px (0), hi[0]);
    for (int x = 1; x < cols; ++x)
        edges.lineTo (px (x), hi[static_cast<std::size_t> (x)]);
    edges.startNewSubPath (px (0), lo[0]);
    for (int x = 1; x < cols; ++x)
        edges.lineTo (px (x), lo[static_cast<std::size_t> (x)]);
    body.startNewSubPath (px (0), hi[0]);
    for (int x = 1; x < cols; ++x)
        body.lineTo (px (x), hi[static_cast<std::size_t> (x)]);
    for (int x = cols - 1; x >= 0; --x)
        body.lineTo (px (x), lo[static_cast<std::size_t> (x)]);
    body.closeSubPath();

    const int pw = std::max (1, juce::roundToInt (static_cast<float> (kW + 2 * kPadX) * scale));
    const int ph = std::max (1, juce::roundToInt (static_cast<float> (kH + 2 * kPadY) * scale));
    juce::Image img (juce::Image::ARGB, pw, ph, true, juce::NativeImageType());
    const auto neon = colourOf (Hue::wave);
    {
        juce::Graphics g (img);
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.addTransform (juce::AffineTransform::scale (scale));
            g.setColour (neon.withAlpha (kBodyAlpha));
            g.fillPath (body);
        }
        const auto glow = GlowCache::bake (edges, neon, kLogoRecipe, scale);
        if (glow.image.isValid())
            g.drawImageAt (glow.image, glow.origin.x, glow.origin.y);
    }
    image_ = img;
    token_.set (static_cast<std::size_t> (pw) * static_cast<std::size_t> (ph) * 4u);
}

} // namespace bd::plugin::ui
