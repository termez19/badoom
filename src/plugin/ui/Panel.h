// The shell every setting panel is built from (ref-page/synth-fine.html, "S:NNN" = its line): Panel is the box with its
// head line (name left, readout right), PanelHost shows one Panel in the settings slot of the console (mockup v10) and
// the preset list as a popup under its anchor. Message thread only.
//
// Panel look (S:49): black at .96, 1 px #262626 border, padding 16 / 18 / 14 (top / sides / bottom). Head (S:172-175):
// 20 px high, the name 13 px #e6e6e6 (letter-spacing .02em) on the left, the readout 11 px #555 on the right, baseline
// aligned. Under the head is the content area; the subclass fills it with child components (layoutContent) or draws in it
// (paintContent).
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

namespace bd::plugin::ui
{

// Marked text, like the page's <b>: the part between emphBegin and emphEnd is a value (#e6e6e6), the rest is a caption
// (the base colour). emph("1.3 kHz") wraps a string. Used by the head readout and by ValueStrip.
inline constexpr juce::juce_wchar emphBegin = 0x0001, emphEnd = 0x0002;
juce::String emph (const juce::String& value);
// Marked text without the markers (what a reader sees; tests).
juce::String stripEmph (const juce::String& marked);
// Draws `marked` with one baseline. align = left: x is the left edge; right: x is the right edge.
void drawMarked (juce::Graphics&, const juce::String& marked, juce::Font, juce::Colour base, juce::Colour value, float x,
                 float baselineY, juce::Justification align);

class Panel : public juce::Component
{
public:
    static constexpr int kBorder = 1, kPadTop = 16, kPadSide = 18, kPadBottom = 14, kHeadH = 20;

    // contentW x contentH = the area under the head (the page's picture sits there).
    Panel (juce::String name, int contentW, int contentH);
    ~Panel() override;

    // Outer size from a content size and back.
    static int outerW (int contentW) noexcept { return contentW + 2 * (kBorder + kPadSide); }
    static int outerH (int contentH) noexcept { return contentH + 2 * kBorder + kPadTop + kHeadH + kPadBottom; }
    static int contentWFor (int outerWidth) noexcept { return outerWidth - 2 * (kBorder + kPadSide); }

    // The name is the Component's name (getName / setName); setName redraws the head.
    void setName (const juce::String&) override;

    // The text on the right of the head (marked text, see emph). Asked on every paint of the head.
    virtual juce::String readout() const { return {}; }
    // Call when what readout() says has changed: repaints the head only.
    void refreshReadout();

    // The content area in local coordinates, and the head line.
    juce::Rectangle<int> contentBounds() const;
    juce::Rectangle<int> headBounds() const;
    // Changes the content size (the panel keeps its position; a host that shows it places it again).
    void setContentSize (int contentW, int contentH);

    // Places the content for the current size. A subclass calls it at the end of its constructor: the constructor of
    // Panel cannot reach the subclass' layoutContent (resized() calls it for every later size change).
    void relayout() { layoutContent (contentBounds()); }

    // In the slot of the console (mockup v10, part1.html:133 .drop): black, no border; the slot draws its own outline.
    // A popup (the preset list) keeps the box of S:49. PanelHost sets it.
    void setFramed (bool);
    bool framed() const noexcept { return framed_; }

    void paint (juce::Graphics&) override;
    void resized() override;

protected:
    // Drawn over the box, under the child components.
    virtual void paintContent (juce::Graphics&, juce::Rectangle<int> /*area*/) {}
    // The content area changed (the size of the panel changed): place the children.
    virtual void layoutContent (juce::Rectangle<int> /*area*/) {}

private:
    bool framed_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Panel)
};

