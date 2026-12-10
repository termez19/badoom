// W5-A: hearing a snapshot (PLAN v3.1 C11, C3, C15). Processor::previewSnapshot gives a second voice the root take of a
// snapshot; it presses at the start of the next block, mixes in before outDb, and leaves the main voice alone. The reference
// is a second processor that has the snapshot's sound as its own and plays the same note by MIDI at the same sample: the
// output must be the same. The ends follow C3 (release to exact 0, no step above the bound of test_plugin_ends). The takes
// are let go on the message thread only (collectPreview), once the audio thread is done with them.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/dsp/curves.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr int kNote = 33;   // the root: semi 0
constexpr double kPi = 3.14159265358979323846;
constexpr double kRates[] = { 44100.0, 48000.0, 96000.0 };

using Vec = std::vector<float>;
using TakePtr = std::shared_ptr<const bd::NoteTake>;

struct Out
{
    Vec l, r;
};

struct Midi
{
    int at;
    juce::MidiMessage msg;
};

Midi noteOn (int at) { return { at, juce::MidiMessage::noteOn (1, kNote, (juce::uint8) 100) }; }
Midi noteOff (int at) { return { at, juce::MidiMessage::noteOff (1, kNote) }; }

// A preview request, made between blocks: `at` must be a block start (the request starts there).
struct Press
{
    int at;
    TakePtr take;
    double relMs;
    double relC;
    bd::PlayStyle style;
    bool down;
};

enum class Kind { factory, shaped };

struct Rig
{
    std::unique_ptr<bd::plugin::Processor> p;
    double sr;
    int block;
    juce::AudioBuffer<float> buffer;

