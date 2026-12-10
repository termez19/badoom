// voice_reltime_ tests: the classic release by time (VoiceEngine::setRelease, PLAN 3.3). The curve mode must stay what it
// was, bit for bit; the time mode fades the whole voice over R ms with the gain 1 - curveY (u, c), the last 0.5 ms times a
// half cosine down to 0 (plan C3; a release of 0.5 ms is only the half cosine).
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

// The gain of the classic release of ms milliseconds at u = (t - r0) / rd (an independent copy of the rule, part2.html
// envShape :37-42): 1 - curveY (u, c), the last 0.5 ms also times a half cosine to 0; at 0.5 ms only the half cosine.
double gTime (double u, double c, double ms)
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

// The held level after the hold point (the loop's frozen envelope times the amplitude).
const double kHeld = kAmp * envAt (0.2);

bool sameBits (const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

// Like render(), but calls `change` at the start of the block that holds sample `at` (before its events).
std::vector<float> renderWith (VoiceEngine& eng, std::vector<Ev> evs, int total, int at, const std::function<void()>& change)
{
    constexpr int block = 64;
    std::stable_sort (evs.begin(), evs.end(), [] (const Ev& a, const Ev& b) { return a.at < b.at; });
    std::vector<float> out (static_cast<size_t> (total), 0.0f);
    size_t e = 0;
    for (int b0 = 0; b0 < total; b0 += block)
    {
        const int n = std::min (block, total - b0);
        if (at >= b0 && at < b0 + n)
            change();
        while (e < evs.size() && evs[e].at < b0 + n)
        {
            const int off = static_cast<int> (std::max<int64_t> (evs[e].at - b0, 0));
            if (evs[e].op == Op::on)
                eng.noteOn (evs[e].midi, off);
            else
                eng.noteOff (evs[e].midi, off);
            ++e;
        }
        eng.process (out.data() + b0, n);
    }
    return out;
}

struct Scenario {
    const char* name;
    GlideMode mode;
    std::vector<Ev> evs;
    int total;
};

std::vector<Scenario> scenarios()
{
    const int m0 = midiOf (0), m12 = midiOf (12);
    return {
        { "release after the hold point", GlideMode::legato, { on (0, m0), off (30000, m0) }, 45000 },
        { "key up before the hold point (tap)", GlideMode::legato, { on (0, m0), off (3000, m0) }, 62000 },
        { "key up inside the cross-fade", GlideMode::legato, { on (0, m0), off (9500, m0) }, 45000 },
        { "revive with the same key", GlideMode::legato, { on (0, m0), off (30000, m0), on (34800, m0), off (40000, m0) }, 60000 },
        { "legato glide between two keys", GlideMode::legato,
          { on (0, m0), on (12000, m12), off (20000, m12), off (30000, m0) }, 60000 },
        { "glide off, new hit cuts the old one", GlideMode::off,
          { on (0, m0), on (15000, m12), off (25000, m12), off (26000, m0) }, 60000 },
    };
}

std::vector<float> runScenario (const Scenario& sc, const std::function<void (VoiceEngine&)>& setup)
{
    Rig rig (48000.0, sc.mode, 60.0);
    rig.src.add (0);
    rig.src.add (12, 22);
    setup (rig.eng);
    return render (rig.eng, sc.evs, sc.total);
}

}  // namespace

TEST_CASE ("voice_reltime_curve_mode_is_bit_for_bit_the_same_as_no_call", "[voice]")
{
    for (const Scenario& sc : scenarios())
    {
        CAPTURE (sc.name);
        const auto ref = runScenario (sc, [] (VoiceEngine&) {});
        REQUIRE (maxAbs (ref, 0, sc.total) > 0.1);   // the scenario sounds
        // curve mode set explicitly, with other numbers (they must not matter)
        CHECK (sameBits (ref, runScenario (sc, [] (VoiceEngine& e) { e.setRelease (false, 700.0, 0.9); })));
        CHECK (sameBits (ref, runScenario (sc, [] (VoiceEngine& e) { e.setRelease (false, 0.0, -1.0); })));
        // time mode set and taken back before the first key
        CHECK (sameBits (ref, runScenario (sc, [] (VoiceEngine& e) {
            e.setRelease (true, 300.0, 0.4);
            e.setRelease (false, 300.0, 0.4);
        })));
    }
}

