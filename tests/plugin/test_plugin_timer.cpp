// W3-C: the adaptive Processor timer. 30 ms while something happens, 100 ms after 1 s of nothing; a parameter change, a
// curve change or a preview note on the message thread speeds it up at once, a change from another thread (host automation
// on the audio thread) at the next tick. The runner has no message loop: the tests call timerTickForTest() by hand and read
// the period through timerIntervalForTest(); the idle clock is a fake one, nothing waits for a second.
#include <chrono>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;
using bd::plugin::Processor;

namespace
{
// A rig: the fake clock (ms), a processor on it, settled (the root view of the current generation is there and seen).
struct Rig
{
    double now = 0.0;
    std::unique_ptr<Processor> p = makeProcessor();

    Rig()
    {
        p->setClockForTest ([this] { return now; });
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        for (;;)
        {
            const auto v = p->waveView();
            if (v != nullptr && v->generation == p->takeStore().generation() && p->takeStore().hasCurrent (1))
                break;
            REQUIRE (std::chrono::steady_clock::now() < until);
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        p->timerTickForTest();   // sees the view, the first curves version
        p->timerTickForTest();   // nothing now
    }

    // Idle ticks every 100 ms of the fake time until it is at least t.
    void idleUntil (double t)
    {
        while (now < t)
        {
            now += 100.0;
            p->timerTickForTest();
        }
    }
};
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_timer_idle_goes_to_100_ms_after_1_s")
{
    Rig r;
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
    r.idleUntil (r.now + 900.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);   // not yet: under 1 s
    r.idleUntil (r.now + 600.0);                                // 1.5 s in all
    CHECK (r.p->timerIntervalForTest() == Processor::kIdlePollMs);
    r.idleUntil (r.now + 5000.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kIdlePollMs);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_timer_a_plain_param_wakes_at_once_and_does_not_render")
{
    Rig r;
    r.idleUntil (r.now + 1500.0);
    REQUIRE (r.p->timerIntervalForTest() == Processor::kIdlePollMs);
    const auto gen = r.p->takeStore().generation();

    setPlain (*r.p, "outDb", -3.0);   // the editor's path: a non-rerender parameter, on this (the message) thread
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);   // before any tick
    r.now += 30.0;
    r.p->timerTickForTest();
    CHECK (r.p->takeStore().generation() == gen);   // dirty_ stayed false: no new render
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);

    // It stays fast for the next second, then slows down again.
    r.idleUntil (r.now + 800.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
    r.idleUntil (r.now + 1300.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kIdlePollMs);

    // A render parameter still renders (the listener of the render parameters is untouched).
    setPlain (*r.p, "dirtAmount", 40.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
    r.p->timerTickForTest();
    CHECK (r.p->takeStore().generation() > gen);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_timer_a_change_from_another_thread_wakes_at_the_next_tick")
{
    Rig r;
    r.idleUntil (r.now + 1500.0);
    REQUIRE (r.p->timerIntervalForTest() == Processor::kIdlePollMs);

    std::thread other ([&r] {   // the host automation on the audio thread: no timer is touched there
        auto* param = r.p->apvts.getParameter ("outDb");
        param->setValueNotifyingHost (param->convertTo0to1 (-6.0f));
    });
    other.join();
    CHECK (r.p->timerIntervalForTest() == Processor::kIdlePollMs);   // only the flag so far
    r.now += 100.0;
    r.p->timerTickForTest();
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_timer_curves_and_preview_note_wake")
{
    Rig r;
    r.idleUntil (r.now + 1500.0);
    REQUIRE (r.p->timerIntervalForTest() == Processor::kIdlePollMs);

    auto c = r.p->curves();
    REQUIRE (! c.pitch.empty());
    c.pitch.back().v += 1.0;
    r.p->setCurves (c.pitch, c.amp, c.ampHold, c.release.c, c.release.pts);
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);

    r.idleUntil (r.now + 1500.0);
    REQUIRE (r.p->timerIntervalForTest() == Processor::kIdlePollMs);
    r.p->previewNote (true);
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
    r.now += 30.0;
    r.p->timerTickForTest();
    r.idleUntil (r.now + 3000.0);   // a held preview note is work: the timer stays fast
    CHECK (r.p->timerIntervalForTest() == Processor::kPollMs);
    r.p->previewNote (false);
    r.p->timerTickForTest();
    r.idleUntil (r.now + 1500.0);
    CHECK (r.p->timerIntervalForTest() == Processor::kIdlePollMs);
}
