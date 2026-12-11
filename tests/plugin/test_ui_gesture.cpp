// W1-G: ParamTouch, putValue and DragHold (ui/Gesture.h) against copies of the old panel code (Touch of PanelClip.cpp:44,
// ParamGesture of PanelDirt.cpp:58, put of PanelWide.cpp:298, Hold/grab/drive/finishDrag of PanelLayer.cpp:297). The host
// sees the same events in the same order: begin, value, end per parameter.
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Gesture.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using bd::plugin::ui::DragHold;
using bd::plugin::ui::ParamBinding;
using bd::plugin::ui::ParamTouch;

namespace
{
    constexpr const char* kIds[3] = { "glideMs", "envSustainMs", "envReleaseMs" };

    // What the host sees, in order: "b<i>" gesture begin, "e<i>" end, "v<i>=<value>" a value change.
    struct EventLog final : juce::AudioProcessorParameter::Listener
    {
        std::vector<std::string> events;
        void parameterValueChanged (int i, float v) override { events.push_back ("v" + std::to_string (i) + "=" + std::to_string (v)); }
        void parameterGestureChanged (int i, bool starting) override { events.push_back ((starting ? "b" : "e") + std::to_string (i)); }
    };

    // One processor with three bindings and a log on each parameter.
    struct Rig
    {
        std::unique_ptr<bd::plugin::Processor> p = makeProcessor();
        EventLog log;
        std::unique_ptr<ParamBinding> b[3];
        std::string begin[3];   // the begin event of each parameter: its index in the processor

        Rig()
        {
            for (int i = 0; i < 3; ++i)
            {
                b[i] = std::make_unique<ParamBinding> (*p, kIds[i], std::function<void()> {});
                REQUIRE (b[i]->valid());
                auto* param = p->apvts.getParameter (kIds[i]);
                begin[i] = "b" + std::to_string (param->getParameterIndex());
                param->addListener (&log);
            }
        }
        ~Rig()
        {
            for (auto* id : kIds)
                p->apvts.getParameter (id)->removeListener (&log);
        }
    };

    // ---- copies of the old code ---------------------------------------------------------------------------------

    struct OldTouch   // PanelClip.cpp:44 (open[5]); PanelWave.cpp:76 is the same with 4
    {
        ParamBinding* open[5] {};
        int n = 0;

        void set (ParamBinding& b, double value)
        {
            if (std::abs (b.plain() - value) < 1.0e-6)
                return;
            bool known = false;
            for (int i = 0; i < n; ++i)
                known = known || open[i] == &b;
            if (! known && n < 5)
            {
                b.begin();
                open[n++] = &b;
            }
            b.set (value);
        }

        void end()
        {
            for (int i = 0; i < n; ++i)
                open[i]->end();
            n = 0;
        }
    };

    class OldParamGesture   // PanelDirt.cpp:58-76
    {
    public:
        void touch (ParamBinding& b)
        {
            for (const auto& it : items_)
                if (it.b == &b)
                    return;
            b.begin();
            items_.push_back ({ &b, b.plain() });
        }
        void finish (bool cancel)
        {
            for (auto& it : items_)
            {
                if (cancel)
                    it.b->set (it.start);
                it.b->end();
            }
            items_.clear();
        }

    private:
        struct Item
        {
            ParamBinding* b;
            double start;
        };
        std::vector<Item> items_;
    };

    void oldPut (ParamBinding& b, double v)   // PanelWide.cpp:298, PanelLayer.cpp:290, LayerNoise.cpp:422
    {
        b.begin();
        b.set (v);
        b.end();
    }

    struct OldHold   // PanelLayer.h:116, grab/drive/finishDrag PanelLayer.cpp:297-325
    {
        ParamBinding* b = nullptr;
        double start = 0.0;
        bool open = false;
    };

    void oldGrab (OldHold (&held)[3], int which)
    {
        held[which].start = held[which].b->plain();
        held[which].open = false;
    }

    void oldDrive (OldHold (&held)[3], int which, double v)
    {
        auto& h = held[which];
        if (! h.open)
        {
            h.b->begin();
            h.open = true;
        }
        h.b->set (v);
    }

    void oldFinishDrag (OldHold (&held)[3], bool cancel)
    {
        for (auto& h : held)
            if (h.open)
            {
                if (cancel)
                    h.b->set (h.start);
                h.b->end();
                h.open = false;
            }
    }