// Plan C3: the shortest release is 0.5 ms (was 1 ms) and it is a pure half cosine (was a corner at its end).
TEST_CASE ("voice_reltime_zero_release_is_silent_after_half_a_ms_and_has_no_click", "[voice]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        CAPTURE (sr);
        const int up = static_cast<int> (0.5 * sr);
        const double rd = 0.0005 * sr;
        const int total = up + static_cast<int> (rd) + static_cast<int> (0.1 * sr);
        auto run = [&] (double ms) {
            Rig rig (sr);
            rig.src.add (0);
            rig.eng.setRelease (true, ms, -0.3);
            auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
            CHECK (rig.src.outstanding == 0);
            CHECK_FALSE (rig.eng.active());
            return out;
        };
        const auto zero = run (0.0);
        CHECK (allFinite (zero));
        const int end = up + static_cast<int> (std::ceil (rd));   // the first sample with u >= 1
        CHECK (maxAbs (zero, end, total) == 0.0);                 // the fade ends in exact silence
        CHECK (zero[static_cast<size_t> (end - 1)] != 0.0f);      // and not earlier: it is 0.5 ms long
        CHECK (maxAbs (zero, up - static_cast<int> (0.02 * sr), up) > 0.9 * kHeld);   // it sang until the key went up
        // the shape: a pure half cosine over the 0.5 ms, curve ignored
        double worst = 0.0;
        for (int k = up - static_cast<int> (0.01 * sr); k < total; ++k)
        {
            const double g = k < up ? 1.0 : gTime ((k - up) / rd, -0.3, 0.5);
            worst = std::max (worst, std::fabs (zero[static_cast<size_t> (k)] - idealAt (k / sr) * g));
        }
        CHECK (worst < 2e-3);
        // no click: the step stays within the slope of the fade (the half cosine's steepest, pi / 2 * kHeld / rd) plus
        // the slope of the tone
        double step = 0.0;
        for (int k = up - 4; k < up + static_cast<int> (rd) + 6; ++k)
            step = std::max (step, std::fabs (double (zero[static_cast<size_t> (k + 1)]) - zero[static_cast<size_t> (k)]));
        CAPTURE (step);
        const double slope = 0.5 * kPi * kHeld / rd + 2.0 * kPi * 55.0 / sr * kHeld;
        CHECK (step <= 1.5 * slope);
        CHECK (sameBits (zero, run (0.5)));    // 0 acts as 0.5 ms
        CHECK (sameBits (zero, run (0.3)));    // and so does anything below
        CHECK (sameBits (zero, run (-5.0)));
    }
}

TEST_CASE ("voice_reltime_gain_is_continuous_at_r0_and_follows_the_curve", "[voice]")
{
    const int up = 30000;
    for (const double c : { 0.0, -0.3, 0.8, -1.0, 1.0 })
    {
        for (const double ms : { 20.0, 100.0, 400.0 })
        {
            CAPTURE (c, ms);
            const int rd = static_cast<int> (ms * 48.0);
            const int total = up + rd + 3000;
            Rig plain, rel;
            plain.src.add (0);
            rel.src.add (0);
            rel.eng.setRelease (true, ms, c);
            const auto ref = render (plain.eng, { on (0, midiOf (0)) }, total);
            const auto out = render (rel.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);

            CHECK (sameBits (std::vector<float> (ref.begin(), ref.begin() + up), std::vector<float> (out.begin(), out.begin() + up)));
            CHECK (std::fabs (out[static_cast<size_t> (up)] - ref[static_cast<size_t> (up)]) < 1e-6);   // no jump at r0
            double worst = 0.0;
            for (int k = up; k < up + rd; ++k)
                worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - ref[static_cast<size_t> (k)] * gTime ((k - up) / double (rd), c, ms)));
            CHECK (worst < 1e-6);
            CHECK (maxAbs (out, up + rd, total) == 0.0);

            // monotone: where the tone is loud the gain out / ref never goes up
            double prev = 2.0;
            double rise = 0.0;
            for (int k = up; k < up + rd; ++k)
            {
                const double r = ref[static_cast<size_t> (k)];
                if (std::fabs (r) < 0.2 * kHeld)
                    continue;
                const double g = out[static_cast<size_t> (k)] / r;
                rise = std::max (rise, g - prev);
                prev = g;
            }
            CHECK (rise < 1e-5);
            CHECK (prev < 0.5);   // and it did go down
        }
    }
    // the gain function itself: 1 at 0, 0 from 1 on, never rising
    for (const double c : { 0.0, -0.3, 0.8, -1.0, 1.0 })
    {
        for (const double ms : { 0.5, 2.0, 100.0 })
        {
            CHECK (gTime (0.0, c, ms) == 1.0);
            CHECK (gTime (1.0, c, ms) == 0.0);
            double p = 1.0;
            for (int i = 1; i <= 1000; ++i)
            {
                const double g = gTime (i / 1000.0, c, ms);
                CHECK (g <= p);
                p = g;
            }
        }
    }
}

