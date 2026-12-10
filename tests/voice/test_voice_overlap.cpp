// voice_overlap_ tests: the 5 ms fade of a cut voice is turned down just enough that old + new never goes over the
// master ceiling. The new hit is never touched; when old + new stays under the ceiling nothing changes (owner 2026-12-06).
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/voice/sync_take_source.h"
#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kCeil = 0.966;   // about -0.3 dBFS; the synthetic takes peak at 0.8, under it
constexpr double kTol = 1e-6;

struct LR {
    std::vector<float> l, r;
};

// Same event feeding as render(), through the two-channel process().
LR renderLR (VoiceEngine& eng, std::vector<Ev> evs, int total, int block = 64)
{
    std::stable_sort (evs.begin(), evs.end(), [] (const Ev& a, const Ev& b) { return a.at < b.at; });
    LR o;
    o.l.assign (static_cast<size_t> (total), 0.0f);
    o.r.assign (static_cast<size_t> (total), 0.0f);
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
        eng.process (o.l.data() + b0, o.r.data() + b0, n);
    }
    return o;
}

// Two synthetic takes (semi 0 and 7), the second of them with another right channel when stereo.
void addTakes (VoiceTestSource& src, bool stereo)
{
    for (const auto& [semi, periods] : { std::pair { 0, 97 }, std::pair { 7, 89 } })
    {
        auto* t = const_cast<NoteTake*> (src.add (semi, periods));
        if (stereo)
        {
            const auto other = makeTake (semi, 83 + semi);
            t->oR = other->o;
            t->hR = other->h;
        }
    }
}

struct Setup {
    GlideMode mode = GlideMode::off;
    PlayStyle style = PlayStyle::note;
    double glideMs = 90.0;
    bool stereo = false;
    double sr = 48000.0;
    double ceiling = kInf;
};

void configure (Rig& rig, const Setup& s)
{
    rig.eng.setGlide (s.mode, s.glideMs);
    rig.eng.setPlayStyle (s.style);
    rig.eng.setCeiling (s.ceiling);
}

LR playRetrigger (const Setup& s, int64_t retrigAt, int total = 30000)
{
    Rig rig (s.sr, s.mode, s.glideMs);
    addTakes (rig.src, s.stereo);
    configure (rig, s);
    return renderLR (rig.eng, { on (0, midiOf (0)), on (retrigAt, midiOf (7)) }, total);
}

double peakOfLR (const LR& o)
{
    return std::max (maxAbs (o.l, 0, static_cast<int> (o.l.size())), maxAbs (o.r, 0, static_cast<int> (o.r.size())));
}

}  // namespace

TEST_CASE ("voice_overlap_retrigger_stays_under_the_ceiling")
{
    int overshootWithout = 0, cases = 0;
    for (const bool stereo : { false, true })
        for (const PlayStyle style : { PlayStyle::note, PlayStyle::trigger })
            for (const GlideMode mode : { GlideMode::off, GlideMode::always })
                for (const double ceil : { kCeil, 0.85 })
                    for (int k = 0; k < 9; ++k)
                    {
                        Setup s;
                        s.stereo = stereo;
                        s.style = style;
                        s.mode = mode;
                        s.glideMs = 120.0;
                        const int64_t at = 4800 + k * 113;

                        s.ceiling = kInf;
                        const LR before = playRetrigger (s, at);
                        s.ceiling = ceil;
                        const LR after = playRetrigger (s, at);
                        INFO ("stereo " << stereo << " style " << static_cast<int> (style) << " mode " << static_cast<int> (mode)
                                        << " ceiling " << ceil << " retrigger at " << at);
                        REQUIRE (allFinite (after.l));
                        CHECK (peakOfLR (after) <= ceil + kTol);
                        ++cases;
                        if (peakOfLR (before) > ceil + 1e-3)
                            ++overshootWithout;
                    }
    // The scenario is real: without the ceiling the sum goes over in most of the cases.
    CHECK (overshootWithout > cases / 3);
}

