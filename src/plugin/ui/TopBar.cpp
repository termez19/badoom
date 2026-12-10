#include "plugin/ui/TopBar.h"

#include <cmath>

namespace bd::plugin::ui
{

// ====================================================================================================================
// FlatButton
// ====================================================================================================================

FlatButton::FlatButton (Flat k) : kind_ (k)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void FlatButton::invalidate()
{
    const auto r = getLocalBounds();
    if (repaintHookForTest)
        repaintHookForTest (r);
    repaint (r);
}

void FlatButton::setEnabled (bool e)
{
    if (enabled_ == e)
        return;
    enabled_ = e;
    setMouseCursor (e ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    invalidate();
}

void FlatButton::setOn (bool o)
{
    if (on_ == o)
        return;
    on_ = o;
    invalidate();
}

void FlatButton::setOpen (bool o)
{
    if (open_ == o)
        return;
    open_ = o;
    invalidate();
}

void FlatButton::setGlyph (GlyphFn fn)
{
    glyph_ = std::move (fn);
    invalidate();
}

IconLook FlatButton::look() const
{
    IconLook l;
    if (! enabled_)
        l.state = IconLook::dis;
    else if (open_)
        l.state = IconLook::open;
    else if (on_ || pressed_)
        l.state = IconLook::on;
    else if (hover_)
        l.state = IconLook::hover;
    else
        l.state = IconLook::off;
    l.amount = (l.state == IconLook::on || l.state == IconLook::open) ? 1.0f : 0.0f;
    return l;
}

void FlatButton::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const IconLook lk = look();
    // Flat buttons are #e6e6e6, only a switched-on snap takes the pitch hue (S:169).
    const auto hue = (kind_ == Flat::snap) ? colourOf (Hue::pitch) : grey::t1;

    // The page row: the glyph 80 % of the button (max 108); the 38 px buttons of the logo line: 30 px (part1.html:126).
    const bool small = b.getHeight() <= static_cast<float> (frame::buttonH);
    const float gw = small ? 30.0f : std::min (0.8f * b.getWidth(), 108.0f), gh = gw * 14.0f / 26.0f;
    const juce::Rectangle<float> r (b.getCentreX() - gw * 0.5f, b.getCentreY() - gh * 0.5f, gw, gh);
    if (glyph_)
        glyph_ (g, kind_, r, lk);
    else
    {
        g.setColour (inkFor (hue, lk.state));
        g.drawLine (r.getX(), r.getCentreY(), r.getRight(), r.getCentreY(), 1.6f);
    }

    if (open_)   // help: the underline of an open panel (S:98-99; in the logo line 8 px from the sides, part1.html:127)
    {
        const float x = small ? b.getX() + 8.0f : b.getX() + b.getWidth() * 0.14f;
        const float w = small ? b.getWidth() - 16.0f : b.getWidth() * 0.72f, y = b.getBottom() - 4.0f;
        g.setColour (hue.withAlpha (0.22f));
        g.fillRect (x - 1.0f, y - 1.5f, w + 2.0f, 4.0f);
        g.setColour (hue);
        g.fillRect (x, y, w, 1.0f);
    }
}

void FlatButton::mouseEnter (const juce::MouseEvent&)
{
    if (hover_)
        return;
    hover_ = true;
    invalidate();
}

void FlatButton::mouseExit (const juce::MouseEvent&)
{
    if (! hover_)
        return;
    hover_ = false;
    invalidate();
}

void FlatButton::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown() || ! enabled_)
        return;
    pressed_ = true;
    if (kind_ == Flat::play)
    {
        invalidate();
        if (onPress)
            onPress (true);
    }
}

void FlatButton::mouseUp (const juce::MouseEvent& e)
{
    if (! pressed_)
        return;
    pressed_ = false;
    if (kind_ == Flat::play)
    {
        invalidate();
        if (onPress)
            onPress (false);
        return;
    }
    if (enabled_ && getLocalBounds().contains (e.getPosition()) && onClick)
        onClick();
}

// ====================================================================================================================
// TopBar
// ====================================================================================================================

