#include "plugin/PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/jsmath.h"
#include "core/sound.h"
#include "core/master/master_settings.h"
#include "core/sample.h"
#include "core/voice/glide_sync.h"
#include "plugin/PresetStore.h"
#include "plugin/SpecParams.h"
#include "plugin/StateCodec.h"
#include "plugin/ui/Editor.h"

namespace bd::plugin
{

namespace
{
    int indexOf (const std::atomic<float>* p, int count)
    {
        return choiceIndex (static_cast<double> (p->load (std::memory_order_relaxed)), count);
    }

    // The value a take is rendered from: the plain value snapped to its step, so a 1-ulp drift never changes a take.
    double snapped (const std::atomic<float>* p, const char* id)
    {
        return snapToStep (*findParam (id), static_cast<double> (p->load (std::memory_order_relaxed)));
    }
}

Processor::Processor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "BadoomParams", createParameterLayout()),
      curves_ (defaultSpec4()),   // the v4 form (PLAN v3.1 C4), the owner's envelope B (step 5): the parameter defaults are its values
      store_ (bd::makeCachedRenderFn (std::size_t (128) << 20,
                                      [this] (std::shared_ptr<const bd::WaveView> v) { publishView (std::move (v)); }))
{
    publishRelease (curves_.release.c, curves_.release.pts);   // no other thread yet
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        const auto& d = paramDefs()[i];
        auto* p = apvts.getRawParameterValue (d.id);
        jassert (p != nullptr);
        rawByIndex_[i] = p;
        if (d.rerender)
            apvts.addParameterListener (d.id, this);
        apvts.addParameterListener (d.id, &wakeListener_);   // every parameter wakes the timer, none sets dirty_
    }

    // The atomics the audio thread reads on its own: the same pointers as rawByIndex_, taken by id.
    const auto raw = [this] (const char* id)
    {
        const auto i = paramIndex (id);
        jassert (i.has_value());
        return rawByIndex_[i.value_or (0)];
    };
    ptrs_.glideMode = raw ("glideMode");
    ptrs_.glideMs = raw ("glideMs");
    ptrs_.outDb = raw ("outDb");
    ptrs_.playStyle = raw ("playStyle");
    ptrs_.glideSync = raw ("glideSync");
    ptrs_.glideNote = raw ("glideNote");
    ptrs_.outCeiling = raw ("outCeiling");
    ptrs_.envReleaseMs = raw ("envReleaseMs");

    voice_.setSource (&store_);
    previewVoice_.setSource (&previewTakes_);
    setLatencySamples (0);
    lastWorkMs_ = nowMs();
    startTimer (kPollMs);
}

Processor::~Processor()
{
    stopTimer();
    for (const auto& d : paramDefs())
    {
        if (d.rerender)
            apvts.removeParameterListener (d.id, this);
        apvts.removeParameterListener (d.id, &wakeListener_);
    }
    voice_.setSource (nullptr);   // gives the takes back before the store goes
    previewVoice_.setSource (nullptr);
}

void Processor::parameterChanged (const juce::String&, float)
{
    dirty_.store (true, std::memory_order_release);
}

double Processor::nowMs() const
{
    return clock_ ? clock_() : juce::Time::getMillisecondCounterHiRes();
}

void Processor::setClockForTest (std::function<double()> clock)
{
    clock_ = std::move (clock);
    lastWorkMs_ = nowMs();
}

// Any thread. The flag is always set; the timer is touched only on the message thread (never from the audio thread).
void Processor::requestWake() noexcept
{
    wakeWanted_.store (true, std::memory_order_release);
    if (juce::MessageManager::existsAndIsCurrentThread())
        wake();
}

void Processor::wake() noexcept
{
    lastWorkMs_ = nowMs();
    if (getTimerInterval() != kPollMs)
        startTimer (kPollMs);
}

