// voice_ends_ tests (plan C3): every end of a sound has no click. A key up anywhere (inside the attack, inside a middle
// segment, on the sustain), with releases of 0.5, 5 and 100 ms, the trigger release from the sustain dot, and a cut (all
// sound off, a new hit): the step between two samples stays within 1.5 * (the slope of the envelope + the slope of the
// tone), the end is exact silence and stays so. At 44.1, 48 and 96 kHz.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include "core/dsp/curves.h"
#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

constexpr double kTa = 0.01;    // attack: 0 -> 0.9 in 10 ms
constexpr double kTh = 0.2;     // the hold point (makeTake's th)
constexpr double kSus = 0.5;    // the sustain level
constexpr double kFreq = 55.0;  // freqOf (11)
constexpr double kC = -0.3;

// The envelope of the test take: a smooth attack, a middle segment down to the sustain level at th, then held.
double envE (double t)
{
    if (t <= 0.0)
        return 0.0;
    if (t < kTa)
    {
        const double s = std::sin (0.5 * kPi * t / kTa);
        return 0.9 * s * s;
    }
    if (t < kTh)
        return 0.9 - (0.9 - kSus) * (0.5 - 0.5 * std::cos (kPi * (t - kTa) / (kTh - kTa)));
    return kSus;
}

// o after th (only a plain tap plays it): from the sustain level down to 0 at 1.2 s.
double envO (double t)
{
    if (t <= kTh)
        return envE (t);
    return kSus * (0.5 + 0.5 * std::cos (kPi * std::min (1.0, (t - kTh) / (1.2 - kTh))));
}

double tone (double t) { return std::sin (2.0 * kPi * kFreq * t + kPhase0); }

// The standard take with the envelope above: o and h equal before th, h frozen at the sustain level after it.
void addShaped (VoiceTestSource& src)
{
    auto* m = const_cast<NoteTake*> (src.add (0));
    for (int i = 0; i < kOLen; ++i)
        m->o[static_cast<size_t> (i)] = static_cast<float> (envO (i / kBufSr) * tone (i / kBufSr));
    for (int i = 0; i < kS1; ++i)
        m->h[static_cast<size_t> (i)] = i < kThIdx ? m->o[static_cast<size_t> (i)] : static_cast<float> (kSus * tone (i / kBufSr));
}

// The time release gain (independent copy of part2.html envShape :37-42): 1 - curveY, the last 0.5 ms times a half
// cosine to 0; a release of 0.5 ms is only the half cosine.
double relGain (double u, double c, double ms)
{
    if (u >= 1.0)
        return 0.0;
    const double uu = std::max (u, 0.0);
    const double rem = 1.0 - uu;
    const bool pure = ms <= 0.5;
    const double fn = pure ? 1.0 : 0.5 / ms;
    const double g = pure ? 1.0 : 1.0 - dsp::curveY (uu, c);
    return rem >= fn ? g : g * (0.5 - 0.5 * std::cos (kPi * rem / fn));
}

// The kill fade: a half cosine from 1 to 0 over 5 ms.
double killGain (double u) { return u >= 1.0 ? 0.0 : 0.5 + 0.5 * std::cos (kPi * std::max (u, 0.0)); }

// The first sample k at or after `from` with (k - from) / len >= 1, computed the way the engine does.
int firstEnd (int from, double len)
{
    int k = from;
    while ((k - from) / len < 1.0)
        ++k;
    return k;
}

// The sample at which the voice reaches the hold point (renderVoice: the first t with p >= thPos - 1e-6).
int thCrossOf (double sr)
{
    const double step = kBufSr / sr;
    double p = 0.0;
    for (int k = 0;; ++k)
    {
        if (p >= kThIdx - 1e-6)
            return k;
        p += step;
    }
}

struct Ends {
    double shape = 0.0;   // worst |out - E * tone|
    double step = 0.0;    // worst |x[k+1] - x[k]|
    double bound = 0.0;   // 1.5 * (envelope slope + tone slope)
};

