// The DIRT panel (step 4, mockup v10 part5d-dirt): the six characters in a grid of 3 columns x 2 rows (a live dirt glyph
// and the lower-case name), the blurb of the one under the mouse, two squares with one XY handle each - "one wave" =
// tone x bias (the background is the dirt on a sine) and "the whole hit" = break x bite (the background is the first
// 300 ms of a kick through the real dirt) - and under them the line of the four values. The amount is the number in the
// head of the panel: drag it up / down (double-click = off / on). The low guard (dirtSub) is not shown: it stays what
// the character has. Host parameters (ParamBinding): dirtAmount (%), dirtChar, dirtFine (switch), dirtTone, dirtBite,
// dirtBias, dirtBreakup, dirtSub. The plugin has one set of fine values and a switch: with the switch off the panel shows
// the fine values of the character, the first move of a handle puts the five values of the character into the parameters
// and turns the switch on. One gesture = one UiContext edit. Message thread only.
//
// This header also holds three small helpers the GLIDE panel shares: ChoiceGrid, ParamGesture and drawNeonCurve.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/dirt_params.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

// ---- helpers shared with PanelGlide ------------------------------------------------------------------------------------

// The host side of one UI gesture over several parameters: touch() opens the host gesture of a parameter the first time and
// remembers its value at the start; finish() puts the start values back when cancelled and closes every gesture.
class ParamGesture
{
public:
    void touch (ParamBinding&);
    void finish (bool cancel);
    bool active() const noexcept { return ! items_.empty(); }

private:
    struct Item
    {
        ParamBinding* b;
        double start;
    };
    std::vector<Item> items_;
};

// A grid of glyph choices (S:128-131 #gmodes: 3 columns; S:76 #dchars: 2 columns with a gap of 12): every cell is a button
// 30 px high, the glyph on the left (glyphW x glyphH, stroke 1.3) and the name (11 px, letter-spacing .06em) after
// `nameGap`. Colours as ModeRow: grey #4a4a4a, hover #9a9a9a, on = the colour with a glow, dim #2a2a2a. The panel draws the
// line of words itself (onHover tells which cell is hovered).
class ChoiceGrid : public juce::Component
{
public:
    static constexpr int kCellH = 30;

    struct Cell
    {
        juce::String name;
        juce::Path glyph;                 // in the glyphW x glyphH box (a page `d`); ignored when drawGlyph is set
        juce::String blurb;
        bool dim = false;
        // Own drawing of the glyph (the dirt characters): the box is where the glyph goes.
        std::function<void (juce::Graphics&, juce::Rectangle<float> box, bool on, bool hover)> drawGlyph;
    };

    ChoiceGrid (int cols, int colGap, int glyphW, int glyphH, int nameGap, juce::Colour colour);
    ~ChoiceGrid() override;

    void setCells (std::vector<Cell>);
    int count() const noexcept { return static_cast<int> (cells_.size()); }
    int rows() const noexcept { return (count() + cols_ - 1) / cols_; }

    void setSelected (int index);          // radio: only this one is on (-1 = none)
    int selected() const noexcept { return selected_; }
    void setDim (int index, bool dim);
    void setDimAll (bool dim);
    bool isDim (int index) const;
    void setColour (juce::Colour);
    juce::String nameOf (int index) const;

    std::function<void (int)> onSelect;    // the user chose a cell
    std::function<void (int)> onHover;     // the hovered cell changed (-1 = none)

    void click (int index);                // as a click (tests)
    int indexAt (juce::Point<int> p) const;
    juce::Rectangle<int> cellBounds (int index) const;
    int hovered() const noexcept { return hover_; }
    void setHover (int index);

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::Colour colour_;
    int cols_, colGap_, glyphW_, glyphH_, nameGap_;
    std::vector<Cell> cells_;
    std::vector<float> nameW_;
    int selected_ = -1, hover_ = -1, pressed_ = -1;
    unsigned gen_ = 0;
    GlowCache glow_ { 16 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChoiceGrid)
};

// The live curve of a picture (S:1670-1673 P.curve): halo + glow + core from the glow cache, only glow + core while a hand
// drags (live); off = a plain grey 1 px line. `alpha` scales the whole glow, `key` = what the caller changes with the shape.
void drawNeonCurve (juce::Graphics&, GlowCache&, const juce::Path&, juce::Colour, bool live, bool off, float alpha, std::uint64_t key);

// Words wrapped to `width` px by the font (a word longer than a line is cut); for the blurbs of 10 px / 14 px lines.
std::vector<juce::String> wrapWords (const juce::String& text, const juce::Font&, float width);

// ---- the panel --------------------------------------------------------------------------------------------------------

class PanelDirt final : public Panel
{
public:
    // The layout of the content (382 wide, Panel.h: the slot is 420 x 432, so at most 380 high).
    static constexpr int kSq = 184, kSqGap = 14;
    static constexpr int kContentW = 2 * kSq + kSqGap;
    static constexpr int kGridY = 8, kGridH = 2 * ChoiceGrid::kCellH;
    static constexpr int kBlurbY = kGridY + kGridH + 8, kBlurbH = 28;
    static constexpr int kCapY = kBlurbY + kBlurbH + 8, kCapH = 12;
    static constexpr int kSqY = kCapY + kCapH + 4;
    static constexpr int kLineY = kSqY + kSq + 6, kLineH = 14;
    static constexpr int kHintY = kLineY + kLineH + 4, kHintH = 12;
    static constexpr int kContentH = kHintY + kHintH + 2;
    static_assert (kContentH <= 380 && kContentW == 382);

