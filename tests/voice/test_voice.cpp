// voice_ tests, part 1: the take life (tap, hold loop, release), events, host rates, bookkeeping.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

constexpr int kHoldStart = kThIdx - 192;   // thPos - xfPos in samples at 48 kHz (4 ms cross-fade)

}  // namespace

TEST_CASE ("voice_tap_plays_the_drawn_take_to_its_end", "[voice]")
{
    Rig rig;
    const NoteTake* t = rig.src.add (0);
    // key up at 100 ms, before the hold point: the picture plays on, untouched
    const auto out = render (rig.eng, { on (1000, midiOf (0)), off (1000 + 4800, midiOf (0)) }, 1000 + kOLen + 4000);

    for (int i = 0; i < 1000; ++i)
        REQUIRE (out[static_cast<size_t> (i)] == 0.0f);
    int bad = 0;
    for (int k = 0; k < kOLen; ++k)
        bad += out[static_cast<size_t> (1000 + k)] != t->o[static_cast<size_t> (k)];
    CHECK (bad == 0);   // sample-exact
    CHECK (maxAbs (out, 1000 + kOLen, static_cast<int> (out.size())) == 0.0);
    CHECK_FALSE (rig.eng.active());
    CHECK (rig.src.outstanding == 0);
    CHECK (t->users.load() == 0);
}

TEST_CASE ("voice_hold_loops_seamlessly_after_the_hold_point", "[voice]")
{
    Rig rig;
    const NoteTake* t = rig.src.add (0);
    const int total = 96000;   // 2 s, the key stays down
    const auto out = render (rig.eng, { on (0, midiOf (0)) }, total);

    int bad = 0;
    for (int k = 0; k < kHoldStart; ++k)
        bad += out[static_cast<size_t> (k)] != t->o[static_cast<size_t> (k)];
    CHECK (bad == 0);   // o to the start of the cross-fade
    CHECK (maxAbsDiff (out, std::vector<float> (t->o.begin(), t->o.begin() + kThIdx), kHoldStart, kThIdx) < 1e-6);   // o and h agree there

    // the loop: the ideal periodic continuation (frozen envelope), also over several wraps of s1 -> s0
    double worst = 0.0;
    for (int k = kThIdx; k < total; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr)));
    CHECK (worst < 1e-4);

    // no seam step bigger than the steps elsewhere in the loop
    auto step = [&] (int k) { return std::fabs (static_cast<double> (out[static_cast<size_t> (k + 1)]) - out[static_cast<size_t> (k)]); };
    double elsewhere = 0.0;
    for (int k = kS0; k < kS1 - 8; ++k)
        elsewhere = std::max (elsewhere, step (k));
    double seam = 0.0;
    for (int k = kS1 - 6; k < kS1 + 6; ++k)
        seam = std::max (seam, step (k));
    CHECK (seam <= elsewhere * 1.001 + 1e-7);
    double handover = 0.0;
    for (int k = kHoldStart - 4; k < kThIdx + 4; ++k)
        handover = std::max (handover, step (k));
    double before = 0.0;
    for (int k = kHoldStart - 4000; k < kHoldStart - 4; ++k)
        before = std::max (before, step (k));
    CHECK (handover <= before);
    CHECK (rig.eng.active());   // a held key sings until it goes up
}

TEST_CASE ("voice_release_decays_along_the_rel_curve", "[voice]")
{
    Rig rig;
    const NoteTake* t = rig.src.add (0);
    const int up = 30000, rd = static_cast<int> (kRelDur * 48000);
    const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, up + rd + 3000);

    double worst = 0.0;
    for (int k = kThIdx; k < up; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr)));
    CHECK (worst < 1e-4);
    worst = 0.0;
    for (int k = up; k < up + rd; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * relValue (*t, (k - up) / double (rd))));
    CHECK (worst < 1e-3);
    // silent after r0 + rd (the voice itself dies 20 ms later)
    CHECK (maxAbs (out, up + rd, static_cast<int> (out.size())) == 0.0);
    CHECK_FALSE (rig.eng.active());
    CHECK (rig.src.outstanding == 0);
}

