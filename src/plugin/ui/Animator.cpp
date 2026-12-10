#include "plugin/ui/Animator.h"

#include <algorithm>

namespace bd::plugin::ui
{

Animator::Animator (juce::Component& host) : host_ (host)
{
    host_.addComponentListener (this);
}

Animator::~Animator()
{
    *alive_ = false;
    host_.removeComponentListener (this);
    vblank_.reset();
}

double Animator::nowMs() const noexcept
{
    if (manual_)
        return manualMs_;
    return inFrame_ ? frameMs_ : juce::Time::getMillisecondCounterHiRes();
}

void Animator::want (const void* who, bool on)
{
    const auto it = std::find (wants_.begin(), wants_.end(), who);
    if (on)
    {
        if (it != wants_.end())
            return;
        wants_.push_back (who);
    }
    else
    {
        if (it == wants_.end())
            return;
        wants_.erase (it);
    }
    updateAttachment();
}

void Animator::addOnFrame (Subscriber* s)
{
    if (s != nullptr && std::find (subs_.begin(), subs_.end(), s) == subs_.end())
        subs_.push_back (s);
}

void Animator::removeOnFrame (Subscriber* s)
{
    subs_.erase (std::remove (subs_.begin(), subs_.end(), s), subs_.end());
}

void Animator::setManualClock (bool manual)
{
    manual_ = manual;
    updateAttachment();
}

void Animator::componentParentHierarchyChanged (juce::Component&)
{
    updateAttachment();
}

// The attachment exists exactly while somebody wants frames, the clock is the real one and the host has a window.
void Animator::updateAttachment()
{
    const bool need = running() && ! manual_ && host_.getPeer() != nullptr;
    if (need)
    {
        releasePending_ = false;
        if (vblank_ == nullptr)
            vblank_ = std::make_unique<juce::VBlankAttachment> (&host_, [this] (double) { frame (juce::Time::getMillisecondCounterHiRes()); });
        return;
    }

    if (vblank_ == nullptr)
        return;

    if (! inFrame_)
    {
        vblank_.reset();
        return;
    }

    // Called from inside the attachment's own callback: destroy it right after, not under it.
    if (! releasePending_)
    {
        releasePending_ = true;
        const auto alive = alive_;
        juce::MessageManager::callAsync ([this, alive]
        {
            if (! *alive || ! releasePending_)
                return;
            releasePending_ = false;
            if (! running() || manual_ || host_.getPeer() == nullptr)
                vblank_.reset();
        });
    }
}

void Animator::frame (double nowMs)
{
    if (! running())
        return;   // the last owner left; the attachment goes away soon
    frameMs_ = nowMs;
    deliver (nowMs);
}

void Animator::deliver (double nowMs)
{
    ++frames_;
    inFrame_ = true;
    const auto copy = subs_;   // a subscriber may add or remove subscribers
    for (auto* s : copy)
        if (std::find (subs_.begin(), subs_.end(), s) != subs_.end())
            s->onFrame (nowMs);
    inFrame_ = false;
}

void Animator::tickForTest (double ms)
{
    manualMs_ += ms;
    if (! running())
        return;
    frameMs_ = manualMs_;
    deliver (manualMs_);
}

} // namespace bd::plugin::ui
