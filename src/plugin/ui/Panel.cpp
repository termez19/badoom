#include "plugin/ui/Panel.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

// ---- marked text ---------------------------------------------------------------------------------------------------

juce::String emph (const juce::String& value)
{
    return juce::String::charToString (emphBegin) + value + juce::String::charToString (emphEnd);
}

juce::String stripEmph (const juce::String& marked)
{
    return marked.removeCharacters (juce::String::charToString (emphBegin) + juce::String::charToString (emphEnd));
}

void drawMarked (juce::Graphics& g, const juce::String& marked, juce::Font font, juce::Colour base, juce::Colour value,
                 float x, float baselineY, juce::Justification align)
{
    struct Run
    {
        juce::String text;
        bool isValue;
        float w;
    };
    std::vector<Run> runs;
    juce::String cur;
    bool inValue = false;
    auto flush = [&]
    {
        if (cur.isNotEmpty())
            runs.push_back ({ cur, inValue, juce::GlyphArrangement::getStringWidth (font, cur) });
        cur = {};
    };
    for (auto it = marked.getCharPointer(); ! it.isEmpty(); ++it)
    {
        const auto c = *it;
        if (c == emphBegin || c == emphEnd)
        {
            flush();
            inValue = c == emphBegin;
        }
        else
            cur += juce::String::charToString (c);
    }
    flush();

    float total = 0.0f;
    for (const auto& r : runs)
        total += r.w;
    float px = align.testFlags (juce::Justification::right) ? x - total : x;

    g.setFont (font);
    for (const auto& r : runs)
    {
        g.setColour (r.isValue ? value : base);
        g.drawSingleLineText (r.text, juce::roundToInt (px), juce::roundToInt (baselineY), juce::Justification::left);
        px += r.w;
    }
}

// ---- Panel ---------------------------------------------------------------------------------------------------------

Panel::Panel (juce::String name, int contentW, int contentH) : juce::Component (name)
{
    setWantsKeyboardFocus (true);
    setSize (outerW (contentW), outerH (contentH));
}

Panel::~Panel() = default;

void Panel::setName (const juce::String& n)
{
    if (n == getName())
        return;
    juce::Component::setName (n);
    repaint (headBounds());
}

void Panel::refreshReadout()
{
    repaint (headBounds());
}

juce::Rectangle<int> Panel::headBounds() const
{
    return { kBorder + kPadSide, kBorder + kPadTop, getWidth() - 2 * (kBorder + kPadSide), kHeadH };
}

juce::Rectangle<int> Panel::contentBounds() const
{
    const auto h = headBounds();
    return { h.getX(), h.getBottom(), h.getWidth(), std::max (0, getHeight() - kBorder - kPadBottom - h.getBottom()) };
}

void Panel::setContentSize (int contentW, int contentH)
{
    setSize (outerW (contentW), outerH (contentH));
}

void Panel::resized()
{
    layoutContent (contentBounds());
}

void Panel::setFramed (bool f)
{
    if (framed_ == f)
        return;
    framed_ = f;
    repaint();
}

void Panel::paint (juce::Graphics& g)
{
    if (framed_)
    {
        // S:49: rgba(0,0,0,.96), 1 px #262626 border inside the box.
        g.fillAll (juce::Colours::black.withAlpha (0.96f));
        g.setColour (grey::line);
        g.drawRect (getLocalBounds(), kBorder);
    }
    else
        g.fillAll (grey::bg);   // the slot (part1.html:133): #000, the border transparent

    // S:172-175: name left, readout right, one baseline. The line box of 13 px mono puts it ~13 px under the top.
    const auto head = headBounds();
    const float base = static_cast<float> (head.getY()) + 13.0f;
    drawMarked (g, getName(), mono (13.0f).withExtraKerningFactor (0.02f), grey::t1, grey::t1, static_cast<float> (head.getX()), base,
                juce::Justification::left);
    const auto ro = readout();
    if (ro.isNotEmpty())
        drawMarked (g, ro, mono (11.0f), grey::t3, grey::t1, static_cast<float> (head.getRight()), base, juce::Justification::right);

    paintContent (g, contentBounds());
}

// ---- PanelHost -----------------------------------------------------------------------------------------------------

PanelHost::PanelHost()
{
    setInterceptsMouseClicks (false, true);   // only the shown panels take the mouse
    setWantsKeyboardFocus (false);
}

PanelHost::~PanelHost()
{
    listen (false);
    for (Panel* p : { popup_, slotPanel_ })
        if (p != nullptr)
        {
            p->removeComponentListener (this);
            removeChildComponent (p);
        }
}

juce::Point<int> PanelHost::placement (int panelW, juce::Rectangle<int> iconBounds, int frameW)
{
    // S:1399: left = round(clamp(icon centre - w / 2, 8, max(8, frame - w - 8))), top = icon bottom + 4.
    const float wanted = iconBounds.toFloat().getCentreX() - static_cast<float> (panelW) * 0.5f;
    const float hi = static_cast<float> (std::max (kEdge, frameW - panelW - kEdge));
    const int x = juce::roundToInt (juce::jlimit (static_cast<float> (kEdge), hi, wanted));
    return { x, iconBounds.getBottom() + kGap };
}

