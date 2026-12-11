// CurveEdit (PLAN v3.1 C2, C9, C10): every editing rule of the stage as a pure model. No component, no painting, no timers:
// the stage editor feeds it mouse and key events in stage coordinates and applies the Change it returns (the attack, the
// hold and the release time through the env* parameters, the extra dots, the bends, ca and cr through setCurves; one
// gesture = one step). The geometry is bd::uimath::StageGeom (set it with setGeom). Message thread only.
//
// The amp envelope (v11c, core/env_fit.h): amp = [{0, 0, ca}, attack {ta, ga, c}, 0..5 extra dots {t, g, c}, hold {th, gh, 0}],
// the hold is always the last dot (the release starts there: no held stretch), the release is relMs (0.5..4000) with the bend
// relC (cr) and optional extra points relPts {u, k, c} on its slope (core/release_curve.h). Three handles always stay
// (attack xy, hold xy, release x); extra points (6 in all, 5 on the fall) come and go by double-click (and Del) on the fall
// and on the release; the bends sit in the middle of the segments (0 -> attack = ca, every dot to the next, hold -> end of the
// release = cr, then the release points). The envelope is drawn at 0.9 of the wave's scale (kOutline, as StageView). The
// pitch dots are free as before, in the pitch zone FT..FB of the geometry.
// Hit priority (C9): the nearest handle (envelope or pitch) within reach, on a tie the envelope.
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include <juce_graphics/juce_graphics.h>

#include "core/env_fit.h"
#include "core/kick_params.h"
#include "core/release_curve.h"
#include "core/sound_spec.h"
#include "core/ui_math.h"

namespace bd::plugin::ui
{

class CurveEdit
{
public:
    // S:309-311.
    static constexpr int kMaxDots = 8;
    static constexpr double kGapMs = 0.5;
    static constexpr double kLenMax = 3000;
    // Hit radii and zones of the page (S:1017-1041).
    static constexpr double kDotRadius = 11, kBendReach = 7;

    // v4 envelope (PLAN C2, part3.html:164-354). Reaches of the mockup's envHit: a handle 12 px, a bend 9 px, the line 8 px.
    static constexpr double kOutline = 0.9;
    static constexpr double kHandleReach = 12, kEnvBendReach = 9, kLineReach = 8;
    static constexpr double kEnvGapMs = bd::kEnvGap;             // between neighbouring envelope dots (core env_fit.h)
    // C2: an extra dot plays (and is shown) only strictly inside (ta + 1, ts - 1); ta the attack time, ts the hold time.
    static constexpr bool extraPlays (double t, double ta, double ts) noexcept { return t > ta + kEnvGapMs && t < ts - kEnvGapMs; }
    static constexpr double kAttackMin = 0.5, kAttackMax = 2000, kAttackLevelMin = 0.01;
    // L6 (owner 2026-12-10): an edit keeps the whole sound (hold + release, picEndMs) within kSoundMax and the hold within
    // kHoldMax (the engine renders up to 3000 ms); a value that is already past them (an old project) is not pulled back, it
    // only may not grow.
    static constexpr double kSoundMax = 4000, kHoldMax = 3000, kRelMin = 0.5, kRelEnvMax = 4000;
    static constexpr int kMaxExtra = bd::kEnvMaxExtra;           // extra points in all: the fall plus the release slope (6)
    static constexpr int kMaxFall = bd::kEnvMid;                 // extra dots between the attack and the hold (5)
    static constexpr const char* kPermMsg = "attack, hold and release always stay";
    // v11c (part3 PUSH): px a drag has to push past a limit before the limit is named; the words of the sound limit
    static constexpr double kPushPx = 6;
    static constexpr const char* kHoldMsg = "hold cannot go above 3000 ms";
    static constexpr const char* kSoundMsg = "the sound cannot be longer than 4 s";
    static constexpr const char* kExtraMsg = "up to 6 extra points";
    static constexpr const char* kFallMsg = "up to 5 points before hold";

    enum class Env { amp, pitch };
    struct Mods { bool shift = false, alt = false; };

    // What is under the pointer. index: the dot (amp / pitch array), for bend the segment start (the dot a, b = a + 1).
    // v11c: dot amp 1 = attack, 1 < i < n - 1 = an extra dot, n - 1 = hold; rHandle = the release; rPoint = an extra point on
    // the release slope (index into State::relPts); bend amp: index 0 = ca, 1..n-2 = the segment from that dot, n - 1 = cr (the
    // first segment of the release), n + i = the segment that leaves release point i; line = on the envelope between the
    // attack and the hold (t = where: a double-click adds a dot there); rLine = on the release slope (u = its share of the
    // release time, t the time: a double-click adds a release point there); empty = the pitch zone off its line (a
    // double-click adds a pitch dot).
    struct Hit
    {
        enum class Kind { none, dot, bend, rHandle, empty, line, rLine, rPoint };
        Kind kind = Kind::none;
        Env env = Env::amp;
        int index = -1;
        bool direct = false;   // dot: the pointer is on the dot itself (else it is near it, on the wave)
        double t = 0;          // line / rLine / empty: the time under the pointer
        double u = 0;          // rLine: the share of the release time 0..1
        bool operator== (const Hit&) const = default;
    };