void Processor::timerCallback()
{
    const bool woken = wakeWanted_.exchange (false, std::memory_order_acq_rel);
    const bool polled = pollParamsWork();
    const bool notified = notifyUi();
    const bool held = collectPreview() > 0;
    // Work: a changed parameter or curve, a wake request, a preview note or take in use, a sounding voice (the hit counter and
    // the play marks move), a UI change. The voice flag is written by the audio thread once per block; with no audio blocks
    // it stays as it was (then the timer stays fast, as before).
    const bool work = woken || polled || notified || held || previewWant_.load (std::memory_order_relaxed)
                      || playSounding_.load (std::memory_order_relaxed);
    const double now = nowMs();
    if (work)
    {
        lastWorkMs_ = now;
        if (getTimerInterval() != kPollMs)
            startTimer (kPollMs);
    }
    else if (now - lastWorkMs_ >= kIdleAfterMs && getTimerInterval() != kIdlePollMs)
    {
        startTimer (kIdlePollMs);
    }
}

SoundSpec Processor::curves() const
{
    const std::lock_guard<std::mutex> lock (curvesMutex_);
    return curves_;
}

void Processor::setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp, int ampHold, double relC,
                           const std::vector<RelPt>& relPts)
{
    // The same rules as SoundSpec fromJson: a mark outside 1..n-1 is no mark (the last dot may be the sustain, PLAN v3.1 C2),
    // the shape is clamped to -1..1 (not a number: the default -0.3), the points are cleaned by relNormalize, so what plays is
    // what a saved project reads back.
    if (ampHold < 1 || ampHold >= static_cast<int> (amp.size()))
        ampHold = -1;
    relC = std::isfinite (relC) ? std::clamp (relC, -1.0, 1.0) : -0.3;
    std::vector<RelPt> pts = relPts;
    relNormalize (pts);
    bool renderChanged = false, anyChanged = false;
    {
        const std::lock_guard<std::mutex> lock (curvesMutex_);
        renderChanged = curves_.pitch != pitch || curves_.amp != amp || curves_.ampHold != ampHold;
        anyChanged = renderChanged || ! std::equal_to<double>() (curves_.release.c, relC)   // exact, no tolerance
                     || curves_.release.pts != pts;
        curves_.pitch = pitch;
        curves_.amp = amp;
        curves_.ampHold = ampHold;
        curves_.release.c = relC;
        curves_.release.pts = std::move (pts);
        publishRelease (relC, curves_.release.pts);   // under curvesMutex_: one writer at a time
    }
    if (renderChanged)
        curvesChanged_.store (true, std::memory_order_release);
    if (anyChanged)
    {
        curvesVersion_.fetch_add (1, std::memory_order_acq_rel);
        requestWake();
    }
}

void Processor::setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp, int ampHold, double relC)
{
    setCurves (pitch, amp, ampHold, relC, {});
}

void Processor::setCurves (const std::vector<Dot>& pitch, const std::vector<Dot>& amp)
{
    setCurves (pitch, amp, -1, -0.3, {});
}

