#include "plugin/ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <map>

#include <juce_events/juce_events.h>

#include "BadoomUiData.h"

namespace bd::plugin::ui
{

namespace
{
    // The typeface and its weight clones. Deleted when JUCE shuts down (the plugin may be loaded and unloaded many
    // times in one host process; the test runner starts and stops JUCE per test).
    class MonoFonts final : private juce::DeletedAtShutdown
    {
    public:
        MonoFonts()
            : base_ (juce::Typeface::createSystemTypefaceFor (BadoomUiData::JetBrainsMono_ttf,
                                                               static_cast<size_t> (BadoomUiData::JetBrainsMono_ttfSize)))
        {
        }

        ~MonoFonts() override { clearSingletonInstance(); }

        juce::Typeface::Ptr get (int weight)
        {
            if (base_ == nullptr)
                return nullptr;

            weight = std::clamp (weight, 100, 800);
            if (auto it = byWeight_.find (weight); it != byWeight_.end())
                return it->second;

            juce::Typeface::Ptr tf = base_;
            const juce::FontFeatureTag wght { "wght" };
            const auto& axes = base_->getSupportedVariables();
            if (std::find (axes.begin(), axes.end(), wght) != axes.end())
            {
                const juce::FontVariableSetting setting { wght, static_cast<float> (weight) };
                if (auto clone = base_->cloneWithVariableSettings ({ &setting, 1 }); clone != nullptr)
                    tf = clone;
            }
            byWeight_.emplace (weight, tf);
            return tf;
        }

        JUCE_DECLARE_SINGLETON_INLINE (MonoFonts, false)

    private:
        juce::Typeface::Ptr base_;
        std::map<int, juce::Typeface::Ptr> byWeight_;
    };

    constexpr std::uint32_t kHue[] = {
        0xff00ffa2,   // play
        0xffff0000,   // wave
        0xff4aa3ff,   // glide
        0xffff9000,   // dirt
        0xff9a4dff,   // filter
        0xffff2bb5,   // wide
        0xffffe600,   // clip
        0xff7a6cff,   // layer (plugin only, until the owner picks another)
        0xff7dff00,   // amp
        0xff00e1ff,   // pitch
    };
}

juce::Colour colourOf (Hue h) noexcept
{
    return juce::Colour (kHue[static_cast<int> (h)]);
}

Hue hueOf (Setting s) noexcept
{
    return static_cast<Hue> (static_cast<int> (s));   // the first 8 hues follow Setting order
}

juce::Colour colourOf (Setting s) noexcept
{
    return colourOf (hueOf (s));
}

juce::Colour mixWhite (juce::Colour c, float k) noexcept
{
    const auto m = [k] (juce::uint8 v)
    {
        const double x = std::round (v + (255.0 - v) * static_cast<double> (k));
        return static_cast<juce::uint8> (std::clamp (x, 0.0, 255.0));
    };
    return juce::Colour (m (c.getRed()), m (c.getGreen()), m (c.getBlue()), c.getAlpha());
}

juce::Typeface::Ptr monoTypeface (int weight)
{
    return MonoFonts::getInstance()->get (weight);
}

juce::Font mono (float px, int weight)
{
    auto options = juce::FontOptions {}.withPointHeight (px);
    if (auto tf = monoTypeface (weight))
        options = options.withTypeface (tf);
    return juce::Font (options);
}

} // namespace bd::plugin::ui
