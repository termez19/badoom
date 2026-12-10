// FxLayer (PLAN v3.1 section 1, mockup v10 part5i-fx.html STAGEFX): sparks off the edge of the wave where the dirt bites,
// the shake of the wave for as long as a dirty sound plays. Rewritten for W7-D: the dust inside the body and the knock shake
// are gone (the owner: "sparks from the edge, the shake all the time the sound lasts, no knock analysis"). Logic without
// pixels where it can be; PNGs for a human to look at (never compared, PLAN C9). Time is the manual clock of the Animator.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/wave_view.h"
#include "plugin/PlayInfo.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/FxLayer.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/UiContext.h"
#include "plugin/ui/WaveLayer.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::dirt::Character;
using bd::plugin::PlayInfo;
using bd::plugin::ui::Animator;
using bd::plugin::ui::FxLayer;
using bd::plugin::ui::kMaxDust;
using bd::plugin::ui::kShakeFloorPx;
using bd::plugin::ui::kShakeMaxPx;
using bd::plugin::ui::kSparkBandPx;
using bd::plugin::ui::UiContext;
using bd::plugin::ui::WaveLayer;

namespace
{
    constexpr int kStageW = 1240, kStageH = 394;   // the Toph stage (PLAN 1, C9)

    struct ReducedGuard
    {
        explicit ReducedGuard (std::optional<bool> v) { bd::plugin::ui::setMotionReducedForTest (v); }
        ~ReducedGuard() { bd::plugin::ui::setMotionReducedForTest (std::nullopt); }
    };

    bd::uimath::StageGeom stageGeom (double lengthMs, double w = kStageW, double h = kStageH)
    {
        bd::uimath::StageGeom g;
        g.setBounds (w, h);
        g.setLengthMs (lengthMs);
        return g;
    }

    // A made-up view: ms [0, lenMs) with a heat (and bite) that is 0 on every second 100 ms, a body that changes with the ms,
    // the bite on the upper edge where the ms is even. loud = 0 everywhere unless `loud` is given (then loudMs = loud(ms)).
    std::shared_ptr<bd::WaveView> synthView (int lenMs, const std::function<float (int)>& loud = {})
    {
        auto v = std::make_shared<bd::WaveView>();
        v->generation = 1;
        v->lenMs = lenMs;
        v->thMs = lenMs * 0.5;
        v->peakDb = -2.0f;
        const auto n = static_cast<std::size_t> (lenMs);
        v->topMs.resize (n);
        v->botMs.resize (n);
        v->biteMs.resize (n);
        v->heatMs.resize (n);
        v->biteUpMs.resize (n);
        if (loud)
            v->loudMs.resize (n);
        for (int m = 0; m < lenMs; ++m)
        {
            const auto i = static_cast<std::size_t> (m);
            const float k = static_cast<float> (m);
            v->topMs[i] = 0.2f + 0.7f * std::fabs (std::sin (k * 0.013f));
            v->botMs[i] = -(0.1f + 0.6f * std::fabs (std::cos (k * 0.017f)));
            const bool bites = (m / 100) % 2 != 0;
            v->heatMs[i] = bites ? 0.3f + 0.7f * std::fabs (std::sin (k * 0.05f)) : 0.0f;
            v->biteMs[i] = v->heatMs[i];
            v->biteUpMs[i] = m % 2 == 0 ? 1.0f : 0.0f;
            if (loud)
                v->loudMs[i] = loud (m);
        }
        return v;
    }

    // The sound of a preset as the worker builds it: buildPreMaster + finishTake + makeWaveView.
    std::shared_ptr<const bd::WaveView> realView (const bd::SoundSpec& spec, std::uint64_t generation)
    {
        bd::PreMaster pm = bd::buildPreMaster (spec, 0);
        if (spec.dirt.amount <= 0)
        {
            pm.loopIsH = true;
            std::vector<float>().swap (pm.loopMain);
        }
        const auto take = bd::finishTake (pm, spec.master);
        const auto made = bd::makeWaveView (*take, pm, spec);
        auto copy = std::make_shared<bd::WaveView> (*made);
        copy->generation = generation;
        return copy;
    }

    const bd::Preset& factory (const char* name)
    {
        for (const auto& p : bd::factoryPresets())
            if (p.name == name)
                return p;
        FAIL ("no factory preset " << name);
        return bd::factoryPresets().front();
    }

    double lengthOf (const bd::WaveView& v) { return v.playedEndMs > 0.0 ? v.playedEndMs : v.lenMs; }

    struct Rig
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        UiContext ctx { *proc, anim, {}, {} };
        FxLayer fx { ctx };

        explicit Rig (std::uint32_t seed = 1)
        {
            anim.setManualClock (true);
            fx.setSize (kStageW, kStageH);
            fx.setSeed (seed);
        }

