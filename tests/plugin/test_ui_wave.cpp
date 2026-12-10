// B2-H, v3.1 W5-C: WaveLayer (grid + wave of the real sound, cached). Logic without pixels where it can be (build counts,
// bytes); a few pixel checks of geometry; PNGs for a human to look at (never compared, PLAN C9). Rewritten for the Toph
// stage 1240 x 394 (W5-C): the wave is WaveView::played (C6) on the axis of StageView, the legacy length no longer cuts it
// and the time axis has no end mark (the step 3 cases about the cut and the mark are gone with that).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/UiContext.h"
#include "plugin/ui/WaveLayer.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using bd::plugin::ui::Animator;
using bd::plugin::ui::UiContext;
using bd::plugin::ui::StageView;
using bd::plugin::ui::WaveLayer;

namespace
{
    constexpr int kStageW = 1240, kStageH = 394;   // the stage of mockup v10 (frame 1280x896, PLAN C9)

    // The sound of the root note as the worker builds it: buildPreMaster + finishTake + makeWaveView.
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
        copy->generation = generation;   // the store stamps it after the sink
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

    // The Toph stage with the picture end at 0.9 of the width (what StageView does, part3:11).
    bd::uimath::StageGeom stageGeom (double endMs, double w = kStageW, double h = kStageH)
    {
        bd::uimath::StageGeom g;
        g.setBounds (w, h);
        g.setLengthMs (endMs);
        return g;
    }

    // The end of what the stage draws of a view: the played picture (C6).
    double picEnd (const bd::WaveView& v) { return v.playedEndMs > 0.0 ? v.playedEndMs : v.lenMs; }

    struct MotionGuard
    {
        explicit MotionGuard (bool reduced) { bd::plugin::ui::setMotionReducedForTest (reduced); }
        ~MotionGuard() { bd::plugin::ui::setMotionReducedForTest (std::nullopt); }
    };

    // An envelope of C2 (attack 5 ms, a dot at 200 ms, the sustain dot at 400 ms and 0.4, release 150 ms) on the factory 808.
    bd::SoundSpec envSpec()
    {
        auto s = bd::factory808();
        s.amp = { { 0.0, 0.0, 0.0 }, { 5.0, 1.0, -0.2 }, { 200.0, 0.6, -0.3 }, { 400.0, 0.4, 0.0 } };
        s.ampHold = 3;
        s.release.mode = bd::SoundSpec::Release::Mode::time;
        s.release.ms = 150.0;
        s.release.c = -0.3;
        s.length = 410.0;
        return s;
    }

    juce::Image blackTarget (float scale, int w = kStageW, int h = kStageH)
    {
        juce::Image img (juce::Image::ARGB, juce::roundToInt (static_cast<float> (w) * scale), juce::roundToInt (static_cast<float> (h) * scale), true,
                         juce::NativeImageType());
        juce::Graphics (img).fillAll (juce::Colours::black);
        return img;
    }

