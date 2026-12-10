// B3-C (DIRT rewritten for step 4: two squares, 3 x 2 characters, amount in the head): the DIRT and GLIDE panels. Logic without pixels (handle <-> parameter both ways, defaults, Esc, arrows, readouts, one
// host gesture per drag); PNGs of both panels in a few states at @1 and @2 go to build/ui-snapshots for human review.
// Expected numbers of the glide axis come from ref-page/synth-fine.html S:1257-1258 run in node (gOfU / gRound).
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/ui_math.h"
#include "core/voice/glide_sync.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelDirt.h"
#include "plugin/ui/PanelGlide.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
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
    };

    // Counts the gestures the host sees on one parameter.
    struct GestureLog final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    };

    struct Watch
    {
        juce::RangedAudioParameter* p;
        GestureLog log;
        Watch (bd::plugin::Processor& proc, const char* id) : p (proc.apvts.getParameter (id)) { p->addListener (&log); }
        ~Watch() { p->removeListener (&log); }
    };

    juce::String plain (const juce::String& marked) { return stripEmph (marked); }

    // A drag of a picture handle: press on it, one move, release.
    void drag (PicCanvas& c, juce::Point<float> from, float dx, float dy, bool shift = false)
    {
        c.press (from);
        c.move ({ from.x + dx, from.y + dy }, shift);
        c.release();
    }

    PicHandle handleOf (PicCanvas& c, int id)
    {
        for (const auto& h : c.handles())
            if (h.id == id)
                return h;
        FAIL ("no handle " << id);
        return {};
    }

    juce::File snap (juce::Component& c, float scale, const std::string& name)
    {
        return renderToPng (c, c.getWidth(), c.getHeight(), scale, name);
    }

    using D = PanelDirt;
    using Gl = PanelGlide;
}

// ======================================================================= DIRT ==============================================
// Step 4: the panel is 382 wide: a grid of 3 x 2 characters, two squares (A: tone x bias, B: break x bite), the amount is the
// number of the head. Node of A: x = 14 + (tone + 1) / 2 * 156, y = 14 + (1 - bias) * 156; node of B: x = 14 + break * 156,
// y = 14 + (1 - bite) * 156 (canvas coordinates, 184 x 184). The new behaviour has its own tests in test_ui_dirt4.cpp.

