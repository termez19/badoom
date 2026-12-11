// StageEditor (PLAN v3.1 C2, C9, C10; mockup part3.html:164-354): the transparent top layer of the stage. It owns a CurveEdit
// (the pure model of every editing rule) and feeds it the mouse and the keys in stage coordinates, then applies what comes
// back: the attack, the hold and the release time through the env* host parameters (ParamBinding; their IDs keep the old
// names envSustainMs / envSustainLevel), the extra dots, the bends, ca, cr, the release points and the pitch through
// Processor::setCurves (the whole amp goes along, so curves() stays the picture). The picture of the envelope (handles, the
// bands, the row of numbers, the limit mark, the hint line) is StageView's; this layer adds what
// only an editor shows: the plate (what the thing under the hand is and how to use it), the "?" with its help of three
// steps, the guide of the active dot and the hot states it hands to StageView. Message thread only. Coordinates are the
// stage rect (logical px).
//
// Wiring (Editor): setStageView (the hot states go into it, its numRects / bandRects are hit here), onLive (-> WaveLayer and
// StageView setLive), StageView::onViewChanged -> setGeom, setThMs, setCurves (from the processor listener when
// curvesVersion moved), setSnap, setTrigger.
//
// What is applied when: nothing while the pointer only hovers. A drag (a handle, a bend, a number of the top row) applies on
// every change (one history step: UiContext begin at the first change, end at the mouse up; one host gesture per
// parameter). A discrete edit (double-click, the menu, a key) is one step too. Esc during a drag restores the start.
// While a drag pushes against a limit (CurveEdit::Change::limit) StageView marks it (setEnvLimit) and its words go to the hint
// line; a message (a limit, a refused delete, the cap of points) stays there kMessageMs, then the hint line rests again.
//
// Keyboard: the component asks for the focus on a click; the arrows (the selected dot), Delete / Backspace (the handle under
// the pointer, else the selected dot) and Esc (a drag, the help) work only while it has the focus. A host may eat keys
// before the plugin sees them: then the mouse and the menu are the way, nothing here depends on a key.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/kick_params.h"
#include "core/sound_spec.h"
#include "core/ui_math.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/CurveEdit.h"
#include "plugin/ui/HandleArt.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class StageEditor final : public juce::Component, private juce::Timer, private Animator::Subscriber
{
public:
    explicit StageEditor (UiContext&);
    ~StageEditor() override;

    // ---- inputs
    // The geometry of the stage (StageView::onViewChanged passes it on). Moves the model; repaints what moved.
    void setGeom (const bd::uimath::StageGeom&, bool easing = false);
    // The hold point of the take in ms (kept for the wiring; the v4 picture does not use it).
    void setThMs (double ms);
    void setSnap (bool on);
    // Trigger style (C3): the key does not matter; the picture is the same (v11c: the release starts at the hold).
    void setTrigger (bool on);
    // The curves changed outside (preset, undo, host state): the model takes pitch, amp, the bends, cr and the release points
    // of the spec, with the attack, the hold and the release time from the env* parameters (they own them, C2). While a drag is on nothing
    // is replaced: the processor is read again at the drag end. Nothing is sent back to the processor.
    void setCurves (const SoundSpec&);
    // The hot states go here (handles, numbers, bands). Null = nowhere (then the numbers and the bands are not hit).
    void setStageView (StageView*);

    // ---- outputs
    // true at the first change of a drag, false at its end (also Esc): plain strokes without the neon while a hand moves.
    std::function<void (bool)> onLive;

    // ---- the menu on an amp handle or a release point (right-click): one item, "remove point" (only an extra point goes)
    enum MenuId { menuNone = 0, menuRemove = 3 };
    // The index a menu on release point i carries: kMenuRel + i (an amp dot carries its own index, < 8).
    static constexpr int kMenuRel = 100;
    // The result handler of the popup menu (also the way tests choose an item). ampIndex: the dot the menu was opened on, or
    // kMenuRel + i for release point i.
    void menuResult (int id, int ampIndex);

    // ---- keyboard
    bool keyPressed (const juce::KeyPress&) override;

    // ---- the model, read only
    const CurveEdit& model() const noexcept { return model_; }

    // ---- what is under the pointer (part3 envHit): the help box, the "?", a handle / bend / line of the model, a number of
    // the top row (id 0 attack ms, 1 attack %, 2 hold ms, 3 hold %, 4 release ms), a band word (0 attack, 1 the fall,
    // 2 hold, 3 release).
    struct Over
    {
        enum class Kind { none, help, q, model, num, band };
        Kind kind = Kind::none;
        int id = -1;
        CurveEdit::Hit hit;
        bool operator== (const Over&) const = default;
    };
    Over overAt (juce::Point<float>) const;
    Over hoverForTest() const noexcept { return hover_; }

    // ---- the help (part3 drawEnvHelp): three steps, hidden until the "?" is clicked; any click or Esc closes it
    bool helpOpen() const noexcept { return help_; }
    void setHelp (bool on);
    juce::Rectangle<float> helpButtonRect() const;   // the "?" circle at the top right
    juce::Rectangle<float> helpRect() const;         // the box of the help (empty while closed)

    // ---- the plate (part3 plateText / drawEnvPlate): a heading, lines and a hint, all lowercase
    struct Plate
    {
        std::string head;
        std::vector<std::string> lines;
        std::string hint;
        bool empty() const noexcept { return head.empty(); }
        bool operator== (const Plate&) const = default;
    };
    // The message of the last refused or noted action (CurveEdit::kPermMsg ...), shown for 3 s (also in the hint line of
    // StageView). Empty = none now.
    std::string message() const;
    static constexpr double kMessageMs = 3000.0;
    // What the plate shows now (the message, else the thing under the hand or in the hand) and where its box is.
    Plate plate() const;
    std::string plateText() const { return plate().head; }
    juce::Rectangle<float> plateRect() const;

    // The defaults a double-click on a number puts back (Start 808, owner 2026-12-10): attack 0.5 ms 100%, hold at 400 ms 25%,
    // release 500 ms.
    static constexpr std::array<double, 5> kNumDefault { 0.5, 1.0, 400.0, 0.25, 500.0 };

    // ---- tests and the tool
    enum class Cursor { normal, grab, grabbing, ns, ew, cross, pointer, move };
    Cursor cursorForTest() const noexcept { return cursor_; }
    const StageView::DotStates& dotStatesForTest() const noexcept { return states_; }
    // If set, a right-click on an amp dot calls it (with the dot index) instead of opening the native menu.
    std::function<void (int)> menuOverrideForTest;
    bool liveForTest() const noexcept { return live_; }
    bool numDraggingForTest() const noexcept { return num_.active; }
    // What the hint line of StageView shows from here now (empty = its resting text) and the limit mark handed to it
    // ({which, side}, {-1, 0} = none).
    std::string hintForTest() const;
    std::vector<std::string> helpLinesForTest() const;   // every text line of the help (titles, steps, the two footers)
    std::pair<int, int> limitForTest() const noexcept { return { limitWhich_, limitSide_ }; }
    bool growingForTest() const noexcept { return grow_; }

    // L6: while a hold / release drag pushes the right edge, the axis grows by kGrowPerSec per second (StageView::growView)
    // and the node follows the edge; never past the span that shows the longest sound (CurveEdit::kSoundMax).
    static constexpr double kGrowPerSec = 1.5;
    static constexpr double kGrowMaxV = (CurveEdit::kSoundMax + 1.0) / 0.98;

    // ---- component
    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void modifierKeysChanged (const juce::ModifierKeys&) override;

private:
    struct Slot
    {
        Slot (Processor&, const char* id, std::function<void()> changed);
        ParamBinding bind;
        bool open = false;   // a host gesture of this slot is running
    };

    // A drag of a number of the top row (part3 dragTo 'num'): vertical, from the state at the press.
    struct NumDrag
    {
        bool active = false;
        int id = -1;
        float y0 = 0;
        CurveEdit::State start;
    };

    void timerCallback() override;
    void onFrame (double nowMs) override;
    void updateGrow();   // start / stop the axis growth by the drag now

    static CurveEdit::Mods modsOf (const juce::ModifierKeys&);
    void apply (const CurveEdit::Change&, bool keepOpen);
    bool curvesDiffer (const CurveEdit::Change&) const;
    void openGesture();
    void closeGesture();
    void setSlot (Slot&, double plain);
    void paramChanged();
    void syncFromProcessor();
    CurveEdit::State withParams (CurveEdit::State) const;
    void say (const std::string&);
    void hint (const std::string&);
    void showLimit (const CurveEdit::EnvLimit&);
    void armTimer();
    void setLive (bool);
    void rehover();
    void refreshStates();
    void refreshCursor();
    void cancelDrag();
    void endDrag();
    void openMenu (int ampIndex);   // ampIndex: an amp dot, or kMenuRel + i for release point i

    // numbers
    CurveEdit::State numState (const CurveEdit::State& from, int id, double value) const;
    double numValue (const CurveEdit::State&, int id) const;
    CurveEdit::Change setNum (int id, double value);
    CurveEdit::Change changeTo (const CurveEdit::State& before, const CurveEdit::State& after) const;

    // the plate
    Plate plateOf (const Over&) const;
    std::optional<juce::Point<float>> anchorOf (const Over&) const;
    Over current() const;   // the thing in the hand while dragging, else under it
    juce::Rectangle<float> plateBox (const Plate&) const;
    // The wrapped rows and their widths of a plate, kept while the plate is the same (the font is always plateFont()).
    struct PlateLayout
    {
        Plate key;
        std::vector<std::string> rows;   // the lines after the wrap, in the order they are drawn
        std::vector<float> widths;       // the width of each row
        float headW = 0.0f, hintW = 0.0f;
        float w = 0.0f;                  // the widest text, without the padding
        int count = 0;                   // heading + rows + hint
    };
    const PlateLayout& layoutOf (const Plate&) const;
    juce::Rectangle<int> guideRect (double t) const;
    std::optional<double> activeDotT() const;

    // painting
    void paintPlate (juce::Graphics&) const;
    void paintQ (juce::Graphics&) const;
    void paintHelp (juce::Graphics&) const;
    struct HelpText;
    HelpText helpText() const;

    UiContext& ctx_;
    CurveEdit model_;
    bd::uimath::StageGeom geom_;
    StageView* view_ = nullptr;

    Slot atMs_, atLv_, hdMs_, hdLv_, rel_;
    bool applying_ = false;          // our own parameter write is running: its callback is not an outside change
    bool pending_ = false;           // an outside change came during a drag: read the processor at its end
    bool open_ = false;              // UiContext history step is open
    bool live_ = false;
    bool trigger_ = false;
    bool help_ = false;

    // What the processor holds as of our last write or read (so an unchanged model sends nothing).
    std::vector<Dot> sentPitch_, sentAmp_;
    int sentHold_ = -1;
    double sentRelC_ = -0.3;
    std::vector<bd::RelPt> sentRelPts_;

    // The pointer
    std::optional<juce::Point<float>> mouse_;
    juce::ModifierKeys mods_;
    Over hover_, press_;
    NumDrag num_;
    juce::Point<float> lastDrag_;
    HandleArt::Axis way_ = HandleArt::Axis::none;   // where the handle in the hand goes now (its chevrons burn)
    bool grow_ = false;              // L6: the axis grows (frames wanted under growTag_)
    double growLast_ = 0;            // the time of the last growth step
    const char growTag_ = 0;
    Cursor cursor_ = Cursor::normal;

    // Text
    std::string flash_;
    double flashUntil_ = 0;
    // The hint line of StageView: the message there now (empty = its resting text) and until when; the limit mark shown.
    std::string hint_;
    double hintUntil_ = 0;
    int limitWhich_ = -1, limitSide_ = 0;
    juce::Rectangle<int> plateOld_;
    Plate plateTextOld_;
    mutable PlateLayout layout_;
    std::optional<double> guideOld_;
    bool qHotOld_ = false;

    StageView::DotStates states_;
    bool haveStates_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StageEditor)
};

} // namespace bd::plugin::ui
