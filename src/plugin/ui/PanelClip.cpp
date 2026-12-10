#include "plugin/ui/PanelClip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "core/ui_math.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr double kSr = 48.0;                    // samples per ms of the view
    const juce::String kGap ("   ");                // S:714 GAPTXT

    // The blurbs under the row of modes (mockup part5g.html BLURB; the names are shave / squash / both).
    const char* const kModeName[] = { "shave", "squash", "both" };
    const char* const kModeBlurb[] = { "shave the tops: louder, a little grit", "turn the loud part down: clean",
                                       "shave a little, then turn down" };

    // JS Math.round for the roundings of the page (a tie goes up).
    double round1 (double v) noexcept { return jsRound (v * 10.0) / 10.0; }
    double round2 (double v) noexcept { return jsRound (v * 100.0) / 100.0; }

    std::uint64_t keyOf (std::initializer_list<double> values) noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const double v : values)
        {
            std::uint64_t bits = 0;
            std::memcpy (&bits, &v, sizeof bits);
            h = (h ^ bits) * 1099511628211ull;
        }
        return h;
    }

    // The parameters one drag touches: each is begun at its first change, all are ended together (one host gesture each).
    struct Touch
    {
        ParamBinding* open[5] {};
        int n = 0;

        void set (ParamBinding& b, double value)
        {
            if (std::abs (b.plain() - value) < 1.0e-6)
                return;
            bool known = false;
            for (int i = 0; i < n; ++i)
                known = known || open[i] == &b;
            if (! known && n < 5)
            {
                b.begin();
                open[n++] = &b;
            }
            b.set (value);
        }

        void end()
        {
            for (int i = 0; i < n; ++i)
                open[i]->end();
            n = 0;
        }
    };

    // Canvas text: 9 px, middle baseline at yMid.
    void label (juce::Graphics& g, const juce::String& text, float x, float yMid, juce::Justification j, juce::Colour c, bool bold = false)
    {
        constexpr float w = 160.0f;
        g.setColour (c);
        g.setFont (bold ? mono (11.0f, 700) : mono (9.0f));
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (text, juce::Rectangle<float> (left, yMid - 7.0f, w, 14.0f), j, false);
    }

    // The same on a dark plate (lab in the mockup), so it reads over the wave.
    void plate (juce::Graphics& g, const juce::String& text, float x, float yMid, bool alignRight, juce::Colour c)
    {
        const auto font = mono (9.0f);
        const float w = juce::GlyphArrangement::getStringWidth (font, text);
        const float x0 = alignRight ? x - w : x;
        g.setColour (juce::Colours::black.withAlpha (0.72f));
        g.fillRect (x0 - 3.0f, yMid - 7.0f, w + 6.0f, 14.0f);
        g.setColour (c);
        g.setFont (font);
        g.drawText (text, juce::Rectangle<float> (x0, yMid - 7.0f, w + 2.0f, 14.0f), juce::Justification::centredLeft, false);
    }

    void hline (juce::Graphics& g, double y, float x0, float x1, juce::Colour c, float thick = 1.0f)
    {
        g.setColour (c);
        g.fillRect (x0, static_cast<float> (std::floor (y)) + 0.5f - thick * 0.5f, x1 - x0, thick);
    }

    void dashedH (juce::Graphics& g, double y, float x1, juce::Colour c)
    {
        g.setColour (c);
        const float yy = static_cast<float> (std::floor (y));
        for (float x = 0.0f; x < x1; x += 5.0f)
            g.fillRect (x, yy, std::min (2.0f, x1 - x), 1.0f);
    }

    void polyline (juce::Path& p, const std::vector<juce::Point<float>>& pts)
    {
        for (size_t i = 0; i < pts.size(); ++i)
        {
            if (i == 0)
                p.startNewSubPath (pts[i]);
            else
                p.lineTo (pts[i]);
        }
    }

    // P.curve: halo, glow, core from the cache; a hand dragging drops the halo and the blur (no blur per frame);
    // off = a plain grey line.
    void curve (juce::Graphics& g, GlowCache& cache, const juce::Path& p, juce::Colour c, bool off, bool live, std::uint64_t key,
                float a = 1.0f)
    {
        if (p.isEmpty())
            return;
        if (off)
        {
            g.setColour (juce::Colour (0xff5a5a5a));
            g.strokePath (p, juce::PathStrokeType (1.0f));
        }
        else if (live)
        {
            g.setColour (c.withAlpha (0.55f * a));
            g.strokePath (p, juce::PathStrokeType (2.2f));
            g.setColour (mixWhite (c, 0.25f).withAlpha (a));
            g.strokePath (p, juce::PathStrokeType (1.3f));
        }
        else
            cache.draw (g, p, c, kIconRecipe, key, a);
    }

    double toDbAmp (double a) noexcept { return a > 1.0e-9 ? 20.0 * std::log10 (a) : -180.0; }
}