TEST_CASE ("voice_overlap_mono_out_and_stereo_link_stay_under_the_ceiling")
{
    // process (mono) writes 0.5 * (L + R); the gain is shared by L and R, so L, R and the mono sum all hold.
    for (const bool stereo : { false, true })
        for (int k = 0; k < 6; ++k)
        {
            const int64_t at = 4800 + k * 211;
            Setup s;
            s.stereo = stereo;
            s.ceiling = 0.85;
            Rig rig (48000.0, s.mode, s.glideMs);
            addTakes (rig.src, stereo);
            configure (rig, s);
            const auto mono = render (rig.eng, { on (0, midiOf (0)), on (at, midiOf (7)) }, 30000);
            CHECK (maxAbs (mono, 0, 30000) <= 0.85 + kTol);
        }
}

TEST_CASE ("voice_overlap_new_hit_is_untouched_and_only_the_old_tail_is_ducked")
{
    // Rewritten for X1 (owner: no click comes first, every end is at least a 0.5 ms half cosine). It was ONE gain for the
    // whole fade, from its first sample: on a hit at the ceiling that is a step of the old tail to 0. Now the gain is an
    // envelope: 1 at the cut, down by a 0.5 ms half cosine (never steeper), never up again.
    int ducked = 0;
    const double steepest = 0.5 * 3.14159265358979323846 / (0.0005 * 48000.0);   // the steepest step of a 0.5 ms half cosine
    for (const bool stereo : { false, true })
        for (int k = 0; k < 9; ++k)
        {
            const int64_t at = 4800 + k * 97;
            const int fadeLen = 240;   // 5 ms at 48 kHz

            Setup s;
            s.stereo = stereo;
            const LR ref = playRetrigger (s, at);   // the old behaviour: no ceiling
            s.ceiling = 0.85;
            const LR out = playRetrigger (s, at);

            // the new hit alone
            Rig solo (48000.0, GlideMode::off, 90.0);
            addTakes (solo.src, stereo);
            configure (solo, s);
            const LR alone = renderLR (solo.eng, { on (at, midiOf (7)) }, 30000);

            INFO ("stereo " << stereo << " retrigger at " << at);
            // before the cut nothing differs from the old behaviour, bit for bit
            for (int i = 0; i < at; ++i)
                REQUIRE (out.l[static_cast<size_t> (i)] == ref.l[static_cast<size_t> (i)]);
            // after the fade the output is the new hit alone, bit for bit
            for (size_t i = static_cast<size_t> (at + fadeLen); i < out.l.size(); ++i)
            {
                REQUIRE (out.l[i] == alone.l[i]);
                REQUIRE (out.r[i] == alone.r[i]);
            }
            // inside the fade the old tail is scaled by a gain 0..1 that both channels share: out - alone == g * (ref - alone);
            // g starts at 1 (the sample before the cut), never rises and falls no faster than a 0.5 ms half cosine
            for (auto ch : { &LR::l, &LR::r })
            {
                const auto& o = out.*ch;
                const auto& rf = ref.*ch;
                const auto& al = alone.*ch;
                double gPrev = 1.0, gMin = 1.0;
                int iPrev = static_cast<int> (at) - 1;
                for (int i = static_cast<int> (at); i < at + fadeLen; ++i)
                {
                    const double d = static_cast<double> (o[static_cast<size_t> (i)]) - al[static_cast<size_t> (i)];
                    const double dr = static_cast<double> (rf[static_cast<size_t> (i)]) - al[static_cast<size_t> (i)];
                    CHECK (std::fabs (d) <= std::fabs (dr) + 1e-6);
                    CHECK (d * dr >= -1e-12);
                    if (std::fabs (dr) > 0.02)
                    {
                        const double g = d / dr;
                        CHECK (g >= -1e-3);
                        CHECK (g <= gPrev + 1e-3);                                  // never up again
                        CHECK (gPrev - g <= steepest * (i - iPrev) + 1e-3);         // no step: a 0.5 ms half cosine at most
                        gPrev = g;
                        iPrev = i;
                        gMin = std::min (gMin, g);
                    }
                }
                if (gMin < 0.999)
                    ++ducked;
            }
        }
    CHECK (ducked > 0);   // the fade really was turned down somewhere
}

