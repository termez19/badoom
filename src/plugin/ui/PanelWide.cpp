#include "plugin/ui/PanelWide.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/biquad.h"
#include "core/ui_math.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr const char* kGap = "   ";
    constexpr const char* kBlurb = "drag the point: sideways = mono below, up / down = width";
    constexpr const char* kMonoD = "M14 14V1M6.5 3L11 7.5M21.5 3L17 7.5";
    constexpr int kDots = 1100;                      // the scope's dots
    constexpr double kScopeSeconds = 0.5;            // the scope looks at the first half second
    constexpr double kScopeRate = 48000.0;
    constexpr float kScopeCx = 36.0f, kScopeCy = 40.0f, kScopeR = 25.0f;

    double round1000 (double v) { return jsRound (v * 1000.0) / 1000.0; }

    const std::vector<double>& pointsHz()   // 20 Hz .. 20 kHz, 120 steps
    {
        static const std::vector<double> q = [] {
            std::vector<double> v (PanelWide::kPoints);
            for (int i = 0; i < PanelWide::kPoints; ++i)
                v[static_cast<size_t> (i)] = 20.0 * std::pow (1000.0, i / static_cast<double> (PanelWide::kPoints - 1));
            return v;
        }();
        return q;
    }

    // Text with its middle on yMid; x = left, right or centre edge by j.
    void text (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, float w = 150.0f)
    {
        float left = x;
        if (j == juce::Justification::centredRight)
            left = x - w;
        else if (j == juce::Justification::centred)
            left = x - w * 0.5f;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    juce::Path polyline (const std::vector<float>& xs, const std::vector<float>& ys)
    {
        juce::Path p;
        for (size_t i = 0; i < xs.size(); ++i)
            if (i == 0)
                p.startNewSubPath (xs[i], ys[i]);
            else
                p.lineTo (xs[i], ys[i]);
        return p;
    }

    void dashed (juce::Graphics& g, const juce::Path& p, float thickness = 1.0f)
    {
        constexpr float dashes[] = { 2.0f, 3.0f };
        juce::Path d;
        juce::PathStrokeType (thickness).createDashedStroke (d, p, dashes, 2);
        g.fillPath (d);
    }
}

// ---- the maths --------------------------------------------------------------------------------------------------------

double PanelWide::xOfHz (double hz) { return kX0 + std::log (hz / 20.0) / std::log (1000.0) * (kX1 - kX0); }
double PanelWide::hzOfX (double x) { return 20.0 * std::pow (1000.0, clampD ((x - kX0) / (kX1 - kX0), 0.0, 1.0)); }
double PanelWide::halfLine (double a) { return 0.6 + 1.1 * a; }
double PanelWide::fanEdgeHz (double xover) { return std::min (xover * 2.0, hzOfX (kX1 - 22.0)); }

PanelWide::Set PanelWide::setPoint (double x, double up)
{
    Set s;
    s.xover = jsRound (clampD (hzOfX (x), kXoverLo, kXoverHi) / 10.0) * 10.0;
    s.amount = round1000 (clampD (up / (kH * 0.5), 0.0, 1.0));
    return s;
}

double PanelWide::amountFromEdge (double up) { return round1000 (clampD (up / kH, 0.0, 1.0)); }

PanelWide::Set PanelWide::keyStep (double amount, double xover, int lr, int ud, bool fine)
{
    Set s { amount, xover };
    if (lr != 0)
        s.xover = jsRound (clampD (xover * std::pow (2.0, lr * (fine ? 1.0 / 24.0 : 1.0 / 4.0)), kXoverLo, kXoverHi) / 10.0) * 10.0;
    if (ud != 0)
        s.amount = round1000 (clampD (amount + ud * (fine ? 0.01 : 0.05), 0.0, 1.0));
    return s;
}

juce::String PanelWide::hzK (double f)
{
    if (f >= 1000.0)
        return juce::String (bd::uimath::toFixed (f / 1000.0, f >= 10000.0 ? 0 : 1)) + "k";
    return juce::String (static_cast<int> (jsRound (f)));
}