// The parent of the five flat buttons: equal cells over its width (52 px each in frame::buttonRow()).
class TopBar::ButtonRow final : public juce::Component
{
public:
    explicit ButtonRow (std::array<std::unique_ptr<FlatButton>, 5>& f) : flats_ (f)
    {
        setInterceptsMouseClicks (false, true);
    }

    void resized() override
    {
        const int n = static_cast<int> (flats_.size()), w = getWidth(), h = getHeight();
        for (int i = 0; i < n; ++i)
        {
            const int x0 = w * i / n, x1 = w * (i + 1) / n;
            if (auto& f = flats_[static_cast<std::size_t> (i)])
                f->setBounds (x0, 0, x1 - x0, h);
        }
    }

private:
    std::array<std::unique_ptr<FlatButton>, 5>& flats_;
};

TopBar::TopBar (UiContext& ctx) : ctx_ (ctx)
{
    setInterceptsMouseClicks (false, true);   // the gaps of the grid are not the bar's
    for (std::size_t i = 0; i < icons_.size(); ++i)
    {
        const auto s = static_cast<Setting> (i);
        icons_[i] = std::make_unique<IconControl> (ctx_, s, makeAxis (s, ctx_, [this, i] {
            if (icons_[i] != nullptr)
                icons_[i]->refresh();
        }));
        icons_[i]->onTap = [this] (Setting set) {
            if (onPanel)
                onPanel (set, icon (set).getBounds() + getPosition());
        };
        addAndMakeVisible (*icons_[i]);
    }
    buttons_ = std::make_unique<ButtonRow> (flats_);
    for (std::size_t i = 0; i < flats_.size(); ++i)
    {
        flats_[i] = std::make_unique<FlatButton> (static_cast<Flat> (i));
        buttons_->addAndMakeVisible (*flats_[i]);
    }
    flat (Flat::snap).onClick = [this] { if (onSnap) onSnap(); };
    flat (Flat::undo).onClick = [this] { if (onUndo) onUndo(); };
    flat (Flat::redo).onClick = [this] { if (onRedo) onRedo(); };
    flat (Flat::help).onClick = [this] { if (onHelp) onHelp(); };
    flat (Flat::play).onPress = [this] (bool down) { if (onPlay) onPlay (down); };
    setUndoState (false, false);
}

TopBar::~TopBar()
{
    // The buttons go before their row; the row may still sit in the owner's frame (it removes itself on deletion).
    for (auto& f : flats_)
        f.reset();
    buttons_.reset();
}

juce::Component& TopBar::buttons() noexcept
{
    return *buttons_;
}

void TopBar::setGlyphs (IconControl::GlyphFn settings, FlatButton::GlyphFn flatsFn)
{
    for (auto& i : icons_)
        i->setGlyph (settings);
    for (auto& f : flats_)
        f->setGlyph (flatsFn);
}

void TopBar::setOpen (std::optional<Setting> s)
{
    for (std::size_t i = 0; i < icons_.size(); ++i)
        icons_[i]->setOpen (s.has_value() && static_cast<std::size_t> (*s) == i);
}

void TopBar::setHelpOpen (bool o)
{
    flat (Flat::help).setOpen (o);
}

void TopBar::setUndoState (bool canUndo, bool canRedo)
{
    flat (Flat::undo).setEnabled (canUndo);
    flat (Flat::redo).setEnabled (canRedo);
}

void TopBar::setSnap (bool on)
{
    flat (Flat::snap).setOn (on);
}

void TopBar::resized()
{
    // iconPos (part4.html:150): cell i at (i % 4) * 105, (i / 4) * 114 of the grid, 93 x 96; the icon 88 high in it.
    for (int i = 0; i < 8; ++i)
    {
        const auto cell = frame::iconCell (i) - frame::iconGrid().getPosition();
        icons_[static_cast<std::size_t> (i)]->setBounds (cell.getX(), cell.getY() + iconTop, cell.getWidth(), iconH);
    }
}

} // namespace bd::plugin::ui
