#include "plugin/ui/SpecFrame.h"

#include <algorithm>

#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui::spec
{

double pointHz (int i) { return 20.0 * std::pow (1000.0, i / 160.0); }

const std::array<double, kPoints>& pointHzTable()
{
    static const std::array<double, kPoints> table = [] {
        std::array<double, kPoints> t {};
        for (int i = 0; i < kPoints; ++i)
            t[static_cast<size_t> (i)] = pointHz (i);
        return t;
    }();
    return table;
}

void drawDecadeGrid (juce::Graphics& g, const Axes& a)
{
    const float top = static_cast<float> (a.T), bot = static_cast<float> (a.B);
    for (double dec = 10.0; dec <= 10000.0; dec *= 10.0)
        for (int m = 1; m <= 9; ++m)
        {
            const double f = dec * m;
            if (f < 20.0 || f > 20000.0)
                continue;
            g.setColour (m == 1 ? grey::line2 : grey::line4);
            draw::vline (g, static_cast<int> (jsRound (a.xOfHz (f))), top, bot);
        }
}

void drawHzLabels (juce::Graphics& g, const Axes& a, juce::Colour colour, draw::LabelBox box)
{
    const float y = static_cast<float> (a.B) + 12.0f;
    g.setColour (colour);
    constexpr double kLabelHz[] = { 100.0, 1000.0, 10000.0 };
    constexpr const char* kLabelTxt[] = { "100", "1k", "10k" };
    for (int i = 0; i < 3; ++i)
        draw::label (g, kLabelTxt[i], static_cast<float> (jsRound (a.xOfHz (kLabelHz[i]))), y, juce::Justification::centred, box);
    draw::label (g, "20", static_cast<float> (a.L), y, juce::Justification::centredLeft, box);
    draw::label (g, "20k", static_cast<float> (a.L + a.W), y, juce::Justification::centredRight, box);
}

void drawDbRows (juce::Graphics& g, const Axes& a, std::initializer_list<int> rows, const DbRowStyle& style)
{
    const float w = static_cast<float> (a.W), x0 = static_cast<float> (a.L);
    const float top = static_cast<float> (a.T), bot = static_cast<float> (a.B);
    const int first = rows.size() > 0 ? *rows.begin() : 0;
    for (int db : rows)
    {
        const int y = static_cast<int> (jsRound (a.yOfDb (db)));
        g.setColour (db == 0 ? grey::dim : grey::line3);
        draw::hline (g, x0, x0 + w, y);
        const bool isFirst = db == first;
        if (isFirst && bot - top < style.hideTopBelowPx)
            continue;
        g.setColour (style.labelColour);
        draw::label (g, juce::String (db > 0 ? "+" : "") + juce::String (db), x0 + w - 3.0f,
                     static_cast<float> (y) + (isFirst ? style.topDy : style.rowDy) + style.half, juce::Justification::centredRight,
                     style.box);
    }
}

} // namespace bd::plugin::ui::spec
