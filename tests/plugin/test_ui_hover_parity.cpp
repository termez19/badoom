// W2-F: the hover colour of an icon, 'the hue 55 % over #2a2a2a' (S:44), is written twice: hoverOf of Glyphs.cpp (lround per
// channel, the glyph strokes) and inkFor of IconControl.cpp (Colour::interpolatedWith, the plain line of an icon without a
// glyph and TopBar). The two are NOT the same byte for byte: this test keeps the formula of Glyphs.cpp as the reference and
// records the difference, so the two functions are not merged by mistake (a merge changes the pixels of one of them).
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <catch2/catch_test_macros.hpp>

#include "plugin/ui/IconControl.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Theme.h"

using namespace bd::plugin::ui;

namespace
{
    // hoverOf of Glyphs.cpp as it is.
    juce::Colour referenceHover (juce::Colour c)
    {
        const auto m = [] (juce::uint8 v) { return static_cast<juce::uint8> (std::lround (0.55 * v + 0.45 * 0x2a)); };
        return juce::Colour (m (c.getRed()), m (c.getGreen()), m (c.getBlue()));
    }

    int maxChannelDiff (juce::Colour a, juce::Colour b)
    {
        return std::max ({ std::abs (a.getRed() - b.getRed()), std::abs (a.getGreen() - b.getGreen()), std::abs (a.getBlue() - b.getBlue()) });
    }
}

TEST_CASE ("hover colour: inkFor is within 2 levels of the glyph formula for every colour that is passed", "[ui][hover]")
{
    juce::Array<juce::Colour> hues;
    for (int lane = 0; lane < MixStrip::kLanes; ++lane)
        hues.add (MixStrip::laneColour (lane));
    for (int h = 0; h <= static_cast<int> (Hue::pitch); ++h)
        hues.add (colourOf (static_cast<Hue> (h)));
    for (auto c : { grey::bg, grey::t1, grey::t2, grey::t3, grey::iconOff, grey::hover, grey::dim, grey::dis, grey::line, grey::axis })
        hues.add (c);

    int differing = 0;
    for (auto h : hues)
    {
        const int d = maxChannelDiff (inkFor (h, IconLook::hover), referenceHover (h));
        CHECK (d <= 2);
        differing += d != 0;
    }
    CHECK (differing > 0);   // they differ: the two functions stay apart
}

TEST_CASE ("hover colour: the difference of the two forms over the grey ramp", "[ui][hover]")
{
    int maxd = 0, differing = 0;
    for (int v = 0; v < 256; ++v)
    {
        const auto u = static_cast<juce::uint8> (v);
        const int d = maxChannelDiff (inkFor (juce::Colour (u, u, u), IconLook::hover), referenceHover (juce::Colour (u, u, u)));
        maxd = std::max (maxd, d);
        differing += d != 0;
    }
    CHECK (maxd == 2);
    CHECK (differing == 195);
}