    // The same drag script for both sides: sets of three parameters (one of them to the value it has), then end or cancel.
    template <typename Touch>
    void touchScript (Rig& r, Touch& t)
    {
        const double v0 = r.b[0]->plain();
        t.set (*r.b[0], v0);          // already there: nothing is sent
        t.set (*r.b[1], 500.0);
        t.set (*r.b[0], 120.0);
        t.set (*r.b[1], 520.0);       // second set of an open parameter: no new begin
        t.set (*r.b[2], 90.0);
        t.set (*r.b[0], 130.0);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_gesture_touch_end_equals_old_touch")
{
    Rig a, b;
    OldTouch oldT;
    ParamTouch newT;
    touchScript (a, oldT);
    oldT.end();
    touchScript (b, newT);
    CHECK (newT.active());
    newT.end();
    CHECK_FALSE (newT.active());

    REQUIRE (a.log.events.size() > 6);
    CHECK (a.log.events == b.log.events);
    for (int i = 0; i < 3; ++i)
        CHECK (a.b[i]->plain() == b.b[i]->plain());

    // The second drag after end() begins again.
    a.log.events.clear();
    b.log.events.clear();
    oldT.set (*a.b[1], 300.0);
    oldT.end();
    newT.set (*b.b[1], 300.0);
    newT.end();
    CHECK (a.log.events == b.log.events);
    CHECK (b.log.events.front() == b.begin[1]);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_gesture_touch_cancel_equals_old_param_gesture")
{
    Rig a, b;
    OldParamGesture oldG;
    ParamTouch newT;

    // ParamGesture: touch first, then the caller sets; nothing is skipped.
    auto drive = [] (Rig& r, auto& g)
    {
        g.touch (*r.b[0]);
        r.b[0]->set (150.0);
        g.touch (*r.b[1]);
        r.b[1]->set (700.0);
        g.touch (*r.b[0]);   // known: no second begin
        r.b[0]->set (160.0);
    };
    const double start0 = a.b[0]->plain(), start1 = a.b[1]->plain();
    drive (a, oldG);
    oldG.finish (true);
    drive (b, newT);
    CHECK (newT.active());
    newT.cancel();
    CHECK_FALSE (newT.active());

    CHECK (a.log.events == b.log.events);
    CHECK (b.b[0]->plain() == start0);
    CHECK (b.b[1]->plain() == start1);

    // Without cancel: the values stay, the gestures close.
    a.log.events.clear();
    b.log.events.clear();
    drive (a, oldG);
    oldG.finish (false);
    drive (b, newT);
    newT.finish (false);
    CHECK (a.log.events == b.log.events);
    CHECK (b.b[0]->plain() == 160.0);

    // The same through set() of ParamTouch: the start value comes back on cancel.
    Rig c;
    ParamTouch t2;
    t2.set (*c.b[2], 40.0);
    t2.cancel();
    CHECK (c.b[2]->plain() == a.b[2]->plain());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_gesture_putvalue_equals_old_put")
{
    Rig a, b;
    oldPut (*a.b[0], 200.0);
    oldPut (*a.b[1], 640.0);
    oldPut (*a.b[0], 200.0);   // the same value again: still a complete gesture
    bd::plugin::ui::putValue (*b.b[0], 200.0);
    bd::plugin::ui::putValue (*b.b[1], 640.0);
    bd::plugin::ui::putValue (*b.b[0], 200.0);
    REQUIRE (a.log.events.size() >= 6);
    CHECK (a.log.events == b.log.events);
    CHECK (a.log.events.front() == a.begin[0]);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_gesture_drag_hold_equals_old_hold")
{
    for (const bool cancel : { false, true })
    {
        Rig a, b;
        OldHold oldH[3];
        DragHold newH[3];
        for (int i = 0; i < 3; ++i)
        {
            oldH[i].b = a.b[i].get();
            newH[i].b = b.b[i].get();
        }

        // finish before any drive: nothing is open, nothing is sent
        oldFinishDrag (oldH, cancel);
        bd::plugin::ui::finishDrag (newH, cancel);
        CHECK (a.log.events.empty());
        CHECK (b.log.events.empty());

        oldGrab (oldH, 0);
        oldGrab (oldH, 2);
        oldDrive (oldH, 0, 110.0);
        oldDrive (oldH, 0, 130.0);
        oldDrive (oldH, 2, 80.0);
        oldFinishDrag (oldH, cancel);

        newH[0].grab();
        newH[2].grab();
        newH[0].drive (110.0);
        newH[0].drive (130.0);
        newH[2].drive (80.0);
        bd::plugin::ui::finishDrag (newH, cancel);

        REQUIRE (a.log.events.size() >= 6);
        CHECK (a.log.events == b.log.events);
        for (int i = 0; i < 3; ++i)
        {
            CHECK (a.b[i]->plain() == b.b[i]->plain());
            CHECK (oldH[i].open == newH[i].open);
            CHECK (oldH[i].start == newH[i].start);
        }
        CHECK_FALSE (newH[0].open);

        // a grab again: a new drag begins again
        a.log.events.clear();
        b.log.events.clear();
        oldGrab (oldH, 1);
        oldDrive (oldH, 1, 600.0);
        oldFinishDrag (oldH, cancel);
        newH[1].grab();
        newH[1].drive (600.0);
        newH[1].finish (cancel);
        CHECK (a.log.events == b.log.events);
        CHECK (b.log.events.front() == b.begin[1]);
    }
}
