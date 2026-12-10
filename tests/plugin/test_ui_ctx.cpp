// B1b-B: ParamBinding (host parameter with gestures), Animator (the one clock, runs only while something moves) and
// MotionPrefs (reduce motion). No pixels, no window: the clock is driven by hand.
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
using bd::plugin::ui::Animator;
using bd::plugin::ui::ParamBinding;

namespace
{
    // Counts the gestures the host (the parameter listener) sees.
    struct GestureLog final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0, values = 0;
        void parameterValueChanged (int, float) override { ++values; }
        void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    };

    struct CountSub final : Animator::Subscriber
    {
        std::vector<double> times;
        void onFrame (double nowMs) override { times.push_back (nowMs); }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_binding_gesture_reaches_host")
{
    auto p = makeProcessor();
    ParamBinding b (*p, "glideMs", {});
    auto* param = p->apvts.getParameter ("glideMs");
    REQUIRE (param != nullptr);
    GestureLog log;
    param->addListener (&log);

    CHECK (b.valid());
    CHECK (b.plain() == 90.0);
    CHECK (b.def() == 90.0);

    b.begin();
    b.set (400.0);
    b.set (500.0);
    b.end();
    param->removeListener (&log);

    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (param->convertFrom0to1 (param->getValue()) == 500.0f);
    CHECK (b.plain() == 500.0);
    CHECK (getPlain (*p, "glideMs") == 500.0);
    CHECK_THAT (static_cast<double> (b.norm()), Catch::Matchers::WithinAbs (0.5, 1e-6));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_binding_reset_is_default_in_one_gesture")
{
    auto p = makeProcessor();
    ParamBinding b (*p, "glideMs", {});
    setPlain (*p, "glideMs", 700.0);
    CHECK (b.plain() == 700.0);

    auto* param = p->apvts.getParameter ("glideMs");
    GestureLog log;
    param->addListener (&log);
    b.reset();
    param->removeListener (&log);

    CHECK (b.plain() == 90.0);
    CHECK (getPlain (*p, "glideMs") == 90.0);
    CHECK (log.begins == 1);
    CHECK (log.ends == 1);
    CHECK (log.values == 1);

    // Already at the default: nothing to send.
    GestureLog again;
    param->addListener (&again);
    b.reset();
    param->removeListener (&again);
    CHECK (again.begins == 0);
    CHECK (again.values == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_binding_text_equals_param_text")
{
    auto p = makeProcessor();
    for (const char* id : { "glideMs", "dirtAmount", "dirtChar", "dirtFine", "dirtTone" })
    {
        INFO (id);
        ParamBinding b (*p, id, {});
        auto* param = p->apvts.getParameter (id);
        REQUIRE (param != nullptr);
        CHECK (b.text() == param->getText (param->getValue(), 0));
        CHECK (b.text().isNotEmpty());

        const auto def = bd::plugin::findParam (id);
        REQUIRE (def != nullptr);
        setPlain (*p, id, def->max);
        CHECK (b.text() == param->getText (param->getValue(), 0));
        CHECK (b.plain() == def->max);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_binding_changed_fires_once_on_host_change")
{
    auto p = makeProcessor();
    int n = 0;
    ParamBinding b (*p, "glideMs", [&n] { ++n; });
    CHECK (n == 0);   // no call at once

    setPlain (*p, "glideMs", 250.0);   // the host sets it
    CHECK (n == 1);
    CHECK (b.plain() == 250.0);

    // After the binding is gone, nothing calls the dead callback.
    {
        int m = 0;
        ParamBinding tmp (*p, "glideMs", [&m] { ++m; });
        setPlain (*p, "glideMs", 300.0);
        CHECK (m == 1);
    }
    CHECK (n == 2);
    setPlain (*p, "glideMs", 310.0);
    CHECK (n == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_binding_set_clamps_and_snaps")
{
    auto p = makeProcessor();
    ParamBinding b (*p, "glideMs", {});
    b.begin();
    b.set (5000.0);
    b.end();
    CHECK (b.plain() == 1000.0);
    b.begin();
    b.set (-20.0);
    b.end();
    CHECK (b.plain() == 0.0);
    b.begin();
    b.set (12.4);
    b.end();
    CHECK (b.plain() == 12.0);   // the step is 1
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_animator_want_on_off_and_owners")
{
    juce::Component host;
    Animator a (host);
    a.setManualClock (true);
    int ownerA = 0, ownerB = 0;

    CHECK_FALSE (a.running());
    a.want (&ownerA, true);
    CHECK (a.running());
    a.want (&ownerA, true);   // twice from one owner is one want
    a.want (&ownerB, true);
    CHECK (a.running());

    a.want (&ownerA, false);
    CHECK (a.running());      // B still wants
    a.want (&ownerA, false);
    CHECK (a.running());
    a.want (&ownerB, false);
    CHECK_FALSE (a.running());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_animator_zero_frames_when_idle")
{
    juce::Component host;
    Animator a (host);
    a.setManualClock (true);
    CountSub sub;
    a.addOnFrame (&sub);
    int owner = 0;

    for (int i = 0; i < 10; ++i)
        a.tickForTest (16.0);
    CHECK (a.framesForTest() == 0);
    CHECK (sub.times.empty());

    a.want (&owner, true);
    a.tickForTest (16.0);
    a.tickForTest (16.0);
    a.tickForTest (16.0);
    CHECK (a.framesForTest() == 3);
    REQUIRE (sub.times.size() == 3);
    CHECK (sub.times[2] - sub.times[0] == 32.0);
    CHECK (a.nowMs() == sub.times[2]);

    a.want (&owner, false);
    for (int i = 0; i < 10; ++i)
        a.tickForTest (16.0);
    CHECK (a.framesForTest() == 3);   // 0 new frames after all off
    CHECK (sub.times.size() == 3);

    a.removeOnFrame (&sub);
    a.want (&owner, true);
    a.tickForTest (16.0);
    CHECK (a.framesForTest() == 4);
    CHECK (sub.times.size() == 3);   // removed subscriber hears nothing
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_animator_subscriber_may_stop_itself")
{
    juce::Component host;
    Animator a (host);
    a.setManualClock (true);
    int owner = 0;

    struct Once final : Animator::Subscriber
    {
        Animator& anim;
        const void* who;
        int calls = 0;
        Once (Animator& an, const void* w) : anim (an), who (w) {}
        void onFrame (double) override
        {
            ++calls;
            anim.want (who, false);
            anim.removeOnFrame (this);
        }
    } once (a, &owner);

    a.addOnFrame (&once);
    a.want (&owner, true);
    a.tickForTest (16.0);
    a.tickForTest (16.0);
    CHECK (once.calls == 1);
    CHECK_FALSE (a.running());
    CHECK (a.framesForTest() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_animator_no_vblank_without_peer")
{
    juce::Component host;   // not on the desktop: no peer
    REQUIRE (host.getPeer() == nullptr);
    Animator a (host);
    int owner = 0;

    CHECK_FALSE (a.hasAttachmentForTest());
    a.want (&owner, true);
    CHECK (a.running());
    CHECK_FALSE (a.hasAttachmentForTest());   // no window, no attachment, nothing runs
    CHECK (a.framesForTest() == 0);
    a.want (&owner, false);
    CHECK_FALSE (a.hasAttachmentForTest());

    // The manual clock never makes one either.
    a.setManualClock (true);
    a.want (&owner, true);
    CHECK_FALSE (a.hasAttachmentForTest());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_ctx_motion_reduced_override")
{
    using namespace bd::plugin::ui;
    setMotionReducedForTest (true);
    CHECK (motionReduced());
    setMotionReducedForTest (false);
    CHECK_FALSE (motionReduced());

    setMotionReducedForTest (std::nullopt);   // the system answer: whatever it is, it does not change in a loop
    const int before = motionPrefsReadsForTest();
    const bool first = motionReduced();
    for (int i = 0; i < 2000; ++i)
        CHECK (motionReduced() == first);
    CHECK (motionPrefsReadsForTest() - before <= 2);   // read at most once per second, not per call

    setMotionReducedForTest (std::nullopt);
}
