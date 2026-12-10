// One value of a panel as a line of text: the label on the left, the value on the right (a readout in marked text, see
// emph in Panel.h). You drag it like an icon: right or up = more, down or left = less, Shift x0.2, double-click = the
// default, arrows step it, Esc during a drag puts the start value back (ref-page/synth-fine.html S:1371-1427, the same
// gestures as the icons). Message thread only.
//
// The strip works in "u", the value as the owner maps it (0..1 or the plain unit; a log scale is the owner's mapping). It
// reads with getU and writes with setU; the host gesture is the owner's begin / end (UiContext beginEdit / endEdit are
// called here around every drag, double-click and arrow press).
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class ValueStrip : public juce::Component
{
public:
    struct Model
    {
        std::function<double()> getU;
        std::function<void (double)> setU;
        double uLo = 0.0, uHi = 1.0;
        float px = 160.0f;                        // pixels of travel over the whole range (before Shift)
        double step = 0.0;                        // grid in u units from uLo; 0 = continuous
        std::function<void()> reset;              // double-click
        std::function<juce::String()> readout;    // the value as text (marked); empty function = the number of getU
        std::function<void()> begin;              // before the first setU of a drag / arrow press; optional
        std::function<void (bool cancel)> end;    // after the last one; cancel = Esc (setU already put the start value back)
    };

    static constexpr int kHeight = 22;
    static constexpr float kShiftK = 0.2f;
    static constexpr float kArrowPx = 8.0f;       // an arrow press moves like this many pixels of drag (S:1652-1654)

    ValueStrip (UiContext&, juce::String label, Model);
    ~ValueStrip() override;

    void setLabel (juce::String);
    const Model& model() const noexcept { return m_; }
    // The value changed outside (host, preset): redraw it.
    void refresh();
    juce::String valueText() const;

    // v clamped to the range and put on the grid (pure; tests).
    static double snapped (double v, double lo, double hi, double step) noexcept;

    // The gestures; the mouse overrides call these. Tests call them directly.
    void press (juce::Point<float> p);
    void move (juce::Point<float> p, bool shift);
    void release();
    bool cancelGesture();     // false: no drag in progress
    void doubleClick();
    bool arrow (int lr, int ud, bool shift);   // false: not an arrow
    bool dragging() const noexcept { return held_; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    UiContext& ctx_;
    juce::String label_;
    Model m_;
    bool held_ = false, moved_ = false, hover_ = false;
    double startU_ = 0.0, raw_ = 0.0;
    juce::Point<float> last_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ValueStrip)
};

} // namespace bd::plugin::ui