// E (k): the expected envelope at host sample k (the tone is tone (k / sr), no glide). Checks [from, to).
Ends measure (const std::vector<float>& out, double sr, int from, int to, const std::function<double (int)>& E)
{
    Ends r;
    double envSlope = 0.0, envMax = 0.0;
    for (int k = from; k < to; ++k)
    {
        const double e0 = E (k), e1 = E (k + 1);
        envSlope = std::max (envSlope, std::fabs (e1 - e0));
        envMax = std::max (envMax, e0);
        r.shape = std::max (r.shape, std::fabs (out[static_cast<size_t> (k)] - e0 * tone (k / sr)));
        r.step = std::max (r.step, std::fabs (double (out[static_cast<size_t> (k + 1)]) - out[static_cast<size_t> (k)]));
    }
    r.bound = 1.5 * (envSlope + envMax * 2.0 * kPi * kFreq / sr);
    return r;
}

bool sameBits (const std::vector<float>& a, const std::vector<float>& b, int n)
{
    return std::memcmp (a.data(), b.data(), static_cast<size_t> (n) * sizeof (float)) == 0;
}

}  // namespace

TEST_CASE ("voice_ends_key_up_anywhere_has_no_click_and_ends_in_exact_silence", "[voice]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double upSec : { 0.004, 0.1, 0.3 })   // inside the attack, inside the middle segment, on the sustain
            for (const double ms : { 0.5, 5.0, 100.0 })
            {
                CAPTURE (sr, upSec, ms);
                const int up = static_cast<int> (upSec * sr);
                const double rd = ms * 0.001 * sr;
                const int end = firstEnd (up, rd);
                const int total = end + static_cast<int> (0.05 * sr);
                Rig rig (sr);
                addShaped (rig.src);
                rig.eng.setRelease (true, ms, kC);
                const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
                CHECK (allFinite (out));

                auto E = [&] (int k) {
                    const double g = k < up ? 1.0 : relGain ((k - up) / rd, kC, ms);
                    return envE (std::min (k / sr, kTh)) * g;
                };
                const int from = std::max (64, up - static_cast<int> (0.01 * sr));
                const Ends r = measure (out, sr, from, total - 1, E);
                CAPTURE (r.shape, r.step, r.bound);
                CHECK (r.shape < 2e-3);        // it is the drawn level times the release gain
                CHECK (r.step <= r.bound);     // no click
                CHECK (out[static_cast<size_t> (end)] == 0.0f);   // the last sample of the fade is exactly 0
                CHECK (maxAbs (out, end, total) == 0.0);           // and it stays 0
                CHECK (maxAbs (out, up - static_cast<int> (0.002 * sr), up) > 0.05);   // it sang before the key went up
                CHECK_FALSE (rig.eng.active());
                CHECK (rig.src.outstanding == 0);
            }
}

TEST_CASE ("voice_ends_trigger_release_starts_at_the_sustain_dot", "[voice]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int th = thCrossOf (sr);
        // the last sample where the hit still plays only o (before the 4 ms cross-fade into the hold loop)
        int pure = 0;
        {
            const double step = kBufSr / sr;
            double p = 0.0;
            while ((kThIdx - p) / 192.0 >= 1.0)
            {
                p += step;
                ++pure;
            }
        }
        for (const double ms : { 0.5, 5.0, 100.0 })
        {
            CAPTURE (sr, ms);
            const double rd = ms * 0.001 * sr;
            const int end = firstEnd (th, rd);
            const int total = end + static_cast<int> (0.05 * sr);
            auto run = [&] (bool trigRel, bool withOff) {
                Rig rig (sr);
                addShaped (rig.src);
                rig.eng.setPlayStyle (PlayStyle::trigger);
                rig.eng.setRelease (true, ms, kC);
                rig.eng.setTriggerRelease (trigRel);
                std::vector<Ev> evs { on (0, midiOf (0)) };
                if (withOff)
                    evs.push_back (off (static_cast<int> (0.05 * sr), midiOf (0)));   // ignored
                auto out = render (rig.eng, evs, total);
                if (trigRel)
                {
                    CHECK_FALSE (rig.eng.active());   // the voice is over 20 ms after the release
                    CHECK (rig.src.outstanding == 0);
                }
                return out;
            };
            const auto out = run (true, false);
            const auto tap = run (false, false);
            CHECK (allFinite (out));
            CHECK (sameBits (out, run (true, true), total));   // note-off changes nothing
            CHECK (sameBits (out, tap, pure));                 // up to the cross-fade: the plain tap, bit for bit
            CHECK (maxAbs (tap, end + 10, total) > 0.05);      // the plain tap sings on there

            auto E = [&] (int k) {
                const double g = k < th ? 1.0 : relGain ((k - th) / rd, kC, ms);
                return envE (std::min (k / sr, kTh)) * g;
            };
            const Ends r = measure (out, sr, 64, total - 1, E);
            CAPTURE (r.shape, r.step, r.bound);
            CHECK (r.shape < 2e-3);
            CHECK (r.step <= r.bound);
            CHECK (out[static_cast<size_t> (end)] == 0.0f);   // after th + r: exact silence
            CHECK (maxAbs (out, end, total) == 0.0);
            CHECK (maxAbs (out, th - static_cast<int> (0.002 * sr), th) > 0.05);
        }
    }
}

