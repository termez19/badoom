// voice_ tests, part 2: glide modes, key rules, revive, play style trigger.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

constexpr int kRd = 7680;   // the release curve in host samples at 48 kHz

double worstVsIdeal (const std::vector<float>& out, const std::vector<double>& pos, int from, int to, int periods = 11, int shift = 0)
{
    double w = 0.0;
    for (int k = from; k < to; ++k)
        w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (pos[static_cast<size_t> (k - shift)] / kBufSr, periods)));
    return w;
}

// The same against the whole o take (a trigger hit has no hold loop: the envelope goes on decaying past the hold point).
double worstVsOneShot (const std::vector<float>& out, const std::vector<double>& pos, int from, int to, int periods, int shift)
{
    double w = 0.0;
    for (int k = from; k < to; ++k)
    {
        const double sec = pos[static_cast<size_t> (k - shift)] / kBufSr;
        w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - kAmp * envAt (sec) * std::sin (2.0 * kPi * freqOf (periods) * sec + kPhase0)));
    }
    return w;
}

}  // namespace

TEST_CASE ("voice_legato_glide_slides_without_a_new_hit", "[voice]")
{
    const int t0 = 24000, total = 60000;
    for (const double ms : { 100.0, 0.0 })
    {
        CAPTURE (ms);
        Rig rig (48000.0, GlideMode::legato, ms);
        rig.src.add (0);
        rig.src.add (12, 22);
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (t0, midiOf (12)) }, total);
        CHECK (rig.src.acquired == 1);   // no restart, the same takes

        const auto pos = positions (48000.0, { { 0, 1, 1, 0 }, { double (t0), 1, 2, ms * 48.0 } }, total);
        CHECK (worstVsIdeal (out, pos, 64, total) < 1e-3);

        CHECK (std::fabs (crossingFreq (out, 48000.0, t0 - 4000, t0) / 55.0 - 1.0) < 0.01);
        const int done = t0 + static_cast<int> (ms * 48.0);
        CHECK (std::fabs (crossingFreq (out, 48000.0, done + 200, done + 6000) / 110.0 - 1.0) < 0.01);   // the target in glideMs
        if (ms > 0.0)
            CHECK (std::fabs (crossingFreq (out, 48000.0, t0 + 400, t0 + 2000) / 110.0 - 1.0) > 0.05);   // not there half way
    }
}

TEST_CASE ("voice_glide_off_strikes_a_new_hit_and_fades_the_old", "[voice]")
{
    const int t1 = 20000;
    Rig a (48000.0, GlideMode::off, 100.0), b (48000.0, GlideMode::off, 100.0);
    a.src.add (0);
    b.src.add (0);
    const NoteTake* n12 = b.src.add (12, 22);
    const auto alone = render (a.eng, { on (0, midiOf (0)) }, 40000);
    const auto out = render (b.eng, { on (0, midiOf (0)), on (t1, midiOf (12)) }, 40000);

    CHECK (maxAbsDiff (out, alone, 0, t1) == 0.0);
    double worst = 0.0;
    for (int k = t1; k < t1 + 240; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - (alone[static_cast<size_t> (k)] * (0.5 + 0.5 * std::cos (kPi * (k - t1) / 240.0)) + n12->o[static_cast<size_t> (k - t1)])));
    CHECK (worst < 1e-6);   // the old one fades 5 ms (a half cosine, plan C3), the new one is at full from the event sample
    int bad = 0;
    for (int k = t1 + 240; k < t1 + kThIdx - 200; ++k)
        bad += out[static_cast<size_t> (k)] != n12->o[static_cast<size_t> (k - t1)];
    CHECK (bad == 0);   // its own pitch, nothing of the old
    CHECK (b.src.acquired == 2);
    CHECK (b.src.peak <= 2);
}

