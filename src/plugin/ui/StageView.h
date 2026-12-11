// The transparent layer over the wave (PLAN 3.7, B2-E; v3.1 C9 / C10, W5-C; step 5, mockup v11c): the pitch curve over the
// lower half of the wave (with a black underlay), the amp envelope as it is heard (attack, extra dots, the hold node where
// the release starts, the release with its extra points, to exactly 0; no held stretch), its handles (HandleArt) with the
// names attack / hold / release on dark pills, the bands under it (attack, the fall without words, hold, release), the row of
// numbers on top (y 16), the hint line (top left) and the playhead. It also owns the view range: the stage is in the Toph mode
// of StageGeom (mockup v10 `toph` / `low`) and its span is the end of the picture / 0.9 (V = (ts + r) / 0.9), eased in 220 ms. Display only: the editing is StageEditor; the grid and the wave are
// WaveLayer. "S:NNN" = a line of ref-page/synth-fine.html, "part3:NNN" = mockup-src-v2/part3.html. Message thread only;
// every input comes from a setter, nothing here asks the processor.
//
// Frames: the Animator is wanted only while something moves (a view ease, or a playhead on its way); idle = 0 frames.
// Everything but the handles and the playhead is one cached image at the physical scale (freed with the component), so a
// playhead frame is a blit of two thin rectangles.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/kick_params.h"
#include "core/sound_spec.h"
#include "core/ui_math.h"
#include "plugin/PlayInfo.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/HandleArt.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class StageView final : public juce::Component, private Animator::Subscriber
{
public:
    // What a handle of the stage is (C10). index: attack / mid / hold (the node where the release starts) = the index in SoundSpec::amp; bend = the
    // amp index of the left dot of the segment (0 = the attack curve ca, the hold index = the first segment of the release,
    // kRelBendBase + i = the release segment that leaves release point i); release = the hold index; relPoint = the index in
    // SoundSpec::release.pts; pitch = the index in SoundSpec::pitch.
    enum class Kind : std::uint8_t { none, attack, mid, hold, release, bend, pitch, relPoint };
    static constexpr int kRelBendBase = 100;

    struct Handle
    {
        Kind kind = Kind::none;
        int index = -1;
        juce::Point<float> pos;                       // logical px of the stage
        HandleArt::Axis axis = HandleArt::Axis::xy;   // what a drag can move
        HandleArt::Shape shape = HandleArt::Shape::ring;
        float r0 = 3.5f;                              // the radius at rest
    };

    // How each dot looks (S:718): 0 rest, 1 hover, 2 selected, 3 selected + hover (a ring), 4 a ghost "born here".
    // Index = the dot index of the curve (up to 8). endHot = the end line is lit (S:733). ghost = the dot that a click
    // would make (state 4); it is not a dot of the curves.
    struct DotStates
    {
        struct Ghost
        {
            bool on = false, amp = true;
            double t = 0, v = 0;   // ms and the value of its curve (gain or Hz)
            bool operator== (const Ghost&) const = default;
        };

        std::array<std::uint8_t, 8> amp {}, pitch {};
        bool endHot = false;
        Ghost ghost;

        // The handle under the hand or in the hand (W5-C, for StageEditor): drawn with HandleArt in that state; while
        // dragging, `active` is the way it goes now (only those chevrons burn). Wins over amp[] for its dot.
        struct Hot
        {
            Kind kind = Kind::none;
            int index = -1;
            HandleArt::State state = HandleArt::State::rest;
            HandleArt::Axis active = HandleArt::Axis::none;
            bool operator== (const Hot&) const = default;
        };
        Hot env;
        int num = -1;    // the number of the top row that is hot: 0 attack ms, 1 attack %, 2 hold ms, 3 hold %, 4 release ms
        int band = -1;   // the band that is hot: 0 attack, 1 the fall (no words, no hit), 2 hold, 3 release

        bool operator== (const DotStates&) const = default;
    };

    explicit StageView (UiContext&);
    ~StageView() override;

    // The two curves (up to 8 dots each) and the envelope of C2: amp = [{0, 0, ca}, attack, extra.., hold], ampHold =
    // the hold index (-1: the last dot), release.ms / release.c / release.pts = r / cr / the extra points of the release. Pass
    // the spec as it plays (the host values in amp[1], the hold dot and release.ms). Dots past the end of the picture are not
    // drawn. Same values = no work.
    void setCurves (const SoundSpec&);
    // The play style: trigger = a soft mark at the hold point and the trigger words of the hint line (the picture is the same).
    void setTrigger (bool);
    // The length of the sound in ms (legacy parameter): the end line of the trigger style and the end of the playhead.
    // Without an envelope (fewer than 2 amp dots) the view span is length / 0.9 as before.
    void setLength (double ms);
    // The hold point in ms: where the playhead waits while the key is down (S:765-770).
    void setThMs (double ms);
    // What the audio thread played last (PlayInfo.hitMs/upMs are on the clock of nowMs). The playhead runs by the
    // Animator from there on, without asking again. Call it when PlayInfo changes, not per frame.
    void setPlay (const PlayInfo&, double nowMs);
    void setDotStates (const DotStates&);
    // true during a drag: plain strokes without the neon (S:696). B5-A routes StageEditor::onLive here.
    void setLive (bool);
    // L6: the axis grows to v ms at once (no ease, also with reduced motion) while a hold / release drag pushes the right
    // edge (StageEditor); onViewChanged runs. A v not above the span now is ignored. After the drag (setLive false) the
    // axis fits the sound again as usual.
    void growView (double v);
    // The limit a drag has hit (numbers of CurveEdit::Change::limit): which 0 attack time, 1 peak, 2 hold time, 3 hold level,
    // 4 release time (that number of the top row turns green with min / max under it), 5 the edge of the picture (no number to
    // mark); side -1 min, +1 max, 0 none; which -1 clears. Rebuilds the cached picture only when the mark changes.
    void setEnvLimit (int which, int side);
    // A message in the hint line (top left) instead of its resting text; empty = the resting text. Only the hint rectangle is
    // repainted: the cached picture is not rebuilt. The caller times it (3000 ms) and clears it.
    void setHintMessage (const juce::String&);

    const bd::uimath::StageGeom& geom() const noexcept { return geom_; }
    bool easing() const noexcept { return easing_; }
    bool trigger() const noexcept { return trigger_; }

    // ---- the envelope as drawn (StageEditor reads these; all in logical px of the stage) --------------------------
    static constexpr double kOutline = 0.9;   // part2:268: the envelope is drawn at 0.9 of the wave's scale
    // The end of the picture: ts + r (0 without an envelope): the release starts at the hold point. The view span is this / 0.9.
    double picEndMs() const noexcept;
    // Where the sound ends: the end of the release, or the hold point when the hold level is 0 (part2:39; 0 without an envelope).
    double soundEndMs() const noexcept;
    // The level 0..1 the envelope has at t ms of the picture: the dots up to hold, then the release from the hold level through
    // bd::relK (its extra points too: drawn = heard) to exactly 0 with its last 0.5 ms a half cosine; 0 from the end on.
    double envLevelAt (double tMs) const noexcept;
    // The y of an envelope level g (yOfG (g x kOutline)).
    double envY (double g) const noexcept { return geom_.yOfG (g * kOutline); }
    // Every handle as drawn now: amp dots, release, bends, then pitch dots. Empty without curves.
    const std::vector<Handle>& handles() const;
    // The nearest handle within radius of p; on a tie the envelope wins (C9). Kind::none = nothing there.
    Handle handleAt (juce::Point<float> p, float radius) const;
    // Where the five numbers of the top row are (part3:249-262) and the bands under the wave (attack, the fall: no words drawn,
    // its rect is only a hit area kept for the editor, hold, release; part3:211-216).
    std::array<juce::Rectangle<float>, 5> numRects() const;
    std::array<juce::Rectangle<float>, 4> bandRects() const;

    // The view changed: every ease frame (easing = true), then once with false when the final span is set; also once
    // when the view is set without an ease (the first length, reduced motion) and when the size changes.
    std::function<void (const bd::uimath::StageGeom&, bool easing)> onViewChanged;

    // Where the playhead is in ms, null = silent (the page's headT, S:998-1005). Pure. Before the hold point it runs at
    // wall speed; while the key is down in a hold it waits at thMs; after the key is up it goes on from thMs; it ends at
    // the length.
    static std::optional<double> headPosition (const PlayInfo&, double nowMs, double thMs, double lengthMs) noexcept;

    // Tests and the tool.
    const std::vector<juce::Rectangle<int>>& playRepaintsForTest() const noexcept { return playRepaints_; }
    int staticBuildsForTest() const noexcept { return staticBuilds_; }
    std::size_t cacheBytesForTest() const noexcept { return glow_.bytes() + handleGlow_.bytes() + staticToken_.bytes(); }
    bool playWantedForTest() const noexcept { return playWanted_; }
    std::optional<double> headForTest() const noexcept { return head_; }
    static constexpr double kEaseMs = 220.0;   // S:610

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void onFrame (double nowMs) override;
    void stepEase (double nowMs);
    void applyView (double v, bool easing);
    void notifyView (bool easing);
    void rebuildPaths();
    // The parts of rebuildPaths, called in this order (the handles keep their order: envelope, release points, release, bends, pitch).
    void buildPitchPath (bool env, double picEnd);
    void buildAmpPaths (double picEnd);
    void buildEnvHandles();
    void buildNumbers (const juce::Font&);
    void buildBands (const juce::Font&);
    void buildPitchHandles (double picEnd);
    void ensurePaths() const;
    void retarget();
    void setTargetView (double target, bool now = false);
    double targetView() const noexcept;
    void buildStatic (float scale);
    void paintStatic (juce::Graphics&) const;
    void paintHandles (juce::Graphics&) const;
    juce::Rectangle<int> handleRect (const Handle&) const;
    juce::Rectangle<int> hintRect() const;
    void paintHint (juce::Graphics&) const;
    void paintNames (juce::Graphics&) const;
    bool handleHot (const Handle&) const;
    void updatePlay (double playNow);
    double playNowAt (double animNow) const noexcept { return playAnchorPlay_ + (animNow - playAnchorAnim_); }
    void updateWants();

    void paintDot (juce::Graphics&, double x, double y, int state, juce::Colour neon) const;
    void paintPlayhead (juce::Graphics&);
    juce::Rectangle<int> headRect (int x, bool held) const;
    juce::Rectangle<int> dotRect (double x, double y) const;
    double xOfDot (const bd::Dot& d) const { return geom_.xOf (d.t); }
    double yOfDot (const bd::Dot& d, bool amp) const { return amp ? geom_.yOfG (d.v) : geom_.yOfF (d.v); }

    UiContext& ctx_;
    bd::uimath::StageGeom geom_;
    std::vector<bd::Dot> pitch_, amp_;
    int ampHold_ = -1;
    double relMs_ = 100.0, relC_ = -0.3;
    std::vector<bd::RelPt> relPts_;
    int limitNum_ = -1, limitSide_ = 0;   // the number of the top row at its limit and the side (setEnvLimit)
    bool relBelow_ = false;               // the release node stands close to hold: its name goes under it
    juce::String hintMsg_;
    double length_ = 1000.0, thMs_ = 0.0;
    bool haveLength_ = false, live_ = false, trigger_ = false, haveView_ = false, retargetAfterLive_ = false,
         envFitted_ = false;
    DotStates states_;

    // The envelope as drawn (rebuilt with the paths): the dots that play (C2: extra dots outside (ta + 1, ts - 1) are
    // skipped), the hold index, the handles, the words of the numbers and the bands.
    struct EnvDot
    {
        int index;
        double t, g, c;
    };
    std::vector<EnvDot> envDots_;
    int holdIndex_ = -1;
    std::vector<Handle> handles_;
    std::array<juce::Rectangle<float>, 5> numRects_ {};
    std::array<juce::String, 5> numText_ {};
    std::array<juce::Rectangle<float>, 4> bandRects_ {};
    std::array<juce::String, 4> bandName_ {}, bandVal_ {};
    std::array<float, 4> bandX0_ {}, bandX1_ {};
    std::array<bool, 4> bandMute_ {};

    // The view ease
    bool easing_ = false;
    double easeV0_ = 0, easeV1_ = 0, easeStart_ = 0;
    const char easeTag_ = 0, playTag_ = 0;   // the identities of the two wants

    // The curve shapes (one point per logical px, S:630), rebuilt when the dots, the length or the view change
    bool pathsDirty_ = true;
    std::uint64_t gen_ = 0;
    juce::Path pitchPath_, ampPath_, ampMirror_, pitchTail_, ampTail_, ampTailMirror_;
    GlowCache glow_ { 8 };
    mutable GlowCache handleGlow_ { 64 };   // the sprites of HandleArt

    // The baked picture of each envelope handle (physical px, the handle drawn at its exact place): a frame that does not move
    // or change a handle blits it at whole physical pixels instead of drawing its chevrons and glows again (the sprites
    // resample at a fractional place: over a millisecond for the handles of one stage at the scale 2). Per view, message
    // thread only; the entries go with the view and count in the cache bytes.
    struct HandleSprite
    {
        StageView::Kind kind = StageView::Kind::none;
        int index = -1;
        juce::Point<float> pos;
        HandleArt::Axis axis = HandleArt::Axis::xy, active = HandleArt::Axis::none;
        HandleArt::Shape shape = HandleArt::Shape::ring;
        HandleArt::State state = HandleArt::State::rest;
        float r0 = 3.5f;
        std::uint32_t argb = 0;
        int scaleMilli = 0;
        juce::Image image;
        juce::Point<int> origin;   // physical px
        CacheBytesToken token;
    };
    mutable std::vector<HandleSprite> sprites_;

    // The cached picture of everything but the handles, the ghost and the playhead (physical px).
    juce::Image static_;
    CacheBytesToken staticToken_;
    std::uint64_t staticKey_ = ~0ull;
    int staticScaleMilli_ = 0, staticBuilds_ = 0;

    // The playhead
    PlayInfo play_;
    double playAnchorPlay_ = 0, playAnchorAnim_ = 0;
    std::optional<double> head_;
    int headX_ = 0;
    bool headHeld_ = false, playWanted_ = false;
    std::vector<juce::Rectangle<int>> playRepaints_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StageView)
};

} // namespace bd::plugin::ui
