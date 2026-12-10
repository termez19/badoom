// The row of glyph choices under a picture (ref-page/synth-fine.html, .grow S:179-189, "S:NNN" = its line), with the
// line of words under it. Buttons are 30 px high: a glyph of 28x15 (stroke 1.3) and the name (11 px, letter-spacing
// .06em); on = the panel colour with a glow, name #e6e6e6. Hovering a button shows its blurb in the line under the row
// (10 px #555), leaving shows the default one. Message thread only.
//
// The row does not decide what is on: the panel sets it from its parameters (setOn / setSelected) after onSelect.
#pragma once

#include <functional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Glow.h"

namespace bd::plugin::ui
{

class ModeRow : public juce::Component
{
public:
    struct Option
    {
        juce::String name;
        juce::Path glyph;          // in the 28 x 15 box of the page (juce::Drawable::parseSVGPath of the page's d)
        juce::String blurb;        // shown under the row while the button is hovered
        bool dim = false;          // greyed out (S:189), still clickable
        bool sepBefore = false;    // a 1 px separator and a new group before this button (S:181)
    };

    static constexpr int kButtonH = 30, kGap = 16, kGlyphW = 28, kGlyphH = 15, kNameGap = 7;
    static constexpr int kBlurbTop = 8, kBlurbH = 14, kHeight = kButtonH + kBlurbTop + kBlurbH;

    explicit ModeRow (juce::Colour colour);
    ~ModeRow() override;

    void setOptions (std::vector<Option>, juce::String defaultBlurb);
    int count() const noexcept { return static_cast<int> (options_.size()); }

    void setOn (int index, bool on);
    bool isOn (int index) const;
    // Radio use: only `index` is on (-1 = none).
    void setSelected (int index);
    int selected() const;              // the first one that is on, -1 if none
    void setDim (int index, bool dim);
    void setColour (juce::Colour);

    // The user chose button i (a click; the owner sets the parameter and calls setOn / setSelected).
    std::function<void (int)> onSelect;

    // As a click on button i (tests).
    void click (int index);
    // The button under a point (local coordinates), -1 if none.
    int indexAt (juce::Point<int> p) const;
    juce::Rectangle<int> buttonBounds (int index) const;
    // What the line under the row says now.
    juce::String blurbShown() const;
    void setHover (int index);         // the mouse is over button `index` (-1 = none)
    // A panel that shows the line itself (the wave panel puts it under its picture, mockup v10): the row then draws no line
    // and calls onBlurbChanged whenever blurbShown() may have changed (a hover in or out).
    void setBlurbDrawn (bool drawn) { blurbDrawn_ = drawn; }
    std::function<void()> onBlurbChanged;

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void layout();

    struct Slot
    {
        juce::Rectangle<int> bounds;
        float nameW = 0.0f;
    };

    juce::Colour colour_;
    std::vector<Option> options_;
    std::vector<bool> on_;
    std::vector<Slot> slots_;
    std::vector<int> seps_;            // x of each separator
    juce::String defaultBlurb_;
    int hover_ = -1, pressed_ = -1;
    bool blurbDrawn_ = true;
    unsigned layoutGen_ = 0;
    GlowCache glow_ { 16 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModeRow)
};

} // namespace bd::plugin::ui
