// The WAVE panel, "sculpt" (mockup v10, part5b-wave.html, variant A): four shape buttons (sine, triangle, saw, square) and a
// picture 382 x 200 with two periods of the body over the sub. TWO xy handles:
//  - the crest of the body: sideways = the lean (waveBend, 1 : 1 with the mouse, a quarter of the period = 1.0), up / down =
//    the shape (up = triangle, centre = sine, down = square). A double-click = sine, bend 0. The saw is Wave::Saw and is shown
//    as bend -1;
//  - the sub: sideways = the octave (subOct 0, -1, -2), up / down = its level (mixSubDb, down to the floor = mixSubOn off).
// The white line is what the body and the sub add up to (the mix lanes of the body and the sub). Built on Panel, PicCanvas and
// ModeRow; values go through ParamBinding, one drag = one history step. Message thread only.
//
// Parameters: wave (sine, triangle, saw, square), waveBend -1..1, subOct (index 0, 1, 2 = octave 0, -1, -2), mixSubDb -60..12 dB,
// mixSubOn, and (read only, for the white line) mixBodyDb, mixBodyOn. The legacy subOn / subDb are not used any more.
#pragma once

#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Glow.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class PanelWave : public Panel
{
public:
    // The picture (mockup WG): 382 x 200, the body line yB (+-aB), the sub line yS (+-aS), the first body period x0 .. x0 + Pw.
    static constexpr int kPicW = 382, kPicH = 200;
    static constexpr double kX0 = 40.0, kPw = 160.0, kYB = 58.0, kAB = 32.0, kYS = 148.0, kAS = 32.0, kSep = 104.0;
    static constexpr double kSubMin = -36.0;          // the sub level of the floor of the picture (the host range goes lower)
    static constexpr double kShapeStepPx = 36.0;      // up / down: 36 px of drag = 1.0 of the shape axis
    // The row of shapes on top (the buttons only, mockup v10: its line of words is under the picture), the picture 6 px under it,
    // two lines of words under the picture.
    static constexpr int kRowTop = 8, kPicTop = kRowTop + ModeRow::kButtonH + 6, kHintTop = kPicTop + kPicH + 8, kHintH = 28;
    static constexpr int kContentW = kPicW, kContentH = kHintTop + kHintH;

    enum Id { sub = 1, crest = 2 };

    explicit PanelWave (UiContext&);
    ~PanelWave() override;

    // 'sine   lean 40% r   sub -6.0 dB   0 oct' | 'sine   sub off'
    juce::String readout() const override;

    PicCanvas& canvas() noexcept { return canvas_; }
    ModeRow& modes() noexcept { return row_; }

    // Where the pointer last was in the picture (it decides which handle takes a press on an empty place: the crest over
    // the separator line, the sub under it). The mouse sets it; tests call it.
    void setPointerY (float y) noexcept { pointerY_ = y; }
    // The bend the panel shows now: -1 for the saw, else the parameter.
    double bendShown() const;
    int waveIndex() const;

    // ---- the maths, pure -------------------------------------------------------------------------------------------------
    static double bendR (double b) noexcept;                         // the share of the period before the falling side
    static double bendPeak (double b) noexcept { return bendR (b) / 2.0; }   // the crest in the period (0.25 at rest, 0 at -1, 0.5 at +1)
    static double crestX (double bend) noexcept { return kX0 + kPw * bendPeak (bend); }
    // One value of the plain shape for the phase p in periods (WFN): 0 sine, 1 triangle, 2 saw, 3 square.
    static double shapeAt (int wave, double p) noexcept;
    // The same with the bend (waveAt): kind 0 sine, 1 triangle, 3 square.
    static double waveAt (int wave, double bend, double q) noexcept;

    // The crest drag. `sy` is the shape axis (-1 square .. +1 triangle), `b` the lean (raw, not snapped).
    struct Crest { double sy = 0.0, b = 0.0; };
    static Crest crestStart (int wave, double bend) noexcept;                  // the saw starts as a sine with bend -1
    static Crest crestStep (Crest c, double dx, double dy) noexcept;           // dx, dy already times Shift's k
    static double snapBend (double b) noexcept;                                // |b| < 0.03 = 0, |b| > 0.97 = +-1
    static int waveOfCrest (const Crest&) noexcept;                            // what the wave parameter becomes

    // The sub.
    static double stretch (int octave) noexcept { return static_cast<double> (1 << -octave); }      // 1, 2, 4 (the sub's period)
    static double amp (bool subOn, double subDb) noexcept;                                         // the height of the sub, px
    static juce::Point<double> nodeOf (bool subOn, double subDb, int octave) noexcept;            // its node on the first crest
    static int octaveOfX (double x) noexcept;                                                       // 0, -1, -2
    static bool onOfY (double y) noexcept;
    static double dbOfY (double y) noexcept;

    // 'sine   lean 40% r   sub -6.0 dB   0 oct'. lean only when it is heard (not on a square).
    static juce::String readoutOf (int wave, double bend, bool subOn, double subDb, int octave);
    static juce::String leanText (double bend);                                                     // 'lean 40% r'

    // The mouse over the picture (the panel listens to its canvas): the pointer chooses the main handle, a tap on the glyph of the
    // sub switches it. Events of other components are ignored.
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

protected:
    void layoutContent (juce::Rectangle<int> area) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int> area) override;

private:
    struct Impl;

    void paintPicture (juce::Graphics&, PicCanvas&);
    std::vector<PicHandle> makeHandles();
    PicHandle crestHandle (bool top);
    PicHandle subHandle (bool top);
    void onParam();
    bool glyphHot (juce::Point<float>) const noexcept;

    UiContext& ctx_;
    PicCanvas canvas_;
    ModeRow row_;
    GlowCache glow_ { 8 };

    float pointerY_ = 0.0f;
    bool glyphHover_ = false;
    juce::Point<float> tapDown_;
    bool tapValid_ = false;

    struct Hand
    {
        Crest crest;                       // the crest drag
        int wave0 = 0;                     // what it was at the start (Esc)
        double bend0 = 0.0;
        double tx = 0.0, ty = 0.0;         // the sub drag: where the mouse has taken the node
        bool on = true;
        double db = 0.0;
        int oct = 0;
    } hand_;

    std::unique_ptr<Impl> impl_;   // the bindings and the open host gesture (declared last: destroyed first)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelWave)
};

} // namespace bd::plugin::ui
