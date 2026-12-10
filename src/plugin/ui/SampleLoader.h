// Loads a user .wav for the sample of the hit layer. The file is read and decoded (bd::importWav) on a background thread
// (a pool of one, owned by the loader); the result is applied on the message thread: setLayerSample and, when the hit
// source is off, the source goes to "sample" as one host gesture. An error changes nothing and becomes the message line
// of the panel. Destroying the loader cancels a running load and waits for it: no callback runs after the destructor.
// load / message / the destructor are for the message thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

#include <juce_core/juce_core.h>

#include "core/sample.h"

namespace bd::plugin
{
class Processor;
}

namespace bd::plugin::ui
{

class SampleLoader
{
public:
    static constexpr std::int64_t kMaxBytes = 64ll * 1024 * 1024;   // a bigger file is refused before it is read

    explicit SampleLoader (Processor&);
    ~SampleLoader();

    // A file the drop of the editor may take: it exists and its extension is .wav (any case).
    static bool isWav (const juce::File&);

    // Starts a load (a newer call makes an older one that is not applied yet void: the last one wins).
    void load (const juce::File&);

    // True from load() until its result was applied or dropped.
    bool busy() const noexcept { return pending_ > 0; }

    // The line for the panel: empty = nothing to say. After an error it says what went wrong and that nothing changed.
    const juce::String& message() const noexcept { return message_; }
    bool messageIsError() const noexcept { return messageError_; }

    // Message thread, after the message or the sample changed (the panel refreshes itself here).
    std::function<void()> onChanged;
    // Around the application of a result (the history gesture of the editor); optional.
    std::function<void()> beginEdit, endEdit;

    // What a loaded sample switches on when it was off. hitSource (default, the LAYER panel of step 3): the hit source goes
    // to "sample". mixSample (the sample tab of the new LAYERS panel): the track "sample" of MIX goes on (mixSampleOn); the
    // hit source is not touched. Either way it is one host gesture inside beginEdit / endEdit, together with the load.
    enum class Enables { hitSource, mixSample };
    void setEnables (Enables e) noexcept { enables_ = e; }

    // Tests: how the result gets to the message thread (default juce::MessageManager::callAsync). Set before load().
    using Post = std::function<void (std::function<void()>)>;
    void setPostForTest (Post);
    // Tests: waits until the worker is idle (the result may still be waiting for its post). False on timeout.
    bool waitWorkerForTest (int timeoutMs = 10000) const;

private:
    struct Alive
    {
        SampleLoader* owner = nullptr;
    };
    void applyResult (std::uint64_t gen, std::shared_ptr<const bd::LayerSample> sample, juce::String error);
    void setMessage (juce::String, bool error);

    Processor& proc_;
    Post post_;
    std::shared_ptr<Alive> alive_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::shared_ptr<std::atomic<std::uint64_t>> latest_;
    std::shared_ptr<std::atomic<int>> workers_;
    int pending_ = 0;
    Enables enables_ = Enables::hitSource;
    juce::String message_;
    bool messageError_ = false;
    juce::ThreadPool pool_ { 1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleLoader)
};

} // namespace bd::plugin::ui
