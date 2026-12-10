// W4-A: every end of a sound through the whole processor (the take resampler, outDb, the master baked into the take), PLAN
// v3.1 C3 / C5 / C6. The release is always the time release of envReleaseMs with the shape c of the curves; the trigger style
// is a note that goes up at the sustain dot (owner: trigger = release after sustain). At 44.1, 48 and 96 kHz, for the factory
// sound (Start 808, dirt 0) and a state with dirt 0 and a held sustain: the note start, a key up before the attack peak,
// inside the extra segment and after the sustain, the trigger release, a steal (fast repeats) and all sound off. The step
// between two samples stays within 1.5 x (the slope of the gain + the steps of the sound under it), as in test_voice_ends
// (W1-B); the end is exact silence and stays so. Plus the played picture (C6, W2-B) is the processor output, sample for sample.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/dsp/curves.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/voice/played_render.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr int kNote = 33;   // the root: semi 0
constexpr double kPi = 3.14159265358979323846;
constexpr double kRates[] = { 44100.0, 48000.0, 96000.0 };

struct Event
{
    int at;
    juce::MidiMessage msg;
};

Event noteOn (int at) { return { at, juce::MidiMessage::noteOn (1, kNote, (juce::uint8) 100) }; }
Event noteOff (int at) { return { at, juce::MidiMessage::noteOff (1, kNote) }; }
Event soundOff (int at) { return { at, juce::MidiMessage::allSoundOff (1) }; }

using Vec = std::vector<float>;

struct Out
{
    Vec l, r;
};

// The two sounds: the factory (Start 808 in the v4 form: a drum, the sustain is the last dot at 1200 ms and 0) and a shaped
// state with dirt 0: an 8 ms attack to 0.5, an extra dot (100 ms, 0.35), the sustain held at 0.3 from 250 ms.
enum class Kind { factory, shaped };

constexpr double kShapedTh = 250.0;

struct Rig
{
    std::unique_ptr<bd::plugin::Processor> p;
    double sr;
    int block;
    juce::AudioBuffer<float> buffer;

    Rig (double sampleRate, Kind kind, double relMs, int style, double outDb, int blockSize = 512)
        : p (makeProcessor (sampleRate, blockSize, 2)), sr (sampleRate), block (blockSize), buffer (2, blockSize)
    {
        if (kind == Kind::shaped)
        {
            p->setCurves (p->curves().pitch, { { 0, 0, 0 }, { 8, 0.5, 0 }, { 100, 0.35, 0 }, { kShapedTh, 0.3, 0 } }, 3, -0.3);
            setPlain (*p, "envAttackMs", 8);
            setPlain (*p, "envAttackLevel", 0.5);
            setPlain (*p, "envSustainMs", kShapedTh);
            setPlain (*p, "envSustainLevel", 0.3);
            setPlain (*p, "dirtAmount", 0.0);
        }
        setPlain (*p, "envReleaseMs", relMs);
        setPlain (*p, "playStyle", style);   // 0 trigger, 1 note
        setPlain (*p, "outDb", outDb);
        p->pollParams();
        REQUIRE (p->takeStore().renderNow (0));
        REQUIRE (p->takeStore().hasCurrent (0));
    }

    int ms (double v) const { return static_cast<int> (std::lround (v * sr / 1000.0)); }

    Out run (int total, const std::vector<Event>& events)
    {
        Out out;
        out.l.reserve (static_cast<std::size_t> (total));
        out.r.reserve (static_cast<std::size_t> (total));
        for (int pos = 0; pos < total; pos += block)
        {
            const int len = std::min (block, total - pos);
            juce::MidiBuffer midi;
            for (const auto& e : events)
                if (e.at >= pos && e.at < pos + len)
                    midi.addEvent (e.msg, e.at - pos);
            buffer.clear();
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, len);
            p->processBlock (view, midi);
            out.l.insert (out.l.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
            out.r.insert (out.r.end(), view.getReadPointer (1), view.getReadPointer (1) + len);
        }
        return out;
    }
};

