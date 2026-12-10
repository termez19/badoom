// The effects layer of the stage (PLAN v3.1 section 1, mockup v10 part5i-fx.html STAGEFX): sparks off the edge of the wave
// where the dirt bites, and the shake of the wave for as long as a dirty sound plays. No analysis of a "knock" any more.
//
//  - shake: px = max (6 x amount x (0.35 + 0.65 x loud), 6 x amount x exp (-(now - kick) / 90)) (part5i:27-32), the same for
//    all six characters. loud = WaveView::loudMs at the playhead, counted only while the sound plays and above 0.01; kick =
//    the last hit, or the last change of the amount while a hand drags the dirt. Below 0.3 px none; dirt 0 or reduced
//    motion: none. A seeded random offset of the wave blit; shakeOffset() / onShake hand it to the editor (WaveLayer).
//  - sparks: the stage is cut in bands of 3 logical px (built on setView / setGeom / setLength, never per frame): bite
//    bB = 0.2 h + 0.55 h^2 (h = the mean WaveView::heatMs of the band), the upper and lower edge of the wave (topMs / botMs
//    of played) and which edge got it (WaveView::biteUpMs). While it sounds they are born from the last 60 ms behind the
//    playhead at 420 x 1.6 / s x min (1.5, sparks) x (0.25 + 0.75 amount) x bite (x (1 + 2 strobe) for 70 ms after a hit);
//    without sound, after a change or while the dirt is dragged, 140 x A x 1.6 / s over the whole picture (part5i:54-76).
//    Half are strokes (gravity 900 px/s2, friction 1.5 / s on x; white, then light dirt, then dirt), half fine dust of
//    1-2 px drifting off the edge (no glints, no crosses). SNARL doubles the strokes; EMBER adds slow embers going up.
//    Nothing is born in a band where the dirt does not bite. 420 at most, kept in one fixed array.
//  - frames: the Animator is wanted only while a particle lives, a dirty sound plays, sparks can still be born (a change,
//    a drag) or the shake is at least 0.3 px. Idle = 0 frames. Only the union of the particle rectangles is repainted.
//  - the random numbers come from one seeded generator (setSeed), the time from the Animator clock: same seed and same
//    calls give the same frames.
// Transparent, no mouse, message thread only. Local coordinates = the stage canvas (like StageView). The geometry may be
// the Toph stage (mockup v10); the samples are drawn as they are, as WaveLayer does.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/dirt_params.h"
#include "core/ui_math.h"
#include "core/wave_view.h"
#include "plugin/PlayInfo.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

inline constexpr int kMaxDust = 420;           // part5i:8 CAP (v9.1: more dust, the cap up from 260)
inline constexpr float kShakeFloorPx = 0.3f;   // part5i:31: below this nothing shakes
inline constexpr float kShakeMaxPx = 6.0f;     // part5i:30: 6 px x amount at full loudness
inline constexpr double kShakeTauMs = 90.0;    // part5i:29: the kick of a hit or a drag
inline constexpr float kSparkBandPx = 3.0f;    // part5i:8 BW: the bands of the bite map

// The numbers of STY (part5i:9-11) the layer needs for a character: sparks (rate), strobe (the boost right after a hit),
// embers (slow embers going up), split (above 0.5 the strokes are double).
struct FxStyle { float sparks = 1.0f, strobe = 0.0f, embers = 0.0f, split = 0.0f; };
FxStyle fxStyleOf (bd::dirt::Character) noexcept;

class FxLayer final : public juce::Component, private Animator::Subscriber
{
public:
    enum class Kind : std::uint8_t { spark = 0, ember = 1, dust = 3 };   // the k of part5i (2, the glint, is gone)

    // One particle. x, y are logical px of the stage and move by its speed; `ms` is the millisecond of the take under the
    // place it was born, `up` whether it left the upper edge.
    struct Dust
    {
        float x = 0, y = 0, vx = 0, vy = 0;   // px, px / s
        float age = 0, life = 1;              // seconds
        std::int32_t ms = 0;
        Kind kind = Kind::spark;
        std::uint8_t size = 0;                // dust: 0 = 1.2 px, 1 = 2 px
        std::uint8_t up = 0;
        std::uint8_t pad = 0;                 // no padding bytes: two runs compare with memcmp
    };

    explicit FxLayer (UiContext&);
    ~FxLayer() override;

    // ---- inputs (all optional, all cheap; call them when the thing changes, never per frame) ----------------------
    // The sound of the take (nullptr = none: nothing is born). Particles already alive fly on where they are.
    void setView (std::shared_ptr<const bd::WaveView> view);
    // The stage geometry; particles alive move with it (x by time, y by amplitude), so a view ease does not kill them.
    void setGeom (const bd::uimath::StageGeom& geom, bool easing);
    // The sound length of the spec. The stage ignores it (the picture is the
    // played sound, its end is WaveView::playedEndMs). ms <= 0 = the length of the view.
    void setLength (double ms);
    // amount 0..1, 0 = dirt off (no sparks, no shake). A change of the amount while a hand drags the dirt kicks the shake.
    void setDirt (double amount, bd::dirt::Character character);
    // A new PlayInfo from the processor (hitMs / upMs on the clock of Animator::nowMs()). A new `hits` kicks the shake.
    void onHit (const PlayInfo&);
    // Where the playhead is now, in ms of the take; < 0 = no playhead. The layer moves it on by itself (1 ms per ms) until
    // the next call, waits at the hold point while the key is down, and stops past the end of the sound.
    void setPlayhead (double ms);
    // A change was made (an edit or a preset): the picture breathes for 520 ms, 140 x 1.6 x A x mean bite (S:1979-1984).
    void setSettle();
    // A hand drags the dirt: A = 0.8 for as long as it is on (part5i:63, fxLite of the first design).
    void setDragLite (bool on);
    // Restarts the random generator: the same seed and the same calls give the same particles and the same shake.
    void setSeed (std::uint32_t seed);

