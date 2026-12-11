#include "Gesture.h"

#include <cmath>

namespace bd::plugin::ui
{

void ParamTouch::set (ParamBinding& b, double value)
{
    if (std::abs (b.plain() - value) < 1.0e-6)
        return;
    touch (b);
    b.set (value);
}

void ParamTouch::touch (ParamBinding& b)
{
    for (const auto& it : items_)
        if (it.b == &b)
            return;
    b.begin();
    items_.push_back ({ &b, b.plain() });
}

void ParamTouch::finish (bool cancel)
{
    for (auto& it : items_)
    {
        if (cancel)
            it.b->set (it.start);
        it.b->end();
    }
    items_.clear();
}

void putValue (ParamBinding& b, double value)
{
    b.begin();
    b.set (value);
    b.end();
}

void DragHold::grab()
{
    start = b->plain();
    open = false;
}

void DragHold::drive (double value)
{
    if (! open)
    {
        b->begin();
        open = true;
    }
    b->set (value);
}

void DragHold::finish (bool cancel)
{
    if (! open)
        return;
    if (cancel)
        b->set (start);
    b->end();
    open = false;
}

}   // namespace bd::plugin::ui
