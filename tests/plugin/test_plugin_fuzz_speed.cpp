// W4-G: clap-validator param-fuzz (50 random parameter sets; per set: activate, 5 buffers with notes, deactivate) took
// 40+ s on a busy machine, because every activation rendered the root note on the host thread. D8: only the start and a
// state load render the root at once; a re-activation after a parameter change leaves it to the worker (30 ms pause,
// only the latest spec), like any parameter change during playback.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/sound.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{

double msSince (std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
}

// One full render of the root for spec on this thread (a fresh renderer: no cache), best of two.
double renderMs (const bd::SoundSpec& spec)
{
    double best = 1e18;
    for (int run = 0; run < 2; ++run)
    {
        bd::NoteRenderer r;
        const auto t0 = std::chrono::steady_clock::now();
        const auto take = r (spec, 0);
        best = std::min (best, msSince (t0));
        REQUIRE (take != nullptr);
    }
    return best;
}

// Every parameter to a random 0..1 value (bounds: only 0 or 1), like clap-validator param-fuzz-basic / -bounds.
void fuzzParams (bd::plugin::Processor& p, std::mt19937& rng, bool bounds)
{
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    for (auto* param : p.getParameters())
    {
        const float x = u (rng);
        param->setValueNotifyingHost (bounds ? (x < 0.5f ? 0.0f : 1.0f) : x);
    }
}

// The validator's round for one parameter set: activate, 5 buffers with a note, deactivate. Output must stay finite.
void validatorRound (bd::plugin::Processor& p, std::mt19937& rng)
{
    constexpr int kBlock = 512;
    p.prepareToPlay (48000.0, kBlock);
    const int note = std::uniform_int_distribution<int> (0, 127) (rng);
    juce::AudioBuffer<float> buffer (2, kBlock);
    for (int b = 0; b < 5; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        if (b == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, note, static_cast<juce::uint8> (100)), 0);
        if (b == 3)
            midi.addEvent (juce::MidiMessage::noteOff (1, note), 7);
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < kBlock; ++i)
                REQUIRE (std::isfinite (buffer.getSample (c, i)));
    }
    p.releaseResources();
}

bool waitCurrentRoot (bd::plugin::Processor& p, int seconds)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (seconds);
    while (! p.takeStore().hasCurrent (0))
    {
        if (std::chrono::steady_clock::now() > until)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
    return true;
}

void checkLastSpecRendered (bd::plugin::Processor& p)
{
    // The worker renders only the latest spec after the pause; the root is first in its warm order. Generous: Debug.
    REQUIRE (waitCurrentRoot (p, 120));
    double rc = 0.0;
    const bd::NoteTake* got = p.takeStore().acquire (0, rc);
    REQUIRE (got != nullptr);
    CHECK (got->generation == p.takeStore().generation());
    CHECK (got->semi == 0);
    bd::NoteRenderer r;
    const auto want = r (p.currentSpec(), 0);
    REQUIRE (want != nullptr);
    CHECK (got->o == want->o);   // bit for bit: the take of the last parameter set, not of an older one
    CHECK (got->oR == want->oR);
    CHECK (got->h == want->h);
    CHECK (got->hR == want->hR);
    p.takeStore().release (got);
}

void runFuzz (bool bounds, unsigned seed)
{
    auto p = makeProcessor();
    REQUIRE (p->takeStore().hasCurrent (0));   // the start renders the root at once (D8)

    // The time of one full root render here (build type and machine load included): before W4-G the 50 rounds cost at
    // least 50 of them on this thread, now only the parameter poll and the 5 buffers each.
    const double oneRender = renderMs (p->currentSpec());

    std::mt19937 rng (seed);
    const auto t0 = std::chrono::steady_clock::now();
    for (int set = 0; set < 50; ++set)
    {
        const auto gen = p->takeStore().generation();
        fuzzParams (*p, rng, bounds);
        validatorRound (*p, rng);
        CHECK (p->takeStore().generation() > gen);   // the new values reached the store at the activation
    }
    const double loopMs = msSince (t0);
    std::printf ("plugin_fuzz_speed (%s): 50 sets %.1f ms, one root render %.1f ms\n", bounds ? "bounds" : "basic", loopMs,
                 oneRender);
    CHECK (loopMs < 10.0 * oneRender);

    checkLastSpecRendered (*p);
}

} // namespace

TEST_CASE_METHOD (PluginTestFixture, "plugin_fuzz_speed_basic_50_sets_no_render_per_activation")
{
    runFuzz (false, 12345u);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_fuzz_speed_bounds_50_sets_no_render_per_activation")
{
    runFuzz (true, 777u);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_fuzz_speed_state_load_renders_root_at_once")
{
    // Another project: a render parameter away from the factory value.
    auto other = makeProcessor();
    const bd::plugin::ParamDef* def = nullptr;
    for (const auto& d : bd::plugin::paramDefs())
        if (d.rerender && d.kind == bd::plugin::ParamKind::Float)
        {
            def = &d;
            break;
        }
    REQUIRE (def != nullptr);
    setPlain (*other, def->id, def->def == def->max ? def->min : def->max);
    const std::string bytes = stateBytes (*other);

    auto p = makeProcessor();
    const auto gen = p->takeStore().generation();
    loadBytes (*p, bytes);
    REQUIRE (p->takeStore().generation() > gen);
    p->prepareToPlay (48000.0, 512);
    CHECK (p->takeStore().hasCurrent (0));   // right after the prepare, no wait for the worker

    // A parameter change and a re-activation: the spec reaches the store at once, the take comes from the worker.
    const auto gen2 = p->takeStore().generation();
    setPlain (*p, def->id, def->def);
    p->prepareToPlay (48000.0, 512);
    CHECK (p->takeStore().generation() > gen2);
    checkLastSpecRendered (*p);
}