juce::String PanelWide::readoutFor (double amount, double xover)
{
    return juce::String ("width ") + emph (amount == 0.0 ? juce::String ("0") : juce::String (static_cast<int> (jsRound (amount * 100.0))))
           + kGap + "mono below " + emph (hzK (xover));
}

// ---- the panel ------------------------------------------------------------------------------------------------------

PanelWide::PanelWide (UiContext& ctx)
    : Panel ("wide", kContentW, kContentH),
      ctx_ (ctx),
      amount_ (ctx.proc, "wideAmount", [this] { onParam(); }),
      xover_ (ctx.proc, "wideXover", [this] { onParam(); }),
      mono_ (ctx.proc, "wideMonoCheck", [this] { onParam(); }),
      pic_ (ctx, kPicW, kPicH),
      row_ (colourOf (Setting::wide))
{
    addAndMakeVisible (pic_);
    addAndMakeVisible (row_);
    pic_.setTitle ("wide picture: the frequency fan. drag the point: sideways = mono below, up or down = width");
    pic_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    pic_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawPicture (g, c); };
    pic_.handles = [this] { return handles(); };

    const juce::Path mono = juce::Drawable::parseSVGPath (kMonoD);
    row_.setOptions ({ { "mono check", mono, "listen to left + right added together. a listening aid: it is never saved in the file", false, false } },
                     kBlurb);
    row_.onSelect = [this] (int) {
        ctx_.begin();
        put (mono_, mono_.plain() > 0.5 ? 0.0 : 1.0);
        ctx_.end();
    };

    fold_ = monoCheck() ? 1.0 : 0.0;
    ctx_.anim.addOnFrame (this);
    rebuildFan();
    onParam();
    relayout();
}

PanelWide::~PanelWide()
{
    ctx_.anim.want (this, false);
    ctx_.anim.removeOnFrame (this);
}

double PanelWide::amount() const { return amount_.plain(); }
double PanelWide::xover() const { return xover_.plain(); }
bool PanelWide::monoCheck() const { return mono_.plain() > 0.5; }

double PanelWide::brightnessAt (double hz) const
{
    const int i = juce::jlimit (0, kPoints - 1, juce::roundToInt (std::log (hz / 20.0) / std::log (1000.0) * (kPoints - 1)));
    return bright_[static_cast<size_t> (i)];
}

juce::Point<float> PanelWide::nodePos() const
{
    const double aE = amount() * (1.0 - fold_), xo = xover();
    return { static_cast<float> (xOfHz (xo)), static_cast<float> (kCy - halfLine (brightnessAt (xo)) - aE * kH * 0.5) };
}

juce::Point<float> PanelWide::edgePos (bool top) const
{
    const double aE = amount() * (1.0 - fold_), fe = fanEdgeHz (xover());
    const double t = halfLine (brightnessAt (fe)) + aE * kH;
    return { static_cast<float> (xOfHz (fe)), static_cast<float> (top ? kCy - t : kCy + t) };
}

juce::String PanelWide::readout() const { return readoutFor (amount(), xover()); }

juce::String PanelWide::widthText() const
{
    return amount() == 0.0 ? juce::String ("mono") : "width " + juce::String (static_cast<int> (jsRound (amount() * 100.0))) + " %";
}

void PanelWide::rebuildFan()
{
    bright_.assign (static_cast<size_t> (kPoints), 0.6);
    if (view_ == nullptr)
        return;
    const auto& sp = view_->specDb;
    std::vector<double> raw (static_cast<size_t> (kPoints));
    for (int i = 0; i < kPoints; ++i)
    {
        const int k = juce::jlimit (0, 160, juce::roundToInt (static_cast<double> (i) * 160.0 / (kPoints - 1)));
        const double db = static_cast<double> (sp[static_cast<size_t> (k)]) - PanelFilter::kSpDb;   // the loudest place at 0 dB
        raw[static_cast<size_t> (i)] = clampD (1.0 + db / 55.0, 0.0, 1.0);
    }
    for (int i = 0; i < kPoints; ++i)   // smoothed over 7 points
    {
        double s = 0.0;
        int n = 0;
        for (int k = -3; k <= 3; ++k)
            if (i + k >= 0 && i + k < kPoints)
            {
                s += raw[static_cast<size_t> (i + k)];
                ++n;
            }
        bright_[static_cast<size_t> (i)] = 0.22 + 0.78 * std::pow (s / n, 0.9);
    }
}