TEST_CASE ("voice_overlap_under_the_ceiling_is_bit_identical_to_before")
{
    // (a) overlap, but old + new never reaches 2.0: the ceiling changes nothing
    // (b) a retrigger long after the old voice ended: no fade at all
    // (c) a retrigger when the old take is almost silent: the sum stays under the real ceiling
    struct Case {
        int64_t at;
        double ceiling;
        bool note;
    };
    for (const Case& c : { Case { 4800, 2.0, true }, Case { 7777, 2.0, true }, Case { 12620, kCeil, true },
                           Case { 70000, kCeil, false }, Case { 55000, kCeil, false } })
    {
        Setup s;
        s.style = c.note ? PlayStyle::note : PlayStyle::trigger;
        const LR before = playRetrigger (s, c.at, 100000);
        s.ceiling = c.ceiling;
        const LR after = playRetrigger (s, c.at, 100000);
        INFO ("retrigger at " << c.at << " ceiling " << c.ceiling);
        for (size_t i = 0; i < before.l.size(); ++i)
        {
            REQUIRE (before.l[i] == after.l[i]);
            REQUIRE (before.r[i] == after.r[i]);
        }
    }
}

TEST_CASE ("voice_overlap_event_inside_the_fade_window_is_caught_by_the_backstop")
{
    // Legato, note style: key 33 is held, all-sound-off and a new key 40 at the same sample (a fade plus a new hit), then
    // a third key inside the 5 ms window glides the new hit: the plan did not see that, the backstop holds the ceiling.
    for (int k = 0; k < 8; ++k)
    {
        Setup s;
        s.mode = GlideMode::legato;
        s.glideMs = 3.0;
        s.ceiling = 0.85;
        const int64_t at = 4800 + k * 131;
        Rig rig (48000.0, s.mode, s.glideMs);
        addTakes (rig.src, true);
        configure (rig, s);
        const LR o = renderLR (rig.eng,
                               { on (0, midiOf (0)), Ev { at, Op::soundOff }, on (at, midiOf (7)), on (at + 40, midiOf (0)),
                                 on (at + 150, midiOf (7)) },
                               20000, 32);
        INFO ("at " << at);
        REQUIRE (allFinite (o.l));
        CHECK (peakOfLR (o) <= 0.85 + kTol);
    }
}

TEST_CASE ("voice_overlap_ceiling_follows_setCeiling_and_defaults_to_none")
{
    // The default is no ceiling: the old behaviour, and the sum may go over. A ceiling set later is used by the next cut.
    bool freeOvershoots = false;
    for (int k = 0; k < 9; ++k)
    {
        const int64_t at = 4800 + k * 97;
        Setup none;
        none.stereo = true;
        freeOvershoots = freeOvershoots || peakOfLR (playRetrigger (none, at)) > 0.85;

        Rig rig (48000.0, GlideMode::off, 90.0);
        addTakes (rig.src, true);
        rig.eng.setCeiling (0.5);   // replaced before the first block
        rig.eng.setCeiling (0.85);
        const LR o = renderLR (rig.eng, { on (0, midiOf (0)), on (at, midiOf (7)) }, 20000);
        CHECK (peakOfLR (o) <= 0.85 + kTol);
    }
    CHECK (freeOvershoots);
}

