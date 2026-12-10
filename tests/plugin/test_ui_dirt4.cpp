// Step 4, package W4-B: the DIRT panel. Two XY squares (A: tone x bias, "one wave"; B: break x bite, "the whole hit"),
// six lower-case characters in 3 columns x 2 rows, the amount is the number in the head and is dragged up / down, the low
// guard is not shown. Logic without pixels; PNGs go to build/ui-snapshots for human review.
#include <cctype>
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/PanelDirt.h"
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
        int begins = 0, ends = 0;   // the history hooks: one begin / end pair = one undo step
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };
    };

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

    PicHandle node (PicCanvas& c)
    {
        const auto hs = c.handles();
        REQUIRE (hs.size() == 1);
        return hs[0];
    }

    void drag (PicCanvas& c, juce::Point<float> from, float dx, float dy)
    {
        c.press (from);
        c.move ({ from.x + dx, from.y + dy }, false);
        c.release();
    }

    using D = PanelDirt;

    juce::String plain_text (D& p) { return stripEmph (p.readout()).trim(); }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_square_drag_changes_two_params_in_one_undo_step")
{
    Env e;
    D p (e.ctx);
    Watch wTone (*e.proc, "dirtTone"), wBias (*e.proc, "dirtBias"), wBite (*e.proc, "dirtBite"), wBreak (*e.proc, "dirtBreakup");

    // square A: tone x bias in one drag (the diagonal), the others stay at the character's values
    const auto a = node (p.squareA());
    drag (p.squareA(), { a.x, a.y }, 39.0f, -31.2f);   // tone +0.5, bias +0.2 (156 px = the whole range)
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.5).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.5).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBite") == Approx (0.7).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.55).margin (1e-6));
    CHECK (e.begins == 1);   // one history step
    CHECK (e.ends == 1);
    CHECK (wTone.log.begins == 1);   // one host gesture per parameter
    CHECK (wTone.log.ends == 1);
    CHECK (wBias.log.begins == 1);
    CHECK (wBias.log.ends == 1);
    CHECK (wBite.log.begins <= 1);   // put at the character's values when the switch went on, still one gesture
    CHECK (wBite.log.begins == wBite.log.ends);

    // square B: break x bite
    const int breakBefore = wBreak.log.begins;   // the first drag put the character's value there already
    const auto b = node (p.squareB());
    drag (p.squareB(), { b.x, b.y }, -31.2f, -31.2f);   // break -0.2, bite +0.2
    CHECK (getPlain (*e.proc, "dirtBreakup") == Approx (0.35).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtBite") == Approx (0.9).margin (1e-6));
    CHECK (e.begins == 2);
    CHECK (e.ends == 2);
    CHECK (wBreak.log.begins == breakBefore + 1);
    CHECK (wBreak.log.ends == wBreak.log.begins);
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.5).margin (1e-6));   // A is untouched by B's drag

    // a drag along one axis changes one parameter only
    const auto a2 = node (p.squareA());
    drag (p.squareA(), { a2.x, a2.y }, 0.0f, 15.6f);   // bias -0.1
    CHECK (getPlain (*e.proc, "dirtBias") == Approx (0.4).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtTone") == Approx (0.5).margin (1e-6));
    CHECK (e.begins == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_node_is_an_xy_handle_of_the_panel_colour")
{
    Env e;
    D p (e.ctx);
    for (PicCanvas* c : { &p.squareA(), &p.squareB() })
    {
        const auto h = node (*c);
        REQUIRE (h.axis.has_value());
        CHECK (*h.axis == HandleArt::Axis::xy);
        CHECK (PicCanvas::axisOf (h) == HandleArt::Axis::xy);
        CHECK (h.main);
        CHECK (h.kind == PicHandle::Kind::node);
        CHECK (h.colour == colourOf (Setting::dirt));   // HandleArt makes the contrast pair of it
    }
    // lit when the dirt is on, grey when it is off
    CHECK (node (p.squareA()).off);
    setPlain (*e.proc, "dirtAmount", 50);
    CHECK_FALSE (node (p.squareA()).off);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_amount_is_dragged_up_and_down")
{
    Env e;
    D p (e.ctx);
    const auto ab = p.amountBounds();
    REQUIRE_FALSE (ab.isEmpty());
    REQUIRE (p.headBounds().contains (ab));
    const juce::Point<float> on { static_cast<float> (ab.getCentreX()), static_cast<float> (ab.getCentreY()) };

    REQUIRE (p.amountPress (on));
    CHECK (p.amountDragging());
    p.amountMove (on.y - 80.0f, false);   // up = more: 200 px = the whole range
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (40.0).margin (1e-3));
    p.amountMove (on.y - 80.0f, false);   // no move, no change
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (40.0).margin (1e-3));
    p.amountMove (on.y - 80.0f + 30.0f, false);   // down = less
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (25.0).margin (1e-3));
    CHECK (p.hotHandle() == D::hAmt);
    CHECK (p.fineLineText (p.hotHandle()) == "amount 25");
    p.amountRelease();
    CHECK_FALSE (p.amountDragging());
    CHECK (e.begins == 1);   // one gesture = one step
    CHECK (e.ends == 1);
    CHECK (plain_text (p) == "torn   25");

    // far down: 0 = off; far up: 100
    REQUIRE (p.amountPress (on));
    p.amountMove (on.y + 1000.0f, false);
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (0.0).margin (1e-6));
    p.amountMove (on.y - 5000.0f, false);
    CHECK (getPlain (*e.proc, "dirtAmount") == Approx (100.0).margin (1e-6));
    p.amountRelease();
    CHECK (e.begins == 2);

    // a press without a move is no edit
    REQUIRE (p.amountPress (on));
    p.amountRelease();
    CHECK (e.begins == 2);

    // a real mouse press on the number of the head
    CHECK_FALSE (p.amountPress ({ 20.0f, on.y }));   // the name side of the head is not the number
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_content_fits_382_by_380")
{
    Env e;
    D p (e.ctx);
    CHECK (D::kContentW == 382);
    CHECK (D::kContentH <= 380);
    CHECK (p.getWidth() == Panel::outerW (382));
    CHECK (p.getHeight() == Panel::outerH (D::kContentH));
    CHECK (p.getWidth() == 420);   // the slot is 420 x 432
    CHECK (p.getHeight() <= 432);

    const auto area = p.contentBounds();
    CHECK (area.getWidth() == 382);
    for (juce::Component* c : { static_cast<juce::Component*> (&p.grid()), static_cast<juce::Component*> (&p.squareA()),
                                static_cast<juce::Component*> (&p.squareB()) })
        CHECK (area.contains (c->getBounds()));
    CHECK (p.squareA().getWidth() == 184);
    CHECK (p.squareA().getHeight() == 184);
    CHECK (p.squareB().getWidth() == 184);
    CHECK (p.squareB().getX() == p.squareA().getRight() + 14);
    CHECK (p.squareB().getRight() == area.getRight());
    CHECK (p.squareB().getY() == p.squareA().getY());
    CHECK (p.grid().getHeight() == 60);
    // the lines under the squares are inside the content too
    CHECK (area.getBottom() >= p.squareA().getBottom() + 6 + D::kLineH + 4 + D::kHintH);

    // the panel the editor places in the slot keeps this size when the content is asked again
    p.setContentSize (D::kContentW, D::kContentH);
    CHECK (p.getWidth() == 420);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_character_names_are_lower_case")
{
    Env e;
    D p (e.ctx);
    const char* want[6] = { "ember", "fist", "torn", "snarl", "disrespect", "damn" };
    REQUIRE (p.grid().count() == 6);
    for (int i = 0; i < 6; ++i)
    {
        CHECK (p.grid().nameOf (i) == want[i]);
        CHECK (p.grid().nameOf (i) == p.grid().nameOf (i).toLowerCase());
    }
    // 3 columns x 2 rows
    CHECK (p.grid().cellBounds (0).getY() == p.grid().cellBounds (2).getY());
    CHECK (p.grid().cellBounds (3).getY() == p.grid().cellBounds (0).getY() + ChoiceGrid::kCellH);
    CHECK (p.grid().cellBounds (0).getX() == p.grid().cellBounds (3).getX());
    CHECK (p.grid().cellBounds (2).getRight() <= p.grid().getWidth());
    // the head and the texts of the panel
    for (int c = 0; c < 6; ++c)
    {
        setPlain (*e.proc, "dirtChar", c);
        const auto ro = plain_text (p);
        CHECK (ro == ro.toLowerCase());
    }
    CHECK (p.hintShown() == p.hintShown().toLowerCase());
    setPlain (*e.proc, "dirtAmount", 40);
    CHECK (p.hintShown() == p.hintShown().toLowerCase());
    for (const auto& s : p.fineLine (PicCanvas::kNone))
        CHECK (s.text == s.text.toLowerCase());
    // the name the host sees is not touched
    CHECK (juce::String (bd::dirt::characterDef (bd::dirt::Character::Torn).name) == "TORN");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_low_guard_is_not_shown_but_stays")
{
    Env e;
    D p (e.ctx);
    // no handle, no span and no word for it
    CHECK (node (p.squareA()).kind == PicHandle::Kind::node);
    CHECK (p.squareA().handles().size() == 1);
    CHECK (p.squareB().handles().size() == 1);
    for (const auto& s : p.fineLine (PicCanvas::kNone))
        CHECK_FALSE (s.text.containsIgnoreCase ("low"));
    CHECK (p.fineLine (PicCanvas::kNone).size() == 4);
    // the parameter is there and takes the value of the character
    const double sub0 = getPlain (*e.proc, "dirtSub");
    const auto a = node (p.squareA());
    drag (p.squareA(), { a.x, a.y }, 20.0f, 20.0f);
    const auto b = node (p.squareB());
    drag (p.squareB(), { b.x, b.y }, 20.0f, 20.0f);
    CHECK (getPlain (*e.proc, "dirtSub") == Approx (sub0).margin (1e-6));
    CHECK (getPlain (*e.proc, "dirtSub") == Approx (0.45).margin (1e-6));   // torn
    setPlain (*e.proc, "dirtFine", 0);
    p.grid().click (1);
    CHECK (p.fineValues()[D::kSub] == Approx (bd::dirt::characterDef (bd::dirt::Character::Fist).def.sub));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_background_is_the_live_picture")
{
    Env e;
    D p (e.ctx);
    // the second square: the first 300 ms of a kick, clean and through the real dirt
    const auto& k = p.kick();
    REQUIRE (static_cast<int> (k.clean.size()) == D::kBgPoints);
    REQUIRE (static_cast<int> (k.dirt.size()) == D::kBgPoints);
    float peakClean = 0.0f, diff = 0.0f;
    for (int i = 0; i < D::kBgPoints; ++i)
    {
        peakClean = std::max (peakClean, std::abs (k.clean[static_cast<size_t> (i)]));
        diff = std::max (diff, std::abs (k.clean[static_cast<size_t> (i)] - k.dirt[static_cast<size_t> (i)]));
    }
    CHECK (peakClean == Approx (0.9f).margin (0.05f));
    CHECK (diff > 0.01f);   // the dirt is in it (off shows the last amount, 0.6)

    // cached: nothing changed, nothing rendered again; a changed value renders once
    const int n0 = p.kickRenders();
    p.kick();
    p.kick();
    CHECK (p.kickRenders() == n0);
    setPlain (*e.proc, "dirtBite", 0.2);
    setPlain (*e.proc, "dirtFine", 1);
    p.kick();
    p.kick();
    CHECK (p.kickRenders() == n0 + 1);
    // painting the panel does not render again
    renderToPng (p, p.getWidth(), p.getHeight(), 1.0f, "ui_dirt4_bg_check");
    CHECK (p.kickRenders() == n0 + 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dirt4_png")
{
    Env e;
    D p (e.ctx);
    for (const float s : { 1.0f, 2.0f })
    {
        const std::string sx = s > 1.5f ? "_2x" : "_1x";
        setPlain (*e.proc, "dirtAmount", 0);
        setPlain (*e.proc, "dirtChar", 2);
        setPlain (*e.proc, "dirtFine", 0);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), s, "ui_dirt4_off" + sx).existsAsFile());
        setPlain (*e.proc, "dirtAmount", 65);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), s, "ui_dirt4_torn65" + sx).existsAsFile());
        setPlain (*e.proc, "dirtChar", 5);
        setPlain (*e.proc, "dirtAmount", 100);
        setPlain (*e.proc, "dirtFine", 1);
        setPlain (*e.proc, "dirtTone", 0.4);
        setPlain (*e.proc, "dirtBias", 0.1);
        p.grid().setHover (1);
        const auto a = node (p.squareA());
        p.squareA().setHover ({ a.x, a.y });
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), s, "ui_dirt4_damn_hover" + sx).existsAsFile());
        const auto b = node (p.squareB());
        p.squareB().press ({ b.x, b.y });
        p.squareB().move ({ b.x + 12.0f, b.y - 9.0f }, false);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), s, "ui_dirt4_drag" + sx).existsAsFile());
        p.squareB().cancelGesture();
        const auto ab = p.amountBounds();
        p.amountPress ({ static_cast<float> (ab.getCentreX()), static_cast<float> (ab.getCentreY()) });
        p.amountMove (static_cast<float> (ab.getCentreY()) - 4.0f, false);
        CHECK (renderToPng (p, p.getWidth(), p.getHeight(), s, "ui_dirt4_amount_drag" + sx).existsAsFile());
        p.amountCancel();
        p.grid().setHover (-1);
        p.squareA().clearHover();
    }
}