TEST_CASE ("voice_reltime_key_up_before_the_hold_point_releases_at_once_in_time_mode", "[voice]")
{
    const double ms = 100.0, c = -0.3;
    const int rd = static_cast<int> (ms * 48.0);
    for (const int up : { 3000, 9300, 9500, 9590 })   // before the cross-fade, inside it, 10 samples before the hold point
    {
        CAPTURE (up);
        const int total = up + rd + 4000;
        {
            Rig rig;
            rig.src.add (0);
            rig.eng.setRelease (true, ms, c);
            const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
            double worst = 0.0;
            for (int k = 64; k < up + rd; ++k)
                worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * gTime ((k - up) / double (rd), c, ms)));
            CHECK (worst < 1e-3);
            CHECK (maxAbs (out, up + rd, total) == 0.0);
            CHECK_FALSE (rig.eng.active());
            CHECK (rig.src.acquired == 1);
            CHECK (rig.src.outstanding == 0);
        }
        {
            Rig rig;   // curve mode: a tap, the picture plays to its end
            rig.src.add (0);
            const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
            if (up < 9600 - 192)
            {
                CHECK (maxAbs (out, up + rd + 500, up + rd + 3000) > 0.1);
                CHECK (rig.eng.active());   // still playing the picture
            }
            else   // inside the cross-fade the curve waits for the hold point (r0 = th + 0.5 ms, 7680 samples)
            {
                CHECK (maxAbs (out, 9600 + 24 + 7680, total) == 0.0);
                CHECK (maxAbs (out, 9600, 9600 + 24) > 0.05);   // still singing
            }
        }
    }
}

TEST_CASE ("voice_reltime_long_release_crossing_the_hold_point_fades_through_the_loop", "[voice]")
{
    const double ms = 2000.0, c = 0.3;
    const int rd = 96000;
    for (const int up : { 5000, 9000, 9500, 20000 })
    {
        CAPTURE (up);
        const int total = up + rd + 3000;
        Rig rig;
        rig.src.add (0);
        rig.eng.setRelease (true, ms, c);
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
        CHECK (allFinite (out));
        double worst = 0.0;
        for (int k = 64; k < up + rd; ++k)
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * gTime ((k - up) / double (rd), c, ms)));
        CHECK (worst < 1e-3);
        CHECK (maxAbs (out, up + rd, total) == 0.0);
        CHECK_FALSE (rig.eng.active());   // the voice ended 20 ms after the fade
        CHECK (rig.src.outstanding == 0);

        // it is still alive and singing shortly before the end
        Rig again;
        again.src.add (0);
        again.eng.setRelease (true, ms, c);
        render (again.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, up + rd - 10);
        CHECK (again.eng.active());
    }
}

TEST_CASE ("voice_reltime_set_release_during_a_release_changes_nothing", "[voice]")
{
    const int up = 30000, total = 60000;
    const std::vector<Ev> evs { on (0, midiOf (0)), off (up, midiOf (0)) };
    Rig a;
    a.src.add (0);
    a.eng.setRelease (true, 300.0, -0.3);
    const auto ref = renderWith (a.eng, evs, total, -1, [] {});
    REQUIRE (maxAbs (ref, up, up + 100) > 0.1);
    for (const int at : { up + 64, up + 3000, up + 9000 })
    {
        CAPTURE (at);
        for (const int variant : { 0, 1, 2 })
        {
            Rig b;
            b.src.add (0);
            b.eng.setRelease (true, 300.0, -0.3);
            const auto out = renderWith (b.eng, evs, total, at, [&] {
                if (variant == 0)
                    b.eng.setRelease (true, 50.0, 0.9);
                else if (variant == 1)
                    b.eng.setRelease (false, 0.0, 0.0);
                else
                    b.eng.setRelease (true, 2000.0, -1.0);
            });
            CHECK (sameBits (ref, out));
        }
    }
    // the same for a curve release: the take's own curve is kept when the mode changes inside it
    Rig c0;
    c0.src.add (0);
    const auto refCurve = renderWith (c0.eng, evs, total, -1, [] {});
    Rig c1;
    c1.src.add (0);
    CHECK (sameBits (refCurve, renderWith (c1.eng, evs, total, up + 64, [&] { c1.eng.setRelease (true, 10.0, 0.0); })));
    // and the next key up does use the new numbers
    Rig d;
    d.src.add (0);
    d.eng.setRelease (true, 300.0, -0.3);
    const std::vector<Ev> two { on (0, midiOf (0)), off (up, midiOf (0)), on (50000, midiOf (0)), off (52000, midiOf (0)) };
    const auto out = renderWith (d.eng, two, 70000, 49000, [&] { d.eng.setRelease (true, 20.0, 0.0); });
    CHECK (maxAbs (out, 52000 + 960 + 2, 70000) == 0.0);   // 20 ms later it is over
    CHECK (maxAbs (out, 52000, 52500) > 0.1);
}

