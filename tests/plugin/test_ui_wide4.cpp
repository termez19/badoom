// W4-D: the WIDE panel as the frequency fan. One xy handle (sideways = the crossover, up / down = the width) changes two
// parameters in one step, the edges drag the width, a double-click resets both, the panel fits the slot (382 x <= 380).
#include <cmath>
#include <memory>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelWide.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
    struct Env
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        int begins = 0, ends = 0;
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };

        double plain (const char* id) const
        {
            auto* p = proc->apvts.getParameter (id);
            return static_cast<double> (p->convertFrom0to1 (p->getValue()));
        }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
    };

    struct GestureCount final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
    };

    struct Watch
    {
        Watch (Env& e, const char* id) : param (e.proc->apvts.getParameter (id)) { param->addListener (&count); }
        ~Watch() { param->removeListener (&count); }
        juce::RangedAudioParameter* param;
        GestureCount count;
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wide4_xy_point_sets_two_parameters_in_one_step")
{
    using W = PanelWide;
    Env env;
    PanelWide p (env.ctx);
    env.set ("wideAmount", 0.5);
    env.set ("wideXover", 1500);
    Watch wa (env, "wideAmount"), wx (env, "wideXover");

    // the point sits on the upper edge at the crossover: x = the crossover, up from the line = the width
    const auto n = p.nodePos();
    CHECK (n.x == Approx (W::xOfHz (1500.0)));
    CHECK (n.y < W::kCy - 0.5 * W::kH * 0.5);        // above the middle of the open half (a mono line has some thickness)
    auto hs = p.pic().handles();
    int nodes = 0;
    for (const auto& h : hs)
        if (h.kind == PicHandle::Kind::node)
        {
            ++nodes;
            CHECK (h.main);
            CHECK (h.id == W::kPointId);
            CHECK (h.x == Approx (n.x));
            CHECK (h.y == Approx (n.y));
            CHECK (PicCanvas::axisOf (h) == HandleArt::Axis::xy);
        }
    CHECK (nodes == 1);   // ONE xy handle

    // sideways and up in one drag: two parameters change, one host gesture each, one history step
    p.pic().press (n);
    p.pic().move (n + juce::Point<float> (40.0f, -12.0f), false);
    const auto e = W::setPoint (n.x + 40.0, 0.5 * W::kH * 0.5 + 12.0);
    CHECK (env.plain ("wideXover") == Approx (e.xover).margin (1.0));
    CHECK (env.plain ("wideAmount") == Approx (e.amount).margin (0.006));
    CHECK (env.plain ("wideXover") > 1500);
    CHECK (env.plain ("wideAmount") > 0.5);
    p.pic().move (n + juce::Point<float> (40.0f, 400.0f), false);   // far down: width 0
    CHECK (env.plain ("wideAmount") == 0.0);
    p.pic().move (n + juce::Point<float> (900.0f, -400.0f), false); // far right and up: the ends of the travel
    CHECK (env.plain ("wideXover") == Approx (8000).margin (1.0));
    CHECK (env.plain ("wideAmount") == Approx (1.0));
    p.pic().release();
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK (wa.count.begins == 1);
    CHECK (wa.count.ends == 1);
    CHECK (wx.count.begins == 1);
    CHECK (wx.count.ends == 1);

    // and back: the point follows the parameters
    CHECK (p.nodePos().x == Approx (W::xOfHz (env.plain ("wideXover"))));
    env.set ("wideAmount", 0.0);
    env.set ("wideXover", 300);
    CHECK (p.nodePos().x == Approx (W::xOfHz (300.0)));
    CHECK (p.nodePos().y > W::kCy - 3.0);              // at rest it sits on the thin mono line

    // an empty place moves the point relative, and Shift is x 0.2
    env.set ("wideAmount", 0.5);
    env.set ("wideXover", 1500);
    p.pic().press ({ 40.0f, 150.0f });
    p.pic().move ({ 40.0f, 150.0f }, false);
    CHECK (env.plain ("wideAmount") == Approx (0.5));
    p.pic().move ({ 40.0f, 140.0f }, false);           // 10 px up
    CHECK (env.plain ("wideAmount") == Approx (0.5 + 10.0 / (W::kH * 0.5)).margin (0.006));
    p.pic().release();
    env.set ("wideAmount", 0.5);
    p.pic().press (p.nodePos());
    p.pic().move (p.nodePos() + juce::Point<float> (0.0f, -20.0f), true);
    CHECK (env.plain ("wideAmount") == Approx (0.5 + 4.0 / (W::kH * 0.5)).margin (0.006));
    p.pic().release();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wide4_edges_drag_the_width_anywhere")
{
    using W = PanelWide;
    Env env;
    PanelWide p (env.ctx);
    env.set ("wideAmount", 0.5);
    env.set ("wideXover", 1500);
    Watch wa (env, "wideAmount"), wx (env, "wideXover");

    const auto top = p.edgePos (true), bot = p.edgePos (false);
    CHECK (top.y < W::kCy);
    CHECK (bot.y > W::kCy);
    CHECK (top.y + bot.y == Approx (2.0 * W::kCy).margin (0.01));
    // pressed on the upper edge far to the right of the point (anywhere on the open part)
    const juce::Point<float> far (top.x + 60.0f, top.y + 1.0f);
    CHECK (p.pic().pickId (far) == W::kTopEdgeId);
    CHECK (p.pic().pickId ({ top.x + 60.0f, bot.y - 1.0f }) == W::kBottomEdgeId);
    p.pic().press (far);
    CHECK (p.pic().heldId() == W::kTopEdgeId);
    p.pic().move (far + juce::Point<float> (25.0f, -10.0f), false);   // x is ignored, up = wider
    CHECK (env.plain ("wideXover") == Approx (1500));
    CHECK (env.plain ("wideAmount") == Approx (0.5 + 10.0 / W::kH).margin (0.006));
    p.pic().release();
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK (wa.count.begins == 1);
    CHECK (wa.count.ends == 1);
    CHECK (wx.count.begins == 0);                     // the crossover is not touched by an edge

    // the lower edge: down = wider
    env.set ("wideAmount", 0.5);
    const auto b2 = p.edgePos (false);
    p.pic().press ({ b2.x + 40.0f, b2.y });
    CHECK (p.pic().heldId() == W::kBottomEdgeId);
    p.pic().move ({ b2.x + 40.0f, b2.y + 15.0f }, false);
    CHECK (env.plain ("wideAmount") == Approx (0.5 + 15.0 / W::kH).margin (0.006));
    p.pic().move ({ b2.x + 40.0f, b2.y - 900.0f }, false);
    CHECK (env.plain ("wideAmount") == 0.0);
    p.pic().release();

    // with no width the lower edge is not there (it lies on the upper one)
    env.set ("wideAmount", 0.0);
    bool lower = false;
    for (const auto& h : p.pic().handles())
        if (h.id == W::kBottomEdgeId)
            lower = ! h.hidden;
    CHECK_FALSE (lower);

    // Esc puts the width back
    env.set ("wideAmount", 0.5);
    const auto t2 = p.edgePos (true);
    p.pic().press ({ t2.x + 30.0f, t2.y });
    p.pic().move ({ t2.x + 30.0f, t2.y - 20.0f }, false);
    CHECK (env.plain ("wideAmount") > 0.5);
    CHECK (p.pic().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (env.plain ("wideAmount") == Approx (0.5));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wide4_double_click_resets_both_values_in_one_step")
{
    Env env;
    PanelWide p (env.ctx);
    env.set ("wideAmount", 0.7);
    env.set ("wideXover", 4000);
    Watch wa (env, "wideAmount"), wx (env, "wideXover");
    p.pic().doubleClick (p.nodePos());
    CHECK (env.plain ("wideAmount") == 0.0);
    CHECK (env.plain ("wideXover") == Approx (1500));
    CHECK (env.begins == 1);   // one step of history for the two parameters
    CHECK (env.ends == 1);
    CHECK (wa.count.begins == 1);
    CHECK (wx.count.begins == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wide4_fits_the_slot_and_every_handle_stays_on_the_picture")
{
    using W = PanelWide;
    Env env;
    PanelWide p (env.ctx);
    CHECK (p.contentBounds().getWidth() == 382);
    CHECK (p.contentBounds().getHeight() <= 380);
    CHECK (p.getWidth() <= 420);
    CHECK (p.getHeight() <= 432);
    for (double amount : { 0.0, 0.5, 1.0 })
        for (double xo : { 300.0, 1500.0, 8000.0 })
        {
            env.set ("wideAmount", amount);
            env.set ("wideXover", xo);
            for (const auto& h : p.pic().handles())
            {
                CHECK (h.x >= 0.0f);
                CHECK (h.x <= static_cast<float> (W::kPicW));
                CHECK (h.y >= 0.0f);
                CHECK (h.y <= static_cast<float> (W::kPicH));
                if (h.kind == PicHandle::Kind::hline)
                {
                    CHECK (h.a0 >= 0.0f);
                    CHECK (h.a1 <= static_cast<float> (W::kPicW));
                }
            }
        }
}
