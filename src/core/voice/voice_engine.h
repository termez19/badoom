// VoiceEngine: the real-time mono voice that plays NoteTakes like the page (PLAN section 6, source
// synth-dirt.html:607-729). Pure C++20, no JUCE. Everything is allocated in prepare(); the note calls and
// process() allocate nothing, take no locks, throw nothing.
//
// Threading: every method is for the audio thread (the host calls prepare() before it starts processing).
// Takes come from a TakeSource, each one is released again when its voice dies. Call setSource (nullptr) or
// reset() before the source is destroyed.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <vector>

#include "core/release_curve.h"
#include "core/sound_spec.h"  // GlideMode, PlayStyle
#include "core/take.h"
#include "core/take_source.h"
#include "core/voice/glide.h"
#include "core/voice/resampler.h"

namespace bd {

// GlideMode and PlayStyle live in core/sound_spec.h (one definition for the spec and the engine).
// PlayStyle note: the page's keys (PLAN section 6). trigger: the key sets the pitch (semi = key - kRootNote) and the o
// take always plays whole to its end, note-off ignored, no hold loop; glide slides the start pitch of a new hit (always:
// from the last voice's pitch; legato: only while the previous hit still sounds; off: none). Owner 2026-12-06.

class VoiceEngine {
public:
    static constexpr int kEventCapacity = 512;
    static constexpr int kKeyCapacity = 128;
    static constexpr int kRootNote = 33;   // midi note of semi 0 (A1)
    // Cut voices that fade at the same time (fast repeats). A hit that would leave no free slot for its own cut later is
    // skipped (more than kFadeCount - 1 cuts inside 5 ms): a skipped hit is silent, a dropped fade would be a click.
    static constexpr int kFadeCount = 8;

    VoiceEngine() = default;
    VoiceEngine (const VoiceEngine&) = delete;
    VoiceEngine& operator= (const VoiceEngine&) = delete;

    // Allocates (the interpolation table) and resets: voices and queued events are dropped.
    void prepare (double hostSr, int maxBlock);
    // Releases every take, forgets keys and events.
    void reset() noexcept;

    // The old source gets its takes back first. nullptr = silence.
    void setSource (TakeSource* source) noexcept;
    void setGlide (GlideMode mode, double ms) noexcept;
    void setPlayStyle (PlayStyle style) noexcept;
    // The release of a note-style voice, latched per voice at key up. timeMode false (default): the take's own release curve,
    // as always. timeMode true: the classic release, the voice fades over max (ms, 0.5) ms with gain 1 - curveY (u, c), also
    // before the hold point (no tap); the last 0.5 ms (all of it when it is 0.5 ms) is also a half cosine to exactly 0.
    // Plain values, no allocation. A trigger voice ignores it unless setTriggerRelease (true). Plan 3.3, plan C3.
    void setRelease (bool timeMode, double ms, double c) noexcept;
    // The same with extra points on the time release (release_curve.h): the gain is relK (u, c, p, n) instead of
    // 1 - curveY (u, c), c being the bend of the first segment. The points are copied into a fixed array and normalised
    // (relNormalize, at most kRelMaxPts), no allocation; n 0 (or p null) = the 3-argument form, bit for bit.
    void setRelease (bool timeMode, double ms, double c, const RelPt* p, int n) noexcept;
    // Trigger style only, latched per hit. false (default): the o take plays whole, as always (CLI, tests). true: each hit is
    // a note that goes up at the hold point (the sustain dot): from there the time release of setRelease (its ms and c,
    // whatever the mode) fades the whole output to 0, the hold loop sings under it. Note-off is still ignored. Plan C3.
    void setTriggerRelease (bool on) noexcept { triggerRelease_ = on; }
    // The master ceiling as a linear peak (default: none). The 5 ms fade of a cut voice is turned down just enough that
    // fade + new hit stays under it (the new hit is never touched). The turn-down is itself an end: it comes in as a 0.5 ms
    // half cosine, planned ahead so it is done before the sum gets there (plan C3). Only a new hit without a 0.5 ms entry
    // (it is at full level within a few samples) gets there sooner: then the tail goes down faster, but never steeper than
    // that hit's own onset, so the ceiling still holds (X1, coordinator 2026-12-08). Set it every block, before process().
    // Owner 2026-12-06.
    void setCeiling (double linear) noexcept { ceiling_ = linear > 0.0 ? linear : std::numeric_limits<double>::infinity(); }

    // Events are queued and applied at their sample offset inside the next process() block (offset is
    // clamped to the block). A full queue drops the event and counts it.
    void noteOn (int midi, int offset) noexcept;
    void noteOff (int midi, int offset) noexcept;
    void allNotesOff (int offset) noexcept;   // CC123: as every key going up
    void allSoundOff (int offset) noexcept;   // CC120: kill all (5 ms half-cosine fade)

    // Overwrites outL[0..n) and outR[0..n). A mono take (oR/hR empty) costs one read per sample and gives R == L.
    void process (float* outL, float* outR, int n) noexcept;
    // Overwrites outMono[0..n) with 0.5 * (L + R) per sample (for a mono take exactly L).
    void process (float* outMono, int n) noexcept;

    // A voice sounds, or events are waiting for the next block.
    bool active() const noexcept;
    int droppedEvents() const noexcept { return dropped_.load (std::memory_order_relaxed); }

private:
    enum class EventType : uint8_t { noteOn, noteOff, allNotesOff, allSoundOff };
    struct Event {
        EventType type = EventType::noteOn;
        int midi = 0;
        int offset = 0;
    };
    enum class State : uint8_t { tap, held, rel };

