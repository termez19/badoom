#include "plugin/ui/PicCanvas.h"

#include <algorithm>
#include <cmath>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    const float kGlowR = HandleArt::reach();   // chevrons and their neon reach this far from the centre of a handle

    juce::MouseCursor cursorOf (const PicHandle& h)
    {
        if (h.cursor != juce::MouseCursor::DraggingHandCursor)
            return juce::MouseCursor (h.cursor);   // the panel set its own
        return juce::MouseCursor (HandleArt::cursorFor (PicCanvas::axisOf (h)));
    }

    bool isNodeLike (const PicHandle& h) noexcept { return h.kind == PicHandle::Kind::node || h.kind == PicHandle::Kind::stick; }

    juce::Point<float> tipOf (const PicHandle& h) noexcept
    {
        switch (h.kind)
        {
            case PicHandle::Kind::hline: return { h.a1, h.y };
            case PicHandle::Kind::vline: return { h.x, h.a1 };
            case PicHandle::Kind::node:
            case PicHandle::Kind::stick: break;
        }
        return { h.x, h.y };
    }

    juce::Rectangle<float> boundsOf (const PicHandle& h)
    {
        juce::Rectangle<float> r;
        switch (h.kind)
        {
            case PicHandle::Kind::hline:
                r = { std::min (h.a0, h.a1), h.y, std::abs (h.a1 - h.a0), 0.0f };
                return r.expanded (kGlowR);
            case PicHandle::Kind::vline:
                r = { h.x, std::min (h.a0, h.a1), 0.0f, std::abs (h.a1 - h.a0) };
                return r.expanded (kGlowR);
            case PicHandle::Kind::stick:
                r = juce::Rectangle<float> (juce::Point<float> (h.ax, h.ay), juce::Point<float> (h.x, h.y));
                return r.getUnion (juce::Rectangle<float> (h.x, h.y, 0.0f, 0.0f).expanded (kGlowR)).expanded (2.0f);
            case PicHandle::Kind::node:
                break;
        }
        return juce::Rectangle<float> (h.x, h.y, 0.0f, 0.0f).expanded (kGlowR);
    }

    float lineDistance (const PicHandle& h, juce::Point<float> p) noexcept
    {
        if (h.kind == PicHandle::Kind::hline)
            return (p.x >= std::min (h.a0, h.a1) - 4.0f && p.x <= std::max (h.a0, h.a1) + 4.0f) ? std::abs (p.y - h.y) : 99.0f;
        return (p.y >= std::min (h.a0, h.a1) - 4.0f && p.y <= std::max (h.a0, h.a1) + 4.0f) ? std::abs (p.x - h.x) : 99.0f;
    }

    // The page's pick (S:1684-1688) over a list.
    int pickIn (const std::vector<PicHandle>& hs, juce::Point<float> p)
    {
        auto near = [&] (bool wantNodes, float radius, auto dist)
        {
            int best = PicCanvas::kNone;
            float bd = radius;
            for (const auto& h : hs)
            {
                if (h.hidden || isNodeLike (h) != wantNodes)
                    continue;
                const float d = dist (h);
                if (d < bd)
                {
                    bd = d;
                    best = h.id;
                }
            }
            return best;
        };
        auto dn = [&] (const PicHandle& h) { return p.getDistanceFrom ({ h.x, h.y }); };
        auto dl = [&] (const PicHandle& h) { return lineDistance (h, p); };
        int id = near (true, PicCanvas::kNodeNear, dn);
        if (id == PicCanvas::kNone)
            id = near (false, PicCanvas::kLineNear, dl);
        if (id == PicCanvas::kNone)
            id = near (true, PicCanvas::kNodeFar, dn);
        return id;
    }

    const PicHandle* findId (const std::vector<PicHandle>& hs, int id) noexcept
    {
        for (const auto& h : hs)
            if (h.id == id)
                return &h;
        return nullptr;
    }

    const PicHandle* findMain (const std::vector<PicHandle>& hs) noexcept
    {
        for (const auto& h : hs)
            if (h.main)
                return &h;
        return nullptr;
    }
}

