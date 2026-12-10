// The stage background under StageView (PLAN 3.7): the time / pitch grid and the wave of the REAL sound (WaveView from
// the worker) drawn like the page (ref-page/synth-fine.html, "S:NNN" = its line). Everything is cached as images at the
// physical scale, so a frame costs a few blits: nothing is stroked, blurred or laid out while the stage is idle or shaken.
// No mouse. Message thread only. Local coordinates = the stage rect of the editor. The geometry comes from StageView
// (onViewChanged): the Toph stage (v3.1 C9, mockup v10, 1240 x 394): the grid is the mockup's (part3:41-50), the wave is
// WaveView::played (C6: one press of the root key as heard, note or trigger) with the line thinner when the picture is wide,
// and nothing cuts it (the picture ends where the sound ends).
//
//  - grid: two one-byte-per-pixel masks (the greys of the page are stored as alpha and drawn white over the black stage):
//    "frame" (axes, pitch lines and words, the unit; independent of the view range) and "time" (time lines, ticks, the
//    words of the time axis and the end mark). S:604, 647-668.
//  - wave: one premultiplied ARGB image of the wave band (the clip rectangle of the page, S:696): body from the min / max
//    levels of the WaveView (bins of at most 0.5 physical px) or the raw polyline when zoomed in, three neon layers baked
//    once (GlowCache::bake, kWaveRecipe, S:695-699) and the hot overlay from heatMs (S:1937-1978, simplified: three heat
//    steps and the white plates, no tear / rattle) added into the same image.
//  - live (a hand drags): only the core stroke from the levels, no glow; the glow image is freed and rebuilt after.
//  - easing: the images of the old view range are drawn stretched, nothing is rebuilt per frame; one rebuild after
//    setGeom (..., false).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/ui_math.h"
#include "core/wave_view.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class WaveLayer final : public juce::Component
{
public:
    explicit WaveLayer (UiContext&);
    ~WaveLayer() override;

    // The sound of the take (nullptr = none, frees the wave images). A new view (another object or generation)
    // rebuilds the wave image on the next paint.
    void setView (std::shared_ptr<const bd::WaveView> view);
    // The stage geometry (bounds and view range). easing = true while the view range moves: the old images are
    // stretched to it, no rebuild; the call with easing = false rebuilds what changed.
    void setGeom (const bd::uimath::StageGeom& geom, bool easing);
    // The sound length (the page L(): the mark of the end and the cut of the wave); ms <= 0 = the length of the view.
    void setLength (double ms);
    // A drag is on: the wave is the core stroke only.
    void setLive (bool live);
    // Shifts the wave image only (logical px), the grid stays. Repaints the stage.
    void setShake (float dx, float dy);

    void paint (juce::Graphics&) override;
    // paint at an explicit physical scale (tests, off-screen)
    void paintAt (juce::Graphics&, float scale);

    // For tests and the bench: how many times the wave / core image and the grid masks were built, and the bytes held.
    int waveBuilds() const noexcept { return waveBuilds_; }
    int gridBuilds() const noexcept { return gridBuilds_; }
    std::size_t bytesHeld() const noexcept;
    std::size_t gridBytes() const noexcept;
    std::size_t waveBytes() const noexcept;
    bool live() const noexcept { return live_; }
    // The x (logical px) of the last point of the wave line of the last build, -1 = none (tests: the end of the picture).
    double lastWaveXForTest() const noexcept { return lastWaveX_; }
    // The Hz of the pitch words of the last Toph grid, bottom to top (tests: the 11 px rule).
    const std::vector<double>& pitchLabelsForTest() const noexcept { return labelsForTest_; }
    // The thinness of the wave line in the Toph mode (C9): clamp (px per ms / 0.8, 0.45, 1).
    static double thicknessOf (const bd::uimath::StageGeom&) noexcept;

private:
    struct GeomKey
    {
        double W = 0, H = 0, PL = 0, PR = 0, PT = 0, PB = 0, WB = 0, ST = 0, V = 0;
        bool sameFrame (const GeomKey& o) const noexcept;   // everything but the view range
        bool operator== (const GeomKey& o) const noexcept;
    };

    struct Mask
    {
        juce::Image image;             // SingleChannel
        juce::Point<int> origin;       // physical px
        GeomKey geom;
        int scaleMilli = 0;
        CacheBytesToken token;
        void reset() noexcept { image = juce::Image(); token.set (0); }
    };

    struct Pic
    {
        juce::Image image;             // premultiplied ARGB
        juce::Point<int> origin;       // physical px
        GeomKey geom;
        const bd::WaveView* view = nullptr;
        std::uint64_t generation = 0;
        int scaleMilli = 0;
        bool built = false;            // built for this key (the image stays invalid for a silent view)
        CacheBytesToken token;
        void reset() noexcept { image = juce::Image(); view = nullptr; built = false; token.set (0); }
    };

    GeomKey keyOf (const bd::uimath::StageGeom&) const noexcept;
    bool geomUsable() const noexcept;
    juce::Rectangle<float> waveClip() const noexcept;

    void buildFrame (float scale);
    void buildTime (float scale);
    void buildPic (Pic& out, float scale, bool core);
    bool picFits (const Pic&, float scale) const noexcept;   // same view, frame and scale; the view range may differ

    void drawMask (juce::Graphics&, const Mask&, double stretch) const;
    void drawPic (juce::Graphics&, const Pic&, double stretch, float scale) const;

    [[maybe_unused]] UiContext& ctx_;
    std::shared_ptr<const bd::WaveView> view_;
    bd::uimath::StageGeom geom_;
    bool haveGeom_ = false, easing_ = false, live_ = false;
    double lengthMs_ = 0;
    float shakeX_ = 0, shakeY_ = 0;

    Mask frame_, time_;
    Pic wave_, core_;
    int waveBuilds_ = 0, gridBuilds_ = 0;
    double lastWaveX_ = -1.0;
    std::vector<double> labelsForTest_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveLayer)
};

} // namespace bd::plugin::ui
