// Helpers for the voice_ tests: a synthetic NoteTake, a TakeSource over a fixed table, an event renderer and
// a few measuring functions. Everything lives in bd::test::voice (W3-D keeps its own fake in an anonymous namespace).
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/sound_spec.h"
#include "core/take.h"
#include "core/take_source.h"
#include "core/voice/glide.h"
#include "core/voice/voice_engine.h"

namespace bd::test::voice {

// Every knob of the master on (the take_cache_ and render_bits_ tests share it).
inline void masterAllOn (SoundSpec& s)
{
    s.master.filter.amount = 0.3;
    s.master.filter.res = 0.5;
    s.master.filter.slope = 24;
    s.master.wide.amount = 1;
    s.master.out.push = 0.8;
    s.master.out.mode = bd::master::MasterSettings::Mode::both;
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kBufSr = 48000.0;
constexpr int kThIdx = 9600;        // th = 200 ms in 48 kHz samples
constexpr int kS0 = 9984;           // loop start in h
constexpr int kS1 = 19584;          // loop end in h (9600 samples = whole periods)
constexpr int kOLen = 57600;        // o = 1.2 s
constexpr int kRelPoints = 641;     // 160 ms every 0.25 ms
constexpr double kRelDur = 0.16;
constexpr double kPhase0 = 0.02;    // the first sample is small but not 0 (a big first step would ring in the interpolator)
constexpr double kAmp = 0.8;

// The envelope of o (seconds), 0 at 1.2 s.
inline double envAt (double t) { return std::exp (-3.0 * t) * (1.0 - t / 1.2); }

inline double freqOf (int periods) { return 5.0 * periods; }   // Hz; 9600 samples hold `periods` whole periods

// The sound as a function of the position in the take (seconds): o up to the hold point, then the loop's frozen
// envelope. This is what o and h both are before the hold point, and what the loop is after it.
inline double idealAt (double sec, int periods = 11)
{
    const double te = std::min (sec, 0.2);
    return kAmp * envAt (te) * std::sin (2.0 * kPi * freqOf (periods) * sec + kPhase0);
}

// o: 1.2 s sine with a decaying envelope. h: the same, frozen at th = 200 ms, with the exact loop s0..s1.
// rel: a 160 ms cosine fade sampled per 0.25 ms (linearRel: a straight line, steep enough to time the release to a sample).
inline std::unique_ptr<NoteTake> makeTake (int semi = 0, int periods = 11, bool linearRel = false)
{
    auto t = std::make_unique<NoteTake>();
    t->semi = semi;
    t->th = 200.0;
    t->len = 1200.0;
    t->relDur = kRelDur;
    t->fh = freqOf (periods);
    t->err = 0.0;
    t->s0 = kS0;
    t->s1 = kS1;
    t->k = periods;
    t->generation = 1;
    t->o.resize (static_cast<size_t> (kOLen));
    t->h.resize (static_cast<size_t> (kS1));
    const double f = freqOf (periods);
    for (int i = 0; i < kOLen; ++i)
        t->o[static_cast<size_t> (i)] = static_cast<float> (kAmp * envAt (i / kBufSr) * std::sin (2.0 * kPi * f * i / kBufSr + kPhase0));
    for (int i = 0; i < kS1; ++i)
    {
        t->h[static_cast<size_t> (i)] = i < kThIdx
                                           ? t->o[static_cast<size_t> (i)]
                                           : static_cast<float> (kAmp * envAt (kThIdx / kBufSr) * std::sin (2.0 * kPi * f * i / kBufSr + kPhase0));
    }
    t->rel.resize (static_cast<size_t> (kRelPoints));
    for (int i = 0; i < kRelPoints; ++i)
        t->rel[static_cast<size_t> (i)] = static_cast<float> (linearRel ? 1.0 - double (i) / (kRelPoints - 1)
                                                                         : 0.5 + 0.5 * std::cos (kPi * i / (kRelPoints - 1)));
    return t;
}

// rel at u in 0..1 the way setValueCurveAtTime reads it (an independent copy of the rule).
inline double relValue (const NoteTake& t, double u)
{
    const double x = std::clamp (u, 0.0, 1.0) * (static_cast<double> (t.rel.size()) - 1.0);
    const size_t i = static_cast<size_t> (x);
    if (i + 1 >= t.rel.size())
        return t.rel.back();
    const double f = x - static_cast<double> (i);
    return t.rel[i] + f * (t.rel[i + 1] - t.rel[i]);
}

// TakeSource over a fixed table indexed by midi note (semi + 33). Counts what the voice acquires and releases.
class VoiceTestSource final : public TakeSource {
public:
    bool fallback = false;   // a missing note is answered with the nearest take within 12 semitones, rateCorr set

    const NoteTake* add (int semi, int periods = 11, bool linearRel = false)
    {
        storage_.push_back (makeTake (semi, periods, linearRel));
        const int midi = semi + VoiceEngine::kRootNote;
        table_[static_cast<size_t> (midi)] = storage_.back().get();
        return storage_.back().get();
    }

    const NoteTake* take (int semi) const { return table_[static_cast<size_t> (semi + VoiceEngine::kRootNote)]; }

    const NoteTake* acquire (int semi, double& rateCorr) noexcept override
    {
        rateCorr = 1.0;
        const NoteTake* t = at (semi);
        if (t == nullptr && fallback)
        {
            int best = 1000;
            for (int d = 0; d <= 12 && t == nullptr; ++d)
            {
                for (const int s : { semi - d, semi + d })
                {
                    if ((t = at (s)) != nullptr)
                    {
                        best = s;
                        break;
                    }
                }
            }
            if (t != nullptr)
                rateCorr = std::pow (2.0, (semi - best) / 12.0);
        }
        if (t == nullptr)
            return nullptr;
        const_cast<NoteTake*> (t)->users.fetch_add (1);
        ++acquired;
        const int now = ++outstanding;
        peak = std::max (peak, now);
        return t;
    }

    void release (const NoteTake* t) noexcept override
    {
        const_cast<NoteTake*> (t)->users.fetch_sub (1);
        ++released;
        --outstanding;
    }

    void request (int semi) noexcept override
    {
        if (requestCount < static_cast<int> (requests.size()))
            requests[static_cast<size_t> (requestCount)] = semi;
        ++requestCount;
    }

    int acquired = 0;
    int released = 0;
    int outstanding = 0;
    int peak = 0;
    int requestCount = 0;
    std::array<int, 1024> requests {};

private:
    const NoteTake* at (int semi) const
    {
        const int midi = semi + VoiceEngine::kRootNote;
        return (midi >= 0 && midi < 128) ? table_[static_cast<size_t> (midi)] : nullptr;
    }

    std::vector<std::unique_ptr<NoteTake>> storage_;
    std::array<const NoteTake*, 128> table_ {};
};

// Engine plus source, wired. The engine gives its takes back before the source goes away.
struct Rig {
    VoiceTestSource src;
    VoiceEngine eng;
    double sr;

    explicit Rig (double hostSr = 48000.0, GlideMode mode = GlideMode::legato, double glideMs = 90.0)
        : sr (hostSr)
    {
        eng.prepare (hostSr, 512);
        eng.setSource (&src);
        eng.setGlide (mode, glideMs);
    }
    ~Rig() { eng.setSource (nullptr); }
};

enum class Op { on, off, allOff, soundOff };
struct Ev {
    int64_t at;      // host sample
    Op op;
    int midi = 0;
};

inline Ev on (int64_t at, int midi) { return { at, Op::on, midi }; }
inline Ev off (int64_t at, int midi) { return { at, Op::off, midi }; }
inline int midiOf (int semi) { return semi + VoiceEngine::kRootNote; }

// Renders `total` samples in blocks, every event goes in as an offset inside its block.
inline std::vector<float> render (VoiceEngine& eng, std::vector<Ev> evs, int total, int block = 64)
{
    std::stable_sort (evs.begin(), evs.end(), [] (const Ev& a, const Ev& b) { return a.at < b.at; });
    std::vector<float> out (static_cast<size_t> (total), 0.0f);
    size_t e = 0;
    for (int b0 = 0; b0 < total; b0 += block)
    {
        const int n = std::min (block, total - b0);
        while (e < evs.size() && evs[e].at < b0 + n)
        {
            const int off = static_cast<int> (std::max<int64_t> (evs[e].at - b0, 0));
            switch (evs[e].op)
            {
                case Op::on: eng.noteOn (evs[e].midi, off); break;
                case Op::off: eng.noteOff (evs[e].midi, off); break;
                case Op::allOff: eng.allNotesOff (off); break;
                case Op::soundOff: eng.allSoundOff (off); break;
            }
            ++e;
        }
        eng.process (out.data() + b0, n);
    }
    return out;
}

inline double maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b, int from, int to)
{
    double m = 0.0;
    for (int i = from; i < to; ++i)
        m = std::max (m, std::fabs (static_cast<double> (a[static_cast<size_t> (i)]) - b[static_cast<size_t> (i)]));
    return m;
}

inline double maxAbs (const std::vector<float>& a, int from, int to)
{
    double m = 0.0;
    for (int i = from; i < to; ++i)
        m = std::max (m, std::fabs (static_cast<double> (a[static_cast<size_t> (i)])));
    return m;
}

inline bool allFinite (const std::vector<float>& a)
{
    for (const float v : a)
        if (! std::isfinite (v))
            return false;
    return true;
}

// Frequency from the up-going zero crossings (linear between samples) in [from, to). 0 if fewer than 3.
inline double crossingFreq (const std::vector<float>& x, double sr, int from, int to)
{
    double first = -1.0, lastT = -1.0;
    int count = 0;
    for (int i = std::max (from, 0); i + 1 < to && i + 1 < static_cast<int> (x.size()); ++i)
    {
        const double a = x[static_cast<size_t> (i)], b = x[static_cast<size_t> (i + 1)];
        if (a < 0.0 && b >= 0.0)
        {
            const double t = i + (-a) / (b - a);
            if (count == 0)
                first = t;
            lastT = t;
            ++count;
        }
    }
    return count >= 3 ? (count - 1) * sr / (lastT - first) : 0.0;
}

// Position (48 kHz samples) of a voice that starts at t = 0 and follows these slides, per host sample, by
// fine integration of segRate. segs are in host samples, ascending t0; a segment's `a` is ignored for all but
// the first (it starts where the previous one is). Returns positions at sample 0..n-1.
inline std::vector<double> positions (double hostSr, std::vector<GlideSeg> segs, int n)
{
    std::vector<double> p (static_cast<size_t> (n), 0.0);
    const double scale = kBufSr / hostSr;
    double pos = 0.0;
    size_t si = 0;
    for (int k = 0; k < n; ++k)
    {
        p[static_cast<size_t> (k)] = pos;
        const int sub = 8;
        double acc = 0.0;
        for (int j = 0; j < sub; ++j)
        {
            const double t = k + (j + 0.5) / sub;
            while (si + 1 < segs.size() && t >= segs[si + 1].t0)
                ++si;
            acc += segRate (segs[si], t);
        }
        pos += acc / sub * scale;
    }
    return p;
}

}  // namespace bd::test::voice