TEST_CASE ("voice_glide_always_starts_from_the_previous_pitch", "[voice]")
{
    const int t1 = 20000, total = 50000;
    const double ms = 300.0;
    Rig a (48000.0, GlideMode::always, ms), b (48000.0, GlideMode::always, ms);
    a.src.add (0);
    b.src.add (0);
    b.src.add (12, 22);
    const auto alone = render (a.eng, { on (0, midiOf (0)) }, total);
    const auto out = render (b.eng, { on (0, midiOf (0)), on (t1, midiOf (12)) }, total);
    CHECK (maxAbsDiff (out, alone, 0, t1) == 0.0);

    // the new note starts 12 semitones below itself (the old note's pitch): rate 1/2, then slides to its own
    const auto pos = positions (48000.0, { { 0, 0.5, 1, ms * 48.0 } }, total - t1);
    double worst = 0.0;
    for (int k = t1 + 48; k < t1 + 240; ++k)   // (the first samples ring a little in the interpolator: o starts with a step)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - (alone[static_cast<size_t> (k)] * (0.5 + 0.5 * std::cos (kPi * (k - t1) / 240.0)) + idealAt (pos[static_cast<size_t> (k - t1)] / kBufSr, 22))));
    CHECK (worst < 2e-3);
    CHECK (worstVsIdeal (out, pos, t1 + 240, total, 22, t1) < 2e-3);
    const int done = t1 + static_cast<int> (ms * 48.0);
    CHECK (std::fabs (crossingFreq (out, 48000.0, done + 200, done + 6000) / 110.0 - 1.0) < 0.01);   // ends on its own pitch
    CHECK (std::fabs (crossingFreq (out, 48000.0, t1 + 240, t1 + 6000) - 60.0) < 8.0);                 // began on the old one (55 Hz, rising)
}

TEST_CASE ("voice_glide_always_chains_from_a_slide_in_progress_and_from_a_dead_voice", "[voice]")
{
    const double ms = 200.0, d = ms * 48.0;
    {   // B slides from 0.5; C hits 50 ms into the slide and starts from where B is
        const int tB = 10000, tC = tB + 2400, total = 40000;
        Rig rig (48000.0, GlideMode::always, ms);
        rig.src.add (0);
        rig.src.add (12, 22);
        rig.src.add (5, 11);   // semi 5 takes the 55 Hz shape too
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (tB, midiOf (12)), on (tC, midiOf (5)) }, total);
        const double rateB = segRate ({ double (tB), 0.5, 1, d }, tC);
        const double from = 12.0 + 12.0 * std::log2 (rateB);
        const double m0 = std::clamp (std::pow (2.0, (from - 5.0) / 12.0), 0.125, 8.0);
        const auto pos = positions (48000.0, { { 0, m0, 1, d } }, total - tC);
        CHECK (worstVsIdeal (out, pos, tC + 240, total, 11, tC) < 2e-3);
    }
    {   // the old note ended long ago: its last pitch is still the start (rate 1/2 for a note 12 above)
        Rig rig (48000.0, GlideMode::always, ms);
        rig.src.add (0);
        rig.src.add (12, 22);
        const int tB = 70000, total = 90000;
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (1000, midiOf (0)), on (tB, midiOf (12)) }, total);
        CHECK (maxAbs (out, 60000, tB) == 0.0);
        const auto pos = positions (48000.0, { { 0, 0.5, 1, d } }, total - tB);
        CHECK (worstVsIdeal (out, pos, tB + 48, total, 22, tB) < 2e-3);
    }
}

TEST_CASE ("voice_legato_key_up_rules", "[voice]")
{
    const double ms = 50.0, d = ms * 48.0;
    const int total = 90000;
    Rig rig (48000.0, GlideMode::legato, ms);
    rig.src.add (0);
    SECTION ("the top key up with another held slides back to it, the last key up releases")
    {
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (15000, midiOf (7)), on (30000, midiOf (12)), off (45000, midiOf (12)),
                                            off (60000, midiOf (7)), off (70000, midiOf (0)) },
                                 total);
        const double r7 = std::pow (2.0, 7.0 / 12.0);
        const auto pos = positions (48000.0, { { 0, 1, 1, 0 }, { 15000, 1, r7, d }, { 30000, r7, 2, d }, { 45000, 2, r7, d }, { 60000, r7, 1, d } },
                                    70000 + kRd + 10);
        CHECK (worstVsIdeal (out, pos, 64, 70000) < 1e-3);
        double w = 0.0;
        for (int k = 70000; k < 70000 + kRd; ++k)   // the whole stack is up: released from the pitch it is at (rate 1)
            w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (pos[static_cast<size_t> (k)] / kBufSr) * relValue (*rig.src.take (0), (k - 70000) / double (kRd))));
        CHECK (w < 1e-3);
        CHECK (maxAbs (out, 70000 + kRd, total) == 0.0);
        CHECK (rig.src.acquired == 1);
    }
    SECTION ("an older key up changes nothing, the newest key keeps singing")
    {
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (20000, midiOf (12)), off (30000, midiOf (0)), off (50000, midiOf (12)) }, total);
        const auto pos = positions (48000.0, { { 0, 1, 1, 0 }, { 20000, 1, 2, d } }, 50000 + kRd);
        CHECK (worstVsIdeal (out, pos, 64, 50000) < 1e-3);
        double w = 0.0;
        for (int k = 50000; k < 50000 + kRd; ++k)
            w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (pos[static_cast<size_t> (k)] / kBufSr) * relValue (*rig.src.take (0), (k - 50000) / double (kRd))));
        CHECK (w < 1e-3);
        CHECK (maxAbs (out, 50000 + kRd, total) == 0.0);
    }
}