std::size_t idx (int v) { return static_cast<std::size_t> (std::max (v, 0)); }

float peakOf (const Vec& v, int from = 0, int to = INT32_MAX)
{
    float m = 0.0f;
    for (std::size_t i = idx (from); i < std::min (idx (to), v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

// The worst |x[k] - x[k-1]| for k in [from, to) (k = from compares with the sample before it).
double maxStep (const Vec& v, int from, int to)
{
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t> (idx (from), 1); i < std::min (idx (to), v.size()); ++i)
        m = std::max (m, std::fabs (static_cast<double> (v[i]) - static_cast<double> (v[i - 1])));
    return m;
}

// The processor runs with denormals flushed to zero (juce::ScopedNoDenormals); the offline picture does not. A value below
// FLT_MIN counts as 0 on both sides, every other one must match bit for bit.
Vec flushed (const Vec& v)
{
    Vec o (v);
    for (auto& x : o)
        if (std::fabs (x) < std::numeric_limits<float>::min())
            x = 0.0f;
    return o;
}

// Where the worst step is (for the messages).
int argMaxStep (const Vec& v, int from, int to)
{
    double m = -1.0;
    int at = -1;
    for (std::size_t i = std::max<std::size_t> (idx (from), 1); i < std::min (idx (to), v.size()); ++i)
        if (const double d = std::fabs (static_cast<double> (v[i]) - static_cast<double> (v[i - 1])); d > m)
        {
            m = d;
            at = static_cast<int> (i);
        }
    return at;
}

// The first sample where a and b differ (-1: none).
int firstDiff (const Vec& a, const Vec& b, int to)
{
    for (std::size_t i = 0; i < std::min ({ idx (to), a.size(), b.size() }); ++i)
        if (a[i] != b[i])
            return static_cast<int> (i);
    return -1;
}

float maxDiff (const Vec& a, const Vec& b, int from = 0, int to = INT32_MAX)
{
    float m = 0.0f;
    for (std::size_t i = idx (from); i < std::min ({ idx (to), a.size(), b.size() }); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}

// The time release gain (an independent copy of part2.html envShape :37-42, as test_voice_ends): 1 - curveY, the last 0.5 ms
// times a half cosine to 0; a release of 0.5 ms is only the half cosine.
double relGain (double u, double c, double ms)
{
    if (u >= 1.0)
        return 0.0;
    const double uu = std::max (u, 0.0);
    const double rem = 1.0 - uu;
    const bool pure = ms <= 0.5;
    const double fn = pure ? 1.0 : 0.5 / ms;
    const double g = pure ? 1.0 : 1.0 - bd::dsp::curveY (uu, c);
    return rem >= fn ? g : g * (0.5 - 0.5 * std::cos (kPi * rem / fn));
}

// The worst step of the release gain at sr (the slope of the envelope in the bound).
double relSlope (double c, double ms, double sr)
{
    const double rd = ms * 0.001 * sr;
    double m = 0.0;
    for (int k = 0; k <= static_cast<int> (std::ceil (rd)) + 1; ++k)
        m = std::max (m, std::fabs (relGain ((k + 1) / rd, c, ms) - relGain (k / rd, c, ms)));
    return m;
}

// The worst step of the 5 ms half cosine of a cut (all sound off, a steal).
double killSlope (double sr) { return 0.5 * kPi / (0.005 * sr); }

// The bound of plan C3 for a sound s that ends with a gain of slope gainSlope from `from` on, against the reference (the same
// sound without the end): 1.5 x (the steps of the reference + its level x the gain slope), both over [from, to).
double boundOf (const Vec& ref, int from, int to, double gainSlope)
{
    return 1.5 * (maxStep (ref, from, to) + static_cast<double> (peakOf (ref, from, to)) * gainSlope);
}

constexpr int kStyleTrigger = 0, kStyleNote = 1;
}

// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_note_start_fades_in_without_a_click")
{
    for (const double sr : kRates)
        for (const Kind kind : { Kind::factory, Kind::shaped })
            for (const double outDb : { 0.0, -6.0 })
            {
                INFO ("sr " << sr << " kind " << static_cast<int> (kind) << " outDb " << outDb);
                Rig rig (sr, kind, 100.0, kStyleNote, outDb);
                const int on = rig.ms (200) + 17;   // after the outDb smoothing, inside a block
                const auto out = rig.run (on + rig.ms (20), { noteOn (on) });
                CHECK (peakOf (out.l, 0, on) == 0.0f);   // silence before
                CHECK (peakOf (out.l, on, on + rig.ms (5)) > 0.01f);
                // the entry: a 0.5 ms half cosine (plan C1) times the sound; the sound's own steps are taken after the entry
                const int entry = on + rig.ms (0.5) + 2;
                const double tone = maxStep (out.l, entry, on + rig.ms (5));
                const double level = peakOf (out.l, on, on + rig.ms (2));
                const double bound = 1.5 * (tone + level * 0.5 * kPi / (0.0005 * sr));
                INFO ("start step " << maxStep (out.l, on, entry) << " bound " << bound);
                CHECK (maxStep (out.l, on, entry) <= bound);
                CHECK (maxStep (out.r, on, entry) <= bound);
                CHECK (std::abs (out.l[idx (on)]) <= bound);   // the first sample comes from silence
            }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_key_up_anywhere_has_no_click_and_ends_in_exact_silence")
{
    // the key up: before the attack peak, inside the extra segment, after the sustain (the shaped sound) / late on the way
    // down (the factory, its sustain is the end at 1200 ms)
    struct Up { Kind kind; double ms; };
    for (const double sr : kRates)
        for (const Up up : { Up { Kind::factory, 0.2 }, Up { Kind::factory, 100.0 }, Up { Kind::factory, 900.0 },
                             Up { Kind::shaped, 3.0 }, Up { Kind::shaped, 120.0 }, Up { Kind::shaped, 400.0 } })
            for (const double relMs : { 0.5, 5.0, 100.0 })
            {
                INFO ("sr " << sr << " kind " << static_cast<int> (up.kind) << " key up " << up.ms << " release " << relMs);
                const double outDb = relMs == 5.0 ? -3.0 : 0.0;
                Rig rig (sr, up.kind, relMs, kStyleNote, outDb);
                Rig held (sr, up.kind, relMs, kStyleNote, outDb);
                const int on = rig.ms (200) + 5;
                const int off = on + rig.ms (up.ms);
                const int end = off + static_cast<int> (std::ceil (relMs * 0.001 * sr)) + 2;
                const int total = end + rig.ms (50);
                const auto out = rig.run (total, { noteOn (on), noteOff (off) });
                const auto ref = held.run (total, { noteOn (on) });

                CHECK (maxDiff (out.l, ref.l, 0, off) == 0.0f);   // nothing changes before the key up
                CHECK (peakOf (out.l, on, off + 1) > 0.0f);       // it sounded
                if (up.ms >= 3.0)
                    CHECK (peakOf (ref.l, off - rig.ms (2), off) > 0.02f);
                // the release multiplies the live sound: no step above 1.5 x (the sound's steps + its level x the gain slope)
                const int from = std::max (on, off - rig.ms (10));
                const double slope = relSlope (rig.p->curves().release.c, relMs, sr);
                const double bound = boundOf (ref.l, from, end, slope);
                const double boundR = boundOf (ref.r, from, end, slope);
                INFO ("step " << maxStep (out.l, from, total) << " bound " << bound);
                CHECK (maxStep (out.l, from, total) <= bound);
                CHECK (maxStep (out.r, from, total) <= boundR);
                // the end is exactly 0 and stays 0
                CHECK (peakOf (out.l, end) == 0.0f);
                CHECK (peakOf (out.r, end) == 0.0f);
            }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_trigger_releases_after_the_sustain_dot")
{
    for (const double sr : kRates)
        for (const Kind kind : { Kind::factory, Kind::shaped })
            for (const double relMs : { 0.5, 5.0, 100.0 })
            {
                INFO ("sr " << sr << " kind " << static_cast<int> (kind) << " release " << relMs);
                Rig rig (sr, kind, relMs, kStyleTrigger, 0.0);
                Rig withOff (sr, kind, relMs, kStyleTrigger, 0.0);
                Rig held (sr, kind, relMs, kStyleNote, 0.0);
                const double thMs = bd::buildNoteTake (rig.p->currentSpec(), 0)->th;
                const int on = rig.ms (200) + 3;
                const int th = on + rig.ms (thMs);
                const int end = th + static_cast<int> (std::ceil (relMs * 0.001 * sr)) + 3;
                const int total = end + rig.ms (100);
                const auto out = rig.run (total, { noteOn (on) });
                const auto ref = held.run (total, { noteOn (on) });

                // the key up is ignored, early or late
                CHECK (maxDiff (out.l, withOff.run (total, { noteOn (on), noteOff (on + rig.ms (30)) }).l) == 0.0f);
                // up to the sustain dot it is the held note
                CHECK (maxDiff (out.l, ref.l, 0, th - rig.ms (5)) == 0.0f);
                // then the release: after th + r exact silence, while the held note still sounds (the shaped sustain)
                CHECK (peakOf (out.l, end) == 0.0f);
                CHECK (peakOf (out.r, end) == 0.0f);
                if (kind == Kind::shaped)
                {
                    CHECK (peakOf (ref.l, end, end + rig.ms (50)) > 0.05f);
                    CHECK (peakOf (out.l, th - rig.ms (2), th) > 0.05f);
                }
                const int from = th - rig.ms (10);
                const double bound = boundOf (ref.l, from, end, relSlope (rig.p->curves().release.c, relMs, sr));
                INFO ("step " << maxStep (out.l, from, total) << " bound " << bound);
                CHECK (maxStep (out.l, from, total) <= bound);
            }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_steal_fast_repeats_have_no_click")
{
    // the same key again and again; the old voice goes out with the 5 ms half cosine, the new one comes in with its entry.
    // Three patterns: (a) on top of a held note, 6 ms later, and right after a key up (inside its release); (b) hits 2 ms
    // apart: every cut comes while the voices cut before still fade (up to three fades and the new hit at once); (c) hits 32
    // and 41 ms apart, in phase on a sound at the ceiling (the W4-A measure: the ceiling duck of the cut voice). Each also with
    // the ceiling at -6 dB (the take is limited to it as well, so old + new go over it and the duck works). The bound is the
    // one of two voices for every pattern (before the fix (b) stepped 0.28 and (c) 0.46 against 0.17 and 0.40 at 48 kHz): a
    // fade that is still running when the next cut comes keeps running, and the duck comes in as a 0.5 ms half cosine
    // (voice_engine.cpp planDuck). The sum stays under the ceiling (the takes of the plugin enter over 0.5 ms, so the duck is
    // in time). Last: the end is exact silence.
    const std::vector<double> patterns[] = { { 0, 30, 36 }, { 0, 2, 4, 6, 8, 10 }, { 0, 32 } };   // ms after the first hit
    for (const double sr : kRates)
        for (const Kind kind : { Kind::factory, Kind::shaped })
            for (const int style : { kStyleNote, kStyleTrigger })
                for (const double ceilDb : { -0.3, -6.0 })
                    for (std::size_t pi = 0; pi < std::size (patterns); ++pi)
                    {
                        INFO ("sr " << sr << " kind " << static_cast<int> (kind) << " style " << style << " ceiling " << ceilDb
                                    << " pattern " << pi);
                        const double relMs = 20.0;
                        Rig rig (sr, kind, relMs, style, 0.0);
                        Rig single (sr, kind, relMs, kStyleNote, 0.0);
                        for (Rig* r : { &rig, &single })
                        {
                            setPlain (*r->p, "outCeiling", ceilDb);
                            r->p->pollParams();
                            REQUIRE (r->p->takeStore().renderNow (0));
                        }
                        const int on = rig.ms (200) + 9;
                        const int lastOn = on + rig.ms (41);
                        const int lastOff = lastOn + rig.ms (300);
                        std::vector<Event> ev;
                        for (const double h : patterns[pi])
                            ev.push_back (noteOn (on + rig.ms (h)));
                        ev.push_back (noteOff (on + rig.ms (40)));
                        ev.push_back (noteOn (lastOn));
                        ev.push_back (noteOff (lastOff));
                        const double thMs = bd::buildNoteTake (rig.p->currentSpec(), 0)->th;
                        const int stop = style == kStyleNote ? lastOff : lastOn + rig.ms (thMs);
                        const int end = stop + static_cast<int> (std::ceil (relMs * 0.001 * sr)) + 3;
                        const int total = end + rig.ms (50);
                        const auto out = rig.run (total, ev);
                        const auto ref = single.run (total, { noteOn (on) });   // one note held: the sound under every gain

                        // old (cut and released) + new (entering): the steps of every sound + the level x (cut + release +
                        // entry slope, the entry slope also bounds the 0.5 ms duck)
                        const double gains = killSlope (sr) + relSlope (rig.p->curves().release.c, relMs, sr) + 0.5 * kPi / (0.0005 * sr);
                        const double bound = 1.5 * (2.0 * maxStep (ref.l, on, total) + 2.0 * peakOf (ref.l, on, total) * gains);
                        const int worst = argMaxStep (out.l, on, total);
                        INFO ("step " << maxStep (out.l, on, total) << " bound " << bound << " at ms " << (worst - on) * 1000.0 / sr
                              << " x " << out.l[idx (worst - 1)] << " -> " << out.l[idx (worst)]);
                        CHECK (maxStep (out.l, on, total) <= bound);
                        CHECK (maxStep (out.r, on, total) <= 1.5 * (2.0 * maxStep (ref.r, on, total) + 2.0 * peakOf (ref.r, on, total) * gains));
                        const double ceiling = std::pow (10.0, ceilDb / 20.0);
                        CHECK (peakOf (out.l) <= ceiling + 1e-6);
                        CHECK (peakOf (out.r) <= ceiling + 1e-6);
                        CHECK (peakOf (out.l, lastOn, lastOn + rig.ms (20)) > 0.02f);
                        CHECK (peakOf (out.l, end) == 0.0f);
                        CHECK (peakOf (out.r, end) == 0.0f);
                    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_all_sound_off_is_a_half_cosine_to_exact_silence")
{
    struct At { Kind kind; double ms; };
    for (const double sr : kRates)
        for (const At at : { At { Kind::factory, 3.0 }, At { Kind::factory, 300.0 }, At { Kind::shaped, 3.0 },
                             At { Kind::shaped, 120.0 }, At { Kind::shaped, 400.0 } })
        {
            INFO ("sr " << sr << " kind " << static_cast<int> (at.kind) << " at " << at.ms);
            Rig rig (sr, at.kind, 100.0, kStyleNote, 0.0);
            Rig held (sr, at.kind, 100.0, kStyleNote, 0.0);
            const int on = rig.ms (200) + 11;
            const int cut = on + rig.ms (at.ms);
            const int end = cut + static_cast<int> (std::ceil (0.005 * sr)) + 2;
            const int total = end + rig.ms (50);
            const auto out = rig.run (total, { noteOn (on), soundOff (cut) });
            const auto ref = held.run (total, { noteOn (on) });
            CHECK (maxDiff (out.l, ref.l, 0, cut) == 0.0f);
            CHECK (peakOf (ref.l, cut - rig.ms (2), cut) > 0.02f);
            const int from = std::max (on, cut - rig.ms (10));
            const double bound = boundOf (ref.l, from, end, killSlope (sr));
            INFO ("step " << maxStep (out.l, from, total) << " bound " << bound);
            CHECK (maxStep (out.l, from, total) <= bound);
            CHECK (peakOf (out.l, end) == 0.0f);
            CHECK (peakOf (out.r, end) == 0.0f);
        }
}

// PLAN v3.1 C6 (W2-B): the played picture of the root is what the processor plays for one press of the root key, the key up at
// th + PLAT (note style), the release of envReleaseMs and the curves' c, the trigger release in the trigger style.
TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_played_picture_is_the_processor_output")
{
    for (const Kind kind : { Kind::factory, Kind::shaped })
        for (const int style : { kStyleNote, kStyleTrigger })
            for (const double relMs : { 5.0, 100.0, 700.0 })
            {
                INFO ("kind " << static_cast<int> (kind) << " style " << style << " release " << relMs);
                Rig rig (48000.0, kind, relMs, style, 0.0);
                const auto spec = rig.p->currentSpec();
                const auto take = bd::buildNoteTake (spec, 0);
                const auto opts = bd::playedOptsOf (spec, take->th);
                CHECK (opts.relMs == relMs);
                CHECK (opts.relC == rig.p->curves().release.c);
                const auto played = bd::renderPlayed (*take, opts);
                REQUIRE (played.L.size() > 4800);
                REQUIRE (played.L.back() == 0.0f);

                std::vector<Event> ev { noteOn (0) };
                if (style == kStyleNote)
                    ev.push_back (noteOff (static_cast<int> (std::llround ((take->th + opts.platMs) * 48.0))));
                const int n = static_cast<int> (played.L.size());
                const auto out = rig.run (n + 4800, ev);
                const Vec pl = flushed (played.L);
                const Vec pr = flushed (played.R.empty() ? played.L : played.R);
                const Vec ol = flushed (out.l), orr = flushed (out.r);
                const int d = firstDiff (ol, pl, n);
                INFO ("picture " << n << " samples, th " << take->th << " ms, plat " << opts.platMs << " ms, first difference at " << d);
                CHECK (d == -1);
                CHECK (firstDiff (orr, pr, n) == -1);
                CHECK (peakOf (out.l, n - 1) == 0.0f);   // after the picture's end the processor is silent too
                CHECK (peakOf (out.r, n - 1) == 0.0f);
            }
}

// R1 (review should-1; owner: no click at any end of the sound): every layer of the plugin path starts on its own 0.5 ms
// half cosine and, when it stops before the sound, ends on one. Through the whole processor at 44.1, 48 and 96 kHz, body and
// sub off: a wav at full level on both ends in the sample lane (0.8 cos of 100 Hz, 50 ms, at 3 ms: shorter than the note),
// and the noise with an attack of 0. The step at the start and at the end of the lane stays within the bound of
// plugin_ends_note_start_fades_in_without_a_click: 1.5 x (the lane's own steps + its level x the slope of the 0.5 ms half
// cosine). Before R1 the sample lane jumped by its full level at both ends.
TEST_CASE_METHOD (PluginTestFixture, "plugin_ends_layers_start_and_stop_without_a_click")
{
    std::vector<float> pcm (2400);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<float> (0.8 * std::cos (2.0 * kPi * 100.0 * static_cast<double> (i) / 48000.0));
    const auto smp = bd::makeSample (48000, bd::f32ToB64 (pcm), "r1 edges", 0);
    REQUIRE (smp != nullptr);
    REQUIRE (smp->pcm.size() == 2400);

    enum class Lane { sample, noise };
    for (const double sr : kRates)
        for (const Lane lane : { Lane::sample, Lane::noise })
        {
            INFO ("sr " << sr << " lane " << (lane == Lane::sample ? "sample" : "noise"));
            auto p = makeProcessor (sr, 512, 2);
            p->setLayerSample (smp);
            setPlain (*p, "mixBodyOn", 0.0);
            setPlain (*p, "mixSubOn", 0.0);
            setPlain (*p, "mixHitOn", 0.0);
            setPlain (*p, "mixSampleOn", lane == Lane::sample ? 1.0 : 0.0);
            setPlain (*p, "mixSampleDb", 0.0);
            setPlain (*p, "sampleOffset", 3.0);
            setPlain (*p, "mixNoiseOn", lane == Lane::noise ? 1.0 : 0.0);
            setPlain (*p, "mixNoiseDb", 0.0);
            setPlain (*p, "noiseAttack", 0.0);
            setPlain (*p, "dirtAmount", 0.0);
            setPlain (*p, "playStyle", kStyleTrigger);
            p->pollParams();
            REQUIRE (p->takeStore().renderNow (0));
            REQUIRE (p->takeStore().hasCurrent (0));

            const auto ms = [sr] (double v) { return static_cast<int> (std::lround (v * sr / 1000.0)); };
            const int block = 512;
            const int on = ms (200) + 17;
            const int total = on + ms (300);
            Out out;
            juce::AudioBuffer<float> buffer (2, block);
            for (int pos = 0; pos < total; pos += block)
            {
                const int len = std::min (block, total - pos);
                juce::MidiBuffer midi;
                if (on >= pos && on < pos + len)
                    midi.addEvent (juce::MidiMessage::noteOn (1, kNote, (juce::uint8) 100), on - pos);
                buffer.clear();
                juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, len);
                p->processBlock (view, midi);
                out.l.insert (out.l.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
                out.r.insert (out.r.end(), view.getReadPointer (1), view.getReadPointer (1) + len);
            }
            const double slope = 0.5 * kPi / (0.0005 * sr);

            // the start of the lane
            const int start = on + (lane == Lane::sample ? ms (3) : 0);
            const int entry = start + ms (0.5) + 2;
            const double toneIn = maxStep (out.l, entry, entry + ms (5));
            const double levelIn = peakOf (out.l, start, start + ms (2));
            REQUIRE (levelIn > 0.01);
            const double boundIn = 1.5 * (toneIn + levelIn * slope);
            INFO ("start step " << maxStep (out.l, start - 4, entry) << " at " << argMaxStep (out.l, start - 4, entry) - start
                  << " bound " << boundIn << " level " << levelIn);
            CHECK (maxStep (out.l, start - 4, entry) <= boundIn);
            CHECK (maxStep (out.r, start - 4, entry) <= boundIn);

            if (lane == Lane::sample)
            {
                // the end of the lane (50 ms after its start), then silence
                const int end = start + ms (50);
                const int fadeFrom = end - ms (0.5) - 4;
                const double toneOut = maxStep (out.l, end - ms (5), fadeFrom);
                const double levelOut = peakOf (out.l, end - ms (2), end);
                REQUIRE (levelOut > 0.01);
                const double boundOut = 1.5 * (toneOut + levelOut * slope);
                INFO ("end step " << maxStep (out.l, fadeFrom, end + 8) << " at " << argMaxStep (out.l, fadeFrom, end + 8) - end
                      << " bound " << boundOut << " level " << levelOut);
                CHECK (maxStep (out.l, fadeFrom, end + 8) <= boundOut);
                CHECK (maxStep (out.r, fadeFrom, end + 8) <= boundOut);
                CHECK (peakOf (out.l, end + 8, end + ms (20)) < 1.0e-3f);
            }
        }
}