    // ---- shake ---------------------------------------------------------------------------------------------------
    // The amplitude in logical px at nowMs (0 below kShakeFloorPx, with dirt 0, with reduced motion, or with no sound and
    // no kick).
    float shakePx (double nowMs) const noexcept;
    // A seeded random offset of that amplitude at nowMs (each axis uniform in -px..px, whole physical px). Draws two numbers
    // when the amplitude is not 0. The editor passes it to WaveLayer::setShake; onShake does it every frame.
    juce::Point<float> shakeOffset (double nowMs);
    // Called on each frame with the offset of the wave (and once with 0, 0 when the shake has died).
    std::function<void (float dx, float dy)> onShake;

    void paint (juce::Graphics&) override;
    // paint at an explicit physical scale (tests, off-screen); g is in logical px of the stage
    void paintAt (juce::Graphics&, float scale);

    // ---- for tests and the bench ---------------------------------------------------------------------------------
    int dustCount() const noexcept { return count_; }
    const Dust* dust() const noexcept { return dust_.data(); }
    long spawnedForTest() const noexcept { return spawned_; }
    // The clock time of the last brightness dip (at most 3 in any second).
    double lastFlashMs() const noexcept { return lastFlashMs_; }
    // The brightness factor now: 1 - 0.2 * dip, never below 0.8 (S:2043-2044).
    float flashFactor (double nowMs) const noexcept;
    bool wantsFrames() const noexcept { return wanted_; }
    // The rectangle the next repaint would take (union of the particles, tails included), empty when none.
    juce::Rectangle<int> dustBoundsForTest() const;
    // The playhead in ms at nowMs, or < 0 (tests).
    double playheadAt (double nowMs) const noexcept;
    // The loudness 0..1 the shake reads at a playhead of ms (WaveView::loudMs; 0 without a view).
    float loudAt (double ms) const noexcept;
    // The bite map: how many bands, and the bite of band b (0 outside).
    int bandCountForTest() const noexcept { return nb_; }
    float bandBiteForTest (int b) const noexcept { return b >= 0 && b < nb_ ? bB_[static_cast<std::size_t> (b)] : 0.0f; }

private:
    void onFrame (double nowMs) override;
    void step (double nowMs);
    int pickBand (int at, int back);
    int pickEmberBand (int at);
    void push (const Dust& d);
    float rnd() noexcept { return static_cast<float> (rng_() >> 8) * (1.0f / 16777216.0f); }

    double settleAmp (double nowMs) const noexcept;   // S:1979-1984 without the playing case
    double soundEndMs() const noexcept;
    bool canSpawn() const noexcept;
    bool sounding (double nowMs) const noexcept;
    bool wantsNow (double nowMs) const noexcept;
    void updateWants (double nowMs);
    int binCount() const noexcept;
    void rebuildView();
    void rebuildBands();
    int bandOf (double ms) const noexcept;
    void addDirtyOf (const Dust& p) noexcept;
    void flushDirty();
    void remap (const bd::uimath::StageGeom& from, const bd::uimath::StageGeom& to) noexcept;
    float yOfSample (float v) const noexcept;
    void clearDust();

    UiContext& ctx_;
    std::shared_ptr<const bd::WaveView> view_;
    bd::uimath::StageGeom geom_;
    bool haveGeom_ = false;
    double lengthMs_ = 0;
    float yScale_ = 1.0f;   // px per unit of sample value (fit of the wave included)

    // the bite map, one entry per band of kSparkBandPx (part5i bite())
    int nb_ = 0;
    std::vector<float> bH_, bB_, bY_, bY2_, bU_;
    double bm_ = 0, hm_ = 0;   // mean bite, mean heat

    double amount_ = 0;
    FxStyle style_;
    PlayInfo play_;
    bool havePlay_ = false;
    bool hitSeen_ = false;
    std::uint32_t lastHits_ = 0;
    double hitMs_ = 0;
    bool kickSeen_ = false;
    double kickMs_ = 0;
    double headMs_ = -1, headAnchorMs_ = 0;
    bool dragLite_ = false;
    double settleT0_ = 0, settleDur_ = 520.0;
    bool settling_ = false;

    std::mt19937 rng_ { 1u };
    std::array<Dust, kMaxDust> dust_ {};
    int count_ = 0;
    long spawned_ = 0;
    double emRate_ = 0, emAcc_ = 0, emEmber_ = 0;
    double lastFrameMs_ = 0;
    bool haveLast_ = false;
    double lastFlashMs_ = -1.0e9;

    bool wanted_ = false;
    bool shakeLive_ = false;
    float shX_ = 0, shY_ = 0;
    float lastScale_ = 1.0f;

    juce::Rectangle<float> dirty_;
    bool haveDirty_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxLayer)
};

} // namespace bd::plugin::ui