TEST_CASE ("voice_off_and_always_key_up_rules", "[voice]")
{
    for (const GlideMode mode : { GlideMode::off, GlideMode::always })
    {
        CAPTURE (static_cast<int> (mode));
        int outstanding = 0;
        bool alive = false;
        auto run = [&] (std::vector<Ev> evs, int& acquired) {
            Rig rig (48000.0, mode, 60.0);
            rig.src.add (0);
            rig.src.add (12, 22);
            auto out = render (rig.eng, std::move (evs), 70000);
            acquired = rig.src.acquired;
            outstanding = rig.src.outstanding;
            alive = rig.eng.active();
            return out;
        };
        int accX = 0, accY = 0, accZ = 0;
        // X: the older key goes up first (nothing happens), then the newest (release)
        const auto x = run ({ on (0, midiOf (0)), on (20000, midiOf (12)), off (30000, midiOf (0)), off (40000, midiOf (12)) }, accX);
        // Y: the newest key goes up with the older still down: the note ends, the older key is not played again
        const auto y = run ({ on (0, midiOf (0)), on (20000, midiOf (12)), off (40000, midiOf (12)) }, accY);
        // Z: the older key up only: the note goes on
        CHECK (outstanding == 0);   // (of Y) everything went back
        CHECK_FALSE (alive);
        const auto z = run ({ on (0, midiOf (0)), on (20000, midiOf (12)), off (30000, midiOf (0)) }, accZ);
        CHECK (alive);
        CHECK (x == y);
        CHECK (accX == 2);
        CHECK (accY == 2);
        CHECK (accZ == 2);
        CHECK (maxAbs (x, 40000 + kRd, 70000) == 0.0);
        CHECK (maxAbs (y, 40000 + kRd, 70000) == 0.0);
        CHECK (maxAbsDiff (x, z, 0, 40000) == 0.0);
        CHECK (maxAbs (z, 60000, 70000) > 0.1);   // no release happened
    }
}