void PanelWide::rebuildCloud()
{
    // the stereo cloud of the sound as the plugin plays it: the side is the part above the crossover a few samples late
    cloud_.clear();
    cloudFor_ = xover();
    cloudView_ = view_.get();
    if (view_ == nullptr)
        return;
    const auto& src = view_->played.empty() ? view_->raw : view_->played;
    const size_t len = std::min (src.size(), static_cast<size_t> (kScopeSeconds * kScopeRate));
    if (len < 64)
        return;
    std::vector<double> lo (src.begin(), src.begin() + static_cast<std::ptrdiff_t> (len)), hi (len);
    bd::dsp::bqRun (bd::dsp::biquad (bd::dsp::BiquadType::lp, cloudFor_, kScopeRate, 0.707), lo.data(), 0, len);
    double pkM = 1.0e-6, pkH = 1.0e-6;
    for (size_t i = 0; i < len; ++i)
    {
        hi[i] = static_cast<double> (src[i]) - lo[i];
        pkM = std::max (pkM, std::abs (static_cast<double> (src[i])));
        pkH = std::max (pkH, std::abs (hi[i]));
    }
    const double ref = std::max (pkH, 0.1 * pkM);
    juce::Random rnd (4242);
    cloud_.reserve (kDots);
    for (int j = 0; j < kDots; ++j)
    {
        const double u = rnd.nextDouble();
        const size_t i = static_cast<size_t> (std::floor (std::pow (u, 1.8) * static_cast<double> (len - 1)));
        const double hd = hi[i >= 11 ? i - 11 : 0];
        const double side = (hd < 0 ? -1.0 : 1.0) * std::sqrt (std::min (1.0, std::abs (hd) / ref));
        const double sh = std::abs (hi[i]) / (std::abs (lo[i]) + std::abs (hi[i]) + 1.0e-9);
        cloud_.push_back ({ static_cast<float> (static_cast<double> (src[i]) / pkM), static_cast<float> (side), static_cast<float> (sh) });
    }
}

void PanelWide::setView (std::shared_ptr<const bd::WaveView> view)
{
    view_ = std::move (view);
    ++viewKey_;
    rebuildFan();
    cloudView_ = nullptr;   // the scope is made again when it is drawn
    pic_.repaint();
}

void PanelWide::layoutContent (juce::Rectangle<int> a)
{
    pic_.setBounds (a.getX(), a.getY() + 8, kPicW, kPicH);
    row_.setBounds (a.getX(), a.getY() + 8 + kPicH + 8, a.getWidth(), ModeRow::kHeight);
}

void PanelWide::onParam()
{
    row_.setOn (0, monoCheck());
    const double target = monoCheck() ? 1.0 : 0.0;
    if (fold_ != target)
    {
        if (motionReduced())
            fold_ = target;
        else
        {
            foldLastMs_ = ctx_.anim.nowMs();
            ctx_.anim.want (this, true);
        }
    }
    refreshReadout();
    pic_.repaint();
}

void PanelWide::onFrame (double nowMs)
{
    const double target = monoCheck() ? 1.0 : 0.0, dt = std::min (50.0, std::max (0.0, nowMs - foldLastMs_));
    foldLastMs_ = nowMs;
    fold_ = target > fold_ ? std::min (target, fold_ + dt / kFoldMs) : std::max (target, fold_ - dt / kFoldMs);
    pic_.repaint();
    if (fold_ == target)
        ctx_.anim.want (this, false);
}

const std::vector<double>& PanelWide::sideGains (double xo)
{
    if (xo != gainFor_)
    {
        gain_.resize (pointsHz().size());
        for (size_t i = 0; i < gain_.size(); ++i)
            gain_[i] = std::min (1.0, bd::uimath::sideGain (xo, pointsHz()[i]));
        gainFor_ = xo;
    }
    return gain_;
}

// ---- gestures -------------------------------------------------------------------------------------------------------

