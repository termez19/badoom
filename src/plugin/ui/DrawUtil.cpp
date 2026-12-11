#include "plugin/ui/DrawUtil.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <utility>

namespace bd::plugin::ui::draw
{

void label (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, LabelBox box)
{
    const float left = j.testFlags (juce::Justification::right) ? x - box.w
                       : j.testFlags (juce::Justification::horizontallyCentred) ? x - box.w * 0.5f
                                                                                 : x;
    g.drawText (s, juce::Rectangle<float> (left, yMid - box.dy, box.w, box.h), j, false);
}

void plate (juce::Graphics& g, juce::Rectangle<float> r, float alpha)
{
    g.setColour (juce::Colours::black.withAlpha (alpha));
    g.fillRect (r);
}

void polyline (juce::Path& p, const std::vector<juce::Point<float>>& pts)
{
    for (size_t i = 0; i < pts.size(); ++i)
    {
        if (i == 0)
            p.startNewSubPath (pts[i]);
        else
            p.lineTo (pts[i]);
    }
}

const juce::Path& cachedSvgPath (const char* svg)
{
    // The constant shapes: parsed once, never freed (a handful of tiny paths).
    static std::deque<std::pair<const char*, juce::Path>> list;   // a deque: the returned references stay valid
    for (auto& [k, p] : list)
        if (k == svg)
            return p;
    list.emplace_back (svg, juce::Drawable::parseSVGPath (svg));
    return list.back().second;
}

void dottedH (juce::Graphics& g, float x0, float x1, float y, float on, float off)
{
    const float yy = std::floor (y);
    for (float x = x0; x < x1; x += on + off)
        g.fillRect (x, yy, std::min (on, x1 - x), 1.0f);
}

void dashedRect (juce::Graphics& g, juce::Rectangle<float> r, float on, float off)
{
    dottedH (g, r.getX(), r.getRight(), r.getY(), on, off);
    dottedH (g, r.getX(), r.getRight(), r.getBottom() - 1.0f, on, off);
    for (float y = r.getY(); y < r.getBottom(); y += on + off)
    {
        g.fillRect (r.getX(), y, 1.0f, std::min (on, r.getBottom() - y));
        g.fillRect (r.getRight() - 1.0f, y, 1.0f, std::min (on, r.getBottom() - y));
    }
}

void dashedStroke (juce::Graphics& g, const juce::Path& path, const juce::PathStrokeType& stroke, Dash d)
{
    const float dashes[] = { d.on, d.off };
    juce::Path out;
    stroke.createDashedStroke (out, path, dashes, 2);
    g.fillPath (out);
}

void dashedStroke (juce::Graphics& g, const juce::Path& path, float thickness, Dash d)
{
    dashedStroke (g, path, juce::PathStrokeType (thickness), d);
}

std::vector<juce::String> wrapWords (const juce::Font& font, const juce::String& text, float width, bool dropEmpty)
{
    std::vector<juce::String> lines;
    juce::StringArray words;
    words.addTokens (text, " ", "");
    if (dropEmpty)
        words.removeEmptyStrings();
    juce::String cur;
    for (const auto& w : words)
    {
        const auto next = cur.isEmpty() ? w : cur + " " + w;
        if (cur.isNotEmpty() && juce::GlyphArrangement::getStringWidth (font, next) > width)
        {
            lines.push_back (cur);
            cur = w;
        }
        else
            cur = next;
    }
    if (cur.isNotEmpty())
        lines.push_back (cur);
    return lines;
}

} // namespace bd::plugin::ui::draw