// Shows the panels on top of the frame. The host is a transparent overlay the size of the frame (the owner sets its
// bounds); only the shown panels take the mouse. It does not own the panels: closeAll() before deleting one (a panel
// deleted while shown is let go quietly, without the callback).
//
// Two places (mockup v10, PLAN C9):
// - the slot (setSlot): one panel always, pressed to the top of the slot and centred in its width (part4.html:168-170).
//   open() puts a panel there and takes the previous one out; nothing closes it: not a press outside, not Esc, not a
//   second tap on its icon (toggle() of the panel in the slot does nothing). Without a slot (an empty rect) open()
//   places the panel under its icon like a popup (S:1399), the step 3 behaviour.
// - the popup (openPopup, the preset list, unchanged in step 4): under its anchor (S:1399), over the slot; a press
//   outside it and its anchor, Esc or a second tap close it (S:1428). The slot panel stays under it.
class PanelHost final : public juce::Component, private juce::ComponentListener
{
public:
    static constexpr int kEdge = 8;   // a popup stays this far from the frame sides (S:1399)
    static constexpr int kGap = 4;    // between the bottom of the anchor and a popup (S:1399)

    PanelHost();
    ~PanelHost() override;

    // The settings slot in the host's coordinates (frame::slot()). Empty = no slot (open() makes popups).
    void setSlot (juce::Rectangle<int> slot);
    juce::Rectangle<int> slot() const noexcept { return slot_; }

    // With a slot: shows `panel` in the slot (the panel there before is taken out; an open popup closes, as the press
    // on an icon outside it would). The same panel again only places it again. Without a slot, or for the panel that is
    // the open popup: openPopup.
    void open (Panel& panel, juce::Rectangle<int> iconBounds);
    // The popup under `anchor` (host coordinates); the open popup is closed first; the same one again is placed again.
    void openPopup (Panel& panel, juce::Rectangle<int> anchor);
    // Closes the popup. The panel in the slot never closes.
    void close();
    // Takes every panel out quietly (the owner's destructor; onOpenChange is still called if set).
    void closeAll();
    // The tap on an icon: the slot panel stays (only a popup over it closes), another panel takes the slot. Without a
    // slot: open if closed, close if it is the open one.
    void toggle (Panel& panel, juce::Rectangle<int> iconBounds);
    // The tap on the anchor of a popup: open if closed, close if open.
    void togglePopup (Panel& panel, juce::Rectangle<int> anchor);

    // Something shown (a popup or the slot panel).
    bool isOpen() const noexcept { return popup_ != nullptr || slotPanel_ != nullptr; }
    // The top one: the popup if open, else the slot panel.
    Panel* current() const noexcept { return popup_ != nullptr ? popup_ : slotPanel_; }
    Panel* slotPanel() const noexcept { return slotPanel_; }
    Panel* popup() const noexcept { return popup_; }

    // The top-left of a popup w wide under an anchor, centred and clamped to a frame of frameW (pure, for tests).
    static juce::Point<int> placement (int panelW, juce::Rectangle<int> iconBounds, int frameW);
    // The top-left of a panel w wide in the slot: centred in the width (rounded like the page), at the slot top.
    static juce::Point<int> slotPlacement (int panelW, juce::Rectangle<int> slot);

    // The mouse went down at `posInHost` (host coordinates). Closes the popup unless the press is inside it or on its
    // anchor (the anchor's own tap decides; S:1428). `onPanel` = the press started in a child of the popup. True =
    // closed. The slot panel is never closed by a press.
    bool handlePress (juce::Point<int> posInHost, bool onPanel = false);

    // Called after a panel was shown (true) or taken out (false). The icon underline follows it (S:51).
    std::function<void (Panel&, bool isOpen)> onOpenChange;

    // The outline of the slot, 1 px #161616 over the slot panel (#insp z-index 21 over .drop 20, part1.html:115).
    void paintOverChildren (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;   // Esc closes the popup
    void mouseDown (const juce::MouseEvent&) override;  // a global listener while a popup is open

private:
    void componentBeingDeleted (juce::Component&) override;
    void listen (bool on);
    void show (Panel&, juce::Point<int> topLeft, bool framed);
    void hide (Panel&);

    Panel* slotPanel_ = nullptr;
    Panel* popup_ = nullptr;
    juce::Rectangle<int> slot_, anchor_;
    bool listening_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelHost)
};

} // namespace bd::plugin::ui