void PanelWide::put (ParamBinding& b, double v)
{
    b.begin();
    b.set (v);
    b.end();
}

void PanelWide::reset()   // the double-click: no width, the crossover back to 1500 (the history step is the caller's)
{
    put (amount_, 0.0);
    put (xover_, kXoverDefault);
}

std::vector<PicHandle> PanelWide::handles()
{
    const auto pt = nodePos();
    const auto hint = [this] { return widthText(); };
    const auto key = [this] (int lr, int ud, bool fine) {
        const auto s = keyStep (amount(), xover(), lr, ud, fine);
        if (lr != 0)
            put (xover_, s.xover);
        if (ud != 0)
            put (amount_, s.amount);
    };
    const auto begin = [this] {
        startAmount_ = amount();
        startXover_ = xover();
    };

    PicHandle p;   // the xy point: sideways = the crossover, up / down = the width, both in one gesture
    p.id = kPointId;
    p.kind = PicHandle::Kind::node;
    p.main = true;
    p.x = pt.x;
    p.y = pt.y;
    p.radius = 4.0f;
    p.axis = HandleArt::Axis::xy;
    p.off = fold_ > 0.5;
    p.colour = colourOf (Setting::wide);
    p.start = [this, begin, pt] {
        begin();
        tx_ = pt.x;
        up_ = amount() * kH * 0.5;
    };
    p.drag = [this] (const DragInfo& d) {
        if (d.first)
        {
            xover_.begin();
            amount_.begin();
        }
        tx_ = clampD (tx_ + d.dx, xOfHz (kXoverLo), xOfHz (kXoverHi));
        up_ = clampD (up_ - d.dy, 0.0, kH * 0.5);
        const auto s = setPoint (tx_, up_);
        xover_.set (s.xover);
        amount_.set (s.amount);
    };
    p.end = [this] (bool cancel) {
        if (cancel)
        {
            xover_.set (startXover_);
            amount_.set (startAmount_);
        }
        xover_.end();
        amount_.end();
    };
    p.dbl = [this] { reset(); };
    p.key = key;
    p.hint = [this] { return widthText() + kGap + "mono below " + hzK (xover()); };

    const auto edge = [&] (int id, bool top) {
        PicHandle e;   // an edge of the fan: grabbed anywhere on the open part, up / down = the width
        const auto at = edgePos (top);
        e.id = id;
        e.kind = PicHandle::Kind::hline;
        e.y = at.y;
        e.a0 = pt.x;
        e.a1 = static_cast<float> (kX1);
        e.hidden = ! top && amount() < 0.04;
        e.off = fold_ > 0.5;
        e.colour = colourOf (Setting::wide);
        e.axis = HandleArt::Axis::y;
        e.cursor = juce::MouseCursor::UpDownResizeCursor;
        e.start = [this, begin] {
            begin();
            up_ = amount() * kH;
        };
        e.drag = [this, top] (const DragInfo& d) {
            if (d.first)
                amount_.begin();
            up_ = clampD (up_ - (top ? 1.0 : -1.0) * d.dy, 0.0, kH);
            amount_.set (amountFromEdge (up_));
        };
        e.end = [this] (bool cancel) {
            if (cancel)
                amount_.set (startAmount_);
            amount_.end();
        };
        e.dbl = [this] { reset(); };
        e.key = key;
        e.hint = hint;
        return e;
    };
    return { edge (kTopEdgeId, true), edge (kBottomEdgeId, false), p };
}

// ---- the picture ------------------------------------------------------------------------------------------------------

