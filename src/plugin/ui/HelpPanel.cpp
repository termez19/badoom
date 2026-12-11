#include "plugin/ui/HelpPanel.h"

#include <algorithm>

#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    // Splits `text` at spaces so that every line is at most `width` px in `font`. A word wider than the column is cut
    // by characters (never in the help lines, but the function must not loop). Not draw::wrapWords (DrawUtil.h): that one
    // never cuts a long word, so its lines differ for a word wider than the column; kept as is.
    juce::StringArray wrap (const juce::Font& font, const juce::String& text, float width)
    {
        juce::StringArray out;
        juce::String line;
        const auto fits = [&] (const juce::String& s) { return juce::GlyphArrangement::getStringWidth (font, s) <= width; };
        for (const auto& word : juce::StringArray::fromTokens (text, " ", ""))
        {
            auto w = word;
            auto candidate = line.isEmpty() ? w : line + " " + w;
            if (fits (candidate))
            {
                line = candidate;
                continue;
            }
            if (line.isNotEmpty())
            {
                out.add (line);
                line = {};
            }
            while (! fits (w) && w.length() > 1)
            {
                int n = w.length() - 1;
                while (n > 1 && ! fits (w.substring (0, n)))
                    --n;
                out.add (w.substring (0, n));
                w = w.substring (n);
            }
            line = w;
        }
        if (line.isNotEmpty() || out.isEmpty())
            out.add (line);
        return out;
    }
}

const std::vector<HelpPanel::Line>& HelpPanel::lines()
{
    // The page's rows (S:294) without the keyboard notes; the ones marked (plugin) are new. All lowercase (C14).
    static const std::vector<Line> v {
        { "double-click", "add or remove a point; attack, hold, release always stay" },
        { "small dots", "bend the loudness, double-click = straight" },
        { "alt-drag", "bend the pitch line" },
        { "shift", "fine, in any drag" },
        { "right-click a point", "remove it (del does too)" },                      // (plugin)
        { "drag release", "sideways: the release time" },                        // (plugin)
        { "icons", "click = menu, drag = value, double-click = default" },
        { "play", "click switches note / trigger" },                               // (plugin)
        { "mix lane", "drag = level, click glyph = mute, click wave = its panel" },   // (plugin)
        { "logo", "drag it into your DAW (.wav)" },                                   // (plugin)
        { "preset name", "click = list, drag = step" },
        { "drop a .json file", "import presets" },
        { "drop a .wav file", "layer sample" },                                    // (plugin)
    };
    return v;
}

HelpPanel::HelpPanel() : Panel ("help", contentWFor (kOuterW), static_cast<int> (lines().size()) * kRowH)
{
    // The key column keeps a 6 px gap to the text column; a long text wraps inside its column (the page's grid row grows).
    const auto font = mono (kFontPx);
    const float keyW = static_cast<float> (kKeyColW) - 6.0f;
    const float textW = static_cast<float> (contentWFor (kOuterW) - kKeyColW);
    for (const auto& l : lines())
    {
        layout_.push_back ({ wrap (font, l.key, keyW), wrap (font, l.text, textW) });
        rows_ += std::max (layout_.back().key.size(), layout_.back().text.size());
    }
    setContentSize (contentWFor (kOuterW), rows_ * kRowH);
    relayout();
}

void HelpPanel::paintContent (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setFont (mono (kFontPx));
    int y = area.getY();
    for (const auto& r : layout_)
    {
        const int n = std::max (r.key.size(), r.text.size());
        for (int i = 0; i < n; ++i)
        {
            if (i < r.key.size())
            {
                g.setColour (grey::t2);   // S:134
                g.drawText (r.key[i], area.getX(), y + i * kRowH, kKeyColW, kRowH, juce::Justification::centredLeft, false);
            }
            if (i < r.text.size())
            {
                g.setColour (grey::t3);
                g.drawText (r.text[i], area.getX() + kKeyColW, y + i * kRowH, area.getWidth() - kKeyColW, kRowH,
                            juce::Justification::centredLeft, false);
            }
        }
        y += n * kRowH;
    }
}

} // namespace bd::plugin::ui
