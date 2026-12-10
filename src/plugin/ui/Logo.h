// The logo of the page (ref-page/synth-fine.html S:33-39, 1304-1317, "S:NNN" = its line): the live wave of the sound, 120 x 26 px,
// normalised to its own peak, the top and the bottom edge as neon lines and the body barely filled. It is drawn from the
// levels of the WaveView (the min/max pairs), never from the raw samples. Message thread only.
//
// PLAN v3.1 C12: the logo is the handle of the drag-out. The mouse moves more than 4 px with the button down: the played
// root of the view is written as a 24 bit .wav (DragOut, ~/Music/Badoom/Drag, kept) and dragged into the other application.
// A click without that move writes nothing. The cursor is a
// hand, the tooltip "drag me into your DAW (.wav)" ("preparing..." while the view has no played yet, and then there is
// no drag).
//
// The page draws the wave on a canvas 140 x 34 with offset -10 / -4 (S:36) so the glow is not cut at the edge. The
// wave box (120 x 26) sits in the middle of the component's bounds: give the component 120 x 26 and the glow is cut at
// its edge, give it 140 x 34 at (-10, -4) of the logo slot and it is the page.
//
// The picture is one image at the physical scale, kept per (data generation, scale); a new view of the same generation
// or a repaint at the same scale draws it again and builds nothing.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/DragOut.h"
#include "plugin/ui/Glow.h"

namespace bd::plugin::ui
{

class Logo : public juce::Component,
             public juce::SettableTooltipClient
{
public:
    static constexpr int kW = 120, kH = 26;       // S:33 the wave box
    static constexpr int kPadX = 10, kPadY = 4;   // S:36 the canvas is this much larger on every side
    static constexpr float kOpacity = 0.88f;      // S:36
    static constexpr int kDragPx = 4;             // C12: the mouse moves farther than this and the drag starts

    Logo();
    ~Logo() override;

    // The view the logo shows (null = nothing). The same generation as before keeps the picture.
    void setView (std::shared_ptr<const bd::WaveView> view);
    // The last pitch dot of the root note (Hz). A long sound reads each column with about 1.2 cycles of it around, so the
    // edges are the clean envelope and not the wave's own zigzag (S:1309-1311). 0 = unknown (no widening).
    void setFinalHz (double hz);

    // The preset name and the root note for the file name badoom-<preset>-<note>-<ms>ms-<time>.wav (ms = the played length).
    void setDragName (juce::String preset, juce::String note);
    // The tooltip text now (tests): the drag hint, or "preparing..." while there is no played.
    static juce::String hintText (bool ready);
    // The file written for the drag of this press (a default File = none: no drag yet), and whether the drag was started.
    juce::File dragFile() const { return dragFile_; }
    bool dragStarted() const noexcept { return dragStarted_; }

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    // paint at an explicit physical scale (tests, off-screen); g is in logical units.
    void paintAt (juce::Graphics& g, float scale);

    // How many times the picture was built, and the bytes it holds (tests).
    int builds() const noexcept { return builds_; }
    std::size_t bytesHeld() const noexcept { return token_.bytes(); }

private:
    void build (float scale);
    void prepareFile();
    void refreshHint();

    std::shared_ptr<const bd::WaveView> view_;
    juce::Image image_;
    std::uint64_t imageGen_ = 0;
    int imageScaleMilli_ = 0;
    bool dirty_ = true;
    double finalHz_ = 0;
    int builds_ = 0;
    CacheBytesToken token_;
    juce::String dragPreset_, dragNote_;
    juce::File dragFile_;
    bool dragStarted_ = false;
    std::unique_ptr<juce::TooltipWindow> tipWindow_;   // made at the first mouse enter (the editor has none)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Logo)
};

} // namespace bd::plugin::ui
