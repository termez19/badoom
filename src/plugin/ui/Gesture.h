// The host side of a UI gesture over ParamBinding (UiContext.h): one shared implementation of what the panels each kept
// a copy of. A drag is begin(), set() many times, end(): the host (and the undo history) sees one gesture per parameter.
// The order of the calls to the host is the same as in the old copies (tests/plugin/test_ui_gesture.cpp compares them).
// Not on the audio thread: it uses std::vector.
#pragma once

#include <vector>

#include "UiContext.h"

namespace bd::plugin::ui
{

// The parameters one drag touches: each is begun at its first touch, all are ended together (one host gesture each).
// Replaces:
//   Touch { open[5] }  PanelClip.cpp:44-71   (the same with open[4]: PanelWave.cpp:76-103)  -> set(b, v), end()
//   ParamGesture       PanelDirt.h:34-50, PanelDirt.cpp:58-76 (PanelGlide takes it)         -> touch(b), finish(cancel)
// The old Touch stopped opening gestures after 4 or 5 parameters (set without begin); this one has no limit.
class ParamTouch
{
public:
    // Skips a value that is already there (within 1e-6, as Touch::set did: no begin, no set). Otherwise begins the
    // parameter on its first touch, then sets the value. Call order to the host: begin (first time only), set.
    void set (ParamBinding& b, double value);

    // Begins the parameter on its first touch and remembers its value for cancel() (ParamGesture::touch). The caller
    // then calls b.set() itself. A parameter already touched: nothing.
    void touch (ParamBinding& b);

    // Closes every opened gesture in the order of the first touch: end() per parameter (Touch::end).
    void end() { finish (false); }

    // Puts the start values back and closes every gesture: per parameter set(start), end() (ParamGesture::finish (true)).
    void cancel() { finish (true); }

    // ParamGesture::finish (cancel).
    void finish (bool cancel);

    bool active() const noexcept { return ! items_.empty(); }

private:
    struct Item
    {
        ParamBinding* b;
        double start;
    };
    std::vector<Item> items_;
};

// One complete gesture of one parameter: begin, set, end (PanelWide.cpp:298, PanelLayer.cpp:290 LayerTick::put,
// LayerNoise.cpp:422 put). LayerSample::putOne (LayerSample.cpp:343) also wraps it in ctx.begin()/ctx.end(): that stays
// at the caller.
void putValue (ParamBinding& b, double value);

// A parameter a drag has in its hands: opened at the first move, the start value kept for Esc. Replaces Hold and
// grab/drive/finishDrag (PanelLayer.h:116-127, PanelLayer.cpp:297-325; the same line by line LayerNoise.h:129-140,
// LayerNoise.cpp:429-457).
struct DragHold
{
    ParamBinding* b = nullptr;
    double start = 0.0;
    bool open = false;

    void grab();                  // remember the start value (nothing is sent to the host)
    void drive (double value);    // begin on the first call, then set
    void finish (bool cancel);    // when open: cancel puts the start value back (set), then end; not open: nothing
};

// finish() of every hold of a list in order (finishDrag of the old panels: for (auto& h : held_) ...).
template <typename Holds>
void finishDrag (Holds& holds, bool cancel)
{
    for (auto& h : holds)
        h.finish (cancel);
}

}   // namespace bd::plugin::ui