struct PanelClip::Impl
{
    Impl (Processor& p, const std::function<void()>& changed)
        : push (p, "outPush", changed), mode (p, "outMode", changed), knee (p, "outKnee", changed),
          release (p, "outRelease", changed), ceiling (p, "outCeiling", changed)
    {
    }

    ParamBinding push, mode, knee, release, ceiling;
    Touch touch;   // the drag in the hand
};

// ---- the maps -------------------------------------------------------------------------------------------------------------

double PanelClip::ampOfDb (double db) noexcept
{
    return std::pow (10.0, db / 20.0);
}

double PanelClip::ceilingOfTopY (double y) noexcept
{
    const double c = (kMid - y) / kPpu;
    return std::clamp (round1 (toDbAmp (c)), -12.0, 0.0);
}

double PanelClip::ceilingOfLowY (double y) noexcept
{
    const double c = (y - kMid) / kPpu;
    return std::clamp (round1 (toDbAmp (c)), -12.0, 0.0);
}

double PanelClip::zoneLevel (double knee, double ceilingDb) noexcept
{
    return ampOfDb (ceilingDb) * (1.0 - 0.9 * knee);
}

double PanelClip::kneeOfY (double y, double ceilingDb) noexcept
{
    const double c = ampOfDb (ceilingDb);
    return round2 (std::clamp ((1.0 - (kMid - y) / kPpu / c) / 0.9, 0.0, 1.0));
}

double PanelClip::pushOfDb (double pushDb) noexcept
{
    return std::clamp (jsRound (pushDb / kPushDb * 200.0) / 200.0, 0.0, 1.0);
}

const char* PanelClip::modeName (int mode) noexcept
{
    return kModeName[std::clamp (mode, 0, 2)];
}

juce::String PanelClip::readoutOf (double push, double ceilingDb, double cutDb)
{
    using uimath::toFixed;
    juce::String s = emph ("+" + juce::String (toFixed (kPushDb * push, 1))) + " dB" + kGap + "ceiling "
                     + emph (juce::String (toFixed (ceilingDb, 1)));
    if (cutDb >= 0.0)
        s += kGap + "cut " + emph (juce::String (cutDb < 0.05 ? "0" : toFixed (cutDb, 1))) + " dB";
    return s;
}

juce::Path PanelClip::modeGlyph (int mode)
{
    // one cycle of a sine pushed into the clip curve (S:1524-1529 clipGlyph(push, k, 28, 15)); shave = pushed and round,
    // squash = a clean sine between two dashed ceilings, both = a little of each
    const double push = mode == 0 ? 0.8 : mode == 1 ? 0.0 : 0.5, k = mode == 0 ? 0.1 : mode == 1 ? 0.0 : 0.5;
    const double w = ModeRow::kGlyphW, h = ModeRow::kGlyphH, g = 1.5 + 2.5 * push, a = h / 2 - 1.5;
    const auto r1 = [] (double v) { return static_cast<float> (std::round (v * 10.0) / 10.0); };   // toFixed(1)
    juce::Path path;
    for (int i = 0; i <= 40; ++i)
    {
        const float px = r1 (1.0 + static_cast<double> (i) / 40.0 * (w - 2.0));
        const float py = r1 (h / 2 - uimath::clipCurve (0.8 * g * std::sin (2.0 * 3.141592653589793 * i / 40.0), k) * a);
        if (i == 0)
            path.startNewSubPath (px, py);
        else
            path.lineTo (px, py);
    }
    if (mode != 0)   // the dashed ceilings 'M1 1.5H27M1 13.5H27', drawn as short strokes
        for (const float y : { 1.5f, 13.5f })
            for (float x = 1.0f; x < 27.0f; x += 4.0f)
            {
                path.startNewSubPath (x, y);
                path.lineTo (std::min (x + 1.0f, 27.0f), y);
            }
    return path;
}

// ---- the loupe (the data under the picture) ---------------------------------------------------------------------------------

