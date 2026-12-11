#include "plugin/Params.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

#include "core/voice/glide_sync.h"

namespace bd::plugin
{

namespace
{
    constexpr const char* kWave[] = { "sine", "triangle", "saw", "square" };
    constexpr const char* kOnOff[] = { "off", "on" };
    constexpr const char* kSubOct[] = { "0", "-1", "-2" };
    constexpr const char* kGlide[] = { "off", "legato", "always" };
    constexpr const char* kChar[] = { "EMBER", "FIST", "TORN", "SNARL", "DISRESPECT", "DAMN" };
    constexpr const char* kFine[] = { "character", "custom" };
    constexpr const char* kPlay[] = { "trigger", "note" };

    constexpr const char* kSlope[] = { "12 dB", "24 dB" };
    constexpr const char* kMode[] = { "clip", "limit", "both" };
    constexpr const char* kRelMode[] = { "curve", "time" };
    constexpr const char* kNoiseType[] = { "LP", "BP", "HP" };
    constexpr const char* kHitSource[] = { "off", "click", "sample" };
    constexpr const char* kNoiseLen[] = { "short", "whole" };

    // The 13 note labels of core/voice/glide_sync.h (the order is the stored index).
    constexpr std::array<const char*, bd::kGlideNoteCount> kGlideNotes = [] {
        std::array<const char*, bd::kGlideNoteCount> a {};
        for (int i = 0; i < bd::kGlideNoteCount; ++i)
            a[static_cast<std::size_t> (i)] = bd::glide_sync_detail::kNotes[i].label;
        return a;
    }();

    using K = ParamKind;