TEST_CASE ("voice_revive_brings_the_tail_back_without_a_new_hit", "[voice]")
{
    const double ms = 50.0, d = ms * 48.0;
    const int up = 30000, again = 34800, total = 60000;
    Rig rig (48000.0, GlideMode::legato, ms);
    const NoteTake* t = rig.src.add (0);
    rig.src.add (12, 22);
    const double g0 = t->rel[static_cast<size_t> (std::lround (double (again - up) / kRd * 640.0))];   // where the fade has got to

    SECTION ("the same key: back to full in 15 ms")
    {
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (again, midiOf (0)) }, total);
        CHECK (rig.src.acquired == 1);   // no new hit
        double w = 0.0;
        for (int k = up; k < again; ++k)
            w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * relValue (*t, (k - up) / double (kRd))));
        CHECK (w < 1e-3);
        w = 0.0;
        for (int k = again; k < again + 720; ++k)
        {
            const double g = g0 + (1.0 - g0) * (0.5 - 0.5 * std::cos (kPi * (k - again) / 720.0));
            w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * g));
        }
        CHECK (w < 1e-3);
        double full = 0.0;
        for (int k = again + 720; k < total; ++k)
            full = std::max (full, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr)));
        CHECK (full < 1e-4);   // full again, and it stays
        CHECK (maxAbs (out, again, total) < kAmp * envAt (0.2) * 1.001);   // no new attack (that would reach 0.8)
        CHECK (rig.eng.active());
    }
    SECTION ("another key: the tail comes back and slides there")
    {
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (again, midiOf (12)) }, total);
        CHECK (rig.src.acquired == 1);
        const auto pos = positions (48000.0, { { 0, 1, 1, 0 }, { double (again), 1, 2, d } }, total);
        double w = 0.0;
        for (int k = again; k < total; ++k)
        {
            const double g = k >= again + 720 ? 1.0 : g0 + (1.0 - g0) * (0.5 - 0.5 * std::cos (kPi * (k - again) / 720.0));
            w = std::max (w, std::fabs (out[static_cast<size_t> (k)] - idealAt (pos[static_cast<size_t> (k)] / kBufSr) * g));
        }
        CHECK (w < 1e-3);
        CHECK (std::fabs (crossingFreq (out, 48000.0, again + 3000, total) / 110.0 - 1.0) < 0.01);
    }
    SECTION ("after the tail has ended a key is a new hit")
    {
        const int late = up + kRd + 320;   // the curve is over, the voice is still there for a few ms
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)), on (late, midiOf (0)) }, total);
        CHECK (rig.src.acquired == 2);
        int bad = 0;
        for (int k = late; k < late + kThIdx - 200; ++k)
            bad += out[static_cast<size_t> (k)] != t->o[static_cast<size_t> (k - late)];
        CHECK (bad == 0);   // a full attack from the start of o
    }
}

TEST_CASE ("voice_duplicate_note_on_is_a_new_key", "[voice]")
{
    {   // off: the repeated note-on is a new hit, one key-up ends it
        Rig rig (48000.0, GlideMode::off, 60.0);
        rig.src.add (0);
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (20000, midiOf (0)), off (30000, midiOf (0)) }, 60000);
        CHECK (rig.src.acquired == 2);
        CHECK (maxAbs (out, 30000 + kRd, 60000) == 0.0);
        CHECK_FALSE (rig.eng.active());
    }
    {   // legato: the key is the same pitch, no new hit; one key-up still ends it
        Rig rig (48000.0, GlideMode::legato, 60.0);
        rig.src.add (0);
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (20000, midiOf (0)), off (30000, midiOf (0)) }, 60000);
        CHECK (rig.src.acquired == 1);
        CHECK (maxAbs (out, 30000 + kRd, 60000) == 0.0);
        CHECK_FALSE (rig.eng.active());
    }
}

TEST_CASE ("voice_trigger_style_transposes_by_the_key_and_ignores_note_off", "[voice]")
{
    // the key sets the pitch only: the hit plays the take of its note, whole, from the hit sample (owner 2026-12-06)
    for (const GlideMode mode : { GlideMode::off, GlideMode::legato, GlideMode::always })
    {
        for (const int semi : { 0, 12, 7, -5 })
        {
            CAPTURE (static_cast<int> (mode), semi);
            const int hit = 1000, total = hit + kOLen + 3000;
            auto run = [&] (std::vector<Ev> evs, std::vector<int>* requests) {
                Rig rig (48000.0, mode, 300.0);
                for (const int s : { 0, 12, 7, -5 })
                    rig.src.add (s, 8 + (s + 5) % 9);   // a different pitch in every take
                rig.eng.setPlayStyle (PlayStyle::trigger);
                auto out = render (rig.eng, std::move (evs), total);
                CHECK (rig.src.acquired == 1);   // one hit, the take of its own note
                CHECK (rig.src.outstanding == 0);
                CHECK_FALSE (rig.eng.active());
                if (requests != nullptr)
                    for (int i = 0; i < rig.src.requestCount; ++i)
                        requests->push_back (rig.src.requests[static_cast<size_t> (i)]);
                return out;
            };
            const auto expected = [&] {   // o of the key's own take to its end, starting at the hit
                Rig r;
                for (const int s : { 0, 12, 7, -5 })
                    r.src.add (s, 8 + (s + 5) % 9);
                const NoteTake* ref = r.src.take (semi);
                std::vector<float> e (static_cast<size_t> (total), 0.0f);
                std::copy (ref->o.begin(), ref->o.end(), e.begin() + hit);
                return e;
            }();

            std::vector<int> req;
            const auto a = run ({ on (hit, midiOf (semi)), off (hit + 480, midiOf (semi)) }, &req);   // note-off 10 ms in: ignored
            CHECK (a == expected);   // the take plays to its end, sample-exact
            REQUIRE (req.size() == 1);
            CHECK (req[0] == semi);
            const auto b = run ({ on (hit, midiOf (semi)), off (hit + 1, midiOf (semi)) }, nullptr);   // a very fast tap
            CHECK (b == expected);                                                                      // still the whole note
            const auto c = run ({ on (hit, midiOf (semi)), { 5000, Op::allOff, 0 } }, nullptr);        // CC123 is a note-off too
            CHECK (c == expected);
        }
    }
}