TEST_CASE ("voice_reltime_revive_during_a_time_release_rises_from_where_the_gain_is", "[voice]")
{
    const double ms = 200.0, c = -0.3;
    const int rd = 9600;
    const int rise = 720;   // 15 ms
    // a rise from g0 to 1 the way the engine reads it: 32 cosine points, linear between them
    auto riseGain = [&] (double g0, int k) {
        if (k >= rise)
            return 1.0;
        const double x = k / double (rise) * 31.0;
        const int i = static_cast<int> (x);
        auto pt = [&] (int j) { return g0 + (1.0 - g0) * (0.5 - 0.5 * std::cos (kPi * j / 31.0)); };
        return pt (i) + (x - i) * (pt (i + 1) - pt (i));
    };

    SECTION ("after the hold point")
    {
        const int up = 30000, again = 34000, total = 60000;
        Rig rig;
        rig.src.add (0);
        rig.eng.setRelease (true, ms, c);
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (again, midiOf (0)) }, total);
        CHECK (rig.src.acquired == 1);   // no new hit
        const double g0 = gTime ((again - up) / double (rd), c, ms);
        REQUIRE (g0 > 0.2);
        REQUIRE (g0 < 0.9);
        double worst = 0.0;
        for (int k = 64; k < total; ++k)
        {
            const double g = k < up ? 1.0 : (k < again ? gTime ((k - up) / double (rd), c, ms) : riseGain (g0, k - again));
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * g));
        }
        CHECK (worst < 1e-3);
        double step = 0.0;   // no jump anywhere after the hold point (the tone's own slope is 0.0032, the rise adds 0.0006)
        for (int k = 10000; k < total - 1; ++k)
            step = std::max (step, std::fabs (double (out[static_cast<size_t> (k + 1)]) - out[static_cast<size_t> (k)]));
        CHECK (step < 0.006);
        CHECK (rig.eng.active());   // the key is down, the voice sings on
    }
    SECTION ("before the hold point")
    {
        const int up = 3000, again = 5000, total = 30000;
        Rig rig;
        rig.src.add (0);
        rig.eng.setRelease (true, 2000.0, c);   // a long one: the whole voice is still fading at the re-press
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (again, midiOf (0)) }, total);
        CHECK (rig.src.acquired == 1);
        const double g0 = gTime ((again - up) / 96000.0, c, 2000.0);
        double worst = 0.0;
        for (int k = 64; k < total; ++k)
        {
            const double g = k < up ? 1.0 : (k < again ? gTime ((k - up) / 96000.0, c, 2000.0) : riseGain (g0, k - again));
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * g));
        }
        CHECK (worst < 1e-3);
    }
    SECTION ("a re-press during the rise itself")
    {
        // up, press (rise starts), up again 100 samples later, press again 300 samples later: the second rise starts
        // from the first rise's gain at that moment, nothing jumps
        const int up = 30000, a1 = 34000, up2 = a1 + 100, a2 = a1 + 300, total = 60000;
        Rig rig;
        rig.src.add (0);
        rig.eng.setRelease (true, ms, c);
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (a1, midiOf (0)), off (up2, midiOf (0)),
                                            on (a2, midiOf (0)) }, total);
        const double g1 = gTime ((a1 - up) / double (rd), c, ms);
        const double g2 = riseGain (g1, a2 - a1);   // where the first rise had got to
        double worst = 0.0;
        for (int k = 64; k < total; ++k)
        {
            double g = 1.0;
            if (k >= up && k < a1)
                g = gTime ((k - up) / double (rd), c, ms);
            else if (k >= a1 && k < a2)
                g = riseGain (g1, k - a1);   // the release after up2 starts only when the rise is over (a1 + 720)
            else if (k >= a2)
                g = riseGain (g2, k - a2);
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * g));
        }
        CHECK (worst < 1e-3);
        CHECK (rig.src.acquired == 1);
    }
}

