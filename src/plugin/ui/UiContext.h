// What every UI component gets from the editor (PLAN 3.5): the processor, the animation clock and the hooks of the
// history. ParamBinding ties one host parameter to a component with proper gestures. Message thread only.
#pragma once

#include <functional>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

namespace bd::plugin
{
class Processor;
}

namespace bd::plugin::ui
{

class Animator;

// One host parameter (by id) for one component. A drag is begin(), set(plain) many times, end(): the host sees one
// gesture. A click is reset() (back to the default as a complete gesture). `changed` runs on the message thread
// whenever the value changes, by the host (automation, preset) or by this binding.
// The processor outlives the binding. An unknown id gives an inert binding (value 0, nothing is sent).
class ParamBinding
{
public:
    ParamBinding (Processor&, const char* id, std::function<void()> changed);
    ~ParamBinding();

    bool valid() const noexcept { return param_ != nullptr; }

    double plain() const;    // the value in its own units (ms, dB, an index ...)
    double def() const;      // the default in the same units
    float norm() const;      // 0..1 as the host sees it

    void begin();
    void set (double plain);   // inside a gesture; the value is clamped and snapped by the parameter range
    void end();
    void reset();              // the default as one complete gesture

    juce::String text() const;   // the value as the parameter writes it (with its unit)

private:
    juce::RangedAudioParameter* param_ = nullptr;
    std::function<void()> changed_;
    std::unique_ptr<juce::ParameterAttachment> attachment_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParamBinding)
};

// The editor fills beginEdit and endEdit with the history hooks (B4-A); they stay empty until then, so a component
// calls them through callEdit helpers or checks for emptiness.
struct UiContext
{
    Processor& proc;
    Animator& anim;
    std::function<void()> beginEdit, endEdit;

    void begin() const { if (beginEdit) beginEdit(); }
    void end() const { if (endEdit) endEdit(); }
};

} // namespace bd::plugin::ui
