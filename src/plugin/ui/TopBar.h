// The icons of the console (mockup v10 'toph', part4.html:147-153): the eight setting icons (PLAY, WAVE, GLIDE, DIRT,
// FILTER, WIDE, CLIP, LAYER) as a 4x2 grid (TopBar, bounds = frame::iconGrid()), and the flat buttons snap, undo, redo,
// play, help as a row in the logo line (TopBar::buttons(), bounds = frame::buttonRow(); the owner adds it to the frame).
// The glyphs come from the editor (Glyphs.h); until they are set a neutral line is drawn. Message thread only.
#pragma once

#include <array>
#include <functional>
#include <memory>
#include <optional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/IconControl.h"

namespace bd::plugin::ui
{

enum class Flat { snap, undo, redo, play, help };

// A flat button of the logo line (S:169, 282-286; 52x38 in the band, part1.html:125-127): a click, no drag. undo and redo are `dis` at the ends of the
// history and do nothing. play sends down on press and up on release (hold = sound, like the space key).
class FlatButton final : public juce::Component
{
public:
    using GlyphFn = std::function<void (juce::Graphics&, Flat, juce::Rectangle<float>, const IconLook&)>;

    explicit FlatButton (Flat);

    Flat kind() const noexcept { return kind_; }
    void setEnabled (bool);
    void setOn (bool);        // snap: on = the pitch hue
    void setOpen (bool);      // help: its panel is open
    void setGlyph (GlyphFn);
    IconLook look() const;
    bool isEnabledButton() const noexcept { return enabled_; }

    std::function<void()> onClick;
    std::function<void (bool down)> onPress;   // play only

    std::function<void (const juce::Rectangle<int>&)> repaintHookForTest;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void invalidate();

    Flat kind_;
    GlyphFn glyph_;
    bool enabled_ = true, on_ = false, open_ = false, hover_ = false, pressed_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlatButton)
};

class TopBar final : public juce::Component
{
public:
    explicit TopBar (UiContext&);
    ~TopBar() override;

    // Callbacks of PLAN 3.7. onPanel gets the icon bounds in the coordinates of this bar's parent (the Frame).
    std::function<void (Setting, juce::Rectangle<int>)> onPanel;
    std::function<void()> onSnap, onUndo, onRedo, onHelp;
    std::function<void (bool down)> onPlay;

    void setGlyphs (IconControl::GlyphFn settings, FlatButton::GlyphFn flats);
    void setOpen (std::optional<Setting>);   // which setting panel is open (none: no underline)
    void setHelpOpen (bool);
    void setUndoState (bool canUndo, bool canRedo);
    void setSnap (bool on);

    IconControl& icon (Setting s) { return *icons_[static_cast<std::size_t> (s)]; }
    FlatButton& flat (Flat f) { return *flats_[static_cast<std::size_t> (f)]; }
    // The row of the five flat buttons (their parent). Owned by the bar; the owner adds it to the frame and sets its
    // bounds (frame::buttonRow()).
    juce::Component& buttons() noexcept;

    void resized() override;

    // The icon cell is frame::iconCellW x iconCellH (93x96); the icon is 88 high, 4 px under the top of its cell, so its
    // underline (bottom - 4) is at 88 and the level hairline (bottom - 12) at 80 of the cell (part1.html:102-103).
    static constexpr int iconH = 88;
    static constexpr int iconTop = (96 - iconH) / 2;

private:
    class ButtonRow;

    UiContext& ctx_;
    std::array<std::unique_ptr<IconControl>, 8> icons_;
    std::unique_ptr<ButtonRow> buttons_;
    std::array<std::unique_ptr<FlatButton>, 5> flats_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TopBar)
};

} // namespace bd::plugin::ui
