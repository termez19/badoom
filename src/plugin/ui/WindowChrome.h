// The top of the Standalone window (PLAN v3.1 C13, VISUAL.md section 7, variant B; owner 2026-12-08 answer B1): the app
// has no system title bar, so the logo line carries the window controls itself.
//
//  - three macOS dots on the left, 10 px each: red = quit the app, yellow = minimise, green = the default window size;
//  - a small gear right after them: the JUCE audio device and MIDI settings (the "Options" button of the system bar
//    that is gone); Standalone only, the plugin in a DAW has no WindowChrome at all;
//  - every other place of the logo line is the window handle: press and move, the whole window follows
//    (juce::ComponentDragger on the top level window).
//
// One component over the whole logo line (bounds() = 0,0 1280x38 in the frame). The Editor (W10-A) adds it only for
// wrapperType_Standalone, BEHIND the logo, the preset name and the buttons of the line (toBack): those siblings take
// their own clicks, the chrome gets only the empty places. The logo starts at logoX instead of its plugin place.
//
// The Standalone app (src/plugin/standalone/StandaloneApp.cpp) finds the chrome in the editor (findIn) and gives it the
// window actions (setOnWindow). Before that (and in tests) the buttons call nothing and the drag moves nothing.
// Message thread only. No timers: it repaints only on hover changes.
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

class WindowChrome : public juce::Component,
                     public juce::TooltipClient
{
public:
    enum class Part { none, close, minimise, defaultSize, settings, drag };

    struct Callbacks
    {
        std::function<void()> close;         // red: quit the app (saves the state)
        std::function<void()> minimise;      // yellow
        std::function<void()> defaultSize;   // green: the editor back to its default size
        std::function<void()> settings;      // gear: the audio device and MIDI dialog
    };

    // Geometry in the frame (logical 1280 x 896) coordinates; the chrome itself sits at 0,0 so they are its own too.
    static constexpr int kDot = 10;                         // the dot diameter (VISUAL.md section 7, variant B)
    static constexpr int kDotX0 = frame::padX;              // the left edge of the red dot
    static constexpr int kDotStep = 18;                     // dot to dot: 10 px dot + 8 px gap (part1.html:75 gap 8)
    static constexpr int kDotHit = 18;                      // the square that takes the click of a dot
    static constexpr int kCentreY = frame::logoH / 2;       // 19: the middle of the logo line
    static constexpr int kGearCx = kDotX0 + 2 * kDotStep + kDot + 16;   // 82: after the green dot
    static constexpr int kGear = 12;                        // the gear glyph
    static constexpr int kGearHit = 20;
    static constexpr int logoX = 100;                       // where the logo starts in the Standalone (plugin: padX)

    WindowChrome();

    static juce::Rectangle<int> bounds() { return { 0, 0, frame::w, frame::logoH }; }

    // The window actions. Callbacks left empty do nothing.
    void setOnWindow (Callbacks callbacks);
    bool hasWindow() const noexcept { return wired_; }

    // What a point of the chrome (its own coordinates) is. Outside the line: none; the empty places: drag.
    Part partAt (juce::Point<int> p) const;
    // The click square of a button part (none / drag: empty).
    static juce::Rectangle<int> partBounds (Part part);

    // The chrome of an editor (a depth first search of its children), or nullptr (the plugin in a DAW).
    static WindowChrome* findIn (juce::Component& root);

    Part hovered() const noexcept { return hover_; }

    // juce::Component
    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

    // juce::TooltipClient
    juce::String getTooltip() override;

private:
    void setHover (Part part);
    void fire (Part part);
    juce::Component* window() const;

    Callbacks callbacks_;
    bool wired_ = false;
    Part hover_ = Part::none;
    Part pressed_ = Part::none;
    bool dragging_ = false;
    juce::ComponentDragger dragger_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowChrome)
};

} // namespace bd::plugin::ui
