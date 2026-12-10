#include <cmath>
#include <set>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/SpecParams.h"
#include "plugin/StateCodec.h"
#include "PluginTestSupport.h"

using namespace bd::test::plugin_support;

namespace
{
    // PLAN 4.4 spelled out again on purpose: the table in Params.cpp is checked against it.
    struct Expect
    {
        const char* id;
        const char* name;
        double min, max, def, step;
        const char* unit;
    };

    const Expect kExpect[] = {
        { "length",      "Length",         30,   3000, 1200, 1,     "ms" },
        { "wave",        "Wave",           0,    3,    0,    1,     ""   },
        { "subOn",       "Sub",            0,    1,    1,    1,     ""   },
        { "subDb",       "Sub level",      -36,  0,    -6,   0.1,   "dB" },
        { "subOct",      "Sub octave",     0,    2,    0,    1,     ""   },
        { "glideMode",   "Glide",          0,    2,    1,    1,     ""   },
        { "glideMs",     "Glide time",     0,    1000, 90,   1,     "ms" },
        { "dirtAmount",  "Dirt",           0,    100,  0,    0.1,   "%"  },
        { "dirtChar",    "Dirt character", 0,    5,    2,    1,     ""   },
        { "dirtFine",    "Dirt fine",      0,    1,    0,    1,     ""   },
        { "dirtTone",    "Dirt tone",      -1,   1,    0,    0.001, ""   },
        { "dirtBite",    "Dirt bite",      0,    1,    0.7,  0.001, ""   },
        { "dirtBias",    "Dirt bias",      0,    1,    0.3,  0.001, ""   },
        { "dirtBreakup", "Dirt break-up",  0,    1,    0.55, 0.001, ""   },
        { "dirtSub",     "Dirt low guard", 0,    1,    0.45, 0.001, ""   },
        { "outDb",       "Output",         -24,  6,    0,    0.1,   "dB" },
        { "playStyle",   "Play style",     0,    1,    1,    1,     ""   },
        // Step 2 (PLAN 3.4), ParameterID version 2.
        { "glideSync",     "Glide sync",       0,    1,    0,    1,     ""   },
        { "glideNote",     "Glide note",       0,    12,   10,   1,     ""   },
        { "filterAmount",  "Filter",           -1,   1,    0,    0.001, ""   },
        { "filterSlope",   "Filter slope",     0,    1,    0,    1,     ""   },
        { "filterRes",     "Filter resonance", 0,    0.9,  0,    0.01,  ""   },
        { "filterKeepSub", "Filter keeps sub", 0,    1,    0,    1,     ""   },
        { "wideAmount",    "Wide",             0,    1,    0,    0.01,  ""   },
        { "wideXover",     "Wide crossover",   300,  8000, 1500, 1,     "Hz" },
        { "wideMonoCheck", "Wide mono check",  0,    1,    0,    1,     ""   },
        { "outPush",       "Push",             0,    1,    0,    0.01,  ""   },
        { "outMode",       "Out mode",         0,    2,    1,    1,     ""   },
        { "outKnee",       "Knee",             0,    1,    0.35, 0.01,  ""   },
        { "outRelease",    "Release",          10,   500,  60,   1,     "ms" },
        { "outCeiling",    "Ceiling",          -12,  0,    -0.3, 0.1,   "dB" },
        // Step 3 (PLAN 3.4 and 9.1 A1), ParameterID version 3.
        { "ampRelMode",    "Amp release mode", 0,    1,    1,    1,     ""   },
        { "ampRelMs",      "Amp release",      0,    2000, 100,  0.1,   "ms" },
        { "noiseLevel",    "Noise level",      0,    3,    0,    0.01,  ""   },
        { "noiseType",     "Noise type",       0,    2,    1,    1,     ""   },
        { "noiseFreq",     "Noise freq",       20,   20000, 3000, 1,    "Hz" },
        { "noiseFreqEnd",  "Noise freq end",   20,   20000, 3000, 1,    "Hz" },
        { "noiseSweep",    "Noise sweep",      0,    2000, 30,   1,     "ms" },
        { "noiseQ",        "Noise Q",          0.3,  12,   0.8,  0.01,  ""   },
        { "noiseAttack",   "Noise attack",     0,    200,  0.5,  0.1,   "ms" },
        { "noiseHold",     "Noise hold",       0,    2000, 0,    1,     "ms" },
        { "noiseDecay",    "Noise decay",      1,    3000, 40,   1,     "ms" },
        { "hitSource",     "Hit source",       0,    2,    0,    1,     ""   },
        { "hitLevel",      "Hit level",        0,    1.5,  0.4,  0.01,  ""   },
        { "hitOffset",     "Hit offset",       0,    20,   0,    0.1,   "ms" },
        { "hitHp",         "Hit low cut",      20,   5000, 20,   1,     "Hz" },
        { "clickNoise",    "Click noise",      0,    1,    0.5,  0.01,  ""   },
        { "clickBlip",     "Click blip",       0,    1,    0.5,  0.01,  ""   },
        { "clickDecay",    "Click decay",      0.5,  60,   6,    0.1,   "ms" },
        { "clickTone",     "Click tone",       200,  16000, 4000, 1,    "Hz" },
        { "clickPitch",    "Click pitch",      100,  5000, 1500, 1,     "Hz" },
        { "hitFollow",     "Hit follows key",  0,    1,    0,    1,     ""   },
        // Step 4 (PLAN v3.1 C5), ParameterID version 4.
        { "mixBodyDb",       "Mix body",          -60,  12,   0,    0.1,   "dB" },
        { "mixBodyOn",       "Mix body on",       0,    1,    1,    1,     ""   },
        { "mixHitDb",        "Mix tick",          -60,  12,   -8,   0.1,   "dB" },
        { "mixHitOn",        "Mix tick on",       0,    1,    0,    1,     ""   },
        { "mixSampleDb",     "Mix sample",        -60,  12,   -8,   0.1,   "dB" },
        { "mixSampleOn",     "Mix sample on",     0,    1,    0,    1,     ""   },
        { "mixNoiseDb",      "Mix noise",         -60,  12,   -6,   0.1,   "dB" },
        { "mixNoiseOn",      "Mix noise on",      0,    1,    0,    1,     ""   },
        { "mixSubDb",        "Mix sub",           -60,  12,   -6,   0.1,   "dB" },
        { "mixSubOn",        "Mix sub on",        0,    1,    1,    1,     ""   },
        { "envAttackMs",     "Env attack",        0.5,  2000, 0.5,  0.1,   "ms" },
        { "envAttackLevel",  "Env attack level",  0.01, 1,    1,    0.001, ""   },
        { "envSustainMs",    "Env hold",          1.5,  3000, 400,  0.1,   "ms" },
        { "envSustainLevel", "Env hold level",    0,    1,    0.25, 0.001, ""   },
        { "envReleaseMs",    "Env release",       0.5,  4000, 500,  0.1,   "ms" },
        { "waveBend",        "Wave bend",         -1,   1,    0,    0.001, ""   },
        { "noiseLen",        "Noise length",      0,    1,    0,    1,     ""   },
        { "sampleOffset",    "Sample offset",     0,    20,   0,    0.1,   "ms" },
        { "sampleHp",        "Sample low cut",    20,   5000, 20,   1,     "Hz" },
        { "sampleLp",        "Sample high cut",   200,  20000, 20000, 1,   "Hz" },
        { "hitLp",           "Hit high cut",      200,  20000, 20000, 1,   "Hz" },
    };

