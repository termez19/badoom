// The MIX of the console (PLAN v3.1 section 1, C6; mockup part7.html mixLay 'toph' / drawLanes, 372x432): five lanes
// body, tick, sample, noise, sub. Each lane is a live little wave (WaveView::stems of the root note, the time axis is the
// square root of the time) and its height is its level, -60 (off) .. +12 dB (hFrac, part2.html:107). One lane:
//   drag up / down on the wave = the dB of the lane (one gesture = one history step; Shift = fine; dragging an off lane up
//   turns it on), tap the glyph = mute on / off, tap the wave = onOpen(lane), double click = the default (on, default dB),
//   wheel 0.5 dB, arrows 0.1 dB on the lane under the mouse, Esc during a drag puts the start values back.
// The sample lane without a file is a frame "drop a .wav here / or tap to load" (a tap calls onLoadSample).
// The component does not know the editor: the view, the playhead and the sample state come in by setters, the rest goes
// out by callbacks. The parameters mix*Db / mix*On are touched through ParamBinding. No timer: idle = 0 frames; the owner
// moves the playhead. Message thread only.
#pragma once

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class MixStrip final : public juce::Component
{
public:
    static constexpr int kW = 372, kH = 432;
    static constexpr int kHeader = 22, kLaneH = 82, kLanes = 5;
    static constexpr int kGlyphW = 46;                    // x < kGlyphW is the glyph zone of a lane
    static constexpr int kWaveX = 50, kWaveW = 314;       // the wave of a lane (columns = px)
    static constexpr float kShiftK = 0.2f;

    // The lanes, as WaveView::Lane: body, tick, sample, noise, sub.
    enum Lane { body = 0, tick = 1, sample = 2, noise = 3, sub = 4 };
    static_assert (body == bd::WaveView::body && tick == bd::WaveView::tick && sample == bd::WaveView::sample
                   && noise == bd::WaveView::noise && sub == bd::WaveView::sub);

    explicit MixStrip (UiContext&);
    ~MixStrip() override;

    // What it shows. The view: the stems of the root note (shared, immutable); null = no waves yet. A pending view
    // (stemsPending) shows flat lines: the owner builds the stems on a worker (bd::withStems) and sets the new view.
    void setView (std::shared_ptr<const bd::WaveView>);
    bool stemsPending() const noexcept { return view_ != nullptr && view_->stemsPending; }
    // The playhead, ms of the played sound (the time axis of the view); < 0 = none. Repaints a thin strip only.
    void setPlayhead (double ms);
    void setSampleLoaded (bool loaded);      // the sample lane has a file (else the drop frame)
    void setDropOver (bool over);            // a file hovers over the lane: the frame lights
    void refresh();                          // the parameters changed outside (preset, state): repaint all

    // Callbacks. onOpen: tap on a wave (lane). onLoadSample: tap on the empty sample lane.
    std::function<void (int lane)> onOpen;
    std::function<void()> onLoadSample;

    // The values (from the parameters).
    double db (int lane) const;
    bool isOn (int lane) const;              // the lane sounds: on and above -60 dB
    static const char* laneName (int lane) noexcept;   // lowercase
    static juce::Colour laneColour (int lane) noexcept;

    // The height of a lane wave from its dB (part2.html:107): 0 at -60, 0.75 at 0 dB, 1 at +12 dB; and back.
    static double hFrac (double db) noexcept;
    static double dbOfFrac (double f) noexcept;

    // Geometry, in the component's coordinates.
    static juce::Rectangle<int> laneRect (int lane) noexcept;
    static juce::Rectangle<int> waveRect (int lane) noexcept;
    static juce::Rectangle<int> glyphRect (int lane) noexcept;
    static int laneAt (juce::Point<int> p) noexcept;      // -1 outside the lanes

    // The peak columns of a lane (normalised to the lane's own peak): column x of kWaveW. For tests.
    struct Column { float hi = 0.0f, lo = 0.0f; };
    Column columnForTest (int lane, int x) const;
    double axisMs() const noexcept { return axisMs_; }
    double xOfMs (double ms) const noexcept;               // the playhead column of a time (0..kWaveW)

    // The gestures; the mouse overrides call these. Tests call them directly (positions in component coordinates).
    void press (juce::Point<float> p);
    void drag (juce::Point<float> p, bool shift);
    void release (juce::Point<float> p, int clicks = 1);
    void doubleClick (juce::Point<float> p);
    bool cancelDrag();                        // Esc; false = nothing was dragged
    void nudge (int lane, double deltaDb);    // wheel / arrows: one complete gesture
    bool dragging() const noexcept { return drag_.active; }
    void setHot (int lane, juce::Point<float> p);

    // Tests: every repaint of a part goes through here.
    std::function<void (const juce::Rectangle<int>&)> repaintHookForTest;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Lanes;
    struct Peaks
    {
        std::vector<float> hi, lo;
    };

    void rebuildPeaks();
    void invalidate (const juce::Rectangle<int>&);
    void invalidateLane (int lane);
    juce::Rectangle<int> plateRect (int lane, float y) const;
    juce::String plateText (int lane, bool dragging) const;
    void paintLaneHead (juce::Graphics&, int lane);
    void paintLane (juce::Graphics&, int lane);
    void paintPlate (juce::Graphics&);
    void applyLevel (int lane, double db);     // inside a gesture: db, and on when it rises above -60
    void tap (int lane, bool glyph);
    void updateCursor (juce::Point<float>);

    UiContext& ctx_;
    std::unique_ptr<Lanes> lanes_;
    std::shared_ptr<const bd::WaveView> view_;
    std::array<Peaks, kLanes> peaks_;
    double axisMs_ = 0.0;
    double playMs_ = -1.0;
    bool sampleLoaded_ = false, dropOver_ = false;

    struct Drag
    {
        bool active = false, pressed = false, moved = false, cancelled = false;
        int lane = -1;
        bool glyph = false;
        juce::Point<float> down, last;
        double fr = 0.0;                    // the height fraction under the hand
        double db0 = 0.0, on0 = 0.0;        // the start values (Esc)
        bool onTouched = false;
    } drag_;
    int hot_ = -1;
    float hotY_ = 0.0f;
    juce::Rectangle<int> plate_;            // where the plate was last painted (to repaint it away)
    GlowCache art_ { 16 };                  // the neon of the level handle, freed with the component

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixStrip)
};

} // namespace bd::plugin::ui