TEST_CASE ("voice_overlap_real_takes_repro_stays_under_the_ceiling")
{
    // The measured case: the 808 spec with playStyle trigger and glide always 120 ms, and the note sequence with glide
    // synced to 1/8 at 70 and 120 bpm (428.6 and 250 ms); mono and master-wide (two-channel) takes.
    // These page-path takes (legacy808, no mix) have no 0.5 ms entry: the new hit is at full level within a few samples, the
    // 0.5 ms half cosine of the duck is too late for them. The backstop then takes the tail down as fast as that onset (X1,
    // coordinator 2026-12-08), so the ceiling holds everywhere; voice_overlap_hit_without_entry_keeps_the_ceiling... checks
    // the steepness.
    struct Take {
        PlayStyle style;
        GlideMode mode;
        double glideMs;
    };
    const Take cases[] = {
        { PlayStyle::trigger, GlideMode::always, 120.0 },
        { PlayStyle::note, GlideMode::always, 60000.0 * 0.5 / 70.0 },
        { PlayStyle::note, GlideMode::always, 60000.0 * 0.5 / 120.0 },
        { PlayStyle::note, GlideMode::off, 0.0 },
    };
    for (const bool wide : { false, true })
    {
        SoundSpec spec = bd::legacy808();
        spec.length = 700;   // shorter takes keep the test fast; the retriggers are well inside them
        if (wide)
            spec.master.wide.amount = 0.6;
        const double ceiling = std::pow (10.0, spec.master.out.ceiling / 20.0);
        SyncTakeSource source (bd::buildNoteTake);
        source.setSpec (spec);
        {
            double rc = 1.0;
            const NoteTake* t = source.acquire (0, rc);
            REQUIRE (t != nullptr);
            CHECK (t->oR.empty() == ! wide);   // the wide spec really gives two-channel takes
            source.release (t);
        }
        const std::vector<Ev> seq = { on (0, 33), off (5760, 33), on (24000, 38), off (26880, 38), on (48000, 31),
                                      off (51840, 31), on (72000, 36), off (74400, 36) };
        bool sawOvershoot = false;
        for (const Take& c : cases)
        {
            float worstWithout = 0.0f, worst = 0.0f;
            for (const double ceil : { kInf, ceiling })
            {
                VoiceEngine eng;
                eng.prepare (48000.0, 512);
                eng.setSource (&source);
                eng.setGlide (c.mode, c.glideMs);
                eng.setPlayStyle (c.style);
                eng.setCeiling (ceil);
                const LR o = renderLR (eng, seq, 72000 + 72000, 512);
                eng.setSource (nullptr);
                const auto pk = static_cast<float> (peakOfLR (o));
                (ceil == kInf ? worstWithout : worst) = pk;
            }
            INFO ("wide " << wide << " style " << static_cast<int> (c.style) << " mode " << static_cast<int> (c.mode) << " glide "
                          << c.glideMs << ": without " << worstWithout << " with " << worst << " ceiling " << ceiling);
            std::printf ("PEAK voice_overlap real takes wide %d style %d glide %.1f ms: without ceiling %.4f, with %.4f (ceiling %.4f)\n", wide ? 1 : 0,
                         static_cast<int> (c.style), c.glideMs, static_cast<double> (worstWithout), static_cast<double> (worst), ceiling);
            CHECK (worst <= ceiling + kTol);
            if (worstWithout > ceiling + 1e-3)
                sawOvershoot = true;
        }
        CHECK (sawOvershoot);
    }
}

