// WindowChrome (PLAN v3.1 C13, owner B1 2026-12-08): the Standalone logo line with the macOS dots, the settings gear and
// the window handle. The Editor wiring (W10-A) and the app (StandaloneApp.cpp) are not here; the "logo line" below is a
// stand-in parent with the siblings the Editor puts over the chrome (the logo at logoX, the five buttons of the line).
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/ui/Logo.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/WindowChrome.h"

using namespace bd::test::plugin_support;
using bd::plugin::ui::WindowChrome;
namespace frame = bd::plugin::ui::frame;
using Part = WindowChrome::Part;

namespace
{

juce::MouseEvent press (juce::Component& c, juce::Point<int> p)
{
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p.toFloat(),
                             juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c,
                             &c, juce::Time::getCurrentTime(), p.toFloat(), juce::Time::getCurrentTime(), 1, false);
}

void click (WindowChrome& c, juce::Point<int> p)
{
    c.mouseDown (press (c, p));
    c.mouseUp (press (c, p));
}

// The Standalone logo line: a 1280 x 896 frame, the chrome at the back, the logo and the five buttons over it.
struct Line
{
    juce::Component root;
    WindowChrome chrome;
    juce::Component logo;
    std::vector<std::unique_ptr<juce::Component>> buttons;

    Line()
    {
        root.setBounds (frame::bounds());
        root.setVisible (true);   // getComponentAt answers only for a visible component
        root.addAndMakeVisible (chrome);
        chrome.toBack();
        logo.setBounds (WindowChrome::logoX, (frame::logoH - bd::plugin::ui::Logo::kH) / 2, bd::plugin::ui::Logo::kW,
                        bd::plugin::ui::Logo::kH);
        root.addAndMakeVisible (logo);
        for (int i = 0; i < frame::buttonCount; ++i)
        {
            auto b = std::make_unique<juce::Component>();
            b->setBounds (frame::buttonX0 + i * frame::buttonW, 0, frame::buttonW, frame::buttonH);
            root.addAndMakeVisible (*b);
            buttons.push_back (std::move (b));
        }
    }
};

} // namespace