TEST_CASE ("voice_trigger_glide_off_starts_each_hit_on_its_own_pitch", "[voice]")
{
    const int t1 = 20000;
    Rig rig (48000.0, GlideMode::off, 300.0);
    rig.src.add (0);
    const NoteTake* n12 = rig.src.add (12, 22);
    rig.eng.setPlayStyle (PlayStyle::trigger);
    const auto out = render (rig.eng, { on (0, midiOf (0)), on (t1, midiOf (12)) }, 40000);
    int bad = 0;
    for (int k = t1 + 240; k < t1 + kThIdx - 200; ++k)
        bad += out[static_cast<size_t> (k)] != n12->o[static_cast<size_t> (k - t1)];
    CHECK (bad == 0);   // no slide: its own pitch from the first sample after the 5 ms fade of the old hit
    CHECK (rig.src.peak <= 2);
}

TEST_CASE ("voice_trigger_glide_always_slides_from_the_last_pitch", "[voice]")
{
    const int t1 = 20000, total = 50000;
    const double ms = 300.0, d = ms * 48.0;
    Rig rig (48000.0, GlideMode::always, ms);
    rig.src.add (0);
    rig.src.add (12, 22);
    rig.eng.setPlayStyle (PlayStyle::trigger);
    // the note-off of the first key is ignored, the second hit restarts the take (position 0) at rate 1/2 and slides up
    const auto out = render (rig.eng, { on (0, midiOf (0)), off (500, midiOf (0)), on (t1, midiOf (12)) }, total);
    const auto pos = positions (48000.0, { { 0, 0.5, 1, d } }, total - t1);
    CHECK (worstVsOneShot (out, pos, t1 + 240, total, 22, t1) < 2e-3);
    const int done = t1 + static_cast<int> (d);
    CHECK (std::fabs (crossingFreq (out, 48000.0, done + 200, done + 6000) / 110.0 - 1.0) < 0.01);   // ends on its own pitch
    CHECK (std::fabs (crossingFreq (out, 48000.0, t1 + 240, t1 + 6000) - 60.0) < 8.0);               // began on the old one

    // a hit during a slide starts from where the slide is, and a hit after the voice ended from its last pitch
    Rig r2 (48000.0, GlideMode::always, ms);
    r2.src.add (0);
    r2.src.add (12, 22);
    r2.eng.setPlayStyle (PlayStyle::trigger);
    const int tB = 70000, total2 = 90000;
    const auto out2 = render (r2.eng, { on (0, midiOf (0)), on (tB, midiOf (12)) }, total2);
    CHECK (maxAbs (out2, 60000, tB) == 0.0);   // the first hit is over
    const auto pos2 = positions (48000.0, { { 0, 0.5, 1, d } }, total2 - tB);
    CHECK (worstVsOneShot (out2, pos2, tB + 48, total2, 22, tB) < 2e-3);
}

