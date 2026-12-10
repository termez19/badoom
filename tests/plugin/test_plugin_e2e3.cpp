// W4-B: step 3 batch A through processBlock, the plugin as a whole: the layer (noise, click, user sample), the hold mark,
// the release by time, the state. Every test drives MIDI and the host parameters like a DAW and looks at the output buffer.
// The runner has no message loop: tests call pollParams() themselves and publish the takes with renderNow.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/master/master_limit.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr int kNote = 33;   // semi 0, the picture as drawn

struct Event
{
    int at;   // sample, from the start of the run() call
    juce::MidiMessage msg;
};

Event noteOn (int at, int note = kNote) { return { at, juce::MidiMessage::noteOn (1, note, (juce::uint8) 100) }; }
Event noteOff (int at, int note = kNote) { return { at, juce::MidiMessage::noteOff (1, note) }; }

struct Out
{
    std::vector<float> l, r;
};

struct Rig
{
    std::unique_ptr<bd::plugin::Processor> p;
    double sr;
    int block, channels;
    juce::AudioBuffer<float> buffer;

    Rig (double sampleRate = 48000.0, int blockSize = 512, int outChannels = 2)
        : p (makeProcessor (sampleRate, blockSize, outChannels)),
          sr (sampleRate), block (blockSize), channels (outChannels), buffer (outChannels, blockSize)
    {
    }

    int ms (double v) const { return static_cast<int> (std::lround (v * sr / 1000.0)); }

    // The takes of the current spec are published (the poll, then the render of semi 0 on this thread).
    void settle (int semi = 0)
    {
        p->pollParams();
        REQUIRE (p->takeStore().renderNow (semi));
        REQUIRE (p->takeStore().hasCurrent (semi));
    }

    Out run (int total, const std::vector<Event>& events = {})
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
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), channels, len);
            p->processBlock (view, midi);
            out.l.insert (out.l.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
            if (channels > 1)
                out.r.insert (out.r.end(), view.getReadPointer (1), view.getReadPointer (1) + len);
        }
        return out;
    }
};

using Vec = std::vector<float>;

float peakOf (const Vec& v, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

double rmsOf (const Vec& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    to = std::min (to, v.size());
    for (std::size_t i = from; i < to; ++i)
        s += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    return to > from ? std::sqrt (s / static_cast<double> (to - from)) : 0.0;
}

bool allFinite (const Vec& v)
{
    return std::all_of (v.begin(), v.end(), [] (float x) { return std::isfinite (x); });
}

float maxDiff (const Vec& a, const Vec& b, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    REQUIRE (a.size() == b.size());
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, a.size()); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}

float maxStep (const Vec& v, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = std::max<std::size_t> (from, 1); i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i] - v[i - 1]));
    return m;
}

// A decaying noisy click as a user sample, 48 kHz, 50 ms.
std::shared_ptr<const bd::LayerSample> makeHit (const char* name = "hit", int frames = 2400)
{
    std::vector<float> pcm (static_cast<std::size_t> (frames));
    std::uint32_t rng = 99u;
    for (int i = 0; i < frames; ++i)
    {
        rng = rng * 1664525u + 1013904223u;
        const double noise = (static_cast<double> ((rng >> 8) & 0xffff) / 32768.0) - 1.0;
        pcm[static_cast<std::size_t> (i)] = static_cast<float> (0.8 * std::exp (-i / 400.0) * (0.6 * noise + 0.4 * std::sin (0.3 * i)));
    }
    auto s = bd::makeSample (48000, bd::f32ToB64 (pcm), name, bd::kMaxSampleFrames);
    REQUIRE (s != nullptr);
    return s;
}

// The amp curve of the hold tests: a short attack to 0.5 (under the limiter), the hold dot at gain s (t 250, marked: index 2).
// PLAN v3.1 C2 (W3-A): in the v4 envelope the held dot is the sustain, the last dot, and the attack and the sustain are host
// parameters (they win over the curves), so the old tail after the mark is gone and setHold sets the four rows as well.
std::vector<bd::Dot> holdAmp (double s)
{
    return { { 0, 0, 0 }, { 8, 0.5, 0 }, { 250, s, 0 } };
}