PanelClip::Loupe PanelClip::analyse (const bd::WaveView& v)
{
    Loupe L;
    if (! v.inPeakDb.empty())
    {
        L.hasIn = true;
        L.inPeakDb = static_cast<double> (v.inPeakDb.front());   // loudest first
    }
    const auto& s = v.raw;
    const int M = static_cast<int> (s.size());
    if (M < 16)
        return L;
    float pk = 0.0f;
    int ipk = 0;
    for (int i = 0; i < M; ++i)
    {
        const float a = std::abs (s[static_cast<size_t> (i)]);
        if (a > pk)
        {
            pk = a;
            ipk = i;
        }
    }
    if (pk < 1.0e-5f)
        return L;
    L.ok = true;
    L.outPeakDb = toDbAmp (static_cast<double> (pk));
    L.peakMs = static_cast<double> (ipk) / kSr;

    // the time of the strip: up to where the sound falls 18 dB under its peak, 120..400 ms (and never past the sound)
    int tl = 0;
    for (int i = M - 1; i >= 0; --i)
        if (std::abs (s[static_cast<size_t> (i)]) >= pk * 0.126f)
        {
            tl = i;
            break;
        }
    L.spanMs = std::max (1.0, std::min (std::clamp (static_cast<double> (tl) / kSr + 10.0, 120.0, 400.0), static_cast<double> (M) / kSr));

    // the loudest period: the half-wave of the peak, and the same length on both sides
    L.sign = s[static_cast<size_t> (ipk)] < 0.0f ? -1 : 1;
    int z0 = ipk, z1 = ipk;
    while (z0 > 0 && s[static_cast<size_t> (z0 - 1)] * static_cast<float> (L.sign) > 0.0f)
        --z0;
    while (z1 < M - 1 && s[static_cast<size_t> (z1 + 1)] * static_cast<float> (L.sign) > 0.0f)
        ++z1;
    L.z0 = z0;
    L.z1 = z1;
    const int len = std::max (8, z1 - z0);
    L.i0 = std::max (0, static_cast<int> (std::lround (z0 - 0.8 * len)));
    L.i1 = std::min (M, static_cast<int> (std::lround (z1 + 0.8 * len)));
    if (L.i1 - L.i0 < 8)
    {
        L.i0 = std::max (0, ipk - 8);
        L.i1 = std::min (M, ipk + 8);
    }

    // the wave of the window on the plot: one point per sample, or the min and max of every column when there are many
    const int n = L.i1 - L.i0;
    const auto yOf = [] (float a) { return static_cast<float> (std::clamp (yOfAmp (static_cast<double> (a)), -200.0, 400.0)); };
    if (n <= 2 * kPlotW)
    {
        L.out.reserve (static_cast<size_t> (n));
        for (int i = L.i0; i < L.i1; ++i)
            L.out.emplace_back (static_cast<float> (i - L.i0) * kPlotW / static_cast<float> (n), yOf (s[static_cast<size_t> (i)]));
    }
    else
    {
        L.out.reserve (static_cast<size_t> (kPlotW) * 2);
        for (int col = 0; col < kPlotW; ++col)
        {
            const int a = L.i0 + static_cast<int> (static_cast<long long> (col) * n / kPlotW);
            const int b = std::max (a + 1, L.i0 + static_cast<int> (static_cast<long long> (col + 1) * n / kPlotW));
            float mn = 9.0f, mx = -9.0f;
            int im = a, iM = a;
            for (int j = a; j < b && j < M; ++j)
            {
                const float x = s[static_cast<size_t> (j)];
                if (x < mn)
                {
                    mn = x;
                    im = j;
                }
                if (x > mx)
                {
                    mx = x;
                    iM = j;
                }
            }
            const float x = static_cast<float> (col) + 0.5f;
            if (im < iM)
            {
                L.out.emplace_back (x, yOf (mn));
                L.out.emplace_back (x, yOf (mx));
            }
            else
            {
                L.out.emplace_back (x, yOf (mx));
                L.out.emplace_back (x, yOf (mn));
            }
        }
    }
    return L;
}

// ---- the panel ------------------------------------------------------------------------------------------------------------

PanelClip::PanelClip (UiContext& ctx)
    : Panel ("clip", kContentW, kContentH), ctx_ (ctx), canvas_ (ctx, kPicW, kPicH), modes_ (colourOf (Setting::clip))
{
    impl_ = std::make_unique<Impl> (ctx.proc, [this] { onParam(); });

    canvas_.handles = [this] { return makeHandles(); };
    canvas_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintPicture (g, c); };
    addAndMakeVisible (canvas_);

    modes_.onSelect = [this] (int i)
    {
        ctx_.begin();
        Touch t;
        t.set (impl_->mode, i);
        t.end();
        ctx_.end();
    };
    addAndMakeVisible (modes_);
    syncModes();
    relayout();
}