TEST_CASE ("voice_release_inside_the_crossfade_waits_for_the_hold_point", "[voice]")
{
    Rig rig;
    const NoteTake* t = rig.src.add (0);
    const int up = 9500;                     // inside the cross-fade (it starts at 9408)
    const int r0 = kThIdx + 24;              // hold point + 0.5 ms
    const int rd = 7680;
    const auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, r0 + rd + 3000);

    double worst = 0.0;
    for (int k = up; k < r0; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr)));
    CHECK (worst < 1e-4);   // sings on until the curve starts
    worst = 0.0;
    for (int k = r0; k < r0 + rd; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / kBufSr) * relValue (*t, (k - r0) / double (rd))));
    CHECK (worst < 1e-3);
    CHECK (maxAbs (out, r0 + rd, static_cast<int> (out.size())) == 0.0);
    CHECK_FALSE (rig.eng.active());
}

TEST_CASE ("voice_events_apply_at_their_sample_offset", "[voice]")
{
    Rig rig;
    rig.src.add (0);
    std::vector<float> out (200, 0.0f);
    rig.eng.noteOn (midiOf (0), 37);
    rig.eng.process (out.data(), 64);
    for (int i = 0; i < 37; ++i)
        REQUIRE (out[static_cast<size_t> (i)] == 0.0f);
    CHECK (out[37] != 0.0f);   // the first sample of o is not 0

    // next block: a note-on at offset 5 of a later block, then a block with no events
    Rig rig2;
    rig2.src.add (0);
    const auto o2 = render (rig2.eng, { on (101, midiOf (0)) }, 400, 64);
    int first = -1;
    for (int i = 0; i < 400 && first < 0; ++i)
        if (o2[static_cast<size_t> (i)] != 0.0f)
            first = i;
    CHECK (first == 101);

    // an offset past the block is applied on its last sample
    Rig rig3;
    rig3.src.add (0);
    std::vector<float> o3 (32, 0.0f);
    rig3.eng.noteOn (midiOf (0), 500);
    rig3.eng.process (o3.data(), 32);
    CHECK (o3[31] != 0.0f);
    CHECK (o3[30] == 0.0f);
}

TEST_CASE ("voice_note_off_offset_sets_the_release_start", "[voice]")
{
    const int up = 30000;
    Rig a, b;
    a.src.add (0);
    b.src.add (0);
    const auto x = render (a.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, 40000, 64);
    const auto y = render (b.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, 40000, 7);   // another block grid
    CHECK (maxAbsDiff (x, y, 0, 40000) == 0.0);
    // one sample earlier is a different render
    Rig c;
    c.src.add (0);
    const auto z = render (c.eng, { on (0, midiOf (0)), off (up - 1, midiOf (0)) }, 40000, 64);
    CHECK (maxAbsDiff (x, z, 0, 40000) > 0.0);
    CHECK (maxAbsDiff (x, z, 0, up - 1) == 0.0);
}

TEST_CASE ("voice_host_rates_keep_time_and_stay_finite", "[voice]")
{
    for (const double sr : { 44100.0, 88200.0, 96000.0 })
    {
        CAPTURE (sr);
        Rig hold (sr);
        hold.src.add (0);
        const int total = static_cast<int> (1.5 * sr);
        const auto out = render (hold.eng, { on (0, midiOf (0)) }, total);
        CHECK (allFinite (out));

        // the sound as a function of time: o, then the frozen loop; read at the host rate
        double worst = 0.0;
        for (int k = 64; k < total; ++k)
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (k / sr)));
        CHECK (worst < 2e-3);

        // The hold point is reached at host sample k = 0.2 s * sr. A key-up just before it starts the release curve
        // 0.5 ms after that moment; a straight rel curve shows the start to a fraction of a sample.
        Rig rel (sr);
        const NoteTake* t = rel.src.add (0, 11, true);
        const int up = static_cast<int> (0.199 * sr);
        const double kHold = 9600.0 * sr / kBufSr;   // exact for these rates
        const double r0 = kHold + 0.0005 * sr;
        const double rd = kRelDur * sr;
        const auto o = render (rel.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
        double dev = 0.0;
        for (int k = 64; k < total; ++k)
        {
            const double g = k < r0 ? 1.0 : (k >= r0 + rd ? 0.0 : relValue (*t, (k - r0) / rd));
            dev = std::max (dev, std::fabs (o[static_cast<size_t> (k)] - idealAt (k / sr) * g));
        }
        CHECK (dev < 1e-5);   // one host sample of shift would be 0.36 / rd, 2e-5 or more
    }
}

