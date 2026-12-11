// The WIDE panel, the frequency fan (mockup v10, part5f-wide.html, view "fan"). x = frequency (log, 20 Hz .. 20 kHz), a glowing
// ribbon runs along the axis: one thin line below the crossover (mono), opening up (l) and down (r) above it; its brightness
// follows the spectrum of the sound. ONE xy handle sits on the upper edge where the ribbon starts to open: sideways = the
// crossover (wideXover 300 Hz .. 8 kHz), up / down = the width (wideAmount). The edges are grabbed anywhere (width only). A small
// scope in the corner (l against r, turned 45 degrees) is display only. The mono check button folds the fan in 150 ms (a listening
// aid, never saved in a preset). Built on Panel, PicCanvas and ModeRow; values go through ParamBinding. Message thread only.
#pragma once

#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Gesture.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class PanelWide : public Panel, private Animator::Subscriber
{
public:
    // The picture (mockup FN): 382 x 200; the frequency axis runs x0 .. x1, the ribbon sits on cy, +-H at full width.
    static constexpr int kPicW = 382, kPicH = 200;
    static constexpr double kX0 = 16, kX1 = 358, kCy = 98, kH = 74, kAxisY = 187;
    static constexpr int kPoints = 121;                  // 20 Hz .. 20 kHz, 120 steps
    static constexpr double kXoverLo = 300, kXoverHi = 8000, kXoverDefault = 1500;
    static constexpr double kFoldMs = 150;               // the mono check folds the fan in this time
    static constexpr int kContentW = kPicW, kContentH = 8 + kPicH + 8 + ModeRow::kHeight;
    static constexpr int kPointId = 1, kTopEdgeId = 2, kBottomEdgeId = 3;

    explicit PanelWide (UiContext&);
    ~PanelWide() override;

    // The spectrum (WaveView::specDb) and the samples of the scope come from the view. Null = no ghost, a flat ribbon.
    void setView (std::shared_ptr<const bd::WaveView>);

    juce::String readout() const override;

    PicCanvas& pic() noexcept { return pic_; }
    ModeRow& modes() noexcept { return row_; }
    GlowSlot& glow() noexcept { return glow_; }

    double amount() const;
    double xover() const;
    bool monoCheck() const;
    double fold() const noexcept { return fold_; }       // 0 = open, 1 = folded to mono (animated)
    juce::Point<float> nodePos() const;                  // the xy handle, in picture coordinates
    juce::Point<float> edgePos (bool top) const;         // the edge handles at fanEdgeHz
    int cloudCountForTest() const noexcept { return static_cast<int> (cloud_.size()); }

    // ---- the maths, pure ----------------------------------------------------------------------------------------------
    static double xOfHz (double hz);                      // fX: log axis 20 Hz .. 20 kHz on x0 .. x1
    static double hzOfX (double x);                       // fHz (clamped to the axis)
    static double halfLine (double brightness);           // fTl: the half thickness of the mono line, 0.6 .. 1.7 px
    static double fanEdgeHz (double xover);               // where the edge handles sit: min (2 x xover, the axis end - 22 px)
    // The xy handle (fPtStart): x = the pixel of the crossover, up = px above the line (0 .. H / 2 = width 0 .. 1).
    struct Set { double amount, xover; };
    static Set setPoint (double x, double up);
    static double amountFromEdge (double up);             // up = px above the line (0 .. H = width 0 .. 1)
    // The arrow keys: left / right = the crossover x 2^(+-1/4) (Shift 1/24), up / down = the width +-0.05 (Shift 0.01).
    static Set keyStep (double amount, double xover, int lr, int ud, bool fine);
    // '1.5k', '12k', '850'.
    static juce::String hzK (double hz);
    // 'width 55   mono below 1.5k', marked text, three spaces between the parts.
    static juce::String readoutFor (double amount, double xover);

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    struct Dot { float m, s, shade; };

    void onParam();
    void onFrame (double nowMs) override;
    void drawPicture (juce::Graphics&, PicCanvas&);
    void drawScope (juce::Graphics&, juce::Colour colour, float aE);
    std::vector<PicHandle> handles();
    void reset();                                         // amount 0 and crossover 1500 (double-click)
    void rebuildFan();                                    // brightness along x from the view
    void rebuildCloud();                                  // the scope's dots from the view and the crossover
    const std::vector<double>& sideGains (double xover);
    double brightnessAt (double hz) const;
    juce::String widthText() const;

    UiContext& ctx_;
    ParamBinding amount_, xover_, mono_;
    PicCanvas pic_;
    ModeRow row_;
    GlowSlot glow_;
    std::shared_ptr<const bd::WaveView> view_;

    // the drag in hand
    double tx_ = 0, up_ = 0;
    ParamTouch touch_;                                    // the parameters the drag has begun, for the end and Esc

    double fold_ = 0, foldLastMs_ = 0;
    std::vector<double> bright_;                          // 0.22 .. 1 at the 121 points
    std::vector<double> gain_;                            // the side gain at the 121 points, for gainFor_
    double gainFor_ = -1;
    std::vector<Dot> cloud_;
    double cloudFor_ = -1;
    const bd::WaveView* cloudView_ = nullptr;
    std::uint64_t viewKey_ = 0;                           // changes with the view: keys the baked glow

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelWide)
};

} // namespace bd::plugin::ui