PanelClip::~PanelClip() = default;

void PanelClip::layoutContent (juce::Rectangle<int> area)
{
    canvas_.setBounds (area.getX(), area.getY() + kPicTop, kPicW, kPicH);
    modes_.setBounds (area.getX(), area.getY() + kModesTop, area.getWidth(), ModeRow::kHeight);
}

void PanelClip::paintContent (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (grey::t3);
    g.setFont (mono (10.0f));
    g.drawText (juce::String (juce::CharPointer_UTF8 ("wave = push \xc2\xb7 line = ceiling \xc2\xb7 edge = knee \xc2\xb7 tail = release")),
                area.getX(), area.getY() + kHintTop, area.getWidth(), 14, juce::Justification::centredLeft, false);
}

double PanelClip::cutDb() const noexcept
{
    if (impl_ == nullptr || ! loupe_.ok || ! loupe_.hasIn)
        return -1.0;
    return std::max (0.0, loupe_.inPeakDb + kPushDb * impl_->push.plain() - loupe_.outPeakDb);
}

juce::String PanelClip::readout() const
{
    if (impl_ == nullptr)
        return {};
    return readoutOf (impl_->push.plain(), impl_->ceiling.plain(), cutDb());
}

void PanelClip::setView (std::shared_ptr<const bd::WaveView> v)
{
    if (view_ == v)
        return;
    view_ = std::move (v);
    loupe_ = view_ != nullptr ? analyse (*view_) : Loupe {};
    loupe_.serial = ++serial_;
    canvas_.repaint();
    refreshReadout();
}

void PanelClip::syncModes()
{
    const int mode = std::clamp (static_cast<int> (std::lround (impl_->mode.plain())), 0, 2);
    if (mode != shownMode_)
    {
        // the line under the row says the blurb of the mode that is on while the mouse is elsewhere
        std::vector<ModeRow::Option> opts;
        for (int i = 0; i < 3; ++i)
            opts.push_back ({ modeName (i), modeGlyph (i), kModeBlurb[i], false, false });
        modes_.setOptions (std::move (opts), kModeBlurb[mode]);
        shownMode_ = mode;
    }
    modes_.setSelected (mode);
}

void PanelClip::onParam()
{
    syncModes();
    canvas_.repaint();
    refreshReadout();
}

// ---- handles --------------------------------------------------------------------------------------------------------------