TEST_CASE ("voice_output_is_deterministic_and_block_size_free", "[voice]")
{
    const std::vector<Ev> evs = { on (0, midiOf (0)), on (20000, midiOf (7)), off (30000, midiOf (7)), on (31000, midiOf (12)),
                                  off (50000, midiOf (0)), off (60000, midiOf (12)) };
    auto run = [&] (GlideMode mode, int block) {
        Rig rig (48000.0, mode, 80.0);
        rig.src.add (0);
        rig.src.add (7, 16);
        rig.src.add (12, 22);
        return render (rig.eng, evs, 90000, block);
    };
    for (const GlideMode mode : { GlideMode::off, GlideMode::legato, GlideMode::always })
    {
        const auto a = run (mode, 64);
        const auto b = run (mode, 64);
        CHECK (a == b);   // bit-identical
        CHECK (run (mode, 480) == a);
        CHECK (run (mode, 1) == a);
        CHECK (maxAbs (a, 0, 90000) > 0.1);
    }
}

TEST_CASE ("voice_mono_never_more_than_live_plus_fading", "[voice]")
{
    for (const GlideMode mode : { GlideMode::off, GlideMode::legato, GlideMode::always })
    {
        Rig rig (48000.0, mode, 60.0);
        for (int s = -12; s <= 24; s += 3)
            rig.src.add (s, 5 * 6);
        std::vector<Ev> evs;
        uint32_t seed = 12345;
        auto rnd = [&] (uint32_t m) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % m; };
        int64_t at = 100;
        std::vector<int> down;
        for (int i = 0; i < 300; ++i)
        {
            at += 1 + static_cast<int64_t> (rnd (i % 7 == 0 ? 3 : 4000));   // from a chord on one sample to 83 ms
            const int semi = -12 + 3 * static_cast<int> (rnd (13));
            if (rnd (3) != 0 || down.empty())
            {
                evs.push_back (on (at, midiOf (semi)));
                down.push_back (semi);
            }
            else
            {
                const size_t j = rnd (static_cast<uint32_t> (down.size()));
                evs.push_back (off (at, midiOf (down[j])));
                down.erase (down.begin() + static_cast<long> (j));
            }
        }
        for (const int s : down)
            evs.push_back (off (at + 10, midiOf (s)));
        const int total = static_cast<int> (at) + 48000;
        const auto out = render (rig.eng, evs, total);
        // X1: several cut voices fade at once (fast repeats: a fade still running keeps running when the next cut comes), each
        // holds its take; at most the live voice and the kFadeCount fades
        CHECK (rig.src.peak <= 1 + VoiceEngine::kFadeCount);
        CHECK (allFinite (out));
        CHECK (maxAbs (out, 0, total) < 4.0);
        CHECK (rig.src.acquired > (mode == GlideMode::legato ? 0 : 50));
        rig.eng.allSoundOff (0);
        std::vector<float> tail (480, 0.0f);
        rig.eng.process (tail.data(), 480);
        CHECK (rig.src.outstanding == 0);   // every take went back
        CHECK_FALSE (rig.eng.active());
    }
}