TEST_CASE ("voice_overlap_hit_without_entry_keeps_the_ceiling_and_is_no_steeper_than_its_onset")
{
    // X1 (coordinator 2026-12-08): a new hit without a 0.5 ms entry (here: a cosine, at full level on its first sample) is
    // over the ceiling with the old tail sooner than a 0.5 ms half cosine can take the tail down. The tail then goes down as
    // fast as needed, but never steeper than the steps that already sound: per sample its change stays within the onset step
    // of the new hit + its own step (twice: the sound and the gain on it) + a 0.5 ms half cosine of its level. The ceiling holds.
    const double steepest = 0.5 * 3.14159265358979323846 / (0.0005 * 48000.0);
    int overshootWithout = 0, faster = 0;
    for (const double ceil : { kCeil, 0.85 })
        for (int k = 0; k < 9; ++k)
        {
            const int64_t at = 4800 + k * 97;
            const int fadeLen = 240;   // 5 ms at 48 kHz
            auto play = [&] (double c, bool both) {
                Rig rig (48000.0, GlideMode::off, 90.0);
                addTakes (rig.src, false);
                auto* t = const_cast<NoteTake*> (rig.src.take (7));
                const double f = freqOf (89);
                for (size_t i = 0; i < t->o.size(); ++i)
                    t->o[i] = static_cast<float> (kAmp * envAt (static_cast<double> (i) / kBufSr) * std::cos (2.0 * kPi * f * static_cast<double> (i) / kBufSr));
                for (size_t i = 0; i < t->h.size(); ++i)
                    t->h[i] = static_cast<float> (kAmp * envAt (std::min<double> (static_cast<double> (i), kThIdx) / kBufSr)
                                                  * std::cos (2.0 * kPi * f * static_cast<double> (i) / kBufSr));
                rig.eng.setGlide (GlideMode::off, 90.0);
                rig.eng.setCeiling (c);
                std::vector<Ev> evs { on (at, midiOf (7)) };
                if (both)
                    evs.insert (evs.begin(), on (0, midiOf (0)));
                return renderLR (rig.eng, evs, 12000);
            };
            const LR ref = play (kInf, true);
            const LR out = play (ceil, true);
            const LR alone = play (ceil, false);
            INFO ("ceiling " << ceil << " retrigger at " << at);
            REQUIRE (std::fabs (alone.l[static_cast<size_t> (at)]) > 0.5);   // the hit really steps in
            CHECK (peakOfLR (out) <= ceil + kTol);
            if (peakOfLR (ref) > ceil + 1e-3)
                ++overshootWithout;
            double worstOver = -1e9;
            for (int i = static_cast<int> (at); i < at + fadeLen; ++i)
            {
                const auto z = static_cast<size_t> (i);
                const double tail = static_cast<double> (out.l[z]) - alone.l[z];
                const double tailPrev = static_cast<double> (out.l[z - 1]) - alone.l[z - 1];
                const double rt = static_cast<double> (ref.l[z]) - alone.l[z];
                const double rtPrev = static_cast<double> (ref.l[z - 1]) - alone.l[z - 1];
                const double onset = std::fabs (static_cast<double> (alone.l[z]) - alone.l[z - 1]);
                const double bound = onset + 2.0 * std::fabs (rt - rtPrev) + steepest * std::max (std::fabs (rt), std::fabs (rtPrev)) + 1e-5;
                CHECK (std::fabs (tail - tailPrev) <= bound);
                worstOver = std::max (worstOver, std::fabs (tail - tailPrev) - (std::fabs (rt - rtPrev) + steepest * std::fabs (rtPrev)));
            }
            if (worstOver > 1e-3)
                ++faster;   // the tail went down faster than a 0.5 ms half cosine here
        }
    CHECK (overshootWithout > 0);   // without the ceiling the sum goes over
    CHECK (faster > 0);             // and the fast path really ran
}

TEST_CASE ("voice_overlap_plan_cost_per_hit")
{
    // Not an assertion on speed, a measurement: the cost of the plan (two scratch voices over the 5 ms fade) per hit.
    for (const auto& [sr, glide] : { std::pair { 48000.0, GlideMode::off }, std::pair { 48000.0, GlideMode::always },
                                     std::pair { 96000.0, GlideMode::off } })
    {
        constexpr int kHits = 300;
        const int gap = static_cast<int> (sr * 0.05);
        const int total = gap * kHits + 2000;
        double best[2] = { 1e30, 1e30 };
        for (int rep = 0; rep < 3; ++rep)
            for (int w = 0; w < 2; ++w)
            {
                Rig rig (sr, glide, 90.0);
                addTakes (rig.src, true);
                rig.eng.setPlayStyle (PlayStyle::trigger);
                rig.eng.setCeiling (w == 0 ? kInf : kCeil);
                std::vector<float> l (512), r (512);
                const auto t0 = std::chrono::steady_clock::now();
                int hit = 0;
                for (int pos = 0; pos < total; pos += 512)
                {
                    while (hit < kHits && hit * gap < pos + 512 && hit * gap >= pos)
                    {
                        rig.eng.noteOn (midiOf (hit % 2 == 0 ? 0 : 7), hit * gap - pos);
                        ++hit;
                    }
                    rig.eng.process (l.data(), r.data(), 512);
                }
                const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
                best[w] = std::min (best[w], us);
            }
        std::printf ("TIMING voice_overlap sr %.0f glide %d: %.2f us per hit for the plan (without %.0f us, with %.0f us over %d hits)\n", sr,
                     static_cast<int> (glide),
                     (best[1] - best[0]) / kHits, best[0], best[1], kHits);
        CHECK (best[1] > 0.0);
    }
}
