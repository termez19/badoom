// Helpers of the plugin tests (W5-A and the packages after it). The runner has no message loop: the fixture only
// starts JUCE, and tests call Processor::pollParams() themselves (the 30 ms timer never fires there).
#pragma once

#include <cmath>
#include <memory>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/SpecParams.h"

namespace bd::test::plugin_support
{

struct PluginTestFixture
{
    juce::ScopedJuceInitialiser_GUI juceInit;
};

inline std::unique_ptr<bd::plugin::Processor> makeProcessor (double sr = 48000.0, int block = 512, int outChannels = 2)
{
    auto p = std::make_unique<bd::plugin::Processor>();
    p->setPlayConfigDetails (0, outChannels, sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

// Plain value (ms, dB, index ...) through the host path: the 0..1 value, like a DAW sets it.
inline void setPlain (bd::plugin::Processor& p, const char* id, double plain)
{
    auto* param = p.apvts.getParameter (id);
    REQUIRE (param != nullptr);
    param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (plain)));
}

inline double getPlain (bd::plugin::Processor& p, const char* id)
{
    auto* raw = p.apvts.getRawParameterValue (id);
    REQUIRE (raw != nullptr);
    return static_cast<double> (raw->load());
}

// Step 5 changed the default envelope of a fresh processor (Start 808 with the owner's envelope B: attack 0.5 ms, hold 400 ms
// at 25 %, release 500 ms). A test that means the step-4 default (the old 808: the curves of fromSpec4 (factory808()), hold
// 1200 ms at 0, release 100 ms) puts it on the processor with this, right after makeProcessor.
inline void putStep4Default (bd::plugin::Processor& p)
{
    const auto old = bd::plugin::fromSpec4 (bd::factory808()).curves;
    p.setCurves (old.pitch, old.amp, old.ampHold, old.release.c);
    setPlain (p, "envSustainMs", 1200.0);
    setPlain (p, "envSustainLevel", 0.0);
    setPlain (p, "envReleaseMs", 100.0);
    p.pollParams();
}

inline std::string stateBytes (bd::plugin::Processor& p)
{
    juce::MemoryBlock blob;
    p.getStateInformation (blob);
    return std::string (static_cast<const char*> (blob.getData()), blob.getSize());
}

inline void loadBytes (bd::plugin::Processor& p, const std::string& bytes)
{
    p.setStateInformation (bytes.data(), static_cast<int> (bytes.size()));
}

} // namespace bd::test::plugin_support