    // Everything the model edits. Dots are the original ones (see above).
    struct State
    {
        std::vector<Dot> pitch, amp;
        int hold = -1;               // v4: always the last amp dot (the hold); setState sets it
        double relC = -0.3;          // release shape -1..1 (v4: cr; with relPts: the bend of the first segment)
        std::vector<bd::RelPt> relPts;   // v11c: extra points on the release slope (normalised, up to kRelMaxPts)
        double relMs = 100;          // v4: the release time 0.5..4000 (envReleaseMs)
        double length = 1200;        // carried along with the spec (StageEditor sets it), never edited here
        bool operator== (const State&) const = default;
    };

    // The edge a drag pushes against (shared with StageView::setEnvLimit): which 0 attack time, 1 peak, 2 hold time, 3 hold
    // level, 4 release time; side -1 the minimum, +1 the maximum; -1 / 0 = none. text: the words for the hint line (set only
    // after the pointer is kPushPx past the limit). The right edge of the axis is no limit (L6): pushingEdge() says the hand is
    // past it, StageEditor grows the axis and the node follows.
    struct EnvLimit
    {
        int which = -1;
        int side = 0;
        std::string text;
        bool operator== (const EnvLimit&) const = default;
    };

    // The result of an event. changed false: nothing to apply (message may still say why). The arrays and hold / relC are
    // always the full current ones; relMs and the env* numbers are set only when this call changed them.
    struct Change
    {
        bool changed = false;
        std::vector<Dot> pitch, amp;
        int hold = -1;
        double relC = -0.3;
        std::vector<bd::RelPt> relPts;   // the full current release points
        std::optional<double> relMs;
        std::string message;   // e.g. "the first dot stays", "8 dots max": show for about a second
        // v4: the env* parameters this call changed (amp[1] / amp.back() hold the same numbers; relMs above is envReleaseMs).
        std::optional<double> attackMs, attackLevel, holdMs, holdLevel;
        // v4: the curves part changed (pitch, the extra dots, a bend, ca, cr, the release points): setCurves.
        bool curves = false;
        // v11c: the limit a drag bites into on this call (which -1: none). Set by drag() only.
        EnvLimit limit;
    };

    enum class Key { left, right, up, down, del };
    struct Selection { Env env; int index; };   // amp / pitch dots only (a release point is not selected: Del acts on the hover)

    CurveEdit();

    // ---- state in
    void setGeom (const bd::uimath::StageGeom&);
    void setThMs (double ms);      // the hold point of the take (the R anchor without an S mark)
    void setSnap (bool on) { snap_ = on; }
    bool snap() const noexcept { return snap_; }
    // The play style of the stage: false = note, true = trigger (no hold). The picture is the same: the release starts at the
    // hold (v11c, no held stretch).
    void setTrigger (bool on) { trigger_ = on; }
    bool trigger() const noexcept { return trigger_; }
    // Ignored while a gesture runs (Esc must restore the start). Needs 2..8 dots in both arrays, else ignored.
    void setState (const State&);
    void setFrom (const SoundSpec&);   // dots, hold, release (ms, c, pts) and length of the spec
    const State& state() const noexcept { return s_; }

    // ---- what is shown
    const std::vector<Dot>& shownAmp() const noexcept { return dAmp_; }
    bool visible (Env, int index) const noexcept;          // false: past the end (not shown, untouchable)
    double ampAt (double t) const;                         // the shown curves (S:475-482, 1137-1138)
    double pitchAt (double t) const;
    std::optional<Selection> selection() const noexcept { return sel_; }
    bool dragging() const noexcept { return g_.active; }
    double holdMs() const;                                 // the hold time (v4: the hold is the last amp dot)

    // ---- envelope geometry (the same numbers StageView draws)
    double picEndMs() const;                               // hold + relMs: where the release ends
    double envY (double g) const { return geom_.yOfG (g * kOutline); }
    // Where the handle of a dot is drawn: amp at envY, pitch at yOfF. index out of range = (0, 0).
    juce::Point<double> dotPos (Env, int index) const;
    // The middle of a bend (Hit bend index as above); nullopt: the segment is too short or too flat to bend (part3:185).
    std::optional<juce::Point<double>> bendPos (Env, int index) const;
    bool permanent (Env e, int index) const;               // amp attack / hold (the release is the rHandle)
    int extraCount() const noexcept { return std::max (0, int (s_.amp.size()) - 3); }          // extra dots on the fall
    int relCount() const noexcept { return int (s_.relPts.size()); }                           // extra points on the release
    int extraAll() const noexcept { return extraCount() + relCount(); }                        // both (capped at kMaxExtra)

