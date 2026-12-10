// B2-D: the panel framework (Panel, PanelHost, PicCanvas, ModeRow, ValueStrip). Logic without pixels; PNGs of a demo panel
// go to build/ui-snapshots for human review.
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"
#include "plugin/ui/ValueStrip.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin::ui;
using Catch::Approx;

namespace
{
    // A UiContext with counters for the edit hooks.
    struct Env
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        int begins = 0, ends = 0;
        UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };
    };

    struct TestPanel : Panel
    {
        juce::String ro;
        TestPanel (const char* n, int cw, int ch) : Panel (n, cw, ch) {}
        juce::String readout() const override { return ro; }
        juce::Rectangle<int> laid;
        void layoutContent (juce::Rectangle<int> a) override { laid = a; }
    };

    PicHandle node (int id, float x, float y, bool main = false)
    {
        PicHandle h;
        h.id = id;
        h.kind = PicHandle::Kind::node;
        h.x = x;
        h.y = y;
        h.main = main;
        return h;
    }

    PicHandle hline (int id, float y, float x0, float x1)
    {
        PicHandle h;
        h.id = id;
        h.kind = PicHandle::Kind::hline;
        h.y = y;
        h.a0 = x0;
        h.a1 = x1;
        return h;
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_shell_geometry")
{
    TestPanel p ("filter", 382, 190);
    CHECK (p.getWidth() == 382 + 2 * (1 + 18));
    CHECK (p.getHeight() == 190 + 2 + 16 + 20 + 14);
    CHECK (Panel::contentWFor (p.getWidth()) == 382);
    CHECK (Panel::outerW (382) == 420);   // the page's 420 px panel holds a 382 px picture

    const auto head = p.headBounds();
    CHECK (head.getX() == 19);
    CHECK (head.getY() == 17);
    CHECK (head.getHeight() == 20);
    CHECK (head.getWidth() == 382);
    const auto c = p.contentBounds();
    CHECK (c.getY() == 37);
    CHECK (c.getWidth() == 382);
    CHECK (c.getHeight() == 190);
    CHECK (c.getBottom() == p.getHeight() - 1 - 14);
    p.relayout();
    CHECK (p.laid == c);   // layoutContent got the content area

    p.setContentSize (382, 260);
    CHECK (p.contentBounds().getHeight() == 260);
    CHECK (p.laid.getHeight() == 260);

    CHECK (stripEmph (juce::String ("LP ") + emph ("1.3 kHz") + " res " + emph ("40")) == "LP 1.3 kHz res 40");
    p.ro = emph ("x");
    p.setName ("clip");
    CHECK (p.getName() == "clip");
}

// The popup place (S:1399): without a slot every panel is a popup; in the editor only the preset list is (step 4).
TEST_CASE_METHOD (PluginTestFixture, "ui_panel_host_placement_clamps_to_both_ends")
{
    const int frameW = 1280, w = 420;
    const juce::Rectangle<int> first { 20, 38, 80, 88 }, last { 1180, 38, 80, 88 }, mid { 600, 38, 80, 88 };
    CHECK (PanelHost::placement (w, first, frameW) == juce::Point<int> (8, 126 + 4));   // not off the left side
    CHECK (PanelHost::placement (w, last, frameW).x == frameW - w - 8);                  // not off the right side
    CHECK (PanelHost::placement (w, last, frameW).y == 130);
    CHECK (PanelHost::placement (w, mid, frameW).x == 640 - 210);                         // centred under the icon
    CHECK (PanelHost::placement (2000, mid, frameW).x == 8);                              // wider than the frame: 8

    Env env;
    PanelHost host;
    host.setBounds (0, 0, frameW, frame::h);
    TestPanel p ("clip", Panel::contentWFor (w), 100);
    host.open (p, last);
    CHECK (p.getX() == frameW - w - 8);
    CHECK (p.getY() == 130);
    CHECK (p.getRight() + 8 == frameW);
    host.open (p, first);   // the same panel again only places it again
    CHECK (p.getX() == 8);
    CHECK (host.current() == &p);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_host_one_open_at_a_time_and_reports")
{
    PanelHost host;
    host.setBounds (0, 0, frame::w, frame::h);
    TestPanel a ("wave", 300, 80), b ("glide", 300, 80);
    std::vector<std::pair<juce::String, bool>> log;
    host.onOpenChange = [&] (Panel& p, bool open) { log.emplace_back (p.getName(), open); };

    host.open (a, { 100, 38, 80, 88 });
    CHECK (host.isOpen());
    CHECK (a.isVisible());
    CHECK (a.getParentComponent() == &host);

    host.open (b, { 300, 38, 80, 88 });   // closes a first
    CHECK (host.current() == &b);
    CHECK_FALSE (a.isVisible());
    CHECK (a.getParentComponent() == nullptr);
    CHECK (b.isVisible());

    host.toggle (b, { 300, 38, 80, 88 });   // the tap on the open one's icon
    CHECK_FALSE (host.isOpen());
    host.toggle (a, { 100, 38, 80, 88 });
    CHECK (host.current() == &a);
    host.close();
    host.close();   // twice: nothing

    REQUIRE (log.size() == 6);
    CHECK (log[0] == std::make_pair (juce::String ("wave"), true));
    CHECK (log[1] == std::make_pair (juce::String ("wave"), false));
    CHECK (log[2] == std::make_pair (juce::String ("glide"), true));
    CHECK (log[3] == std::make_pair (juce::String ("glide"), false));
    CHECK (log[4] == std::make_pair (juce::String ("wave"), true));
    CHECK (log[5] == std::make_pair (juce::String ("wave"), false));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_host_esc_and_outside_press_close")
{
    PanelHost host;
    host.setBounds (0, 0, frame::w, frame::h);
    TestPanel a ("dirt", 300, 80);
    const juce::Rectangle<int> icon { 400, 38, 80, 88 };
    int closes = 0;
    host.onOpenChange = [&] (Panel&, bool open) { closes += open ? 0 : 1; };

    CHECK_FALSE (host.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));   // nothing open: not handled
    CHECK_FALSE (host.handlePress ({ 5, 5 }));

    host.open (a, icon);
    CHECK_FALSE (host.keyPressed (juce::KeyPress ('a')));
    CHECK (host.isOpen());
    CHECK (host.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (host.isOpen());
    CHECK (closes == 1);

    host.open (a, icon);
    CHECK_FALSE (host.handlePress (a.getBounds().getCentre()));        // inside the panel
    CHECK_FALSE (host.handlePress ({ 5, 5 }, true));                    // started in a child of the panel
    CHECK_FALSE (host.handlePress (icon.getCentre()));                  // on its icon: the icon's tap decides (S:1428)
    CHECK (host.isOpen());
    CHECK (host.handlePress ({ 5, 700 }));                              // outside
    CHECK_FALSE (host.isOpen());
    CHECK (closes == 2);

    {
        // a panel deleted while open is let go quietly
        auto gone = std::make_unique<TestPanel> ("gone", 100, 40);
        host.open (*gone, icon);
        gone.reset();
        CHECK_FALSE (host.isOpen());
        CHECK (closes == 2);
    }
}

// PLAN C9: the slot of the console (454,452 420x432). One panel always, at the slot top, centred in its width (the page
// rounds .5 up: part4.html:168-170), framed off; nothing closes it: a second tap, Esc, a press anywhere.
TEST_CASE_METHOD (PluginTestFixture, "ui_panel_host_slot_place_and_nothing_closes_it")
{
    const auto slot = frame::slot();
    CHECK (PanelHost::slotPlacement (420, slot) == juce::Point<int> (454, 452));
    CHECK (PanelHost::slotPlacement (302, slot) == juce::Point<int> (454 + 59, 452));
    CHECK (PanelHost::slotPlacement (322, slot) == juce::Point<int> (454 + 49, 452));   // GLIDE, centred
    CHECK (PanelHost::slotPlacement (440, slot) == juce::Point<int> (454 - 10, 452));   // help: 10 px over each side
    CHECK (PanelHost::slotPlacement (419, slot) == juce::Point<int> (455, 452));        // 0.5 rounds up

    PanelHost host;
    host.setBounds (frame::bounds());
    host.setSlot (slot);
    CHECK (host.slot() == slot);
    TestPanel a ("wave", 264, 120), b ("dirt", Panel::contentWFor (420), 300);
    std::vector<std::pair<juce::String, bool>> log;
    host.onOpenChange = [&] (Panel& p, bool open) { log.emplace_back (p.getName(), open); };
    const juce::Rectangle<int> iconA { 131, 465, 93, 88 }, iconB { 341, 465, 93, 88 };

    host.open (a, iconA);
    CHECK (host.slotPanel() == &a);
    CHECK (host.current() == &a);
    CHECK (host.popup() == nullptr);
    CHECK (host.isOpen());
    CHECK (a.getPosition() == PanelHost::slotPlacement (a.getWidth(), slot));
    CHECK_FALSE (a.framed());

    // the second tap keeps it, so do Esc and any press
    host.toggle (a, iconA);
    CHECK (host.slotPanel() == &a);
    CHECK_FALSE (host.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (host.handlePress ({ 5, 5 }));
    CHECK_FALSE (host.handlePress ({ 5, 5 }, true));
    CHECK_FALSE (host.handlePress (frame::stage().getCentre()));
    host.close();   // closes a popup only
    CHECK (host.slotPanel() == &a);
    CHECK (a.isVisible());

    // another panel takes the slot: the first one goes out
    host.toggle (b, iconB);
    CHECK (host.slotPanel() == &b);
    CHECK_FALSE (a.isVisible());
    CHECK (a.getParentComponent() == nullptr);
    CHECK (b.getPosition() == juce::Point<int> (454, 452));
    CHECK_FALSE (b.framed());

    REQUIRE (log.size() == 3);
    CHECK (log[0] == std::make_pair (juce::String ("wave"), true));
    CHECK (log[1] == std::make_pair (juce::String ("wave"), false));
    CHECK (log[2] == std::make_pair (juce::String ("dirt"), true));

    // closeAll (the owner's destructor) takes it out too
    host.closeAll();
    CHECK_FALSE (host.isOpen());
    CHECK (log.back() == std::make_pair (juce::String ("dirt"), false));

    {
        // a slot panel deleted while shown is let go quietly
        auto gone = std::make_unique<TestPanel> ("gone", 100, 40);
        host.open (*gone, iconA);
        const auto n = log.size();
        gone.reset();
        CHECK (host.slotPanel() == nullptr);
        CHECK (log.size() == n);
    }
}

// The preset list stays a popup over the slot (step 4 leaves it as it was): Esc, a press outside, its second tap
// close it; the slot panel stays under it; showing another slot panel closes it (a press on an icon outside it).
TEST_CASE_METHOD (PluginTestFixture, "ui_panel_host_popup_over_the_slot")
{
    PanelHost host;
    host.setBounds (frame::bounds());
    host.setSlot (frame::slot());
    TestPanel a ("wave", 264, 120), b ("glide", 284, 120), list ("presets", 310, 200);
    int popupOpens = 0, popupCloses = 0;
    host.onOpenChange = [&] (Panel& p, bool open) {
        if (&p == &list)
            (open ? popupOpens : popupCloses)++;
    };
    const juce::Rectangle<int> anchor { 160, 12, 200, 26 };
    host.open (a, { 131, 465, 93, 88 });

    host.togglePopup (list, anchor);
    CHECK (host.popup() == &list);
    CHECK (host.current() == &list);
    CHECK (host.slotPanel() == &a);
    CHECK (a.isVisible());
    CHECK (list.framed());
    CHECK (list.getPosition() == PanelHost::placement (list.getWidth(), anchor, frame::w));
    host.open (list, anchor);   // not into the slot while it is the popup: placed again
    CHECK (host.popup() == &list);
    CHECK (host.slotPanel() == &a);

    CHECK (host.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (host.popup() == nullptr);
    CHECK (host.slotPanel() == &a);

    host.openPopup (list, anchor);
    CHECK_FALSE (host.handlePress (anchor.getCentre()));   // its anchor decides
    CHECK_FALSE (host.handlePress (list.getBounds().getCentre()));
    CHECK (host.handlePress (frame::slot().getCentre()));   // outside the list (on the slot panel): closes the list
    CHECK (host.popup() == nullptr);
    CHECK (host.slotPanel() == &a);

    host.togglePopup (list, anchor);
    host.togglePopup (list, anchor);   // the second tap
    CHECK (host.popup() == nullptr);

    host.openPopup (list, anchor);
    host.open (b, { 236, 465, 93, 88 });
    CHECK (host.popup() == nullptr);
    CHECK (host.slotPanel() == &b);
    CHECK (popupOpens == 4);
    CHECK (popupCloses == 4);

    // a slot panel does not become a popup
    host.openPopup (b, anchor);
    CHECK (host.popup() == nullptr);
    CHECK (host.slotPanel() == &b);
    CHECK (b.getPosition() == PanelHost::slotPlacement (b.getWidth(), frame::slot()));
}

// In the slot the panel draws no border and no see-through: black (part1.html:133); a popup keeps its box (S:49).
TEST_CASE_METHOD (PluginTestFixture, "ui_panel_framed_and_slot_look")
{
    TestPanel p ("wave", 100, 40);
    CHECK (p.framed());
    juce::Image framedImg (juce::Image::ARGB, p.getWidth(), p.getHeight(), true);
    {
        juce::Graphics g (framedImg);
        p.paintEntireComponent (g, false);
    }
    CHECK (framedImg.getPixelAt (0, p.getHeight() / 2).getBrightness() > 0.1f);   // the #262626 border
    CHECK (framedImg.getPixelAt (5, p.getHeight() - 5).getAlpha() < 255);         // .96 black
    p.setFramed (false);
    juce::Image slotImg (juce::Image::ARGB, p.getWidth(), p.getHeight(), true);
    {
        juce::Graphics g (slotImg);
        p.paintEntireComponent (g, false);
    }
    CHECK (slotImg.getPixelAt (0, p.getHeight() / 2) == juce::Colour (0xff000000));
    CHECK (slotImg.getPixelAt (5, p.getHeight() - 5) == juce::Colour (0xff000000));

    // the outline of the slot is drawn over a panel as wide as the slot (#insp over .drop, part1.html:115)
    PanelHost host;
    host.setBounds (frame::bounds());
    host.setSlot (frame::slot());
    TestPanel wide ("dirt", Panel::contentWFor (420), 200);
    host.open (wide, { 341, 465, 93, 88 });
    REQUIRE (wide.getX() == frame::slot().getX());
    juce::Image img (juce::Image::ARGB, frame::w, frame::h, true);
    {
        juce::Graphics g (img);
        host.paintEntireComponent (g, false);
    }
    CHECK (img.getPixelAt (frame::slot().getX(), frame::slot().getY() + 100) == grey::frame);
    CHECK (img.getPixelAt (frame::slot().getX() + 200, frame::slot().getY()) == grey::frame);
    CHECK (img.getPixelAt (frame::slot().getX() + 200, frame::slot().getY() + 150) == juce::Colour (0xff000000));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_hit_priority_node_line_far_node")
{
    Env env;
    PicCanvas pc (env.ctx, 384, 190);
    PicHandle hidden = node (9, 40, 40);
    hidden.hidden = true;
    pc.handles = [&] {
        return std::vector<PicHandle> { node (1, 100, 100, true), hline (2, 105, 0, 300), node (3, 200, 90), node (4, 330, 40), hidden,
                                        [] { PicHandle v; v.id = 5; v.kind = PicHandle::Kind::vline; v.x = 350; v.a0 = 20; v.a1 = 180; return v; }() };
    };

    CHECK (pc.pickId ({ 100, 103 }) == 1);    // the node wins over the line on top of it (9 px)
    CHECK (pc.pickId ({ 108.5f, 100 }) == 1);
    CHECK (pc.pickId ({ 150, 104 }) == 2);    // the line (6 px) when no node is within 9
    CHECK (pc.pickId ({ 150, 110.5f }) == 2);
    CHECK (pc.pickId ({ 150, 111.5f }) == PicCanvas::kNone);
    CHECK (pc.pickId ({ 302, 105 }) == 2);    // a line reaches 4 px past its ends
    CHECK (pc.pickId ({ 200, 100 }) == 2);    // the line (5 px) wins over the node 10 px away (14 px zone is last)
    CHECK (pc.pickId ({ 200, 80 }) == 3);     // far node: 10 px, no line near
    CHECK (pc.pickId ({ 200, 76.5f }) == 3);  // 13.5 px
    CHECK (pc.pickId ({ 200, 75 }) == PicCanvas::kNone);   // 15 px
    CHECK (pc.pickId ({ 40, 40 }) == PicCanvas::kNone);    // hidden
    CHECK (pc.pickId ({ 352, 60 }) == 5);     // a vertical line
    CHECK (pc.pickId ({ 350, 183 }) == 5);   // 4 px past the end
    CHECK (pc.pickId ({ 350, 186 }) == PicCanvas::kNone);
    CHECK (pc.pickId ({ 10, 10 }) == PicCanvas::kNone);    // empty: the main handle is not a pick

    // two nodes in the 9 px zone: the nearer
    pc.handles = [&] { return std::vector<PicHandle> { node (1, 100, 100), node (2, 106, 100) }; };
    CHECK (pc.pickId ({ 104, 100 }) == 2);
    CHECK (pc.pickId ({ 102, 100 }) == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_drag_relative_absolute_and_shift")
{
    Env env;
    PicCanvas pc (env.ctx, 384, 190);
    std::vector<DragInfo> got1, got2;
    int starts = 0, ends1 = 0, endsCancel = 0;
    auto mk = [&] (int id, float x, float y, bool main, std::vector<DragInfo>& log) {
        auto h = node (id, x, y, main);
        h.start = [&] { ++starts; };
        h.drag = [&log] (const DragInfo& d) { log.push_back (d); };
        h.end = [&] (bool cancel) { ++(cancel ? endsCancel : ends1); };
        return h;
    };
    pc.handles = [&] { return std::vector<PicHandle> { mk (1, 50, 50, true, got1), mk (2, 200, 100, false, got2) }; };

    // press on empty ground: the main handle, relative; nothing happens until the mouse moves
    pc.press ({ 300, 150 });
    CHECK (pc.heldId() == 1);
    CHECK (starts == 1);
    CHECK (env.begins == 0);
    pc.move ({ 310, 140 }, false);
    pc.move ({ 330, 140 }, false);
    pc.release();
    REQUIRE (got1.size() == 2);
    CHECK_FALSE (got1[0].abs);
    CHECK (got1[0].first);
    CHECK (got1[0].dx == 10.0f);
    CHECK (got1[0].dy == -10.0f);   // screen y: up is negative
    CHECK_FALSE (got1[1].first);
    CHECK (got1[1].dx == 20.0f);
    CHECK (got1[1].dy == 0.0f);
    CHECK (got1[1].totalDx == 30.0f);
    CHECK (got1[1].pointer == juce::Point<float> (330, 140));
    CHECK (got2.empty());
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK (ends1 == 1);
    CHECK (pc.heldId() == PicCanvas::kNone);

    // press on a handle: absolute, that handle and not the main one; Shift is x0.2 per move
    got1.clear();
    pc.press ({ 203, 101 });
    CHECK (pc.heldId() == 2);
    pc.move ({ 213, 101 }, true);
    pc.move ({ 223, 111 }, true);
    pc.move ({ 233, 111 }, false);   // Shift let go: full steps again
    pc.release();
    REQUIRE (got2.size() == 3);
    CHECK (got2[0].abs);
    CHECK (got2[0].shift);
    CHECK (got2[0].dx == Approx (2.0f));
    CHECK (got2[1].dx == Approx (2.0f));
    CHECK (got2[1].dy == Approx (2.0f));
    CHECK (got2[1].totalDx == Approx (4.0f));
    CHECK (got2[1].totalDy == Approx (2.0f));
    CHECK_FALSE (got2[2].shift);
    CHECK (got2[2].dx == Approx (10.0f));
    CHECK (got2[2].totalDx == Approx (14.0f));
    CHECK (got1.empty());
    CHECK (env.begins == 2);
    CHECK (env.ends == 2);

    // a click without a move opens no gesture
    pc.press ({ 203, 101 });
    pc.move ({ 203, 101 }, false);
    pc.release();
    CHECK (env.begins == 2);
    CHECK (env.ends == 2);
    CHECK (ends1 == 2);   // the second drag's end (the click did not call it)
    CHECK (endsCancel == 0);
    CHECK_FALSE (pc.live());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_esc_restores_the_start_values")
{
    Env env;
    PicCanvas pc (env.ctx, 384, 190);
    float value = 40.0f, saved = 0.0f;
    bool endCancel = false;
    int ended = 0;
    pc.handles = [&] {
        auto h = node (1, 100, 100, true);
        h.start = [&] { saved = value; };
        h.drag = [&] (const DragInfo& d) { value += d.dx; };
        h.end = [&] (bool cancel) {
            endCancel = cancel;
            ++ended;
            if (cancel)
                value = saved;
        };
        return std::vector<PicHandle> { h };
    };

    // Esc when idle is not taken (the host closes the panel then)
    CHECK_FALSE (pc.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));

    pc.press ({ 100, 100 });
    pc.move ({ 130, 100 }, false);
    CHECK (pc.live());
    CHECK (value == 70.0f);
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (value == 40.0f);
    CHECK (endCancel);
    CHECK (ended == 1);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    CHECK (pc.heldId() == PicCanvas::kNone);

    // the rest of that mouse press does nothing
    pc.move ({ 160, 100 }, false);
    pc.release();
    CHECK (value == 40.0f);
    CHECK (ended == 1);
    CHECK (env.ends == 1);

    // Esc before the first move: taken, nothing to restore, no edit
    pc.press ({ 100, 100 });
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (ended == 1);
    CHECK (env.begins == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_double_click_runs_the_default_of_the_handle")
{
    Env env;
    PicCanvas pc (env.ctx, 384, 190);
    int mainDef = 0, lineDef = 0;
    pc.handles = [&] {
        auto m = node (1, 50, 50, true);
        m.dbl = [&] { ++mainDef; };
        auto l = hline (2, 150, 0, 300);
        l.dbl = [&] { ++lineDef; };
        auto n = node (3, 200, 50);   // no default
        return std::vector<PicHandle> { m, l, n };
    };
    pc.doubleClick ({ 150, 152 });   // on the line
    CHECK (lineDef == 1);
    CHECK (mainDef == 0);
    pc.doubleClick ({ 350, 100 });   // empty: the main handle's
    CHECK (mainDef == 1);
    pc.doubleClick ({ 50, 52 });     // on the main node
    CHECK (mainDef == 2);
    pc.doubleClick ({ 200, 50 });    // a handle without a default: nothing
    CHECK (mainDef == 2);
    CHECK (lineDef == 1);
    CHECK (env.begins == 3);
    CHECK (env.ends == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_arrows_go_to_the_handle_in_focus")
{
    Env env;
    PicCanvas pc (env.ctx, 384, 190);
    struct Key { int id, lr, ud; bool shift; };
    std::vector<Key> keys;
    pc.handles = [&] {
        auto m = node (1, 50, 50, true);
        m.key = [&] (int lr, int ud, bool s) { keys.push_back ({ 1, lr, ud, s }); };
        auto n = node (2, 200, 100);
        n.key = [&] (int lr, int ud, bool s) { keys.push_back ({ 2, lr, ud, s }); };
        auto quiet = node (3, 300, 100);   // no key callback
        return std::vector<PicHandle> { m, n, quiet };
    };

    // nobody hovered or pressed: the main handle
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (keys.size() == 1);
    CHECK (keys[0].id == 1);
    CHECK (keys[0].lr == 1);
    CHECK (keys[0].ud == 0);

    pc.setHover ({ 202, 101 });
    CHECK (pc.hoverId() == 2);
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    REQUIRE (keys.size() == 4);
    CHECK (keys[1].id == 2);
    CHECK (keys[1].ud == 1);
    CHECK (keys[1].lr == 0);
    CHECK (keys[1].shift);
    CHECK (keys[2].lr == -1);
    CHECK_FALSE (keys[2].shift);
    CHECK (keys[3].ud == -1);

    // the mouse moved on to a handle without keys: the arrows fall back to the main one
    pc.clearHover();
    pc.setHover ({ 301, 100 });
    CHECK (pc.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (keys.back().id == 1);

    CHECK_FALSE (pc.keyPressed (juce::KeyPress ('x')));
    CHECK (env.begins == 5);   // one complete edit per press
    CHECK (env.ends == 5);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_pic_hint_plate_stays_inside")
{
    // S:1684-1685: right of and above the handle, flipped to the left at the right edge, below near the top
    const auto a = PicCanvas::hintPlate ({ 100, 100 }, 40.0f, 384);
    CHECK (a.getX() == Approx (110.0f));
    CHECK (a.getY() == Approx (76.0f));
    CHECK (a.getWidth() == Approx (48.0f));
    CHECK (a.getHeight() == Approx (16.0f));
    const auto b = PicCanvas::hintPlate ({ 370, 100 }, 40.0f, 384);
    CHECK (b.getRight() <= 384.0f);
    CHECK (b.getX() == Approx (370 - 14 - 40 - 4.0f));
    const auto c = PicCanvas::hintPlate ({ 100, 10 }, 40.0f, 384);
    CHECK (c.getY() == Approx (28 - 8.0f));   // below the handle
    const auto d = PicCanvas::hintPlate ({ 2, 100 }, 400.0f, 384);
    CHECK (d.getX() >= 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_modrow_selection_layout_and_blurbs")
{
    juce::Path g;
    g.addLineSegment ({ 1, 7.5f, 27, 7.5f }, 0.0f);
    ModeRow row (colourOf (Setting::filter));
    row.setSize (382, ModeRow::kHeight);
    ModeRow::Option low { "low", g, "lowpass: cuts above", false, false }, high { "high", g, "highpass: cuts below", false, false };
    ModeRow::Option twelve { "12", g, "12 dB per octave", false, true };
    row.setOptions ({ low, high, twelve }, "grab the node");
    CHECK (row.count() == 3);
    CHECK (ModeRow::kHeight == 52);

    const auto b0 = row.buttonBounds (0), b1 = row.buttonBounds (1), b2 = row.buttonBounds (2);
    CHECK (b0.getHeight() == 30);
    CHECK (b0.getX() == 0);
    CHECK (b1.getX() == b0.getRight() + 16);   // same group: gap 16
    CHECK (b2.getRight() == 382);              // space-between: the last group sits at the right edge
    CHECK (b2.getX() > b1.getRight() + 2 * 16);   // the separator sits between the groups
    CHECK (row.indexAt (b1.getCentre()) == 1);
    CHECK (row.indexAt ({ b1.getRight() + 3, 5 }) == -1);

    std::vector<int> chosen;
    row.onSelect = [&] (int i) { chosen.push_back (i); };
    row.click (1);
    row.click (7);
    CHECK (chosen == std::vector<int> { 1 });
    CHECK (row.selected() == -1);   // the row does not decide: the panel sets it from the parameter
    row.setSelected (1);
    CHECK (row.isOn (1));
    CHECK_FALSE (row.isOn (0));
    CHECK (row.selected() == 1);
    row.setSelected (0);
    CHECK (row.selected() == 0);
    CHECK_FALSE (row.isOn (1));
    row.setOn (2, true);   // a switch next to the radio group
    CHECK (row.isOn (0));
    CHECK (row.isOn (2));
    row.setSelected (-1);
    CHECK (row.selected() == -1);

    CHECK (row.blurbShown() == "grab the node");
    row.setHover (1);
    CHECK (row.blurbShown() == "highpass: cuts below");
    row.setHover (-1);
    CHECK (row.blurbShown() == "grab the node");

    // real mouse presses: down and up on the same button click, a drag away does not
    const auto me = [&] (juce::Point<int> p) {
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p.toFloat(),
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &row, &row,
                                 juce::Time::getCurrentTime(), p.toFloat(), juce::Time::getCurrentTime(), 1, false);
    };
    chosen.clear();
    row.mouseDown (me (b0.getCentre()));
    row.mouseUp (me (b0.getCentre()));
    row.mouseDown (me (b0.getCentre()));
    row.mouseUp (me (b1.getCentre()));
    CHECK (chosen == std::vector<int> { 0 });

    // a long row with a lot of names still fits (no overlap)
    row.setOptions ({ low, high, twelve, low, high }, "");
    for (int i = 1; i < row.count(); ++i)
        CHECK (row.buttonBounds (i).getX() >= row.buttonBounds (i - 1).getRight());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_valuestrip_drag_mapping_shift_default_arrows_esc")
{
    Env env;
    double u = 20.0, shownReset = 0.0;
    int begun = 0, endedOk = 0, endedCancel = 0;
    ValueStrip::Model m;
    m.getU = [&] { return u; };
    m.setU = [&] (double v) { u = v; };
    m.uLo = 0.0;
    m.uHi = 100.0;
    m.px = 200.0f;   // 0.5 per pixel
    m.reset = [&] { u = 50.0; shownReset += 1.0; };
    m.readout = [&] { return emph (juce::String (u, 1)) + " dB"; };
    m.begin = [&] { ++begun; };
    m.end = [&] (bool c) { ++(c ? endedCancel : endedOk); };
    ValueStrip vs (env.ctx, "level", m);
    CHECK (vs.getHeight() == ValueStrip::kHeight);
    CHECK (stripEmph (vs.valueText()) == "20.0 dB");

    // right = more, up = more, both add; the whole range is px pixels
    vs.press ({ 100, 10 });
    CHECK (env.begins == 0);
    vs.move ({ 140, 10 }, false);        // +40 px right
    CHECK (u == Approx (40.0));
    vs.move ({ 140, -10 }, false);       // 20 px up
    CHECK (u == Approx (50.0));
    vs.move ({ 120, -10 }, false);       // 20 px left
    CHECK (u == Approx (40.0));
    vs.move ({ 120, 10 }, false);        // 20 px down
    CHECK (u == Approx (30.0));
    vs.move ({ 120, 10 }, true);         // no movement: nothing
    CHECK (u == Approx (30.0));
    vs.move ({ 220, 10 }, true);         // Shift: +100 px x 0.2
    CHECK (u == Approx (40.0));
    vs.release();
    CHECK (begun == 1);
    CHECK (endedOk == 1);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);

    // the range holds, and reversing from the end answers at once (the value is clamped, not the travel)
    vs.press ({ 0, 0 });
    vs.move ({ 400, 0 }, false);
    CHECK (u == Approx (100.0));
    vs.move ({ 390, 0 }, false);
    CHECK (u == Approx (95.0));
    vs.release();

    // Esc puts the start value back
    u = 30.0;
    vs.press ({ 0, 0 });
    vs.move ({ 60, 0 }, false);
    CHECK (u == Approx (60.0));
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (u == Approx (30.0));
    CHECK (endedCancel == 1);
    CHECK_FALSE (vs.dragging());
    CHECK_FALSE (vs.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));   // idle: the host closes the panel

    // double-click = the default, as one edit
    const int b0 = env.begins;
    vs.doubleClick();
    CHECK (u == Approx (50.0));
    CHECK (env.begins == b0 + 1);
    CHECK (env.ends == b0 + 1);

    // arrows: 8 px of drag = 4, Shift x0.2 = 0.8
    u = 50.0;
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (u == Approx (54.0));
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (u == Approx (50.0));
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (u == Approx (50.8));
    CHECK_FALSE (vs.keyPressed (juce::KeyPress ('q')));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_valuestrip_grid_snaps_and_clamps")
{
    CHECK (ValueStrip::snapped (12.4, 0.0, 100.0, 5.0) == Approx (10.0));
    CHECK (ValueStrip::snapped (12.6, 0.0, 100.0, 5.0) == Approx (15.0));
    CHECK (ValueStrip::snapped (-4.0, 0.0, 100.0, 5.0) == Approx (0.0));
    CHECK (ValueStrip::snapped (999.0, 0.0, 100.0, 5.0) == Approx (100.0));
    CHECK (ValueStrip::snapped (13.0, 10.0, 20.0, 4.0) == Approx (14.0));   // the grid starts at uLo
    CHECK (ValueStrip::snapped (13.37, 0.0, 100.0, 0.0) == Approx (13.37)); // continuous

    Env env;
    double u = 10.0;
    ValueStrip::Model m;
    m.getU = [&] { return u; };
    m.setU = [&] (double v) { u = v; };
    m.uLo = 0.0;
    m.uHi = 100.0;
    m.px = 100.0f;   // 1 per pixel
    m.step = 5.0;
    ValueStrip vs (env.ctx, "steps", m);
    vs.press ({ 0, 0 });
    vs.move ({ 3, 0 }, false);   // raw 13 -> 15
    CHECK (u == Approx (15.0));
    vs.move ({ 5, 0 }, false);   // raw 15 -> 15
    CHECK (u == Approx (15.0));
    vs.move ({ 7, 0 }, true);    // Shift: raw 15.4 -> 15: small steps still add up
    CHECK (u == Approx (15.0));
    vs.move ({ 14, 0 }, true);   // raw 16.8 -> 15
    CHECK (u == Approx (15.0));
    vs.move ({ 20, 0 }, true);   // raw 18.0 -> 20
    CHECK (u == Approx (20.0));
    vs.release();
    // arrows on a grid move one grid step, Shift or not
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (u == Approx (25.0));
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (u == Approx (20.0));
    u = 0.0;
    CHECK (vs.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (u == Approx (0.0));   // at the end
    // no model: nothing happens and nothing crashes
    ValueStrip empty (env.ctx, "none", {});
    empty.press ({ 0, 0 });
    empty.move ({ 5, 5 }, false);
    CHECK_FALSE (empty.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
}

namespace
{
    // A demo panel with every kind of handle: filter-like node, a horizontal and a vertical line, a stick.
    struct DemoPanel : Panel
    {
        static constexpr int cw = 382, ch = 190;

        PicCanvas pic;
        ModeRow modes;
        ValueStrip strip1, strip2;
        float nodeX = 150.0f, nodeY = 80.0f, ceilY = 140.0f, relX = 300.0f, kneeX = 80.0f, kneeY = 50.0f;
        double lvl = 35.0, wid = 70.0;

        static ValueStrip::Model strip (double& v)
        {
            ValueStrip::Model m;
            m.getU = [&v] { return v; };
            m.setU = [&v] (double x) { v = x; };
            m.uHi = 100.0;
            m.readout = [&v] { return emph (juce::String (v, 0)) + " %"; };
            return m;
        }

        DemoPanel (UiContext& ctx)
            : Panel ("demo", cw, ch + 8 + ModeRow::kHeight + 2 * ValueStrip::kHeight + 8),
              pic (ctx, cw, ch),
              modes (colourOf (Setting::filter)),
              strip1 (ctx, "level", strip (lvl)),
              strip2 (ctx, "width", strip (wid))
        {
            addAndMakeVisible (pic);
            addAndMakeVisible (modes);
            addAndMakeVisible (strip1);
            addAndMakeVisible (strip2);
            const auto c = colourOf (Setting::filter);
            pic.paintPicture = [this, c] (juce::Graphics& g, PicCanvas&) {
                g.setColour (grey::line2);
                for (int x = 38; x < cw; x += 76)
                    g.fillRect (x, 0, 1, ch);
                juce::Path curve;
                curve.startNewSubPath (0, 150);
                curve.cubicTo (60, 150, 120, 70, nodeX, nodeY);
                curve.cubicTo (nodeX + 60, nodeY + 60, 260, 150, static_cast<float> (cw), 150);
                g.setColour (c.withAlpha (0.6f));
                g.strokePath (curve, juce::PathStrokeType (1.3f));
            };
            pic.handles = [this, c] {
                PicHandle n;
                n.id = 1; n.main = true; n.colour = c; n.x = nodeX; n.y = nodeY;
                n.hint = [this] { return juce::String (nodeX, 0) + " Hz  res " + juce::String (nodeY, 0); };
                PicHandle h;
                h.id = 2; h.kind = PicHandle::Kind::hline; h.y = ceilY; h.a0 = 0; h.a1 = 340; h.colour = colourOf (Setting::clip);
                PicHandle v;
                v.id = 3; v.kind = PicHandle::Kind::vline; v.x = relX; v.a0 = 20; v.a1 = 120; v.colour = colourOf (Setting::dirt);
                PicHandle s;
                s.id = 4; s.kind = PicHandle::Kind::stick; s.ax = 40; s.ay = 100; s.x = kneeX; s.y = kneeY; s.colour = colourOf (Setting::wide);
                return std::vector<PicHandle> { n, h, v, s };
            };
            juce::Path g1;
            g1.startNewSubPath (1, 11);
            g1.cubicTo (10, 11, 12, 3, 27, 3);
            modes.setOptions ({ { "low", g1, "lowpass", false, false }, { "high", g1, "highpass", false, false },
                                { "12", g1, "12 dB", false, true }, { "24", g1, "24 dB", true, false } },
                             "grab the node");
            modes.setSelected (0);
            modes.setOn (2, true);
            relayout();
        }

        juce::String readout() const override { return "LP " + emph ("1.3 kHz") + " res " + emph ("40"); }

        void layoutContent (juce::Rectangle<int> a) override
        {
            pic.setBounds (a.removeFromTop (ch));
            a.removeFromTop (8);
            modes.setBounds (a.removeFromTop (ModeRow::kHeight));
            strip1.setBounds (a.removeFromTop (ValueStrip::kHeight));
            strip2.setBounds (a.removeFromTop (ValueStrip::kHeight));
        }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_panel_demo_png_1x_2x_and_cache")
{
    Env env;
    const auto before = cacheBytes();
    {
        DemoPanel demo (env.ctx);
        REQUIRE (demo.pic.getBounds().getWidth() == 382);
        CHECK (demo.pic.getY() == demo.contentBounds().getY());

        for (float scale : { 1.0f, 2.0f })
        {
            const auto name = std::string ("ui_panel_demo_") + (scale == 1.0f ? "1x" : "2x");
            const auto f = renderToPng (demo, demo.getWidth(), demo.getHeight(), scale, name);
            INFO (f.getFullPathName().toStdString());
            CHECK (f.existsAsFile());
            CHECK (f.getSize() > 1000);
        }

        // a node held: ring, glow, hint plate; a hover on the line
        demo.pic.press ({ 152, 82 });
        demo.pic.move ({ 170, 70 }, false);
        demo.nodeX = 168.0f;
        demo.nodeY = 70.0f;
        const auto f = renderToPng (demo, demo.getWidth(), demo.getHeight(), 2.0f, "ui_panel_demo_held_2x");
        CHECK (f.existsAsFile());
        CHECK (cacheBytes() > before);                      // the glow sprite of the held node
        CHECK (demo.pic.cacheBytesHeld() > 0);
        demo.pic.release();

        // a hover on the horizontal line: full alpha and a soft glow
        demo.pic.setHover ({ 200, 141 });
        CHECK (demo.pic.hoverId() == 2);
        CHECK (renderToPng (demo, demo.getWidth(), demo.getHeight(), 2.0f, "ui_panel_demo_hover_2x").existsAsFile());
        demo.pic.clearHover();

        // rendering again at the same scale does not make a new sprite
        const auto held = cacheBytes();
        demo.pic.press ({ 170, 72 });
        demo.pic.move ({ 171, 72 }, false);
        renderToPng (demo, demo.getWidth(), demo.getHeight(), 2.0f, "ui_panel_demo_held_2x");
        CHECK (cacheBytes() == held);
        demo.pic.release();
    }
    CHECK (cacheBytes() == before);   // freed with the components
}