void PanelWide::drawScope (juce::Graphics& g, juce::Colour colour, float aE)
{
    if (cloudFor_ != xover() || cloudView_ != view_.get())
        rebuildCloud();
    const float cx = kScopeCx, cy = kScopeCy, R = kScopeR, q = R * 0.7071f;
    g.setColour (grey::line2);
    g.drawEllipse (cx - R, cy - R, 2 * R, 2 * R, 1.0f);
    g.setColour (grey::frame);
    juce::Path cross;
    cross.startNewSubPath (cx - q, cy - q);
    cross.lineTo (cx + q, cy + q);
    cross.startNewSubPath (cx + q, cy - q);
    cross.lineTo (cx - q, cy + q);
    cross.startNewSubPath (cx - R, cy);
    cross.lineTo (cx + R, cy);
    g.strokePath (cross, juce::PathStrokeType (1.0f));
    g.setColour (amount() == 0.0 || fold_ > 0.5 ? juce::Colour (0xff5a5a5a) : juce::Colour (0xff222222));
    g.fillRect (cx, cy - R, 1.0f, 2 * R);

    const auto red = colourOf (Setting::wave).interpolatedWith (grey::t2, static_cast<float> (fold_));
    juce::Colour cs[9];
    for (int k = 0; k <= 8; ++k)
        cs[k] = red.interpolatedWith (colour, std::sqrt (k / 8.0f)).withAlpha (0.6f);
    for (const auto& d : cloud_)
    {
        const float s = d.s * aE;
        const int k = juce::roundToInt (juce::jlimit (0.0f, 1.0f, std::abs (s) * 2.2f + d.shade * 0.25f) * 8.0f);
        g.setColour (cs[k]);
        g.fillRect (cx + juce::jlimit (-1.0f, 1.0f, s) * 0.92f * R - 0.7f, cy - d.m * 0.92f * R - 0.7f, 1.4f, 1.4f);
    }
    g.setFont (mono (9.0f));
    g.setColour (monoCheck() ? grey::t1 : grey::t3);
    text (g, monoCheck() ? "you hear mono" : "stereo out", 6.0f, 72.0f, juce::Justification::centredLeft, 100.0f);
}