TEST_CASE ("voice_reltime_trigger_style_ignores_the_release_bit_for_bit", "[voice]")
{
    const int hit = 1000, total = 20000 + kOLen + 3000;
    const std::vector<Ev> evs { on (hit, midiOf (0)), off (hit + 480, midiOf (0)), on (20000, midiOf (7)), off (20100, midiOf (7)) };
    auto run = [&] (const std::function<void (VoiceEngine&)>& setup) {
        Rig rig (48000.0, GlideMode::always, 100.0);
        rig.src.add (0);
        rig.src.add (7, 9);
        rig.eng.setPlayStyle (PlayStyle::trigger);
        setup (rig.eng);
        auto out = render (rig.eng, evs, total);
        CHECK (rig.src.outstanding == 0);
        return out;
    };
    const auto ref = run ([] (VoiceEngine&) {});
    REQUIRE (maxAbs (ref, hit, hit + 5000) > 0.1);
    CHECK (sameBits (ref, run ([] (VoiceEngine& e) { e.setRelease (true, 5.0, 0.5); })));
    CHECK (sameBits (ref, run ([] (VoiceEngine& e) { e.setRelease (true, 0.0, -1.0); })));
    CHECK (sameBits (ref, run ([] (VoiceEngine& e) { e.setRelease (false, 100.0, 0.0); })));
}

TEST_CASE ("voice_reltime_host_rates_keep_the_time", "[voice]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        CAPTURE (sr);
        const double ms = 150.0, c = -0.3;
        for (const double upSec : { 0.1, 0.5 })   // before and after the hold point (0.2 s)
        {
            CAPTURE (upSec);
            const int up = static_cast<int> (upSec * sr);
            const double rd = ms * 0.001 * sr;
            const int total = up + static_cast<int> (rd) + static_cast<int> (0.1 * sr);
            Rig rig (sr);
            rig.src.add (0);
            rig.eng.setRelease (true, ms, c);
            const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
            CHECK (allFinite (out));
            double worst = 0.0;
            for (int k = 64; k < total; ++k)
            {
                const double g = k < up ? 1.0 : gTime ((k - up) / rd, c, ms);
                worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / sr) * g));
            }
            CHECK (worst < 2e-3);
            CHECK (maxAbs (out, up + static_cast<int> (rd) + 1, total) == 0.0);
            CHECK_FALSE (rig.eng.active());
        }
    }
}

TEST_CASE ("voice_reltime_silent_held_part_stays_finite_and_silent_after_the_hold_point", "[voice]")
{
    // S = 0: the held part (h after th) and the rel curve are all zeros
    auto silentRig = [] (Rig& rig) {
        const NoteTake* t = rig.src.add (0);
        auto* m = const_cast<NoteTake*> (t);
        for (int i = kThIdx; i < static_cast<int> (m->h.size()); ++i)
            m->h[static_cast<size_t> (i)] = 0.0f;
        std::fill (m->rel.begin(), m->rel.end(), 0.0f);
    };
    for (const bool timeMode : { false, true })
    {
        for (const int up : { 3000, 9500, 20000, 30000 })
        {
            CAPTURE (timeMode, up);
            Rig rig;
            silentRig (rig);
            rig.eng.setRelease (timeMode, 100.0, -0.3);
            const int total = 60000;
            const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
            CHECK (allFinite (out));
            if (timeMode || up >= kThIdx - 192)
                CHECK (maxAbs (out, kThIdx, total) == 0.0);   // held part silent after th (time mode, or a release after th)
            CHECK (maxAbs (out, 0, kThIdx) > 0.1);              // the attack part before th is there
        }
    }
    // never released: the same silence after th, no NaN
    Rig held;
    silentRig (held);
    held.eng.setRelease (true, 100.0, -0.3);
    const auto out = render (held.eng, { on (0, midiOf (0)) }, 40000);
    CHECK (allFinite (out));
    CHECK (maxAbs (out, kThIdx, 40000) == 0.0);
}