        void tick (double ms, double step = 16.0)
        {
            for (double t = 0; t < ms; t += step)
                anim.tickForTest (step);
        }

        // A hit now: the processor says it (a trigger note, the key up at once), the playhead starts at 0.
        void hit (std::uint32_t n = 1)
        {
            PlayInfo p;
            p.hits = n;
            p.hitMs = anim.nowMs();
            p.upMs = p.hitMs;
            p.sounding = true;
            fx.onHit (p);
            fx.setPlayhead (0.0);
        }
    };

    void setUp (Rig& r, const std::shared_ptr<const bd::WaveView>& v, double amount, Character c)
    {
        r.fx.setView (v);
        r.fx.setGeom (stageGeom (lengthOf (*v)), false);
        r.fx.setLength (v->lenMs);
        r.fx.setDirt (amount, c);
    }

    // The y of the upper and lower edge of the band b, as the layer builds it (FxLayer::rebuildBands), Toph scale.
    std::pair<double, double> edgesOf (const bd::WaveView& v, const bd::uimath::StageGeom& g, int b)
    {
        const double bw = kSparkBandPx, x0 = g.PL + b * bw;
        int m0 = static_cast<int> (std::floor (g.tOf (x0))), m1 = static_cast<int> (std::ceil (g.tOf (x0 + bw)));
        if (m1 <= m0)
            m0 = m1 = static_cast<int> (std::floor (g.tOf (x0 + 0.5 * bw)));
        const int n = static_cast<int> (v.topMs.size());
        m0 = std::max (0, m0);
        m1 = std::min (n, std::max (m1, m0 + 1));
        float top = 0.0f, bot = 0.0f;
        for (int m = m0; m < m1; ++m)
        {
            top = std::max (top, v.topMs[static_cast<std::size_t> (m)]);
            bot = std::min (bot, v.botMs[static_cast<std::size_t> (m)]);
        }
        const double pk = std::pow (10.0, static_cast<double> (v.peakDb) / 20.0);
        const double k = g.ampPx() * (pk > 0.96 ? 0.96 / pk : 1.0);   // Toph: the samples as they are, like WaveLayer
        return { g.zeroY() - top * k, g.zeroY() - bot * k };
    }

    // Black stage: the wave under the sparks, the shake wired like the editor does.
    struct Stage final : juce::Component
    {
        WaveLayer& wave;
        FxLayer& fx;
        Stage (WaveLayer& w, FxLayer& f) : wave (w), fx (f)
        {
            addAndMakeVisible (wave);
            addAndMakeVisible (fx);
        }
        ~Stage() override
        {
            removeChildComponent (&wave);
            removeChildComponent (&fx);
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        void resized() override
        {
            wave.setBounds (getLocalBounds());
            fx.setBounds (getLocalBounds());
        }
    };

    double bestOf5 (const std::function<void()>& work)
    {
        double best = 1e9;
        for (int i = 0; i < 5; ++i)
        {
            const auto t0 = std::chrono::steady_clock::now();
            work();
            const auto t1 = std::chrono::steady_clock::now();
            best = std::min (best, std::chrono::duration<double, std::milli> (t1 - t0).count());
        }
        return best;
    }
}

