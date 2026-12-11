#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include "core/sample.h"
#include "core/sound_spec.h"
#include "core/voice/take_store.h"
#include "core/voice/voice_engine.h"
#include "core/wave_view.h"
#include "plugin/Params.h"
#include "plugin/PlayInfo.h"
#include "plugin/StateCodec.h"

namespace bd::plugin
{

// The plugin shell. Must not use JucePlugin_* macros: the same sources are compiled into the
// plugin and into the badoom_plugin_tests runner.
//
// Threads: processBlock only reads immutable takes (AsyncTakeStore) and atomics. Parameter listeners run on any
// thread and only set a flag; pollParams() (message thread, a 30 ms timer that slows to 100 ms when nothing happens, see
// timerCallback; tests call it directly) turns the flag into a SoundSpec for the store.
class Processor final : public juce::AudioProcessor,
                        private juce::AudioProcessorValueTreeState::Listener,
                        private juce::Timer
{
public:
    static constexpr const char* kName = "Badoom";
    static constexpr double kTailSeconds = 3.0;
    static constexpr int kPollMs = 30;         // the timer while something happens
    static constexpr int kIdlePollMs = 100;    // the timer after kIdleAfterMs of nothing
    static constexpr double kIdleAfterMs = 1000.0;

    Processor();
    ~Processor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // The editor window size the user last chose (0 x 0 = never set). Message thread writes, any thread reads.
    struct UiSize
    {
        int w = 0, h = 0;
        bool isSet() const noexcept { return w > 0 && h > 0; }
    };
    UiSize uiSize() const noexcept;
    void setUiSize (int w, int h) noexcept;

    const juce::String getName() const override { return kName; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return kTailSeconds; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    // Deterministic bytes (StateCodec). Bad or newer state changes nothing.
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Message thread only (not the audio thread). Builds the SoundSpec from the atomics and the curves and gives it to
    // the store when a render parameter or the curves changed since the last call.
    void pollParams();

    // The sound curves (pitch, amp, the hold mark and the release shape c of a SoundSpec). Any non-audio thread.
    SoundSpec curves() const;
    // ampHold: the hold dot index (-1 = no mark); relC: the release shape -1..1 (with points: the bend of the first
    // segment); relPts: the extra release points (step 5, core/release_curve.h), cleaned by relNormalize (at most
    // kRelMaxPts). A change of the pitch, the amp or the mark re-renders; a change of relC or relPts alone only reaches the
    // voice (the seqlock below), no re-render (the cache key ignores the release), but curvesVersion() moves.
    void setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp, int ampHold, double relC,
                    const std::vector<RelPt>& relPts);
    // No release points (they are cleared).
    void setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp, int ampHold, double relC);
    // The old form: no mark, the default shape c = -0.3.
    void setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp);

    // The user sample of the hit layer (message thread; any non-audio thread). It lives in curves_.layer.hit.sample under
    // curvesMutex_, so curves() and getStateInformation carry it. A change raises curvesChanged_ (re-render). The audio
    // thread never sees it (only the rendered takes).
    void setLayerSample (std::shared_ptr<const LayerSample> sample);
    void clearLayerSample();
    std::shared_ptr<const LayerSample> layerSample() const;
    // Reads a WAV (at most 64 MB), imports it (mono, 48 kHz, at most kMaxSampleFrames) and sets it as the layer sample.
    // Does not change any parameter. On failure: false, err says why, nothing changes.
    bool loadLayerSample (const juce::File& file, juce::String& err);

    // The SoundSpec the next pollParams would send: specFromValues4 (curves(), the parameters) (PLAN v3.1 C5).
    SoundSpec currentSpec() const;

    // Tests and the editor.
    bd::AsyncTakeStore& takeStore() noexcept { return store_; }

    // ---- The editor bridge (PLAN 3.6). Nothing here adds work to the audio thread except relaxed atomic stores. ----

    // The latest WaveView of the root note (semi 0), published by the worker after it renders the root (or by renderNow in
    // prepareToPlay). generation = the store generation when the view was built. null until the first root render.
    // Any non-audio thread; a small mutex shared only by the worker and the reader.
    std::shared_ptr<const bd::WaveView> waveView() const;

    // What the audio thread last played. hits, hitMs, upMs, held and semi are written at a key down / key up of a MIDI note
    // or the preview note, sounding once per block. Each field is its own relaxed atomic: a copy taken while a hit lands may
    // mix the new hit's fields with the old count; the next call is whole again (fine for drawing).
    PlayInfo playInfo() const noexcept;

    // Message thread. down = true: the audio thread presses the root note (semi 0, MIDI 33) at the start of the next block,
    // false: lets it go. The same path as a MIDI note (key state, PlayInfo). Repeating the same value does nothing.
    void previewNote (bool down) noexcept;

    // PLAN v3.1 C11: hearing a snapshot. Message thread only. down = true: a second voice (its own VoiceEngine, the source
    // is this one take) presses the root at the start of the next block with this release (relMs, the shape relC) and play
    // style; down = false: lets it go (the release to exact 0, C3; take may be null). The second voice is mixed into the
    // output before outDb and does not touch the main voice, its keys or PlayInfo. The audio thread sees only a raw pointer
    // and atomics; this side keeps the shared_ptr and lets it go in collectPreview() once the audio thread is done with it.
    // false: nothing was queued (down with a null take, or more than kPreviewSlots takes still in use / kPreviewQueue
    // requests not yet taken by an audio thread that does not run).
    bool previewSnapshot (std::shared_ptr<const bd::NoteTake> take, double relMs, double relC, PlayStyle playStyle,
                          bool down);
    // The same with the release points of the snapshot (cleaned by relNormalize, at most kRelMaxPts; copied, no allocation
    // on the audio thread).
    bool previewSnapshot (std::shared_ptr<const bd::NoteTake> take, double relMs, double relC,
                          const std::vector<RelPt>& relPts, PlayStyle playStyle, bool down);
    // Message thread (the timer and every previewSnapshot call it; tests call it directly): gives back the preview
    // takes the audio thread no longer uses. Returns how many takes this side still holds.
    int collectPreview();

    // +1 whenever the curves or the layer sample change (setCurves, setLayerSample, clearLayerSample) and on every
    // applySnapshot / setStateInformation. The editor re-reads curves() only when it moved.
    std::uint64_t curvesVersion() const noexcept { return curvesVersion_.load (std::memory_order_acquire); }

    // Message thread. Called from the timer, after pollParams, when waveView(), curvesVersion() or playInfo().hits
    // changed since the last call. Empty function = none. The editor must clear it before it goes.
    void setUiListener (std::function<void()> listener);
    // Tests: the check the timer runs after pollParams (the runner has no message loop).
    void pollUiForTest() { notifyUi(); }
    // Tests: one timer tick by hand, the timer period now, and the clock the 1 s idle decision reads (milliseconds; null =
    // the default, juce::Time::getMillisecondCounterHiRes). Setting the clock restarts the idle count at its "now".
    void timerTickForTest() { timerCallback(); }
    int timerIntervalForTest() const noexcept { return getTimerInterval(); }
    void setClockForTest (std::function<double()> clock);

    // curves() + the 52 values snapped to their steps + the editor state (ui.has when the editor size is set).
    state::Snapshot captureSnapshot() const;
    // Message thread. One transaction: setCurves (4 arguments), setLayerSample, every parameter whose snapped value differs
    // through beginChangeGesture / setValueNotifyingHost / endChangeGesture, then one pollParams. The Ui part is ignored
    // (a preset or an undo step never resizes the window). Parameters that are not in snapshot.values keep their value.
    void applySnapshot (const state::Snapshot& snapshot);
    // Message thread, right after construction: the start sound of a new instance, the first factory preset (DEFAULT,
    // owner 2026-12-11), set as a loaded state is (no gestures). Only createPluginFilter calls it: the constructor keeps
    // the parameter defaults (Start 808), which tests and the double-click defaults rely on. A host that restores a project
    // calls setStateInformation after it, so a saved project keeps its own sound.
    void loadStartSound();

    // The editor size and the snap switch, saved in the state's Ui row. w and h are the same values as uiSize().
    struct UiState
    {
        int w = 0, h = 0;
        bool snap = false;
    };
    UiState uiState() const noexcept;
    void setUiState (UiState ui) noexcept;

    // The glide time (ms) the last processBlock gave the voice: the glide time as set, or the note value at the host
    // tempo. Written once per block.
    double effectiveGlideMsForTest() const noexcept { return effectiveGlideMs_.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState apvts;

private:
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    // The adaptive timer: kPollMs while there is work (a changed parameter or curve, a preview note or take, a sounding voice,
    // a UI change, a wake request), kIdlePollMs once kIdleAfterMs passed without any. Only this thread starts timers, never the
    // audio thread (it has no way to: wake requests from other threads are the flag wakeWanted_).
    void timerCallback() override;
    // Every parameter (not only the render ones) and the setters of the editor ask for a wake. It never touches dirty_: a
    // parameter that does not re-render must not re-render. On the message thread the timer speeds up at once; from any other
    // thread (host automation on the audio thread) only the flag is set and the next tick, at most kIdlePollMs later, speeds
    // up. So host automation after an idle stretch may wait up to 100 ms before the UI follows (decision D11).
    void requestWake() noexcept;
    void wake() noexcept;   // message thread only
    double nowMs() const;

    struct WakeListener final : juce::AudioProcessorValueTreeState::Listener
    {
        explicit WakeListener (Processor& o) : owner (o) {}
        void parameterChanged (const juce::String&, float) override { owner.requestWake(); }
        Processor& owner;
    };
    WakeListener wakeListener_ { *this };
    std::atomic<bool> wakeWanted_ { false };
    std::function<double()> clock_;   // null: juce::Time::getMillisecondCounterHiRes
    double lastWorkMs_ = 0.0;         // message thread only: the last tick (or wake) that had something to do

public:
    static constexpr int kPreviewSlots = 8;    // preview takes held at once (current, fading, queued)
    static constexpr int kPreviewQueue = 16;   // preview requests not yet taken by the audio thread

private:
    // The TakeSource of the preview voice. ptr / users: written by the message thread (ptr, before the request that names
    // the slot) and the audio thread (users); current: the audio thread only writes it, the message thread reads it.
    class PreviewTakes final : public bd::TakeSource
    {
    public:
        const bd::NoteTake* acquire (int semi, double& rateCorr) noexcept override;
        void release (const bd::NoteTake* take) noexcept override;
        void request (int) noexcept override {}

        std::array<std::atomic<const bd::NoteTake*>, kPreviewSlots> ptr {};
        std::array<std::atomic<int>, kPreviewSlots> users {};
        std::atomic<int> current { -1 };
    };

    struct PreviewCmd
    {
        int slot = -1;   // -1: a key up
        double relMs = 100.0, relC = -0.3;
        std::array<RelPt, kRelMaxPts> relPts {};   // normalised; relN of them are used
        int relN = 0;
        PlayStyle style = PlayStyle::note;
        bool down = false;
    };

    // The audio thread: gives the next queued preview request (one per block) to previewVoice_. Returns the read count
    // processBlock publishes after the voice ran.
    std::uint32_t takePreviewRequest() noexcept;

    // The ViewSink of the store (worker, or the thread of renderNow): stamps the generation and keeps the view.
    void publishView (std::shared_ptr<const bd::WaveView> view);
    // Message thread: calls the UI listener when the view, the curves version or the hit count moved.
    bool notifyUi();   // true when something changed (the listener was called)
    bool pollParamsWork();   // pollParams; true when a spec was given to the store
    // setCurves .. pollParams of a snapshot. userEdit: only the changed parameters, each in a change gesture
    // (applySnapshot); else every parameter, no gestures (setStateInformation, as before).
    void applySnapshotImpl (const state::Snapshot& snapshot, bool userEdit);
    // The release shape and points for the audio thread (seqlock, see relSeq_). publishRelease: the writer, called with
    // curvesMutex_ held (one writer at a time). readRelease: the audio thread, once per block; never waits.
    void publishRelease (double relC, const std::vector<RelPt>& pts) noexcept;
    void readRelease() noexcept;
    // The audio thread: a key went down / up (MIDI or the preview). Atomic stores and the key table only.
    void keyDown (int midi, int offset) noexcept;
    void keyUp (int midi, int offset) noexcept;
    void allKeysUp() noexcept;

    ParamPtrs ptrs_;
    std::array<std::atomic<float>*, kParamCount> rawByIndex_ {};   // paramDefs() order
    mutable std::mutex curvesMutex_;
    SoundSpec curves_;                       // pitch and amp are used; under curvesMutex_
    std::atomic<bool> dirty_ { true };
    std::atomic<bool> curvesChanged_ { false };
    // prepareToPlay renders the root at once (D8): true until the first prepare that has it, set again by a state load.
    std::atomic<bool> renderRootOnPrepare_ { true };
    std::atomic<double> effectiveGlideMs_ { 90.0 };
    // The release of curves_ for the audio thread: a seqlock. The writer (publishRelease, under curvesMutex_) makes relSeq_
    // odd, stores relC_, relN_ and the points (u, k, c of each, kRelMaxPts x 3 doubles), then makes relSeq_ even again
    // (release). The reader (readRelease) loads relSeq_ (acquire), skips when it is odd or unchanged since its last good copy,
    // copies with relaxed loads, then an acquire fence and a second load of relSeq_: equal = a whole copy, else it keeps the
    // last good copy (relAudio*_) and tries again next block. Every field is a lock-free atomic (no data race, no lock), the
    // copy is plain values (no allocation). double, not float: the voice plays the very numbers the worker draws with.
    static constexpr int kRelSlots = kRelMaxPts * 3;
    static_assert (std::atomic<double>::is_always_lock_free, "the release seqlock needs lock-free double atomics");
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free && std::atomic<int>::is_always_lock_free);
    std::atomic<std::uint32_t> relSeq_ { 0 };   // odd while the writer is inside
    std::atomic<double> relC_ { -0.3 };      // the release shape (with points: the bend of the first segment)
    std::atomic<int> relN_ { 0 };            // how many points of relPts_ are used, 0..kRelMaxPts
    std::array<std::atomic<double>, kRelSlots> relPts_ {};
    // Audio thread only: the last whole copy and the sequence it came from.
    std::uint32_t relSeen_ = 1;   // odd: never a real even sequence, so the first block always copies
    double relAudioC_ = -0.3;
    std::array<RelPt, kRelMaxPts> relAudioPts_ {};
    int relAudioN_ = 0;
    std::atomic<int> uiW_ { 0 }, uiH_ { 0 };  // editor size (uiSize); never touched by the audio thread
    std::atomic<bool> uiSnap_ { false };       // the editor snap switch (uiState)
    std::atomic<std::uint64_t> curvesVersion_ { 0 };

    // The root WaveView: written by the sink (worker, or the thread of renderNow), read by waveView(). Declared before
    // store_ so it outlives the worker.
    mutable std::mutex viewMutex_;
    std::shared_ptr<const bd::WaveView> view_;

    // PlayInfo: written by the audio thread only (relaxed stores), read by playInfo().
    std::atomic<std::uint32_t> playHits_ { 0 };
    std::atomic<double> playHitMs_ { 0.0 }, playUpMs_ { 0.0 };
    std::atomic<bool> playHeld_ { false }, playSounding_ { false };
    std::atomic<int> playSemi_ { 0 };
    // The preview request (message thread) and what the audio thread did with it (audio thread only).
    std::atomic<bool> previewWant_ { false };
    bool previewDown_ = false;
    std::array<bool, 128> keyDown_ {};   // audio thread only: which MIDI keys are down (for held)
    int keysDown_ = 0;

    // Message thread only: the UI listener and what it last saw.
    std::function<void()> uiListener_;
    std::shared_ptr<const bd::WaveView> uiSeenView_;   // a copy, so an address is never reused under it
    std::uint64_t uiSeenCurves_ = 0;
    std::uint32_t uiSeenHits_ = 0;

    bd::AsyncTakeStore store_;
    bd::VoiceEngine voice_;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> outGain_;
    std::vector<float> scratch_;    // left (or the mono mix)
    std::vector<float> scratchR_;   // right

    // The snapshot preview (C11). The queue: a single producer (message thread), a single consumer (audio thread);
    // previewWrite_ / previewRead_ count requests (release / acquire). previewHold_ and previewLastCmd_ (the request
    // count right after the last request that named the slot): message thread only.
    PreviewTakes previewTakes_;
    std::array<PreviewCmd, kPreviewQueue> previewCmds_ {};
    std::atomic<std::uint32_t> previewWrite_ { 0 }, previewRead_ { 0 };
    std::array<std::shared_ptr<const bd::NoteTake>, kPreviewSlots> previewHold_ {};
    std::array<std::uint32_t, kPreviewSlots> previewLastCmd_ {};
    bd::VoiceEngine previewVoice_;
    bool previewBusy_ = false;          // audio thread only: the preview voice has something to play
    std::vector<float> previewL_, previewR_;
};

} // namespace bd::plugin
