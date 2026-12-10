// The picture you grab (ref-page/synth-fine.html, mkPic S:1663-1700, "S:NNN" = its line): a canvas that owns the handles
// of a setting panel (nodes, lines, sticks) and the gestures on them. The panel draws the picture itself (paintPicture,
// under the handles) and hands the handles over (handles provider); PicCanvas draws them with the page look, picks the
// handle under the mouse, runs the drag and reports it. Message thread only.
//
// Gestures (S:1688-1697, 1531-1538):
//  - press on a handle: that handle is held (abs = true); press anywhere else: the main handle is held and moves
//    relative to the mouse (abs = false), it does not jump to the mouse;
//  - every mouse move gives the handle the step since the last one, times 0.2 while Shift is down (the page's k);
//  - double-click on a handle (else the main one) = its dbl (the default);
//  - arrows: left/right (lr = -1/+1) and up/down (ud = -1/+1) go to the handle last hovered or pressed (else the main
//    one) through its key callback; one complete edit per key;
//  - Esc during a drag: end(cancel = true), the owner puts the values of the drag start back.
// UiContext beginEdit / endEdit go around every drag (from its first move to its end), every double-click and every arrow.
#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Glow.h"
#include "plugin/ui/HandleArt.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

// What a drag tells the handle, once per mouse move.
struct DragInfo
{
    float dx = 0.0f, dy = 0.0f;            // step since the last call, already times k (0.2 with Shift)
    float totalDx = 0.0f, totalDy = 0.0f;  // sum of the steps since the press (with k)
    juce::Point<float> pointer;            // the mouse in canvas coordinates (no k)
    bool first = false;                    // the first move of this drag (open the host gesture here)
    bool abs = false;                      // the press was on this handle (false: any other place, main handle)
    bool shift = false;
};

struct PicHandle
{
    enum class Kind { node, hline, vline, stick };

    int id = 0;                    // >= 0, unique in one canvas
    Kind kind = Kind::node;
    // node: the ring centre. stick: the ring at its tip. hline: y is the line. vline: x is the line.
    float x = 0.0f, y = 0.0f;
    float a0 = 0.0f, a1 = 0.0f;    // hline: x from a0 to a1; vline: y from a0 to a1. The tick is at a1.
    float ax = 0.0f, ay = 0.0f;    // stick: where it grows from
    bool main = false;             // takes presses on empty places (relative drag)
    bool hidden = false;           // neither drawn nor picked
    bool off = false;              // grey (the thing it sets is off)
    juce::Colour colour = juce::Colours::white;
    float radius = 3.5f;           // ring radius at rest
    // The way it moves (the chevrons and the cursor). Unset: a node and a stick go both ways, an hline up / down, a vline sideways.
    std::optional<HandleArt::Axis> axis;
    // The cursor over it. DraggingHandCursor (the default) = the panel set none: the cursor follows the axis.
    juce::MouseCursor::StandardCursorType cursor = juce::MouseCursor::DraggingHandCursor;

    std::function<void()> start;                    // the press (capture the value to restore); optional
    std::function<void (const DragInfo&)> drag;
    std::function<void (bool cancel)> end;          // after the last move; cancel = Esc (put the start values back)
    std::function<void()> dbl;                      // double-click: the handle's default
    std::function<void (int lr, int ud, bool shift)> key;   // arrows
    std::function<juce::String()> hint;             // the plate near the handle while it is held (10 px)
};

class PicCanvas : public juce::Component
{
public:
    static constexpr int kNone = -1;
    static constexpr float kNodeNear = 9.0f, kLineNear = 6.0f, kNodeFar = 14.0f;   // hit zones (S:1684)
    static constexpr float kShiftK = 0.2f;

    PicCanvas (UiContext&, int w, int h);
    ~PicCanvas() override;

    // The handles now, asked on every paint and pick (positions follow the live values).
    std::function<std::vector<PicHandle>()> handles;
    // The picture under the handles.
    std::function<void (juce::Graphics&, PicCanvas&)> paintPicture;

    // For the picture's own drawing (S:1666): the live curve loses its halo while a hand drags.
    int heldId() const noexcept { return held_; }
    int hoverId() const noexcept { return hover_; }
    bool dragging() const noexcept { return held_ != kNone; }
    bool live() const noexcept { return held_ != kNone && moved_; }
    bool hot (int id) const noexcept { return held_ == id || (hover_ == id && held_ == kNone); }

    // Which handle takes a press at p (canvas coordinates): kNone if no handle is visible. Node within 9 px, else line
    // within 6 px, else node within 14 px (S:1684-1688). The main handle is NOT the answer for an empty place.
    int pickId (juce::Point<float> p) const;

    // The gestures; the mouse overrides call these. Tests call them directly.
    void press (juce::Point<float> p);
    void move (juce::Point<float> p, bool shift);
    void release();
    bool cancelGesture();                       // Esc: false if there was no drag in progress
    void doubleClick (juce::Point<float> p);
    bool arrow (int lr, int ud, bool shift);    // false: nobody has a key callback
    void setHover (juce::Point<float> p);
    void clearHover();

    // The plate of a hint (S:1684-1685): where it goes for a handle at (x, y) in a canvas w x h, and its size.
    static juce::Rectangle<float> hintPlate (juce::Point<float> at, float textW, int canvasW);

    // The axis a handle moves along: its own, else by kind.
    static HandleArt::Axis axisOf (const PicHandle&) noexcept;

    // Memory held by this canvas' image caches (also counted in cacheBytes()).
    std::size_t cacheBytesHeld() const noexcept { return art_.bytes(); }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void drawNode (juce::Graphics&, const PicHandle&, bool held, bool hov);
    void drawLine (juce::Graphics&, const PicHandle&, bool hot);
    void drawStick (juce::Graphics&, const PicHandle&, bool held, bool hov);
    void repaintHandle (int id, const std::vector<PicHandle>&);
    int indexOfActive (const std::vector<PicHandle>&) const;

    UiContext& ctx_;
    int held_ = kNone, hover_ = kNone, active_ = kNone;
    PicHandle gesture_;               // the held handle's callbacks, copied at the press
    bool abs_ = false, moved_ = false;
    juce::Point<float> last_, down_, pointer_;
    float totalDx_ = 0.0f, totalDy_ = 0.0f;
    GlowCache art_ { 160 };            // the baked neon of the handles, freed with the canvas
    HandleArt::Axis act_ = HandleArt::Axis::none;   // the way the held handle goes now (xy handles: from the mouse steps)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PicCanvas)
};

} // namespace bd::plugin::ui