    // R handle geometry (what B3-D draws and the hit test uses).
    juce::Point<double> rHandlePos() const;                // (x of hold + r, the zero line)
    juce::Point<double> relPtPos (int i) const;            // the handle of release point i (index out of range = (0, 0))
    double relLevelAt (double u) const;                    // the level on the release slope at share u (hold level x relK)
    double rXOf (double relMs) const;                      // unclamped x of the node for a release time
    double relMsOfX (double x) const;                      // inverse, clamped to 0.5..4000

    // ---- pointer
    Hit hitTest (juce::Point<float> p, Mods m) const;
    // Press: selects the dot under the pointer and starts a gesture on a dot, the release or a bend (not on the line).
    Change press (juce::Point<float> p, Mods m);
    Change drag (juce::Point<float> p, Mods m);
    // The same drag again without a hand move (the axis grew under a still hand: the node follows the edge).
    Change follow();
    // L6: the hold time or the release is dragged past the right edge of the axis (0.98 of the view) and the sound limit is
    // further out: the caller grows the axis (setGeom keeps the node under the hand) and calls follow().
    bool pushingEdge() const noexcept { return g_.active && g_.edge; }
    // True: the gesture changed something (one history step).
    bool release();
    // Esc: back to the state at the press, exactly.
    Change cancel();
    Change doubleClick (juce::Point<float> p, Mods m);
    // Del / Backspace on the handle under the pointer (part3 keydown): an extra dot or a release point goes, the three
    // permanent ones answer kPermMsg; a pitch dot goes as removeDot. Nothing there: no change.
    Change deleteAt (juce::Point<float> p);

    // ---- keys and menu actions
    Change key (Key k, Mods m);
    Change removeDot (Env, int index);             // amp: only an extra dot (envRemove), else kPermMsg
    // Insert on the curve (the shape stays). amp: an extra dot by envInsert (6 extra in all, 5 on the fall, else kExtraMsg /
    // kFallMsg); pitch: also after the last dot. v: the value of the new dot (nullopt = on the curve).
    Change insertAt (Env, double tMs, std::optional<double> v = std::nullopt);
    // A release point at share u of the release time (relInsert: the line stays). Refused at the cap or too close: kExtraMsg.
    Change insertRelAt (double u);
    Change removeRelPt (int index);                // relRemove: the two bends add up

    // ---- text
    // Readout at the cursor (S:715, 788-798): 't ms   dB', 't ms   Hz   note', 'bend +12', 'R 120 ms', ...; empty = none.
    std::string readout (juce::Point<float> p, Mods m) const;
    static std::string fmtMs (double t);
    static std::string fmtDb (double g);
    static std::string fmtHz (double f);
    static std::string noteOf (double f);
    static double snapHz (double f);               // S:551

private:
    struct Gesture
    {
        bool active = false;
        Hit hit;
        int index = -1;               // the dragged dot
        juce::Point<float> last;
        double ax = 0, ay = 0;        // accumulated pointer travel (Shift scaled), up is positive for ay
        bool moved = false, prepared = false;
        double t0 = 0, v0 = 0, c0 = 0, rel0 = 0, relC0 = 0;
        double slackS = 0, slackR = 0;   // v4: the hold time / release stop at 0.98 of the axis (StageEditor grows it, L6)
        bool edge = false;            // L6: the last drag pushed past slackS / slackR (and the sound limit is further out)
        Mods mods;                    // the keys of the last drag (follow)
        State start;                  // for Esc
    };

    struct Span { double lo, hi; };
    Span ampTLim (int i) const;   // the time range of amp dot i between its shown neighbours
    int prevShown (int i) const;
    int nextShown (int i) const;
    Change envBendDrag (Gesture& d);
    // The segment behind an amp bend index (Hit bend index): its ends in ms / level and its bend; nullopt: no such segment.
    struct SegGeom { double t0, g0, t1, g1, c; };
    std::optional<SegGeom> ampSeg (int index) const;
    double bendOf (int index) const;               // the bend of that segment
    void setBend (int index, double c);

    void refresh();
    void setSlack();                               // slackS / slackR of the gesture from its start and the axis now
    int insertDot (Env, double t, std::optional<double> v);
    bool canDelete (Env, int index) const;
    int segAt (const std::vector<Dot>&, double t) const;
    Change make (const State& before, std::string message = {}) const;
    Change applyDrag (Mods m, EnvLimit& lim);
    std::vector<Dot>& dotsOf (Env e) { return e == Env::amp ? s_.amp : s_.pitch; }
    const std::vector<Dot>& shownOf (Env e) const { return e == Env::amp ? dAmp_ : dPitch_; }

    bd::uimath::StageGeom geom_;
    double thMs_ = 0;
    bool snap_ = false;
    bool trigger_ = false;
    State s_;
    std::vector<Dot> dPitch_, dAmp_;
    SoundSpec scratch_;
    std::optional<Selection> sel_;
    Gesture g_;
};

}  // namespace bd::plugin::ui