std::vector<PicHandle> PanelClip::makeHandles()
{
    auto& I = *impl_;
    const double pushV = I.push.plain(), ceilV = I.ceiling.plain(), kneeV = I.knee.plain(), relV = I.release.plain();
    const int mode = std::clamp (static_cast<int> (std::lround (I.mode.plain())), 0, 2);
    const auto C = colourOf (Setting::clip);
    const double c = ampOfDb (ceilV), yTop = yOfAmp (c), yLow = kMid + c * kPpu;

    // arrows: up / down = ceiling (0.5, Shift 0.1 dB), left / right = push (0.05, Shift 0.01); one complete edit per press
    const auto key = [this] (int lr, int ud, bool fine)
    {
        auto& i = *impl_;
        Touch t;
        if (ud != 0)
            t.set (i.ceiling, std::clamp (round1 (i.ceiling.plain() + ud * (fine ? 0.1 : 0.5)), -12.0, 0.0));
        if (lr != 0)
        {
            const double np = std::clamp (round2 (i.push.plain() + lr * (fine ? 0.01 : 0.05)), 0.0, 1.0);
            t.set (i.push, np);
            if (np > 0.0)
                lastPush_ = np;
        }
        t.end();
    };
    // Starts a drag: the values to put back on Esc, the positions the handles move from.
    const auto start = [this]
    {
        auto& i = *impl_;
        hand_.push = i.push.plain();
        hand_.ceiling = i.ceiling.plain();
        hand_.knee = i.knee.plain();
        hand_.release = i.release.plain();
        hand_.pd = kPushDb * hand_.push;
        hand_.ty = yOfAmp (ampOfDb (hand_.ceiling));
        hand_.tk = yOfAmp (zoneLevel (hand_.knee, hand_.ceiling));
        hand_.ppms = loupe_.ppms();
        hand_.xp = loupe_.peakX();
        hand_.nx = hand_.xp + hand_.release * hand_.ppms;
        i.touch.end();
    };
    // After the last move: Esc puts the values of the start back, then the host gestures end.
    const auto end = [this] (bool cancel)
    {
        auto& i = *impl_;
        if (cancel)
        {
            i.touch.set (i.push, hand_.push);
            i.touch.set (i.ceiling, hand_.ceiling);
            i.touch.set (i.knee, hand_.knee);
            i.touch.set (i.release, hand_.release);
        }
        i.touch.end();
    };
    const double yMin = yOfAmp (1.0), yMax = yOfAmp (ampOfDb (-12.0));   // the top line stays between 0 and -12 dB

    std::vector<PicHandle> hs;

    PicHandle p;   // the wave: drag up / down = push, 1 px = 0.2 dB; the whole picture takes the press
    p.id = push;
    p.kind = PicHandle::Kind::node;
    p.main = true;
    p.x = kPushGripX;
    p.y = static_cast<float> (kMid);
    p.off = pushV == 0.0;
    p.colour = C;
    p.axis = HandleArt::Axis::y;
    p.cursor = juce::MouseCursor::UpDownResizeCursor;
    p.start = start;
    p.drag = [this] (const DragInfo& d)
    {
        hand_.pd = std::clamp (hand_.pd - static_cast<double> (d.dy) * 0.2, 0.0, kPushDb);
        const double np = pushOfDb (hand_.pd);
        impl_->touch.set (impl_->push, np);
        if (np > 0.0)
            lastPush_ = np;
    };
    p.end = end;
    p.dbl = [this]   // push off, and back to where it was
    {
        auto& i = *impl_;
        Touch t;
        const double now = i.push.plain();
        if (now != 0.0)
        {
            lastPush_ = now;
            t.set (i.push, 0.0);
        }
        else
            t.set (i.push, lastPush_);
        t.end();
    };
    p.key = key;
    p.hint = [this] { return juce::String ("push +" + uimath::toFixed (kPushDb * impl_->push.plain(), 1) + " dB"); };
    hs.push_back (p);

    PicHandle k;   // the knee: the lower edge of the soft zone under the ceiling; not in squash
    k.id = knee;
    k.kind = PicHandle::Kind::node;
    k.x = kKneeX;
    k.y = static_cast<float> (yOfAmp (zoneLevel (kneeV, ceilV)));
    k.radius = 2.5f;
    k.hidden = mode == 1;
    k.colour = C;
    k.axis = HandleArt::Axis::y;
    k.cursor = juce::MouseCursor::UpDownResizeCursor;
    k.start = start;
    k.drag = [this, c] (const DragInfo& d)
    {
        hand_.tk = std::clamp (hand_.tk + static_cast<double> (d.dy), yOfAmp (c), yOfAmp (c * 0.1));
        impl_->touch.set (impl_->knee, kneeOfY (hand_.tk, impl_->ceiling.plain()));
    };
    k.end = end;
    k.dbl = [this] { impl_->knee.reset(); };   // 0.35
    k.key = key;
    k.hint = [this] { return juce::String ("knee ") + juce::String (uimath::toFixed (jsRound (impl_->knee.plain() * 100.0), 0)); };
    hs.push_back (k);

    PicHandle r;   // the release: the node on the tail of the strip, sideways; not in shave
    r.id = release;
    r.kind = PicHandle::Kind::node;
    r.x = static_cast<float> (std::min (static_cast<double> (kPlotW - 4), loupe_.peakX() + relV * loupe_.ppms()));
    r.y = static_cast<float> (kBase);
    r.radius = 3.0f;
    r.hidden = mode == 0;
    r.colour = C;
    r.axis = HandleArt::Axis::x;
    r.cursor = juce::MouseCursor::LeftRightResizeCursor;
    r.start = start;
    r.drag = [this] (const DragInfo& d)
    {
        hand_.nx += static_cast<double> (d.dx);
        impl_->touch.set (impl_->release, jsRound (std::clamp ((hand_.nx - hand_.xp) / hand_.ppms, 10.0, 500.0)));
    };
    r.end = end;
    r.dbl = [this] { impl_->release.reset(); };   // 60
    r.key = key;
    r.hint = [this] { return juce::String ("back in ") + juce::String (uimath::toFixed (jsRound (impl_->release.plain()), 0)) + " ms"; };
    hs.push_back (r);

    for (const bool low : { false, true })   // the ceiling: two lines, mirrored; each has its grip
    {
        PicHandle l;
        l.id = low ? ceilingLow : ceiling;
        l.kind = PicHandle::Kind::hline;
        l.y = static_cast<float> (low ? yLow : yTop);
        l.a0 = 0.0f;
        l.a1 = kCeilingGripX;
        l.colour = C;
        l.axis = HandleArt::Axis::y;
        l.cursor = juce::MouseCursor::UpDownResizeCursor;
        l.start = start;
        l.drag = [this, low, yMin, yMax] (const DragInfo& d)
        {
            hand_.ty = std::clamp (hand_.ty + static_cast<double> (low ? -d.dy : d.dy), yMin, yMax);   // the top line is the measure
            impl_->touch.set (impl_->ceiling, ceilingOfTopY (hand_.ty));
        };
        l.end = end;
        l.dbl = [this] { impl_->ceiling.reset(); };   // -0.3
        l.key = key;
        l.hint = [this] { return juce::String ("ceiling ") + juce::String (uimath::toFixed (impl_->ceiling.plain(), 1)) + " dB"; };
        hs.push_back (l);
    }
    return hs;
}