    const std::array<ParamDef, kParamCount> kDefs = { {
        { "length",     "Length",         K::Float,  30.0,  3000.0, 1200.0, 1.0,   "ms", {},      true  },
        { "wave",       "Wave",           K::Choice, 0.0,   3.0,    0.0,    1.0,   "",   kWave,    true  },
        { "subOn",      "Sub",            K::Switch, 0.0,   1.0,    1.0,    1.0,   "",   kOnOff,   true  },
        { "subDb",      "Sub level",      K::Float,  -36.0, 0.0,    -6.0,   0.1,   "dB", {},       true  },
        { "subOct",     "Sub octave",     K::Choice, 0.0,   2.0,    0.0,    1.0,   "",   kSubOct,  true  },
        { "glideMode",  "Glide",          K::Choice, 0.0,   2.0,    1.0,    1.0,   "",   kGlide,   false },
        { "glideMs",    "Glide time",     K::Float,  0.0,   1000.0, 90.0,   1.0,   "ms", {},       false },
        { "dirtAmount", "Dirt",           K::Float,  0.0,   100.0,  0.0,    0.1,   "%",  {},       true  },
        { "dirtChar",   "Dirt character", K::Choice, 0.0,   5.0,    2.0,    1.0,   "",   kChar,    true  },
        { "dirtFine",   "Dirt fine",      K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kFine,    true  },
        { "dirtTone",   "Dirt tone",      K::Float,  -1.0,  1.0,    0.0,    0.001, "",   {},       true  },
        { "dirtBite",   "Dirt bite",      K::Float,  0.0,   1.0,    0.7,    0.001, "",   {},       true  },
        { "dirtBias",   "Dirt bias",      K::Float,  0.0,   1.0,    0.3,    0.001, "",   {},       true  },
        { "dirtBreakup","Dirt break-up",  K::Float,  0.0,   1.0,    0.55,   0.001, "",   {},       true  },
        { "dirtSub",    "Dirt low guard", K::Float,  0.0,   1.0,    0.45,   0.001, "",   {},       true  },
        { "outDb",      "Output",         K::Float,  -24.0, 6.0,    0.0,    0.1,   "dB", {},       false },
        { "playStyle",  "Play style",     K::Choice, 0.0,   1.0,    1.0,    1.0,   "",   kPlay,    false },
        // Step 2 (ParameterID version 2): glide tied to the host tempo, then the master section.
        { "glideSync",  "Glide sync",     K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kOnOff,   false },
        { "glideNote",  "Glide note",     K::Choice, 0.0,   12.0,   10.0,   1.0,   "",   kGlideNotes, false },
        { "filterAmount","Filter",        K::Float,  -1.0,  1.0,    0.0,    0.001, "",   {},       true  },
        { "filterSlope","Filter slope",   K::Choice, 0.0,   1.0,    0.0,    1.0,   "",   kSlope,   true  },
        { "filterRes",  "Filter resonance",K::Float, 0.0,   0.9,    0.0,    0.01,  "",   {},       true  },
        { "filterKeepSub","Filter keeps sub",K::Switch,0.0, 1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        { "wideAmount", "Wide",           K::Float,  0.0,   1.0,    0.0,    0.01,  "",   {},       true  },
        { "wideXover",  "Wide crossover", K::Float,  300.0, 8000.0, 1500.0, 1.0,   "Hz", {},       true,  true },
        { "wideMonoCheck","Wide mono check",K::Switch,0.0,  1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        { "outPush",    "Push",           K::Float,  0.0,   1.0,    0.0,    0.01,  "",   {},       true  },
        { "outMode",    "Out mode",       K::Choice, 0.0,   2.0,    1.0,    1.0,   "",   kMode,    true  },
        { "outKnee",    "Knee",           K::Float,  0.0,   1.0,    0.35,   0.01,  "",   {},       true  },
        { "outRelease", "Release",        K::Float,  10.0,  500.0,  60.0,   1.0,   "ms", {},       true,  true },
        { "outCeiling", "Ceiling",        K::Float,  -12.0, 0.0,    -0.3,   0.1,   "dB", {},      true  },
        // Step 3 (ParameterID version 3): the amp release of the voice (no re-render: the voice applies it per block).
        { "ampRelMode", "Amp release mode", K::Choice, 0.0,  1.0,    1.0,    1.0,   "",   kRelMode, false },
        { "ampRelMs",   "Amp release",    K::Float,  0.0,   2000.0, 100.0,  0.1,   "ms", {},       false, false, true },
        // Step 3, the sample layer (PLAN 3.4): engine units as in the spec, every row re-renders.
        { "noiseLevel", "Noise level",    K::Float,  0.0,   3.0,    0.0,    0.01,  "",   {},       true  },
        { "noiseType",  "Noise type",     K::Choice, 0.0,   2.0,    1.0,    1.0,   "",   kNoiseType, true },
        { "noiseFreq",  "Noise freq",     K::Float,  20.0,  20000.0, 3000.0, 1.0,  "Hz", {},       true,  true },
        { "noiseFreqEnd","Noise freq end",K::Float,  20.0,  20000.0, 3000.0, 1.0,  "Hz", {},       true,  true },
        { "noiseSweep", "Noise sweep",    K::Float,  0.0,   2000.0, 30.0,   1.0,   "ms", {},       true  },
        { "noiseQ",     "Noise Q",        K::Float,  0.3,   12.0,   0.8,    0.01,  "",   {},       true,  true },
        { "noiseAttack","Noise attack",   K::Float,  0.0,   200.0,  0.5,    0.1,   "ms", {},       true  },
        { "noiseHold",  "Noise hold",     K::Float,  0.0,   2000.0, 0.0,    1.0,   "ms", {},       true  },
        { "noiseDecay", "Noise decay",    K::Float,  1.0,   3000.0, 40.0,   1.0,   "ms", {},       true,  true },
        { "hitSource",  "Hit source",     K::Choice, 0.0,   2.0,    0.0,    1.0,   "",   kHitSource, true },
        { "hitLevel",   "Hit level",      K::Float,  0.0,   1.5,    0.4,    0.01,  "",   {},       true  },
        { "hitOffset",  "Hit offset",     K::Float,  0.0,   20.0,   0.0,    0.1,   "ms", {},       true  },
        { "hitHp",      "Hit low cut",    K::Float,  20.0,  5000.0, 20.0,   1.0,   "Hz", {},       true,  true },
        { "clickNoise", "Click noise",    K::Float,  0.0,   1.0,    0.5,    0.01,  "",   {},       true  },
        { "clickBlip",  "Click blip",     K::Float,  0.0,   1.0,    0.5,    0.01,  "",   {},       true  },
        { "clickDecay", "Click decay",    K::Float,  0.5,   60.0,   6.0,    0.1,   "ms", {},       true,  true },
        { "clickTone",  "Click tone",     K::Float,  200.0, 16000.0, 4000.0, 1.0,  "Hz", {},       true,  true },
        { "clickPitch", "Click pitch",    K::Float,  100.0, 5000.0, 1500.0, 1.0,   "Hz", {},       true,  true },
        // The sample of the hit follows the key (PLAN 4.1): resampled per note on the worker.
        { "hitFollow",  "Hit follows key", K::Switch, 0.0,  1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        // Step 4 (ParameterID version 4, PLAN v3.1 C5): the MIX lanes (spec.mix; -60 dB = off), the amp envelope (amp[1],
        // amp.back() and release.ms of the spec; the release is applied by the voice, no re-render), the bend of the wave,
        // the noise length (short = its own burst, whole = the whole note), the sample lane filters and the tick high cut.
        { "mixBodyDb",  "Mix body",       K::Float,  -60.0, 12.0,   0.0,    0.1,   "dB", {},       true  },
        { "mixBodyOn",  "Mix body on",    K::Switch, 0.0,   1.0,    1.0,    1.0,   "",   kOnOff,   true  },
        { "mixHitDb",   "Mix tick",       K::Float,  -60.0, 12.0,   -8.0,   0.1,   "dB", {},       true  },
        { "mixHitOn",   "Mix tick on",    K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        { "mixSampleDb","Mix sample",     K::Float,  -60.0, 12.0,   -8.0,   0.1,   "dB", {},       true  },
        { "mixSampleOn","Mix sample on",  K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        { "mixNoiseDb", "Mix noise",      K::Float,  -60.0, 12.0,   -6.0,   0.1,   "dB", {},       true  },
        { "mixNoiseOn", "Mix noise on",   K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kOnOff,   true  },
        { "mixSubDb",   "Mix sub",        K::Float,  -60.0, 12.0,   -6.0,   0.1,   "dB", {},       true  },
        { "mixSubOn",   "Mix sub on",     K::Switch, 0.0,   1.0,    1.0,    1.0,   "",   kOnOff,   true  },
        { "envAttackMs","Env attack",     K::Float,  0.5,   2000.0, 0.5,    0.1,   "ms", {},       true,  true },
        { "envAttackLevel","Env attack level",K::Float,0.01,1.0,    1.0,    0.001, "",   {},       true  },
        { "envSustainMs","Env hold",      K::Float,  1.5,   3000.0, 400.0,  0.1,   "ms", {},       true,  true },
        { "envSustainLevel","Env hold level",K::Float,0.0,1.0,   0.25,   0.001, "",   {},       true  },
        { "envReleaseMs","Env release",   K::Float,  0.5,   4000.0, 500.0,  0.1,   "ms", {},       false, true },
        { "waveBend",   "Wave bend",      K::Float,  -1.0,  1.0,    0.0,    0.001, "",   {},       true  },
        { "noiseLen",   "Noise length",   K::Switch, 0.0,   1.0,    0.0,    1.0,   "",   kNoiseLen, true },
        { "sampleOffset","Sample offset", K::Float,  0.0,   20.0,   0.0,    0.1,   "ms", {},       true  },
        { "sampleHp",   "Sample low cut", K::Float,  20.0,  5000.0, 20.0,   1.0,   "Hz", {},       true,  true },
        { "sampleLp",   "Sample high cut",K::Float,  200.0, 20000.0, 20000.0, 1.0, "Hz", {},       true,  true },
        { "hitLp",      "Hit high cut",   K::Float,  200.0, 20000.0, 20000.0, 1.0, "Hz", {},       true,  true },
    } };

    int decimalsOf (double step)
    {
        if (step >= 1.0) return 0;
        if (step >= 0.1) return 1;
        return 3;
    }

    // The 17 rows of step 1 keep version hint 1 (index < kStep1Count), the rows of step 2 get 2, the rows of step 3 get 3,
    // the rows of step 4 get 4.
    constexpr std::size_t kStep1Count = 17;
    constexpr std::size_t kStep2Count = 31;   // indices from here on (amp release, layer) get 3
    constexpr std::size_t kStep3Count = 52;   // indices from here on (MIX, envelope, bend, sample lane) get 4

    juce::ParameterID idOf (const ParamDef& d)
    {
        const auto index = static_cast<std::size_t> (&d - kDefs.data());
        return juce::ParameterID { d.id, index < kStep1Count ? 1 : (index < kStep2Count ? 2 : (index < kStep3Count ? 3 : 4)) };
    }

    // Exact log mapping (min > 0): 0..1 <-> min * (max / min) ^ x, with the value snapped to the step.
    juce::NormalisableRange<float> logRange (const ParamDef& d)
    {
        const double lo = d.min, hi = d.max, step = d.step;
        juce::NormalisableRange<float> range (
            static_cast<float> (lo), static_cast<float> (hi),
            [lo, hi, step] (float, float, float x01) {
                const double v = lo * std::pow (hi / lo, static_cast<double> (x01));
                return static_cast<float> (std::clamp (step * std::round (v / step), lo, hi));
            },
            [lo, hi] (float, float, float v) {
                // The float ends (0.3f is not 0.3) map to exactly 0 and 1.
                if (v <= static_cast<float> (lo)) return 0.0f;
                if (v >= static_cast<float> (hi)) return 1.0f;
                const double x = std::log (std::clamp (static_cast<double> (v), lo, hi) / lo) / std::log (hi / lo);
                return static_cast<float> (std::clamp (x, 0.0, 1.0));
            },
            [lo, hi, step] (float, float, float v) {
                return static_cast<float> (std::clamp (step * std::round (static_cast<double> (v) / step), lo, hi));
            });
        range.interval = static_cast<float> (step);   // the host shows the step; the lambdas do the work
        return range;
    }

    // Square mapping: 0..1 <-> min + (max - min) * x^2, with the value snapped to the step.
    juce::NormalisableRange<float> squareRange (const ParamDef& d)
    {
        const double lo = d.min, hi = d.max, step = d.step;
        juce::NormalisableRange<float> range (
            static_cast<float> (lo), static_cast<float> (hi),
            [lo, hi, step] (float, float, float x01) {
                const double x = static_cast<double> (x01);
                const double v = lo + (hi - lo) * x * x;
                return static_cast<float> (std::clamp (step * std::round (v / step), lo, hi));
            },
            [lo, hi] (float, float, float v) {
                const double x = std::sqrt ((std::clamp (static_cast<double> (v), lo, hi) - lo) / (hi - lo));
                return static_cast<float> (std::clamp (x, 0.0, 1.0));
            },
            [lo, hi, step] (float, float, float v) {
                return static_cast<float> (std::clamp (step * std::round (static_cast<double> (v) / step), lo, hi));
            });
        range.interval = static_cast<float> (step);
        return range;
    }

    juce::StringArray labelsOf (const ParamDef& d)
    {
        juce::StringArray a;
        for (const char* l : d.labels)
            a.add (l);
        return a;
    }

    std::unique_ptr<juce::RangedAudioParameter> make (const ParamDef& d)
    {
        switch (d.kind)
        {
            case ParamKind::Float:
            {
                const int decimals = decimalsOf (d.step);
                const auto range = d.log ? logRange (d)
                                 : d.square ? squareRange (d)
                                            : juce::NormalisableRange<float> (
                                                  static_cast<float> (d.min), static_cast<float> (d.max), static_cast<float> (d.step));
                return std::make_unique<juce::AudioParameterFloat> (
                    idOf (d), d.name, range, static_cast<float> (d.def),
                    juce::AudioParameterFloatAttributes()
                        .withLabel (d.unit)
                        .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals); })
                        .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue(); }));
            }
            case ParamKind::Choice:
                return std::make_unique<juce::AudioParameterChoice> (
                    idOf (d), d.name, labelsOf (d), static_cast<int> (d.def));
            case ParamKind::Switch:
            {
                const auto off = juce::String (d.labels[0]);
                const auto on = juce::String (d.labels[1]);
                return std::make_unique<juce::AudioParameterBool> (
                    idOf (d), d.name, d.def >= 0.5,
                    juce::AudioParameterBoolAttributes()
                        .withStringFromValueFunction ([off, on] (bool v, int) { return v ? on : off; })
                        .withValueFromStringFunction ([off, on] (const juce::String& s) {
                            const auto t = s.trim();
                            return t.equalsIgnoreCase (on) || t.getIntValue() != 0;
                        }));
            }
        }
        return nullptr;
    }
}

const std::array<ParamDef, kParamCount>& paramDefs() { return kDefs; }

std::optional<std::size_t> paramIndex (std::string_view id)
{
    // Built once (a thread-safe static local) from kDefs: id -> its position in paramDefs(). The ids of kDefs are literals, so the views stay valid.
    static const std::unordered_map<std::string_view, std::size_t> table = [] {
        std::unordered_map<std::string_view, std::size_t> t;
        t.reserve (kParamCount);
        for (std::size_t i = 0; i < kParamCount; ++i)
            t.emplace (kDefs[i].id, i);
        return t;
    }();
    const auto it = table.find (id);
    if (it == table.end())
        return std::nullopt;
    return it->second;
}

const ParamDef* findParam (std::string_view id)
{
    const auto i = paramIndex (id);
    return i ? &kDefs[*i] : nullptr;
}

int choiceIndex (double plain, int count)
{
    return std::clamp (static_cast<int> (std::lround (plain)), 0, count - 1);
}

double snapToStep (const ParamDef& def, double plain)
{
    double x = std::clamp (plain, def.min, def.max);
    x = def.step * std::round (x / def.step);
    x = std::clamp (x, def.min, def.max);
    return x == 0.0 ? 0.0 : x;  // no -0
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& d : kDefs)
        layout.add (make (d));
    return layout;
}

} // namespace bd::plugin