    // The two squares (the handle id of each canvas) and the amount number of the head.
    enum Handle { hA = 0, hB = 1, hAmt = 2 };
    enum Key { kTone = 0, kBite = 1, kBias = 2, kBreakup = 3, kSub = 4 };

    explicit PanelDirt (UiContext&);
    ~PanelDirt() override;

    juce::String readout() const override;

    // What the panel shows now (all derived from the host parameters).
    dirt::Character character() const;
    double amount() const;                            // 0..1, 0 = off
    bool fineOn() const;
    std::array<double, 5> fineValues() const;         // tone, bite, bias, breakup, sub as sounded (the character's when fine is off)
    std::array<double, 5> characterDefaults() const;  // the fine values of the character
    bool touched (Key) const;                         // the value differs from the character's

    // The line under the squares: four spans (tone, bite, bias, break) or one span for the amount. state: 0 plain,
    // 1 changed, 2 under the hand. hotHandle = a Handle id or PicCanvas::kNone.
    struct Span
    {
        juce::String text;
        int state = 0;
    };
    std::vector<Span> fineLine (int hotHandle) const;
    juce::String fineLineText (int hotHandle) const;   // the spans joined with three spaces
    // The amount while it is in the hand, else the square that is held, hovered or under the mouse, else kNone.
    int hotHandle() const;

    juce::String blurbShown() const;                   // the line under the grid
    juce::String hintShown() const;                    // the last line
    ChoiceGrid& grid() noexcept { return grid_; }
    PicCanvas& squareA() noexcept { return picA_; }    // tone (x) x bias (y)
    PicCanvas& squareB() noexcept { return picB_; }    // break (x) x bite (y)

    // The positions inside a square (canvas coordinates), pure; tests and the drawing share them.
    struct Geom
    {
        static constexpr float lo = 14, hi = 170, span = hi - lo;      // the node moves inside this box
        static constexpr float x0 = 18, w = kSq - 36, cy = kSq / 2.0f; // the background picture
        static constexpr float amp = 62.0f / 0.9f;
    };

    // The amount number of the head (S: mockup .amt): where it is (panel coordinates) and its drag, one UiContext edit.
    juce::Rectangle<int> amountBounds() const;
    bool amountPress (juce::Point<float> posInPanel);  // true: the press is on the number, the drag started
    void amountMove (float yInPanel, bool shift);      // up = more, 200 px = 0..100 (Shift: x 0.2)
    void amountRelease();
    bool amountCancel();                               // Esc: puts the start value back; false if no drag
    void amountDoubleClick();                          // off, and back to where it was
    bool amountDragging() const noexcept { return amtHeld_; }

    // The real dirt of the sine of the first square (152 values, clamped to +-0.95), cached for the current settings.
    const std::vector<double>& curve();

    // The first 300 ms of a kick: the clean wave and the real dirt of it, kBgPoints values each (-1..1), cached.
    static constexpr int kBgPoints = 1201;
    struct Kick
    {
        std::vector<float> clean, dirt;
    };
    const Kick& kick();
    int kickRenders() const noexcept { return kickRenders_; }   // how many times the kick was really rendered (tests)

    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void layoutContent (juce::Rectangle<int>) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    juce::MouseCursor getMouseCursor() override;

private:
    struct Hover;                                      // the mouse watch of the squares (the line follows the hand)

    ParamBinding& fineBinding (Key k) noexcept;
    void onParam();
    void refreshLine();
    void setCharacter (int index);
    void setAmount (double v);                         // 0..1
    void setFine (Key, double v);
    void ensureFine();
    void resetFines (std::initializer_list<Key>);
    void toggleAmount();
    void nudge (Key, Key, int lr, int ud, bool shift);
    std::vector<PicHandle> makeHandles (int square);
    void paintSquare (juce::Graphics&, PicCanvas&, int square);
    void rebuildCells();
    dirt::DirtParams shownParams() const;
    juce::Rectangle<int> blurbRect() const;
    juce::Rectangle<int> lineRect() const;
    juce::Rectangle<int> hintRect() const;
    juce::Rectangle<int> captionRect (int square) const;
    float amountTextW() const;

    UiContext& ctx_;
    ParamBinding amount_, char_, fine_, tone_, bite_, bias_, breakup_, sub_;
    ChoiceGrid grid_;
    PicCanvas picA_, picB_;
    ParamGesture gesture_;
    GlowCache glowA_ { 8 }, glowB_ { 8 };
    std::unique_ptr<Hover> watch_;
    double lastAmount_ = 0.6;                          // what the amount goes back to after "off"
    double dragA_ = 0, dragB_ = 0;                     // the handle's own accumulators of one drag
    int hoverCell_ = -1;
    int lastHot_ = -2;
    std::uint64_t paramGen_ = 0;

    // the amount number in the head
    bool amtHeld_ = false, amtMoved_ = false, amtHover_ = false;
    double amtDrag_ = 0, amtStart_ = 0;
    float amtLastY_ = 0;

    struct CurveKey
    {
        double amount = -1, tone = 0, bite = 0, bias = 0, breakup = 0, sub = 0;
        int character = -1;
        bool operator== (const CurveKey&) const = default;
    } curveKey_, kickKey_;
    std::vector<double> curve_;
    Kick kick_;
    int kickRenders_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelDirt)
};

} // namespace bd::plugin::ui