// ---- the picture under the handles ------------------------------------------------------------------------------------------

void PanelClip::paintPicture (juce::Graphics& g, PicCanvas& cv)
{
    auto& I = *impl_;
    const double pushV = I.push.plain(), ceilV = I.ceiling.plain(), kneeV = I.knee.plain();
    const int mode = std::clamp (static_cast<int> (std::lround (I.mode.plain())), 0, 2);
    const auto C = colourOf (Setting::clip), RED = colourOf (Hue::wave);
    const bool off = pushV == 0.0, live = cv.live();
    const double c = ampOfDb (ceilV), y1 = yOfAmp (c), y2 = kMid + c * kPpu;
    const float PW = static_cast<float> (kPlotW);
    const auto& L = loupe_;

    // ---- the plot ----
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (0, 0, kPlotW, kPlotH);
        g.setColour (grey::line2);
        g.fillRect (0.0f, static_cast<float> (std::floor (kMid)), PW, 1.0f);

        if (mode != 1)   // the soft zone under the ceiling: from the ceiling down to the knee line (not in squash)
        {
            const double lv = zoneLevel (kneeV, ceilV), z1 = yOfAmp (lv), z2 = kMid + lv * kPpu;
            g.setColour (C.withAlpha (0.07f));
            g.fillRect (0.0f, static_cast<float> (y1), PW, static_cast<float> (z1 - y1));
            g.fillRect (0.0f, static_cast<float> (z2), PW, static_cast<float> (y2 - z2));
            const auto dash = C.withAlpha (cv.hot (knee) ? 0.7f : 0.35f);
            dashedH (g, z1, PW, dash);
            dashedH (g, z2, PW, dash);
        }

        if (L.ok && L.hasIn)   // the ghost: the loudest input peak times the push, as a sine through the zero crossings
        {
            const double amp = ampOfDb (L.inPeakDb + kPushDb * pushV);
            const int n = L.i1 - L.i0;
            const double half = static_cast<double> (L.z1 - L.z0 + 1);
            juce::Path ghost;
            for (int col = 0; col <= kPlotW; col += 2)
            {
                const double i = static_cast<double> (L.i0) + static_cast<double> (col) / kPlotW * n;
                const double v = L.sign * amp * std::sin (3.141592653589793 * (i - (L.z0 - 0.5)) / half);
                const float y = static_cast<float> (std::clamp (yOfAmp (v), -3000.0, 3000.0));
                if (col == 0)
                    ghost.startNewSubPath (0.0f, y);
                else
                    ghost.lineTo (static_cast<float> (col), y);
            }
            for (const bool up : { true, false })   // what the ghost has above the ceiling (and under the mirrored one): red
            {
                const double yl = up ? y1 : y2;
                juce::Graphics::ScopedSaveState part (g);
                if (up)
                    g.reduceClipRegion (0, 0, kPlotW, static_cast<int> (std::floor (yl)));
                else
                    g.reduceClipRegion (0, static_cast<int> (std::ceil (yl)), kPlotW, kPlotH - static_cast<int> (std::ceil (yl)));
                juce::Path fill (ghost);
                fill.lineTo (PW, static_cast<float> (yl));
                fill.lineTo (0.0f, static_cast<float> (yl));
                fill.closeSubPath();
                g.setColour (RED.withAlpha (0.5f));
                g.fillPath (fill);
                g.setColour (RED.withAlpha (0.95f));
                g.strokePath (ghost, juce::PathStrokeType (1.2f));
            }
            g.setColour (juce::Colour (0xff6a6a6a).withAlpha (0.9f));
            g.strokePath (ghost, juce::PathStrokeType (1.0f));
        }

        if (L.ok)   // what comes out: the real raw
        {
            juce::Path outPath;
            polyline (outPath, L.out);
            curve (g, glow_, outPath, C, off, live, keyOf ({ 1.0, static_cast<double> (L.serial) }));
        }
    }

    // ---- the ceiling: two lines, mirrored, across the plot ----
    {
        const bool hot = cv.hot (ceiling) || cv.hot (ceilingLow);
        const float th = hot ? 2.0f : 1.5f;
        hline (g, y1, 0.0f, PW, C.withAlpha (hot ? 1.0f : 0.8f), th);
        hline (g, y2, 0.0f, PW, C.withAlpha (hot ? 1.0f : 0.8f), th);
        plate (g, "ceiling " + juce::String (uimath::toFixed (ceilV, 1)) + " dB", 5.0f, static_cast<float> (y1) - 9.0f, false,
               hot ? C : C.withAlpha (0.8f));
    }

    // ---- the knee label ----
    if (mode != 1)
    {
        const float ky = static_cast<float> (yOfAmp (zoneLevel (kneeV, ceilV)));
        const char* word = kneeV < 0.2 ? "hard" : kneeV > 0.6 ? "soft" : "knee";
        plate (g, word, kKneeX - 9.0f, ky + (kneeV < 0.12 ? 10.0f : 0.0f), true, cv.hot (knee) ? grey::t1 : juce::Colour (0xff7a7a7a));
    }

    // ---- notes on the plot ----
    if (! L.ok)
        plate (g, "no sound yet", 5.0f, 14.0f, false, grey::t3);
    else
    {
        const double cut = cutDb();
        const char* t = off ? "push is 0: drag the wave up to make it louder"
                        : (cut >= 0.0 && cut < 0.05) ? "nothing cut: push to make it louder"
                        : mode == 1 ? "squash does not shave: it turns the loud part down" : "";
        if (*t != 0)
            plate (g, t, 5.0f, kPlotH - 9.0f, false, (cut >= 0.0 && cut < 0.05 && ! off) ? colourOf (Hue::amp) : juce::Colour (0xff7a7a7a));
        plate (g, "loudest period, at " + juce::String (static_cast<int> (std::lround (L.peakMs))) + " ms", PW - 5.0f, 7.0f, true,
               juce::Colour (0xff7a7a7a));
    }
    if (! off)
        plate (g, "push +" + juce::String (uimath::toFixed (kPushDb * pushV, 1)) + " dB", PW - 5.0f, kPlotH - 9.0f, true,
               cv.hot (push) ? grey::t1 : juce::Colour (0xff9a9a9a));

    paintMeterAndStrip (g, cv, mode);
}