TEST_CASE ("voice_trigger_glide_legato_slides_only_while_the_previous_hit_sounds", "[voice]")
{
    const double ms = 300.0, d = ms * 48.0;
    {   // the previous hit still sounds: the same slide as in always, no key needed
        const int t1 = 20000, total = 50000;
        Rig rig (48000.0, GlideMode::legato, ms);
        rig.src.add (0);
        rig.src.add (12, 22);
        rig.eng.setPlayStyle (PlayStyle::trigger);
        const auto out = render (rig.eng, { on (0, midiOf (0)), off (500, midiOf (0)), on (t1, midiOf (12)) }, total);
        CHECK (rig.src.acquired == 2);   // a new hit (the take restarts), not a revive
        const auto pos = positions (48000.0, { { 0, 0.5, 1, d } }, total - t1);
        CHECK (worstVsOneShot (out, pos, t1 + 240, total, 22, t1) < 2e-3);
        const int done = t1 + static_cast<int> (d);
        CHECK (std::fabs (crossingFreq (out, 48000.0, done + 200, done + 6000) / 110.0 - 1.0) < 0.01);
        CHECK (std::fabs (crossingFreq (out, 48000.0, t1 + 240, t1 + 6000) - 60.0) < 8.0);
    }
    {   // the previous hit has ended: the new one starts on its own pitch, exactly
        const int tB = 70000, total = 90000;
        Rig rig (48000.0, GlideMode::legato, ms);
        rig.src.add (0);
        const NoteTake* n12 = rig.src.add (12, 22);
        rig.eng.setPlayStyle (PlayStyle::trigger);
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (tB, midiOf (12)) }, total);
        CHECK (maxAbs (out, 60000, tB) == 0.0);
        int bad = 0;
        for (int k = tB; k < tB + kThIdx; ++k)
            bad += out[static_cast<size_t> (k)] != n12->o[static_cast<size_t> (k - tB)];
        CHECK (bad == 0);
    }
}

TEST_CASE ("voice_trigger_style_retriggers_with_a_5_ms_fade", "[voice]")
{
    Rig rig (48000.0, GlideMode::off, 300.0);
    const NoteTake* t = rig.src.add (0);
    const NoteTake* n12 = rig.src.add (12, 22);
    const NoteTake* m5 = rig.src.add (-5, 7);
    rig.eng.setPlayStyle (PlayStyle::trigger);
    const int h1 = 1000, h2 = 1000 + 4800;
    const auto out = render (rig.eng, { on (h1, midiOf (0)), on (h2, midiOf (12)), on (h2 + 20000, midiOf (-5)) }, 90000);
    CHECK (rig.src.acquired == 3);
    CHECK (rig.src.peak <= 2);
    double worst = 0.0;
    for (int k = h2; k < h2 + 240; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - (t->o[static_cast<size_t> (k - h1)] * (0.5 + 0.5 * std::cos (kPi * (k - h2) / 240.0)) + n12->o[static_cast<size_t> (k - h2)])));
    CHECK (worst < 1e-6);   // the old voice fades over 5 ms (a half cosine, plan C3), the new one plays its own note from the start at full level
    int bad = 0;
    for (int k = h2 + 240; k < h2 + 20000; ++k)
        bad += out[static_cast<size_t> (k)] != n12->o[static_cast<size_t> (k - h2)];
    CHECK (bad == 0);
    bad = 0;
    for (int k = h2 + 20000 + 240; k < h2 + 20000 + 9000; ++k)
        bad += out[static_cast<size_t> (k)] != m5->o[static_cast<size_t> (k - h2 - 20000)];
    CHECK (bad == 0);

    // the style can go back to note: a key then plays its own pitch
    rig.eng.setPlayStyle (PlayStyle::note);
    rig.eng.setGlide (GlideMode::off, 0.0);
    std::vector<float> more (4000, 0.0f);
    rig.eng.noteOn (midiOf (12), 0);
    rig.eng.process (more.data(), 4000);
    CHECK (std::fabs (crossingFreq (more, 48000.0, 0, 4000) - 110.0) < 4.0);
}

TEST_CASE ("voice_style_change_with_a_held_key_leaves_no_endless_voice", "[voice]")
{
    Rig rig (48000.0, GlideMode::legato, 90.0);
    rig.src.add (0);
    rig.eng.setPlayStyle (PlayStyle::note);
    std::vector<float> a (30000, 0.0f);   // past the hold point: the voice loops
    rig.eng.noteOn (midiOf (0), 0);
    rig.eng.process (a.data(), 30000);
    REQUIRE (rig.eng.active());

    rig.eng.setPlayStyle (PlayStyle::trigger);   // key still down: trigger ignores the note-off below
    rig.eng.noteOff (midiOf (0), 0);
    std::vector<float> b (kRd + 3000, 0.0f);
    rig.eng.process (b.data(), kRd + 3000);
    CHECK (maxAbs (b, kRd + 2000, kRd + 3000) == 0.0);
    CHECK_FALSE (rig.eng.active());
    CHECK (rig.src.outstanding == 0);
}