TEST_CASE ("ui_fx_style_table_is_the_mockup_table")
{
    using bd::plugin::ui::fxStyleOf;
    // part5i-fx.html:9-11
    CHECK (fxStyleOf (Character::Ember).sparks == 0.6f);
    CHECK (fxStyleOf (Character::Ember).embers == 1.0f);
    CHECK (fxStyleOf (Character::Fist).strobe == 0.75f);
    CHECK (fxStyleOf (Character::Torn).sparks == 1.0f);
    CHECK (fxStyleOf (Character::Snarl).split == 1.0f);
    CHECK (fxStyleOf (Character::Disrespect).sparks == 0.8f);
    CHECK (fxStyleOf (Character::Damn).sparks == 1.5f);
    CHECK (fxStyleOf (Character::Damn).split == 0.45f);   // below 0.5: single strokes
    CHECK (fxStyleOf (Character::Damn).strobe == 0.5f);
    CHECK (fxStyleOf (Character::Torn).embers == 0.0f);
    CHECK (kMaxDust == 420);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_sparks_leave_the_edge_where_the_dirt_bites")
{
    Rig r;
    const auto v = synthView (3000);   // no loudMs, no hit: no shake, so the birth places are exact
    setUp (r, v, 1.0, Character::Snarl);
    const auto geom = stageGeom (3000);
    REQUIRE (r.fx.bandCountForTest() == static_cast<int> (std::ceil ((geom.PR - geom.PL) / kSparkBandPx)));

    long checked = 0, sparks = 0, dusts = 0, ups = 0;
    int maxCount = 0;
    double restartAt = 2800.0;
    r.fx.setPlayhead (0.0);
    while (checked < 10000 && r.anim.nowMs() < 120000.0)
    {
        r.anim.tickForTest (16.0);
        if (r.anim.nowMs() > restartAt)
        {
            r.fx.setPlayhead (0.0);
            restartAt += 2800.0;
        }
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
        maxCount = std::max (maxCount, r.fx.dustCount());
        for (int i = 0; i < r.fx.dustCount(); ++i)
        {
            const auto& p = r.fx.dust()[i];
            if (p.age > 0.0f)
                continue;   // born this frame
            ++checked;
            const int b = static_cast<int> (std::floor ((static_cast<double> (p.x) - geom.PL) / kSparkBandPx));
            REQUIRE (b >= 0);
            REQUIRE (b < r.fx.bandCountForTest());
            CHECK (r.fx.bandBiteForTest (b) > 0.0f);   // none where the dirt does not bite
            // within the band's ms there is heat
            bool hot = false;
            for (int m = std::max (0, p.ms - 10); m <= std::min (2999, p.ms + 10); ++m)
                hot = hot || v->heatMs[static_cast<std::size_t> (m)] > 0.0f;
            CHECK (hot);
            const auto [yTop, yBot] = edgesOf (*v, geom, b);
            const double edge = p.up != 0 ? yTop : yBot;
            ups += p.up;
            if (p.kind == FxLayer::Kind::spark)
            {
                ++sparks;
                CHECK (static_cast<double> (p.y) == Catch::Approx (edge).margin (1e-3));   // off the edge itself
                CHECK (std::fabs (p.vx) <= 160.0f);
                if (p.up != 0)
                    CHECK ((p.vy <= -60.0f && p.vy >= -320.0f));   // up and away
                else
                    CHECK ((p.vy >= -60.0f && p.vy <= 100.0f));
                CHECK (p.life >= 0.15f);
                CHECK (p.life <= 0.5f);
            }
            else if (p.kind == FxLayer::Kind::dust)
            {
                ++dusts;
                CHECK (std::fabs (static_cast<double> (p.y) - edge) <= 4.0 + 1e-3);   // drifts off the edge, outwards
                CHECK ((p.up != 0 ? p.vy < 0.0f : p.vy > 0.0f));
                CHECK (std::fabs (p.vx) <= 25.0f);
                CHECK (p.life >= 0.35f);
                CHECK (p.life <= 1.05f);
            }
            else
            {
                FAIL ("snarl has no embers");
            }
        }
    }
    CHECK (checked >= 10000);
    CHECK (sparks > checked / 3);
    CHECK (dusts > checked / 5);
    CHECK (ups > checked / 4);           // both edges get sparks (biteUpMs alternates)
    CHECK (ups < checked * 3 / 4);
    CHECK (maxCount <= kMaxDust);
    CHECK (maxCount > 100);   // a crowd (the cap itself is reached in the timing case)
    std::printf ("ui_fx spawns checked %ld (strokes %ld, dust %ld), max alive %d (cap %d)\n", checked, sparks, dusts, maxCount, kMaxDust);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_strokes_fall_and_embers_rise")
{
    Rig r;
    const auto v = synthView (3000);
    setUp (r, v, 1.0, Character::Ember);
    r.fx.setPlayhead (150.0);
    r.tick (300.0);
    REQUIRE (r.fx.dustCount() > 0);
    int embers = 0;
    std::vector<FxLayer::Dust> before (r.fx.dust(), r.fx.dust() + r.fx.dustCount());
    for (const auto& p : before)
        if (p.kind == FxLayer::Kind::ember)
        {
            ++embers;
            CHECK (p.vy < 0.0f);   // up
            CHECK (p.life >= 0.8f);
            CHECK (p.life <= 1.8f);
        }
    CHECK (embers > 0);
    // one frame later every stroke that lives on falls faster (gravity 900 px/s2) and slows on x (friction)
    r.fx.setPlayhead (-1.0);   // no new ones
    r.anim.tickForTest (16.0);
    int followed = 0;
    for (int i = 0; i < r.fx.dustCount(); ++i)
    {
        const auto& p = r.fx.dust()[i];
        for (const auto& q : before)
            if (q.kind == FxLayer::Kind::spark && p.kind == FxLayer::Kind::spark && q.life == p.life && q.ms == p.ms && q.age + 0.016f == Catch::Approx (p.age))
            {
                ++followed;
                CHECK (p.vy == Catch::Approx (q.vy + 900.0f * 0.016f).margin (1e-3));
                CHECK (std::fabs (p.vx) <= std::fabs (q.vx) + 1e-4f);
            }
    }
    CHECK (followed > 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_playing_sparks_stay_near_the_playhead")
{
    Rig r;
    const auto v = synthView (3000);
    setUp (r, v, 1.0, Character::Torn);
    const auto geom = stageGeom (3000);
    const double bandMs = kSparkBandPx / geom.pxPerMs();
    r.hit();
    long fresh = 0;
    for (int f = 0; f < 50; ++f)   // 800 ms
    {
        r.anim.tickForTest (16.0);
        const double head = r.fx.playheadAt (r.anim.nowMs());
        REQUIRE (head >= 0.0);
        for (int i = 0; i < r.fx.dustCount(); ++i)
        {
            const auto& p = r.fx.dust()[i];
            if (p.age > 0.0f)
                continue;   // born this frame
            ++fresh;
            CHECK (static_cast<double> (p.ms) <= head + bandMs);           // never ahead of the playhead's band
            CHECK (static_cast<double> (p.ms) >= head - 60.0 - 2.0 * bandMs);   // within 60 ms behind it
        }
    }
    CHECK (fresh > 50);
    // the repaint rectangle is the union of the particles, not the stage
    const auto b = r.fx.dustBoundsForTest();
    CHECK (b.getWidth() < kStageW / 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_settle_breathes_520_ms_then_stops")
{
    Rig r;
    const auto v = synthView (3000);
    setUp (r, v, 0.8, Character::Torn);
    CHECK_FALSE (r.anim.running());
    r.fx.setSettle();
    CHECK (r.anim.running());
    r.tick (300.0);
    CHECK (r.fx.spawnedForTest() > 0);
    r.tick (3000.0);
    CHECK_FALSE (r.anim.running());
    CHECK (r.fx.dustCount() == 0);
    CHECK_FALSE (r.fx.wantsFrames());
    // drag lite: alive for as long as the hand is on
    const long before = r.fx.spawnedForTest();
    r.fx.setDragLite (true);
    r.tick (1500.0);
    CHECK (r.fx.spawnedForTest() > before);
    CHECK (r.anim.running());
    r.fx.setDragLite (false);
    r.tick (3000.0);
    CHECK_FALSE (r.anim.running());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_nothing_with_dirt_zero_or_reduced_motion")
{
    const auto v = synthView (3000, [] (int) { return 1.0f; });
    {
        Rig r;
        setUp (r, v, 0.0, Character::Damn);
        r.hit();
        r.fx.setSettle();
        r.fx.setDragLite (true);
        const int frames0 = r.anim.framesForTest();
        for (int i = 0; i < 100; ++i)
        {
            CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);   // dirt 0: no shake while it sounds
            r.anim.tickForTest (16.0);
        }
        CHECK (r.fx.spawnedForTest() == 0);
        CHECK (r.fx.dustCount() == 0);
        CHECK_FALSE (r.anim.running());   // the playhead alone does not ask for frames
        CHECK (r.anim.framesForTest() == frames0);
    }
    {
        const ReducedGuard guard (true);
        Rig r;
        setUp (r, v, 1.0, Character::Damn);
        r.hit();
        r.fx.setSettle();
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
        r.tick (3000.0);
        CHECK (r.fx.spawnedForTest() == 0);
        CHECK (r.fx.dustCount() == 0);
        CHECK_FALSE (r.anim.running());
    }
    {
        // the switch turned on while the sparks live: they are gone on the next frame, the shake is 0
        Rig r;
        setUp (r, v, 1.0, Character::Damn);
        r.hit();
        r.tick (700.0);
        REQUIRE (r.fx.dustCount() > 0);
        REQUIRE (r.fx.shakePx (r.anim.nowMs()) > 0.0f);
        const ReducedGuard guard (true);
        r.tick (32.0);
        CHECK (r.fx.dustCount() == 0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
    }
    {
        // dirt turned off while the sparks live
        Rig r;
        setUp (r, v, 1.0, Character::Damn);
        r.hit();
        r.tick (700.0);
        REQUIRE (r.fx.dustCount() > 0);
        r.fx.setDirt (0.0, Character::Damn);
        CHECK (r.fx.dustCount() == 0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
    }
    {
        // no biting anywhere (no biteMs, no heat): nothing is born, the shake still runs while it sounds
        Rig r;
        auto plain = synthView (3000, [] (int) { return 0.5f; });
        plain->biteMs.clear();
        plain->heatMs.clear();
        plain->biteUpMs.clear();
        setUp (r, plain, 1.0, Character::Damn);
        r.hit();
        r.tick (1500.0);
        CHECK (r.fx.spawnedForTest() == 0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) > 0.0f);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_flashes_at_most_3_per_second_and_20_percent_deep")
{
    Rig r (7);
    const auto v = synthView (20000);
    for (auto& h : v->heatMs)
        h = 0.9f;
    setUp (r, v, 1.0, Character::Damn);
    r.hit();
    std::vector<double> flashes;
    double lastSeen = r.fx.lastFlashMs();
    float lowest = 1.0f;
    for (int i = 0; i < 625; ++i)   // 10 s at 16 ms
    {
        r.anim.tickForTest (16.0);
        if (r.fx.lastFlashMs() != lastSeen)
        {
            lastSeen = r.fx.lastFlashMs();
            flashes.push_back (lastSeen);
        }
        lowest = std::min (lowest, r.fx.flashFactor (r.anim.nowMs()));
    }
    REQUIRE (flashes.size() >= 3);   // it does flash
    std::size_t worst = 0;
    for (std::size_t i = 0; i < flashes.size(); ++i)
    {
        std::size_t n = 0;
        for (std::size_t j = i; j < flashes.size() && flashes[j] < flashes[i] + 1000.0; ++j)
            ++n;
        worst = std::max (worst, n);
    }
    CHECK (worst <= 3);
    CHECK (lowest >= 0.8f - 1e-6f);
    CHECK (lowest < 1.0f);
    std::printf ("ui_fx flashes in 10 s: %zu, worst second %zu, lowest brightness factor %.3f\n", flashes.size(), worst, static_cast<double> (lowest));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_shake_follows_the_loudness_all_the_time_the_sound_lasts")
{
    // loud goes 1 -> 0 over the sound
    const auto v = synthView (2000, [] (int m) { return 1.0f - static_cast<float> (m) / 2000.0f; });
    for (const auto c : { Character::Ember, Character::Fist, Character::Torn, Character::Snarl, Character::Disrespect, Character::Damn })
    {
        Rig r;
        setUp (r, v, 0.7, c);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);   // before the first hit and without sound: none
        r.hit();
        const double t0 = r.anim.nowMs();
        const float a6 = kShakeMaxPx * 0.7f;
        CHECK (r.fx.shakePx (t0) == Catch::Approx (a6).margin (1e-5));   // the kick of the hit: 6 px x amount
        // past the kick (exp (-t / 90) is far below 0.35) the loudness under the playhead decides, all six characters alike
        for (const double ms : { 500.0, 1000.0, 1500.0, 1900.0 })
        {
            r.tick (ms - (r.anim.nowMs() - t0), 4.0);
            const double now = r.anim.nowMs();
            const double head = r.fx.playheadAt (now);
            REQUIRE (head >= 0.0);
            const float l = r.fx.loudAt (head);
            CHECK (l == Catch::Approx (1.0f - static_cast<float> (std::floor (head)) / 2000.0f).margin (1e-6));
            CHECK (r.fx.shakePx (now) == Catch::Approx (a6 * (0.35f + 0.65f * l)).margin (1e-4));
            CHECK (r.anim.running());
        }
        // after the end: none (the kick of the hit died long ago)
        r.tick (200.0, 4.0);
        CHECK (r.fx.playheadAt (r.anim.nowMs()) < 0.0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
    }
    {
        // the kick: 6 x amount x e^(-t/90), below 0.3 px none
        Rig r;
        setUp (r, synthView (400), 1.0, Character::Torn);   // no loudMs: the kick alone
        r.hit();
        r.fx.setPlayhead (-1.0);
        const double t0 = r.anim.nowMs();
        CHECK (r.fx.shakePx (t0 + 90.0) == Catch::Approx (6.0f / 2.7182818f).margin (1e-4));
        CHECK (r.fx.shakePx (t0 + 269.0) > 0.0f);    // 6 e^(-t/90) = 0.3 at 269.6 ms
        CHECK (r.fx.shakePx (t0 + 270.0) == 0.0f);
        // the amount dragged by hand kicks it again
        r.tick (1000.0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);
        r.fx.setDragLite (true);
        r.fx.setDirt (0.5, Character::Torn);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == Catch::Approx (3.0f).margin (1e-5));
        CHECK (r.anim.running());
        r.fx.setDragLite (false);
        r.tick (3000.0);
        CHECK_FALSE (r.anim.running());
    }
    {
        const ReducedGuard guard (true);
        Rig r;
        setUp (r, v, 1.0, Character::Damn);
        r.hit();
        r.tick (300.0);
        CHECK (r.fx.shakePx (r.anim.nowMs()) == 0.0f);   // reduced motion: none
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_shake_of_real_presets")
{
    const auto shakes = [&] (const char* name, double atMs)
    {
        const auto& spec = factory (name).spec;
        const auto v = realView (spec, 1);
        Rig r;
        setUp (r, v, spec.dirt.amount, spec.dirt.character);
        r.hit();
        r.tick (atMs, 2.0);
        return std::make_tuple (r.fx.shakePx (r.anim.nowMs()), v, r.fx.loudAt (r.fx.playheadAt (r.anim.nowMs())));
    };
    // Blown Cone (torn 0.62): the whole sound shakes, loud near the start, softer where the picture is quiet, nothing after
    const auto [early, blown, le] = shakes ("Blown Cone", 20.0);
    std::size_t quiet = blown->loudMs.size() / 2;
    for (std::size_t m = quiet; m + 20 < blown->loudMs.size(); ++m)
        if (blown->loudMs[m] > 0.02f && blown->loudMs[m] < blown->loudMs[quiet])
            quiet = m;
    const auto [late, blown2, lq] = shakes ("Blown Cone", static_cast<double> (quiet) + 0.5);
    const auto [after, blown3, la] = shakes ("Blown Cone", blown->playedEndMs + 300.0);
    std::printf ("ui_fx shake Blown Cone: at 20 ms %.2f px, at %zu ms (loud %.3f) %.2f px, after the end (%.0f ms) %.2f px\n", static_cast<double> (early),
                 quiet, static_cast<double> (lq), static_cast<double> (late), blown->playedEndMs, static_cast<double> (after));
    CHECK (early > 0.62f * 6.0f * 0.8f);
    CHECK (late == Catch::Approx (0.62f * 6.0f * (0.35f + 0.65f * lq)).margin (1e-4));
    CHECK (lq > 0.01f);
    CHECK (lq < 0.2f);
    CHECK (late < early);
    CHECK (after == 0.0f);
    // Start 808 has no dirt: no shake at all
    CHECK (std::get<0> (shakes ("Start 808", 20.0)) == 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_animator_stops_after_the_last_particle_and_the_shake")
{
    Rig r;
    const auto v = synthView (400, [] (int) { return 0.8f; });
    setUp (r, v, 1.0, Character::Damn);
    CHECK_FALSE (r.anim.running());
    r.hit();
    CHECK (r.anim.running());
    r.tick (6000.0);
    CHECK (r.fx.spawnedForTest() > 0);
    CHECK (r.fx.dustCount() == 0);
    CHECK_FALSE (r.anim.running());
    CHECK_FALSE (r.fx.wantsFrames());
    const int frames = r.anim.framesForTest();
    for (int i = 0; i < 20; ++i)
        r.anim.tickForTest (16.0);
    CHECK (r.anim.framesForTest() == frames);   // 0 frames after
    CHECK_FALSE (r.anim.hasAttachmentForTest());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_shake_offset_is_seeded_and_inside_the_amplitude")
{
    const auto v = synthView (2000, [] (int) { return 1.0f; });
    const auto run = [&] (std::uint32_t seed)
    {
        Rig r (seed);
        setUp (r, v, 0.8, Character::Torn);
        r.hit();
        std::vector<float> out;
        for (int i = 0; i < 40; ++i)
        {
            const auto o = r.fx.shakeOffset (r.anim.nowMs());
            const float px = r.fx.shakePx (r.anim.nowMs());
            CHECK (px > kShakeFloorPx);
            const float whole = std::ceil (px - 1e-4f);   // the offset is in whole physical px (scale 1 here), as the page rounds it
            CHECK (std::fabs (o.x) <= whole);
            CHECK (std::fabs (o.y) <= whole);
            CHECK (o.x == std::round (o.x));
            out.push_back (o.x);
            out.push_back (o.y);
        }
        return out;
    };
    const auto a = run (5), b = run (5), c = run (6);
    CHECK (a == b);
    CHECK (a != c);
    bool moved = false;
    for (const float f : a)
        moved = moved || f != 0.0f;
    CHECK (moved);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_shake_goes_to_the_wave_every_frame_and_ends_with_zero")
{
    Rig r;
    auto v = synthView (400, [] (int) { return 1.0f; });
    v->heatMs.clear();   // no sparks: the shake is the only reason for frames
    v->biteMs.clear();
    setUp (r, v, 0.5, Character::Torn);
    int calls = 0;
    float lastX = 99, lastY = 99;
    r.fx.onShake = [&] (float dx, float dy)
    {
        ++calls;
        lastX = dx;
        lastY = dy;
    };
    r.hit();
    r.tick (700.0);
    CHECK (calls >= 24);   // every frame of the 400 ms sound
    CHECK (lastX == 0.0f);
    CHECK (lastY == 0.0f);
    CHECK_FALSE (r.anim.running());
    const int before = calls;
    r.tick (200.0);
    CHECK (calls == before);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_same_seed_same_frame")
{
    const auto v = synthView (3000, [] (int m) { return 0.5f + 0.5f * std::sin (static_cast<float> (m) * 0.01f); });
    const auto run = [&] (std::uint32_t seed, juce::Image& img)
    {
        Rig r (seed);
        setUp (r, v, 0.9, Character::Snarl);
        r.hit();
        r.tick (500.0);
        std::vector<FxLayer::Dust> d (r.fx.dust(), r.fx.dust() + r.fx.dustCount());
        img = juce::Image (juce::Image::ARGB, kStageW, kStageH, true, juce::NativeImageType());
        juce::Graphics g (img);
        r.fx.paintAt (g, 1.0f);
        return d;
    };
    juce::Image ia, ib, ic;
    const auto a = run (3, ia), b = run (3, ib), c = run (4, ic);
    REQUIRE (a.size() == b.size());
    REQUIRE (! a.empty());
    static_assert (sizeof (FxLayer::Dust) == 6 * sizeof (float) + 4 + 4, "no padding in Dust");
    CHECK (std::memcmp (a.data(), b.data(), a.size() * sizeof (FxLayer::Dust)) == 0);
    const auto same = [] (juce::Image& x, juce::Image& y)
    {
        juce::Image::BitmapData bx (x, juce::Image::BitmapData::readOnly), by (y, juce::Image::BitmapData::readOnly);
        for (int row = 0; row < bx.height; ++row)
            if (std::memcmp (bx.getLinePointer (row), by.getLinePointer (row), static_cast<std::size_t> (bx.width) * 4u) != 0)
                return false;
        return true;
    };
    CHECK (same (ia, ib));
    CHECK_FALSE (same (ia, ic));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_geometry_change_carries_the_sparks_along")
{
    Rig r;
    const auto v = synthView (3000);
    setUp (r, v, 1.0, Character::Damn);
    r.hit();
    r.tick (700.0);
    const int n = r.fx.dustCount();
    REQUIRE (n > 0);
    const auto g0 = stageGeom (3000);
    auto g1 = g0;
    g1.setViewMs (g0.V * 0.5);   // zoomed in x2
    const float x0 = r.fx.dust()[0].x, y0 = r.fx.dust()[0].y;
    const int bands = r.fx.bandCountForTest();
    r.fx.setGeom (g1, true);
    CHECK (r.fx.dustCount() == n);   // a view ease does not kill the sparks
    CHECK (static_cast<double> (r.fx.dust()[0].x) == Catch::Approx (g1.xOf (g0.tOf (static_cast<double> (x0)))).margin (1e-3));
    CHECK (r.fx.dust()[0].y == Catch::Approx (y0).margin (1e-3));   // same stage height: same y
    CHECK (r.fx.bandCountForTest() == bands);                       // same width: same bands, new ms under them
    // a new view does not kill them either; they fly on where they are
    r.fx.setView (synthView (3000));
    CHECK (r.fx.dustCount() == n);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_the_spec_length_cuts_nothing")
{
    // the spec length is shorter than the picture: the whole picture bites all the same
    const auto v = synthView (3000);
    Rig r;
    r.fx.setView (v);
    r.fx.setLength (1000.0);
    r.fx.setDirt (1.0, Character::Torn);
    r.fx.setGeom (stageGeom (3000), false);
    int lastBiting = -1;
    for (int b = 0; b < r.fx.bandCountForTest(); ++b)
        if (r.fx.bandBiteForTest (b) > 0.0f)
            lastBiting = b;
    const auto toph = stageGeom (3000);
    CHECK (toph.tOf (toph.PL + lastBiting * kSparkBandPx) > 2800.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_paint_keeps_no_image_cache")
{
    const auto before = bd::plugin::ui::cacheBytes();
    Rig r;
    const auto v = synthView (3000);
    setUp (r, v, 1.0, Character::Damn);
    r.hit();
    r.tick (600.0);
    REQUIRE (r.fx.dustCount() > 0);
    juce::Image img (juce::Image::ARGB, kStageW * 2, kStageH * 2, true, juce::NativeImageType());
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (2.0f));
    r.fx.paintAt (g, 2.0f);
    CHECK (bd::plugin::ui::cacheBytes() == before);   // strokes and dots are drawn as they are: nothing kept
}

TEST_CASE_METHOD (PluginTestFixture, "ui_fx_snapshots")
{
    const auto shot = [&] (const char* preset, double afterMs, float scale, const char* name, bool withWave = true, double amount = -1.0)
    {
        auto spec = factory (preset).spec;
        if (amount >= 0.0)
            spec.dirt.amount = amount;
        const auto v = realView (spec, 1);
        Rig r;
        WaveLayer wave (r.ctx);
        Stage stage (wave, r.fx);
        stage.setSize (kStageW, kStageH);
        r.fx.onShake = [&] (float dx, float dy) { wave.setShake (dx, dy); };
        if (withWave)
            wave.setView (v);
        wave.setGeom (stageGeom (lengthOf (*v)), false);
        wave.setLength (v->lenMs);
        setUp (r, v, spec.dirt.amount, spec.dirt.character);
        r.hit();
        for (double t = 0; t < afterMs - 1e-9; t += 10.0)
            r.anim.tickForTest (std::min (10.0, afterMs - t));
        std::printf ("ui_fx snapshot %s: %d particles, shake %.2f px\n", name, r.fx.dustCount(), static_cast<double> (r.fx.shakePx (r.anim.nowMs())));
        CHECK (r.fx.dustCount() > 0);
        const auto f = renderToPng (stage, kStageW, kStageH, scale, name);
        CHECK (f.existsAsFile());
    };
    shot ("Blown Cone", 150.0, 1.0f, "ui_fx_sparks_blown_cone_x1");
    shot ("Blown Cone", 150.0, 2.0f, "ui_fx_sparks_blown_cone_x2");
    shot ("Blown Cone", 150.0, 2.0f, "ui_fx_sparks_only_blown_cone_x2", false);
    shot ("Blown Cone", 400.0, 2.0f, "ui_fx_sparks_blown_cone_400ms_x2");
    shot ("Wide Rust", 200.0, 2.0f, "ui_fx_sparks_wide_rust_damn_x2");
    shot ("Knock", 120.0, 2.0f, "ui_fx_embers_knock_dirt_70_x2", true, 0.7);   // Knock is ember 0.18: too few to see
}

// C15: a frame of the shake and the sparks on the 1240x394 stage at x2 (the wave shaken + 420 particles), and the step.
TEST_CASE_METHOD (PluginTestFixture, "ui_fx_timing_of_a_stage_frame_with_420_particles_at_x2")
{
    const auto& spec = factory ("Wide Rust").spec;
    const auto real = realView (spec, 1);
    auto v = std::make_shared<bd::WaveView> (*real);
    for (auto& h : v->heatMs)
        h = 1.0f;   // the whole picture bites: the cap is reached
    Rig r (11);
    WaveLayer wave (r.ctx);
    Stage stage (wave, r.fx);
    stage.setSize (kStageW, kStageH);
    r.fx.onShake = [&] (float dx, float dy) { wave.setShake (dx, dy); };
    wave.setView (v);
    wave.setGeom (stageGeom (lengthOf (*v)), false);
    wave.setLength (v->lenMs);
    setUp (r, v, 1.0, Character::Damn);
    // a hit every 64 ms keeps the strobe boost of damn on (bite x 2): more are born than die, the cap holds them
    int most = 0;
    for (int i = 0; i < 120 && r.fx.dustCount() < kMaxDust; ++i)
    {
        if (i % 4 == 0)
            r.hit (static_cast<std::uint32_t> (i + 1));
        r.anim.tickForTest (16.0);
        most = std::max (most, r.fx.dustCount());
        CHECK (r.fx.dustCount() <= kMaxDust);
    }
    REQUIRE (r.fx.dustCount() == kMaxDust);
    REQUIRE (r.fx.shakePx (r.anim.nowMs()) > 0.0f);

    juce::Image target (juce::Image::ARGB, kStageW * 2, kStageH * 2, true, juce::NativeImageType());
    {
        juce::Graphics warm (target);
        warm.addTransform (juce::AffineTransform::scale (2.0f));
        stage.paintEntireComponent (warm, false);   // builds the wave picture
    }
    int shift = 0;
    const double frame = bestOf5 (
        [&]
        {
            wave.setShake (static_cast<float> (shift % 5 - 2), static_cast<float> ((shift * 3) % 5 - 2));   // a new offset each frame
            ++shift;
            juce::Graphics g (target);
            g.addTransform (juce::AffineTransform::scale (2.0f));
            stage.paintEntireComponent (g, false);
        });
    const double fxOnly = bestOf5 (
        [&]
        {
            juce::Graphics g (target);
            g.addTransform (juce::AffineTransform::scale (2.0f));
            r.fx.paintAt (g, 2.0f);
        });
    const double step = bestOf5 ([&] { r.anim.tickForTest (16.0); });
    std::printf ("ui_fx timing 1240x394 @2, %d particles, best of 5: stage frame (shaken wave + sparks) %.3f ms, sparks paint %.3f ms, "
                 "step (move, spawn, repaint rect) %.3f ms\n",
                 r.fx.dustCount(), frame, fxOnly, step);
    CHECK (frame <= 4.0);   // C15
    CHECK (step <= 2.0);
}