void PanelWide::drawPicture (juce::Graphics& g, PicCanvas& canvas)
{
    const double xo = xover(), amt = amount();
    const float aE = static_cast<float> (amt * (1.0 - fold_));
    const auto colour = colourOf (Setting::wide).interpolatedWith (grey::t2, static_cast<float> (fold_));
    const bool live = canvas.live();
    const bool hotEdge = canvas.hot (kTopEdgeId) || canvas.hot (kBottomEdgeId), hotPoint = canvas.hot (kPointId);
    const float x0 = static_cast<float> (kX0), x1 = static_cast<float> (kX1), cy = static_cast<float> (kCy), ax = static_cast<float> (kAxisY);
    const float X0 = static_cast<float> (xOfHz (xo));
    const auto& hz = pointsHz();
    const auto& gain = sideGains (xo);

    // the frequency axis
    g.setColour (grey::line3);
    for (double f : { 100.0, 1000.0, 10000.0 })
        g.fillRect (std::floor (static_cast<float> (xOfHz (f))), 14.0f, 1.0f, ax - 14.0f);
    g.setColour (grey::line2);
    g.fillRect (x0, std::floor (ax), x1 - x0, 1.0f);
    g.setFont (mono (9.0f));
    g.setColour (grey::t3);
    text (g, "100", std::floor (static_cast<float> (xOfHz (100.0))), ax + 10.0f, juce::Justification::centred, 40.0f);
    text (g, "1k", std::floor (static_cast<float> (xOfHz (1000.0))), ax + 10.0f, juce::Justification::centred, 40.0f);
    text (g, "10k", std::floor (static_cast<float> (xOfHz (10000.0))), ax + 10.0f, juce::Justification::centred, 40.0f);
    text (g, "l", x1 + 8.0f, cy - static_cast<float> (kH) * 0.55f, juce::Justification::centredLeft, 14.0f);
    text (g, "r", x1 + 8.0f, cy + static_cast<float> (kH) * 0.55f, juce::Justification::centredLeft, 14.0f);

    // the guide of the crossover (not a control: the point is)
    {
        juce::Path guide;
        guide.startNewSubPath (std::floor (X0) + 0.5f, 20.0f);
        guide.lineTo (std::floor (X0) + 0.5f, ax);
        g.setColour (colour.withAlpha (hotPoint ? 0.55f : 0.25f));
        dashed (g, guide);
    }

    // the ribbon
    std::vector<float> xs (hz.size()), up (hz.size()), dn (hz.size()), mid (hz.size(), cy);
    for (size_t i = 0; i < hz.size(); ++i)
    {
        const double hh = halfLine (bright_[i]) + static_cast<double> (aE) * kH * gain[i];
        xs[i] = static_cast<float> (xOfHz (hz[i]));
        up[i] = static_cast<float> (kCy - hh);
        dn[i] = static_cast<float> (kCy + hh);
    }
    const auto grad = [&] (juce::Colour col, float k) {
        const auto at = [&] (size_t i) { return col.withAlpha (juce::jlimit (0.0f, 1.0f, k * static_cast<float> (0.4 + 0.6 * (bright_[i] - 0.22) / 0.78))); };
        juce::ColourGradient cg (at (0), x0, 0.0f, at (hz.size() - 1), x1, 0.0f, false);
        for (size_t i = 4; i + 1 < hz.size(); i += 4)
            cg.addColour (static_cast<double> (i) / static_cast<double> (hz.size() - 1), at (i));
        return cg;
    };
    juce::Path body = polyline (xs, up);
    for (size_t i = hz.size(); i-- > 0;)
        body.lineTo (xs[i], dn[i]);
    body.closeSubPath();
    g.setGradientFill (grad (colour, hotEdge ? 0.6f : 0.42f));
    g.fillPath (body);
    if (aE > 0.02f)   // four fine lines inside the fan
        for (float fr : { -0.66f, -0.33f, 0.33f, 0.66f })
        {
            std::vector<float> ys (hz.size());
            for (size_t i = 0; i < hz.size(); ++i)
                ys[i] = cy + fr * (dn[i] - cy);
            g.setGradientFill (grad (colour, 0.2f));
            g.strokePath (polyline (xs, ys), juce::PathStrokeType (1.0f));
        }

    juce::Path lines = polyline (xs, up);
    lines.addPath (polyline (xs, dn));
    lines.addPath (polyline (xs, mid));
    const auto key = (static_cast<std::uint64_t> (juce::roundToInt (aE * 1000.0f)) << 40) ^ (static_cast<std::uint64_t> (std::lround (xo)) << 24)
                     ^ (static_cast<std::uint64_t> (juce::roundToInt (static_cast<float> (fold_) * 1000.0f)) << 8) ^ (viewKey_ & 0xff);
    glow_.draw (g, lines, colour, live ? kIconLiveRecipe : kIconRecipe, key, live ? 1 : 0);
    g.setGradientFill (grad (colour, hotEdge ? 1.0f : 0.8f));
    g.strokePath (polyline (xs, up), juce::PathStrokeType (hotEdge ? 2.0f : 1.5f));
    g.strokePath (polyline (xs, dn), juce::PathStrokeType (hotEdge ? 2.0f : 1.5f));
    g.setGradientFill (grad (mixWhite (colour, 0.35f), 1.0f));
    g.strokePath (polyline (xs, mid), juce::PathStrokeType (1.4f));

    if (fold_ > 0.02 && amt > 0.0)   // where the fan was, dashed grey
        for (int side = -1; side <= 1; side += 2)
        {
            std::vector<float> ys (hz.size());
            for (size_t i = 0; i < hz.size(); ++i)
                ys[i] = static_cast<float> (kCy + side * (halfLine (bright_[i]) + amt * kH * gain[i]));
            g.setColour (grey::t2.withAlpha (0.5f * static_cast<float> (fold_)));
            dashed (g, polyline (xs, ys));
        }

    // the words on the picture
    g.setFont (mono (9.0f));
    g.setColour (hotPoint ? grey::t1 : grey::t2);
    const bool right = X0 > 250.0f;
    text (g, "mono below " + hzK (xo), X0 + (right ? -5.0f : 5.0f), 9.0f,
          right ? juce::Justification::centredRight : juce::Justification::centredLeft);
    g.setColour (grey::t3);
    text (g, "mono", X0 - 8.0f, cy + 14.0f, juce::Justification::centredRight, 60.0f);
    if (amt == 0.0 && ! live && ! monoCheck())
        text (g, "drag the point up to open the fan", x1, cy - 26.0f, juce::Justification::centredRight, 200.0f);

    drawScope (g, colour, aE);
}

} // namespace bd::plugin::ui
