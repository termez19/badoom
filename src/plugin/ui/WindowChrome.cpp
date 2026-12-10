#include "plugin/ui/WindowChrome.h"

#include <cmath>
#include <utility>

namespace bd::plugin::ui
{

namespace
{
    // The macOS window dots (part1.html:76).
    const juce::Colour kRed    { 0xffff5f57 };
    const juce::Colour kYellow { 0xfffebc2e };
    const juce::Colour kGreen  { 0xff28c840 };
    const juce::Colour kMark   { 0x99000000 };   // the x / - / + drawn on a dot while the mouse is over the dots

    juce::Point<int> dotCentre (int i)
    {
        return { WindowChrome::kDotX0 + WindowChrome::kDot / 2 + i * WindowChrome::kDotStep, WindowChrome::kCentreY };
    }

    bool isDot (WindowChrome::Part p)
    {
        return p == WindowChrome::Part::close || p == WindowChrome::Part::minimise || p == WindowChrome::Part::defaultSize;
    }

    // A gear outline: 8 teeth around, a hole in the middle; size = the outer diameter.
    juce::Path gearPath (juce::Point<float> c, float size)
    {
        constexpr int teeth = 8;
        const float rOut = size * 0.5f, rIn = size * 0.36f, rHole = size * 0.16f;
        juce::Path p;
        for (int i = 0; i < teeth * 4; ++i)
        {
            // per tooth: two points out, two points in (a square-ish tooth)
            const float a = juce::MathConstants<float>::twoPi * ((float) i - 0.5f) / (float) (teeth * 4);
            const float r = (i % 4 == 0 || i % 4 == 1) ? rOut : rIn;
            const juce::Point<float> q { c.x + r * std::sin (a), c.y - r * std::cos (a) };
            if (i == 0)
                p.startNewSubPath (q);
            else
                p.lineTo (q);
        }
        p.closeSubPath();
        p.addEllipse (c.x - rHole, c.y - rHole, 2.0f * rHole, 2.0f * rHole);
        return p;
    }
} // namespace

WindowChrome::WindowChrome()
{
    setBounds (bounds());
    setOpaque (false);
    setInterceptsMouseClicks (true, false);
}

void WindowChrome::setOnWindow (Callbacks callbacks)
{
    callbacks_ = std::move (callbacks);
    wired_ = true;
}

juce::Rectangle<int> WindowChrome::partBounds (Part part)
{
    const auto square = [] (juce::Point<int> c, int side) {
        return juce::Rectangle<int> (side, side).withCentre (c);
    };
    switch (part)
    {
        case Part::close:       return square (dotCentre (0), kDotHit);
        case Part::minimise:    return square (dotCentre (1), kDotHit);
        case Part::defaultSize: return square (dotCentre (2), kDotHit);
        case Part::settings:    return square ({ kGearCx, kCentreY }, kGearHit);
        case Part::none:
        case Part::drag:        break;
    }
    return {};
}

WindowChrome::Part WindowChrome::partAt (juce::Point<int> p) const
{
    if (! getLocalBounds().contains (p))
        return Part::none;
    for (auto part : { Part::close, Part::minimise, Part::defaultSize, Part::settings })
        if (partBounds (part).contains (p))
            return part;
    return Part::drag;
}

WindowChrome* WindowChrome::findIn (juce::Component& root)
{
    if (auto* c = dynamic_cast<WindowChrome*> (&root))
        return c;
    for (auto* child : root.getChildren())
        if (auto* c = findIn (*child))
            return c;
    return nullptr;
}

void WindowChrome::paint (juce::Graphics& g)
{
    const bool overDots = isDot (hover_);
    const juce::Colour colours[] = { kRed, kYellow, kGreen };
    for (int i = 0; i < 3; ++i)
    {
        const auto c = dotCentre (i).toFloat();
        const float r = (float) kDot * 0.5f;
        g.setColour (colours[i]);
        g.fillEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r);
        if (! overDots)
            continue;
        // the macOS marks: x, -, + (only while the mouse is over the dots)
        g.setColour (kMark);
        const float m = 2.5f;
        if (i == 0)
        {
            g.drawLine (c.x - m, c.y - m, c.x + m, c.y + m, 1.2f);
            g.drawLine (c.x - m, c.y + m, c.x + m, c.y - m, 1.2f);
        }
        else
        {
            g.drawLine (c.x - m, c.y, c.x + m, c.y, 1.2f);
            if (i == 2)
                g.drawLine (c.x, c.y - m, c.x, c.y + m, 1.2f);
        }
    }

    // the gear: grey t3, hover t1 (the glyphs of the logo line, VISUAL.md section 7)
    g.setColour (hover_ == Part::settings ? grey::t1 : grey::t3);
    g.strokePath (gearPath ({ (float) kGearCx, (float) kCentreY }, (float) kGear),
                  juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void WindowChrome::setHover (Part part)
{
    if (part == Part::drag)
        part = Part::none;
    if (part == hover_)
        return;
    const bool repaintAll = isDot (part) != isDot (hover_);
    const auto old = hover_;
    hover_ = part;
    if (repaintAll)
        repaint (partBounds (Part::close).getUnion (partBounds (Part::defaultSize)));
    repaint (partBounds (old));
    repaint (partBounds (part));
}

void WindowChrome::mouseMove (const juce::MouseEvent& e)
{
    setHover (partAt (e.getPosition()));
    setMouseCursor (juce::MouseCursor::NormalCursor);
}

void WindowChrome::mouseExit (const juce::MouseEvent&)
{
    setHover (Part::none);
}

juce::Component* WindowChrome::window() const
{
    if (! wired_)
        return nullptr;
    auto* top = getTopLevelComponent();
    return top != nullptr && top != this && top->isOnDesktop() ? top : nullptr;
}

void WindowChrome::mouseDown (const juce::MouseEvent& e)
{
    pressed_ = partAt (e.getPosition());
    dragging_ = false;
    if (pressed_ == Part::drag)
    {
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        if (auto* w = window())
        {
            dragger_.startDraggingComponent (w, e);
            dragging_ = true;
        }
    }
}

void WindowChrome::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging_)
        return;
    if (auto* w = window())
        dragger_.dragComponent (w, e, nullptr);
}

void WindowChrome::mouseUp (const juce::MouseEvent& e)
{
    const auto down = std::exchange (pressed_, Part::none);
    dragging_ = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    // a button fires when the press and the release are on it (a press that slides off cancels)
    if (down != Part::drag && down != Part::none && partAt (e.getPosition()) == down)
        fire (down);
}

void WindowChrome::fire (Part part)
{
    const auto call = [] (const std::function<void()>& f) {
        if (f)
            f();
    };
    switch (part)
    {
        case Part::close:       call (callbacks_.close); break;
        case Part::minimise:    call (callbacks_.minimise); break;
        case Part::defaultSize: call (callbacks_.defaultSize); break;
        case Part::settings:    call (callbacks_.settings); break;
        case Part::none:
        case Part::drag:        break;
    }
}

juce::String WindowChrome::getTooltip()
{
    switch (hover_)
    {
        case Part::close:       return "quit";
        case Part::minimise:    return "minimise";
        case Part::defaultSize: return "default size";
        case Part::settings:    return "audio and midi settings";
        case Part::none:
        case Part::drag:        break;
    }
    return {};
}

} // namespace bd::plugin::ui
