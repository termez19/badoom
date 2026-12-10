// The help panel of the HELP button (ref-page/synth-fine.html S:294, "S:NNN" = its line): two columns, the gesture on the
// left (170 px) and what it does on the right, 11 px text, 21 px rows. It is a Panel (name 'help', 440 px wide, S:102),
// opened by PanelHost under its icon. The page's computer-keyboard notes and octave keys are not here (a plugin is played
// from the host); the plugin's own gestures (S mark, R handle, .wav drop, PLAY click) are added. Message thread only.
#pragma once

#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Panel.h"

namespace bd::plugin::ui
{

class HelpPanel : public Panel
{
public:
    static constexpr int kOuterW = 440;     // S:102, the box including its border and padding
    static constexpr int kKeyColW = 170;    // S:133 grid-template-columns: 170px 1fr
    static constexpr int kRowH = 21;        // S:133 line-height
    static constexpr float kFontPx = 11.0f; // S:133

    struct Line
    {
        juce::String key, text;
    };

    // The help lines in the order shown (one entry per row of the page, before any wrapping).
    static const std::vector<Line>& lines();

    HelpPanel();

    // How many 21 px text rows the panel draws (a long text wraps inside its column, like the page's grid).
    int rowCount() const noexcept { return rows_; }

protected:
    void paintContent (juce::Graphics&, juce::Rectangle<int> area) override;

private:
    struct Row
    {
        juce::StringArray key, text;
    };

    std::vector<Row> layout_;
    int rows_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HelpPanel)
};

} // namespace bd::plugin::ui