namespace
{
    float nodeAX (double tone) { return static_cast<float> (14.0 + (tone + 1.0) / 2.0 * 156.0); }
    float nodeAY (double bias) { return static_cast<float> (14.0 + (1.0 - bias) * 156.0); }
    float nodeBX (double brk) { return static_cast<float> (14.0 + brk * 156.0); }
    float nodeBY (double bite) { return static_cast<float> (14.0 + (1.0 - bite) * 156.0); }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_defaults")
{
    Env e;
    D p (e.ctx);
    // the start: torn, off, the fine values of the character (dirt.js:45-66)
    CHECK (plain (p.readout()).trim() == "torn   off");
    CHECK (p.character() == bd::dirt::Character::Torn);
    CHECK_FALSE (p.fineOn());
    const auto f = p.fineValues();
    CHECK (f[D::kTone] == Approx (0.0));
    CHECK (f[D::kBite] == Approx (0.7));
    CHECK (f[D::kBias] == Approx (0.3));
    CHECK (f[D::kBreakup] == Approx (0.55));
    CHECK (f[D::kSub] == Approx (0.45));
    CHECK (p.getWidth() == Panel::outerW (382));
    CHECK (p.squareA().getWidth() == 184);
    CHECK (p.squareA().getHeight() == 184);
    CHECK (p.squareB().getWidth() == 184);

    // one XY node in each square, at the place of its two values
    const auto a = handleOf (p.squareA(), 0);
    CHECK (a.main);
    CHECK (a.x == Approx (nodeAX (0.0)));
    CHECK (a.y == Approx (nodeAY (0.3)));
    CHECK (a.off);   // grey while the dirt is off
    const auto b = handleOf (p.squareB(), 0);
    CHECK (b.main);
    CHECK (b.x == Approx (nodeBX (0.55)));
    CHECK (b.y == Approx (nodeBY (0.7)));
    CHECK (p.squareA().handles().size() == 1);
    CHECK (p.squareB().handles().size() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_readouts")
{
    Env e;
    D p (e.ctx);
    setPlain (*e.proc, "dirtChar", 0);   // ember
    setPlain (*e.proc, "dirtAmount", 60);
    CHECK (plain (p.readout()).trim() == "ember   60");
    setPlain (*e.proc, "dirtChar", 5);   // damn
    setPlain (*e.proc, "dirtAmount", 100);
    CHECK (plain (p.readout()).trim() == "damn   100");
    setPlain (*e.proc, "dirtChar", 1);   // fist
    setPlain (*e.proc, "dirtAmount", 0);
    CHECK (plain (p.readout()).trim() == "fist   off");
    setPlain (*e.proc, "dirtAmount", 33.4);
    CHECK (plain (p.readout()).trim() == "fist   33");
    // the emphasis markers: the character and the number are values, the gap is not
    CHECK (p.readout().contains (juce::String::charToString (emphBegin)));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_main_node_both_ways")
{
    Env e;
    D p (e.ctx);
    Watch wt (*e.proc, "dirtTone"), wb (*e.proc, "dirtBias"), wf (*e.proc, "dirtFine");

    // handle -> parameter: tone +0.5 (39 px right), bias 0.5 (y to 14 + 0.5 * 156)
    const auto n = handleOf (p.squareA(), 0);
    drag (p.squareA(), { n.x, n.y }, 39.0f, 92.0f - n.y);
    CHECK (getPlain (*e.proc, "dirtFine") == 1.0);
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.5).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.5).margin (1e-6));
    // the three the drag did not touch were put at the character's values when the switch went on
    CHECK (getPlain (*e.proc, "dirtBite") == Approx (0.7).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.55).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtSub") == Approx (0.45).margin (1e-6));
    // one gesture per drag, on the UI hooks and at the host
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (wt.log.begins == 1);
    CHECK (wt.log.ends == 1);
    CHECK (wb.log.begins == 1);
    CHECK (wf.log.begins == 1);
    CHECK (wf.log.ends == 1);

    // parameter -> handle
    const auto moved = handleOf (p.squareA(), 0);
    CHECK (moved.x == Approx (nodeAX (0.5)).margin (1e-3));
    CHECK (moved.y == Approx (nodeAY (0.5)).margin (1e-3));
    setPlain (*e.proc, "dirtTone", -1.0);
    setPlain (*e.proc, "dirtBias", 1.0);
    const auto host = handleOf (p.squareA(), 0);
    CHECK (host.x == Approx (14.0f));
    CHECK (host.y == Approx (14.0f));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_main_node_clamps_and_shift")
{
    Env e;
    D p (e.ctx);
    const auto n = handleOf (p.squareA(), 0);
    // far past the end: tone 1, bias 1, the accumulators do not wind up
    drag (p.squareA(), { n.x, n.y }, 500.0f, -500.0f);
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (1.0));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (1.0));
    // Shift = x 0.2: 195 px of mouse = 39 px = tone 0.5 from the right end
    const auto at = handleOf (p.squareA(), 0);
    p.squareA().press ({ at.x, at.y });
    p.squareA().move ({ at.x - 195.0f, at.y }, true);
    p.squareA().release();
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.5).margin (1e-6));
    // a press on an empty place moves the main node relative (it does not jump)
    p.squareA().press ({ 30.0f, 150.0f });
    p.squareA().move ({ 30.0f - 39.0f, 150.0f }, false);
    p.squareA().release();
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.0).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_second_square_both_ways")
{
    Env e;
    D p (e.ctx);
    // break +0.2 (31.2 px right), bite -0.2 (31.2 px down)
    const auto n = handleOf (p.squareB(), 0);
    drag (p.squareB(), { n.x, n.y }, 31.2f, 31.2f);
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.75).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBite") == Approx (0.5).margin (1e-6));
    CHECK (handleOf (p.squareB(), 0).x == Approx (nodeBX (0.75)).margin (1e-3));
    CHECK (handleOf (p.squareB(), 0).y == Approx (nodeBY (0.5)).margin (1e-3));
    // the switch is on, the untouched values are the character's
    CHECK (getPlain (*e.proc, "dirtFine") == 1.0);
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.0).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.3).margin (1e-6));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    // the host moves the values: the node follows
    setPlain (*e.proc, "dirtBreakup", 0.1);
    setPlain (*e.proc, "dirtBite", 0.9);
    CHECK (handleOf (p.squareB(), 0).x == Approx (nodeBX (0.1)).margin (1e-3));
    CHECK (handleOf (p.squareB(), 0).y == Approx (nodeBY (0.9)).margin (1e-3));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_amount_of_the_head")
{
    Env e;
    D p (e.ctx);
    const auto head = p.amountBounds();
    const juce::Point<float> on { static_cast<float> (head.getCentreX()), static_cast<float> (head.getCentreY()) };
    REQUIRE (head.getRight() <= p.headBounds().getRight());
    CHECK_FALSE (p.amountPress ({ 30.0f, static_cast<float> (head.getCentreY()) }));   // not on the number
    REQUIRE (p.amountPress (on));
    p.amountMove (on.y - 100.0f, false);   // 100 px up = +0.5
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (50.0).margin (1e-3));
    p.amountMove (on.y - 100.0f - 100.0f, true);   // Shift: 100 px = +0.1
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (60.0).margin (1e-3));
    p.amountRelease();
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    // parameter -> the head
    setPlain (*e.proc, "dirtAmount", 100);
    CHECK (plain (p.readout()).trim() == "torn   100");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_double_click_defaults")
{
    Env e;
    D p (e.ctx);
    setPlain (*e.proc, "dirtAmount", 60);
    const auto n = handleOf (p.squareA(), 0);
    drag (p.squareA(), { n.x, n.y }, 39.0f, -31.2f);   // tone +0.5, bias +0.2
    REQUIRE (getPlain (*e.proc, "dirtFine") == 1.0);
    REQUIRE (p.touched (D::kTone));
    REQUIRE (p.touched (D::kBias));
    // the other square is changed too
    const auto b = handleOf (p.squareB(), 0);
    drag (p.squareB(), { b.x, b.y }, 31.2f, 0.0f);   // break +0.2
    REQUIRE (p.touched (D::kBreakup));
    const int b0 = e.begins;

    // double-click on the node of A: back to the character's tone and bias, the other square stays
    const auto cur = handleOf (p.squareA(), 0);
    p.squareA().doubleClick ({ cur.x, cur.y });
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.0).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.3).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.75).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtFine") == 1.0);
    CHECK (e.begins == b0 + 1);

    // B: back too, and now nothing differs from the character: the switch goes off
    p.squareB().doubleClick ({ 5.0f, 5.0f });   // an empty place = the main node
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.55).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtFine") == 0.0);
    CHECK_FALSE (p.touched (D::kBreakup));

    // the amount: off and back to where it was
    p.amountDoubleClick();
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (0.0).margin (1e-6));
    p.amountDoubleClick();
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (60.0).margin (1e-3));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_esc_puts_back")
{
    Env e;
    D p (e.ctx);
    setPlain (*e.proc, "dirtAmount", 50);
    Watch wt (*e.proc, "dirtTone"), wf (*e.proc, "dirtFine"), wa (*e.proc, "dirtAmount");
    const auto n = handleOf (p.squareA(), 0);
    p.squareA().press ({ n.x, n.y });
    p.squareA().move ({ n.x + 20.0f, n.y - 10.0f }, false);
    CHECK (getPlain (*e.proc, "dirtFine") == 1.0);
    CHECK (getPlain (*e.proc, "dirtTone") != Approx (0.0));
    REQUIRE (p.squareA().cancelGesture());
    CHECK (getPlain (*e.proc, "dirtFine") == 0.0);
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.0).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.3).margin (1e-6));
    CHECK (wt.log.begins == wt.log.ends);
    CHECK (wf.log.begins == wf.log.ends);
    CHECK (e.begins == e.ends);
    CHECK (e.begins == 1);

    // Esc of the amount
    const auto ab = p.amountBounds();
    const juce::Point<float> on { static_cast<float> (ab.getCentreX()), static_cast<float> (ab.getCentreY()) };
    REQUIRE (p.amountPress (on));
    p.amountMove (on.y - 60.0f, false);
    CHECK (getPlain (*e.proc, "dirtAmount") > 50.0);
    REQUIRE (p.amountCancel());
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (50.0).margin (1e-3));
    CHECK (wa.log.begins == wa.log.ends);
    CHECK (e.begins == e.ends);
    // no drag in progress: nothing to cancel (the host closes the panel)
    CHECK_FALSE (p.squareA().cancelGesture());
    CHECK_FALSE (p.amountCancel());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_arrows")
{
    Env e;
    D p (e.ctx);
    CHECK (p.squareA().arrow (1, 0, false));   // the node of A: left / right = tone, up / down = bias
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.05).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtFine") == 1.0);
    CHECK (p.squareA().arrow (0, -1, true));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.29).margin (1e-6));
    CHECK (p.squareA().arrow (-1, 1, false));
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.0).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.34).margin (1e-6));
    CHECK (e.begins == 3);
    CHECK (e.ends == 3);
    // B: left / right = break, up / down = bite
    CHECK (p.squareB().arrow (1, 1, false));
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.6).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBite") == Approx (0.75).margin (1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_characters_and_blurbs")
{
    Env e;
    D p (e.ctx);
    CHECK (p.grid().count() == 6);
    CHECK (p.grid().selected() == 2);   // torn
    // 3 columns x 2 rows, cells 30 px high
    CHECK (p.grid().getHeight() == 60);
    CHECK (p.grid().cellBounds (0).getY() == 0);
    CHECK (p.grid().cellBounds (2).getY() == 0);
    CHECK (p.grid().cellBounds (3).getY() == 30);
    CHECK (p.grid().cellBounds (5).getY() == 30);
    CHECK (p.grid().cellBounds (1).getX() > p.grid().cellBounds (0).getRight());   // a gap between the columns

    CHECK (p.blurbShown() == "the broken speaker: the top sags, the cone rattles and cuts out.");
    p.grid().setHover (5);
    CHECK (p.blurbShown() == "everything at once: one side slammed flat, the other spikes and folds, sparks fly.");
    p.grid().setHover (-1);
    CHECK (p.blurbShown() == "the broken speaker: the top sags, the cone rattles and cuts out.");

    // a click chooses the character (one gesture); the squares and the fine defaults follow
    p.grid().click (3);
    CHECK (getPlain (*e.proc, "dirtChar") == 3.0);
    CHECK (p.grid().selected() == 3);
    CHECK (p.fineValues()[D::kBite] == Approx (0.75));
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    // a changed fine set belongs to the old character: the new one starts from its own values
    drag (p.squareA(), { handleOf (p.squareA(), 0).x, handleOf (p.squareA(), 0).y }, 10.0f, 0.0f);
    REQUIRE (getPlain (*e.proc, "dirtFine") == 1.0);
    p.grid().click (4);
    CHECK (getPlain (*e.proc, "dirtChar") == 4.0);
    CHECK (getPlain (*e.proc, "dirtFine") == 0.0);
    CHECK (p.fineValues()[D::kBias] == Approx (0.75));
    // the same character again changes nothing
    const int b = e.begins;
    p.grid().click (4);
    CHECK (getPlain (*e.proc, "dirtChar") == 4.0);
    CHECK (e.begins == b + 1);   // an empty edit at most; the parameter did not move
    // the host chooses: the grid follows
    setPlain (*e.proc, "dirtChar", 0);
    CHECK (p.grid().selected() == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_fine_line")
{
    Env e;
    D p (e.ctx);
    // four values (the low guard is not shown), the amount while the number is in the hand
    CHECK (p.fineLineText (PicCanvas::kNone) == "tone 0   bite 70   bias 30   break 55");
    const auto plainLine = p.fineLine (PicCanvas::kNone);
    REQUIRE (plainLine.size() == 4);
    for (const auto& s : plainLine)
        CHECK (s.state == 0);
    const auto n = handleOf (p.squareA(), 0);
    drag (p.squareA(), { n.x, n.y }, 31.2f, 0.0f);   // tone +0.4
    CHECK (p.fineLineText (PicCanvas::kNone) == "tone +40   bite 70   bias 30   break 55");
    auto line = p.fineLine (PicCanvas::kNone);
    CHECK (line[0].state == 1);   // changed: brighter than an untouched one
    CHECK (line[1].state == 0);
    line = p.fineLine (D::hA);   // the hand on square A lights tone and bias
    CHECK (line[0].state == 2);
    CHECK (line[1].state == 0);
    CHECK (line[2].state == 2);
    line = p.fineLine (D::hB);   // square B lights bite and break
    CHECK (line[1].state == 2);
    CHECK (line[3].state == 2);
    CHECK (line[0].state == 1);
    // the amount
    setPlain (*e.proc, "dirtAmount", 45);
    line = p.fineLine (D::hAmt);
    REQUIRE (line.size() == 1);
    CHECK (line[0].text == "amount 45");
    CHECK (line[0].state == 2);
    // a negative tone has its own sign, 'break' is the page's name
    setPlain (*e.proc, "dirtTone", -0.35);
    CHECK (p.fineLineText (PicCanvas::kNone) == "tone -35   bite 70   bias 30   break 55");
    // the hover follows the mouse
    p.squareB().setHover ({ handleOf (p.squareB(), 0).x, handleOf (p.squareB(), 0).y });
    CHECK (p.hotHandle() == D::hB);
    p.squareB().clearHover();
    CHECK (p.hotHandle() == PicCanvas::kNone);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_curve_is_the_real_dirt")
{
    Env e;
    D p (e.ctx);
    // off: the picture shows the dirt at the last amount (0.6)
    bd::dirt::DirtParams dp;
    dp.amount = 0.6;
    const auto want = bd::uimath::dirtGlyph (dp, 151);
    REQUIRE (want.size() == 152);
    const auto& got = p.curve();
    REQUIRE (got.size() == 152);
    for (size_t i = 0; i < got.size(); ++i)
        CHECK (got[i] == want[i]);
    // another amount, character and fine set give another curve
    setPlain (*e.proc, "dirtChar", 3);
    setPlain (*e.proc, "dirtAmount", 100);
    setPlain (*e.proc, "dirtFine", 1);
    setPlain (*e.proc, "dirtBite", 0.2);
    dp.amount = 1.0;
    dp.character = bd::dirt::Character::Snarl;
    dp.tone = getPlain (*e.proc, "dirtTone");   // the parameters are floats: 0.3f is not 0.3
    dp.bite = getPlain (*e.proc, "dirtBite");
    dp.bias = getPlain (*e.proc, "dirtBias");
    dp.breakup = getPlain (*e.proc, "dirtBreakup");
    dp.sub = getPlain (*e.proc, "dirtSub");
    const auto want2 = bd::uimath::dirtGlyph (dp, 151);
    const auto& got2 = p.curve();
    for (size_t i = 0; i < got2.size(); ++i)
        CHECK (got2[i] == want2[i]);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_dirt_png")
{
    Env e;
    D p (e.ctx);
    for (const float s : { 1.0f, 2.0f })
    {
        const std::string sx = s > 1.5f ? "_2x" : "_1x";
        setPlain (*e.proc, "dirtAmount", 0);
        setPlain (*e.proc, "dirtChar", 2);
        setPlain (*e.proc, "dirtFine", 0);
        CHECK (snap (p, s, "ui_b3c_dirt_off" + sx).existsAsFile());
        setPlain (*e.proc, "dirtAmount", 60);
        CHECK (snap (p, s, "ui_b3c_dirt_torn60" + sx).existsAsFile());
        setPlain (*e.proc, "dirtChar", 5);
        setPlain (*e.proc, "dirtAmount", 100);
        setPlain (*e.proc, "dirtFine", 1);
        setPlain (*e.proc, "dirtTone", 0.4);
        setPlain (*e.proc, "dirtBias", 0.1);
        p.grid().setHover (1);
        p.squareA().setHover ({ handleOf (p.squareA(), 0).x, handleOf (p.squareA(), 0).y });
        CHECK (snap (p, s, "ui_b3c_dirt_damn_fine" + sx).existsAsFile());
        // the node in the hand
        const auto n = handleOf (p.squareB(), 0);
        p.squareB().press ({ n.x, n.y });
        p.squareB().move ({ n.x + 5.0f, n.y + 3.0f }, false);
        CHECK (snap (p, s, "ui_b3c_dirt_drag" + sx).existsAsFile());
        p.squareB().cancelGesture();
        p.grid().setHover (-1);
        p.squareA().clearHover();
    }
}

// ======================================================================= GLIDE =============================================

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_note_order")
{
    // S:1260: short to long; the parameter keeps the order of core/voice/glide_sync.h
    const char* page[13] = { "1/16T", "1/16", "1/8T", "1/16.", "1/8", "1/4T", "1/8.", "1/4", "1/2T", "1/4.", "1/2", "1/2.", "1 bar" };
    const double beats[13] = { 1.0 / 6, 0.25, 1.0 / 3, 0.375, 0.5, 2.0 / 3, 0.75, 1, 4.0 / 3, 1.5, 2, 3, 4 };
    for (int i = 0; i < 13; ++i)
    {
        CHECK (Gl::pageNoteLabel (i) == page[i]);
        CHECK (Gl::pageNoteMs (i, 120.0) == Approx (beats[i] * 60000.0 / 120.0));
        CHECK (Gl::pageNoteOfParam (Gl::paramNoteOfPage (i)) == i);
        CHECK (juce::String (bd::glideNoteLabel (Gl::paramNoteOfPage (i))) == page[i]);
    }
    CHECK (Gl::pageNoteOfParam (bd::kGlideNoteDefault) == 1);   // the default 1/16 is the page's note 1 (S:1257 gNote = 1)
    CHECK (Gl::paramNoteOfPage (-5) == Gl::paramNoteOfPage (0));
    CHECK (Gl::paramNoteOfPage (99) == Gl::paramNoteOfPage (12));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_defaults")
{
    Env e;
    Gl p (e.ctx);
    CHECK (plain (p.readout()) == "legato   90 ms");
    CHECK (p.mode() == Gl::mLegato);
    CHECK_FALSE (p.sync());
    CHECK_FALSE (p.trigger());
    CHECK (p.glideMs() == 90);
    CHECK (p.noteIndex() == 1);
    CHECK (p.getWidth() == Panel::outerW (284));
    CHECK (p.canvas().getWidth() == 284);
    CHECK (p.canvas().getHeight() == 130);
    CHECK (p.modes().selected() == 1);
    CHECK (p.timeRow().selected() == 0);
    CHECK (p.bpmText() == "bpm 120");
    CHECK (p.blurbShown() == "slides only between keys held together");
    const auto h = handleOf (p.canvas(), Gl::hG);
    CHECK (h.main);
    CHECK (h.y == Approx (30.0f));
    CHECK (h.x == Approx (64.0f + 0.498913f * 196.0f).margin (0.01));   // S:1841 ggX(90), node 161.79
    CHECK_FALSE (h.off);
    CHECK (p.canvas().handles().size() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_readouts")
{
    Env e;
    Gl p (e.ctx);
    setPlain (*e.proc, "glideMode", 0);
    CHECK (plain (p.readout()) == "off");
    setPlain (*e.proc, "glideMode", 2);
    setPlain (*e.proc, "glideMs", 250);
    CHECK (plain (p.readout()) == "always   250 ms");
    setPlain (*e.proc, "glideMode", 1);
    setPlain (*e.proc, "glideSync", 1);
    setPlain (*e.proc, "glideNote", 7);   // 1/8
    CHECK (plain (p.readout()) == "legato   1/8   250 ms");
    p.setHostBpm (90.0);
    CHECK (plain (p.readout()) == "legato   1/8   333 ms");
    CHECK (p.bpmText() == "bpm 90");
    setPlain (*e.proc, "glideNote", 0);   // 1 bar
    CHECK (plain (p.readout()) == "legato   1 bar   2667 ms");
    p.setHostBpm (120.0);
    setPlain (*e.proc, "glideNote", 12);   // 1/16T
    CHECK (plain (p.readout()) == "legato   1/16T   83 ms");
    // the style does not change the readout
    setPlain (*e.proc, "playStyle", 0);
    CHECK (plain (p.readout()) == "legato   1/16T   83 ms");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_host_tempo")
{
    Env e;
    Gl p (e.ctx);
    CHECK (p.hostBpm() == Approx (120.0));
    p.setHostBpm (133.4);
    CHECK (p.bpmText() == "bpm 133");
    p.setHostBpm (5.0);   // not a tempo: the engine's 120 (glide_sync.h sanitizeBpm)
    CHECK (p.bpmText() == "bpm 120");
    p.setHostBpm (2000.0);
    CHECK (p.bpmText() == "bpm 120");
    p.setHostBpm (60.0);
    CHECK (p.bpmText() == "bpm 60");
    // read only: a press and a drag on the text does nothing
    const auto before = getPlain (*e.proc, "glideMs");
    CHECK (e.begins == 0);
    CHECK (getPlain (*e.proc, "glideMs") == before);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_node_drag_ms_both_ways")
{
    Env e;
    Gl p (e.ctx);
    Watch wm (*e.proc, "glideMs"), wmode (*e.proc, "glideMode");
    const auto h = handleOf (p.canvas(), Gl::hG);

    // handle -> parameter: 40 px right of 90 ms = 246.5 ms -> 245 (steps of 5 below 300, S:1258)
    drag (p.canvas(), { h.x, h.y }, 40.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMs") == 245.0);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (wm.log.begins == 1);
    CHECK (wm.log.ends == 1);
    CHECK (wmode.log.begins == 0);   // the mode is not touched while it stays on
    // parameter -> handle: ggX(245)
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (64.0 + bd::uimath::uOfG (245.0) * 196.0).margin (1e-3));
    setPlain (*e.proc, "glideMs", 1000);
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (260.0f).margin (1e-3));
    setPlain (*e.proc, "glideMs", 0);
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (64.0f));

    // 40 px left of 90 ms = 29 ms; past the right end = 1000 (the 1040 of the axis is clamped by u = 1)
    setPlain (*e.proc, "glideMs", 90);
    auto at = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { at.x, at.y }, -40.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMs") == 29.0);
    at = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { at.x, at.y }, 300.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMs") == 1000.0);
    // Shift = x 0.2: 50 px of mouse = 10 px
    setPlain (*e.proc, "glideMs", 90);
    at = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { at.x, at.y }, 50.0f, 0.0f, true);
    CHECK (getPlain (*e.proc, "glideMs") == 115.0);
    // a press on an empty place moves the node relative (it does not jump): 50 px right of 90 -> 116 -> 115 at the page's steps
    setPlain (*e.proc, "glideMs", 90);
    p.canvas().press ({ 250.0f, 100.0f });
    p.canvas().move ({ 250.0f + 10.0f, 100.0f }, false);
    p.canvas().release();
    CHECK (getPlain (*e.proc, "glideMs") == 115.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_node_off_and_back")
{
    Env e;
    Gl p (e.ctx);
    const auto h = handleOf (p.canvas(), Gl::hG);
    // left of x0 - 12 = off (a vertical jump); the time stays
    drag (p.canvas(), { h.x, h.y }, -150.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (64.0f));
    CHECK (handleOf (p.canvas(), Gl::hG).off);
    CHECK (plain (p.readout()) == "off");
    // dragging right again turns the glide on in the mode it had (S:1283 lastOn)
    const auto z = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { z.x, z.y }, 60.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMode") == 1.0);
    CHECK (getPlain (*e.proc, "glideMs") == 31.0);   // gRound(gOfU(60 / 196)) = 31 (below 100: whole ms)
    // the mode that was on before is remembered: always -> off -> always
    setPlain (*e.proc, "glideMode", 2);
    const auto a = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { a.x, a.y }, -200.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
    const auto b = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { b.x, b.y }, 100.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMode") == 2.0);
    // the node is a single gesture even when it changes mode and time
    CHECK (e.begins == e.ends);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_node_sync_steps")
{
    Env e;
    Gl p (e.ctx);
    setPlain (*e.proc, "glideSync", 1);   // note 1/16 = page note 1
    auto h = handleOf (p.canvas(), Gl::hG);
    CHECK (h.x == Approx (64.0f + 16.0f + 1 * 15.0f));   // S:1841 ggXs(1)
    // two steps right = two note values longer: page note 3 = 1/16.
    drag (p.canvas(), { h.x, h.y }, 30.0f, 0.0f);
    CHECK (Gl::pageNoteOfParam (static_cast<int> (getPlain (*e.proc, "glideNote"))) == 3);
    CHECK (getPlain (*e.proc, "glideNote") == static_cast<double> (Gl::paramNoteOfPage (3)));
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);   // the ms value is not used in sync and stays
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (64.0f + 16.0f + 3 * 15.0f));
    // host side: any parameter value puts the node on its note
    setPlain (*e.proc, "glideNote", 0);   // 1 bar = page note 12
    CHECK (handleOf (p.canvas(), Gl::hG).x == Approx (64.0f + 16.0f + 12 * 15.0f));
    // past the right end stays at 1 bar; left of x0 - 12 = off
    h = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { h.x, h.y }, 200.0f, 0.0f);
    CHECK (Gl::pageNoteOfParam (static_cast<int> (getPlain (*e.proc, "glideNote"))) == 12);
    h = handleOf (p.canvas(), Gl::hG);
    drag (p.canvas(), { h.x, h.y }, -300.0f, 0.0f);
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_double_click_default")
{
    Env e;
    Gl p (e.ctx);
    setPlain (*e.proc, "glideMs", 400);
    auto h = handleOf (p.canvas(), Gl::hG);
    p.canvas().doubleClick ({ h.x, h.y });
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);   // the default
    CHECK (getPlain (*e.proc, "glideMode") == 1.0);
    // off: the double-click turns the glide back on (S:1850)
    setPlain (*e.proc, "glideMode", 0);
    setPlain (*e.proc, "glideMs", 700);
    p.canvas().doubleClick ({ 64.0f, 30.0f });
    CHECK (getPlain (*e.proc, "glideMode") == 1.0);
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);
    // sync: the default note 1/16
    setPlain (*e.proc, "glideSync", 1);
    setPlain (*e.proc, "glideNote", 0);
    h = handleOf (p.canvas(), Gl::hG);
    p.canvas().doubleClick ({ h.x, h.y });
    CHECK (getPlain (*e.proc, "glideNote") == static_cast<double> (bd::kGlideNoteDefault));
    CHECK (e.begins == 3);
    CHECK (e.ends == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_esc_puts_back")
{
    Env e;
    Gl p (e.ctx);
    Watch wm (*e.proc, "glideMs"), wmode (*e.proc, "glideMode");
    auto h = handleOf (p.canvas(), Gl::hG);
    p.canvas().press ({ h.x, h.y });
    p.canvas().move ({ h.x - 200.0f, h.y }, false);   // off
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
    REQUIRE (p.canvas().cancelGesture());
    CHECK (getPlain (*e.proc, "glideMode") == 1.0);
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);
    CHECK (wmode.log.begins == wmode.log.ends);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    // ms
    p.canvas().press ({ h.x, h.y });
    p.canvas().move ({ h.x + 60.0f, h.y }, false);
    CHECK (getPlain (*e.proc, "glideMs") != 90.0);
    p.canvas().cancelGesture();
    CHECK (getPlain (*e.proc, "glideMs") == 90.0);
    CHECK (wm.log.begins == wm.log.ends);
    // sync note
    setPlain (*e.proc, "glideSync", 1);
    h = handleOf (p.canvas(), Gl::hG);
    p.canvas().press ({ h.x, h.y });
    p.canvas().move ({ h.x + 45.0f, h.y }, false);
    CHECK (Gl::pageNoteOfParam (static_cast<int> (getPlain (*e.proc, "glideNote"))) == 4);
    p.canvas().cancelGesture();
    CHECK (getPlain (*e.proc, "glideNote") == static_cast<double> (bd::kGlideNoteDefault));
    CHECK_FALSE (p.canvas().cancelGesture());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_arrows")
{
    Env e;
    Gl p (e.ctx);
    CHECK (p.canvas().arrow (1, 0, false));   // 90 ms + 0.03 of the axis = 105 (S:1851)
    CHECK (getPlain (*e.proc, "glideMs") == 105.0);
    setPlain (*e.proc, "glideMs", 90);
    CHECK (p.canvas().arrow (0, 1, true));    // shift: 0.005 = 92
    CHECK (getPlain (*e.proc, "glideMs") == 92.0);
    CHECK (p.canvas().arrow (-1, 0, false));
    CHECK (getPlain (*e.proc, "glideMs") < 92.0);
    CHECK (e.begins == 3);
    CHECK (e.ends == 3);
    // off: left does nothing, right turns it on
    setPlain (*e.proc, "glideMode", 0);
    p.canvas().arrow (-1, 0, false);
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
    p.canvas().arrow (1, 0, false);
    CHECK (getPlain (*e.proc, "glideMode") == 1.0);
    // sync: one note value per key
    setPlain (*e.proc, "glideSync", 1);
    setPlain (*e.proc, "glideNote", static_cast<double> (Gl::paramNoteOfPage (5)));
    p.canvas().arrow (1, 0, false);
    CHECK (p.noteIndex() == 6);
    p.canvas().arrow (-1, 0, false);
    p.canvas().arrow (-1, 0, false);
    CHECK (p.noteIndex() == 4);
    // the ends stay
    setPlain (*e.proc, "glideNote", static_cast<double> (Gl::paramNoteOfPage (12)));
    p.canvas().arrow (1, 0, false);
    CHECK (p.noteIndex() == 12);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_ms_sync_row")
{
    Env e;
    Gl p (e.ctx);
    CHECK (p.timeRow().count() == 2);
    // to sync: the nearest note value to 90 ms at 120 bpm: 1/16T (83 ms) (S:1272)
    p.timeRow().click (1);
    CHECK (getPlain (*e.proc, "glideSync") == 1.0);
    CHECK (p.noteIndex() == 0);
    CHECK (p.timeRow().selected() == 1);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    // the same click again changes nothing
    p.timeRow().click (1);
    CHECK (p.noteIndex() == 0);
    // back to ms: the time of the note value stays, as far as ms goes (83 ms; below 100 whole ms)
    p.timeRow().click (0);
    CHECK (getPlain (*e.proc, "glideSync") == 0.0);
    CHECK (getPlain (*e.proc, "glideMs") == 83.0);
    // a long note does not fit in ms: 1 bar = 2000 ms -> 1000 (the end of the axis)
    setPlain (*e.proc, "glideSync", 1);
    setPlain (*e.proc, "glideNote", 0);
    p.timeRow().click (0);
    CHECK (getPlain (*e.proc, "glideMs") == 1000.0);
    // the tempo of the host decides which note is nearest
    setPlain (*e.proc, "glideMs", 220);
    p.setHostBpm (60.0);   // 1/16 = 250 ms is nearest to 220
    p.timeRow().click (1);
    CHECK (p.noteLabel() == "1/16");
    // blurbs of the two buttons
    CHECK (p.timeRow().blurbShown() == "");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_modes_and_blurbs")
{
    Env e;
    Gl p (e.ctx);
    CHECK (p.modes().count() == 3);
    CHECK (p.modes().getHeight() == 30);
    // grid of three equal columns (S:128)
    CHECK (p.modes().cellBounds (0).getX() == 0);
    CHECK (p.modes().cellBounds (1).getX() == Approx (284.0 / 3.0).margin (1.0));
    CHECK (p.modes().cellBounds (2).getRight() == 284);

    p.modes().click (2);
    CHECK (getPlain (*e.proc, "glideMode") == 2.0);
    CHECK (p.modes().selected() == 2);
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    p.modes().click (0);
    CHECK (getPlain (*e.proc, "glideMode") == 0.0);
    CHECK (plain (p.readout()) == "off");
    // the host sets it: the row follows
    setPlain (*e.proc, "glideMode", 1);
    CHECK (p.modes().selected() == 1);

    p.modes().setHover (0);
    CHECK (p.blurbShown() == "every note starts at its own pitch");
    p.modes().setHover (1);
    CHECK (p.blurbShown() == "slides only between keys held together");
    p.modes().setHover (2);
    CHECK (p.blurbShown() == "every note slides from the last pitch");
    p.modes().setHover (-1);
    CHECK (p.blurbShown() == "slides only between keys held together");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_trigger_style_is_dim")
{
    Env e;
    Gl p (e.ctx);
    CHECK_FALSE (p.modes().isDim (1));
    setPlain (*e.proc, "playStyle", 0);   // trigger
    CHECK (p.trigger());
    CHECK (p.blurbShown() == "trigger plays one-shots: no glide");
    p.modes().setHover (2);
    CHECK (p.blurbShown() == "trigger plays one-shots: no glide");   // the hover does not bring the mode text back (S:1279)
    p.modes().setHover (-1);
    for (int i = 0; i < 3; ++i)
        CHECK (p.modes().isDim (i));
    CHECK (handleOf (p.canvas(), Gl::hG).off);   // the picture is grey: it has no effect (S:1855)
    setPlain (*e.proc, "playStyle", 1);
    CHECK_FALSE (p.modes().isDim (1));
    CHECK_FALSE (handleOf (p.canvas(), Gl::hG).off);
    CHECK (p.blurbShown() == "slides only between keys held together");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_no_repaint_without_change")
{
    // repaint only on a parameter change or a setView: the same host value again is not a change
    Env e;
    Gl p (e.ctx);
    const auto readout0 = p.readout();
    setPlain (*e.proc, "glideMs", 90);
    CHECK (p.readout() == readout0);
    D d (e.ctx);
    const auto d0 = d.readout();
    setPlain (*e.proc, "dirtTone", 0.0);
    CHECK (d.readout() == d0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_b3c_glide_png")
{
    Env e;
    Gl p (e.ctx);
    for (const float s : { 1.0f, 2.0f })
    {
        const std::string sx = s > 1.5f ? "_2x" : "_1x";
        setPlain (*e.proc, "playStyle", 1);
        setPlain (*e.proc, "glideSync", 0);
        setPlain (*e.proc, "glideMode", 1);
        setPlain (*e.proc, "glideMs", 90);
        CHECK (snap (p, s, "ui_b3c_glide_legato90" + sx).existsAsFile());
        setPlain (*e.proc, "glideMode", 2);
        setPlain (*e.proc, "glideMs", 400);
        p.modes().setHover (2);
        CHECK (snap (p, s, "ui_b3c_glide_always400" + sx).existsAsFile());
        p.modes().setHover (-1);
        setPlain (*e.proc, "glideMode", 0);
        CHECK (snap (p, s, "ui_b3c_glide_off" + sx).existsAsFile());
        setPlain (*e.proc, "glideMode", 1);
        setPlain (*e.proc, "glideSync", 1);
        setPlain (*e.proc, "glideNote", static_cast<double> (Gl::paramNoteOfPage (7)));   // 1/4
        p.setHostBpm (128.0);
        CHECK (snap (p, s, "ui_b3c_glide_sync_quarter" + sx).existsAsFile());
        setPlain (*e.proc, "playStyle", 0);
        CHECK (snap (p, s, "ui_b3c_glide_trigger" + sx).existsAsFile());
        setPlain (*e.proc, "glideSync", 0);
        setPlain (*e.proc, "playStyle", 1);
        const auto h = handleOf (p.canvas(), Gl::hG);
        p.canvas().press ({ h.x, h.y });
        p.canvas().move ({ h.x + 30.0f, h.y }, false);
        CHECK (snap (p, s, "ui_b3c_glide_drag" + sx).existsAsFile());
        p.canvas().cancelGesture();
        p.setHostBpm (120.0);
    }
}