    constexpr std::size_t kStep1Params = 17;   // indices below keep version hint 1
    constexpr std::size_t kStep2Params = 31;   // indices below keep version hint 2
    constexpr std::size_t kStep3Params = 52;   // indices below keep version hint 3, the rest get 4

    int versionHintOf (std::size_t index)
    {
        return index < kStep1Params ? 1 : (index < kStep2Params ? 2 : (index < kStep3Params ? 3 : 4));
    }

    juce::RangedAudioParameter& param (bd::plugin::Processor& p, const char* id)
    {
        auto* r = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id));
        REQUIRE (r != nullptr);
        return *r;
    }

    std::string textAt (juce::RangedAudioParameter& r, double plain)
    {
        return r.getText (r.convertTo0to1 (static_cast<float> (plain)), 64).toStdString();
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_ids_and_count")
{
    auto p = makeProcessor();
    CHECK (p->getParameters().size() == static_cast<int> (std::size (kExpect)));
    CHECK (bd::plugin::kParamCount == std::size (kExpect));
    CHECK (bd::plugin::kParamCount == 73);

    std::set<std::string> seen;
    std::size_t index = 0;
    for (const auto& e : kExpect)
    {
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p->apvts.getParameter (e.id));
        INFO (e.id);
        REQUIRE (withId != nullptr);
        CHECK (withId->paramID == juce::String (e.id));
        CHECK (withId->getVersionHint() == versionHintOf (index));
        ++index;
        CHECK (withId->getName (64) == juce::String (e.name));
        CHECK (seen.insert (e.id).second);
    }

    // The table of Params.cpp lists the same ids in the same order.
    const auto& defs = bd::plugin::paramDefs();
    for (std::size_t i = 0; i < defs.size(); ++i)
        CHECK (std::string (defs[i].id) == kExpect[i].id);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_ranges_steps_defaults")
{
    auto p = makeProcessor();
    for (const auto& e : kExpect)
    {
        INFO (e.id);
        auto& r = param (*p, e.id);
        const auto range = r.getNormalisableRange();
        CHECK (range.start == static_cast<float> (e.min));
        CHECK (range.end == static_cast<float> (e.max));
        CHECK (range.interval == static_cast<float> (e.step));
        CHECK (r.convertFrom0to1 (r.getDefaultValue()) == Catch::Approx (e.def).margin (1e-5));
        CHECK (r.getLabel() == juce::String (e.unit));

        const auto* def = bd::plugin::findParam (e.id);
        REQUIRE (def != nullptr);
        CHECK (def->min == e.min);
        CHECK (def->max == e.max);
        CHECK (def->def == e.def);
        CHECK (def->step == e.step);
        // A fresh instance sits at the default.
        CHECK (getPlain (*p, e.id) == Catch::Approx (e.def).margin (1e-5));
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_value_labels")
{
    auto p = makeProcessor();

    auto& wave = param (*p, "wave");
    const char* waves[] = { "sine", "triangle", "saw", "square" };
    for (int i = 0; i < 4; ++i)
        CHECK (textAt (wave, i) == waves[i]);

    auto& chr = param (*p, "dirtChar");
    const char* chars[] = { "EMBER", "FIST", "TORN", "SNARL", "DISRESPECT", "DAMN" };
    for (int i = 0; i < 6; ++i)
        CHECK (textAt (chr, i) == chars[i]);

    auto& oct = param (*p, "subOct");
    const char* octs[] = { "0", "-1", "-2" };
    for (int i = 0; i < 3; ++i)
        CHECK (textAt (oct, i) == octs[i]);

    auto& gm = param (*p, "glideMode");
    const char* modes[] = { "off", "legato", "always" };
    for (int i = 0; i < 3; ++i)
        CHECK (textAt (gm, i) == modes[i]);

    auto& ps = param (*p, "playStyle");
    CHECK (textAt (ps, 0) == "trigger");
    CHECK (textAt (ps, 1) == "note");

    auto& sub = param (*p, "subOn");
    CHECK (textAt (sub, 0) == "off");
    CHECK (textAt (sub, 1) == "on");
    auto& fine = param (*p, "dirtFine");
    CHECK (textAt (fine, 0) == "character");
    CHECK (textAt (fine, 1) == "custom");

    CHECK (textAt (param (*p, "length"), 1200) == "1200");
    CHECK (textAt (param (*p, "subDb"), -6) == "-6.0");
    CHECK (textAt (param (*p, "dirtAmount"), 12.5) == "12.5");
    CHECK (textAt (param (*p, "dirtBite"), 0.7) == "0.700");
    CHECK (textAt (param (*p, "outDb"), 0) == "0.0");

    // Step 2 labels.
    const char* notes[] = { "1 bar", "1/2", "1/2.", "1/2T", "1/4", "1/4.", "1/4T", "1/8", "1/8.", "1/8T", "1/16", "1/16.", "1/16T" };
    for (int i = 0; i < 13; ++i)
        CHECK (textAt (param (*p, "glideNote"), i) == notes[i]);
    CHECK (textAt (param (*p, "filterSlope"), 0) == "12 dB");
    CHECK (textAt (param (*p, "filterSlope"), 1) == "24 dB");
    const char* outModes[] = { "clip", "limit", "both" };
    for (int i = 0; i < 3; ++i)
        CHECK (textAt (param (*p, "outMode"), i) == outModes[i]);
    CHECK (textAt (param (*p, "glideSync"), 1) == "on");
    CHECK (textAt (param (*p, "filterKeepSub"), 0) == "off");
    CHECK (textAt (param (*p, "hitFollow"), 0) == "off");
    CHECK (textAt (param (*p, "hitFollow"), 1) == "on");
    CHECK (textAt (param (*p, "wideMonoCheck"), 1) == "on");
    CHECK (textAt (param (*p, "wideXover"), 1500) == "1500");
    CHECK (textAt (param (*p, "outRelease"), 60) == "60");
    CHECK (textAt (param (*p, "outCeiling"), -0.3) == "-0.3");
    CHECK (textAt (param (*p, "filterAmount"), 0.5) == "0.500");

    // Step 3 labels.
    CHECK (textAt (param (*p, "ampRelMode"), 0) == "curve");
    CHECK (textAt (param (*p, "ampRelMode"), 1) == "time");
    CHECK (textAt (param (*p, "ampRelMs"), 100) == "100.0");
    CHECK (textAt (param (*p, "ampRelMs"), 2000) == "2000.0");
    const char* noiseTypes[] = { "LP", "BP", "HP" };
    for (int i = 0; i < 3; ++i)
        CHECK (textAt (param (*p, "noiseType"), i) == noiseTypes[i]);
    const char* hitSources[] = { "off", "click", "sample" };
    for (int i = 0; i < 3; ++i)
        CHECK (textAt (param (*p, "hitSource"), i) == hitSources[i]);
    CHECK (textAt (param (*p, "noiseFreq"), 3000) == "3000");
    CHECK (textAt (param (*p, "noiseQ"), 0.8) == "0.800");
    CHECK (textAt (param (*p, "hitOffset"), 2.5) == "2.5");

    // Step 4 labels.
    CHECK (textAt (param (*p, "noiseLen"), 0) == "short");
    CHECK (textAt (param (*p, "noiseLen"), 1) == "whole");
    for (const char* id : { "mixBodyOn", "mixHitOn", "mixSampleOn", "mixNoiseOn", "mixSubOn" })
    {
        INFO (id);
        CHECK (textAt (param (*p, id), 0) == "off");
        CHECK (textAt (param (*p, id), 1) == "on");
    }
    CHECK (textAt (param (*p, "mixHitDb"), -8) == "-8.0");
    CHECK (textAt (param (*p, "mixBodyDb"), -60) == "-60.0");
    CHECK (textAt (param (*p, "envAttackMs"), 0.5) == "0.5");
    CHECK (textAt (param (*p, "envReleaseMs"), 4000) == "4000.0");
    CHECK (textAt (param (*p, "envSustainLevel"), 0.25) == "0.250");
    CHECK (textAt (param (*p, "waveBend"), -0.5) == "-0.500");
    CHECK (textAt (param (*p, "sampleLp"), 20000) == "20000");

    // Text back to a value for a choice and a number.
    CHECK (wave.convertFrom0to1 (wave.getValueForText ("saw")) == Catch::Approx (2.0));
    CHECK (param (*p, "glideMs").convertFrom0to1 (param (*p, "glideMs").getValueForText ("250")) == Catch::Approx (250.0));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_log_mapping_is_exact")
{
    auto p = makeProcessor();
    for (const char* id : { "wideXover", "outRelease", "noiseFreq", "noiseFreqEnd", "noiseQ", "noiseDecay", "hitHp", "clickDecay",
                            "clickTone", "clickPitch", "envAttackMs", "envSustainMs", "envReleaseMs", "sampleHp", "sampleLp",
                            "hitLp" })
    {
        INFO (id);
        const auto* def = bd::plugin::findParam (id);
        REQUIRE (def != nullptr);
        CHECK (def->log);
        auto& r = param (*p, id);

        // Half of the travel is the geometric mean, within one step.
        const double mid = r.convertFrom0to1 (0.5f);
        CHECK (std::abs (mid - std::sqrt (def->min * def->max)) <= def->step);
        // Both ends, and the default, come back through the 0..1 value.
        CHECK (r.convertFrom0to1 (0.0f) == static_cast<float> (def->min));
        CHECK (r.convertFrom0to1 (1.0f) == static_cast<float> (def->max));
        CHECK (r.convertTo0to1 (static_cast<float> (def->min)) == 0.0f);
        CHECK (r.convertTo0to1 (static_cast<float> (def->max)) == 1.0f);
        CHECK (r.convertFrom0to1 (r.convertTo0to1 (static_cast<float> (def->def))) == static_cast<float> (def->def));
        CHECK (r.getNormalisableRange().interval == static_cast<float> (def->step));

        // Strictly rising and snapped to the step all the way.
        float last = -1.0f;
        for (int i = 0; i <= 200; ++i)
        {
            const float v = r.convertFrom0to1 (static_cast<float> (i) / 200.0f);
            CHECK (v >= last);
            CHECK (v == static_cast<float> (def->step * std::round (v / def->step)));
            last = v;
        }
    }

    // The other Float params stay linear (the layer rows of PLAN 3.4 not marked log).
    for (const char* id : { "noiseLevel", "noiseSweep", "noiseAttack", "noiseHold", "hitLevel", "hitOffset", "clickNoise", "clickBlip",
                            "mixBodyDb", "mixHitDb", "mixSampleDb", "mixNoiseDb", "mixSubDb", "envAttackLevel", "envSustainLevel",
                            "waveBend", "sampleOffset" })
    {
        INFO (id);
        CHECK_FALSE (bd::plugin::findParam (id)->log);
        CHECK_FALSE (bd::plugin::findParam (id)->square);
    }
    CHECK_FALSE (bd::plugin::findParam ("outCeiling")->log);
    CHECK (param (*p, "outCeiling").convertFrom0to1 (0.5f) == Catch::Approx (-6.0).margin (0.06));
}

// PLAN v3.1 C5: every row of step 4 re-renders except envReleaseMs (the voice applies the release per block, like ampRelMs).
TEST_CASE_METHOD (PluginTestFixture, "plugin_params_step4_rows_rerender_but_the_release")
{
    const auto& defs = bd::plugin::paramDefs();
    for (std::size_t i = kStep3Params; i < defs.size(); ++i)
    {
        INFO (defs[i].id);
        CHECK (defs[i].rerender == (std::string (defs[i].id) != "envReleaseMs"));
    }
    // The legacy rows of step 1-3 keep their flags (they still exist for old projects and automation).
    CHECK (bd::plugin::findParam ("length")->rerender);
    CHECK_FALSE (bd::plugin::findParam ("ampRelMs")->rerender);

    auto p = makeProcessor();
    auto& store = p->takeStore();
    const auto g0 = store.generation();
    setPlain (*p, "envReleaseMs", 640);
    p->pollParams();
    CHECK (store.generation() == g0);
    CHECK (getPlain (*p, "envReleaseMs") == Catch::Approx (640.0));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_display_names_are_unique")
{
    auto p = makeProcessor();
    std::set<std::string> names;
    for (const auto& d : bd::plugin::paramDefs())
    {
        INFO (d.id);
        CHECK (names.insert (d.name).second);
    }
    CHECK (names.size() == bd::plugin::kParamCount);
    // The host sees the same names, and "Release" stays the master's.
    std::set<std::string> hostNames;
    for (auto* prm : p->getParameters())
        CHECK (hostNames.insert (prm->getName (64).toStdString()).second);
    CHECK (std::string (bd::plugin::findParam ("outRelease")->name) == "Release");
    CHECK (std::string (bd::plugin::findParam ("ampRelMs")->name) == "Amp release");
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_square_mapping_round_trip_and_snap")
{
    auto p = makeProcessor();
    const auto* def = bd::plugin::findParam ("ampRelMs");
    REQUIRE (def != nullptr);
    CHECK (def->square);
    CHECK_FALSE (def->log);
    auto& r = param (*p, "ampRelMs");

    // v = min + (max - min) * x^2, snapped to the step.
    CHECK (r.convertFrom0to1 (0.0f) == 0.0f);
    CHECK (r.convertFrom0to1 (1.0f) == 2000.0f);
    CHECK (r.convertFrom0to1 (0.5f) == 500.0f);
    CHECK (r.convertFrom0to1 (0.1f) == Catch::Approx (20.0).margin (0.06));
    CHECK (r.convertTo0to1 (0.0f) == 0.0f);
    CHECK (r.convertTo0to1 (2000.0f) == 1.0f);
    CHECK (r.convertTo0to1 (500.0f) == Catch::Approx (0.5).margin (1e-6));
    // Out of range values clamp.
    CHECK (r.convertTo0to1 (-5.0f) == 0.0f);
    CHECK (r.convertTo0to1 (5000.0f) == 1.0f);

    // The default and a few values come back through the 0..1 value.
    for (const double v : { 0.0, 0.1, 1.5, 20.0, 100.0, 250.0, 999.9, 2000.0 })
    {
        INFO (v);
        CHECK (r.convertFrom0to1 (r.convertTo0to1 (static_cast<float> (v))) == Catch::Approx (v).margin (0.1001));
    }
    CHECK (r.convertFrom0to1 (r.getDefaultValue()) == 100.0f);

    // Rising, snapped to 0.1 all the way, with fine steps near 0 (the point of the mapping).
    float last = -1.0f;
    for (int i = 0; i <= 400; ++i)
    {
        const float v = r.convertFrom0to1 (static_cast<float> (i) / 400.0f);
        CHECK (v >= last);
        CHECK (std::abs (static_cast<double> (v) - 0.1 * std::round (static_cast<double> (v) / 0.1)) < 1e-4);
        last = v;
    }
    CHECK (r.convertFrom0to1 (0.01f) < 1.0f);   // the lowest 1 % of the travel is under 1 ms

    // Host-side snapping (the same rule as snapToStep) and the range interval.
    CHECK (r.getNormalisableRange().interval == 0.1f);
    CHECK (bd::plugin::snapToStep (*def, 123.456) == Catch::Approx (123.5).margin (1e-9));
    CHECK (bd::plugin::snapToStep (*def, 0.04) == 0.0);
    CHECK (bd::plugin::snapToStep (*def, 2500) == 2000.0);
    CHECK (bd::plugin::snapToStep (*def, -3) == 0.0);

    // The other Float params are not square.
    for (const auto& d : bd::plugin::paramDefs())
        if (std::string (d.id) != "ampRelMs")
            CHECK_FALSE (d.square);
}

TEST_CASE ("plugin_params_snap_to_step")
{
    const auto& sub = *bd::plugin::findParam ("subDb");
    CHECK (bd::plugin::snapToStep (sub, -6.04) == Catch::Approx (-6.0).margin (1e-12));
    CHECK (bd::plugin::snapToStep (sub, -99) == -36.0);
    CHECK (bd::plugin::snapToStep (sub, 3) == 0.0);
    CHECK (std::signbit (bd::plugin::snapToStep (sub, -0.04)) == false);   // never -0

    const auto& len = *bd::plugin::findParam ("length");
    CHECK (bd::plugin::snapToStep (len, 1234.5678) == 1235.0);
    CHECK (bd::plugin::snapToStep (len, 1.0) == 30.0);
    CHECK (bd::plugin::snapToStep (len, 99999) == 3000.0);

    const auto& tone = *bd::plugin::findParam ("dirtTone");
    CHECK (bd::plugin::snapToStep (tone, 0.12345) == Catch::Approx (0.123).margin (1e-12));

    const auto& wave = *bd::plugin::findParam ("wave");
    CHECK (bd::plugin::snapToStep (wave, 1.4) == 1.0);
    CHECK (bd::plugin::snapToStep (wave, 7) == 3.0);

    const auto& xo = *bd::plugin::findParam ("wideXover");
    CHECK (bd::plugin::snapToStep (xo, 1499.6) == 1500.0);
    CHECK (bd::plugin::snapToStep (xo, 10) == 300.0);
    const auto& ceil = *bd::plugin::findParam ("outCeiling");
    CHECK (bd::plugin::snapToStep (ceil, -0.34) == Catch::Approx (-0.3).margin (1e-12));
    CHECK (bd::plugin::snapToStep (ceil, 2) == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_listener_marks_dirty_poll_sends_spec")
{
    auto p = makeProcessor();   // prepareToPlay polled once
    auto& store = p->takeStore();
    const auto g0 = store.generation();
    CHECK (g0 >= 1);

    p->pollParams();   // nothing changed
    CHECK (store.generation() == g0);

    // Parameters that do not change a take: no new spec.
    setPlain (*p, "glideMs", 300);
    setPlain (*p, "glideMode", 2);
    setPlain (*p, "outDb", -3);
    setPlain (*p, "playStyle", 0);
    setPlain (*p, "glideSync", 1);
    setPlain (*p, "glideNote", 4);
    p->pollParams();
    CHECK (store.generation() == g0);

    // A render parameter: exactly one new spec, however often it moved.
    setPlain (*p, "subDb", -12);
    setPlain (*p, "subDb", -9);
    setPlain (*p, "wave", 2);
    p->pollParams();
    CHECK (store.generation() == g0 + 1);
    p->pollParams();
    CHECK (store.generation() == g0 + 1);

    // Every master parameter is a render change, one new spec each.
    const std::pair<const char*, double> masters[] = {
        { "filterAmount", 0.4 }, { "filterSlope", 1 }, { "filterRes", 0.5 }, { "filterKeepSub", 1 }, { "wideAmount", 0.6 },
        { "wideXover", 900 }, { "wideMonoCheck", 1 }, { "outPush", 0.3 }, { "outMode", 2 }, { "outKnee", 0.5 },
        { "outRelease", 120 }, { "outCeiling", -1.5 } };
    auto gen = store.generation();
    for (const auto& [id, v] : masters)
    {
        INFO (id);
        setPlain (*p, id, v);
        p->pollParams();
        CHECK (store.generation() == gen + 1);
        ++gen;
    }

    // New curves are a render change too.
    auto spec = p->curves();
    spec.amp[1].v = 0.5;
    p->setCurves (spec.pitch, spec.amp);
    p->pollParams();
    CHECK (store.generation() == gen + 1);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_spec_mapping")
{
    auto p = makeProcessor();
    setPlain (*p, "length", 800);
    setPlain (*p, "wave", 3);
    setPlain (*p, "subOn", 0);
    setPlain (*p, "subDb", -12.5);
    setPlain (*p, "subOct", 2);
    setPlain (*p, "glideMode", 2);
    setPlain (*p, "glideMs", 250);
    setPlain (*p, "dirtAmount", 40);
    setPlain (*p, "dirtChar", 5);
    setPlain (*p, "outDb", -4.5);
    setPlain (*p, "playStyle", 0);

    setPlain (*p, "mixSubOn", 0);
    setPlain (*p, "mixSubDb", -12.5);

    // PLAN v3.1 C5 (W3-A): length, subOn and subDb are legacy rows. The length is derived (hold 400 + 10 ms), the sub
    // level and switch are the sub lane of the mix; sub.on/db of the spec stay those of the curves.
    const auto curves = p->curves();
    auto s = p->currentSpec();
    CHECK (s.length == 410.0);
    CHECK (s.wave == bd::Wave::Square);
    CHECK (s.sub.on == curves.sub.on);
    CHECK (s.sub.db == curves.sub.db);
    CHECK (s.mix.present);
    CHECK_FALSE (s.mix.sub.on);
    CHECK (s.mix.sub.db == Catch::Approx (-12.5).margin (1e-9));
    CHECK (s.sub.octave == -2);
    CHECK (s.glide.mode == bd::GlideMode::always);
    CHECK (s.glide.ms == 250.0);
    CHECK (s.dirt.amount == Catch::Approx (0.4).margin (1e-9));
    CHECK (s.dirt.character == bd::dirt::Character::Damn);
    CHECK (s.outDb == Catch::Approx (-4.5).margin (1e-9));
    CHECK (s.playStyle == bd::PlayStyle::trigger);
    CHECK_FALSE (s.dirt.fine.has_value());   // dirtFine is off: the character's own defaults

    setPlain (*p, "dirtFine", 1);
    setPlain (*p, "dirtTone", -0.25);
    setPlain (*p, "dirtBite", 0.9);
    s = p->currentSpec();
    REQUIRE (s.dirt.fine.has_value());
    CHECK (*s.dirt.fine->tone == Catch::Approx (-0.25).margin (1e-9));
    CHECK (*s.dirt.fine->bite == Catch::Approx (0.9).margin (1e-9));
    CHECK (*s.dirt.fine->bias == Catch::Approx (0.3).margin (1e-9));
    CHECK (*s.dirt.fine->breakup == Catch::Approx (0.55).margin (1e-9));
    CHECK (*s.dirt.fine->sub == Catch::Approx (0.45).margin (1e-9));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_spec_mapping_step2")
{
    auto p = makeProcessor();
    // Defaults: the master chain is neutral and the glide is in ms.
    auto s = p->currentSpec();
    CHECK_FALSE (s.glide.sync);
    CHECK (s.glide.note == 10);
    CHECK (s.master.filter.amount == 0.0);
    CHECK (s.master.filter.slope == 12);
    CHECK (s.master.filter.res == 0.0);
    CHECK_FALSE (s.master.filter.keepSub);
    CHECK (s.master.wide.amount == 0.0);
    CHECK (s.master.wide.xover == 1500.0);
    CHECK_FALSE (s.master.wide.monoCheck);
    CHECK (s.master.out.push == 0.0);
    CHECK (s.master.out.mode == bd::master::MasterSettings::Mode::limit);
    CHECK (s.master.out.knee == Catch::Approx (0.35).margin (1e-9));
    CHECK (s.master.out.release == 60.0);
    CHECK (s.master.out.ceiling == Catch::Approx (-0.3).margin (1e-9));

    setPlain (*p, "glideSync", 1);
    setPlain (*p, "glideNote", 7);
    setPlain (*p, "filterAmount", -0.75);
    setPlain (*p, "filterSlope", 1);
    setPlain (*p, "filterRes", 0.9);
    setPlain (*p, "filterKeepSub", 1);
    setPlain (*p, "wideAmount", 0.55);
    setPlain (*p, "wideXover", 4000);
    setPlain (*p, "wideMonoCheck", 1);
    setPlain (*p, "outPush", 0.8);
    setPlain (*p, "outMode", 2);
    setPlain (*p, "outKnee", 0.9);
    setPlain (*p, "outRelease", 250);
    setPlain (*p, "outCeiling", -6);

    s = p->currentSpec();
    CHECK (s.glide.sync);
    CHECK (s.glide.note == 7);
    CHECK (s.master.filter.amount == Catch::Approx (-0.75).margin (1e-9));
    CHECK (s.master.filter.slope == 24);
    CHECK (s.master.filter.res == Catch::Approx (0.9).margin (1e-6));
    CHECK (s.master.filter.keepSub);
    CHECK (s.master.wide.amount == Catch::Approx (0.55).margin (1e-9));
    CHECK (std::abs (s.master.wide.xover - 4000.0) <= 1.0);
    CHECK (s.master.wide.monoCheck);
    CHECK (s.master.out.push == Catch::Approx (0.8).margin (1e-9));
    CHECK (s.master.out.mode == bd::master::MasterSettings::Mode::both);
    CHECK (s.master.out.knee == Catch::Approx (0.9).margin (1e-9));
    CHECK (std::abs (s.master.out.release - 250.0) <= 1.0);
    CHECK (s.master.out.ceiling == Catch::Approx (-6.0).margin (1e-9));

    setPlain (*p, "outMode", 0);
    CHECK (p->currentSpec().master.out.mode == bd::master::MasterSettings::Mode::clip);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_master_change_reaches_store_with_master_set")
{
    auto p = makeProcessor();
    auto& store = p->takeStore();
    const auto g0 = store.generation();
    setPlain (*p, "wideAmount", 0.6);
    setPlain (*p, "outMode", 0);
    p->pollParams();
    CHECK (store.generation() == g0 + 1);   // marked dirty, one spec
    const auto spec = p->currentSpec();     // the store keeps no spec to read back; this is what pollParams passed on
    CHECK (spec.master.wide.amount == Catch::Approx (0.6).margin (1e-9));
    CHECK (spec.master.out.mode == bd::master::MasterSettings::Mode::clip);
}

// ---- plugin_adsr_: the amp release as host parameters and as processor curves (PLAN 3.4, 3.7, 9.1 A1) ----

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_fresh_instance_is_the_adsr_factory")
{
    // Step 5 (owner 2026-12-10): a fresh instance is Start 808 with the envelope B (defaultSpec4): attack 0.5 ms to 100 % (bend
    // -0.35), hold 400 ms at 25 %, release 500 ms (bend -0.3). The release is always by time from envReleaseMs. The old rows
    // ampRelMode/ampRelMs keep their defaults but no longer reach the sound.
    auto p = makeProcessor();
    CHECK (getPlain (*p, "ampRelMode") == 1.0);    // legacy, the default as before
    CHECK (getPlain (*p, "ampRelMs") == Catch::Approx (100.0).margin (1e-4));
    CHECK (getPlain (*p, "envReleaseMs") == Catch::Approx (500.0).margin (1e-4));

    const auto c = p->curves();
    const int last = static_cast<int> (c.amp.size()) - 1;
    CHECK (c.ampHold == last);
    REQUIRE (c.amp.size() == 3);
    CHECK (c.amp[0] == bd::Dot { 0, 0, 0 });
    CHECK (c.amp[1] == bd::Dot { 0.5, 1, -0.35 });
    CHECK (c.amp[2] == bd::Dot { 400, 0.25, 0 });
    CHECK (c.release.c == -0.3);

    const auto spec = p->currentSpec();
    CHECK (spec.ampHold == static_cast<int> (spec.amp.size()) - 1);
    CHECK (spec.env == 1);
    CHECK (spec.release.mode == bd::SoundSpec::Release::Mode::time);
    CHECK (spec.release.ms == Catch::Approx (500.0).margin (1e-9));
    CHECK (spec.release.c == -0.3);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_default_params_equal_default_spec4")
{
    // The parameter defaults of the envelope and the curves of a fresh processor are one thing: defaultSpec4 (step 5).
    const bd::SoundSpec d = bd::plugin::defaultSpec4();
    auto def = [] (const char* id) {
        const auto* x = bd::plugin::findParam (id);
        REQUIRE (x != nullptr);
        return x->def;
    };
    CHECK (def ("envAttackMs") == Catch::Approx (d.amp[1].t));
    CHECK (def ("envAttackLevel") == Catch::Approx (d.amp[1].v));
    CHECK (def ("envSustainMs") == Catch::Approx (d.amp.back().t));
    CHECK (def ("envSustainLevel") == Catch::Approx (d.amp.back().v));
    CHECK (def ("envReleaseMs") == Catch::Approx (d.release.ms));
    CHECK (d.release.mode == bd::SoundSpec::Release::Mode::time);
    CHECK (d.ampHold == 2);
    CHECK (d.length == Catch::Approx (410.0));
    const auto p = makeProcessor();
    CHECK (p->curves().amp == d.amp);
    CHECK (p->curves().release.c == d.release.c);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_current_spec_release_follows_the_params")
{
    // PLAN v3.1 C5 (W3-A): the release is always by time, its length is envReleaseMs; ampRelMode and ampRelMs are legacy rows
    // (registered, dead for the sound).
    auto p = makeProcessor();

    setPlain (*p, "ampRelMode", 0);
    CHECK (p->currentSpec().release.mode == bd::SoundSpec::Release::Mode::time);
    setPlain (*p, "ampRelMs", 640);
    CHECK (p->currentSpec().release.ms == Catch::Approx (500.0).margin (1e-6));   // the default of envReleaseMs (step 5)

    // The time is the plain value of envReleaseMs snapped to 0.1 ms, 0.5..4000.
    for (const auto& [set, want] : { std::pair { 250.0, 250.0 }, { 0.0, 0.5 }, { 4000.0, 4000.0 }, { 12.34, 12.3 }, { 5000.0, 4000.0 } })
    {
        INFO (set);
        setPlain (*p, "envReleaseMs", set);
        CHECK (p->currentSpec().release.ms == Catch::Approx (want).margin (1e-6));
    }

    // The shape c comes from the curves, not from a host parameter.
    const auto c0 = p->curves();
    p->setCurves (c0.pitch, c0.amp, c0.ampHold, 0.55);
    CHECK (p->currentSpec().release.c == 0.55);
    CHECK (p->curves().release.c == 0.55);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_set_curves_carries_the_mark_and_c")
{
    auto p = makeProcessor();
    putStep4Default (*p);   // these cases need the 4 dots of the old default (step 5 default has 3)
    const auto base = p->curves();
    REQUIRE (base.amp.size() >= 4);

    // The 2-arg form: no mark, the default shape.
    p->setCurves (base.pitch, base.amp, 2, 0.8);
    CHECK (p->curves().ampHold == 2);
    CHECK (p->curves().release.c == 0.8);
    p->setCurves (base.pitch, base.amp);
    CHECK (p->curves().ampHold == -1);
    CHECK (p->curves().release.c == -0.3);

    // The 4-arg form stores all four.
    auto amp = base.amp;
    amp[1].v = 0.7;
    p->setCurves (base.pitch, amp, 2, -0.6);
    const auto c = p->curves();
    CHECK (c.pitch == base.pitch);
    CHECK (c.amp == amp);
    CHECK (c.ampHold == 2);
    CHECK (c.release.c == -0.6);
    // PLAN v3.1 C2 (W3-A): what plays has the mark on its sustain, the last dot, whatever mark the curves keep.
    CHECK (p->currentSpec().ampHold == static_cast<int> (p->currentSpec().amp.size()) - 1);
    CHECK (p->currentSpec().release.c == -0.6);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_set_curves_normalizes_the_mark_and_c")
{
    auto p = makeProcessor();
    putStep4Default (*p);   // these cases need the 4 dots of the old default (step 5 default has 3)
    const auto base = p->curves();
    const int last = static_cast<int> (base.amp.size()) - 1;
    REQUIRE (last >= 3);

    // A mark on the first dot or out of the vector is no mark (as SoundSpec fromJson reads it back). The last dot is a mark
    // since PLAN v3.1 C2 (the sustain of the v4 envelope, W3-A).
    for (const int bad : { 0, last + 1, -5, 1000 })
    {
        INFO (bad);
        p->setCurves (base.pitch, base.amp, bad, -0.3);
        CHECK (p->curves().ampHold == -1);
    }
    p->setCurves (base.pitch, base.amp, 1, -0.3);
    CHECK (p->curves().ampHold == 1);
    p->setCurves (base.pitch, base.amp, last - 1, -0.3);
    CHECK (p->curves().ampHold == last - 1);
    p->setCurves (base.pitch, base.amp, last, -0.3);
    CHECK (p->curves().ampHold == last);

    // The shape is clamped to -1..1, not a number is the default.
    p->setCurves (base.pitch, base.amp, -1, 5.0);
    CHECK (p->curves().release.c == 1.0);
    p->setCurves (base.pitch, base.amp, -1, -5.0);
    CHECK (p->curves().release.c == -1.0);
    p->setCurves (base.pitch, base.amp, -1, std::nan (""));
    CHECK (p->curves().release.c == -0.3);

    // The saved state reads back what plays: the curves drop the bad mark, what plays has it on the sustain (v4, W3-A).
    p->setCurves (base.pitch, base.amp, 0, 5.0);
    CHECK (p->curves().ampHold == -1);
    CHECK (p->currentSpec().ampHold == static_cast<int> (p->currentSpec().amp.size()) - 1);
    CHECK (p->currentSpec().release.c == 1.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_c_alone_does_not_rerender_the_mark_does")
{
    auto p = makeProcessor();
    putStep4Default (*p);   // the mark moves between the dots of the old default (step 5 default has 3)
    auto& store = p->takeStore();
    const auto base = p->curves();
    const auto g0 = store.generation();

    // Release parameters are not render parameters.
    setPlain (*p, "ampRelMode", 0);
    setPlain (*p, "ampRelMs", 640);
    p->pollParams();
    CHECK (store.generation() == g0);

    // The same curves again, and a change of c alone: no new spec (the cache key ignores the release anyway).
    p->setCurves (base.pitch, base.amp, base.ampHold, base.release.c);
    p->pollParams();
    CHECK (store.generation() == g0);
    p->setCurves (base.pitch, base.amp, base.ampHold, 0.4);
    p->pollParams();
    CHECK (store.generation() == g0);
    CHECK (p->curves().release.c == 0.4);

    // The mark, the amp and the pitch are render changes: one new spec each.
    p->setCurves (base.pitch, base.amp, 2, 0.4);
    p->pollParams();
    CHECK (store.generation() == g0 + 1);
    auto amp = base.amp;
    amp[2].v = 0.4;
    p->setCurves (base.pitch, amp, 2, 0.4);
    p->pollParams();
    CHECK (store.generation() == g0 + 2);
    auto pitch = base.pitch;
    pitch[1].v += 5.0;
    p->setCurves (pitch, amp, 2, 0.4);
    p->pollParams();
    CHECK (store.generation() == g0 + 3);
    p->setCurves (pitch, amp, -1, 0.4);   // dropping the mark
    p->pollParams();
    CHECK (store.generation() == g0 + 4);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_adsr_state_set_passes_mark_and_c_of_the_snapshot")
{
    // Whatever the codec decodes (today the defaults, mark and c from W3-C on) lands in the curves of the processor.
    auto src = makeProcessor();
    const auto bytes = stateBytes (*src);
    bd::plugin::state::Snapshot snap;
    REQUIRE (bd::plugin::state::decode (bytes.data(), bytes.size(), snap));

    auto p = makeProcessor();
    p->setCurves (p->curves().pitch, p->curves().amp, 2, 0.9);
    loadBytes (*p, bytes);
    CHECK (p->curves().ampHold == snap.curves.ampHold);
    CHECK (p->curves().release.c == snap.curves.release.c);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_params_hit_follow_reaches_the_spec")
{
    auto p = makeProcessor();
    CHECK_FALSE (p->currentSpec().layer.hit.follow);
    setPlain (*p, "hitFollow", 1);
    CHECK (p->currentSpec().layer.hit.follow);
    setPlain (*p, "hitFollow", 0);
    CHECK_FALSE (p->currentSpec().layer.hit.follow);
}
