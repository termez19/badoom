// Undo / redo of the editor (PLAN 3.12, S:557-565): one step per gesture over the processor's snapshots (3.6).
// begin() at the start of a gesture takes the 'before' snapshot, end() takes the 'after' one and records the step when
// they differ. The sample is shared by pointer, never copied. Message thread only; nothing here touches the audio thread.
#pragma once

#include <cstddef>
#include <deque>
#include <functional>
#include <utility>

#include "plugin/PluginProcessor.h"
#include "plugin/StateCodec.h"

namespace bd::plugin::ui
{

class History final
{
public:
    static constexpr std::size_t kMaxSteps = 200;   // S:561

    explicit History (Processor& processor);

    // Gestures may nest (a drag inside a drag of another control): only the outermost pair records a step.
    void begin();
    void end();
    bool gestureOpen() const noexcept { return depth_ > 0; }

    // Apply the 'before' (undo) or the 'after' (redo) of the step. false: a gesture is open (S:564-565) or nothing to do.
    bool undo();
    bool redo();
    bool canUndo() const noexcept { return ! undo_.empty(); }
    bool canRedo() const noexcept { return ! redo_.empty(); }

    // The number of steps behind / ahead of the cursor (tests).
    std::size_t undoCount() const noexcept { return undo_.size(); }

    // Called after every change of canUndo / canRedo (the TopBar buttons). Empty function = none.
    void setOnChange (std::function<void()> fn) { onChange_ = std::move (fn); }

    // The same test the step recorder uses: 52 values, the curves JSON without the sample, the sample pointer.
    static bool sameSnapshot (const state::Snapshot& a, const state::Snapshot& b);

private:
    struct Step
    {
        state::Snapshot before, after;
    };

    void changed() const;

    Processor& processor_;
    std::deque<Step> undo_, redo_;   // redo_: the back is the next step to redo
    state::Snapshot before_;
    int depth_ = 0;
    std::function<void()> onChange_;
};

} // namespace bd::plugin::ui