PicCanvas::PicCanvas (UiContext& ctx, int w, int h) : ctx_ (ctx)
{
    setSize (w, h);
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);   // S:1710 .pic { cursor: grab }
}

PicCanvas::~PicCanvas() = default;

HandleArt::Axis PicCanvas::axisOf (const PicHandle& h) noexcept
{
    if (h.axis)
        return *h.axis;
    switch (h.kind)
    {
        case PicHandle::Kind::hline: return HandleArt::Axis::y;
        case PicHandle::Kind::vline: return HandleArt::Axis::x;
        case PicHandle::Kind::node:
        case PicHandle::Kind::stick: break;
    }
    return HandleArt::Axis::xy;
}

int PicCanvas::pickId (juce::Point<float> p) const
{
    return handles ? pickIn (handles(), p) : kNone;
}

// ---- gestures -------------------------------------------------------------------------------------------------------

void PicCanvas::press (juce::Point<float> p)
{
    if (! handles)
        return;
    const auto hs = handles();
    const int id = pickIn (hs, p);
    const PicHandle* h = id != kNone ? findId (hs, id) : nullptr;
    const bool direct = h != nullptr;
    if (h == nullptr)
        h = findMain (hs);   // a press on an empty place moves the main handle, relative
    if (h == nullptr)
        return;

    gesture_ = *h;
    held_ = h->id;
    active_ = held_;
    abs_ = direct;
    moved_ = false;
    last_ = down_ = pointer_ = p;
    totalDx_ = totalDy_ = 0.0f;
    act_ = axisOf (gesture_) == HandleArt::Axis::xy ? HandleArt::Axis::none : axisOf (gesture_);
    if (gesture_.start)
        gesture_.start();
    repaint();
}

void PicCanvas::move (juce::Point<float> p, bool shift)
{
    if (held_ == kNone)
        return;
    const float rawDx = p.x - last_.x, rawDy = p.y - last_.y;
    if (rawDx == 0.0f && rawDy == 0.0f)
        return;   // S:1536
    last_ = pointer_ = p;
    const float k = shift ? kShiftK : 1.0f;

    DragInfo info;
    info.dx = rawDx * k;
    info.dy = rawDy * k;
    totalDx_ += info.dx;
    totalDy_ += info.dy;
    info.totalDx = totalDx_;
    info.totalDy = totalDy_;
    info.pointer = p;
    info.first = ! moved_;
    info.abs = abs_;
    info.shift = shift;

    if (axisOf (gesture_) == HandleArt::Axis::xy)   // which way it goes now, from the steps (the page's trackAct)
    {
        const float ax = std::abs (rawDx), ay = std::abs (rawDy);
        if (ax + ay > 0.3f)
            act_ = ax > ay * 1.5f ? HandleArt::Axis::x : ay > ax * 1.5f ? HandleArt::Axis::y : HandleArt::Axis::xy;
    }

    if (! moved_)
    {
        moved_ = true;
        ctx_.begin();
    }
    if (gesture_.drag)
        gesture_.drag (info);
    repaint();
}

void PicCanvas::release()
{
    if (held_ == kNone)
        return;
    const bool moved = moved_;
    held_ = kNone;
    moved_ = false;
    if (moved)
    {
        if (gesture_.end)
            gesture_.end (false);
        ctx_.end();
    }
    repaint();
}

bool PicCanvas::cancelGesture()
{
    if (held_ == kNone)
        return false;
    const bool moved = moved_;
    held_ = kNone;
    moved_ = false;
    if (moved)
    {
        if (gesture_.end)
            gesture_.end (true);
        ctx_.end();
    }
    repaint();
    return true;
}

void PicCanvas::doubleClick (juce::Point<float> p)
{
    if (! handles)
        return;
    const auto hs = handles();
    const int id = pickIn (hs, p);
    const PicHandle* h = id != kNone ? findId (hs, id) : findMain (hs);
    if (h == nullptr || ! h->dbl)
        return;
    const auto dbl = h->dbl;   // the callback may change what the provider returns
    ctx_.begin();
    dbl();
    ctx_.end();
    repaint();
}