    // Paints the layer at the physical scale into the image (not cleared: use a fresh target for pixel checks).
    void paintInto (WaveLayer& l, juce::Image& img, float scale)
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        l.paintAt (g, scale);
    }

    void paintOnce (WaveLayer& l, float scale)
    {
        auto img = blackTarget (scale);
        paintInto (l, img, scale);
    }

    // The right-most physical column that holds the red of the wave (not the grey grid), or -1.
    int rightmostWaveX (const juce::Image& img, int y0, int y1)
    {
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        int best = -1;
        for (int y = y0; y < std::min (y1, bd.height); ++y)
        {
            const auto* px = reinterpret_cast<const juce::PixelARGB*> (bd.getLinePointer (y));
            for (int x = bd.width - 1; x > best; --x)
                if (static_cast<int> (px[x].getRed()) - static_cast<int> (px[x].getGreen()) > 40)
                {
                    best = x;
                    break;
                }
        }
        return best;
    }

    int countWavePixels (const juce::Image& img)
    {
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        int n = 0;
        for (int y = 0; y < bd.height; ++y)
        {
            const auto* px = reinterpret_cast<const juce::PixelARGB*> (bd.getLinePointer (y));
            for (int x = 0; x < bd.width; ++x)
                if (static_cast<int> (px[x].getRed()) - static_cast<int> (px[x].getGreen()) > 40)
                    ++n;
        }
        return n;
    }

    // Black stage with the layer on it, for the PNG snapshots.
    struct Stage final : juce::Component
    {
        WaveLayer& layer;
        explicit Stage (WaveLayer& l) : layer (l) { addAndMakeVisible (layer); }
        ~Stage() override { removeChildComponent (&layer); }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        void resized() override { layer.setBounds (getLocalBounds()); }
    };

    double bestOf5 (const std::function<void()>& prepare, const std::function<void()>& work)
    {
        double best = 1e9;
        for (int i = 0; i < 5; ++i)
        {
            prepare();
            const auto t0 = std::chrono::steady_clock::now();
            work();
            const auto t1 = std::chrono::steady_clock::now();
            best = std::min (best, std::chrono::duration<double, std::milli> (t1 - t0).count());
        }
        return best;
    }

    // Everything a test needs around a WaveLayer.
    struct Rig
    {
        std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
        juce::Component host;
        Animator anim { host };
        UiContext ctx { *proc, anim, {}, {} };
        WaveLayer layer { ctx };

        Rig() { layer.setSize (kStageW, kStageH); }
    };
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_rebuild_counts_follow_the_data_only")
{
    Rig r;
    const auto view = realView (factory ("Start 808").spec, 1);
    auto geom = stageGeom (picEnd (*view));
    r.layer.setGeom (geom, false);
    r.layer.setView (view);

    CHECK (r.layer.waveBuilds() == 0);   // nothing is built until the first paint
    paintOnce (r.layer, 2.0f);
    CHECK (r.layer.waveBuilds() == 1);
    CHECK (r.layer.gridBuilds() == 2);
    paintOnce (r.layer, 2.0f);
    paintOnce (r.layer, 2.0f);
    CHECK (r.layer.waveBuilds() == 1);
    CHECK (r.layer.gridBuilds() == 2);

    // a shake moves the blit, builds nothing
    for (int i = 0; i < 10; ++i)
    {
        r.layer.setShake (static_cast<float> (i) * 0.5f, -static_cast<float> (i) * 0.3f);
        paintOnce (r.layer, 2.0f);
    }
    r.layer.setShake (0, 0);
    CHECK (r.layer.waveBuilds() == 1);
    CHECK (r.layer.gridBuilds() == 2);

    // the view range eases: stretched, no rebuild per frame
    auto longer = geom;
    for (int i = 1; i <= 8; ++i)
    {
        longer.setViewMs (geom.V * (1.0 + 0.05 * i));
        r.layer.setGeom (longer, true);
        paintOnce (r.layer, 2.0f);
    }
    CHECK (r.layer.waveBuilds() == 1);
    CHECK (r.layer.gridBuilds() == 2);
    // easing over: one rebuild of the wave and of the time axis
    r.layer.setGeom (longer, false);
    paintOnce (r.layer, 2.0f);
    paintOnce (r.layer, 2.0f);
    CHECK (r.layer.waveBuilds() == 2);
    CHECK (r.layer.gridBuilds() == 3);

    // the same geometry again: nothing
    r.layer.setGeom (longer, false);
    paintOnce (r.layer, 2.0f);
    CHECK (r.layer.waveBuilds() == 2);
    CHECK (r.layer.gridBuilds() == 3);

    // another scale: all rebuilt
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 3);
    CHECK (r.layer.gridBuilds() == 5);

    // another generation of the data: the wave only
    r.layer.setView (realView (factory ("Start 808").spec, 2));
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 4);
    CHECK (r.layer.gridBuilds() == 5);

    // another size: all
    r.layer.setGeom (stageGeom (picEnd (*view), 1100, 600), false);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 5);
    CHECK (r.layer.gridBuilds() == 7);

    // the legacy length changes nothing on the Toph stage (no end mark, no cut)
    r.layer.setLength (view->lenMs * 0.9);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 5);
    CHECK (r.layer.gridBuilds() == 7);

    // live: the core image instead of the glow, a full rebuild after
    r.layer.setLive (true);
    paintOnce (r.layer, 1.0f);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 6);
    r.layer.setLive (false);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 7);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 7);

    // no view: the wave images are freed, the grid stays
    r.layer.setView (nullptr);
    CHECK (r.layer.waveBytes() == 0);
    CHECK (r.layer.gridBytes() > 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_shake_changes_no_cache")
{
    Rig r;
    const auto view = realView (factory ("Start 808").spec, 1);
    r.layer.setGeom (stageGeom (picEnd (*view)), false);
    r.layer.setView (view);
    paintOnce (r.layer, 2.0f);
    const auto held = r.layer.bytesHeld(), grid = r.layer.gridBytes(), wave = r.layer.waveBytes();
    const auto global = bd::plugin::ui::cacheBytes();
    for (int i = 0; i < 20; ++i)
    {
        r.layer.setShake (static_cast<float> (i % 5) - 2.0f, static_cast<float> (i % 3) - 1.0f);
        paintOnce (r.layer, 2.0f);
    }
    CHECK (r.layer.bytesHeld() == held);
    CHECK (r.layer.gridBytes() == grid);
    CHECK (r.layer.waveBytes() == wave);
    CHECK (bd::plugin::ui::cacheBytes() == global);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_cache_bytes_and_destruction")
{
    const auto start = bd::plugin::ui::cacheBytes();
    const auto blown = realView (factory ("Blown Cone").spec, 3);   // the heaviest: heat overlay
    const auto bytesAt = [&] (float scale)
    {
        Rig r;
        r.layer.setGeom (stageGeom (picEnd (*blown)), false);
        r.layer.setView (blown);
        r.layer.setLength (blown->lenMs);
        paintOnce (r.layer, scale);
        const auto held = r.layer.bytesHeld();
        CHECK (bd::plugin::ui::cacheBytes() - start == held);   // everything goes through the counter
        std::printf ("ui_wave bytes at stage 1240x394 x%.0f (grid %zu, wave %zu): %.2f MB\n", static_cast<double> (scale), r.layer.gridBytes(),
                     r.layer.waveBytes(), static_cast<double> (held) / 1048576.0);
        return held;
    };
    constexpr std::size_t kLimit = 40u << 20;
    CHECK (bytesAt (2.0f) <= kLimit);   // 1280x800 @2 and 2560x1600 @1 (the editor scales the frame by 2): both are physical scale 2
    (void) bytesAt (4.0f);              // 2560x1600 @2: reported only
    CHECK (bd::plugin::ui::cacheBytes() == start);   // back to the start after the destruction
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_the_picture_is_played_uncut_and_easing_stretches")
{
    Rig r;
    const auto view = realView (factory ("Start 808").spec, 1);
    REQUIRE_FALSE (view->played.empty());
    const double endMs = picEnd (*view);
    auto geom = stageGeom (endMs);
    r.layer.setGeom (geom, false);
    r.layer.setView (view);

    // the whole played sound: the wave reaches its end (PLAN C6: the stage draws played)
    int x0 = 0;
    {
        auto img = blackTarget (1.0f);
        paintInto (r.layer, img, 1.0f);
        x0 = rightmostWaveX (img, 0, kStageH);
        CHECK (countWavePixels (img) > 500);
        CHECK (std::abs (static_cast<double> (x0) - geom.xOf (endMs)) <= 12.0);   // the glow ends a few px after the last sample
        CHECK (std::abs (r.layer.lastWaveXForTest() - geom.xOf (endMs)) <= 1.0);
    }
    // the legacy length does not cut the picture (drawn = heard)
    r.layer.setLength (view->lenMs / 2);
    {
        auto img = blackTarget (1.0f);
        paintInto (r.layer, img, 1.0f);
        CHECK (rightmostWaveX (img, 0, kStageH) == x0);
    }
    r.layer.setLength (0);

    // easing to a shorter view range (the wave gets wider on screen): the old image is stretched, so the end moves
    auto wider = geom;
    wider.setViewMs (endMs / 0.6);   // the end at 0.6 of the width instead of 0.9
    r.layer.setGeom (wider, true);
    {
        auto img = blackTarget (1.0f);
        paintInto (r.layer, img, 1.0f);
        const int x = rightmostWaveX (img, 0, kStageH);
        CHECK (r.layer.waveBuilds() == 1);
        CHECK (std::abs (static_cast<double> (x) - wider.xOf (endMs)) <= 14.0);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_last_pixel_is_the_end_of_the_release_on_the_axis")
{
    // The picture on the stage axis: StageView fits the axis to ts + r (no held stretch, owner v11c), WaveLayer draws played.
    // The last pixel of the wave is where the release ends on that axis (+-1 px), in both play styles.
    MotionGuard mg (true);
    for (const bool trigger : { false, true })
    {
        CAPTURE (trigger);
        Rig r;
        StageView stage (r.ctx);
        stage.setSize (kStageW, kStageH);
        auto spec = envSpec();
        spec.playStyle = trigger ? bd::PlayStyle::trigger : bd::PlayStyle::note;
        stage.setTrigger (trigger);
        stage.setCurves (spec);
        const auto view = realView (spec, 1);
        REQUIRE_FALSE (view->played.empty());
        const auto& g = stage.geom();
        const double relEnd = stage.picEndMs();
        CHECK (relEnd == 400.0 + 150.0);   // no held stretch in either style (owner v11c)
        CHECK (std::abs (view->playedEndMs - relEnd) < 2.0);   // the played sound ends where the release ends

        r.layer.setGeom (g, false);
        r.layer.setView (view);
        r.layer.setLive (true);   // the core stroke only: its pixels end where the line ends
        auto img = blackTarget (1.0f);
        paintInto (r.layer, img, 1.0f);
        const int x = rightmostWaveX (img, 0, kStageH);
        const double xe = g.xOf (relEnd);
        std::printf ("ui_wave end of release (%s): last wave pixel %d, release end on the axis %.2f, line end %.2f\n", trigger ? "trigger" : "note", x,
                     xe, r.layer.lastWaveXForTest());
        CHECK (std::abs (static_cast<double> (x) - xe) <= 1.0);
        CHECK (std::abs (r.layer.lastWaveXForTest() - xe) <= 1.0);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_toph_grid_hz_words_and_thin_line")
{
    // C9: a Hz word only when it is more than 11 px from the last one drawn, " Hz" on the top one.
    {
        Rig r;
        r.layer.setGeom (stageGeom (600.0), false);
        paintOnce (r.layer, 1.0f);
        const std::vector<double> all { 50, 100, 200, 500, 1000, 2000 };
        CHECK (r.layer.pitchLabelsForTest() == all);   // 1240 x 394: the pitch zone 195..334 has room for every word
    }
    {
        Rig r;
        r.layer.setSize (kStageW, 200);
        const auto g = stageGeom (600.0, kStageW, 200);
        r.layer.setGeom (g, false);
        auto img = blackTarget (1.0f, kStageW, 200);
        paintInto (r.layer, img, 1.0f);
        const auto& labs = r.layer.pitchLabelsForTest();
        REQUIRE_FALSE (labs.empty());
        CHECK (labs.size() < 6);
        CHECK (labs.front() == 50.0);
        for (std::size_t i = 1; i < labs.size(); ++i)
            CHECK (std::abs (std::round (g.yOfF (labs[i])) - std::round (g.yOfF (labs[i - 1]))) > 11.0);
    }
    // the line gets thinner with the px per ms: clamp (ppm / 0.8, 0.45, 1)
    CHECK (WaveLayer::thicknessOf (stageGeom (400.0)) == 1.0);       // 1156 px for 444 ms: 2.6 px per ms
    CHECK (WaveLayer::thicknessOf (stageGeom (2700.0)) == Catch::Approx (1156.0 / 3000.0 / 0.8));
    CHECK (WaveLayer::thicknessOf (stageGeom (3000.0 * 0.9 * 4)) == 0.45);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_bounds_without_data_draw_the_grid_only")
{
    Rig r;
    paintOnce (r.layer, 2.0f);   // no geometry yet: nothing, no crash
    CHECK (r.layer.bytesHeld() == 0);
    r.layer.setGeom (stageGeom (400), false);
    auto img = blackTarget (1.0f);
    paintInto (r.layer, img, 1.0f);
    CHECK (r.layer.gridBytes() > 0);
    CHECK (r.layer.waveBytes() == 0);
    CHECK (r.layer.waveBuilds() == 0);
    CHECK (countWavePixels (img) == 0);
    r.layer.setView (nullptr);
    paintOnce (r.layer, 1.0f);
    CHECK (r.layer.waveBuilds() == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_snapshots")
{
    Rig r;
    Stage stage (r.layer);
    const auto plain = realView (factory ("Start 808").spec, 1);
    const auto blown = realView (factory ("Blown Cone").spec, 2);
    REQUIRE_FALSE (blown->heatMs.empty());

    const auto shot = [&] (const std::shared_ptr<const bd::WaveView>& v, bool live, float scale, const char* name)
    {
        r.layer.setView (v);
        r.layer.setGeom (stageGeom (picEnd (*v)), false);
        r.layer.setLength (v->lenMs);
        r.layer.setLive (live);
        const auto f = renderToPng (stage, kStageW, kStageH, scale, name);
        CHECK (f.existsAsFile());
        // the scale of the on-screen renderer was taken from the Graphics (the wave image is that many px wider)
        CHECK (r.layer.waveBytes() > 0);
    };
    shot (plain, false, 1.0f, "ui_wave_808_x1");
    const auto bytes1 = r.layer.waveBytes();
    shot (plain, false, 2.0f, "ui_wave_808_x2");
    CHECK (r.layer.waveBytes() > 3 * bytes1);   // x2: about four times the pixels
    shot (blown, false, 2.0f, "ui_wave_blown_cone_x2");
    shot (blown, false, 1.0f, "ui_wave_blown_cone_x1");
    shot (blown, true, 2.0f, "ui_wave_blown_cone_live_x2");
    shot (plain, true, 2.0f, "ui_wave_808_live_x2");

    // the whole Toph stage as the editor stacks it: the wave under StageView (C9 review picture)
    {
        MotionGuard mg (true);
        StageView view (r.ctx);
        const auto spec = envSpec();
        view.setCurves (spec);
        const auto v = realView (spec, 3);
        view.setBounds (0, 0, kStageW, kStageH);
        stage.addAndMakeVisible (view);
        r.layer.setView (v);
        r.layer.setLive (false);
        r.layer.setGeom (view.geom(), false);
        for (const float scale : { 1.0f, 2.0f })
            CHECK (renderToPng (stage, kStageW, kStageH, scale, scale == 1.0f ? "ui_wave_stage_toph_x1" : "ui_wave_stage_toph_x2").existsAsFile());
        stage.removeChildComponent (&view);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_wave_timings")
{
    Rig r;
    const auto blown = realView (factory ("Blown Cone").spec, 2);
    const auto plain = realView (factory ("Start 808").spec, 1);
    auto target = blackTarget (2.0f);
    const auto time = [&] (const std::shared_ptr<const bd::WaveView>& v, const char* label)
    {
        r.layer.setView (v);
        auto geom = stageGeom (picEnd (*v));
        r.layer.setGeom (geom, false);
        r.layer.setLength (v->lenMs);
        paintInto (r.layer, target, 2.0f);   // warm

        int n = 0;
        const double cold = bestOf5 (
            [&] { geom.setViewMs (geom.V * (1.0 + 0.001 * static_cast<double> (++n))); r.layer.setGeom (geom, false); },
            [&] { paintInto (r.layer, target, 2.0f); });
        const double warm = bestOf5 ([] {}, [&] { paintInto (r.layer, target, 2.0f); });
        r.layer.setLive (true);
        paintInto (r.layer, target, 2.0f);
        const double live = bestOf5 (
            [&] { geom.setViewMs (geom.V * (1.0 + 0.001 * static_cast<double> (++n))); r.layer.setGeom (geom, false); },
            [&] { paintInto (r.layer, target, 2.0f); });
        r.layer.setLive (false);
        std::printf ("ui_wave timing %s at 1280x896 @2, best of 5: full rebuild + paint %.1f ms, warm paint %.2f ms, live rebuild + paint %.1f ms\n", label, cold, warm, live);
        CHECK (warm <= 8.0);
    };
    time (plain, "808");
    time (blown, "Blown Cone");
}
