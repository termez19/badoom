// The CLIP panel, the loupe (PLAN v3.1 sec. 1; mockup part5g.html, variant B): not a transfer curve but the hit itself. The picture
// (382 x 252) shows the loudest period of the root note on the whole width, the ceiling twice (up and down, yellow), the soft zone
// under it (the knee), what is cut in red, a meter in / out / cut on the right and the strip "turned down" under the picture,
// where the release lives. Built on Panel, PicCanvas (HandleArt handles) and ModeRow; every value goes through ParamBinding.
// Message thread only.
//
// Handles: drag the wave up / down = push (the whole picture is the handle), the yellow lines = ceiling, the edge of the soft
// zone (node on the right) = knee, the node on the tail of the strip = release. The modes read shave / squash / both: the
// parameter is the same, outMode (clip, limit, both).
//
// Parameters (Params.cpp): outPush 0..1, outMode, outKnee 0..1, outRelease 10..500 ms, outCeiling -12..0 dB.
//
// What the picture is made of: WaveView has the sound AFTER the master (raw) and the loudest input half-waves in dB (inPeakDb),
// not the sound before the clip. So: out (yellow) = the real raw; ghost (grey / red) = a sine through the zero crossings of the
// loudest period with the height of the loudest input peak times the push; cut = ghost peak - out peak; the strip is a schematic
// of the dip at the loudest peak and the release back (the gain reduction itself is not kept).
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/wave_view.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class PanelClip : public Panel
{
public:
    // The picture (mockup part5g.html): 382 x 252; the plot 340 x 190, the meter at x 352, the strip under the plot.
    static constexpr int kPicW = 382, kPicH = 252;
    static constexpr int kPlotW = 340, kPlotH = 190, kMeterX = 352, kStripY = 196, kStripH = 44, kBase = kStripY + 4;
    static constexpr double kMid = 95.0, kPpu = 73.6;          // zero line of the plot, pixels per unit of amplitude
    static constexpr double kPushDb = 18.0;                    // master.js Mpush db (ui_math.cpp:32)
    static constexpr double kGrd = 3.0;                        // strip: pixels per dB turned down
    static constexpr double kKneeDef = 0.35, kReleaseDef = 60.0, kCeilingDef = -0.3, kPushLast = 0.4;
    static constexpr float kCeilingGripX = 300.0f;             // the lines are grabbed in 0..300 (PicCanvas hit zone = a0..a1)
    static constexpr float kKneeX = kPlotW - 14.0f, kPushGripX = kPlotW - 64.0f;
    // The content: picture (8 px under the head), 12 px, the row of modes, the hint line.
    static constexpr int kPicTop = 8, kModesTop = kPicTop + kPicH + 12, kHintTop = kModesTop + ModeRow::kHeight + 10;
    static constexpr int kContentW = kPicW, kContentH = 380;   // the slot: 420 x 432 minus the panel frame

    // Handle ids of the canvas.
    enum Id { push = 1, knee = 2, release = 3, ceiling = 4, ceilingLow = 5 };

    // What the loupe takes from a view (pure, built once per view).
    struct Loupe
    {
        bool ok = false;                 // there is a sound with something in it
        bool hasIn = false;              // inPeakDb is there (the ghost needs it)
        int i0 = 0, i1 = 0;              // the window of raw drawn on the plot (samples)
        int z0 = 0, z1 = 0;              // the loudest half-wave of raw (first, last sample)
        int sign = 1;                    // its sign
        double peakMs = 0;               // where the loudest sample is
        double spanMs = 250.0;           // the time axis of the strip: 0 .. spanMs
        double inPeakDb = -120.0;        // the loudest input peak (before push), dBFS
        double outPeakDb = -120.0;       // the peak of raw (what comes out), dBFS
        std::vector<juce::Point<float>> out;   // raw of the window on the plot (pixels, per sample or min / max per column)
        std::uint64_t serial = 0;        // changes with every new view (the key of the baked curves)
        double ppms() const noexcept { return kPlotW / spanMs; }
        double peakX() const noexcept { return peakMs * ppms(); }   // x of the loudest sample on the strip (may be past the edge)
    };
    static Loupe analyse (const bd::WaveView&);

    explicit PanelClip (UiContext&);
    ~PanelClip() override;

    // The latest view of the take. Null = no sound yet.
    void setView (std::shared_ptr<const bd::WaveView>);
    const Loupe& loupe() const noexcept { return loupe_; }

    juce::String readout() const override;   // '+9.0 dB   ceiling -0.3   cut 3.2 dB'

    PicCanvas& canvas() noexcept { return canvas_; }
    ModeRow& modes() noexcept { return modes_; }

    // How much the ghost is cut now, dB (>= 0), or -1 if it is not known (no sound / no input peaks).
    double cutDb() const noexcept;

    // The maps, pure.
    static double ampOfDb (double db) noexcept;                  // 10^(db / 20)
    static double yOfAmp (double amp) noexcept { return kMid - amp * kPpu; }
    static double ceilingOfTopY (double y) noexcept;             // the top line at y: dB, 0.1 steps, -12..0
    static double ceilingOfLowY (double y) noexcept;             // the mirrored line at y
    static double zoneLevel (double knee, double ceilingDb) noexcept;   // amplitude of the lower edge of the soft zone
    static double kneeOfY (double y, double ceilingDb) noexcept;        // 0.01 steps
    static double pushOfDb (double pushDb) noexcept;             // 0.005 steps, 0..1
    // The name of a mode on the row: shave, squash, both.
    static const char* modeName (int mode) noexcept;
    // The page's readout for these values (cutDb < 0: no cut part). Pure; also what readout() returns.
    static juce::String readoutOf (double push, double ceilingDb, double cutDb);
    // The glyph of a mode in the 28 x 15 box of ModeRow.
    static juce::Path modeGlyph (int mode);

protected:
    void layoutContent (juce::Rectangle<int> area) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int> area) override;

private:
    struct Impl;

    void paintPicture (juce::Graphics&, PicCanvas&);
    void paintMeterAndStrip (juce::Graphics&, PicCanvas&, int mode);
    std::vector<PicHandle> makeHandles();
    PicHandle pushHandle();
    PicHandle kneeHandle();
    PicHandle releaseHandle();
    PicHandle ceilingHandle (bool low);
    void arrowKey (int lr, int ud, bool fine);   // the arrows on any handle
    void startDrag();
    void endDrag (bool cancel);
    void onParam();
    void syncModes();

    UiContext& ctx_;
    std::shared_ptr<const bd::WaveView> view_;
    Loupe loupe_;
    std::uint64_t serial_ = 0;
    PicCanvas canvas_;
    ModeRow modes_;
    GlowCache glow_ { 8 };
    int shownMode_ = -1;
    double lastPush_ = kPushLast;     // where the push returns to after the double-click on the wave

    // The drag in the hand (positions of the handles, the values to put back on Esc).
    struct Hand
    {
        double pd = 0, ty = 0, tk = 0, nx = 0;   // push dB, y of the top ceiling line, y of the knee node, x of the release node
        double xp = 0, ppms = 1;                 // the strip at the start of the drag
        double push = 0, ceiling = 0, knee = 0, release = 0;
    } hand_;

    std::unique_ptr<Impl> impl_;   // the bindings and the open host gesture (declared last: destroyed first)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelClip)
};

} // namespace bd::plugin::ui