// The seqlock writer (the fields: PluginProcessor.h, relSeq_). The odd store and the release fence come before every data
// store, so a reader that sees any new data also sees the odd (or a later) sequence on its second load; the final store is
// a release, so a reader that loads that even value sees all the data.
void Processor::publishRelease (double relC, const std::vector<RelPt>& pts) noexcept
{
    const auto seq = relSeq_.load (std::memory_order_relaxed);
    relSeq_.store (seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    const int n = std::min (static_cast<int> (pts.size()), kRelMaxPts);
    relC_.store (relC, std::memory_order_relaxed);
    relN_.store (n, std::memory_order_relaxed);
    for (int i = 0; i < kRelMaxPts; ++i)
    {
        const RelPt q = i < n ? pts[static_cast<std::size_t> (i)] : RelPt {};
        const auto j = static_cast<std::size_t> (i) * 3;
        relPts_[j].store (q.u, std::memory_order_relaxed);
        relPts_[j + 1].store (q.k, std::memory_order_relaxed);
        relPts_[j + 2].store (q.c, std::memory_order_relaxed);
    }
    relSeq_.store (seq + 2, std::memory_order_release);
}

// The seqlock reader (audio thread, once per block): no loop, no wait. A torn or busy read keeps the last whole copy.
void Processor::readRelease() noexcept
{
    const auto s1 = relSeq_.load (std::memory_order_acquire);
    if ((s1 & 1u) != 0 || s1 == relSeen_)
        return;   // the writer is inside, or nothing new
    const double c = relC_.load (std::memory_order_relaxed);
    const int n = std::clamp (relN_.load (std::memory_order_relaxed), 0, kRelMaxPts);
    std::array<RelPt, kRelMaxPts> pts {};
    for (int i = 0; i < n; ++i)
    {
        const auto j = static_cast<std::size_t> (i) * 3;
        pts[static_cast<std::size_t> (i)] = RelPt { relPts_[j].load (std::memory_order_relaxed),
                                                    relPts_[j + 1].load (std::memory_order_relaxed),
                                                    relPts_[j + 2].load (std::memory_order_relaxed) };
    }
    std::atomic_thread_fence (std::memory_order_acquire);
    if (relSeq_.load (std::memory_order_relaxed) != s1)
        return;   // torn: the writer came in meanwhile
    relSeen_ = s1;
    relAudioC_ = c;
    relAudioPts_ = pts;
    relAudioN_ = n;
}

void Processor::setLayerSample (std::shared_ptr<const LayerSample> sample)
{
    bool changed = false;
    {
        const std::lock_guard<std::mutex> lock (curvesMutex_);
        changed = curves_.layer.hit.sample != sample;
        curves_.layer.hit.sample = std::move (sample);
    }
    if (changed)
    {
        curvesChanged_.store (true, std::memory_order_release);
        curvesVersion_.fetch_add (1, std::memory_order_acq_rel);
        requestWake();
    }
}

void Processor::clearLayerSample()
{
    setLayerSample (nullptr);
}

std::shared_ptr<const LayerSample> Processor::layerSample() const
{
    const std::lock_guard<std::mutex> lock (curvesMutex_);
    return curves_.layer.hit.sample;
}

bool Processor::loadLayerSample (const juce::File& file, juce::String& err)
{
    constexpr juce::int64 kMaxFileBytes = 64LL * 1024 * 1024;
    err.clear();
    if (! file.existsAsFile())
    {
        err = "File not found";
        return false;
    }
    if (file.getSize() > kMaxFileBytes)
    {
        err = "File is larger than 64 MB";
        return false;
    }
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes) || bytes.getSize() == 0)
    {
        err = "Cannot read the file";
        return false;
    }
    if (bytes.getSize() > static_cast<std::size_t> (kMaxFileBytes))   // the file grew while reading
    {
        err = "File is larger than 64 MB";
        return false;
    }
    std::string why;
    auto sample = bd::importWav (static_cast<const std::uint8_t*> (bytes.getData()), bytes.getSize(),
                                 file.getFileNameWithoutExtension().toStdString(), bd::kMaxSampleFrames, &why);
    if (sample == nullptr)
    {
        err = why.empty() ? juce::String ("Cannot read the WAV file") : juce::String (why);
        return false;
    }
    setLayerSample (std::move (sample));
    return true;
}

SoundSpec Processor::currentSpec() const
{
    // The v4 plugin path (PLAN v3.1 C5): the parameters (snapped inside) over the curves. The legacy rows do not reach it.
    std::array<float, kParamCount> values {};
    for (std::size_t i = 0; i < kParamCount; ++i)
        values[i] = rawByIndex_[i]->load (std::memory_order_relaxed);
    return specFromValues4 (curves(), values);
}

void Processor::pollParams()
{
    pollParamsWork();
}

bool Processor::pollParamsWork()
{
    const bool paramsDirty = dirty_.exchange (false, std::memory_order_acq_rel);
    const bool curvesDirty = curvesChanged_.exchange (false, std::memory_order_acq_rel);
    if (! paramsDirty && ! curvesDirty)
        return false;
    store_.setSpec (currentSpec());
    return true;
}

