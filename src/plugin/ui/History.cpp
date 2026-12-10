#include "plugin/ui/History.h"

#include <string>
#include <utility>

#include "core/json.h"
#include "core/sound_spec.h"

namespace bd::plugin::ui
{

namespace
{
// The curves as the state writes them, but without the sample (compared by pointer: the b64 of 3 s is half a megabyte).
std::string curvesText (const SoundSpec& spec)
{
    SoundSpec copy = spec;   // the sample is a shared_ptr, so this copy is cheap
    copy.layer.hit.sample.reset();
    return json::write (toJson (copy));
}
} // namespace

History::History (Processor& processor) : processor_ (processor) {}

bool History::sameSnapshot (const state::Snapshot& a, const state::Snapshot& b)
{
    if (a.values.size() != b.values.size())
        return false;
    for (std::size_t i = 0; i < a.values.size(); ++i)
        if (a.values[i].def != b.values[i].def || a.values[i].plain != b.values[i].plain)   // both snapped: exact compare
            return false;
    if (a.curves.layer.hit.sample != b.curves.layer.hit.sample)
        return false;
    return curvesText (a.curves) == curvesText (b.curves);
}

void History::begin()
{
    if (depth_++ == 0)
        before_ = processor_.captureSnapshot();
}

void History::end()
{
    if (depth_ == 0)
        return;   // unbalanced: nothing was started
    if (--depth_ > 0)
        return;

    auto after = processor_.captureSnapshot();
    if (sameSnapshot (before_, after))
    {
        before_ = {};
        return;
    }
    undo_.push_back ({ std::move (before_), std::move (after) });
    before_ = {};
    if (undo_.size() > kMaxSteps)
        undo_.pop_front();
    redo_.clear();
    changed();
}

bool History::undo()
{
    if (depth_ > 0 || undo_.empty())
        return false;
    Step step = std::move (undo_.back());
    undo_.pop_back();
    processor_.applySnapshot (step.before);
    redo_.push_back (std::move (step));
    changed();
    return true;
}

bool History::redo()
{
    if (depth_ > 0 || redo_.empty())
        return false;
    Step step = std::move (redo_.back());
    redo_.pop_back();
    processor_.applySnapshot (step.after);
    undo_.push_back (std::move (step));
    changed();
    return true;
}

void History::changed() const
{
    if (onChange_)
        onChange_();
}

} // namespace bd::plugin::ui
