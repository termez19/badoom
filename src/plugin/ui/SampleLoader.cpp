#include "plugin/ui/SampleLoader.h"

#include <thread>

#include "plugin/PluginProcessor.h"

namespace bd::plugin::ui
{

namespace
{
    void defaultPost (std::function<void()> f)
    {
        juce::MessageManager::callAsync (std::move (f));
    }

    // Reads, decodes. Runs on the worker; touches nothing of the processor or the UI.
    std::shared_ptr<const bd::LayerSample> readSample (const juce::File& file, juce::String& error)
    {
        if (! file.existsAsFile())
        {
            error = "can't find the file. nothing changed";
            return nullptr;
        }
        if (file.getSize() > SampleLoader::kMaxBytes)
        {
            error = "too big: 64 MB at most. nothing changed";
            return nullptr;
        }
        juce::FileInputStream in (file);
        if (! in.openedOk())
        {
            error = "can't read the file. nothing changed";
            return nullptr;
        }
        juce::MemoryBlock bytes;
        in.readIntoMemoryBlock (bytes, SampleLoader::kMaxBytes + 1);
        if (static_cast<std::int64_t> (bytes.getSize()) > SampleLoader::kMaxBytes)
        {
            error = "too big: 64 MB at most. nothing changed";
            return nullptr;
        }
        std::string err;
        auto sample = bd::importWav (static_cast<const std::uint8_t*> (bytes.getData()), bytes.getSize(),
                                     file.getFileName().toStdString(), bd::kMaxSampleFrames, &err);
        if (sample == nullptr)
        {
            error = (err.empty() ? juce::String ("not a usable wav") : juce::String (err).toLowerCase()) + ". nothing changed";   // all UI text is lower case
            return nullptr;
        }
        return sample;
    }
}

SampleLoader::SampleLoader (Processor& p)
    : proc_ (p),
      post_ (defaultPost),
      alive_ (std::make_shared<Alive>()),
      cancel_ (std::make_shared<std::atomic<bool>> (false)),
      latest_ (std::make_shared<std::atomic<std::uint64_t>> (0)),
      workers_ (std::make_shared<std::atomic<int>> (0))
{
    alive_->owner = this;
}

SampleLoader::~SampleLoader()
{
    // Order matters: no result may reach this object once the destructor started; the worker leaves at its next check
    // and the pool waits for it (the job holds only shared state, never `this`).
    alive_->owner = nullptr;
    alive_.reset();
    cancel_->store (true);
    pool_.removeAllJobs (true, 20000);
}

bool SampleLoader::isWav (const juce::File& f)
{
    return f.existsAsFile() && f.hasFileExtension ("wav");
}

void SampleLoader::setPostForTest (Post p)
{
    post_ = p ? std::move (p) : Post (defaultPost);
}

bool SampleLoader::waitWorkerForTest (int timeoutMs) const
{
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (timeoutMs);
    while (workers_->load() > 0)
    {
        if (juce::Time::getMillisecondCounter() > end)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    return true;
}

void SampleLoader::setMessage (juce::String text, bool error)
{
    message_ = std::move (text);
    messageError_ = error && message_.isNotEmpty();
    if (onChanged)
        onChanged();
}

void SampleLoader::load (const juce::File& file)
{
    const auto gen = latest_->fetch_add (1) + 1;
    ++pending_;
    workers_->fetch_add (1);

    std::weak_ptr<Alive> weak = alive_;
    auto cancel = cancel_;
    auto latest = latest_;
    auto workers = workers_;
    auto post = post_;

    pool_.addJob ([weak, cancel, latest, workers, post, file, gen]
    {
        std::shared_ptr<const bd::LayerSample> sample;
        juce::String error;
        if (! cancel->load() && latest->load() == gen)
            sample = readSample (file, error);
        const bool skip = cancel->load() || latest->load() != gen;
        workers->fetch_sub (1);
        // the result goes to the message thread even when it is void (the pending count must come back down); a void one
        // is dropped there
        if (cancel->load())
            return;
        post ([weak, gen, sample = std::move (sample), error = std::move (error), skip]() mutable
        {
            auto alive = weak.lock();
            if (alive == nullptr || alive->owner == nullptr)
                return;
            alive->owner->applyResult (skip ? 0 : gen, std::move (sample), std::move (error));
        });
    });
}

void SampleLoader::applyResult (std::uint64_t gen, std::shared_ptr<const bd::LayerSample> sample, juce::String error)
{
    if (pending_ > 0)
        --pending_;
    if (gen == 0 || gen != latest_->load())   // void: a newer load took over
        return;

    if (sample == nullptr)
    {
        setMessage (error.isEmpty() ? juce::String ("not a usable wav. nothing changed") : error, true);
        return;
    }

    if (beginEdit)
        beginEdit();
    proc_.setLayerSample (std::move (sample));
    if (enables_ == Enables::mixSample)
    {
        if (auto* on = proc_.apvts.getParameter ("mixSampleOn"))
            if (on->convertFrom0to1 (on->getValue()) < 0.5f)   // the track is off: the sample the owner just chose should be heard
            {
                on->beginChangeGesture();
                on->setValueNotifyingHost (on->convertTo0to1 (1.0f));
                on->endChangeGesture();
            }
    }
    else if (auto* src = proc_.apvts.getParameter ("hitSource"))
        if (src->convertFrom0to1 (src->getValue()) < 0.5f)   // off: the sample the owner just chose should be heard
        {
            src->beginChangeGesture();
            src->setValueNotifyingHost (src->convertTo0to1 (2.0f));
            src->endChangeGesture();
        }
    if (endEdit)
        endEdit();
    setMessage ({}, false);
}

} // namespace bd::plugin::ui
