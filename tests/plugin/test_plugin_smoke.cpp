#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

TEST_CASE_METHOD (PluginTestFixture, "plugin_smoke_processes_silence")
{
    auto processor = makeProcessor();
    REQUIRE (processor != nullptr);
    CHECK (processor->acceptsMidi());
    CHECK (processor->getTailLengthSeconds() == 3.0);
    CHECK (processor->getLatencySamples() == 0);
    CHECK (processor->getNumPrograms() == 1);

    juce::AudioBuffer<float> buffer (2, 512);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 512; ++i)
            buffer.setSample (c, i, 1.0f);

    juce::MidiBuffer midi;
    processor->processBlock (buffer, midi);

    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 512; ++i)
            REQUIRE (buffer.getSample (c, i) == 0.0f);

    processor->releaseResources();
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_smoke_state_roundtrip")
{
    auto a = makeProcessor();
    const auto blob = stateBytes (*a);
    CHECK (! blob.empty());

    auto b = makeProcessor();
    loadBytes (*b, blob);
    CHECK (stateBytes (*b) == blob);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_smoke_buses")
{
    bd::plugin::Processor p;
    juce::AudioProcessor::BusesLayout layout;
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (p.checkBusesLayoutSupported (layout));
    layout.outputBuses.set (0, juce::AudioChannelSet::mono());
    CHECK (p.checkBusesLayoutSupported (layout));
    layout.outputBuses.set (0, juce::AudioChannelSet::quadraphonic());
    CHECK_FALSE (p.checkBusesLayoutSupported (layout));
    layout.outputBuses.set (0, juce::AudioChannelSet::stereo());
    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    CHECK_FALSE (p.checkBusesLayoutSupported (layout));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_smoke_note_33_sounds_after_render")
{
    auto processor = makeProcessor (48000.0, 512, 2);
    auto& store = processor->takeStore();
    store.renderNow (0);
    REQUIRE (store.hasCurrent (0));   // semi 0 = MIDI note 33

    juce::AudioBuffer<float> buffer (2, 512);
    float peak = 0.0f;
    bool finite = true, channelsEqual = true;
    for (int block = 0; block < 8; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 10);
        buffer.clear();
        processor->processBlock (buffer, midi);
        for (int i = 0; i < 512; ++i)
        {
            const float l = buffer.getSample (0, i), r = buffer.getSample (1, i);
            finite = finite && std::isfinite (l) && std::isfinite (r);
            channelsEqual = channelsEqual && l == r;
            peak = std::max (peak, std::abs (l));
        }
        if (block == 0)
            for (int i = 0; i < 10; ++i)
                REQUIRE (buffer.getSample (0, i) == 0.0f);   // before the note-on position
    }
    CHECK (finite);
    CHECK (channelsEqual);
    CHECK (peak > 0.1f);
    // The master's true-peak ceiling (-0.3 dBFS, out.ceiling) covers main + sub (U3). The sample peak is below the true peak,
    // so it is held to the ceiling itself (stricter than ceiling + 0.02 dB); measured 0.9652 = -0.308 dBFS.
    CHECK (peak <= 0.96605f + 1.0e-5f);
    CHECK (20.0 * std::log10 (peak) <= -0.3 + 0.02);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_smoke_mono_output_and_odd_block_sizes")
{
    auto processor = makeProcessor (44100.0, 128, 1);
    processor->takeStore().renderNow (0);

    // A host block larger than the prepared one is processed in chunks.
    juce::AudioBuffer<float> buffer (1, 1000);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 600);
    processor->processBlock (buffer, midi);

    float before = 0.0f, after = 0.0f;
    for (int i = 0; i < 1000; ++i)
        (i < 600 ? before : after) = std::max (i < 600 ? before : after, std::abs (buffer.getSample (0, i)));
    CHECK (before == 0.0f);
    CHECK (after > 0.0f);
}
