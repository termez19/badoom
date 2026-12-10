#include "plugin/ui/ModeRow.h"

#include <algorithm>
#include <cmath>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    // S:188: drop-shadow(0 0 3px C) drop-shadow(0 0 8px C at 70 %) of the glyph strokes.
    constexpr GlowRecipe kModeGlow { { { { 8.0f, 1.3f, 0.7f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };

    juce::Font nameFont() { return mono (11.0f).withExtraKerningFactor (0.06f); }
}

ModeRow::ModeRow (juce::Colour colour) : colour_ (colour)
{
    setSize (382, kHeight);
}

ModeRow::~ModeRow() = default;

void ModeRow::setOptions (std::vector<Option> o, juce::String defaultBlurb)
{
    options_ = std::move (o);
    defaultBlurb_ = std::move (defaultBlurb);
    on_.assign (options_.size(), false);
    hover_ = pressed_ = -1;
    layout();
    repaint();
}

void ModeRow::setColour (juce::Colour c)
{
    colour_ = c;
    ++layoutGen_;   // the glow images are of the old colour
    glow_.clear();
    repaint();
}

void ModeRow::setOn (int i, bool on)
{
    if (i < 0 || i >= count() || on_[static_cast<size_t> (i)] == on)
        return;
    on_[static_cast<size_t> (i)] = on;
    repaint (slots_[static_cast<size_t> (i)].bounds.expanded (12));
}

bool ModeRow::isOn (int i) const
{
    return i >= 0 && i < count() && on_[static_cast<size_t> (i)];
}

void ModeRow::setSelected (int index)
{
    for (int i = 0; i < count(); ++i)
        setOn (i, i == index);
}

int ModeRow::selected() const
{
    for (int i = 0; i < count(); ++i)
        if (on_[static_cast<size_t> (i)])
            return i;
    return -1;
}

void ModeRow::setDim (int i, bool dim)
{
    if (i < 0 || i >= count() || options_[static_cast<size_t> (i)].dim == dim)
        return;
    options_[static_cast<size_t> (i)].dim = dim;
    repaint (slots_[static_cast<size_t> (i)].bounds.expanded (12));
}

void ModeRow::click (int i)
{
    if (i >= 0 && i < count() && onSelect)
        onSelect (i);
}

int ModeRow::indexAt (juce::Point<int> p) const
{
    for (int i = 0; i < count(); ++i)
        if (slots_[static_cast<size_t> (i)].bounds.contains (p))
            return i;
    return -1;
}

juce::Rectangle<int> ModeRow::buttonBounds (int i) const
{
    return i >= 0 && i < count() ? slots_[static_cast<size_t> (i)].bounds : juce::Rectangle<int>();
}

juce::String ModeRow::blurbShown() const
{
    return hover_ >= 0 && hover_ < count() ? options_[static_cast<size_t> (hover_)].blurb : defaultBlurb_;
}

void ModeRow::setHover (int i)
{
    if (i == hover_)
        return;
    const int old = hover_;
    hover_ = i;
    for (int k : { old, i })
        if (k >= 0 && k < count())
            repaint (slots_[static_cast<size_t> (k)].bounds.expanded (12));
    if (blurbDrawn_)
        repaint (0, kButtonH + kBlurbTop, getWidth(), kBlurbH);
    if (onBlurbChanged)
        onBlurbChanged();
}

// ---- layout: `justify-content: space-between` over the groups and their separators (S:181-183) ----------------------

void ModeRow::layout()
{
    ++layoutGen_;
    glow_.clear();
    slots_.assign (options_.size(), {});
    seps_.clear();
    if (options_.empty())
        return;

    const auto font = nameFont();
    std::vector<int> widths (options_.size());
    for (size_t i = 0; i < options_.size(); ++i)
    {
        slots_[i].nameW = juce::GlyphArrangement::getStringWidth (font, options_[i].name);
        widths[i] = kGlyphW + kNameGap + static_cast<int> (std::ceil (slots_[i].nameW));
    }

    struct Group
    {
        size_t from, to;   // [from, to)
        int w;
    };
    std::vector<Group> groups;
    for (size_t i = 0; i < options_.size(); ++i)
    {
        if (i == 0 || options_[i].sepBefore)
            groups.push_back ({ i, i + 1, widths[i] });
        else
        {
            groups.back().to = i + 1;
            groups.back().w += kGap + widths[i];
        }
    }

    int total = 0;
    for (const auto& g : groups)
        total += g.w;
    total += static_cast<int> (groups.size() - 1);   // 1 px separators
    const int items = static_cast<int> (groups.size() * 2 - 1);
    const int gaps = items - 1;
    const float space = gaps > 0 ? static_cast<float> (std::max (0, getWidth() - total)) / static_cast<float> (gaps) : 0.0f;

    float x = 0.0f;
    for (size_t gi = 0; gi < groups.size(); ++gi)
    {
        if (gi > 0)
        {
            seps_.push_back (juce::roundToInt (x));
            x += 1.0f + space;
        }
        float bx = x;
        for (size_t i = groups[gi].from; i < groups[gi].to; ++i)
        {
            slots_[i].bounds = { juce::roundToInt (bx), 0, widths[i], kButtonH };
            bx += static_cast<float> (widths[i] + kGap);
        }
        x += static_cast<float> (groups[gi].w) + space;
    }
}

void ModeRow::resized()
{
    layout();
}

// ---- drawing --------------------------------------------------------------------------------------------------------

void ModeRow::paint (juce::Graphics& g)
{
    g.setColour (grey::line);
    for (int sx : seps_)
        g.fillRect (sx, (kButtonH - 14) / 2, 1, 14);   // .sep: 1 x 14 #262626, centred on the row

    for (int i = 0; i < count(); ++i)
    {
        const auto& o = options_[static_cast<size_t> (i)];
        const auto& s = slots_[static_cast<size_t> (i)];
        const bool on = on_[static_cast<size_t> (i)], hov = hover_ == i;

        // S:184-189: grey #4a4a4a, hover #9a9a9a, on = the panel colour, dim #2a2a2a (name #555)
        juce::Colour ink = o.dim ? grey::dim : on ? colour_ : hov ? grey::hover : grey::iconOff;
        juce::Colour nm = o.dim ? grey::t3 : (on || hov) ? grey::t1 : grey::t2;

        juce::Path glyph (o.glyph);
        glyph.applyTransform (juce::AffineTransform::translation (static_cast<float> (s.bounds.getX()),
                                                                  static_cast<float> (s.bounds.getY()) + (kButtonH - kGlyphH) * 0.5f));
        if (on && ! o.dim && ! glyph.isEmpty())
            glow_.draw (g, glyph, ink, kModeGlow, (static_cast<std::uint64_t> (layoutGen_) << 8) | static_cast<std::uint64_t> (i));
        g.setColour (ink);
        g.strokePath (glyph, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (nm);
        g.setFont (nameFont());
        g.drawText (o.name, s.bounds.getX() + kGlyphW + kNameGap, s.bounds.getY(), static_cast<int> (std::ceil (s.nameW)) + 2,
                    kButtonH, juce::Justification::centredLeft, false);
    }

    if (! blurbDrawn_)
        return;
    g.setColour (grey::t3);
    g.setFont (mono (10.0f));
    g.drawText (blurbShown(), 0, kButtonH + kBlurbTop, getWidth(), kBlurbH, juce::Justification::centredLeft, false);
}

void ModeRow::mouseMove (const juce::MouseEvent& e) { setHover (indexAt (e.getPosition())); }
void ModeRow::mouseExit (const juce::MouseEvent&) { setHover (-1); }

void ModeRow::mouseDown (const juce::MouseEvent& e)
{
    pressed_ = e.mods.isLeftButtonDown() ? indexAt (e.getPosition()) : -1;
}

void ModeRow::mouseUp (const juce::MouseEvent& e)
{
    const int i = indexAt (e.getPosition());
    const int p = pressed_;
    pressed_ = -1;
    if (p >= 0 && i == p)
        click (i);
}

} // namespace bd::plugin::ui