TEST_CASE_METHOD (PluginTestFixture, "ui_chrome_dots_and_gear_are_where_the_layout_says")
{
    WindowChrome c;
    CHECK (c.getBounds() == juce::Rectangle<int> (0, 0, frame::w, frame::logoH));
    CHECK (WindowChrome::kDot == 10);

    const Part buttons[] = { Part::close, Part::minimise, Part::defaultSize, Part::settings };
    // left to right: red, yellow, green, gear; inside the logo line; none of them touches another
    for (int i = 0; i < 4; ++i)
    {
        const auto r = WindowChrome::partBounds (buttons[i]);
        INFO ("part " << i);
        CHECK (! r.isEmpty());
        CHECK (frame::bounds().withHeight (frame::logoH).contains (r));
        CHECK (r.getX() >= frame::padX - (WindowChrome::kDotHit - WindowChrome::kDot) / 2);
        CHECK (r.getRight() <= WindowChrome::logoX);   // the logo starts after the chrome buttons
        if (i > 0)
            CHECK (r.getX() >= WindowChrome::partBounds (buttons[i - 1]).getRight());
        CHECK (c.partAt (r.getCentre()) == buttons[i]);
        CHECK (r.getCentreY() == frame::logoH / 2);
    }
    // the red dot is the first 10 px at padX (VISUAL.md section 7, variant B)
    CHECK (WindowChrome::partBounds (Part::close).getCentreX() == frame::padX + WindowChrome::kDot / 2);
    CHECK (WindowChrome::partBounds (Part::minimise).getCentreX() - WindowChrome::partBounds (Part::close).getCentreX()
           == WindowChrome::kDotStep);
    // the chrome buttons stay clear of the buttons of the line on the right
    CHECK (WindowChrome::partBounds (Part::settings).getRight() < frame::buttonX0);

    // the empty places of the line are the window handle; below the line, nothing
    CHECK (c.partAt ({ 2, 2 }) == Part::drag);
    CHECK (c.partAt ({ 640, 19 }) == Part::drag);
    CHECK (c.partAt ({ frame::w - 1, frame::logoH - 1 }) == Part::drag);
    CHECK (c.partAt ({ 640, frame::logoH }) == Part::none);
    CHECK (c.partAt ({ -1, 10 }) == Part::none);
    CHECK (WindowChrome::partBounds (Part::drag).isEmpty());
    CHECK (WindowChrome::partBounds (Part::none).isEmpty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_chrome_buttons_are_not_covered_by_the_drag_zone")
{
    Line line;

    // the chrome buttons: the frame's hit test lands on the chrome and the chrome says which button
    for (auto part : { Part::close, Part::minimise, Part::defaultSize, Part::settings })
    {
        const auto p = WindowChrome::partBounds (part).getCentre();
        CHECK (line.root.getComponentAt (p) == &line.chrome);
        CHECK (line.chrome.partAt (p) == part);
    }
    // the logo and the buttons of the line sit over the chrome and take their own clicks (every corner and the middle)
    std::vector<juce::Component*> over { &line.logo };
    for (auto& b : line.buttons)
        over.push_back (b.get());
    for (auto* s : over)
    {
        const auto r = s->getBounds();
        for (auto p : { r.getCentre(), r.getTopLeft(), r.getBottomRight() - juce::Point<int> (1, 1) })
            CHECK (line.root.getComponentAt (p) == s);
    }
    // the empty place between the logo and the buttons goes to the chrome: the handle of the window
    const juce::Point<int> empty { 640, frame::logoH / 2 };
    CHECK (line.root.getComponentAt (empty) == &line.chrome);
    CHECK (line.chrome.partAt (empty) == Part::drag);
    // the stage under the line is not the chrome's
    CHECK (line.root.getComponentAt (juce::Point<int> { 640, frame::stageY }) != &line.chrome);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_chrome_standalone_gear_calls_settings_and_dots_call_the_window")
{
    Line line;
    REQUIRE (WindowChrome::findIn (line.root) == &line.chrome);
    juce::Component plugin;   // the plugin in a DAW: no chrome, so no gear
    CHECK (WindowChrome::findIn (plugin) == nullptr);

    std::vector<Part> calls;
    // not wired yet: clicks call nothing
    click (line.chrome, WindowChrome::partBounds (Part::settings).getCentre());
    CHECK (! line.chrome.hasWindow());

    WindowChrome::Callbacks cb;
    cb.close = [&] { calls.push_back (Part::close); };
    cb.minimise = [&] { calls.push_back (Part::minimise); };
    cb.defaultSize = [&] { calls.push_back (Part::defaultSize); };
    cb.settings = [&] { calls.push_back (Part::settings); };
    line.chrome.setOnWindow (std::move (cb));
    CHECK (line.chrome.hasWindow());

    for (auto part : { Part::settings, Part::close, Part::minimise, Part::defaultSize })
        click (line.chrome, WindowChrome::partBounds (part).getCentre());
    CHECK (calls == std::vector<Part> { Part::settings, Part::close, Part::minimise, Part::defaultSize });

    // a press that slides off the button does not fire; a press on the handle fires nothing (it drags)
    calls.clear();
    const auto gear = WindowChrome::partBounds (Part::settings).getCentre();
    line.chrome.mouseDown (press (line.chrome, gear));
    line.chrome.mouseUp (press (line.chrome, { 640, 19 }));
    click (line.chrome, { 640, 19 });
    CHECK (calls.empty());

    // hover: the gear lights up and has a lowercase tooltip; leaving clears it
    line.chrome.mouseMove (press (line.chrome, gear));
    CHECK (line.chrome.hovered() == Part::settings);
    CHECK (line.chrome.getTooltip() == "audio and midi settings");
    line.chrome.mouseMove (press (line.chrome, { 640, 19 }));
    CHECK (line.chrome.hovered() == Part::none);
    CHECK (line.chrome.getTooltip().isEmpty());
    line.chrome.mouseMove (press (line.chrome, WindowChrome::partBounds (Part::close).getCentre()));
    CHECK (line.chrome.getTooltip() == "quit");
    line.chrome.mouseExit (press (line.chrome, { 640, 19 }));
    CHECK (line.chrome.hovered() == Part::none);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_chrome_paints_the_three_dots_and_the_gear")
{
    WindowChrome c;
    juce::Image img (juce::Image::ARGB, frame::w, frame::logoH, true);
    {
        juce::Graphics g (img);
        c.paintEntireComponent (g, false);
    }
    const auto at = [&] (Part p) { return img.getPixelAt (WindowChrome::partBounds (p).getCentreX(), WindowChrome::kCentreY); };
    CHECK (at (Part::close) == juce::Colour (0xffff5f57));
    CHECK (at (Part::minimise) == juce::Colour (0xfffebc2e));
    CHECK (at (Part::defaultSize) == juce::Colour (0xff28c840));
    // the gear: some grey pixels in its square, nothing drawn on the empty line
    int gearPixels = 0;
    const auto gr = WindowChrome::partBounds (Part::settings);
    for (int y = gr.getY(); y < gr.getBottom(); ++y)
        for (int x = gr.getX(); x < gr.getRight(); ++x)
            gearPixels += img.getPixelAt (x, y).getAlpha() > 0 ? 1 : 0;
    CHECK (gearPixels > 20);
    CHECK (img.getPixelAt (640, 19).getAlpha() == 0);
}
