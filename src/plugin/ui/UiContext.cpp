#include "plugin/ui/UiContext.h"

#include "plugin/PluginProcessor.h"

namespace bd::plugin::ui
{

ParamBinding::ParamBinding (Processor& proc, const char* id, std::function<void()> changed)
    : param_ (proc.apvts.getParameter (id)), changed_ (std::move (changed))
{
    jassert (param_ != nullptr);
    if (param_ != nullptr)
        attachment_ = std::make_unique<juce::ParameterAttachment> (*param_, [this] (float)
        {
            if (changed_)
                changed_();
        });
}

ParamBinding::~ParamBinding() = default;

double ParamBinding::plain() const
{
    return param_ != nullptr ? static_cast<double> (param_->convertFrom0to1 (param_->getValue())) : 0.0;
}

double ParamBinding::def() const
{
    return param_ != nullptr ? static_cast<double> (param_->convertFrom0to1 (param_->getDefaultValue())) : 0.0;
}

float ParamBinding::norm() const
{
    return param_ != nullptr ? param_->getValue() : 0.0f;
}

void ParamBinding::begin()
{
    if (attachment_ != nullptr)
        attachment_->beginGesture();
}

void ParamBinding::set (double plainValue)
{
    if (attachment_ != nullptr)
        attachment_->setValueAsPartOfGesture (static_cast<float> (plainValue));
}

void ParamBinding::end()
{
    if (attachment_ != nullptr)
        attachment_->endGesture();
}

void ParamBinding::reset()
{
    if (attachment_ != nullptr)
        attachment_->setValueAsCompleteGesture (static_cast<float> (def()));
}

juce::String ParamBinding::text() const
{
    return param_ != nullptr ? param_->getCurrentValueAsText() : juce::String();
}

} // namespace bd::plugin::ui
