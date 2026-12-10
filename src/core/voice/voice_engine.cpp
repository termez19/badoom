#include "core/voice/voice_engine.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/dsp/curves.h"
#include "core/jsmath.h"

namespace bd {

namespace {

constexpr double kBufSr = 48000.0;          // takes are 48 kHz
constexpr double kKillSec = 0.005;          // synth-dirt.html:686
constexpr double kReviveSec = 0.015;        // synth-dirt.html:674 (RV)
constexpr double kReleaseGuardSec = 0.0005; // synth-dirt.html:662
constexpr double kEndFadeMs = 0.5;          // every end: the last 0.5 ms is a half cosine to 0 (part2.html FADE_MS, plan C3)
constexpr double kReleaseTailSec = 0.02;    // synth-dirt.html:664
constexpr int kReviveCurve = 32;            // synth-dirt.html:676
constexpr int kTapTail = 70;                // the sinc reaches this far past the last sample

// The gain 0..1 on the fading part f so that |n + f * g| <= c, n being the new hit (never touched). 1 when the sum is
// already under; 0 when the new hit alone is at or over c (the fade goes silent there).
inline double duckGain (double n, double f, double c) noexcept
{
    const double sum = n + f;
    if (std::fabs (sum) <= c)
        return 1.0;
    if (std::fabs (n) >= c)
        return 0.0;
    const double g = (std::copysign (c, sum) - n) / f;   // |sum| > c >= |n|: f != 0 and has the sign of sum
    if (! (g > 0.0))
        return 0.0;
    return g < 1.0 ? g : 1.0;
}

constexpr double kPi = 3.14159265358979323846;

// The classic release gain: 1 at u = 0, down to 0 at u = 1 (through the extra points p[0..n), if any), 0 after (the end of the fade is exact silence). The last fn
// (a part of the release, 0..1] is also multiplied by a half cosine down to 0, so the end has no corner; pure (the
// release is 0.5 ms or less): only the half cosine over the whole release (part2.html envShape :37-42).
inline double timeRelGain (double u, double c, const RelPt* p, int n, double fn, bool pure) noexcept
{
    if (u >= 1.0)
        return 0.0;
    const double uu = u > 0.0 ? u : 0.0;
    const double rem = 1.0 - uu;
    const double g = pure ? 1.0 : relK (uu, c, p, n);   // n 0: 1 - curveY (uu, c), as before
    return rem >= fn ? g : g * (0.5 - 0.5 * jsm::cos (kPi * rem / fn));
}

// The gain of a cut voice over its kill fade, u = 0..1: a half cosine from 1 to 0, exactly 0 from 1 on (plan C3).
inline double killGain (double u) noexcept
{
    if (u >= 1.0)
        return 0.0;
    return 0.5 + 0.5 * jsm::cos (kPi * (u > 0.0 ? u : 0.0));
}

}  // namespace

void VoiceEngine::prepare (double hostSr, int /*maxBlock*/)
{
    reset();
    sr_ = hostSr > 0.0 ? hostSr : 48000.0;
    stepScale_ = kBufSr / sr_;
    resampler_.prepare();
    need_.assign (static_cast<size_t> (std::ceil (kKillSec * sr_)) + 2, 1.0);
    clock_ = 0;
}

void VoiceEngine::reset() noexcept
{
    dropVoice (live_);
    live_ = Voice {};
    for (Voice& f : fades_)
    {
        dropVoice (f);
        f = Voice {};
    }
    keyCount_ = 0;
    eventCount_ = 0;
}

void VoiceEngine::setSource (TakeSource* source) noexcept
{
    dropVoice (live_);
    live_ = Voice {};
    for (Voice& f : fades_)
    {
        dropVoice (f);
        f = Voice {};
    }
    keyCount_ = 0;
    source_ = source;
}

void VoiceEngine::setGlide (GlideMode mode, double ms) noexcept
{
    mode_ = mode;
    glideMs_ = ms > 0.0 ? ms : 0.0;
}

void VoiceEngine::setRelease (bool timeMode, double ms, double c) noexcept
{
    setRelease (timeMode, ms, c, nullptr, 0);
}

void VoiceEngine::setRelease (bool timeMode, double ms, double c, const RelPt* p, int n) noexcept
{
    int m = 0;
    if (p != nullptr)
        for (; m < n && m < kRelMaxPts; ++m)
            rel_[static_cast<size_t> (m)] = p[m];
    relN_ = relNormalize (rel_.data(), m);
    relTimeMode_ = timeMode;
    relMs_ = ms > kEndFadeMs ? ms : kEndFadeMs;   // 0 acts as 0.5 ms (a pure half cosine, no click); NaN too
    relC_ = (c >= -1.0 && c <= 1.0) ? c : (c < -1.0 ? -1.0 : (c > 1.0 ? 1.0 : 0.0));   // clamp to -1..1, NaN: straight
}

void VoiceEngine::latchTimeRelease (Voice& v) const noexcept
{
    v.relTime = true;
    v.relC = relC_;
    v.relPts = rel_;
    v.relN = relN_;
    v.rd = relMs_ * 0.001 * sr_;
    v.relPure = relMs_ <= kEndFadeMs;
    v.relFn = v.relPure ? 1.0 : kEndFadeMs / relMs_;
}

void VoiceEngine::setPlayStyle (PlayStyle style) noexcept
{
    if (style == style_)
        return;
    style_ = style;
    // A style change with a key down: trigger ignores note-off, so release the held voice now and forget the keys.
    if (live_.active)
        releaseVoice (live_, clock_);
    keyCount_ = 0;
}

void VoiceEngine::noteOn (int midi, int offset) noexcept
{
    if (midi < 0 || midi >= kKeyCapacity)
        return;
    if (eventCount_ >= kEventCapacity)
    {
        dropped_.fetch_add (1, std::memory_order_relaxed);
        return;
    }
    events_[static_cast<size_t> (eventCount_++)] = { EventType::noteOn, midi, std::max (offset, 0) };
}

void VoiceEngine::noteOff (int midi, int offset) noexcept
{
    if (midi < 0 || midi >= kKeyCapacity)
        return;
    if (eventCount_ >= kEventCapacity)
    {
        dropped_.fetch_add (1, std::memory_order_relaxed);
        return;
    }
    events_[static_cast<size_t> (eventCount_++)] = { EventType::noteOff, midi, std::max (offset, 0) };
}

void VoiceEngine::allNotesOff (int offset) noexcept
{
    if (eventCount_ >= kEventCapacity)
    {
        dropped_.fetch_add (1, std::memory_order_relaxed);
        return;
    }
    events_[static_cast<size_t> (eventCount_++)] = { EventType::allNotesOff, 0, std::max (offset, 0) };
}

void VoiceEngine::allSoundOff (int offset) noexcept
{
    if (eventCount_ >= kEventCapacity)
    {
        dropped_.fetch_add (1, std::memory_order_relaxed);
        return;
    }
    events_[static_cast<size_t> (eventCount_++)] = { EventType::allSoundOff, 0, std::max (offset, 0) };
}

bool VoiceEngine::active() const noexcept
{
    if (live_.active || eventCount_ > 0)
        return true;
    for (const Voice& f : fades_)
        if (f.active)
            return true;
    return false;
}

// ---- keys -------------------------------------------------------------------------------------------------

void VoiceEngine::pushKey (int midi) noexcept
{
    if (keyCount_ < kKeyCapacity)
        keys_[static_cast<size_t> (keyCount_++)] = midi;
}

bool VoiceEngine::removeKey (int midi, bool& wasTop) noexcept
{
    for (int j = 0; j < keyCount_; ++j)
    {
        if (keys_[static_cast<size_t> (j)] != midi)
            continue;
        wasTop = (j == keyCount_ - 1);
        for (int k = j; k + 1 < keyCount_; ++k)
            keys_[static_cast<size_t> (k)] = keys_[static_cast<size_t> (k + 1)];
        --keyCount_;
        return true;
    }
    return false;
}

// ---- events -----------------------------------------------------------------------------------------------

void VoiceEngine::applyEvent (const Event& e, int64_t t) noexcept
{
    switch (e.type)
    {
        case EventType::noteOn:
            if (style_ == PlayStyle::trigger)
            {
                // The key sets only the pitch, the whole take always plays (owner 2026-12-06). Glide slides the
                // start pitch of the new hit, see strike().
                const int semi = e.midi - kRootNote;
                if (source_ != nullptr)
                    source_->request (semi);
                strike (semi, false, t);
            }
            else
            {
                keyDown (e.midi, t);
            }
            break;
        case EventType::noteOff:
            if (style_ == PlayStyle::note)
                keyUp (e.midi, t);
            break;
        case EventType::allNotesOff:
            if (style_ == PlayStyle::note)
                while (keyCount_ > 0)   // oldest first, as the page's allUp (:728)
                    keyUp (keys_[0], t);
            break;
        case EventType::allSoundOff:
            keyCount_ = 0;
            killLive (t);
            break;
    }
}

// synth-dirt.html:710-718
void VoiceEngine::keyDown (int midi, int64_t t) noexcept
{
    const int semi = midi - kRootNote;
    if (source_ != nullptr)
        source_->request (semi);

    bool wasTop = false;
    removeKey (midi, wasTop);   // D3: a repeated note-on is a new key
    pushKey (midi);

    const double tt = static_cast<double> (t);
    if (mode_ != GlideMode::legato)
        strike (semi, true, t);
    else if (live_.active && live_.state == State::held)
        glideTo (live_, semi, t);
    else if (live_.active && live_.state == State::rel && (live_.r0 < 0.0 || tt < live_.r0 + live_.rd))
        revive (live_, semi, t);
    else
        strike (semi, true, t);
}

// synth-dirt.html:720-727
void VoiceEngine::keyUp (int midi, int64_t t) noexcept
{
    bool top = false;
    if (! removeKey (midi, top))
        return;
    if (! live_.active || live_.state != State::held)
        return;
    if (keyCount_ == 0 || (mode_ != GlideMode::legato && top))
        releaseVoice (live_, t);
    else if (mode_ != GlideMode::legato)
        return;
    else if (top)
        glideTo (live_, keys_[static_cast<size_t> (keyCount_ - 1)] - kRootNote, t);
}

// ---- voice life -------------------------------------------------------------------------------------------

void VoiceEngine::dropVoice (Voice& v) noexcept
{
    if (v.take != nullptr && source_ != nullptr)
        source_->release (v.take);
    v.take = nullptr;
    v.active = false;
    v.fading = false;
}

// A voice ends. A scratch copy (planDuck) only forgets the take: the real voice still owns the reference.
void VoiceEngine::endVoice (Voice& v, bool sim) noexcept
{
    if (sim)
    {
        v.take = nullptr;
        v.active = false;
        v.fading = false;
    }
    else
        dropVoice (v);
}

VoiceEngine::Voice* VoiceEngine::freeFade() noexcept
{
    for (Voice& f : fades_)
        if (! f.active)
            return &f;
    return nullptr;
}

int VoiceEngine::freeFades() const noexcept
{
    int n = 0;
    for (const Voice& f : fades_)
        n += f.active ? 0 : 1;
    return n;
}

// synth-dirt.html:685-689: the voice fades over 5 ms (a half cosine, plan C3) and dies. A voice still fading from an earlier
// cut keeps fading in its own slot (fast repeats, no voice is ever dropped while it sounds). A voice that has not sounded yet
// is just dropped.
void VoiceEngine::killLive (int64_t t) noexcept
{
    if (! live_.active)
        return;
    Voice* f = live_.tStart >= t ? nullptr : freeFade();
    if (f == nullptr)
    {
        dropVoice (live_);   // not sounded yet; a full pool cannot happen here (strike keeps a slot for every live voice)
        return;
    }
    *f = live_;
    f->fading = true;
    f->fadeStart = t;
    f->duckAt = std::numeric_limits<int64_t>::max();
    f->duckG = 1.0;
    f->guard = 1.0;
    f->guardFresh = true;
    live_.take = nullptr;
    live_.active = false;
}

// synth-dirt.html:699-709, voiceStart :640-653
void VoiceEngine::strike (int semi, bool hold, int64_t t) noexcept
{
    const double tt = static_cast<double> (t);
    // note: 'always' slides from the last pitch. trigger: 'always' the same; 'legato' only while the previous hit still
    // sounds (a finished or cut voice is not live_.active); 'off' never. live_.known is set with every voice.
    const bool haveFrom = live_.known
        && (mode_ == GlideMode::always
            || (mode_ == GlideMode::legato && style_ == PlayStyle::trigger && live_.active));
    const double from = haveFrom ? semiNow (live_.baseSemi, live_.gl, tt) : 0.0;

    // Every live voice must find a fade slot when it is cut later (allSoundOff included): the hit needs one free slot for
    // the voice it cuts now and one for itself. Only more than kFadeCount - 1 cuts inside 5 ms get here; such a hit is skipped.
    const bool cuts = live_.active && live_.tStart < t;
    if (freeFades() < (cuts ? 2 : 1))
        return;

    killLive (t);

    double rc = 1.0;
    const NoteTake* tk = source_ != nullptr ? source_->acquire (semi, rc) : nullptr;
    if (tk == nullptr)
    {
        live_ = Voice {};   // the key is held, nothing sounds
        return;
    }

    Voice v;
    v.active = true;
    v.known = true;
    v.take = tk;
    v.rateCorr = rc;
    v.baseSemi = semi;
    v.state = hold ? State::held : State::tap;
    if (! hold && triggerRelease_)
    {
        // trigger with the release: the note goes up at the hold point (the sustain dot), r0 = thCross (renderVoice)
        latchTimeRelease (v);
        v.state = State::rel;
        v.trigRel = true;
        v.relReq = t;
        v.r0 = -1.0;
    }
    v.p = 0.0;
    v.thPos = tk->th * (kBufSr / 1000.0);
    v.xfPos = std::min (4.0, tk->th / 2.0) * (kBufSr / 1000.0);
    v.tStart = t;

    double m0 = 1.0;
    if (haveFrom && glideMs_ > 0.0)
        m0 = std::clamp (jsm::pow (2.0, (from - semi) / 12.0), 1.0 / 8.0, 8.0);
    v.gl = { tt, m0, 1.0, m0 == 1.0 ? 0.0 : glideMs_ * 0.001 * sr_ };
    live_ = v;
    // the fade(s) that start here: the cut just made, or allSoundOff at the same sample
    for (Voice& f : fades_)
        if (f.active && f.fadeStart == t)
            planDuck (f, t);
}

// The ceiling duck of a fade, t >= f.fadeStart: 1 before duckAt, then a 0.5 ms half cosine down to duckG, then duckG.
double VoiceEngine::duckOf (const Voice& f, int64_t t) const noexcept
{
    if (t < f.duckAt)
        return 1.0;
    const double u = static_cast<double> (t - f.duckAt) / (kEndFadeMs * 0.001 * sr_);
    if (u >= 1.0)
        return f.duckG;
    return f.duckG + (1.0 - f.duckG) * (0.5 + 0.5 * jsm::cos (kPi * u));
}

// The fade f that starts at t (the cut just made, or allSoundOff at the same sample) and the new hit that starts at t: play
// both, and the other fades as they are planned, on scratch copies and find the gain the fade may have per sample so that
// all of it stays under the ceiling (need_). The duck is then the one gain g (the smallest need) reached by a 0.5 ms half
// cosine that starts as late as it can and still stays under the need everywhere: the sum never goes over and the fade
// never steps. When no start works (the sum goes over within the first 0.5 ms) the half cosine starts at the cut: no click
// comes first, the ceiling then holds from its end on. Stereo-linked (the smaller of L and R), so the image holds and the
// mono sum 0.5 * (L + R) holds too. No allocation, no take is acquired or released (renderVoice with sim only marks a
// voice that ends). An event inside the 5 ms window that changes the new hit is not seen here: the backstop in
// processImpl catches it.
void VoiceEngine::planDuck (Voice& f, int64_t t) noexcept
{
    if (! f.active || f.fadeStart != t || ! live_.active || ! (ceiling_ < std::numeric_limits<double>::infinity()))
        return;
    Voice a = f;
    Voice b = live_;
    int others = 0;
    for (const Voice& o : fades_)
        if (o.active && &o != &f)
            sim_[static_cast<size_t> (others++)] = o;
    const double fadeLen = kKillSec * sr_;
    const double desc = kEndFadeMs * 0.001 * sr_;   // the half cosine of the duck, in samples
    const int cap = static_cast<int> (need_.size());
    double g = 1.0;
    int first = -1;   // the first sample where the fade must go down (need < 1)
    int len = 0;
    for (int k = 0; k < cap && a.active; ++k)
    {
        const int64_t u = t + k;
        const double fu = static_cast<double> (k) / fadeLen;
        if (fu >= 1.0)
            break;
        Stereo n;
        if (b.active)
            n = renderVoice (b, u, true);
        for (int j = 0; j < others; ++j)
        {
            Voice& o = sim_[static_cast<size_t> (j)];
            if (! o.active)
                continue;
            const double ou = static_cast<double> (u - o.fadeStart) / fadeLen;
            if (ou >= 1.0)
            {
                o.active = false;
                continue;
            }
            const Stereo x = renderVoice (o, u, true);
            const double og = killGain (ou) * std::min (duckOf (o, u), o.guard);
            n.l += og * x.l;
            n.r += og * x.r;
        }
        const Stereo x = renderVoice (a, u, true);
        if (! a.active)
            break;
        const double vg = killGain (fu);
        const double r = std::min (duckGain (n.l, vg * x.l, ceiling_), duckGain (n.r, vg * x.r, ceiling_));
        need_[static_cast<size_t> (k)] = r;
        len = k + 1;
        g = std::min (g, r);
        if (first < 0 && r < 1.0)
            first = k;
        if (g <= 0.0 && first >= 0 && static_cast<double> (k - first) > desc + 1.0)
            break;   // nothing later can change the plan: g is 0 and the latest start is before first
    }
    if (first < 0)
        return;   // the sum stays under the ceiling: the fade is untouched
    int start = 0;
    for (int k0 = first; k0 >= 0; --k0)
    {
        bool ok = true;
        for (int k = k0; k < len && ok; ++k)
        {
            const double s = static_cast<double> (k - k0) / desc;
            if (s >= 1.0)
                break;
            ok = g + (1.0 - g) * (0.5 + 0.5 * jsm::cos (kPi * s)) <= need_[static_cast<size_t> (k)];
        }
        if (ok)
        {
            start = k0;
            break;
        }
    }
    f.duckAt = t + start;
    f.duckG = g;
}

// synth-dirt.html:667-672
void VoiceEngine::glideTo (Voice& v, int semi, int64_t t) noexcept
{
    if (v.state != State::held)
        return;
    const double at = std::max (static_cast<double> (t), v.gl.t0);
    GlideSeg g;
    g.t0 = at;
    g.a = segRate (v.gl, at);
    g.b = jsm::pow (2.0, (semi - v.baseSemi) / 12.0);
    g.d = glideMs_ * 0.001 * sr_;
    v.gl = g;
}

double VoiceEngine::relAt (const Voice& v, double u) const noexcept
{
    const std::vector<float>& rel = v.take->rel;
    const size_t n = rel.size();
    if (u < 0.0)
        u = 0.0;
    if (n == 0)
        return 1.0 - std::min (u, 1.0);
    if (n == 1)
        return static_cast<double> (rel[0]);
    const double x = std::min (u, 1.0) * static_cast<double> (n - 1);   // setValueCurveAtTime
    const size_t i = static_cast<size_t> (x);
    if (i + 1 >= n)
        return static_cast<double> (rel[n - 1]);
    const double f = x - static_cast<double> (i);
    return static_cast<double> (rel[i]) + f * (static_cast<double> (rel[i + 1]) - static_cast<double> (rel[i]));
}

// synth-dirt.html:673-684
void VoiceEngine::revive (Voice& v, int semi, int64_t t) noexcept
{
    const double tt = static_cast<double> (t);
    double g0 = 1.0;
    if (v.relTime)
    {
        // classic release: the rise starts from where the gain is now (the release, or the rise still in progress)
        if (v.r0 >= 0.0 && tt >= v.r0)
            g0 = timeRelGain ((tt - v.r0) / v.rd, v.relC, v.relPts.data(), v.relN, v.relFn, v.relPure);
        else if (tt < v.revEnd)
            g0 = revGain (v, tt);
    }
    else if (v.r0 >= 0.0 && tt > v.r0)
    {
        const size_t n = v.take->rel.size();
        if (n >= 2)
        {
            const double x = jsRound ((tt - v.r0) / v.rd * static_cast<double> (n - 1));
            const size_t i = static_cast<size_t> (std::min (static_cast<double> (n - 1), std::max (x, 0.0)));
            g0 = static_cast<double> (v.take->rel[i]);
        }
        else
        {
            g0 = relAt (v, (tt - v.r0) / v.rd);
        }
    }
    v.revT0 = tt;
    v.revG0 = g0;
    v.revEnd = tt + kReviveSec * sr_;
    v.up = v.revEnd;
    v.state = State::held;
    v.r0 = -1.0;
    glideTo (v, semi, t);
}

// 32-point raised cosine from g0 to 1, read like setValueCurveAtTime (linear between points).
double VoiceEngine::revGain (const Voice& v, double t) const noexcept
{
    const double dur = v.revEnd - v.revT0;
    const double u = dur > 0.0 ? (t - v.revT0) / dur : 1.0;
    if (u >= 1.0)
        return 1.0;
    const double pi = 3.14159265358979323846;
    const double x = std::max (u, 0.0) * (kReviveCurve - 1);
    const int i = static_cast<int> (x);
    const double f = x - i;
    const double c0 = v.revG0 + (1.0 - v.revG0) * (0.5 - 0.5 * jsm::cos (pi * i / (kReviveCurve - 1)));
    const double c1 = v.revG0 + (1.0 - v.revG0) * (0.5 - 0.5 * jsm::cos (pi * (i + 1) / (kReviveCurve - 1)));
    return c0 + f * (c1 - c0);
}

// synth-dirt.html:654-666
void VoiceEngine::releaseVoice (Voice& v, int64_t t) noexcept
{
    if (v.state != State::held)
        return;
    if (relTimeMode_)
    {
        // Classic release: at once, also before the hold point (no tap). The whole output fades, see renderVoice.
        latchTimeRelease (v);
        v.state = State::rel;
        v.relReq = t;
        v.r0 = std::max (static_cast<double> (t), v.up);
        return;
    }
    if (v.p < v.thPos - v.xfPos)
    {
        v.state = State::tap;   // up before the hold point: the picture plays to its end, untouched
        return;
    }
    v.relTime = false;
    v.state = State::rel;
    v.relReq = t;
    v.rd = v.take->relDur * sr_;
    v.r0 = -1.0;
    if (v.thCross >= 0)
        v.r0 = std::max ({ static_cast<double> (t), static_cast<double> (v.thCross) + kReleaseGuardSec * sr_, v.up });
}

// ---- audio ------------------------------------------------------------------------------------------------

VoiceEngine::Stereo VoiceEngine::renderVoice (Voice& v, int64_t t, bool sim) noexcept
{
    const NoteTake& tk = *v.take;
    const double tt = static_cast<double> (t);

    // The hold point is reached when p gets there; 1e-6 as the page has it (xfPlan :632), so that the sum of many
    // steps that is 1e-12 short of the point does not make it a sample late.
    if (v.state != State::tap && v.thCross < 0 && v.p >= v.thPos - 1e-6)
        v.thCross = t;
    if (v.state == State::rel && v.r0 < 0.0 && v.thCross >= 0 && v.trigRel)
        v.r0 = static_cast<double> (v.thCross);   // trigger: released exactly at the sustain dot
    else if (v.state == State::rel && v.r0 < 0.0 && v.thCross >= 0)
        v.r0 = std::max ({ static_cast<double> (v.relReq), static_cast<double> (v.thCross) + kReleaseGuardSec * sr_, v.up });

    if (v.state == State::rel && v.r0 >= 0.0 && tt >= v.r0 + v.rd + kReleaseTailSec * sr_)
    {
        endVoice (v, sim);
        return {};
    }
    if (v.state == State::tap && v.p >= static_cast<double> (tk.o.size()) + kTapTail)
    {
        endVoice (v, sim);
        return {};
    }

    double go = 1.0, gh = 0.0;
    if (v.state != State::tap)
    {
        go = v.xfPos > 0.0 ? std::clamp ((v.thPos - v.p) / v.xfPos, 0.0, 1.0) : (v.p < v.thPos ? 1.0 : 0.0);
        gh = 1.0 - go;
        double rg = 1.0;
        if (tt < v.revEnd)
            rg = revGain (v, tt);
        if (v.state == State::rel && v.r0 >= 0.0 && tt >= v.r0)
        {
            const double u = (tt - v.r0) / v.rd;
            rg = v.relTime ? timeRelGain (u, v.relC, v.relPts.data(), v.relN, v.relFn, v.relPure) : (u >= 1.0 ? 0.0 : relAt (v, u));   // after r0 + rd the output is 0
        }
        if (v.relTime)
            go *= rg;   // the classic release (and the rise after it) works on the whole output
        gh *= rg;
    }

    const double r0 = segRate (v.gl, tt);
    const double r1 = segRate (v.gl, tt + 1.0);
    const double step = 0.5 * (r0 + r1) * v.rateCorr * stepScale_;

    double sl = 0.0, sr = 0.0;
    if (go != 0.0)
    {
        const OneShotAcc ol { tk.o.data(), static_cast<int> (tk.o.size()) };
        if (tk.oR.empty())
        {
            const double x = go * resampler_.read (ol, v.p, step);
            sl += x;
            sr += x;
        }
        else
        {
            float l = 0.0f, r = 0.0f;
            resampler_.read2 (ol, OneShotAcc { tk.oR.data(), static_cast<int> (tk.oR.size()) }, v.p, step, l, r);
            sl += go * l;
            sr += go * r;
        }
    }
    if (gh != 0.0)
    {
        const LoopAcc hl { tk.h.data(), static_cast<int> (tk.h.size()), tk.s0, tk.s1 };
        if (tk.hR.empty())
        {
            const double x = gh * resampler_.read (hl, v.p, step);
            sl += x;
            sr += x;
        }
        else
        {
            float l = 0.0f, r = 0.0f;
            resampler_.read2 (hl, LoopAcc { tk.hR.data(), static_cast<int> (tk.hR.size()), tk.s0, tk.s1 }, v.p, step, l, r);
            sl += gh * l;
            sr += gh * r;
        }
    }
    v.p += step;

    // Past the hold point only the loop sings: keep p small (an int index) by whole loop lengths.
    if (go == 0.0 && v.state != State::tap)
    {
        const double len = static_cast<double> (tk.s1 - tk.s0);
        if (len >= 128.0 && v.p >= static_cast<double> (tk.s1) + 2.0 * len)
            v.p -= len;
    }
    return { sl, sr };
}

template <bool kStereoOut>
void VoiceEngine::processImpl (float* outL, float* outR, int n) noexcept
{
    if (n <= 0)
        return;
    std::fill (outL, outL + n, 0.0f);
    if constexpr (kStereoOut)
        std::fill (outR, outR + n, 0.0f);

    int e = 0;
    int i = 0;
    const int last = n - 1;
    while (i < n)
    {
        while (e < eventCount_ && std::min (events_[static_cast<size_t> (e)].offset, last) <= i)
            applyEvent (events_[static_cast<size_t> (e++)], clock_ + i);
        const int segEnd = e < eventCount_ ? std::min (events_[static_cast<size_t> (e)].offset, last) : n;
        const int end = std::max (segEnd, i + 1);

        bool any = live_.active;
        for (const Voice& f : fades_)
            any = any || f.active;
        if (any)
        {
            const double fadeLen = kKillSec * sr_;
            const bool ceiled = ceiling_ < std::numeric_limits<double>::infinity();
            const double guardStep = 0.5 * kPi / (kEndFadeMs * 0.001 * sr_);   // the steepest step of a 0.5 ms half cosine
            for (int s = i; s < end; ++s)
            {
                const int64_t t = clock_ + s;
                double accL = 0.0, accR = 0.0;
                if (live_.active)
                {
                    const Stereo x = renderVoice (live_, t);
                    accL += x.l;
                    accR += x.r;
                }
                for (Voice& f : fades_)
                {
                    if (! f.active)
                        continue;
                    const double fu = static_cast<double> (t - f.fadeStart) / fadeLen;
                    if (fu >= 1.0)
                    {
                        dropVoice (f);
                        continue;
                    }
                    const Stereo x = renderVoice (f, t);
                    if (! f.active)
                        continue;
                    const double vg = killGain (fu);
                    // Only the old tail is turned down: the planned duck, and the backstop for what the plan could not see.
                    // The backstop never rises and falls no faster than a 0.5 ms half cosine (late, never a step). The live
                    // voice stays as it is.
                    double m = 1.0;
                    if (ceiled)
                    {
                        const double vl = vg * x.l, vr = vg * x.r;
                        if (f.guardFresh)
                        {
                            // the sum under the fade starts from 0 (the new hit has not sounded), the tail goes on
                            f.guardFresh = false;
                            f.prevNL = f.prevNR = 0.0;
                            f.prevVL = vl;
                            f.prevVR = vr;
                        }
                        const double need = std::min (duckGain (accL, vl, ceiling_), duckGain (accR, vr, ceiling_));
                        if (need < f.guard)
                        {
                            // At the ceiling the tail must move by the step of the sound under it plus its own step: allow
                            // that (never steeper than what already sounds), or a 0.5 ms half cosine, whichever is more.
                            auto follow = [&] (double dn, double v, double dv) {
                                const double av = std::fabs (v);
                                return av > 0.0 ? (std::fabs (dn) + f.guard * std::fabs (dv)) / av : 0.0;
                            };
                            const double step = std::max ({ guardStep, follow (accL - f.prevNL, vl, vl - f.prevVL),
                                                            follow (accR - f.prevNR, vr, vr - f.prevVR) });
                            f.guard = std::max (need, f.guard - step);
                        }
                        f.prevNL = accL;
                        f.prevNR = accR;
                        f.prevVL = vl;
                        f.prevVR = vr;
                        m = std::min (duckOf (f, t), f.guard);
                    }
                    accL += vg * m * x.l;
                    accR += vg * m * x.r;
                    if (m <= 0.0 && (f.guard <= 0.0 || static_cast<double> (t - f.duckAt) >= kEndFadeMs * 0.001 * sr_))
                        dropVoice (f);   // silent for the rest of its fade: the slot is free again
                }
                if constexpr (kStereoOut)
                {
                    outL[s] = static_cast<float> (accL);
                    outR[s] = static_cast<float> (accR);
                }
                else
                    outL[s] = static_cast<float> (0.5 * (accL + accR));   // mono take: accL == accR, so exactly accL
            }
        }
        i = end;
    }
    clock_ += n;
    eventCount_ = 0;
}

void VoiceEngine::process (float* outL, float* outR, int n) noexcept
{
    processImpl<true> (outL, outR, n);
}

void VoiceEngine::process (float* outMono, int n) noexcept
{
    processImpl<false> (outMono, nullptr, n);
}

}  // namespace bd