int PicCanvas::indexOfActive (const std::vector<PicHandle>& hs) const
{
    for (size_t i = 0; i < hs.size(); ++i)
        if (hs[i].id == active_ && ! hs[i].hidden && hs[i].key)
            return static_cast<int> (i);
    for (size_t i = 0; i < hs.size(); ++i)
        if (hs[i].main && hs[i].key)
            return static_cast<int> (i);
    return -1;
}

bool PicCanvas::arrow (int lr, int ud, bool shift)
{
    if (! handles || (lr == 0 && ud == 0))
        return false;
    const auto hs = handles();
    const int i = indexOfActive (hs);
    if (i < 0)
        return false;
    const auto key = hs[static_cast<size_t> (i)].key;
    ctx_.begin();
    key (lr, ud, shift);
    ctx_.end();
    repaint();
    return true;
}

void PicCanvas::setHover (juce::Point<float> p)
{
    if (held_ != kNone || ! handles)
        return;
    const auto hs = handles();
    const int id = pickIn (hs, p);
    if (id == hover_)
        return;
    const int old = hover_;
    hover_ = id;
    if (id != kNone)
        active_ = id;
    const PicHandle* h = id != kNone ? findId (hs, id) : nullptr;
    setMouseCursor (h != nullptr ? cursorOf (*h) : juce::MouseCursor (juce::MouseCursor::DraggingHandCursor));
    repaintHandle (old, hs);
    repaintHandle (id, hs);
}

void PicCanvas::clearHover()
{
    if (hover_ == kNone || held_ != kNone)
        return;
    const auto hs = handles ? handles() : std::vector<PicHandle>();
    const int old = hover_;
    hover_ = kNone;
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    repaintHandle (old, hs);
}

void PicCanvas::repaintHandle (int id, const std::vector<PicHandle>& hs)
{
    if (id == kNone)
        return;
    if (const auto* h = findId (hs, id))
        repaint (boundsOf (*h).getSmallestIntegerContainer());
}

// ---- mouse and keys -------------------------------------------------------------------------------------------------

void PicCanvas::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    grabKeyboardFocus();
    press (e.position);
}

void PicCanvas::mouseDrag (const juce::MouseEvent& e) { move (e.position, e.mods.isShiftDown()); }
void PicCanvas::mouseUp (const juce::MouseEvent&) { release(); }
void PicCanvas::mouseMove (const juce::MouseEvent& e) { setHover (e.position); }
void PicCanvas::mouseExit (const juce::MouseEvent&) { clearHover(); }
void PicCanvas::mouseDoubleClick (const juce::MouseEvent& e) { doubleClick (e.position); }

bool PicCanvas::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
        return cancelGesture();   // false when idle: the host closes the panel
    const bool shift = k.getModifiers().isShiftDown();
    const auto code = k.getKeyCode();
    const int lr = code == juce::KeyPress::rightKey ? 1 : code == juce::KeyPress::leftKey ? -1 : 0;
    const int ud = code == juce::KeyPress::upKey ? 1 : code == juce::KeyPress::downKey ? -1 : 0;
    return arrow (lr, ud, shift);
}

// ---- drawing --------------------------------------------------------------------------------------------------------

juce::Rectangle<float> PicCanvas::hintPlate (juce::Point<float> at, float textW, int canvasW)
{
    float tx = at.x + 14.0f, ty = at.y - 16.0f;
    if (tx + textW > static_cast<float> (canvasW) - 4.0f)
        tx = at.x - 14.0f - textW;
    if (tx < 4.0f)
        tx = 4.0f;
    if (ty < 10.0f)
        ty = at.y + 18.0f;
    return { tx - 4.0f, ty - 8.0f, textW + 8.0f, 16.0f };
}

void PicCanvas::drawNode (juce::Graphics& g, const PicHandle& h, bool held, bool hov)
{
    HandleArt::drawHandle (g, { h.x, h.y }, axisOf (h), h.colour, held ? HandleArt::State::drag : hov ? HandleArt::State::hover : HandleArt::State::rest,
                           HandleArt::Shape::ring, held ? act_ : HandleArt::Axis::none, h.off, art_, h.radius);
}