juce::Point<int> PanelHost::slotPlacement (int panelW, juce::Rectangle<int> slot)
{
    // part4.html:168-170: left = ix + Math.round((420 - w) / 2), top = iy. JS rounds .5 up.
    const int x = slot.getX() + static_cast<int> (std::floor (static_cast<double> (slot.getWidth() - panelW) * 0.5 + 0.5));
    return { x, slot.getY() };
}

void PanelHost::setSlot (juce::Rectangle<int> s)
{
    repaint (slot_);
    slot_ = s;
    repaint (slot_);
    if (slotPanel_ != nullptr && ! slot_.isEmpty())
        slotPanel_->setTopLeftPosition (slotPlacement (slotPanel_->getWidth(), slot_));
}

void PanelHost::listen (bool on)
{
    if (on == listening_)
        return;
    listening_ = on;
    if (on)
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    else
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void PanelHost::show (Panel& panel, juce::Point<int> topLeft, bool framed)
{
    panel.addComponentListener (this);
    panel.setFramed (framed);
    addChildComponent (panel);
    panel.setTopLeftPosition (topLeft);
    panel.setVisible (true);
    panel.toFront (false);
    panel.grabKeyboardFocus();   // Esc reaches the host through the panel; without a window this does nothing
}

void PanelHost::hide (Panel& p)
{
    p.removeComponentListener (this);
    p.setVisible (false);
    removeChildComponent (&p);
}

void PanelHost::open (Panel& panel, juce::Rectangle<int> iconBounds)
{
    if (slot_.isEmpty() || popup_ == &panel)   // no slot, or the open popup: it is placed again as a popup
    {
        openPopup (panel, iconBounds);
        return;
    }
    if (slotPanel_ == &panel)
    {
        close();   // a popup over it goes, as the press on an icon outside it would
        panel.setTopLeftPosition (slotPlacement (panel.getWidth(), slot_));
        return;
    }

    close();
    if (Panel* old = slotPanel_)
    {
        slotPanel_ = nullptr;
        hide (*old);
        if (onOpenChange)
            onOpenChange (*old, false);
    }
    slotPanel_ = &panel;
    show (panel, slotPlacement (panel.getWidth(), slot_), false);
    if (popup_ == nullptr)
        listen (false);
    if (onOpenChange)
        onOpenChange (panel, true);
}

void PanelHost::openPopup (Panel& panel, juce::Rectangle<int> anchor)
{
    anchor_ = anchor;
    if (popup_ == &panel)
    {
        panel.setTopLeftPosition (placement (panel.getWidth(), anchor_, getWidth()));
        return;
    }
    if (slotPanel_ == &panel)
        return;   // the panel of the slot is shown already; it does not become a popup

    close();
    popup_ = &panel;
    show (panel, placement (panel.getWidth(), anchor_, getWidth()), true);
    listen (true);
    if (onOpenChange)
        onOpenChange (panel, true);
}

void PanelHost::close()
{
    if (popup_ == nullptr)
        return;
    Panel& p = *popup_;
    popup_ = nullptr;
    listen (false);
    hide (p);
    if (onOpenChange)
        onOpenChange (p, false);
}

void PanelHost::closeAll()
{
    close();
    if (Panel* p = slotPanel_)
    {
        slotPanel_ = nullptr;
        hide (*p);
        if (onOpenChange)
            onOpenChange (*p, false);
    }
}

void PanelHost::toggle (Panel& panel, juce::Rectangle<int> iconBounds)
{
    if (slot_.isEmpty())
    {
        togglePopup (panel, iconBounds);
        return;
    }
    open (panel, iconBounds);   // the slot panel never closes: a second tap keeps it (and closes a popup over it)
}

void PanelHost::togglePopup (Panel& panel, juce::Rectangle<int> anchor)
{
    if (popup_ == &panel)
        close();
    else
        openPopup (panel, anchor);
}

bool PanelHost::handlePress (juce::Point<int> pos, bool onPanel)
{
    if (popup_ == nullptr)
        return false;
    if (onPanel || popup_->getBounds().contains (pos) || anchor_.contains (pos))
        return false;
    close();
    return true;
}

void PanelHost::paintOverChildren (juce::Graphics& g)
{
    if (slot_.isEmpty())
        return;
    g.setColour (grey::frame);
    g.drawRect (slot_, 1);
}

bool PanelHost::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey && popup_ != nullptr)
    {
        close();
        return true;
    }
    return false;
}

void PanelHost::mouseDown (const juce::MouseEvent& e)
{
    if (popup_ == nullptr)
        return;
    const auto* src = e.originalComponent;
    const bool onPanel = src != nullptr && (src == popup_ || popup_->isParentOf (src));
    juce::Point<int> pos;
    if (src != nullptr && src->getPeer() != nullptr && src->getPeer() == getPeer())
        pos = getLocalPoint (src, e.getPosition());
    else
        pos = { -100000, -100000 };   // another window or no peer: outside
    handlePress (pos, onPanel);
}

void PanelHost::componentBeingDeleted (juce::Component& c)
{
    if (&c == popup_)
    {
        popup_ = nullptr;
        listen (false);
    }
    if (&c == slotPanel_)
        slotPanel_ = nullptr;
}

} // namespace bd::plugin::ui
