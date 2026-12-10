#include "plugin/ui/StageView.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/dsp/curves.h"
#include "core/release_curve.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{
namespace
{
    constexpr double kEnd = 1e-6;   // S:443: a dot at the end still counts as visible

    // The playhead that waits at the hold point (S:767): play colour, blur 14, w 1.5.
    constexpr GlowRecipe kHeldRecipe { { { { 14.0f, 1.5f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 1 };

    // The greys of the mockup (part3:31-135).
    const juce::Colour kSep { 0xff1d1d1d }, kTrigEnd { 0xff262626 }, k7d { 0xff7d7d7d }, k444 { 0xff444444 }, k555 { 0xff555555 },
        k3a { 0xff3a3a3a }, kE6 { 0xffe6e6e6 };
    constexpr float kFontPx = 9.0f;
    constexpr double kNumY = 16.0;     // part3:251 (one-line head): the row of numbers
    constexpr double kNumRight = 420;  // part3:251: it starts at W - 420

    // part3:166-167
    juce::String fms (double t)
    {
        if (t < 10 && std::abs (t - std::round (t)) > 1e-9)
            return juce::String (t, 1) + " ms";
        return juce::String (static_cast<long long> (std::llround (t))) + " ms";
    }
    juce::String pct (double g) { return juce::String (static_cast<long long> (std::llround (g * 100.0))) + "%"; }

    float textW (const juce::Font& f, const juce::String& s) { return juce::GlyphArrangement::getStringWidth (f, s); }

    // The canvas fillText with textBaseline middle: left or centred at x, its middle at y.
    void text (juce::Graphics& g, const juce::String& s, double x, double y, juce::Colour c, bool centred = false)
    {
        g.setColour (c);
        const float fx = static_cast<float> (x), fy = static_cast<float> (y);
        if (centred)
            g.drawText (s, juce::Rectangle<float> (fx - 80.0f, fy - 6.0f, 160.0f, 12.0f), juce::Justification::centred, false);
        else
            g.drawText (s, juce::Rectangle<float> (fx, fy - 6.0f, 400.0f, 12.0f), juce::Justification::centredLeft, false);
    }

    const juce::Colour kHead { 0xffe6e6e6 };       // S:769
    const juce::Colour kEndOff { 0xff333333 };     // S:733
    const juce::Colour kEndOn { 0xffb0b0b0 };

    constexpr std::uint64_t kHeldKeyBase = 0x8000000000000000ull;

    // The pitch curve at t (ms): the dots interpolated in the log like the engine (curveY: dsp/curves.h). The core walks of the
    // log curve (evalRaw in sound.cpp, sound_spec.cpp) are file-local there and bd::envLevel is linear only, so it stays here.
    double pitchAt (const std::vector<bd::Dot>& pts, double t)
    {
        const auto n = pts.size();
        if (n == 0)
            return 0.0;
        if (t <= pts[0].t)
            return pts[0].v;
        if (t >= pts[n - 1].t)
            return pts[n - 1].v;
        std::size_t s = 0;
        while (s < n - 2 && t >= pts[s + 1].t)
            ++s;
        const auto& a = pts[s];
        const auto& b = pts[s + 1];
        const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1.0, y = bd::dsp::curveY (x, a.c);
        const double la = std::log (std::max (a.v, 1e-9)), lb = std::log (std::max (b.v, 1e-9));
        return std::exp (la + (lb - la) * y);
    }

    juce::Rectangle<int> floorRect (double x, double y, double w, double h)
    {
        return { static_cast<int> (std::floor (x)), static_cast<int> (std::floor (y)), static_cast<int> (std::ceil (w)), static_cast<int> (std::ceil (h)) };
    }

}

StageView::StageView (UiContext& ctx) : ctx_ (ctx)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    ctx_.anim.addOnFrame (this);
}

StageView::~StageView()
{
    ctx_.anim.removeOnFrame (this);
    ctx_.anim.want (&easeTag_, false);
    ctx_.anim.want (&playTag_, false);
}

// ---- setters -----------------------------------------------------------------------------------------------------

void StageView::setCurves (const SoundSpec& spec)
{
    if (spec.pitch == pitch_ && spec.amp == amp_ && spec.ampHold == ampHold_ && spec.release.ms == relMs_ && spec.release.c == relC_
        && spec.release.pts == relPts_)
        return;
    pitch_ = spec.pitch;
    amp_ = spec.amp;
    ampHold_ = spec.ampHold;
    relMs_ = std::max (0.5, spec.release.ms);   // C2: 0.5..4000 (the engine keeps it >= 0.5)
    relC_ = spec.release.c;
    relPts_ = spec.release.pts;
    bd::relNormalize (relPts_);   // drawn = heard: the voice reads the same normalised points

    // The dots that play (C2): the origin {0, 0, ca}, the attack, the extra dots strictly inside (ta + 1, ts - 1) in time
    // order, the hold dot (ampHold, -1 = the last).
    envDots_.clear();
    holdIndex_ = -1;
    const int n = static_cast<int> (amp_.size());
    if (n >= 2)
    {
        const int hold = (ampHold_ >= 1 && ampHold_ < n) ? ampHold_ : n - 1;
        holdIndex_ = hold;
        const auto& at = amp_[1];
        const auto& st = amp_[static_cast<std::size_t> (hold)];
        envDots_.push_back ({ 0, 0.0, 0.0, amp_[0].c });
        envDots_.push_back ({ 1, at.t, at.v, at.c });
        double last = at.t;
        for (int i = 2; i < hold; ++i)
        {
            const auto& d = amp_[static_cast<std::size_t> (i)];
            if (d.t > at.t + 1.0 && d.t < st.t - 1.0 && d.t > last)
            {
                envDots_.push_back ({ i, d.t, d.v, d.c });
                last = d.t;
            }
        }
        if (hold > 1)
            envDots_.push_back ({ hold, st.t, st.v, st.c });
    }
    pathsDirty_ = true;
    repaint();
    retarget();
}

void StageView::setTrigger (bool on)
{
    if (on == trigger_)
        return;
    trigger_ = on;
    pathsDirty_ = true;
    repaint();
    retarget();
}

void StageView::setLength (double ms)
{
    ms = std::max (ms, 1.0);
    haveLength_ = true;
    if (ms != length_)
    {
        length_ = ms;
        pathsDirty_ = true;
        repaint();
    }
    retarget();
    updatePlay (playNowAt (ctx_.anim.nowMs()));
}

double StageView::picEndMs() const noexcept
{
    if (envDots_.size() < 2)
        return 0.0;
    return envDots_.back().t + relMs_;   // the release starts at hold: no held stretch (owner, step 5)
}

double StageView::soundEndMs() const noexcept
{
    if (envDots_.size() < 2)
        return 0.0;
    const double ts = envDots_.back().t, gs = std::clamp (envDots_.back().g, 0.0, 1.0);
    return gs > 1e-4 ? ts + relMs_ : ts;   // part2:39: a hold level of 0 ends at the hold point
}

double StageView::envLevelAt (double t) const noexcept
{
    if (envDots_.size() < 2 || ! (t > 0.0))
        return 0.0;
    const double ts = envDots_.back().t, gs = std::clamp (envDots_.back().g, 0.0, 1.0), r = relMs_;
    const double end = soundEndMs();
    if (t >= end)
        return 0.0;
    if (t < ts)
    {
        // part2:31-35 envLevel: the dots up to hold
        for (std::size_t i = 0; i + 1 < envDots_.size(); ++i)
        {
            const auto& a = envDots_[i];
            const auto& b = envDots_[i + 1];
            if (t < b.t)
            {
                const double d = b.t - a.t, x = d > 0.0 ? (t - a.t) / d : 1.0;
                return a.g + (b.g - a.g) * bd::dsp::curveY (x, a.c);
            }
        }
        return envDots_.back().g;
    }
    // the release from hold: from the hold level to exactly 0 through relK (its points too), its last 0.5 ms a half cosine
    const double fn = std::min (r, 0.5), rem = end - t, u = (t - ts) / r;
    const bool pure = r <= 0.5 + 1e-9;
    const double k = rem >= fn ? 1.0 : 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * rem / fn);
    return gs * (pure ? 1.0 : bd::relK (u, relC_, relPts_)) * k;
}

double StageView::targetView() const noexcept
{
    const double e = picEndMs();
    return (e > 0.0 ? e : length_) / bd::uimath::StageGeom::kFit;   // part3:11 (V.tax full); S:608 without an envelope
}

void StageView::retarget()
{
    if (live_)
    {
        retargetAfterLive_ = true;   // part3:330-332: the axis holds still under a dragging hand
        return;
    }
    if (! haveLength_ && envDots_.size() < 2)
        return;   // nothing to fit yet
    // The first envelope fits the view at once, like the first length (no ease when the stage opens).
    const bool first = envDots_.size() >= 2 && ! envFitted_;
    envFitted_ = envFitted_ || envDots_.size() >= 2;
    setTargetView (targetView(), first);
}

void StageView::setTargetView (double target, bool now)
{
    if (! now && easing_ && haveView_ && std::abs (target - easeV1_) < 1e-6)
        return;   // already on its way there
    if (now || ! haveView_ || motionReduced() || std::abs (target - geom_.V) < 1e-6)
    {
        const bool wasEasing = easing_;
        const bool viewChanged = ! haveView_ || std::abs (target - geom_.V) >= 1e-6;
        haveView_ = true;
        easing_ = false;
        if (viewChanged || wasEasing)
            applyView (target, false);
        updateWants();
        if (viewChanged || wasEasing)
            notifyView (false);
        updatePlay (playNowAt (ctx_.anim.nowMs()));
        return;
    }

    // S:610-613: from the view as it is now to the new target, cubic-out in 220 ms.
    easeV0_ = geom_.V;
    easeV1_ = target;
    easeStart_ = ctx_.anim.nowMs();
    easing_ = true;
    updateWants();
    repaint();
    updatePlay (playNowAt (ctx_.anim.nowMs()));
}

void StageView::setThMs (double ms)
{
    if (ms == thMs_)
        return;
    thMs_ = ms;
    updatePlay (playNowAt (ctx_.anim.nowMs()));
}

void StageView::setPlay (const PlayInfo& info, double nowMs)
{
    play_ = info;
    playAnchorPlay_ = nowMs;
    playAnchorAnim_ = ctx_.anim.nowMs();
    updatePlay (nowMs);
}

void StageView::setLive (bool on)
{
    if (live_ == on)
        return;
    live_ = on;
    repaint();
    if (! on && retargetAfterLive_)
    {
        retargetAfterLive_ = false;
        retarget();
    }
}

void StageView::growView (double v)
{
    if (! (v > geom_.V + 1e-9))
        return;
    haveView_ = true;
    easing_ = false;
    applyView (v, false);
    updateWants();
    notifyView (false);
    retargetAfterLive_ = retargetAfterLive_ || live_;   // the drag end fits the axis to the sound again
}

void StageView::setEnvLimit (int which, int side)
{
    const int num = which >= 0 && which <= 4 && side != 0 ? which : -1;   // 5 = the edge of the picture: no number to mark
    const int sd = num >= 0 ? (side < 0 ? -1 : 1) : 0;
    if (num == limitNum_ && sd == limitSide_)
        return;
    limitNum_ = num;
    limitSide_ = sd;
    repaint();   // the numbers are part of the cached picture (its key has the mark)
}

juce::Rectangle<int> StageView::hintRect() const
{
    const int x = static_cast<int> (std::floor (geom_.PL)), r = static_cast<int> (std::floor (geom_.W - kNumRight)) - 8;
    return { x, static_cast<int> (kNumY) - 8, std::max (0, r - x), 16 };
}

void StageView::setHintMessage (const juce::String& msg)
{
    if (msg == hintMsg_)
        return;
    hintMsg_ = msg;
    repaint (hintRect());   // the hint is not in the cached picture: nothing else is rebuilt
}

void StageView::setDotStates (const DotStates& s)
{
    if (s == states_)
        return;
    ensurePaths();
    const auto old = states_;
    states_ = s;

    auto ghostRect = [this] (const DotStates::Ghost& gh)
    {
        const auto x = geom_.xOf (gh.t), y = gh.amp ? envY (gh.v) : geom_.yOfF (gh.v);
        return dotRect (x, y);
    };
    auto repaintHandle = [this] (Kind k, int index)
    {
        for (const auto& h : handles_)
            if (h.kind == k && h.index == index)
                repaint (handleRect (h));
    };
    for (std::size_t i = 0; i < 8; ++i)
    {
        if (old.amp[i] != s.amp[i])
            for (const auto& h : handles_)
                if ((h.kind == Kind::attack || h.kind == Kind::mid || h.kind == Kind::hold) && h.index == static_cast<int> (i))
                    repaint (handleRect (h));
        if (old.pitch[i] != s.pitch[i])
            repaintHandle (Kind::pitch, static_cast<int> (i));
    }
    if (old.env != s.env)
    {
        repaintHandle (old.env.kind, old.env.index);
        repaintHandle (s.env.kind, s.env.index);
    }
    if (old.endHot != s.endHot || old.num != s.num || old.band != s.band)
        repaint();   // part of the cached picture (the end line, the numbers, the bands)
    if (old.ghost != s.ghost)
    {
        if (old.ghost.on)
            repaint (ghostRect (old.ghost));
        if (s.ghost.on)
            repaint (ghostRect (s.ghost));
    }
}

const std::vector<StageView::Handle>& StageView::handles() const
{
    ensurePaths();
    return handles_;
}

StageView::Handle StageView::handleAt (juce::Point<float> p, float radius) const
{
    ensurePaths();
    Handle best;
    double bestD = 1e18;
    for (const auto& h : handles_)
    {
        const double d = static_cast<double> (h.pos.getDistanceFrom (p));
        if (d > static_cast<double> (radius))
            continue;
        const bool tie = std::abs (d - bestD) <= 1e-6;
        if (d < bestD - 1e-6 || (tie && best.kind == Kind::pitch && h.kind != Kind::pitch))
        {
            best = h;
            bestD = d;
        }
    }
    return best;
}

std::array<juce::Rectangle<float>, 5> StageView::numRects() const
{
    ensurePaths();
    return numRects_;
}

std::array<juce::Rectangle<float>, 4> StageView::bandRects() const
{
    ensurePaths();
    return bandRects_;
}

juce::Rectangle<int> StageView::handleRect (const Handle& h) const
{
    // the chevrons and the glow of HandleArt (hover and drag are bigger) and the letter 17 px above
    const float r = std::max (HandleArt::reach (h.r0 + 1.6f), 14.0f);
    return juce::Rectangle<float> (h.pos.x - r, h.pos.y - std::max (r, 24.0f), 2.0f * r, r + std::max (r, 24.0f)).getSmallestIntegerContainer().expanded (1);
}

// ---- view --------------------------------------------------------------------------------------------------------

void StageView::resized()
{
    geom_.setBounds (getWidth(), getHeight());   // C9: the stage of mockup v10
    pathsDirty_ = true;
    if (head_)
        headX_ = static_cast<int> (std::floor (geom_.xOf (*head_) + 0.5));
    repaint();
    notifyView (false);
}

void StageView::applyView (double v, bool)
{
    geom_.setViewMs (v);
    pathsDirty_ = true;
    if (head_)
        headX_ = static_cast<int> (std::floor (geom_.xOf (*head_) + 0.5));
    repaint();
}

void StageView::notifyView (bool easing)
{
    if (onViewChanged)
        onViewChanged (geom_, easing);
}

void StageView::stepEase (double nowMs)
{
    if (nowMs < easeStart_)
        easeStart_ = nowMs;   // the clock went back (a manual clock of a test or the tool): start from here
    const double u = std::min (1.0, (nowMs - easeStart_) / kEaseMs);
    if (u < 1.0)
    {
        const double e = 1.0 - std::pow (1.0 - u, 3.0);   // S:612 cubic-out
        applyView (easeV0_ + (easeV1_ - easeV0_) * e, true);
        notifyView (true);
        return;
    }
    easing_ = false;
    applyView (easeV1_, false);
    updateWants();
    notifyView (false);
}

void StageView::updateWants()
{
    ctx_.anim.want (&easeTag_, easing_);
    ctx_.anim.want (&playTag_, playWanted_);
}

void StageView::onFrame (double nowMs)
{
    if (easing_)
        stepEase (nowMs);
    if (playWanted_)
        updatePlay (playNowAt (nowMs));
}

// ---- playhead ----------------------------------------------------------------------------------------------------

std::optional<double> StageView::headPosition (const PlayInfo& p, double nowMs, double thMs, double lengthMs) noexcept
{
    if (! p.sounding)
        return std::nullopt;
    const double e = std::max (0.0, nowMs - p.hitMs);   // S:1000: before the start the head sits at 0
    const bool released = p.upMs > p.hitMs;
    double pos = e;
    if (p.held && ! released)
        pos = std::min (e, thMs);                       // S:1004: it waits at the hold point
    else if (released && p.upMs - p.hitMs >= thMs)
        pos = thMs + std::max (0.0, nowMs - p.upMs);    // S:1003: after the key went up it goes on from the hold point
    if (pos >= lengthMs)
        return std::nullopt;                            // S:1004: past the end it is silent
    return pos;
}

juce::Rectangle<int> StageView::headRect (int x, bool held) const
{
    const int top = static_cast<int> (std::floor (geom_.PT)), h = static_cast<int> (std::ceil (geom_.PB - geom_.PT));
    if (held)
        return { x - 24, top - 24, 49, h + 48 };   // the glow reaches about 3 sigma (7) = 21 px around the line
    return { x - 1, top - 1, 3, h + 2 };           // a 1 px line at x + 0.5
}

juce::Rectangle<int> StageView::dotRect (double x, double y) const
{
    return floorRect (x - 16.0, y - 16.0, 32.0, 32.0);
}

void StageView::updatePlay (double playNow)
{
    playRepaints_.clear();
    const bool had = head_.has_value();
    const int oldX = headX_;
    const bool oldHeld = headHeld_;

    head_ = headPosition (play_, playNow, thMs_, length_);
    bool held = false;
    int x = 0;
    if (head_)
    {
        held = play_.held && play_.upMs <= play_.hitMs && *head_ >= thMs_ - 1e-9;
        x = static_cast<int> (std::floor (geom_.xOf (*head_) + 0.5));   // S:766 round
    }

    const bool changed = had != head_.has_value() || (head_ && (x != oldX || held != oldHeld));
    if (changed)
    {
        if (had)
            playRepaints_.push_back (headRect (oldX, oldHeld));
        if (head_)
            playRepaints_.push_back (headRect (x, held));
        for (const auto& r : playRepaints_)
            repaint (r);   // two thin rects, never the whole stage
    }
    headX_ = x;
    headHeld_ = held;

    // Frames only while the head moves; a head that waits at the hold point or is silent costs none.
    playWanted_ = head_.has_value() && ! held;
    updateWants();
}

// ---- paint -------------------------------------------------------------------------------------------------------

void StageView::ensurePaths() const
{
    if (pathsDirty_)
        const_cast<StageView*> (this)->rebuildPaths();
}

// The shapes and the places of everything the stage draws, for this view (one point per px, part3:57-61, 95-98).
void StageView::rebuildPaths()
{
    pathsDirty_ = false;
    ++gen_;
    pitchPath_.clear();
    ampPath_.clear();
    ampMirror_.clear();
    handles_.clear();
    numRects_ = {};
    bandRects_ = {};
    if (geom_.PR - geom_.PL < 1.0 || ! (geom_.V > 0.0))
        return;

    const bool env = envDots_.size() >= 2;
    const double picEnd = env ? picEndMs() : length_;

    // the pitch (part3:57-61): every 2 px up to the end of the sound (endMs = the length of the buffer: with a hold level of 0 it is
    // the hold point, not the end of the release that is drawn after it)
    if (! pitch_.empty())
    {
        const double x1 = geom_.xOf (std::min (geom_.V, env ? soundEndMs() : picEnd));
        bool first = true;
        for (double x = geom_.PL; x <= x1 + 1e-9; x += 2.0)
        {
            const auto y = static_cast<float> (geom_.yOfF (pitchAt (pitch_, geom_.tOf (x))));
            if (first)
                pitchPath_.startNewSubPath (static_cast<float> (x), y);
            else
                pitchPath_.lineTo (static_cast<float> (x), y);
            first = false;
        }
    }

    if (env)
    {
        // the envelope as heard and its mirror (part3:95-98)
        const double x1 = geom_.xOf (std::min (geom_.V, picEnd)), z = geom_.zeroY();
        for (double x = geom_.PL;; x += 1.0)
        {
            const double xx = std::min (x, x1), y = envY (envLevelAt (geom_.tOf (xx)));
            const auto fx = static_cast<float> (xx);
            if (x == geom_.PL)
            {
                ampPath_.startNewSubPath (fx, static_cast<float> (y));
                ampMirror_.startNewSubPath (fx, static_cast<float> (2.0 * z - y));
            }
            else
            {
                ampPath_.lineTo (fx, static_cast<float> (y));
                ampMirror_.lineTo (fx, static_cast<float> (2.0 * z - y));
            }
            if (x >= x1)
                break;
        }

        // the handles (part3:188-196): attack, extra dots, hold (the corner where the release starts), the release points, release
        const double ts0 = envDots_.back().t, gs = envDots_.back().g;
        const double zeroY = geom_.zeroY();
        for (std::size_t i = 1; i < envDots_.size(); ++i)
        {
            const auto& d = envDots_[i];
            Handle h;
            h.kind = d.index == holdIndex_ ? Kind::hold : d.index == 1 ? Kind::attack : Kind::mid;
            h.index = d.index;
            h.pos = { static_cast<float> (geom_.xOf (d.t)), static_cast<float> (envY (d.g)) };
            h.axis = HandleArt::Axis::xy;
            h.shape = HandleArt::Shape::ring;
            h.r0 = h.kind == Kind::mid ? 3.0f : 5.5f;   // the three that always stay are large; an extra dot is small (hot: 3)
            handles_.push_back (h);
        }
        for (std::size_t i = 0; i < relPts_.size(); ++i)
        {
            Handle h;
            h.kind = Kind::relPoint;
            h.index = static_cast<int> (i);
            h.pos = { static_cast<float> (geom_.xOf (ts0 + relPts_[i].u * relMs_)), static_cast<float> (envY (gs * relPts_[i].k)) };
            h.axis = HandleArt::Axis::xy;
            h.shape = HandleArt::Shape::ring;
            h.r0 = 3.0f;
            handles_.push_back (h);
        }
        {
            // release right under hold (hold near 0): it is drawn 18 px to the right so that both can be grabbed; the line stays exact
            const double hx = geom_.xOf (ts0), hy = envY (gs), rx = geom_.xOf (ts0 + relMs_);
            const double px = std::abs (hy - zeroY) < 16.0 ? std::max (rx, hx + 18.0) : rx;
            relBelow_ = std::abs (px - hx) < 50.0 && std::abs (zeroY - hy) < 16.0;
            Handle h;
            h.kind = Kind::release;
            h.index = holdIndex_;
            h.pos = { static_cast<float> (px), static_cast<float> (zeroY) };
            h.axis = HandleArt::Axis::x;
            h.shape = HandleArt::Shape::diamond;
            h.r0 = 5.5f;
            handles_.push_back (h);
        }
        const double ppm = geom_.pxPerMs();
        auto bend = [&] (int index, double t0, double g0, double t1, double g1, double c)
        {
            if ((t1 - t0) * ppm < 28.0 || std::abs (g1 - g0) < 0.03)
                return;   // a flat or a very short segment has nothing to bend (part3:185)
            Handle h;
            h.kind = Kind::bend;
            h.index = index;
            h.pos = { static_cast<float> (geom_.xOf ((t0 + t1) / 2.0)), static_cast<float> (envY (g0 + (g1 - g0) * bd::dsp::curveY (0.5, c))) };
            h.axis = HandleArt::Axis::y;
            h.shape = HandleArt::Shape::dot;
            h.r0 = 2.4f;
            handles_.push_back (h);
        };
        for (std::size_t i = 0; i + 1 < envDots_.size(); ++i)
            bend (envDots_[i].index, envDots_[i].t, envDots_[i].g, envDots_[i + 1].t, envDots_[i + 1].g, envDots_[i].c);
        {
            // the release: its first segment (key up -> point 0), then every point to the next, the last to 0 (part3:196-199)
            double u0 = 0.0, k0 = 1.0, c = relC_;
            int index = holdIndex_;
            for (std::size_t i = 0; i <= relPts_.size(); ++i)
            {
                const bool last = i == relPts_.size();
                const double u1 = last ? 1.0 : relPts_[i].u, k1 = last ? 0.0 : relPts_[i].k;
                bend (index, ts0 + u0 * relMs_, gs * k0, ts0 + u1 * relMs_, gs * k1, c);
                if (! last)
                {
                    u0 = u1;
                    k0 = k1;
                    c = relPts_[i].c;
                    index = kRelBendBase + static_cast<int> (i);
                }
            }
        }

        // the row of numbers (part3:249-262)
        const auto font = mono (kFontPx);
        const auto& at = envDots_[1];
        const auto& st = envDots_.back();
        numText_ = { fms (at.t), pct (at.g), fms (st.t), pct (st.g), fms (relMs_) };
        double x = geom_.W - kNumRight;
        const float space = textW (font, " ");
        const char* groups[] = { "attack", "hold", "release" };
        const int firstNum[] = { 0, 2, 4 }, lastNum[] = { 2, 4, 5 };
        for (int gi = 0; gi < 3; ++gi)
        {
            x += textW (font, juce::String (groups[gi]) + " ");
            for (int k = firstNum[gi]; k < lastNum[gi]; ++k)
            {
                const float vw = textW (font, numText_[static_cast<std::size_t> (k)]);
                numRects_[static_cast<std::size_t> (k)] = { static_cast<float> (x) - 2.0f, static_cast<float> (kNumY) - 9.0f, vw + 4.0f, 19.0f };
                x += vw + space;
            }
            x += 14.0;
        }

        // the bands (part3:211-216, 236-244): attack, the fall (a bracket with no words), hold, release
        const double ta = at.t, ts = st.t;
        const bool mute = st.g < 0.005;
        bandName_ = { "attack", "", "hold", "release" };
        bandVal_ = { fms (ta) + "  " + pct (at.g), "", fms (ts) + "  " + pct (st.g), fms (relMs_) };
        const double t0s[] = { 0.0, ta, ts, ts }, t1s[] = { ta, ts, ts, ts + relMs_ };
        bandMute_ = { false, false, mute, false };
        double end = geom_.PL - 4.0;
        const double by = geom_.WB;
        for (std::size_t i = 0; i < 4; ++i)
        {
            bandX0_[i] = static_cast<float> (geom_.xOf (t0s[i]));
            bandX1_[i] = static_cast<float> (geom_.xOf (t1s[i]));
            const double lx = std::max (static_cast<double> (bandX0_[i]) + 4.0, end + 8.0);
            // the fall has no words (v11c): an empty rect (no hit, no plate) that does not push the next label
            const float lw = bandName_[i].isEmpty() ? 0.0f : std::max (textW (font, bandName_[i]), textW (font, bandVal_[i]));
            bandRects_[i] = { static_cast<float> (lx), static_cast<float> (by + 7.0), lw, 23.0f };
            if (lw > 0.0f)
                end = lx + lw;
        }
    }

    // the pitch dots up to the end of the picture (C9: nothing after the end)
    for (std::size_t i = 0; i < pitch_.size(); ++i)
    {
        if (pitch_[i].t > picEnd + kEnd)
            continue;
        Handle h;
        h.kind = Kind::pitch;
        h.index = static_cast<int> (i);
        h.pos = { static_cast<float> (xOfDot (pitch_[i])), static_cast<float> (yOfDot (pitch_[i], false)) };
        h.axis = HandleArt::Axis::xy;
        h.shape = HandleArt::Shape::ring;
        h.r0 = 3.5f;
        handles_.push_back (h);
    }
}

// Everything that does not follow the hand: the end line, the separators, the pitch, the envelope, the bands and the numbers
// (part3:52-125, 249-262). The hint line, the names of the nodes and the handles are drawn over it.
void StageView::paintStatic (juce::Graphics& g) const
{
    const auto ampCol = colourOf (Hue::amp), pitchCol = colourOf (Hue::pitch);
    const bool env = envDots_.size() >= 2;
    const auto font = mono (kFontPx);
    g.setFont (font);
    const auto vline = [&g] (double x, double y0, double y1, juce::Colour c, float alpha = 1.0f)
    {
        g.setColour (c.withMultipliedAlpha (alpha));
        g.fillRect (static_cast<float> (std::round (x)), static_cast<float> (y0), 1.0f, static_cast<float> (y1 - y0));
    };

    // the end of the sound: the trigger style (part3:53), or a hand on it
    if (! env || trigger_ || states_.endHot)
        vline (geom_.xOf (length_), geom_.PT, geom_.PB, states_.endHot ? kEndOn : env ? kTrigEnd : kEndOff);

    if (env)
    {
        // the soft separators of the bands (part3:80)
        const float dash[] = { 2.0f, 4.0f };
        g.setColour (kSep);
        for (std::size_t i = 1; i < 4; ++i)
            if (bandX0_[i] > geom_.PL + 3.0 && (i < 3 || bandX0_[3] > bandX0_[2] + 1.0))   // hold and release start at one x
            {
                const float x = std::round (bandX0_[i]) + 0.5f;
                g.drawDashedLine ({ x, static_cast<float> (geom_.PT), x, static_cast<float> (geom_.WB) }, dash, 2, 1.0f);
            }
    }

    // the pitch over the wave: a black underlay, then the line (part3:57-61, C9)
    if (! pitchPath_.isEmpty())
    {
        g.setColour (juce::Colours::black.withAlpha (0.75f));
        g.strokePath (pitchPath_, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        g.setColour (pitchCol);
        g.strokePath (pitchPath_, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    }
    if (! env)
        return;

    // the envelope and its faint mirror (part3:95-98)
    g.setColour (ampCol.withAlpha (0.9f));
    g.strokePath (ampPath_, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    g.setColour (ampCol.withAlpha (0.14f));
    g.strokePath (ampMirror_, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

    // trigger: a soft mark where hold is, the release follows it at once (part3:78-79)
    if (trigger_)
    {
        const float dash[] = { 2.0f, 4.0f };
        g.setColour (kSep);
        const float x = static_cast<float> (std::round (geom_.xOf (envDots_.back().t))) + 0.5f;
        g.drawDashedLine ({ x, static_cast<float> (geom_.PT), x, static_cast<float> (geom_.WB) }, dash, 2, 1.0f);
    }

    // the short release note (part3:114); the names of the nodes are drawn with the handles (paintNames)
    for (const auto& h : handles_)
        if (h.kind == Kind::release && relMs_ < 3.0)
        {
            const juce::String m ("min 0.5 ms fade: no click");
            text (g, m, std::min (static_cast<double> (h.pos.x) + 12.0, geom_.W - 8.0 - textW (font, m)), h.pos.y + (relBelow_ ? 36.0 : 22.0), ampCol);
        }

    // the bands under the wave: a bracket, the name, the value (part3:121-130)
    const double by = geom_.WB;
    for (std::size_t i = 0; i < 4; ++i)
    {
        const bool hot = states_.band == static_cast<int> (i);
        const float a = hot ? 0.9f : bandMute_[i] ? 0.18f : 0.4f;
        const double x0 = bandX0_[i], x1 = std::max (static_cast<double> (bandX1_[i]), x0 + 1.0);
        g.setColour (ampCol.withAlpha (a));
        g.fillRect (static_cast<float> (x0), static_cast<float> (by), static_cast<float> (x1 - x0), 1.0f);
        vline (x0, by - 3.0, by + 4.0, ampCol, a);
        if (bandX1_[i] - bandX0_[i] > 2.0f)
            vline (bandX1_[i], by - 3.0, by + 4.0, ampCol, a);
        if (bandName_[i].isEmpty())
            continue;
        const auto& r = bandRects_[i];
        text (g, bandName_[i], r.getX(), by + 13.0, hot ? kE6 : bandMute_[i] ? k444 : k7d);
        text (g, bandVal_[i], r.getX(), by + 24.0, bandMute_[i] ? k3a : k555);
    }

    // the row of numbers on top (part3:249-262): the words grey, the numbers white with a dotted line under
    {
        const char* groups[] = { "attack", "hold", "release" };
        const int firstNum[] = { 0, 2, 4 };
        const float dash[] = { 1.0f, 2.0f };
        for (int gi = 0; gi < 3; ++gi)
        {
            const auto& r0 = numRects_[static_cast<std::size_t> (firstNum[gi])];
            const juce::String lab (groups[gi]);
            text (g, lab, r0.getX() + 2.0f - textW (font, lab + " "), kNumY, k555);
        }
        for (std::size_t k = 0; k < 5; ++k)
        {
            const bool atLimit = limitNum_ == static_cast<int> (k), hot = states_.num == static_cast<int> (k) || atLimit;
            const auto& r = numRects_[k];
            const float x = r.getX() + 2.0f, vw = r.getWidth() - 4.0f, y = static_cast<float> (kNumY) + 7.5f;
            text (g, numText_[k], x, kNumY, hot ? ampCol : kE6);
            g.setColour (hot ? ampCol : k555);
            g.drawDashedLine ({ x, y, x + vw, y }, dash, 2, 1.0f);
            if (atLimit)
                text (g, limitSide_ < 0 ? "min" : "max", x, kNumY + 14.0, ampCol);   // part3:287: the word under the number
        }
    }
}

void StageView::buildStatic (float scale)
{
    const int w = std::max (1, juce::roundToInt (static_cast<float> (getWidth()) * scale));
    const int h = std::max (1, juce::roundToInt (static_cast<float> (getHeight()) * scale));
    if (! static_.isValid() || static_.getWidth() != w || static_.getHeight() != h)
        static_ = juce::Image (juce::Image::ARGB, w, h, true, juce::NativeImageType());
    else
        static_.clear (static_.getBounds());
    staticToken_.set (static_cast<std::size_t> (w) * static_cast<std::size_t> (h) * 4u);
    juce::Graphics g (static_);
    g.addTransform (juce::AffineTransform::scale (scale));
    paintStatic (g);
    ++staticBuilds_;
}

// The handles of the envelope (HandleArt, C10), the pitch rings (part3:62 ring) and the bend dots.
void StageView::paintHandles (juce::Graphics& g) const
{
    const auto ampCol = colourOf (Hue::amp), pitchCol = colourOf (Hue::pitch);
    const auto clip = g.getClipBounds();
    const float scale = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
    const int sm = juce::roundToInt (scale * 1000.0f);
    auto& sprites = sprites_;
    const juce::Graphics::ScopedSaveState saved (g);
    g.setOpacity (1.0f);   // the sprites carry their own alpha; the opacity of the current fill would scale them
    for (const auto& h : handles_)
    {
        if (! clip.intersects (handleRect (h)))
            continue;
        if (h.kind == Kind::pitch)
        {
            const auto st = h.index >= 0 && h.index < 8 ? states_.pitch[static_cast<std::size_t> (h.index)] : std::uint8_t (0);
            const bool hot = (st >= 1 && st <= 3) || (states_.env.kind == Kind::pitch && states_.env.index == h.index);
            const float r = hot ? h.r0 + 2.0f : h.r0;
            g.setColour (juce::Colours::black);
            g.fillEllipse (h.pos.x - r, h.pos.y - r, 2.0f * r, 2.0f * r);
            g.setColour (pitchCol);
            g.drawEllipse (h.pos.x - r, h.pos.y - r, 2.0f * r, 2.0f * r, hot ? 1.5f : 1.2f);
            continue;
        }
        auto state = HandleArt::State::rest;
        auto active = HandleArt::Axis::none;
        if (states_.env.kind == h.kind && states_.env.index == h.index)
        {
            state = states_.env.state;
            active = states_.env.active;
        }
        else if ((h.kind == Kind::attack || h.kind == Kind::mid || h.kind == Kind::hold) && h.index >= 0 && h.index < 8)
        {
            const auto st = states_.amp[static_cast<std::size_t> (h.index)];   // the dot states of the StageEditor of step 3
            if (st == 1)
                state = HandleArt::State::hover;
            else if (st == 2 || st == 3)
            {
                state = HandleArt::State::drag;
                active = HandleArt::Axis::xy;
            }
        }
        if ((h.kind == Kind::mid || h.kind == Kind::relPoint) && state == HandleArt::State::rest)
        {
            // an extra point at rest: a small hollow ring, black inside, the handle colour round it (part3:110)
            g.setColour (juce::Colours::black);
            g.fillEllipse (h.pos.x - 4.0f, h.pos.y - 4.0f, 8.0f, 8.0f);
            g.setColour (HandleArt::contrastOf (ampCol));
            g.drawEllipse (h.pos.x - 4.0f, h.pos.y - 4.0f, 8.0f, 8.0f, 1.6f);
            continue;
        }

        // the sprite of this handle: built again only when the handle moved, changed its state or the scale changed
        HandleSprite* sp = nullptr;
        for (auto& e : sprites)
            if (e.kind == h.kind && e.index == h.index)
            {
                sp = &e;
                break;
            }
        if (sp == nullptr)
        {
            sprites.emplace_back();
            sp = &sprites.back();
            sp->kind = h.kind;
            sp->index = h.index;
        }
        if (! sp->image.isValid() || sp->pos != h.pos || sp->axis != h.axis || sp->active != active || sp->shape != h.shape || sp->state != state
            || sp->r0 != h.r0 || sp->argb != ampCol.getARGB() || sp->scaleMilli != sm)
        {
            const float reach = HandleArt::reach (h.r0 + 1.6f);
            const int ox = static_cast<int> (std::floor ((h.pos.x - reach) * scale)), oy = static_cast<int> (std::floor ((h.pos.y - reach) * scale));
            const int w = static_cast<int> (std::ceil ((h.pos.x + reach) * scale)) - ox, hh = static_cast<int> (std::ceil ((h.pos.y + reach) * scale)) - oy;
            if (! sp->image.isValid() || sp->image.getWidth() != w || sp->image.getHeight() != hh)
                sp->image = juce::Image (juce::Image::ARGB, w, hh, true, juce::NativeImageType());
            else
                sp->image.clear (sp->image.getBounds());
            sp->token.set (static_cast<std::size_t> (w) * static_cast<std::size_t> (hh) * 4u);
            sp->origin = { ox, oy };
            sp->pos = h.pos;
            sp->axis = h.axis;
            sp->active = active;
            sp->shape = h.shape;
            sp->state = state;
            sp->r0 = h.r0;
            sp->argb = ampCol.getARGB();
            sp->scaleMilli = sm;
            juce::Graphics gi (sp->image);
            gi.addTransform (juce::AffineTransform::scale (scale).translated (static_cast<float> (-ox), static_cast<float> (-oy)));
            HandleArt::drawHandle (gi, h.pos, h.axis, ampCol, state, h.shape, active, false, handleGlow_, h.r0, h.kind == Kind::hold);
        }
        g.drawImageTransformed (sp->image, juce::AffineTransform::scale (1.0f / scale).translated (static_cast<float> (sp->origin.x) / scale,
                                                                                                    static_cast<float> (sp->origin.y) / scale), false);
    }
    // the handles of an older shape of the curves are gone: their sprites go too
    if (sprites.size() > handles_.size())
        sprites.erase (std::remove_if (sprites.begin(), sprites.end(), [this] (const HandleSprite& e)
                                       {
                                           return std::none_of (handles_.begin(), handles_.end(), [&e] (const Handle& h) { return h.kind == e.kind && h.index == e.index; });
                                       }),
                       sprites.end());
}

bool StageView::handleHot (const Handle& h) const
{
    if (states_.env.kind == h.kind && states_.env.index == h.index && states_.env.state != HandleArt::State::rest)
        return true;
    return (h.kind == Kind::attack || h.kind == Kind::hold) && h.index >= 0 && h.index < 8 && states_.amp[static_cast<std::size_t> (h.index)] != 0;
}

// The names of the three nodes that always stay, on a dark pill above each (part3:112): the colour of the line, white while
// the node is hot; the release goes under its node when it stands close to hold.
void StageView::paintNames (juce::Graphics& g) const
{
    const auto ampCol = colourOf (Hue::amp);
    const auto clip = g.getClipBounds();
    const auto font = mono (kFontPx);
    g.setFont (font);
    for (const auto& h : handles_)
    {
        const char* name = h.kind == Kind::attack ? "attack" : h.kind == Kind::hold ? "hold" : h.kind == Kind::release ? "release" : nullptr;
        if (name == nullptr || ! clip.intersects (handleRect (h)))
            continue;
        const juce::String lab (name);
        const float w = textW (font, lab);
        const float lx = std::clamp (h.pos.x - w / 2.0f, 4.0f, std::max (4.0f, static_cast<float> (geom_.W) - 8.0f - w));
        const float ly = h.kind == Kind::release && relBelow_ ? h.pos.y + 21.0f : h.pos.y - 21.0f;
        g.setColour (juce::Colours::black.withAlpha (0.72f));
        g.fillRect (lx - 4.0f, ly - 7.0f, w + 8.0f, 13.0f);
        text (g, lab, lx, ly, handleHot (h) ? juce::Colours::white : ampCol);
    }
}

// What the note does, top left (part3:142-143): the resting words of the three nodes, or the message that replaces them.
void StageView::paintHint (juce::Graphics& g) const
{
    const bool env = envDots_.size() >= 2;
    if (! env && hintMsg_.isEmpty())
        return;
    const auto area = hintRect();
    if (area.isEmpty() || ! g.getClipBounds().intersects (area))
        return;
    const auto ampCol = colourOf (Hue::amp);
    const juce::Colour t1 = kE6, t2 = k7d, sepCol = k444;
    struct Part
    {
        juce::String s;
        juce::Colour c;
    };
    std::vector<Part> parts;
    const juce::String sep = juce::String::fromUTF8 ("   \xc2\xb7   ");
    if (hintMsg_.isNotEmpty())
        parts = { { hintMsg_, t1 } };
    else if (trigger_)
        parts = { { "trigger", t1 }, { "  the key does not matter", t2 }, { sep, sepCol }, { "attack", ampCol }, { "  how fast, how loud", t2 }, { sep, sepCol },
                  { "hold", ampCol }, { "  where the fall lands", t2 }, { sep, sepCol }, { "release", ampCol }, { "  follows at once", t2 } };
    else
        parts = { { "attack", ampCol }, { "  how fast, how loud", t2 }, { sep, sepCol }, { "hold", ampCol },
                  { "  when the fall lands, and the level while the key is down", t2 }, { sep, sepCol }, { "release", ampCol },
                  { "  the fade to 0 after key up", t2 } };
    const juce::Graphics::ScopedSaveState saved (g);
    g.reduceClipRegion (area);   // a long line never runs under the numbers
    const auto font = mono (kFontPx);
    g.setFont (font);
    double x = geom_.PL;
    for (const auto& p : parts)
    {
        text (g, p.s, x, kNumY, p.c);
        x += textW (font, p.s);
    }
}

void StageView::paintDot (juce::Graphics& g, double x, double y, int st, juce::Colour neon) const
{
    const auto fx = static_cast<float> (x), fy = static_cast<float> (y);
    if (st == 2 || st == 3)
    {
        // The shadow of the page (blur 12) as a soft radial falloff: no blur per paint.
        const float reach = 4.5f + 9.0f;
        juce::ColourGradient halo (neon.withAlpha (0.55f), fx, fy, neon.withAlpha (0.0f), fx + reach, fy, true);
        halo.addColour (0.35, neon.withAlpha (0.28f));
        g.setGradientFill (halo);
        g.fillEllipse (fx - reach, fy - reach, 2.0f * reach, 2.0f * reach);
        g.setColour (mixWhite (neon, 0.8f));
        g.fillEllipse (fx - 4.5f, fy - 4.5f, 9.0f, 9.0f);
        if (st == 3)
        {
            g.setColour (mixWhite (neon, 0.5f));
            g.drawEllipse (fx - 8.0f, fy - 8.0f, 16.0f, 16.0f, 1.0f);
        }
        return;
    }
    const float r = st == 1 ? 5.5f : st == 4 ? 3.0f : 3.5f;
    g.setColour (juce::Colours::black);
    g.fillEllipse (fx - r, fy - r, 2.0f * r, 2.0f * r);
    g.setColour (mixWhite (neon, st == 1 ? 0.85f : st == 4 ? 0.2f : 0.4f).withAlpha (st == 4 ? 0.7f : 1.0f));
    g.drawEllipse (fx - r, fy - r, 2.0f * r, 2.0f * r, st == 1 ? 1.5f : 1.25f);
}

void StageView::paintPlayhead (juce::Graphics& g)
{
    if (! head_)
        return;
    const auto top = static_cast<float> (geom_.PT), bottom = static_cast<float> (geom_.PB);
    if (headHeld_)
    {
        // S:767: the play colour with a glow, the glow is one baked image of a vertical line moved to x.
        juce::Path line;
        line.startNewSubPath (0.5f, top);
        line.lineTo (0.5f, bottom);
        const auto key = kHeldKeyBase + static_cast<std::uint64_t> (geom_.PT) * 4096u + static_cast<std::uint64_t> (geom_.PB);
        juce::Graphics::ScopedSaveState s (g);
        g.addTransform (juce::AffineTransform::translation (static_cast<float> (headX_), 0.0f));
        glow_.draw (g, line, colourOf (Hue::play), kHeldRecipe, key);
        return;
    }
    g.setColour (kHead);
    g.fillRect (static_cast<float> (headX_), top, 1.0f, bottom - top);   // S:769: 1 px line at x + 0.5
}

void StageView::paint (juce::Graphics& g)
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;
    ensurePaths();

    const auto clip = g.getClipBounds();
    const float scale = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
    const int sm = juce::roundToInt (scale * 1000.0f);
    // the cached picture: the paths (gen_), the hot number and band, the end line, the trigger mark, the limit mark
    const std::uint64_t key = gen_ * 65536u + static_cast<std::uint64_t> (limitNum_ + 1) * 4096u + (limitSide_ < 0 ? 2048u : 0u)
                              + static_cast<std::uint64_t> (states_.num + 1) * 128u + static_cast<std::uint64_t> (states_.band + 1) * 8u
                              + (states_.endHot ? 4u : 0u) + (trigger_ ? 1u : 0u);
    if (! static_.isValid() || staticScaleMilli_ != sm || staticKey_ != key)
    {
        buildStatic (scale);
        staticScaleMilli_ = sm;
        staticKey_ = key;
    }
    g.drawImageTransformed (static_, juce::AffineTransform::scale (1.0f / scale), false);

    paintHint (g);
    paintHandles (g);
    paintNames (g);
    if (states_.ghost.on)
    {
        const auto& gh = states_.ghost;
        const double x = geom_.xOf (gh.t), y = gh.amp ? envY (gh.v) : geom_.yOfF (gh.v);
        paintDot (g, x, y, 4, gh.amp ? colourOf (Hue::amp) : colourOf (Hue::pitch));
    }

    // the playhead (S:765-770), above everything
    if (head_ && clip.intersects (headRect (headX_, headHeld_)))
        paintPlayhead (g);
}

} // namespace bd::plugin::ui