void PicCanvas::drawLine (juce::Graphics& g, const PicHandle& h, bool hotNow)
{
    const auto c = h.off ? juce::Colour (0xff6a6a6a) : juce::Colour (h.colour);
    juce::Path line;
    if (h.kind == PicHandle::Kind::hline)
    {
        line.startNewSubPath (h.a0, h.y);
        line.lineTo (h.a1, h.y);
    }
    else
    {
        line.startNewSubPath (h.x, h.a0);
        line.lineTo (h.x, h.a1);
    }
    if (hotNow && ! h.off)   // S:1681: shadowBlur 6, drawn as two soft wide strokes (a vector, no blur per frame)
    {
        const juce::PathStrokeType soft (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        const juce::PathStrokeType mid (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour (c.withAlpha (0.10f));
        g.strokePath (line, soft);
        g.setColour (c.withAlpha (0.18f));
        g.strokePath (line, mid);
    }
    g.setColour (c.withAlpha (hotNow ? 1.0f : 0.5f));
    g.strokePath (line, juce::PathStrokeType (1.0f));
    // the grip at its end: a dot with the chevrons of the way the line moves
    const auto ax = axisOf (h);
    const bool held = held_ == h.id;
    HandleArt::drawHandle (g, tipOf (h), ax, h.colour, held ? HandleArt::State::drag : hotNow ? HandleArt::State::hover : HandleArt::State::rest,
                           HandleArt::Shape::dot, ax, h.off, art_);
}

void PicCanvas::drawStick (juce::Graphics& g, const PicHandle& h, bool held, bool hov)
{
    const auto c = h.off ? juce::Colour (0xff6a6a6a) : juce::Colour (h.colour);
    juce::Path stick;
    stick.startNewSubPath (h.ax, h.ay);
    stick.lineTo (h.x, h.y);
    const bool hotNow = held || hov;
    if (hotNow && ! h.off)
    {
        g.setColour (c.withAlpha (0.10f));
        g.strokePath (stick, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (c.withAlpha (0.18f));
        g.strokePath (stick, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (c.withAlpha (hotNow ? 1.0f : 0.5f));
    g.strokePath (stick, juce::PathStrokeType (hotNow ? 1.5f : 1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    drawNode (g, h, held, hov);
}

void PicCanvas::paint (juce::Graphics& g)
{
    if (paintPicture)
        paintPicture (g, *this);
    if (! handles)
        return;

    const auto hs = handles();
    const bool idle = held_ == kNone;
    // lines under sticks under nodes; the held one last
    for (int pass = 0; pass < 3; ++pass)
        for (const auto& h : hs)
        {
            if (h.hidden || h.id == held_)
                continue;
            const bool hov = hover_ == h.id && idle;
            if (pass == 0 && (h.kind == PicHandle::Kind::hline || h.kind == PicHandle::Kind::vline))
                drawLine (g, h, hov);
            else if (pass == 1 && h.kind == PicHandle::Kind::stick)
                drawStick (g, h, false, hov);
            else if (pass == 2 && h.kind == PicHandle::Kind::node)
                drawNode (g, h, false, hov);
        }

    if (const auto* h = findId (hs, held_))
    {
        if (! h->hidden)
        {
            if (h->kind == PicHandle::Kind::hline || h->kind == PicHandle::Kind::vline)
                drawLine (g, *h, true);
            else if (h->kind == PicHandle::Kind::stick)
                drawStick (g, *h, true, false);
            else
                drawNode (g, *h, true, false);
        }
        if (gesture_.hint)   // S:1684-1685: the small plate next to the thing in the hand
        {
            const auto text = gesture_.hint();
            if (text.isNotEmpty())
            {
                const auto font = mono (10.0f);
                const float tw = juce::GlyphArrangement::getStringWidth (font, text);
                const auto plate = hintPlate (tipOf (*h), tw, getWidth());
                g.setColour (juce::Colours::black.withAlpha (0.85f));
                g.fillRect (plate);
                g.setColour (grey::t1);
                g.setFont (font);
                g.drawText (text, juce::Rectangle<float> (plate.getX() + 4.0f, plate.getY(), tw + 1.0f, plate.getHeight()),
                            juce::Justification::centredLeft, false);
            }
        }
    }
}

} // namespace bd::plugin::ui
