// Host parameters of the plugin (PLAN 4.4 and 12/U1, ParameterID version 1; the master and glide-sync rows of step 2 are version 2,
// the amp release and layer rows of step 3 version 3, the MIX / envelope / bend rows of step 4 version 4). One table drives the layout, the
// state codec and the tests. No JucePlugin_* macros: the file is compiled into the plugin and the test runner.
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include <juce_audio_processors/juce_audio_processors.h>

namespace bd::plugin
{

enum class ParamKind { Float, Choice, Switch };

struct ParamDef
{
    const char* id;
    const char* name;
    ParamKind kind;
    double min;      // plain units; a choice or a switch counts indices 0..n-1
    double max;
    double def;
    double step;     // the NormalisableRange interval; 1 for choices and switches
    const char* unit;                       // "ms", "dB", "%" or ""
    std::span<const char* const> labels;    // choices and switches: the value names
    bool rerender;                          // a change makes the takes render again
    bool log = false;                       // Float only: an exact log mapping between min and max (min > 0)
    bool square = false;                    // Float only: v = min + (max - min) * x^2 (fine control near min), snapped to the step
};

inline constexpr std::size_t kParamCount = 73;

// Declaration order (the host list): PLAN 4.4 rows, playStyle, then the 14 rows of step 2 (PLAN 3.4), then the amp release rows, the 18 layer rows and hitFollow of step 3,
// then the 21 rows of step 4 (PLAN v3.1 C5): 5 MIX lanes (level, on), the amp envelope (attack, sustain, release), waveBend,
// noiseLen, the sample lane (offset, low cut, high cut) and the tick high cut. From step 4 on subOn, subDb, noiseLevel,
// hitSource, hitLevel, ampRelMode, ampRelMs and length are legacy: registered (old projects and automation keep their ids),
// read only by the old specFromValues, not by specFromValues4.
const std::array<ParamDef, kParamCount>& paramDefs();
// The position of the id in paramDefs() (the order of the host list, rawByIndex_ and the value arrays); nullopt for an unknown id.
// A hash table built on the first call, so it is cheap on the audio thread and in the spec readers.
std::optional<std::size_t> paramIndex (std::string_view id);
// nullptr for an unknown id.
const ParamDef* findParam (std::string_view id);

// The stored index of a choice: the plain value rounded, clamped to 0..count-1.
int choiceIndex (double plain, int count);

// x = step * round (plain / step), after clamping to min..max. Never -0. Choices and switches give whole indices.
double snapToStep (const ParamDef& def, double plain);

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

// Cached raw (plain value) atomics of the APVTS, filled by Processor: only the parameters the audio thread reads on its own
// (the output gain and ceiling, the glide, the play style, the amp release time). Every other parameter is read through
// Processor::rawByIndex_ (paramDefs() order) when the spec is built.
struct ParamPtrs
{
    std::atomic<float>* outDb = nullptr;
    std::atomic<float>* outCeiling = nullptr;
    std::atomic<float>* glideMode = nullptr;
    std::atomic<float>* glideMs = nullptr;
    std::atomic<float>* glideSync = nullptr;
    std::atomic<float>* glideNote = nullptr;
    std::atomic<float>* playStyle = nullptr;
    std::atomic<float>* envReleaseMs = nullptr;
};

} // namespace bd::plugin
