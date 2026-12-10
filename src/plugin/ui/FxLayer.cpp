#include "plugin/ui/FxLayer.h"

#include <algorithm>
#include <cmath>

#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{
namespace
{

    constexpr double kBack = 60.0;           // part5i:62: while it sounds, the last 60 ms behind the playhead
    constexpr double kHitBoostMs = 70.0;     // part5i:64: bite x (1 + 2 strobe) for 70 ms after a hit
    constexpr double kRateSound = 420.0 * 1.6, kRateLite = 140.0 * 1.6;   // part5i:63-64 (v9.1: x1.6, more dust)
    constexpr double kFlashGapMs = 340.0;    // at most 3 dips in any second (S:2043-2044)
    constexpr double kFlashLenMs = 110.0;
    constexpr float kFlashDepth = 0.2f;      // brightness swing <= 20 %
    constexpr float kGravity = 900.0f;       // part5i:56, px / s2
    constexpr float kTail = 0.032f;          // part5i:92: a stroke is its speed x 32 ms long
    constexpr float kMargin = 2.0f;          // px around a particle for its width and the anti-aliasing

    bool sameGeom (const bd::uimath::StageGeom& a, const bd::uimath::StageGeom& b) noexcept
    {
        return a.W == b.W && a.H == b.H && a.PL == b.PL && a.PR == b.PR && a.PT == b.PT && a.PB == b.PB && a.WB == b.WB
               && a.ST == b.ST && a.FT == b.FT && a.FB == b.FB && a.ampMargin == b.ampMargin && a.V == b.V;
    }

    juce::Rectangle<float> rectOf (const FxLayer::Dust& p) noexcept
    {
        float x0 = p.x, y0 = p.y, x1 = p.x, y1 = p.y;
        if (p.kind == FxLayer::Kind::spark)
        {
            const float tx = p.x - p.vx * kTail, ty = p.y - p.vy * kTail;
            x0 = std::min (x0, tx);
            x1 = std::max (x1, tx);
            y0 = std::min (y0, ty);
            y1 = std::max (y1, ty);
        }
        return { x0 - kMargin, y0 - kMargin, x1 - x0 + 2.0f * kMargin, y1 - y0 + 2.0f * kMargin };
    }
}

FxStyle fxStyleOf (bd::dirt::Character c) noexcept
{
    using bd::dirt::Character;
    switch (c)   // part5i:9-11: sparks, strobe, embers, split
    {
        case Character::Ember:      return { 0.6f, 0.0f, 1.0f, 0.0f };
        case Character::Fist:       return { 0.6f, 0.75f, 0.0f, 0.0f };
        case Character::Torn:       return { 1.0f, 0.0f, 0.0f, 0.0f };
        case Character::Snarl:      return { 0.6f, 0.0f, 0.0f, 1.0f };
        case Character::Disrespect: return { 0.8f, 0.0f, 0.0f, 0.0f };
        case Character::Damn:       return { 1.5f, 0.5f, 0.0f, 0.45f };
    }
    return {};
}

FxLayer::FxLayer (UiContext& ctx) : ctx_ (ctx)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    setPaintingIsUnclipped (false);
    ctx_.anim.addOnFrame (this);
}

FxLayer::~FxLayer()
{
    ctx_.anim.want (this, false);
    ctx_.anim.removeOnFrame (this);
}

// ---- inputs ------------------------------------------------------------------------------------------------------

int FxLayer::binCount() const noexcept
{
    if (view_ == nullptr)
        return 0;
    const auto n = std::min ({ view_->biteMs.size(), view_->topMs.size(), view_->botMs.size() });   // the picture is the played sound: the spec length cuts nothing
    return static_cast<int> (n);
}

void FxLayer::rebuildView()
{
    yScale_ = 1.0f;
    if (view_ != nullptr)
    {
        const double pk = std::pow (10.0, static_cast<double> (view_->peakDb) / 20.0);
        const double fit = pk > 0.96 ? 0.96 / pk : 1.0;   // S:811, as WaveLayer
        // the samples as they are (part3:24, WaveLayer)
        yScale_ = static_cast<float> (geom_.ampPx() * fit);
    }
    rebuildBands();
}

