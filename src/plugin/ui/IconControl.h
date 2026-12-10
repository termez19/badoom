// One icon of the top row (PLAN 3.7; page makeIcon, ref-page/synth-fine.html S:1371-1427, "S:NNN" = its line):
// tap = open the panel, drag up/right = the main value right on the icon, Shift = fine, double-click = reset,
// Esc = cancel, arrow keys = one step. PLAY is different (owner backlog "notes/trigger by a click"): one click
// toggles note/trigger, no panel, no drag, no reset. Message thread only.
#pragma once

#include <functional>
#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

// What one icon drags. u is the value on the icon's own axis (S:1257, 1285-1286, 1503); the host parameters behind it
// are touched through ParamBinding inside begin() .. end() (one gesture per drag), nothing else writes them.
struct Axis
{
    struct Level   // the hairline above the underline (.lv, S:217, 1875-1877), as fractions of the icon width
    {
        float x = 0.1f, w = 0.0f;
        float amount = 0.0f;   // 0..1, goes to IconLook::amount
    };

    std::function<double()> getU;
    std::function<void (double u)> setU;   // u is already clamped to uLo..uHi and snapped to zero
    double uLo = 0.0, uHi = 1.0;
    double px = 180.0;                      // logical px of drag for the whole range
    double step = 0.05;                     // arrow key step (Shift: a fifth of it)
    double fine = 0.2;                      // Shift factor
    bool hasZero = false;                   // a bipolar axis: within snap * (uHi - uLo) of zero the value is zero
    double zero = 0.0, snap = 0.03;

    std::function<void()> begin;            // before the first setU of a gesture (may be empty)
    std::function<void()> end;              // the gesture is done: the host sees one gesture
    std::function<void()> cancel;           // Esc: the start values come back, then the gesture ends
    std::function<void()> reset;            // double-click: the default as complete gestures
    std::function<juce::String (double u)> readout;   // the plate under the icon while dragging
    std::function<bool()> isOn;             // empty = off
    std::function<bool()> dimmed;           // empty = never
    std::function<Level()> level;           // empty = no hairline

    bool clickToggles = false;              // PLAY: a click toggles, no panel and no drag
    std::function<void()> toggle;           // the toggle as one complete gesture

    std::shared_ptr<void> owner;            // keeps what the functions above use (the bindings)

    bool canDrag() const { return getU && setU && ! clickToggles; }
};

// The axis of a setting with its host parameters (bindings built here; `changed` runs on every change of any of them,
// by the host or by this axis). Glide off is u < 0, LAYER drags hitLevel when hitSource is not off, else noiseLevel.
Axis makeAxis (Setting, UiContext&, std::function<void()> changed);

// The colour of an icon in a state (S:43-53, 94-100): off grey, hover 55 % of the hue over #2a2a2a, on/open the hue,
// dim/dis #2a2a2a.
juce::Colour inkFor (juce::Colour hue, IconLook::State);

class IconControl final : public juce::Component
{
public:
    // Draws the glyph into r (26:14 box, centred in the icon); the look carries the state and the amount.
    using GlyphFn = std::function<void (juce::Graphics&, juce::Rectangle<float> r, const IconLook&)>;

    IconControl (UiContext&, Setting, Axis, GlyphFn = {});
    ~IconControl() override;

    Setting setting() const noexcept { return setting_; }
    void setGlyph (GlyphFn);
    void setOpen (bool);            // the panel under this icon is open: underline, hue
    bool isOpen() const noexcept { return open_; }
    void refresh();                 // a value changed: repaint the icon bounds
    IconLook look() const;
    bool isDragging() const noexcept { return dragging_; }
    // Esc from outside (the editor routes it when this icon has no focus): true if a drag was cancelled.
    bool cancelDrag();

    // Tap (not a drag, not PLAY): the owner opens or closes the panel (it is a toggle, like the page's d.toggle()).
    std::function<void (Setting)> onTap;

    // Tests: every repaint of this icon goes through here.
    std::function<void (const juce::Rectangle<int>&)> repaintHookForTest;

    static constexpr int tapPx = 4;   // S:1415

    // The drag of the main value goes by height only (cursor up-down): everything but layer and play (PLAN 4.14).
    static bool verticalOnly (Setting) noexcept;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    class Plate;

    void invalidate();
    void showPlate (const juce::String&);
    void hidePlate();
    void applyDrag (double delta, bool shift);
    void step (int dir, bool shift);
    void updateCursor();
    double snapU (double u) const;

    UiContext& ctx_;
    Setting setting_;
    Axis axis_;
    GlyphFn glyph_;
    bool open_ = false, hover_ = false;
    bool pressed_ = false, moved_ = false, dragging_ = false, cancelled_ = false;
    juce::Point<float> downPos_, lastPos_;
    double dragU_ = 0.0;
    std::unique_ptr<Plate> plate_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IconControl)
};

} // namespace bd::plugin::ui
