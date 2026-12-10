#include "plugin/ui/ValueStrip.h"

#include <algorithm>
#include <cmath>

#include "plugin/ui/Panel.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

ValueStrip::ValueStrip (UiContext& ctx, juce::String label, Model m) : ctx_ (ctx), label_ (std::move (label)), m_ (std::move (m))
{
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setSize (382, kHeight);
}

ValueStrip::~ValueStrip() = default;

void ValueStrip::setLabel (juce::String l)
{
    label_ = std::move (l);
    repaint();
}

void ValueStrip::refresh()
{
    repaint();
}

juce::String ValueStrip::valueText() const
{
    if (m_.readout)
        return m_.readout();
    return m_.getU ? juce::String (m_.getU(), 2) : juce::String();
}

double ValueStrip::snapped (double v, double lo, double hi, double step) noexcept
{
    v = std::clamp (v, lo, hi);
    if (step > 0.0)
        v = std::clamp (lo + std::round ((v - lo) / step) * step, lo, hi);
    return v;
}

void ValueStrip::press (juce::Point<float> p)
{
    if (! m_.getU || ! m_.setU)
        return;
    held_ = true;
    moved_ = false;
    startU_ = raw_ = m_.getU();
    last_ = p;
    repaint();
}

void ValueStrip::move (juce::Point<float> p, bool shift)
{
    if (! held_)
        return;
    const float dx = p.x - last_.x, dy = p.y - last_.y;
    if (dx == 0.0f && dy == 0.0f)
        return;
    last_ = p;
    if (! moved_)
    {
        moved_ = true;
        ctx_.begin();
        if (m_.begin)
            m_.begin();
    }
    // right and up = more (the icons, S:1371-1427); the whole range takes px pixels
    const double k = shift ? kShiftK : 1.0;
    const double perPx = (m_.uHi - m_.uLo) / std::max (1.0f, m_.px);
    raw_ = std::clamp (raw_ + (static_cast<double> (dx) - static_cast<double> (dy)) * k * perPx, m_.uLo, m_.uHi);
    m_.setU (snapped (raw_, m_.uLo, m_.uHi, m_.step));
    repaint();
}

void ValueStrip::release()
{
    if (! held_)
        return;
    const bool moved = moved_;
    held_ = moved_ = false;
    if (moved)
    {
        if (m_.end)
            m_.end (false);
        ctx_.end();
    }
    repaint();
}

bool ValueStrip::cancelGesture()
{
    if (! held_)
        return false;
    const bool moved = moved_;
    held_ = moved_ = false;
    if (moved)
    {
        m_.setU (startU_);
        if (m_.end)
            m_.end (true);
        ctx_.end();
    }
    repaint();
    return true;
}

void ValueStrip::doubleClick()
{
    if (! m_.reset)
        return;
    ctx_.begin();
    m_.reset();
    ctx_.end();
    repaint();
}

bool ValueStrip::arrow (int lr, int ud, bool shift)
{
    if (! m_.getU || ! m_.setU)
        return false;
    const int dir = lr != 0 ? lr : ud;
    if (dir == 0)
        return false;
    // continuous: kArrowPx of drag (Shift x0.2); on a grid: one grid step (it cannot go finer)
    const double amount = m_.step > 0.0 ? m_.step
                                        : (m_.uHi - m_.uLo) / std::max (1.0f, m_.px) * kArrowPx * (shift ? kShiftK : 1.0);
    const double v = snapped (m_.getU() + (dir > 0 ? amount : -amount), m_.uLo, m_.uHi, m_.step);
    ctx_.begin();
    if (m_.begin)
        m_.begin();
    m_.setU (v);
    if (m_.end)
        m_.end (false);
    ctx_.end();
    repaint();
    return true;
}

void ValueStrip::paint (juce::Graphics& g)
{
    const float base = static_cast<float> (getHeight()) * 0.5f + 4.0f;
    drawMarked (g, label_, mono (11.0f), (hover_ || held_) ? grey::t2 : grey::t3, grey::t1, 0.0f, base, juce::Justification::left);
    drawMarked (g, valueText(), mono (11.0f), grey::t1, grey::t1, static_cast<float> (getWidth()), base, juce::Justification::right);
}

void ValueStrip::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    grabKeyboardFocus();
    press (e.position);
}

void ValueStrip::mouseDrag (const juce::MouseEvent& e) { move (e.position, e.mods.isShiftDown()); }
void ValueStrip::mouseUp (const juce::MouseEvent&) { release(); }
void ValueStrip::mouseDoubleClick (const juce::MouseEvent&) { doubleClick(); }

void ValueStrip::mouseEnter (const juce::MouseEvent&)
{
    hover_ = true;
    repaint();
}

void ValueStrip::mouseExit (const juce::MouseEvent&)
{
    hover_ = false;
    repaint();
}

bool ValueStrip::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
        return cancelGesture();
    const auto code = k.getKeyCode();
    const int lr = code == juce::KeyPress::rightKey ? 1 : code == juce::KeyPress::leftKey ? -1 : 0;
    const int ud = code == juce::KeyPress::upKey ? 1 : code == juce::KeyPress::downKey ? -1 : 0;
    return arrow (lr, ud, k.getModifiers().isShiftDown());
}

} // namespace bd::plugin::ui