void setHold (bd::plugin::Processor& p, double s, double relC = -0.3)
{
    p.setCurves (p.curves().pitch, holdAmp (s), 2, relC);
    setPlain (p, "envAttackMs", 8);
    setPlain (p, "envAttackLevel", 0.5);
    setPlain (p, "envSustainMs", 250);
    setPlain (p, "envSustainLevel", s);
}

// The spec of the processor with the layer switched off (the same everything else). PLAN v3.1 C1/C5 (W3-A): the plugin path
// plays the mix lanes, so the tick, sample and noise lanes go off as well.
bd::SoundSpec layerOff (bd::SoundSpec s)
{
    s.layer.noise.level = 0;
    s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::off;
    s.mix.noise.on = false;
    s.mix.hit.on = false;
    s.mix.sample.on = false;
    return s;
}
}

// ---------------------------------------------------------------------------------------------------------------------
// The layer
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_noise_changes_the_main_and_not_the_sub")
{
    const int total = 19000;   // 396 ms, inside the render length (410 ms since step 5): the whole take plays
    Rig off;
    setPlain (*off.p, "playStyle", 0.0);
    off.settle();
    const auto a = off.run (total, { noteOn (0) });

    Rig on;
    setPlain (*on.p, "playStyle", 0.0);
    // PLAN v3.1 C5 (W3-A): the noise level is the noise lane of the mix (noiseLevel is a legacy row); 0 dB = the old level 1
    setPlain (*on.p, "mixNoiseOn", 1);
    setPlain (*on.p, "mixNoiseDb", 0.0);
    on.settle();
    const auto b = on.run (total, { noteOn (0) });

    CHECK (allFinite (b.l));
    // the layer is heard: the output differs from the layer off one
    CHECK (maxDiff (a.l, b.l) > 0.02f);

    // the offline render of the same specs: the layer lives in the main, the sub is the same, out - main == sub * subGain
    const auto specOn = on.p->currentSpec();
    const auto specOff = layerOff (specOn);
    const auto partsOn = bd::renderSoundParts (specOn);
    const auto partsOff = bd::renderSoundParts (specOff);
    REQUIRE (partsOn.sub.size() > 0);
    REQUIRE (partsOn.sub.size() == partsOff.sub.size());
    CHECK (partsOn.subGain == partsOff.subGain);
    float subDiff = 0.0f;
    for (std::size_t i = 0; i < partsOn.sub.size(); ++i)
        subDiff = std::max (subDiff, std::abs (partsOn.sub[i] - partsOff.sub[i]));
    CHECK (subDiff == 0.0f);
    float mainDiff = 0.0f, splitErr = 0.0f;
    for (std::size_t i = 0; i < partsOn.main.size(); ++i)
    {
        mainDiff = std::max (mainDiff, std::abs (partsOn.main[i] - partsOff.main[i]));
        splitErr = std::max (splitErr, std::abs ((partsOn.samples[i] - partsOn.main[i]) - partsOn.sub[i]));
    }
    CHECK (mainDiff > 0.02f);
    CHECK (splitErr < 1e-5f);

    // the plugin plays exactly the take of its spec (the layer is inside the take), sample for sample
    const auto takeOn = bd::buildNoteTake (specOn, 0);
    const auto takeOff = bd::buildNoteTake (specOff, 0);
    REQUIRE (takeOn->o.size() >= static_cast<std::size_t> (total));
    REQUIRE (takeOff->o.size() >= static_cast<std::size_t> (total));
    CHECK (maxDiff (b.l, Vec (takeOn->o.begin(), takeOn->o.begin() + total)) == 0.0f);
    CHECK (maxDiff (a.l, Vec (takeOff->o.begin(), takeOff->o.begin() + total)) == 0.0f);

    // before the master the layer is in the main only: the unscaled sub of the note is the same, the main is not
    const auto pmOn = bd::buildPreMaster (specOn, 0);
    const auto pmOff = bd::buildPreMaster (specOff, 0);
    REQUIRE (pmOn.oSub.size() > 0);
    CHECK (pmOn.oSub == pmOff.oSub);
    REQUIRE (pmOn.oMain.size() == pmOff.oMain.size());
    float preDiff = 0.0f;
    for (std::size_t i = 0; i < pmOn.oMain.size(); ++i)
        preDiff = std::max (preDiff, std::abs (pmOn.oMain[i] - pmOff.oMain[i]));
    CHECK (preDiff > 0.02f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_click_and_loaded_sample_sound_at_the_offset")
{
    const int total = 12000;   // 250 ms
    for (const int source : { 1, 2 })
    {
        for (const double hitLevel : { 1.0, 0.3 })
        for (const double offsetMs : { 0.0, 8.0 })
        {
            INFO ("source " << source << " offset " << offsetMs);
            Rig off;
            setPlain (*off.p, "playStyle", 0.0);
            off.settle();
            const auto a = off.run (total, { noteOn (0) });

            Rig on;
            setPlain (*on.p, "playStyle", 0.0);
            // PLAN v3.1 C5 (W3-A): the tick and the sample are their own mix lanes (hitSource/hitLevel are legacy rows); the
            // offset of the sample is sampleOffset, the tick keeps hitOffset.
            const double db = 20.0 * std::log10 (hitLevel);
            setPlain (*on.p, source == 1 ? "mixHitOn" : "mixSampleOn", 1);
            setPlain (*on.p, source == 1 ? "mixHitDb" : "mixSampleDb", db);
            setPlain (*on.p, source == 1 ? "hitOffset" : "sampleOffset", offsetMs);
            if (source == 2)
                on.p->setLayerSample (makeHit());
            on.settle();
            const auto b = on.run (total, { noteOn (0) });
            CHECK (allFinite (b.l));

            const std::size_t at = static_cast<std::size_t> (on.ms (offsetMs));
            // audible right after its start (within 15 ms of the offset)
            CHECK (maxDiff (a.l, b.l, at, at + static_cast<std::size_t> (on.ms (15))) > 0.02f);
            if (offsetMs > 0.0)
            {
                // and silent before it: the hit only starts at its offset. The last 1 ms (48 samples) before the onset is left
                // out: the 4x decimation filter of the render rings a little before a hard edge.
                CHECK (maxDiff (a.l, b.l, 0, at - static_cast<std::size_t> (on.ms (1.0))) == 0.0f);
            }
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_a_silent_layer_is_the_old_sound_bit_for_bit")
{
    // level 0 and source off, every other layer value moved: not one sample differs from a fresh instance
    const int total = 24000;
    Rig fresh;
    fresh.settle();
    const auto a = fresh.run (total, { noteOn (0), noteOff (12000) });

    Rig moved;
    setPlain (*moved.p, "noiseLevel", 0.0);
    setPlain (*moved.p, "noiseType", 2);
    setPlain (*moved.p, "noiseFreq", 400);
    setPlain (*moved.p, "noiseFreqEnd", 9000);
    setPlain (*moved.p, "noiseSweep", 300);
    setPlain (*moved.p, "noiseQ", 6);
    setPlain (*moved.p, "noiseAttack", 40);
    setPlain (*moved.p, "noiseHold", 100);
    setPlain (*moved.p, "noiseDecay", 900);
    setPlain (*moved.p, "hitSource", 0);
    setPlain (*moved.p, "hitLevel", 1.5);
    setPlain (*moved.p, "hitOffset", 12);
    setPlain (*moved.p, "hitHp", 3000);
    setPlain (*moved.p, "clickNoise", 1);
    setPlain (*moved.p, "clickBlip", 1);
    setPlain (*moved.p, "clickDecay", 30);
    setPlain (*moved.p, "clickTone", 12000);
    setPlain (*moved.p, "clickPitch", 4000);
    moved.p->setLayerSample (makeHit());   // a sample with the source off is not played
    moved.settle();
    const auto b = moved.run (total, { noteOn (0), noteOff (12000) });
    CHECK (maxDiff (a.l, b.l) == 0.0f);
    CHECK (maxDiff (a.r, b.r) == 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_hot_layer_stays_under_the_ceiling")
{
    for (const double sr : { 48000.0, 96000.0 })
    {
        INFO ("sr " << sr);
        Rig rig (sr, 256);
        setPlain (*rig.p, "playStyle", 0.0);
        REQUIRE (getPlain (*rig.p, "outCeiling") == Catch::Approx (-0.3).margin (1e-6));
        // PLAN v3.1 C5 (W3-A): the hot layer through the mix lanes (noise 3.0 = +9.5 dB, tick 1.5 = +3.5 dB)
        setPlain (*rig.p, "mixNoiseOn", 1);
        setPlain (*rig.p, "mixNoiseDb", 9.5);
        setPlain (*rig.p, "noiseDecay", 600);
        setPlain (*rig.p, "mixHitOn", 1);
        setPlain (*rig.p, "mixHitDb", 3.5);
        setPlain (*rig.p, "clickNoise", 1.0);
        setPlain (*rig.p, "clickBlip", 1.0);
        setPlain (*rig.p, "clickDecay", 40);
        rig.settle();
        const double ceiling = std::pow (10.0, -0.3 / 20.0);
        const auto out = rig.run (rig.ms (700), { noteOn (0) });
        CHECK (allFinite (out.l));
        CHECK (peakOf (out.l) > 0.5f);   // it is hot

        // every block: the sample peak is under the ceiling
        const std::size_t blk = static_cast<std::size_t> (rig.block);
        for (std::size_t from = 0; from < out.l.size(); from += blk)
        {
            const double pk = static_cast<double> (std::max (peakOf (out.l, from, from + blk), peakOf (out.r, from, from + blk)));
            CHECK (pk <= ceiling + 1e-3);
        }
        // the true peak of the whole stream (the interpolated peaks between the samples)
        std::vector<double> x (out.l.begin(), out.l.end());
        CHECK (bd::master::truePeak (x) <= ceiling + 1e-3);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_random_automation_20_s_at_44k_and_96k_is_finite")
{
    // every parameter that step 3 adds (from the amp release rows on) is moved at random while notes play
    const auto& defs = bd::plugin::paramDefs();
    std::size_t first = 0;
    while (first < defs.size() && std::string (defs[first].id) != "ampRelMode")
        ++first;
    REQUIRE (first < defs.size());
    const auto smpA = makeHit ("a", 2400);
    const auto smpB = makeHit ("b", 30000);

    for (const double sr : { 44100.0, 96000.0 })
    {
        INFO ("sr " << sr);
        Rig rig (sr, 512);
        std::uint32_t rng = 2024u;
        const auto next = [&rng] (int n) {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
        };
        const auto unit = [&next] { return static_cast<double> (next (100001)) / 100000.0; };

        const int blocks = static_cast<int> (std::ceil (20.0 * sr / 512.0));
        bool finite = true;
        float peak = 0.0f;
        std::vector<int> down;
        for (int k = 0; k < blocks; ++k)
        {
            for (int j = 0; j < 3; ++j)
            {
                const auto& d = defs[first + static_cast<std::size_t> (next (static_cast<int> (defs.size() - first)))];
                const double v = d.kind == bd::plugin::ParamKind::Float
                                     ? d.min + (d.max - d.min) * unit()
                                     : std::floor (d.min + (d.max - d.min + 1.0) * unit());
                if (k % 2 == 0 || j == 0)
                    setPlain (*rig.p, d.id, std::min (v, d.max));
            }
            if (k % 40 == 7)
            {
                const int pick = next (3);
                if (pick == 0)
                    rig.p->clearLayerSample();
                else
                    rig.p->setLayerSample (pick == 1 ? smpA : smpB);
            }
            if (k % 60 == 11)
                setHold (*rig.p, 0.2 + 0.7 * unit(), -1.0 + 2.0 * unit());
            if (k % 4 == 0)
                rig.p->pollParams();
            if (k % 3 == 0)
                std::this_thread::sleep_for (std::chrono::milliseconds (1));   // let the worker publish while we run

            std::vector<Event> ev;   // positions inside this block
            if (k % 7 == 0)
            {
                const int note = 21 + next (48);
                ev.push_back (noteOn (next (rig.block), note));
                down.push_back (note);
            }
            if (k % 11 == 5 && ! down.empty())
            {
                ev.push_back (noteOff (next (rig.block), down.front()));
                down.erase (down.begin());
            }
            const auto o = rig.run (rig.block, ev).l;
            finite = finite && allFinite (o);
            peak = std::max (peak, peakOf (o));
        }
        CHECK (finite);
        CHECK (peak > 0.05f);   // it sounded
        CHECK (peak < 8.0f);    // and nothing ran away
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_e2e_state_round_trip_with_mark_shape_and_sample")
{
    auto a = makeProcessor();
    setPlain (*a, "playStyle", 0.0);
    setPlain (*a, "noiseLevel", 0.9);
    setPlain (*a, "noiseType", 2);
    setPlain (*a, "hitSource", 2);
    setPlain (*a, "hitLevel", 0.8);
    setPlain (*a, "hitOffset", 3.5);
    setPlain (*a, "ampRelMode", 1);
    setPlain (*a, "ampRelMs", 333.3);
    setPlain (*a, "envReleaseMs", 333.3);   // step 4 (W4-A): the release the voice plays
    setHold (*a, 0.55, 0.37);
    const auto smp = makeHit ("round trip", 4000);
    a->setLayerSample (smp);

    const auto first = stateBytes (*a);
    auto b = makeProcessor();
    loadBytes (*b, first);
    const auto second = stateBytes (*b);
    CHECK (first == second);   // save, load, save: byte identical

    REQUIRE (b->layerSample() != nullptr);
    CHECK (b->layerSample()->hash == smp->hash);
    CHECK (b->layerSample()->hash != 0);
    CHECK (b->layerSample()->pcm == smp->pcm);
    CHECK (b->curves().ampHold == 2);
    CHECK (b->curves().release.c == 0.37);
    CHECK (b->curves().amp == holdAmp (0.55));
    CHECK (getPlain (*b, "ampRelMs") == Catch::Approx (333.3).margin (0.05));
    CHECK (getPlain (*b, "envReleaseMs") == Catch::Approx (333.3).margin (0.05));

    // and the loaded processor plays the same sound as the saved one, sample for sample
    const int total = 24000;
    Rig ra, rb;
    ra.p = std::move (a);
    rb.p = std::move (b);
    ra.settle();
    rb.settle();
    const auto oa = ra.run (total, { noteOn (0), noteOff (9000) });
    const auto ob = rb.run (total, { noteOn (0), noteOff (9000) });
    CHECK (peakOf (oa.l) > 0.1f);
    CHECK (maxDiff (oa.l, ob.l) == 0.0f);
}

// ---------------------------------------------------------------------------------------------------------------------
// The release and the hold mark
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_e2e_hold_mark_loops_at_its_level")
{
    for (const double sr : { 44100.0, 48000.0 })
    {
        INFO ("sr " << sr);
        const double marks[] = { 0.4, 0.2, 0.1 };
        double level[3] = {};
        for (int m = 0; m < 3; ++m)
        {
            Rig rig (sr, 512);
            setHold (*rig.p, marks[m]);
            rig.settle();
            REQUIRE (rig.p->curves().ampHold == 2);
            const auto out = rig.run (rig.ms (3000), { noteOn (0) });   // held for 3 s: far past the 1.2 s render length
            CHECK (allFinite (out.l));
            const auto w = [&] (double fromMs, double toMs) { return rmsOf (out.l, static_cast<std::size_t> (rig.ms (fromMs)), static_cast<std::size_t> (rig.ms (toMs))); };
            level[m] = w (1500, 1900);
            INFO ("mark " << marks[m] << " loop rms " << level[m]);
            CHECK (level[m] > 0.01);                                    // it loops (the drawn tail would be silent here)
            CHECK (std::abs (w (2500, 2900) - level[m]) < 0.03 * level[m]);   // and stays at that level
        }
        // the loop level follows the marked gain: S = 0.2 and 0.1 against 0.4 are 1/2 and 1/4 (all three under the limiter)
        CHECK (level[1] / level[0] == Catch::Approx (0.5).epsilon (0.05));
        CHECK (level[2] / level[0] == Catch::Approx (0.25).epsilon (0.05));
    }
}

// Step 4 (W4-A, PLAN v3.1 C3 / C5): the release is always the time release of envReleaseMs; its shortest value is 0.5 ms, a
// pure half cosine to exactly 0 (was: ampRelMs 0 = a 1 ms fade). The legacy rows ampRelMode / ampRelMs are set to the old
// "zero" to show they no longer matter. The bound is the one of plan C3: 1.5 x (the steps of the held part + the fade slope).
TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_e2e_shortest_release_is_a_half_ms_fade_without_a_click")
{
    struct Cfg { double sr; int block; int offsetInBlock; };
    for (const Cfg cfg : { Cfg { 44100.0, 512, 7 }, Cfg { 48000.0, 64, 33 }, Cfg { 96000.0, 511, 300 }, Cfg { 48000.0, 1, 0 } })
    {
        INFO ("sr " << cfg.sr << " block " << cfg.block);
        Rig rig (cfg.sr, cfg.block);
        setHold (*rig.p, 0.9);
        setPlain (*rig.p, "ampRelMode", 1);
        setPlain (*rig.p, "ampRelMs", 0.0);
        setPlain (*rig.p, "envReleaseMs", 0.5);
        rig.settle();
        const int blocksBefore = rig.ms (1500) / cfg.block;
        const int off = blocksBefore * cfg.block + cfg.offsetInBlock;
        const auto out = rig.run (off + rig.ms (50), { noteOn (0), noteOff (off) });
        CHECK (allFinite (out.l));

        const std::size_t offS = static_cast<std::size_t> (off);
        const float held = peakOf (out.l, offS - static_cast<std::size_t> (rig.ms (60)), offS);   // two periods of 55 Hz and more
        REQUIRE (held > 0.1f);
        // 0.5 ms (and two samples of margin) after the key up it is exactly 0, and stays so
        const std::size_t quiet = offS + static_cast<std::size_t> (rig.ms (0.5)) + 2;
        CHECK (peakOf (out.l, quiet) == 0.0f);
        CHECK (peakOf (out.r, quiet) == 0.0f);
        // the fade is a fade, not a cut: inside it the level is between the two ends
        CHECK (peakOf (out.l, offS + static_cast<std::size_t> (rig.ms (0.1)), offS + static_cast<std::size_t> (rig.ms (0.4))) < held);

        // no click: 1.5 x (the steps of the held part + the slope of a half cosine over 0.5 ms at the held level)
        const float heldStep = maxStep (out.l, offS - static_cast<std::size_t> (rig.ms (60)), offS);
        const float relStep = maxStep (out.l, offS, quiet + 4);
        const double fadeSlope = held * 0.5 * 3.14159265358979 / (0.5 * cfg.sr / 1000.0);
        INFO ("held step " << heldStep << " release step " << relStep << " held peak " << held);
        CHECK (relStep <= 1.5 * (heldStep + fadeSlope));
    }
}

// Step 4 (W4-A, PLAN v3.1 C5): the voice takes its release from envReleaseMs (and the shape of the curves); the legacy rows
// ampRelMode / ampRelMs are registered but dead. Was: Curve (the drawn tail) against Time 400 ms on the legacy rows.
TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_e2e_release_follows_env_release_ms_not_the_legacy_rows")
{
    const int total = 48000;
    const int off = 4800;   // 100 ms, on the way down of the factory sound

    auto play = [&] (double envRelMs, int legacyMode, double legacyMs) {
        Rig rig;
        setPlain (*rig.p, "envReleaseMs", envRelMs);
        setPlain (*rig.p, "ampRelMode", legacyMode);
        setPlain (*rig.p, "ampRelMs", legacyMs);
        rig.settle();
        return rig.run (total, { noteOn (0), noteOff (off) });
    };

    const auto base = play (100.0, 1, 100.0);
    // the legacy rows change nothing: the old Curve mode, and the old Time with another time
    CHECK (maxDiff (base.l, play (100.0, 0, 1800.0).l) == 0.0f);
    CHECK (maxDiff (base.l, play (100.0, 1, 400.0).l) == 0.0f);
    // 100 ms (and 2 ms): gone, exactly
    CHECK (peakOf (base.l, static_cast<std::size_t> (off + 4800 + 96)) == 0.0f);

    const auto t = play (400.0, 1, 100.0);
    // identical until the key goes up
    CHECK (maxDiff (base.l, t.l, 0, static_cast<std::size_t> (off)) == 0.0f);
    // and not after it
    CHECK (maxDiff (base.l, t.l, static_cast<std::size_t> (off), static_cast<std::size_t> (off + 2400)) > 0.02f);
    // envReleaseMs 400: the voice is gone 400 ms (and 2 ms) after the key up
    CHECK (peakOf (t.l, static_cast<std::size_t> (off + 19200 + 96)) == 0.0f);
    CHECK (peakOf (t.l, static_cast<std::size_t> (off + 9600)) > 0.0f);   // but it still rings at 200 ms
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_e2e_fresh_instance_fades_from_the_key_up_over_the_release_time")
{
    // A new instance (step 5): Start 808 with the envelope B (attack 0.5 ms, hold 400 ms at 25 %, PLAN v3.1 C4), release Time
    // 500 ms, note style. Key up at 100 ms, on the way down to the hold.
    Rig rig;
    REQUIRE (getPlain (*rig.p, "playStyle") == 1.0);
    REQUIRE (getPlain (*rig.p, "ampRelMode") == 1.0);
    REQUIRE (getPlain (*rig.p, "ampRelMs") == 100.0);
    REQUIRE (getPlain (*rig.p, "envReleaseMs") == 500.0);   // step 4 (W4-A): the row the voice reads; 500 since step 5
    REQUIRE (rig.p->curves().ampHold == static_cast<int> (rig.p->curves().amp.size()) - 1);
    rig.settle();
    const int total = 36000, off = 4800, rel = 24000;
    const auto keyUp = rig.run (total, { noteOn (0), noteOff (off) });

    Rig held;
    held.settle();
    const auto reference = held.run (total, { noteOn (0) });   // the key stays down

    CHECK (maxDiff (keyUp.l, reference.l, 0, static_cast<std::size_t> (off)) == 0.0f);   // nothing before the key up
    // the fade starts at the key up: right after it the output is already below the held one
    const float level = peakOf (reference.l, 0, static_cast<std::size_t> (off));
    REQUIRE (level > 0.1f);
    const std::size_t mid = static_cast<std::size_t> (off + rel / 2);   // the middle of the fade
    CHECK (rmsOf (keyUp.l, mid - 240, mid + 240) < 0.8 * rmsOf (reference.l, mid - 240, mid + 240));
    CHECK (rmsOf (keyUp.l, mid - 240, mid + 240) > 0.05 * rmsOf (reference.l, mid - 240, mid + 240));
    // 500 ms + 2 ms after the key up it is below 1e-4 of the held level, and stays there
    CHECK (peakOf (keyUp.l, static_cast<std::size_t> (off + rel + 96)) < 1e-4f * level);
    CHECK (peakOf (keyUp.r, static_cast<std::size_t> (off + rel + 96)) < 1e-4f * level);
    CHECK (allFinite (keyUp.l));
}

// Step 4 (W4-A, PLAN v3.1 C3 / C5): a trigger note goes up at the sustain dot, so the release time now matters there (the
// release after the sustain is plugin_ends_trigger_*). What stays: the key up is ignored. The factory sound is a drum (the
// sustain is the last dot, 1200 ms at 0), so within this second neither the key nor the release rows change a sample.
// Was: plugin_adsr_e2e_trigger_style_ignores_the_release on the legacy rows ampRelMode / ampRelMs.
TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_e2e_trigger_style_ignores_the_key_up")
{
    const int total = 48000;
    auto trigger = [&] (double envRelMs, int legacyMode, double legacyMs, const std::vector<Event>& ev) {
        Rig rig;
        putStep4Default (*rig.p);   // the drum of step 4 (1200 ms at 0): the new default holds at 25 %, there the release is heard
        setPlain (*rig.p, "playStyle", 0.0);
        setPlain (*rig.p, "envReleaseMs", envRelMs);
        setPlain (*rig.p, "ampRelMode", legacyMode);
        setPlain (*rig.p, "ampRelMs", legacyMs);
        rig.settle();
        return rig.run (total, ev);
    };
    const auto whole = trigger (100.0, 0, 100.0, { noteOn (50) });
    CHECK (peakOf (whole.l) > 0.1f);
    for (const double ms : { 0.5, 5.0, 100.0, 2000.0 })
    {
        INFO ("release ms " << ms);
        for (const int up : { 51, 480, 4800, 30000 })
        {
            INFO ("key up " << up);
            CHECK (maxDiff (whole.l, trigger (ms, 1, ms, { noteOn (50), noteOff (50 + up) }).l) == 0.0f);
            CHECK (maxDiff (whole.l, trigger (ms, 0, 2000.0 - ms, { noteOn (50), noteOff (50 + up) }).l) == 0.0f);
        }
    }
}