TEST_CASE ("voice_ends_trigger_release_off_by_default_keeps_the_whole_take", "[voice]")
{
    Rig a, b;
    addShaped (a.src);
    addShaped (b.src);
    a.eng.setPlayStyle (PlayStyle::trigger);
    b.eng.setPlayStyle (PlayStyle::trigger);
    b.eng.setRelease (true, 5.0, 0.0);
    b.eng.setTriggerRelease (true);
    b.eng.setTriggerRelease (false);
    const int total = kOLen + 2000;
    const auto ra = render (a.eng, { on (0, midiOf (0)) }, total);
    const auto rb = render (b.eng, { on (0, midiOf (0)) }, total);
    CHECK (sameBits (ra, rb, total));
    CHECK (maxAbs (ra, 20000, 30000) > 0.05);   // the drawn tail after th plays
}

TEST_CASE ("voice_ends_cut_is_a_half_cosine_to_exact_silence", "[voice]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double atSec : { 0.004, 0.1, 0.3 })
        {
            CAPTURE (sr, atSec);
            const int at = static_cast<int> (atSec * sr);
            const double len = 0.005 * sr;
            const int end = firstEnd (at, len);
            const int total = end + static_cast<int> (0.05 * sr);
            {
                Rig rig (sr);   // all sound off
                addShaped (rig.src);
                std::vector<Ev> evs { on (0, midiOf (0)), { at, Op::soundOff, 0 } };
                const auto out = render (rig.eng, evs, total);
                auto E = [&] (int k) { return envE (std::min (k / sr, kTh)) * (k < at ? 1.0 : killGain ((k - at) / len)); };
                const Ends r = measure (out, sr, std::max (64, at - static_cast<int> (0.01 * sr)), total - 1, E);
                CAPTURE (r.shape, r.step, r.bound);
                CHECK (r.shape < 2e-3);
                CHECK (r.step <= r.bound);
                CHECK (out[static_cast<size_t> (end)] == 0.0f);
                CHECK (maxAbs (out, end, total) == 0.0);
                CHECK_FALSE (rig.eng.active());
                CHECK (rig.src.outstanding == 0);
            }
            {
                // a new hit cuts the old one (glide off): the old part is the half cosine, the new one starts untouched
                Rig rig (sr, GlideMode::off, 0.0), solo (sr, GlideMode::off, 0.0);
                addShaped (rig.src);
                addShaped (solo.src);
                const auto out = render (rig.eng, { on (0, midiOf (0)), on (at, midiOf (0)) }, total);
                const auto alone = render (solo.eng, { on (at, midiOf (0)) }, total);
                double shape = 0.0;
                for (int k = at; k < total; ++k)
                {
                    const double old = static_cast<double> (out[static_cast<size_t> (k)]) - alone[static_cast<size_t> (k)];
                    shape = std::max (shape, std::fabs (old - envE (std::min (k / sr, kTh)) * tone (k / sr) * killGain ((k - at) / len)));
                }
                CAPTURE (shape);
                CHECK (shape < 2e-3);
                CHECK (maxAbsDiff (out, alone, end, total) == 0.0);   // after the fade only the new hit
                auto E = [&] (int k) {
                    const double o = envE (std::min (k / sr, kTh)) * (k < at ? 1.0 : killGain ((k - at) / len));
                    return o + (k < at ? 0.0 : envE (std::min ((k - at) / sr, kTh)));
                };
                const Ends r = measure (out, sr, std::max (64, at - static_cast<int> (0.01 * sr)), end + 10, E);
                CAPTURE (r.step, r.bound);
                CHECK (r.step <= r.bound);
            }
        }
}