void Processor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int block = std::max (samplesPerBlock, 1);
    voice_.prepare (sampleRate, block);
    voice_.setSource (&store_);
    scratch_.assign (static_cast<std::size_t> (block), 0.0f);
    scratchR_.assign (static_cast<std::size_t> (block), 0.0f);
    previewVoice_.prepare (sampleRate, block);
    previewVoice_.setSource (&previewTakes_);
    previewVoice_.setGlide (GlideMode::off, 0.0);   // one note, one take: nothing to slide
    previewL_.assign (static_cast<std::size_t> (block), 0.0f);
    previewR_.assign (static_cast<std::size_t> (block), 0.0f);
    previewBusy_ = false;

    outGain_.reset (sampleRate, 0.02);
    outGain_.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (ptrs_.outDb->load()));

    pollParams();
    // D8 "at start the root note is rendered at once": the first prepare and the first prepare after a state load render
    // the root (semi 0) on this thread. A later re-activation after a parameter change does not: like any parameter
    // change (D8), the worker renders it after the 30 ms pause and the old take plays until then. clap-validator
    // param-fuzz re-activates 50 times with new values, and one full render per activation was its whole time (W4-G).
    if (renderRootOnPrepare_.load())
        if (store_.hasCurrent (0) || store_.renderNow (0))
            renderRootOnPrepare_.store (false);
    setLatencySamples (0);
}

bool Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (! layouts.getMainInputChannelSet().isDisabled())
        return false;

    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    const int cap = static_cast<int> (scratch_.size());
    if (cap == 0)   // not prepared
    {
        buffer.clear();
        midi.clear();
        store_.tick();
        return;
    }

    // Glide time once per block: ms as set, or a note value at the host tempo (120 BPM without a usable host tempo).
    // getPosition() returns its Optional by value: no allocation, no lock.
    double bpm = 120.0;
    bool hasBpm = false;
    if (auto* ph = getPlayHead())
        if (const auto pos = ph->getPosition())
            if (const auto b = pos->getBpm())
            {
                bpm = *b;
                hasBpm = true;
            }
    bpm = bd::sanitizeBpm (bpm, hasBpm);
    const double glideMsNow = bd::effectiveGlideMs (ptrs_.glideSync->load (std::memory_order_relaxed) >= 0.5f,
                                                    indexOf (ptrs_.glideNote, bd::kGlideNoteCount),
                                                    static_cast<double> (ptrs_.glideMs->load (std::memory_order_relaxed)),
                                                    bpm);
    effectiveGlideMs_.store (glideMsNow, std::memory_order_relaxed);
    voice_.setGlide (static_cast<GlideMode> (indexOf (ptrs_.glideMode, 3)), glideMsNow);
    const auto style = static_cast<PlayStyle> (indexOf (ptrs_.playStyle, 2));
    voice_.setPlayStyle (style);
    // PLAN v3.1 C5 / C3: the trigger style is a note that goes up at the sustain dot (owner: trigger = release after sustain).
    voice_.setTriggerRelease (style == PlayStyle::trigger);
    // The master ceiling (the same dB value and conversion as the master, master.cpp dbToGain): the engine ducks the 5 ms
    // fade of a cut voice so old + new stays under it. outDb comes after the voice and is not part of this.
    voice_.setCeiling (jsm::pow (10.0, snapped (ptrs_.outCeiling, "outCeiling") / 20.0));
    // PLAN v3.1 C5: the release is always the time release of the v4 envelope (envReleaseMs, the shape c of curves_); the
    // legacy rows ampRelMode / ampRelMs (and length) no longer reach the voice. envReleaseMs is no re-render: the take does
    // not hold the release, the voice latches it at key up.
    // Step 5: the release points of curves_ with their shape (one seqlock copy, readRelease). No points: the 3-argument
    // release exactly (setRelease with n = 0 is that path).
    readRelease();
    voice_.setRelease (true, snapped (ptrs_.envReleaseMs, "envReleaseMs"), relAudioC_, relAudioPts_.data(), relAudioN_);
    outGain_.setTargetValue (juce::Decibels::decibelsToGain (ptrs_.outDb->load (std::memory_order_relaxed)));

    // The preview note of the editor: a change of the request becomes a key down / up of the root at the block start,
    // the same path as a MIDI note.
    if (const bool want = previewWant_.load (std::memory_order_relaxed); want != previewDown_)
    {
        previewDown_ = want;
        if (want)
            keyDown (bd::VoiceEngine::kRootNote, 0);
        else
            keyUp (bd::VoiceEngine::kRootNote, 0);
    }

    // The snapshot preview (C11): its own voice, the same ceiling; the requests start at the block start.
    previewVoice_.setCeiling (jsm::pow (10.0, snapped (ptrs_.outCeiling, "outCeiling") / 20.0));
    const std::uint32_t previewAck = takePreviewRequest();

    const int numOut = buffer.getNumChannels();
    for (int start = 0; start < n; start += cap)
    {
        const int len = std::min (cap, n - start);
        const bool last = start + len >= n;

        // MIDI of this chunk into voice events (vel 0 note-on is a note-off; only CC120 and CC123 are used).
        for (auto it = midi.findNextSamplePosition (start); it != midi.end(); ++it)
        {
            const auto meta = *it;
            if (! last && meta.samplePosition >= start + len)
                break;
            if (meta.numBytes > 3)   // sysex and the like: getMessage() would allocate for more than 8 bytes
                continue;
            const int offset = std::max (meta.samplePosition - start, 0);
            const auto msg = meta.getMessage();
            if (msg.isNoteOn())
                keyDown (msg.getNoteNumber(), offset);
            else if (msg.isNoteOff())
                keyUp (msg.getNoteNumber(), offset);
            else if (msg.isAllSoundOff())
            {
                voice_.allSoundOff (offset);
                allKeysUp();
            }
            else if (msg.isAllNotesOff())
            {
                voice_.allNotesOff (offset);
                allKeysUp();
            }
        }

        float* left = scratch_.data();
        if (numOut >= 2)
        {
            float* right = scratchR_.data();
            voice_.process (left, right, len);
            if (previewBusy_)   // mixed in before outDb, like the main voice
            {
                previewVoice_.process (previewL_.data(), previewR_.data(), len);
                juce::FloatVectorOperations::add (left, previewL_.data(), len);
                juce::FloatVectorOperations::add (right, previewR_.data(), len);
            }

            if (outGain_.isSmoothing())
            {
                for (int i = 0; i < len; ++i)
                {
                    const float g = outGain_.getNextValue();   // the same step for both channels
                    left[i] *= g;
                    right[i] *= g;
                }
            }
            else
            {
                const float g = outGain_.getTargetValue();
                for (int i = 0; i < len; ++i)
                {
                    left[i] *= g;
                    right[i] *= g;
                }
            }

            juce::FloatVectorOperations::copy (buffer.getWritePointer (0, start), left, len);
            juce::FloatVectorOperations::copy (buffer.getWritePointer (1, start), right, len);
            for (int ch = 2; ch < numOut; ++ch)
                juce::FloatVectorOperations::copy (buffer.getWritePointer (ch, start), left, len);
        }
        else
        {
            voice_.process (left, len);
            if (previewBusy_)
            {
                previewVoice_.process (previewL_.data(), len);
                juce::FloatVectorOperations::add (left, previewL_.data(), len);
            }

            if (outGain_.isSmoothing())
            {
                for (int i = 0; i < len; ++i)
                    left[i] *= outGain_.getNextValue();
            }
            else
            {
                const float g = outGain_.getTargetValue();
                for (int i = 0; i < len; ++i)
                    left[i] *= g;
            }

            for (int ch = 0; ch < numOut; ++ch)
                juce::FloatVectorOperations::copy (buffer.getWritePointer (ch, start), left, len);
        }
    }

    playSounding_.store (voice_.active(), std::memory_order_relaxed);
    if (previewBusy_)
        previewBusy_ = previewVoice_.active();
    // After the voice took its take (acquire happens in process): the message thread may now look at the slots.
    previewRead_.store (previewAck, std::memory_order_release);
    midi.clear();
    store_.tick();
}