    struct Voice {
        bool active = false;      // owns a take and sounds
        bool known = false;       // gl and baseSemi describe a pitch ('always' starts from it, also after death)
        bool fading = false;      // the 5 ms kill fade runs (a slot of fades_)
        State state = State::tap;
        const NoteTake* take = nullptr;
        double rateCorr = 1.0;
        int baseSemi = 0;         // the note this voice plays (rate 1 = this note)
        double p = 0.0;           // read position, 48 kHz samples
        GlideSeg gl;              // host-sample time
        double thPos = 0.0;       // hold point in 48 kHz samples
        double xfPos = 0.0;       // cross-fade length in 48 kHz samples
        int64_t tStart = 0;
        int64_t thCross = -1;     // first sample at or after the hold point
        int64_t relReq = 0;       // key-up time
        double r0 = -1.0;         // start of the release curve, -1: not known yet
        double rd = 0.0;          // its length in host samples
        double up = 0.0;          // no release curve before this time (revive in progress)
        bool relTime = false;     // the release is the classic one by time (latched at key up), gain on the whole output
        double relC = 0.0;        // its curve, latched
        std::array<RelPt, kRelMaxPts> relPts {};   // the extra points of the release, latched with relC
        int relN = 0;                              // how many of them (0: the one bent segment)
        double relFn = 1.0;       // the part of it (0..1] that ends in the half cosine, latched
        bool relPure = false;     // the release is 0.5 ms or less: only the half cosine
        bool trigRel = false;     // a trigger hit with the release: r0 = thCross
        double revT0 = 0.0, revG0 = 1.0, revEnd = 0.0;
        int64_t fadeStart = 0;
        // fade only, the ceiling duck (planDuck): 1 before duckAt, a 0.5 ms half cosine down to duckG from there, then duckG
        int64_t duckAt = std::numeric_limits<int64_t>::max();
        double duckG = 1.0;
        // fade only: the backstop gain, never rises; per sample it falls no more than a 0.5 ms half cosine, or than the steps
        // already in the sound (the new hit's own onset and the tail's own step) need to keep the sum at the ceiling
        double guard = 1.0;
        bool guardFresh = true;   // the first sample of the fade: no previous sample yet
        double prevNL = 0.0, prevNR = 0.0;   // the sum under this fade (the new hit and earlier fades) one sample ago
        double prevVL = 0.0, prevVR = 0.0;   // the tail (kill gain x voice, before the duck) one sample ago
    };

    void applyEvent (const Event& e, int64_t t) noexcept;
    void keyDown (int midi, int64_t t) noexcept;
    void keyUp (int midi, int64_t t) noexcept;
    void strike (int semi, bool hold, int64_t t) noexcept;
    void killLive (int64_t t) noexcept;
    void planDuck (Voice& f, int64_t t) noexcept;
    Voice* freeFade() noexcept;
    int freeFades() const noexcept;
    double duckOf (const Voice& f, int64_t t) const noexcept;
    void glideTo (Voice& v, int semi, int64_t t) noexcept;
    void revive (Voice& v, int semi, int64_t t) noexcept;
    void releaseVoice (Voice& v, int64_t t) noexcept;
    void latchTimeRelease (Voice& v) const noexcept;
    void dropVoice (Voice& v) noexcept;
    void endVoice (Voice& v, bool sim) noexcept;
    void pushKey (int midi) noexcept;
    bool removeKey (int midi, bool& wasTop) noexcept;

    double revGain (const Voice& v, double t) const noexcept;
    double relAt (const Voice& v, double u) const noexcept;
    struct Stereo {
        double l = 0.0;
        double r = 0.0;
    };
    // sim: v is a scratch copy; a voice that ends is only marked, its take is not released.
    Stereo renderVoice (Voice& v, int64_t t, bool sim = false) noexcept;
    template <bool kStereoOut>
    void processImpl (float* outL, float* outR, int n) noexcept;

    Resampler resampler_;
    TakeSource* source_ = nullptr;
    double sr_ = 48000.0;
    double stepScale_ = 1.0;     // 48000 / host rate
    GlideMode mode_ = GlideMode::legato;
    PlayStyle style_ = PlayStyle::note;
    bool relTimeMode_ = false;   // setRelease: curve (the take's rel) or time
    double relMs_ = 0.5;         // never below 0.5 (setRelease)
    bool triggerRelease_ = false;
    double relC_ = 0.0;
    std::array<RelPt, kRelMaxPts> rel_ {};   // setRelease: the extra release points, normalised
    int relN_ = 0;
    double glideMs_ = 90.0;
    int64_t clock_ = 0;          // host samples since prepare, at the start of the block
    double ceiling_ = std::numeric_limits<double>::infinity();   // linear peak the output must stay under

    std::array<Event, kEventCapacity> events_ {};
    int eventCount_ = 0;
    std::atomic<int> dropped_ { 0 };

    std::array<int, kKeyCapacity> keys_ {};   // held midi notes, oldest first
    int keyCount_ = 0;

    Voice live_;
    std::array<Voice, kFadeCount> fades_ {};   // the cut voices, each in its own 5 ms fade
    std::array<Voice, kFadeCount> sim_ {};     // planDuck scratch copies of fades_
    std::vector<double> need_;                 // planDuck: the gain the new fade may have per sample (sized in prepare)
};

}  // namespace bd
