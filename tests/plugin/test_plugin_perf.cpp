// W5-A: speed and memory of the audio side (PLAN v3.1 C15). The numbers are printed (the "plugin_perf" lines) for the
// report; the checks are ceilings with x3 headroom over the C15 goal, because other builds may run on the same machine.
// Exact numbers: W12-A, in a wave without neighbours.
//  - CPU per block of 512 at 48 kHz: one held voice; the same plus a held snapshot preview (2 voices). Goal: the audio
//    thread <= 1.3 % of the block (10.67 ms) -> ceiling 3.9 %.
//  - Memory of 5 snapshots (the root take each, a deep copy): goal < 20 MB, a fixed size (no headroom).
//  - setStateInformation of a version 3 state (the v4 migration, fitEnv): the time, ceiling 3 x 100 ms.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "LegacyRef.h"
#include "PluginTestSupport.h"
#include "core/sound.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr double kSr = 48000.0;
constexpr int kBlock = 512;
constexpr double kGoalPercent = 1.3;   // C15: the audio thread, of one block
constexpr double kHeadroom = 3.0;

double msSince (Clock::time_point t0) { return std::chrono::duration<double, std::milli> (Clock::now() - t0).count(); }

// The mean time of one processBlock with a note held (and the preview held when withPreview), as % of the block time. The
// best of 3 rounds (the least disturbed one).
double cpuPercent (bool withPreview)
{
    auto processor = makeProcessor (kSr, kBlock, 2);
    auto& p = *processor;
    // A held sustain (0.3 from 250 ms, as test_plugin_ends "shaped"), note style: the held note loops, the voice never ends.
    p.setCurves (p.curves().pitch, { { 0, 0, 0 }, { 8, 0.5, 0 }, { 100, 0.35, 0 }, { 250, 0.3, 0 } }, 3, -0.3);
    setPlain (p, "envAttackMs", 8);
    setPlain (p, "envAttackLevel", 0.5);
    setPlain (p, "envSustainMs", 250);
    setPlain (p, "envSustainLevel", 0.3);
    setPlain (p, "playStyle", 1);
    p.pollParams();
    REQUIRE (p.takeStore().renderNow (0));

    juce::AudioBuffer<float> buffer (2, kBlock);
    {
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 0);
        if (withPreview)
        {
            std::shared_ptr<const bd::NoteTake> take (bd::buildNoteTake (p.currentSpec(), 0));
            REQUIRE (p.previewSnapshot (take, 100.0, -0.3, bd::PlayStyle::note, true));
        }
        p.processBlock (buffer, midi);
    }
    juce::MidiBuffer none;
    for (int k = 0; k < 200; ++k)   // warm-up: past the attack, into the hold loop
        p.processBlock (buffer, none);
    REQUIRE (buffer.getMagnitude (0, 0, kBlock) > 0.01f);

    constexpr int kBlocks = 2000;
    double best = 1e9;
    for (int round = 0; round < 3; ++round)
    {
        const auto t0 = Clock::now();
        for (int k = 0; k < kBlocks; ++k)
            p.processBlock (buffer, none);
        best = std::min (best, msSince (t0) / kBlocks);
    }
    REQUIRE (buffer.getMagnitude (0, 0, kBlock) > 0.01f);   // still sounding
    const double blockMs = 1000.0 * kBlock / kSr;
    return 100.0 * best / blockMs;
}

std::size_t takeBytes (const bd::NoteTake& t)
{
    const auto vb = [] (const std::vector<float>& v) { return v.capacity() * sizeof (float); };
    return sizeof (bd::NoteTake) + vb (t.o) + vb (t.h) + vb (t.oR) + vb (t.hR) + vb (t.rel);
}
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_perf_audio_thread_cpu_per_block_512")
{
    const double one = cpuPercent (false);
    const double two = cpuPercent (true);
    std::printf ("plugin_perf cpu block 512 @48k: 1 voice %.3f %%, 2 voices (preview) %.3f %% (goal %.1f %%, ceiling %.1f %%)\n",
                 one, two, kGoalPercent, kGoalPercent * kHeadroom);
    WARN ("cpu per block 512: 1 voice " << one << " %, 2 voices " << two << " %");
    CHECK (one <= kGoalPercent * kHeadroom);
    CHECK (two <= kGoalPercent * kHeadroom);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_perf_memory_of_five_snapshots")
{
    auto processor = makeProcessor (kSr, kBlock, 2);
    auto& p = *processor;
    std::vector<std::shared_ptr<const bd::NoteTake>> snaps;
    std::size_t bytes = 0;
    for (int i = 0; i < 5; ++i)
    {
        setPlain (p, "wideAmount", i == 4 ? 0.8 : 0.0);   // the last one stereo: the larger take
        p.pollParams();
        snaps.emplace_back (bd::buildNoteTake (p.currentSpec(), 0));
        REQUIRE (snaps.back() != nullptr);
        bytes += takeBytes (*snaps.back());
    }
    const double mb = static_cast<double> (bytes) / (1024.0 * 1024.0);
    std::printf ("plugin_perf memory 5 snapshots (root takes): %.2f MB (goal < 20 MB)\n", mb);
    WARN ("memory of 5 snapshots: " << mb << " MB");
    CHECK (mb < 20.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_perf_set_state_v3_with_migration")
{
    double worst = 0.0, total = 0.0;
    int count = 0;
    for (const auto& ref : bd::test::legacy_ref::kRefs)
    {
        const std::string bytes (ref.state);
        if (bytes.empty())   // that case lives in Step2States.h (version 2)
            continue;
        REQUIRE (bytes.find ("version=\"3\"") != std::string::npos);
        auto processor = makeProcessor (kSr, kBlock, 2);
        double best = 1e9;
        for (int round = 0; round < 3; ++round)
        {
            const auto t0 = Clock::now();
            loadBytes (*processor, bytes);
            best = std::min (best, msSince (t0));
        }
        worst = std::max (worst, best);
        total += best;
        ++count;
    }
    REQUIRE (count > 0);
    std::printf ("plugin_perf setStateInformation v3 (migration): mean %.3f ms, worst %.3f ms over %d states\n",
                 total / count, worst, count);
    WARN ("setStateInformation v3: mean " << total / count << " ms, worst " << worst << " ms");
    CHECK (worst <= 100.0 * kHeadroom);
}