// PlayInfo writers (audio thread). Order: the fields first, the hit count last, so a reader that sees a new count mostly
// sees its fields too (relaxed: no promise, see playInfo()).
void Processor::keyDown (int midi, int offset) noexcept
{
    voice_.noteOn (midi, offset);
    const auto k = static_cast<std::size_t> (std::clamp (midi, 0, 127));
    if (! keyDown_[k])
    {
        keyDown_[k] = true;
        ++keysDown_;
    }
    playSemi_.store (midi - bd::VoiceEngine::kRootNote, std::memory_order_relaxed);
    playHitMs_.store (juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
    playHeld_.store (true, std::memory_order_relaxed);
    playHits_.fetch_add (1, std::memory_order_relaxed);
}

void Processor::keyUp (int midi, int offset) noexcept
{
    voice_.noteOff (midi, offset);
    const auto k = static_cast<std::size_t> (std::clamp (midi, 0, 127));
    if (! keyDown_[k])
        return;   // a note-off of a key that is not down: the voice still gets it (as before), PlayInfo does not move
    keyDown_[k] = false;
    --keysDown_;
    playUpMs_.store (juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
    playHeld_.store (keysDown_ > 0, std::memory_order_relaxed);
}

void Processor::allKeysUp() noexcept
{
    if (keysDown_ == 0)
        return;
    keyDown_.fill (false);
    keysDown_ = 0;
    playUpMs_.store (juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
    playHeld_.store (false, std::memory_order_relaxed);
}

PlayInfo Processor::playInfo() const noexcept
{
    PlayInfo info;
    info.hits = playHits_.load (std::memory_order_relaxed);
    info.hitMs = playHitMs_.load (std::memory_order_relaxed);
    info.upMs = playUpMs_.load (std::memory_order_relaxed);
    info.held = playHeld_.load (std::memory_order_relaxed);
    info.sounding = playSounding_.load (std::memory_order_relaxed);
    info.semi = playSemi_.load (std::memory_order_relaxed);
    return info;
}

void Processor::previewNote (bool down) noexcept
{
    previewWant_.store (down, std::memory_order_relaxed);
    requestWake();
}

// ---- the snapshot preview (C11) --------------------------------------------------------------------------------

const bd::NoteTake* Processor::PreviewTakes::acquire (int semi, double& rateCorr) noexcept
{
    rateCorr = 1.0;
    const int slot = current.load (std::memory_order_relaxed);
    if (slot < 0 || slot >= kPreviewSlots)
        return nullptr;
    const auto s = static_cast<std::size_t> (slot);
    const auto* take = ptr[s].load (std::memory_order_relaxed);
    if (take == nullptr)
        return nullptr;
    if (semi != take->semi)
        rateCorr = jsm::pow (2.0, (semi - take->semi) / 12.0);
    users[s].fetch_add (1, std::memory_order_relaxed);
    return take;
}

void Processor::PreviewTakes::release (const bd::NoteTake* take) noexcept
{
    if (take == nullptr)
        return;
    for (std::size_t i = 0; i < ptr.size(); ++i)
        if (ptr[i].load (std::memory_order_relaxed) == take && users[i].load (std::memory_order_relaxed) > 0)
        {
            users[i].fetch_sub (1, std::memory_order_release);
            return;
        }
}

// The audio thread. One request per block: a key down and a key up of the same block would otherwise share the release
// and style set last (setRelease / setPlayStyle act now, the key events at process time). The read count is published
// by processBlock after the voice ran (the take is acquired there), see collectPreview.
std::uint32_t Processor::takePreviewRequest() noexcept
{
    const auto write = previewWrite_.load (std::memory_order_acquire);
    auto read = previewRead_.load (std::memory_order_relaxed);
    if (read == write)
        return read;
    const auto& c = previewCmds_[read % static_cast<std::uint32_t> (kPreviewQueue)];
    previewVoice_.setRelease (true, c.relMs, c.relC, c.relPts.data(), c.relN);   // latched by the voice at its key up
    previewVoice_.setPlayStyle (c.style);
    previewVoice_.setTriggerRelease (c.style == PlayStyle::trigger);
    if (c.down)
    {
        previewTakes_.current.store (c.slot, std::memory_order_relaxed);
        previewVoice_.noteOn (bd::VoiceEngine::kRootNote, 0);
    }
    else
    {
        previewVoice_.noteOff (bd::VoiceEngine::kRootNote, 0);
    }
    previewBusy_ = true;
    return read + 1;
}

bool Processor::previewSnapshot (std::shared_ptr<const bd::NoteTake> take, double relMs, double relC, PlayStyle playStyle,
                                 bool down)
{
    return previewSnapshot (std::move (take), relMs, relC, {}, playStyle, down);
}

bool Processor::previewSnapshot (std::shared_ptr<const bd::NoteTake> take, double relMs, double relC,
                                 const std::vector<RelPt>& relPts, PlayStyle playStyle, bool down)
{
    collectPreview();
    requestWake();   // the takes in use are collected by the timer
    const auto write = previewWrite_.load (std::memory_order_relaxed);
    if (write - previewRead_.load (std::memory_order_acquire) >= static_cast<std::uint32_t> (kPreviewQueue))
        return false;

    PreviewCmd c;
    c.relMs = std::isfinite (relMs) ? std::clamp (relMs, 0.0, 10000.0) : 100.0;
    c.relC = std::isfinite (relC) ? std::clamp (relC, -1.0, 1.0) : -0.3;
    const int m = std::min (static_cast<int> (relPts.size()), kRelMaxPts);
    std::copy_n (relPts.begin(), m, c.relPts.begin());
    c.relN = relNormalize (c.relPts.data(), m);
    c.style = playStyle == PlayStyle::trigger ? PlayStyle::trigger : PlayStyle::note;
    c.down = down;
    if (down)
    {
        if (take == nullptr)
            return false;
        int slot = -1;
        for (int i = 0; i < kPreviewSlots && slot < 0; ++i)   // the same take again: its slot
            if (previewHold_[static_cast<std::size_t> (i)].get() == take.get())
                slot = i;
        for (int i = 0; i < kPreviewSlots && slot < 0; ++i)
            if (previewHold_[static_cast<std::size_t> (i)] == nullptr)
                slot = i;
        if (slot < 0)
            return false;
        const auto s = static_cast<std::size_t> (slot);
        if (previewHold_[s] == nullptr)
        {
            previewHold_[s] = std::move (take);
            previewTakes_.ptr[s].store (previewHold_[s].get(), std::memory_order_relaxed);   // published by previewWrite_
        }
        c.slot = slot;
        previewLastCmd_[s] = write + 1;
    }
    previewCmds_[write % static_cast<std::uint32_t> (kPreviewQueue)] = c;
    previewWrite_.store (write + 1, std::memory_order_release);
    return true;
}

// A slot goes when the audio thread has taken every request that named it (so it never makes it current again), it is not
// the current one, and no voice holds its take. users drops with release order after the voice's last use of the take.
int Processor::collectPreview()
{
    const auto read = previewRead_.load (std::memory_order_acquire);
    const int current = previewTakes_.current.load (std::memory_order_relaxed);
    int held = 0;
    for (int i = 0; i < kPreviewSlots; ++i)
    {
        const auto s = static_cast<std::size_t> (i);
        if (previewHold_[s] == nullptr)
            continue;
        const bool taken = static_cast<std::int32_t> (read - previewLastCmd_[s]) >= 0;
        if (taken && current != i && previewTakes_.users[s].load (std::memory_order_acquire) == 0)
        {
            previewTakes_.ptr[s].store (nullptr, std::memory_order_relaxed);
            previewHold_[s].reset();
        }
        else
        {
            ++held;
        }
    }
    return held;
}

void Processor::publishView (std::shared_ptr<const bd::WaveView> view)
{
    if (view == nullptr)
        return;
    // makeWaveView builds the view with make_shared<WaveView> (a non-const object) and hands the only reference to this
    // sink; the store stamps NoteTake::generation only after the RenderFn returns, so the view gets it here, before anyone
    // else can see it. A spec set during the render makes this stamp one generation early; the root of that newer
    // generation is rendered next and replaces the view.
    const auto gen = store_.generation();
    const_cast<bd::WaveView&> (*view).generation = gen;
    const std::lock_guard<std::mutex> lock (viewMutex_);
    if (view_ == nullptr || view_->generation <= gen)
        view_ = std::move (view);
}

std::shared_ptr<const bd::WaveView> Processor::waveView() const
{
    const std::lock_guard<std::mutex> lock (viewMutex_);
    return view_;
}

void Processor::setUiListener (std::function<void()> listener)
{
    uiListener_ = std::move (listener);
    // The new listener starts from what is there now: it reads the state itself when it is set.
    uiSeenView_ = waveView();
    uiSeenCurves_ = curvesVersion();
    uiSeenHits_ = playHits_.load (std::memory_order_relaxed);
}

bool Processor::notifyUi()
{
    auto view = waveView();
    const auto curves = curvesVersion();
    const auto hits = playHits_.load (std::memory_order_relaxed);
    if (view == uiSeenView_ && curves == uiSeenCurves_ && hits == uiSeenHits_)
        return false;
    uiSeenView_ = std::move (view);
    uiSeenCurves_ = curves;
    uiSeenHits_ = hits;
    if (uiListener_)
        uiListener_();
    return true;
}

juce::AudioProcessorEditor* Processor::createEditor()
{
    return new ui::Editor (*this);
}

Processor::UiSize Processor::uiSize() const noexcept
{
    return { uiW_.load (std::memory_order_relaxed), uiH_.load (std::memory_order_relaxed) };
}

void Processor::setUiSize (int w, int h) noexcept
{
    uiW_.store (w, std::memory_order_relaxed);
    uiH_.store (h, std::memory_order_relaxed);
}

Processor::UiState Processor::uiState() const noexcept
{
    return { uiW_.load (std::memory_order_relaxed), uiH_.load (std::memory_order_relaxed),
             uiSnap_.load (std::memory_order_relaxed) };
}

void Processor::setUiState (UiState ui) noexcept
{
    setUiSize (ui.w, ui.h);
    uiSnap_.store (ui.snap, std::memory_order_relaxed);
}

state::Snapshot Processor::captureSnapshot() const
{
    state::Snapshot snap;
    snap.curves = curves();
    snap.values.reserve (kParamCount);
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        const auto& d = paramDefs()[i];
        snap.values.push_back ({ &d, snapToStep (d, static_cast<double> (rawByIndex_[i]->load())) });
    }
    // The Ui row only when the editor set a size the state can read back (the editor keeps it inside the limits).
    const auto ui = uiState();
    if (ui.w >= state::kUiMinW && ui.w <= state::kUiMaxW && ui.h >= state::kUiMinH && ui.h <= state::kUiMaxH)
        snap.ui = { true, ui.w, ui.h, ui.snap };
    return snap;
}

void Processor::applySnapshot (const state::Snapshot& snapshot)
{
    applySnapshotImpl (snapshot, true);
}

void Processor::applySnapshotImpl (const state::Snapshot& snapshot, bool userEdit)
{
    const auto& c = snapshot.curves;
    setCurves (c.pitch, c.amp, c.ampHold, c.release.c, c.release.pts);
    setLayerSample (c.layer.hit.sample);   // null clears: a v1/v2 state or a preset without a sample has none
    for (const auto& v : snapshot.values)
    {
        if (v.def == nullptr)
            continue;
        auto* p = apvts.getParameter (v.def->id);
        if (p == nullptr)
            continue;
        if (! userEdit)
        {
            // setStateInformation: every value, no gesture (as before B2-A).
            p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (v.plain)));
            continue;
        }
        const auto idx = static_cast<std::size_t> (v.def - paramDefs().data());
        if (idx >= kParamCount)
            continue;
        const double now = snapToStep (*v.def, static_cast<double> (rawByIndex_[idx]->load()));
        if (std::equal_to<double>() (now, snapToStep (*v.def, v.plain)))   // both snapped: exact compare
            continue;
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (v.plain)));
        p->endChangeGesture();
    }
    pollParams();
    curvesVersion_.fetch_add (1, std::memory_order_acq_rel);
    requestWake();
}

void Processor::loadStartSound()
{
    const auto& f = factoryPresets();
    if (f.empty())
        return;
    applySnapshotImpl (toSnapshot (f.front(), captureSnapshot()), false);
    renderRootOnPrepare_.store (true);
}

void Processor::getStateInformation (juce::MemoryBlock& destData)
{
    const std::string bytes = state::encode (captureSnapshot());
    destData.replaceAll (bytes.data(), bytes.size());
}

void Processor::setStateInformation (const void* data, int sizeInBytes)
{
    state::Snapshot snap;
    if (sizeInBytes <= 0 || ! state::decode (data, static_cast<std::size_t> (sizeInBytes), snap))
        return;   // not ours, bad or newer: nothing changes

    // The editor state first, so the listener that the version bump wakes sees it. No Ui row: the editor keeps its size.
    if (snap.ui.has)
        setUiState ({ snap.ui.w, snap.ui.h, snap.ui.snap });
    applySnapshotImpl (snap, false);
    renderRootOnPrepare_.store (true);   // a loaded project starts with its own root note (D8)
}

} // namespace bd::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    auto* p = new bd::plugin::Processor();
    p->loadStartSound();
    return p;
}