int FxLayer::bandOf (double ms) const noexcept
{
    if (nb_ <= 0)
        return -1;
    const double b = std::floor ((geom_.xOf (ms) - geom_.PL) / static_cast<double> (kSparkBandPx));
    return static_cast<int> (std::clamp (b, 0.0, static_cast<double> (nb_ - 1)));
}

void FxLayer::rebuildBands()
{
    nb_ = 0;
    bm_ = hm_ = 0.0;
    const int nms = binCount();
    if (! haveGeom_ || nms <= 0)
        return;
    const double bw = static_cast<double> (kSparkBandPx);
    const int nb = std::max (1, static_cast<int> (std::ceil ((geom_.PR - geom_.PL) / bw)));
    const auto n = static_cast<std::size_t> (nb);
    bH_.assign (n, 0.0f);
    bB_.assign (n, 0.0f);
    bY_.assign (n, static_cast<float> (geom_.zeroY()));
    bY2_.assign (n, static_cast<float> (geom_.zeroY()));
    bU_.assign (n, 0.5f);
    nb_ = nb;

    const auto& v = *view_;
    const bool heat = v.heatMs.size() >= static_cast<std::size_t> (nms);
    const bool upKnown = v.biteUpMs.size() >= static_cast<std::size_t> (nms);
    double sb = 0.0, sh = 0.0;
    for (int b = 0; b < nb; ++b)
    {
        // the ms under this band: at least the one under its middle (zoomed in, a band can be narrower than a ms)
        const double x0 = geom_.PL + b * bw;
        int m0 = static_cast<int> (std::floor (geom_.tOf (x0)));
        int m1 = static_cast<int> (std::ceil (geom_.tOf (x0 + bw)));
        if (m1 <= m0)
            m0 = m1 = static_cast<int> (std::floor (geom_.tOf (x0 + 0.5 * bw)));
        m0 = std::max (0, m0);
        m1 = std::min (nms, std::max (m1, m0 + 1));
        if (m0 >= m1)
            continue;
        double hs = 0.0, us = 0.0;
        float top = 0.0f, bot = 0.0f;
        for (int m = m0; m < m1; ++m)
        {
            const auto i = static_cast<std::size_t> (m);
            hs += heat ? static_cast<double> (v.heatMs[i]) : static_cast<double> (v.biteMs[i]);
            us += upKnown ? static_cast<double> (v.biteUpMs[i]) : 0.5;
            top = std::max (top, v.topMs[i]);
            bot = std::min (bot, v.botMs[i]);
        }
        const double cnt = static_cast<double> (m1 - m0);
        const double h = std::clamp (hs / cnt, 0.0, 1.0);
        const auto i = static_cast<std::size_t> (b);
        bH_[i] = static_cast<float> (h);
        bB_[i] = static_cast<float> (0.2 * h + 0.55 * h * h);   // part5i:48
        bY_[i] = yOfSample (top);
        bY2_[i] = yOfSample (bot);
        // which edge: the share of the bite on top, weighed by how far the wave goes each way in the band (part5i:43 counts
        // the bite of positive samples only on top: a band that is all above zero has its bite there)
        const double u = us / cnt, wt = u * static_cast<double> (top), wb = (1.0 - u) * static_cast<double> (-bot);
        bU_[i] = wt + wb > 0.0 ? static_cast<float> (wt / (wt + wb)) : 0.5f;
        sb += static_cast<double> (bB_[i]);
        sh += h;
    }
    bm_ = sb / nb;
    hm_ = sh / nb;
}

float FxLayer::yOfSample (float v) const noexcept
{
    return static_cast<float> (geom_.zeroY()) - v * yScale_;
}