TEST_CASE ("voice_fallback_take_plays_with_a_rate_correction", "[voice]")
{
    Rig rig;
    rig.src.add (0);
    rig.src.fallback = true;
    const int total = 48000;
    const auto out = render (rig.eng, { on (0, midiOf (12)) }, total);   // semi 12 asked, the take of semi 0 answers: rate 2
    CHECK (rig.src.acquired == 1);
    double worst = 0.0;
    for (int k = 200; k < total; ++k)
        worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt (2.0 * k / kBufSr)));
    CHECK (worst < 2e-3);
    CHECK (std::fabs (crossingFreq (out, 48000.0, 20000, 40000) - 110.0) < 1.0);
}

TEST_CASE ("voice_missing_take_keeps_the_key_silent", "[voice]")
{
    Rig rig;
    rig.src.add (0);
    const auto out = render (rig.eng,
                             { on (0, midiOf (5)), off (2000, midiOf (5)),   // nothing for semi 5: silence, no crash
                               on (4000, midiOf (0)) },
                             20000);
    CHECK (maxAbs (out, 0, 4000) == 0.0);
    CHECK (maxAbs (out, 4000, 20000) > 0.3);
    CHECK (rig.src.acquired == 1);
    CHECK (rig.src.requestCount == 2);   // one hint per note-on
    CHECK (rig.src.requests[0] == 5);
    CHECK (rig.src.requests[1] == 0);
}

TEST_CASE ("voice_event_queue_drops_extra_events_and_counts_them", "[voice]")
{
    Rig rig;
    rig.src.add (0);
    for (int i = 0; i < 600; ++i)
        rig.eng.noteOn (midiOf (0), i % 64);
    CHECK (rig.eng.droppedEvents() == 600 - VoiceEngine::kEventCapacity);
    std::vector<float> out (64, 0.0f);
    rig.eng.process (out.data(), 64);   // fine, the queue is empty again
    CHECK (rig.src.peak <= 2);
    rig.eng.noteOn (midiOf (0), 0);
    rig.eng.process (out.data(), 64);
    CHECK (rig.eng.droppedEvents() == 600 - VoiceEngine::kEventCapacity);
}

TEST_CASE ("voice_all_notes_off_releases_and_all_sound_off_kills", "[voice]")
{
    {   // CC123: every key up, the voice goes into its release
        Rig rig;
        const NoteTake* t = rig.src.add (0);
        rig.src.add (7, 16);
        rig.eng.setGlide (GlideMode::off, 0.0);
        const int up = 30000, rd = 7680;
        const auto out = render (rig.eng, { on (0, midiOf (0)), on (5000, midiOf (7)), { up, Op::allOff, 0 } }, up + rd + 3000);
        double worst = 0.0;
        for (int k = up; k < up + rd; ++k)
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - idealAt ((k - 5000) / kBufSr, 16) * relValue (*t, (k - up) / double (rd))));
        CHECK (worst < 1e-3);   // the second note (80 Hz take, started at 5000) is the one that releases
        CHECK (maxAbs (out, up + rd, static_cast<int> (out.size())) == 0.0);
        CHECK_FALSE (rig.eng.active());
        CHECK (rig.src.outstanding == 0);
    }
    {   // CC120: 5 ms half-cosine fade, then nothing
        Rig rig;
        rig.src.add (0);
        const int kill = 20000;
        const auto out = render (rig.eng, { on (0, midiOf (0)), { kill, Op::soundOff, 0 } }, kill + 2000);
        Rig ref;
        ref.src.add (0);
        const auto full = render (ref.eng, { on (0, midiOf (0)) }, kill + 2000);
        double worst = 0.0;
        for (int k = kill; k < kill + 240; ++k)
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - full[static_cast<size_t> (k)] * (0.5 + 0.5 * std::cos (3.14159265358979323846 * (k - kill) / 240.0))));
        CHECK (worst < 1e-6);
        CHECK (maxAbsDiff (out, full, 0, kill) == 0.0);
        CHECK (maxAbs (out, kill + 240, kill + 2000) == 0.0);
        CHECK_FALSE (rig.eng.active());
        CHECK (rig.src.outstanding == 0);
    }
}