void PanelClip::paintMeterAndStrip (juce::Graphics& g, PicCanvas& cv, int mode)
{
    auto& I = *impl_;
    const double pushV = I.push.plain(), ceilV = I.ceiling.plain(), relV = I.release.plain();
    const auto C = colourOf (Setting::clip), RED = colourOf (Hue::wave), GREEN = colourOf (Hue::amp);
    const bool off = pushV == 0.0, live = cv.live();
    const auto& L = loupe_;
    const float PW = static_cast<float> (kPlotW), mx = static_cast<float> (kMeterX);
    const double cut = cutDb();
    const bool nothing = cut >= 0.0 && cut < 0.05;

    // ---- the meter: in (grey) / out (yellow) / cut (red) ----
    constexpr float my0 = 44.0f;
    const auto my = [] (double db) { return static_cast<float> (kPlotH - (std::clamp (db, -24.0, 18.0) + 24.0) / 42.0 * (kPlotH - 44.0)); };
    g.setColour (juce::Colour (0xff0c0c0c));
    g.fillRect (mx + 1.0f, my0, 13.0f, kPlotH - my0);
    g.fillRect (mx + 16.0f, my0, 13.0f, kPlotH - my0);
    if (L.ok)
    {
        const float yout = my (L.outPeakDb);
        if (L.hasIn)
        {
            const float yin = my (L.inPeakDb + kPushDb * pushV);
            g.setColour (nothing ? GREEN.withAlpha (0.55f) : juce::Colour (0xff3c3c3c));
            g.fillRect (mx + 1.0f, yin, 13.0f, kPlotH - yin);
            if (! nothing)
            {
                g.setColour (RED.withAlpha (0.85f));
                g.fillRect (mx + 1.0f, yin, 13.0f, std::max (1.0f, yout - yin));
            }
        }
        g.setColour (off ? juce::Colour (0xff5a5a5a) : C.withAlpha (0.8f));
        g.fillRect (mx + 16.0f, yout, 13.0f, kPlotH - yout);
    }
    hline (g, my (ceilV), mx - 2.0f, mx + 31.0f, C.withAlpha (0.9f));
    label (g, "cut", mx + 15.0f, 8.0f, juce::Justification::centred, grey::t3);
    label (g, cut < 0.0 ? "-" : nothing ? "0" : juce::String (uimath::toFixed (cut, 1)), mx + 15.0f, 23.0f, juce::Justification::centred,
           nothing ? GREEN : RED, true);
    label (g, "dB", mx + 15.0f, 36.0f, juce::Justification::centred, grey::t3);
    label (g, "in", mx + 7.5f, kPlotH + 8.0f, juce::Justification::centred, grey::t3);
    label (g, "out", mx + 22.5f, kPlotH + 8.0f, juce::Justification::centred, grey::t3);

    // ---- the strip "turned down": the dip at the loudest peak and the way back in `release` ms ----
    g.setColour (juce::Colour (0xff080808));
    g.fillRect (0.0f, static_cast<float> (kStripY), PW, static_cast<float> (kStripH));
    g.setColour (grey::line2);
    g.fillRect (0.0f, static_cast<float> (kBase), PW, 1.0f);
    if (L.ok)   // where the loupe is
    {
        const double ts = L.spanMs * kSr;
        const float a = static_cast<float> (L.i0 / ts * kPlotW), b = static_cast<float> (L.i1 / ts * kPlotW);
        g.setColour (C.withAlpha (0.12f));
        g.fillRect (a, static_cast<float> (kStripY), std::max (2.0f, b - a), static_cast<float> (kStripH));
        g.setColour (C);
        g.fillRect (a, static_cast<float> (kStripY + kStripH + 1), std::max (2.0f, b - a), 2.0f);
    }
    if (mode == 0)
    {
        label (g, "shave: cut instantly, no release", PW - 5.0f, kStripY + kStripH - 12.0f, juce::Justification::right, juce::Colour (0xff7a7a7a));
        g.setColour (juce::Colour (0xff3a3a3a));
        g.fillRect (0.0f, static_cast<float> (kBase) - 0.5f, PW, 1.2f);
    }
    else
    {
        const double ppms = L.ppms(), xp = L.peakX();
        const double dip = cut > 0.0 ? std::min (12.0, cut) * kGrd : 0.0;
        juce::Path fill, line;
        fill.startNewSubPath (0.0f, static_cast<float> (kBase));
        for (int col = 0; col < kPlotW; ++col)
        {
            const double x = col + 0.5;
            const double d = x < xp ? 0.0 : dip * std::exp (-3.0 * (x - xp) / std::max (1.0, relV * ppms));
            const float y = static_cast<float> (kBase + d);
            fill.lineTo (static_cast<float> (x), y);
            if (col == 0)
                line.startNewSubPath (static_cast<float> (x), y);
            else
                line.lineTo (static_cast<float> (x), y);
        }
        fill.lineTo (PW, static_cast<float> (kBase));
        fill.closeSubPath();
        if (! off)
        {
            g.setColour (C.withAlpha (0.16f));
            g.fillPath (fill);
        }
        curve (g, glow_, line, C, off, live, keyOf ({ 2.0, relV, std::round (dip * 10.0), L.serial * 1.0, static_cast<double> (mode), pushV }), 0.9f);
        const bool none = off || nothing || cut < 0.0;
        label (g, none ? "nothing turned down" : "turned down", PW - 5.0f, kStripY + 16.0f, juce::Justification::right, juce::Colour (0xff7a7a7a));
        label (g, "back in " + juce::String (static_cast<int> (std::lround (relV))) + " ms", PW - 5.0f, kStripY + 31.0f,
               juce::Justification::right, cv.hot (release) ? grey::t1 : juce::Colour (0xff7a7a7a));
    }
    label (g, "0", 0.0f, kStripY + kStripH + 8.0f, juce::Justification::left, grey::t3);
    label (g, juce::String (static_cast<int> (std::lround (L.spanMs))) + " ms", PW, kStripY + kStripH + 8.0f, juce::Justification::right, grey::t3);
}

} // namespace bd::plugin::ui