void FxLayer::setView (std::shared_ptr<const bd::WaveView> view)
{
    if (view == view_)
        return;
    view_ = std::move (view);
    rebuildView();
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::setLength (double ms)
{
    if (ms == lengthMs_)
        return;
    lengthMs_ = ms;
    rebuildView();
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::remap (const bd::uimath::StageGeom& from, const bd::uimath::StageGeom& to) noexcept
{
    const double ka = from.ampPx() > 0.0 ? to.ampPx() / from.ampPx() : 1.0;
    for (int i = 0; i < count_; ++i)
    {
        auto& p = dust_[static_cast<std::size_t> (i)];
        addDirtyOf (p);
        p.x = static_cast<float> (to.xOf (from.tOf (static_cast<double> (p.x))));
        p.y = static_cast<float> (to.zeroY() + (static_cast<double> (p.y) - from.zeroY()) * ka);
        addDirtyOf (p);
    }
}

void FxLayer::setGeom (const bd::uimath::StageGeom& geom, bool /*easing*/)
{
    if (haveGeom_ && sameGeom (geom, geom_))
        return;
    if (haveGeom_ && count_ > 0)
        remap (geom_, geom);
    geom_ = geom;
    haveGeom_ = true;
    rebuildView();
    flushDirty();
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::setDirt (double amount, bd::dirt::Character character)
{
    const double a = std::clamp (amount, 0.0, 1.0);
    if (dragLite_ && a != amount_ && a > 0.0)
    {
        kickMs_ = ctx_.anim.nowMs();   // part4:231, part5d:26: the dirt dragged by hand kicks the shake
        kickSeen_ = true;
    }
    amount_ = a;
    style_ = fxStyleOf (character);
    if (! (amount_ > 0.0))
    {
        settling_ = false;
        emRate_ = emAcc_ = emEmber_ = 0.0;
        clearDust();
    }
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::onHit (const PlayInfo& info)
{
    play_ = info;
    havePlay_ = true;
    if (info.hits != lastHits_)
    {
        lastHits_ = info.hits;
        if (info.hits != 0)
        {
            hitMs_ = info.hitMs;
            hitSeen_ = true;
            kickMs_ = info.hitMs;   // part8:7: a note kicks the shake
            kickSeen_ = true;
        }
    }
    if (! info.sounding)
        headMs_ = -1.0;
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::setPlayhead (double ms)
{
    headMs_ = ms;
    headAnchorMs_ = ctx_.anim.nowMs();
    updateWants (headAnchorMs_);
}

void FxLayer::setSettle()
{
    if (! (amount_ > 0.0))
        return;
    settleT0_ = ctx_.anim.nowMs();
    settling_ = true;
    updateWants (settleT0_);
}

void FxLayer::setDragLite (bool on)
{
    if (dragLite_ == on)
        return;
    dragLite_ = on;
    updateWants (ctx_.anim.nowMs());
}

void FxLayer::setSeed (std::uint32_t seed)
{
    rng_.seed (seed);
}

// ---- state of the picture ----------------------------------------------------------------------------------------

double FxLayer::settleAmp (double nowMs) const noexcept
{
    if (! settling_)
        return 0.0;
    const double u = (nowMs - settleT0_) / settleDur_;
    return u < 1.0 ? (1.0 - std::max (0.0, u)) * (1.0 - std::max (0.0, u)) * 0.9 : 0.0;   // S:1983
}

double FxLayer::soundEndMs() const noexcept
{
    if (view_ != nullptr && view_->playedEndMs > 0.0)
        return view_->playedEndMs;   // the end of what one press sounds like (C6), not the length of the spec
    if (lengthMs_ > 0.0)
        return lengthMs_;
    return view_ != nullptr ? view_->lenMs : 0.0;
}

double FxLayer::playheadAt (double nowMs) const noexcept
{
    if (headMs_ < 0.0)
        return -1.0;
    double p = headMs_ + std::max (0.0, nowMs - headAnchorMs_);
    if (view_ != nullptr && havePlay_ && play_.held && play_.upMs <= play_.hitMs)
        p = std::min (p, view_->thMs);   // the head waits at the hold point while the key is down (S:1004)
    const double len = soundEndMs();
    if (len > 0.0 && p >= len)
        return -1.0;
    return p;
}

float FxLayer::loudAt (double ms) const noexcept
{
    if (view_ == nullptr || ms < 0.0 || view_->loudMs.empty())
        return 0.0f;
    const auto i = std::min (static_cast<std::size_t> (ms), view_->loudMs.size() - 1);
    return std::clamp (view_->loudMs[i], 0.0f, 1.0f);
}

bool FxLayer::canSpawn() const noexcept
{
    return amount_ > 0.0 && haveGeom_ && view_ != nullptr && nb_ > 0 && ! motionReduced();
}

bool FxLayer::sounding (double nowMs) const noexcept
{
    return amount_ > 0.0 && view_ != nullptr && ! motionReduced() && playheadAt (nowMs) >= 0.0;
}

float FxLayer::shakePx (double nowMs) const noexcept
{
    if (! (amount_ > 0.0) || motionReduced())
        return 0.0f;
    const float a6 = kShakeMaxPx * static_cast<float> (amount_);
    float px = kickSeen_ ? a6 * static_cast<float> (std::exp (-std::max (0.0, nowMs - kickMs_) / kShakeTauMs)) : 0.0f;   // part5i:29
    const double head = playheadAt (nowMs);
    if (head >= 0.0)
    {
        const float l = loudAt (head);
        if (l > 0.01f)
            px = std::max (px, a6 * (0.35f + 0.65f * l));   // part5i:30: all the time the sound lasts
    }
    return px >= kShakeFloorPx ? px : 0.0f;
}

juce::Point<float> FxLayer::shakeOffset (double nowMs)
{
    const float px = shakePx (nowMs);
    if (! (px > 0.0f))
        return {};
    const float s = std::max (1.0f, lastScale_);
    const float dx = (rnd() - 0.5f) * 2.0f * px, dy = (rnd() - 0.5f) * 2.0f * px;
    return { std::round (dx * s) / s, std::round (dy * s) / s };   // whole physical px, like the page (S:2048)
}

float FxLayer::flashFactor (double nowMs) const noexcept
{
    const double d = nowMs - lastFlashMs_;
    if (d < 0.0 || d >= kFlashLenMs)
        return 1.0f;
    return 1.0f - kFlashDepth * static_cast<float> (1.0 - d / kFlashLenMs);
}

bool FxLayer::wantsNow (double nowMs) const noexcept
{
    if (count_ > 0 || shakePx (nowMs) > 0.0f || sounding (nowMs))
        return true;
    if (! canSpawn())
        return false;
    return dragLite_ || settleAmp (nowMs) > 0.0;
}

void FxLayer::updateWants (double nowMs)
{
    const bool on = wantsNow (nowMs);
    if (on == wanted_)
        return;
    wanted_ = on;
    if (! on)
    {
        haveLast_ = false;
        emRate_ = 0.0;
    }
    ctx_.anim.want (this, on);
}

// ---- dirty rectangle ---------------------------------------------------------------------------------------------

void FxLayer::addDirtyOf (const Dust& p) noexcept
{
    const auto r = rectOf (p);
    dirty_ = haveDirty_ ? dirty_.getUnion (r) : r;
    haveDirty_ = true;
}

void FxLayer::flushDirty()
{
    if (! haveDirty_)
        return;
    haveDirty_ = false;
    repaint (dirty_.getSmallestIntegerContainer());   // the union of what moved, never the whole stage
}

juce::Rectangle<int> FxLayer::dustBoundsForTest() const
{
    juce::Rectangle<float> u;
    for (int i = 0; i < count_; ++i)
    {
        const auto r = rectOf (dust_[static_cast<std::size_t> (i)]);
        u = i == 0 ? r : u.getUnion (r);
    }
    return u.getSmallestIntegerContainer();
}

void FxLayer::clearDust()
{
    for (int i = 0; i < count_; ++i)
        addDirtyOf (dust_[static_cast<std::size_t> (i)]);
    count_ = 0;
    flushDirty();
}

// ---- frame -------------------------------------------------------------------------------------------------------

void FxLayer::onFrame (double nowMs)
{
    if (motionReduced())
        clearDust();

    const bool wasShaking = shakeLive_;
    const float px = shakePx (nowMs);
    const auto off = px > 0.0f ? shakeOffset (nowMs) : juce::Point<float>();
    shX_ = off.x;
    shY_ = off.y;
    shakeLive_ = px > 0.0f;
    if ((shakeLive_ || wasShaking) && onShake)
        onShake (shX_, shY_);

    step (nowMs);
    flushDirty();
    updateWants (nowMs);
}

void FxLayer::push (const Dust& d)
{
    if (count_ >= kMaxDust)
        return;
    dust_[static_cast<std::size_t> (count_++)] = d;
    ++spawned_;
    addDirtyOf (d);
}

int FxLayer::pickBand (int at, int back)
{
    for (int k = 0; k < 6; ++k)   // part5i:68: six tries, then none
    {
        const int b = at >= 0 ? at - static_cast<int> (rnd() * static_cast<float> (back + 1)) : static_cast<int> (rnd() * static_cast<float> (nb_));
        const float r = rnd();
        if (b < 0 || b >= nb_)
            continue;
        const float bite = bB_[static_cast<std::size_t> (b)];
        if (bite > 0.0f && r < bite + 0.04f)   // where the dirt does not bite, nothing is born
            return b;
    }
    return -1;
}

int FxLayer::pickEmberBand (int at)
{
    if (at >= 0)
        return bH_[static_cast<std::size_t> (at)] > 0.0f ? at : -1;
    for (int k = 0; k < 6; ++k)   // part5i:78
    {
        const int b = static_cast<int> (rnd() * static_cast<float> (nb_));
        const float r = rnd();
        if (b >= 0 && b < nb_ && r < bH_[static_cast<std::size_t> (b)])
            return b;
    }
    return -1;
}

void FxLayer::step (double nowMs)
{
    const double dt = haveLast_ ? std::clamp ((nowMs - lastFrameMs_) / 1000.0, 0.0, 0.05) : 0.0;
    lastFrameMs_ = nowMs;
    haveLast_ = true;
    const float fdt = static_cast<float> (dt);

    // move and age (swap-remove: no allocation, order does not matter), part5i:55-56
    for (int i = 0; i < count_;)
    {
        auto& p = dust_[static_cast<std::size_t> (i)];
        addDirtyOf (p);
        p.age += fdt;
        if (p.age >= p.life)
        {
            p = dust_[static_cast<std::size_t> (count_ - 1)];
            --count_;
            continue;
        }
        p.x += p.vx * fdt;
        p.y += p.vy * fdt;
        if (p.kind == Kind::spark)
        {
            p.vy += kGravity * fdt;
            p.vx *= 1.0f - 1.5f * fdt;
        }
        else
        {
            p.vx += (rnd() - 0.5f) * 60.0f * fdt;
        }
        addDirtyOf (p);
        ++i;
    }

    // a brightness dip: at most 3 in any second, at most 20 % deep (S:2043-2044)
    if (count_ > 0 && nowMs - lastFlashMs_ >= kFlashGapMs && rnd() < static_cast<float> (1.0 - std::exp (-dt * 4.0)))
    {
        lastFlashMs_ = nowMs;
    }

    // emission (part5i:57-81)
    if (! canSpawn())
    {
        emRate_ = emEmber_ = 0.0;
        return;
    }
    const double head = playheadAt (nowMs);
    const bool playing = head >= 0.0;
    const double amp = playing ? 1.0 : (dragLite_ ? 0.8 : settleAmp (nowMs));
    if (! (amp > 0.0))
    {
        emRate_ = 0.0;
        return;
    }
    const int at = playing ? bandOf (head) : -1;
    const int back = std::max (1, static_cast<int> (std::lround (kBack * geom_.pxPerMs() / static_cast<double> (kSparkBandPx))));
    double bite = bm_, lim = kRateLite * amp;
    if (at >= 0)
    {
        bite = 0.0;
        for (int b = std::max (0, at - back); b <= at; ++b)
            bite = std::max (bite, static_cast<double> (bB_[static_cast<std::size_t> (b)]));
        lim = kRateSound;
        if (hitSeen_ && nowMs >= hitMs_ && nowMs - hitMs_ < kHitBoostMs)
            bite = std::min (1.0, bite * (1.0 + 2.0 * static_cast<double> (style_.strobe)));
    }
    const double ak = 0.25 + 0.75 * amount_;
    const double want = lim * std::min (1.5, static_cast<double> (style_.sparks)) * ak * bite;
    emRate_ += (want - emRate_) * (1.0 - std::exp (-dt / 0.06));   // the rate follows the sound softly: the light never jumps
    emAcc_ += dt * emRate_;

    const float sx = shX_, sy = shY_;   // the sparks leave the shaken edge (part5i:67)
    const float bw = kSparkBandPx, pl = static_cast<float> (geom_.PL);
    const auto msAt = [this] (float x) { return static_cast<std::int32_t> (std::floor (geom_.tOf (static_cast<double> (x)))); };
    while (emAcc_ >= 1.0)
    {
        emAcc_ -= 1.0;
        if (count_ >= kMaxDust)
            continue;
        const int b = pickBand (at, back);
        if (b < 0)
            continue;
        const auto i = static_cast<std::size_t> (b);
        const bool up = rnd() < bU_[i];
        const float bx = pl + (static_cast<float> (b) + rnd()) * bw;
        const float y = (up ? bY_[i] : bY2_[i]) + sy, dir = up ? -1.0f : 1.0f;
        Dust d;
        d.x = bx + sx;
        d.ms = msAt (bx);
        d.up = up ? 1 : 0;
        if (rnd() < 0.5f)
        {
            // fine dust that drifts off the edge (v9.1, the owner: no glints, no crosses)
            d.kind = Kind::dust;
            d.y = y + dir * rnd() * 4.0f;
            d.vx = (rnd() - 0.5f) * 50.0f;
            d.vy = dir * (8.0f + rnd() * 46.0f);
            d.life = 0.35f + rnd() * 0.7f;
            d.size = rnd() < 0.3f ? 1 : 0;
            push (d);
            continue;
        }
        d.kind = Kind::spark;
        d.y = y;
        d.vx = (rnd() - 0.5f) * 320.0f;
        d.vy = up ? -(60.0f + rnd() * 260.0f) : rnd() * 160.0f - 60.0f;
        d.life = 0.15f + rnd() * 0.35f;
        push (d);
        if (style_.split > 0.5f)   // SNARL: the line is double, so are its sparks
        {
            d.vx = -d.vx;
            d.life = 0.15f + rnd() * 0.35f;
            push (d);
        }
    }

    if (style_.embers > 0.0f)   // EMBER: slow embers going up (part5i:77-81)
    {
        emEmber_ += dt * static_cast<double> (style_.embers)
                    * (at >= 0 ? 34.0 * static_cast<double> (bH_[static_cast<std::size_t> (at)]) : 26.0 * amp * hm_);
        while (emEmber_ >= 1.0)
        {
            emEmber_ -= 1.0;
            const int b = pickEmberBand (at);
            if (b < 0 || count_ >= kMaxDust)
                continue;
            const float bx = pl + (static_cast<float> (b) + rnd()) * bw;
            Dust d;
            d.kind = Kind::ember;
            d.x = bx + sx;
            d.y = bY_[static_cast<std::size_t> (b)] + rnd() * 10.0f + sy;
            d.vx = (rnd() - 0.5f) * 14.0f;
            d.vy = -(12.0f + rnd() * 26.0f);
            d.life = 0.8f + rnd() * 1.0f;
            d.ms = msAt (bx);
            d.up = 1;
            push (d);
        }
    }
}

// ---- paint -------------------------------------------------------------------------------------------------------

void FxLayer::paint (juce::Graphics& g)
{
    paintAt (g, static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor()));
}

void FxLayer::paintAt (juce::Graphics& g, float scale)
{
    lastScale_ = scale;
    if (count_ == 0 || scale <= 0.0f)
        return;
    const auto clip = g.getClipBounds().toFloat();
    const auto cd = colourOf (Hue::dirt), cdw = mixWhite (cd, 0.3f), white = juce::Colours::white;
    const float flash = flashFactor (ctx_.anim.nowMs());
    for (int i = 0; i < count_; ++i)
    {
        const auto& p = dust_[static_cast<std::size_t> (i)];
        if (! clip.intersects (rectOf (p)))
            continue;
        const float u = p.age / p.life;
        if (p.kind == Kind::ember)
        {
            g.setColour (cd.withAlpha ((1.0f - u) * 0.9f * flash));
            g.fillRect (p.x, p.y, 1.6f, 1.6f);
        }
        else if (p.kind == Kind::dust)
        {
            const float s = p.size != 0 ? 2.0f : 1.2f;   // a 1-2 px dot, hot white at birth (part5i:88)
            g.setColour ((u < 0.2f ? white : cdw).withAlpha (std::min (1.0f, u * 8.0f) * (1.0f - u) * 0.95f * flash));
            g.fillRect (p.x - 0.5f * s, p.y - 0.5f * s, s, s);
        }
        else
        {
            // a stroke along its flight: white at birth, then light dirt, then dirt (part5i:92)
            const auto c = u < 0.25f ? white : (u < 0.6f ? cdw : cd);
            g.setColour (c.withAlpha ((1.0f - u) * (1.0f - 0.5f * u) * flash));
            g.drawLine (p.x, p.y, p.x - p.vx * kTail, p.y - p.vy * kTail, u < 0.25f ? 1.5f : 1.2f);
        }
    }
}

} // namespace bd::plugin::ui