    // The factory sound (Start 808), or the shaped one of test_plugin_ends (an 8 ms attack to 0.5, an extra dot, the
    // sustain held at 0.3 from 250 ms, dirt 0).
    Rig (double sampleRate, Kind kind, double relMs, int style, double outDb, int blockSize = 512)
        : p (makeProcessor (sampleRate, blockSize, 2)), sr (sampleRate), block (blockSize), buffer (2, blockSize)
    {
        if (kind == Kind::shaped)
        {
            p->setCurves (p->curves().pitch, { { 0, 0, 0 }, { 8, 0.5, 0 }, { 100, 0.35, 0 }, { 250, 0.3, 0 } }, 3, -0.3);
            setPlain (*p, "envAttackMs", 8);
            setPlain (*p, "envAttackLevel", 0.5);
            setPlain (*p, "envSustainMs", 250);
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
    int blocks (double v) const { return (ms (v) / block) * block; }   // a block start near v ms

    // The snapshot of this rig's sound: a deep copy of its root take (what W7-B keeps per snapshot).
    TakePtr snapshotTake() const { return TakePtr (bd::buildNoteTake (p->currentSpec(), 0)); }
    double relC() const { return p->curves().release.c; }

    Out run (int total, const std::vector<Midi>& midiEvents, const std::vector<Press>& presses = {})
    {
        Out out;
        out.l.reserve (static_cast<std::size_t> (total));
        out.r.reserve (static_cast<std::size_t> (total));
        for (int pos = 0; pos < total; pos += block)
        {
            const int len = std::min (block, total - pos);
            for (const auto& pr : presses)
                if (pr.at >= pos && pr.at < pos + len)
                {
                    REQUIRE (pr.at == pos);
                    CHECK (p->previewSnapshot (pr.take, pr.relMs, pr.relC, pr.style, pr.down));
                }
            juce::MidiBuffer midi;
            for (const auto& e : midiEvents)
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

double maxStep (const Vec& v, int from, int to)
{
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t> (idx (from), 1); i < std::min (idx (to), v.size()); ++i)
        m = std::max (m, std::fabs (static_cast<double> (v[i]) - static_cast<double> (v[i - 1])));
    return m;
}

float maxDiff (const Vec& a, const Vec& b, int from = 0, int to = INT32_MAX)
{
    float m = 0.0f;
    for (std::size_t i = idx (from); i < std::min ({ idx (to), a.size(), b.size() }); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}

Vec sum (const Vec& a, const Vec& b)
{
    Vec o (a.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        o[i] = a[i] + b[i];
    return o;
}

// The time release gain and its worst step (an independent copy of part2.html envShape :37-42, as test_plugin_ends).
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

double relSlope (double c, double ms, double sr)
{
    const double rd = ms * 0.001 * sr;
    double m = 0.0;
    for (int k = 0; k <= static_cast<int> (std::ceil (rd)) + 1; ++k)
        m = std::max (m, std::fabs (relGain ((k + 1) / rd, c, ms) - relGain (k / rd, c, ms)));
    return m;
}

double killSlope (double sr) { return 0.5 * kPi / (0.005 * sr); }

constexpr int kStyleTrigger = 0, kStyleNote = 1;
}

// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "plugin_preview_press_plays_the_snapshot_take_and_the_release_ends_in_exact_zero")
{
    // The current sound is the factory one, the snapshot is the shaped one: the preview sounds like the shaped processor
    // playing the root by MIDI at the same sample, the press starts at the block start (<= 1 block, C15), the key up is the
    // release of the snapshot (C3: exact 0 after it). Note style and trigger style (the release after the sustain dot).
    for (const double sr : kRates)
        for (const int style : { kStyleNote, kStyleTrigger })
            for (const double relMs : { 0.5, 5.0, 100.0 })
            {
                INFO ("sr " << sr << " style " << style << " release " << relMs);
                Rig cur (sr, Kind::factory, 30.0, kStyleNote, 0.0);
                Rig snap (sr, Kind::shaped, relMs, style, 0.0);
                const auto take = snap.snapshotTake();
                const auto st = style == kStyleTrigger ? bd::PlayStyle::trigger : bd::PlayStyle::note;
                const int on = cur.blocks (200) + cur.block;
                const int off = on + cur.blocks (400);
                const int stop = style == kStyleNote ? off : on + snap.ms (take->th);
                const int end = stop + static_cast<int> (std::ceil (relMs * 0.001 * sr)) + 3;
                const int total = end + cur.ms (60);
                const auto hits0 = cur.p->playInfo().hits;

                const auto out = cur.run (total, {}, { { on, take, relMs, snap.relC(), st, true },
                                                       { off, take, relMs, snap.relC(), st, false } });
                const auto ref = snap.run (total, { noteOn (on), noteOff (off) });

                CHECK (peakOf (out.l, 0, on) == 0.0f);
                CHECK (peakOf (out.l, on, on + cur.ms (20)) > 0.05f);   // it sounds from the block of the press
                INFO ("max diff " << maxDiff (out.l, ref.l));
                CHECK (maxDiff (out.l, ref.l) <= 1e-6f);
                CHECK (maxDiff (out.r, ref.r) <= 1e-6f);
                CHECK (peakOf (out.l, end) == 0.0f);
                CHECK (peakOf (out.r, end) == 0.0f);
                CHECK (cur.p->playInfo().hits == hits0);   // the main voice's PlayInfo did not move
            }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_preview_main_voice_is_untouched_and_out_db_applies")
{
    // The main voice plays the factory sound by MIDI (on, a re-hit, off) while the snapshot is held and let go: the output
    // is the main voice alone plus the snapshot alone, at 0 dB and at -6 dB (outDb comes after the mix, like for the main).
    for (const double sr : { 44100.0, 96000.0 })
        for (const double outDb : { 0.0, -6.0 })
        {
            INFO ("sr " << sr << " outDb " << outDb);
            Rig mixed (sr, Kind::factory, 30.0, kStyleNote, outDb);
            Rig alone (sr, Kind::factory, 30.0, kStyleNote, outDb);
            Rig snap (sr, Kind::shaped, 40.0, kStyleNote, outDb);
            const auto take = snap.snapshotTake();
            const int on = mixed.ms (200) + 11;
            const int pOn = mixed.blocks (230);
            const int pOff = mixed.blocks (600);
            const std::vector<Midi> main { noteOn (on), noteOn (on + mixed.ms (150)), noteOff (on + mixed.ms (500)) };
            const int total = mixed.ms (900);

            const auto out = mixed.run (total, main, { { pOn, take, 40.0, snap.relC(), bd::PlayStyle::note, true },
                                                       { pOff, take, 40.0, snap.relC(), bd::PlayStyle::note, false } });
            const auto a = alone.run (total, main);
            const auto b = snap.run (total, { noteOn (pOn), noteOff (pOff) });

            CHECK (peakOf (b.l, pOn, pOff) > 0.05f);
            CHECK (peakOf (a.l, pOn, pOff) > 0.05f);
            INFO ("max diff " << maxDiff (out.l, sum (a.l, b.l)));
            CHECK (maxDiff (out.l, sum (a.l, b.l)) <= 2e-6f);
            CHECK (maxDiff (out.r, sum (a.r, b.r)) <= 2e-6f);
            CHECK (mixed.p->playInfo().hits == alone.p->playInfo().hits);
            CHECK (mixed.p->playInfo().held == alone.p->playInfo().held);
        }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_preview_fast_presses_have_no_click_and_takes_are_let_go_off_the_audio_thread")
{
    // Fast presses like a user on the snapshot cells: the same cell again while held (a steal), again inside its release,
    // then another cell while the first one still sounds. Bound as plugin_ends_steal_fast_repeats_have_no_click: the steps
    // of both sounds + their level x (cut + release + entry slope). The end is exact 0. Then the message thread lets the
    // first take go (the test holds the last reference), the current one stays.
    for (const double sr : kRates)
        for (const int style : { kStyleNote, kStyleTrigger })
        {
            INFO ("sr " << sr << " style " << style);
            const double relMs = 20.0;
            const int blockSize = 64;
            const auto st = style == kStyleTrigger ? bd::PlayStyle::trigger : bd::PlayStyle::note;
            Rig cur (sr, Kind::factory, relMs, kStyleNote, 0.0, blockSize);
            Rig snapA (sr, Kind::shaped, relMs, kStyleNote, 0.0, blockSize);
            Rig snapB (sr, Kind::factory, relMs, kStyleNote, 0.0, blockSize);
            auto takeA = snapA.snapshotTake();
            auto takeB = snapB.snapshotTake();
            const double cA = snapA.relC(), cB = snapB.relC();

            const int on = cur.blocks (200);
            const auto at = [&] (double v) { return on + cur.blocks (v); };
            const int lastOff = at (700);
            std::vector<Press> presses { { on, takeA, relMs, cA, st, true },          { at (6), takeA, relMs, cA, st, true },
                                         { at (12), takeA, relMs, cA, st, false },    { at (16), takeA, relMs, cA, st, true },
                                         { at (300), takeA, relMs, cA, st, false },   { at (310), takeB, relMs, cB, st, true },
                                         { at (315), takeB, relMs, cB, st, false },   { at (330), takeB, relMs, cB, st, true },
                                         { lastOff, takeB, relMs, cB, st, false } };
            const double thB = takeB->th;
            const int stop = style == kStyleNote ? lastOff : at (330) + cur.ms (thB);
            const int end = stop + static_cast<int> (std::ceil (relMs * 0.001 * sr)) + 3;
            const int total = std::max (end, lastOff + cur.block) + cur.ms (50);
            const auto out = cur.run (total, {}, presses);
            const auto refA = snapA.run (total, { noteOn (on) });   // each sound held: the sound under every gain
            const auto refB = snapB.run (total, { noteOn (on) });

            const double gains = killSlope (sr) + std::max (relSlope (cA, relMs, sr), relSlope (cB, relMs, sr))
                                 + 0.5 * kPi / (0.0005 * sr);
            const double tone = std::max (maxStep (refA.l, on, total), maxStep (refB.l, on, total));
            const double level = std::max (peakOf (refA.l, on, total), peakOf (refB.l, on, total));
            const double bound = 1.5 * (2.0 * tone + 2.0 * level * gains);
            INFO ("step " << maxStep (out.l, on, total) << " bound " << bound);
            CHECK (maxStep (out.l, on, total) <= bound);
            CHECK (maxStep (out.r, on, total) <= bound);
            CHECK (peakOf (out.l, at (330), at (330) + cur.ms (20)) > 0.02f);
            CHECK (peakOf (out.l, end) == 0.0f);
            CHECK (peakOf (out.r, end) == 0.0f);

            // takeA: every request taken, not current, no voice on it -> let go; takeB is the current slot and stays.
            presses.clear();   // the test's own copies
            CHECK (cur.p->collectPreview() == 1);
            CHECK (takeA.use_count() == 1);
            CHECK (takeB.use_count() == 2);
            cur.p.reset();   // the processor goes: it gives the last one back
            CHECK (takeB.use_count() == 1);
        }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_preview_queue_and_slot_limits_without_an_audio_thread")
{
    // No processBlock runs: nothing can be let go. A null take is refused, the slots fill (8 takes), the queue fills
    // (16 requests); once blocks run again (one request per block) and the voice is done, everything but the current goes.
    Rig cur (48000.0, Kind::factory, 5.0, kStyleNote, 0.0, 128);
    CHECK_FALSE (cur.p->previewSnapshot (nullptr, 5.0, 0.0, bd::PlayStyle::note, true));

    std::vector<TakePtr> takes;
    for (int i = 0; i < bd::plugin::Processor::kPreviewSlots + 1; ++i)
        takes.push_back (cur.snapshotTake());
    for (int i = 0; i < bd::plugin::Processor::kPreviewSlots; ++i)
        CHECK (cur.p->previewSnapshot (takes[static_cast<std::size_t> (i)], 5.0, 0.0, bd::PlayStyle::note, true));
    CHECK_FALSE (cur.p->previewSnapshot (takes.back(), 5.0, 0.0, bd::PlayStyle::note, true));   // no free slot
    CHECK (cur.p->previewSnapshot (takes.front(), 5.0, 0.0, bd::PlayStyle::note, true));         // its slot again
    int queued = bd::plugin::Processor::kPreviewSlots + 1;
    while (queued < bd::plugin::Processor::kPreviewQueue)
    {
        CHECK (cur.p->previewSnapshot ({}, 5.0, 0.0, bd::PlayStyle::note, false));   // a key up needs no take
        ++queued;
    }
    CHECK_FALSE (cur.p->previewSnapshot ({}, 5.0, 0.0, bd::PlayStyle::note, false));   // the queue is full
    CHECK (cur.p->collectPreview() == bd::plugin::Processor::kPreviewSlots);

    const auto out = cur.run (cur.block * (bd::plugin::Processor::kPreviewQueue + 20), {});
    CHECK (peakOf (out.l) > 0.05f);
    CHECK (cur.p->collectPreview() == 1);   // the last pressed (takes[0], current) stays
    CHECK (takes.front().use_count() == 2);
    for (std::size_t i = 1; i < takes.size(); ++i)
        CHECK (takes[i].use_count() == 1);
}
