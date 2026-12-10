// The one animation clock of the UI (PLAN 3.5, 6). It ticks only while some component wants frames: a
// juce::VBlankAttachment lives from the first want(on) to the last want(off), so an idle editor costs 0 frames and
// 0 CPU. Without a window (no peer) there is no attachment and nothing runs. Message thread only.
// Tests and the tool drive it by hand: setManualClock(true), then tickForTest(ms).
#pragma once

#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

namespace bd::plugin::ui
{

class Animator final : private juce::ComponentListener
{
public:
    // Gets every frame (nowMs = the frame time on the clock of Animator::nowMs()). May call want() and
    // remove itself while it runs.
    struct Subscriber
    {
        virtual ~Subscriber() = default;
        virtual void onFrame (double nowMs) = 0;
    };

    // host: the component whose window sets the frame rate (the editor); it outlives the Animator.
    explicit Animator (juce::Component& host);
    ~Animator() override;

    // `who` asks for frames (on) or no longer needs them (off). Any number of owners; the clock runs while at
    // least one wants. Repeated calls with the same value change nothing.
    void want (const void* who, bool on);
    // True while at least one owner wants frames.
    bool running() const noexcept { return ! wants_.empty(); }

    // Milliseconds on one monotonic clock: the time of the current frame inside onFrame, else the clock now.
    double nowMs() const noexcept;

    void addOnFrame (Subscriber*);
    void removeOnFrame (Subscriber*);

    // Manual clock (tests, the tool): no VBlankAttachment is made; nowMs() is the sum of the tickForTest steps.
    void setManualClock (bool manual);
    // One frame of `ms` by hand: runs the subscribers when running(), otherwise nothing happens (0 frames).
    void tickForTest (double ms);
    int framesForTest() const noexcept { return frames_; }
    bool hasAttachmentForTest() const noexcept { return vblank_ != nullptr; }

private:
    void componentParentHierarchyChanged (juce::Component&) override;
    void updateAttachment();
    void frame (double nowMs);
    void deliver (double nowMs);

    juce::Component& host_;
    std::vector<const void*> wants_;
    std::vector<Subscriber*> subs_;
    std::unique_ptr<juce::VBlankAttachment> vblank_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool> (true);
    bool manual_ = false;
    bool inFrame_ = false;
    bool releasePending_ = false;
    double manualMs_ = 0.0, frameMs_ = 0.0;
    int frames_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Animator)
};

} // namespace bd::plugin::ui
