// W6-B: the "sample" tab of the LAYERS panel (LayerSample). Logic without pixels (handles are driven through PicCanvas
// like a mouse); a PNG goes to build/ui-snapshots for human review. WAV bytes are built in memory, written to a temp file
// that the test deletes (no .wav in git).
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/sample.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/LayerSample.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/PicCanvas.h"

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

    std::shared_ptr<const bd::LayerSample> testSample()
    {
        std::vector<float> pcm (24000);
        for (std::size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = 0.6f * std::sin (0.07f * static_cast<float> (i)) * std::exp (-0.0004f * static_cast<float> (i));
        return bd::makeSample (48000, bd::f32ToB64 (pcm), "zz-knock.wav", bd::kMaxSampleFrames);
    }

    std::string wavBytes (int sr = 48000, int frames = 4800)
    {
        std::string b;
        auto u32 = [&b] (std::uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back (static_cast<char> ((v >> (8 * i)) & 0xff)); };
        auto u16 = [&b] (std::uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back (static_cast<char> ((v >> (8 * i)) & 0xff)); };
        b += "RIFF";
        u32 (static_cast<std::uint32_t> (36 + frames * 2));
        b += "WAVEfmt ";
        u32 (16);
        u16 (1);
        u16 (1);
        u32 (static_cast<std::uint32_t> (sr));
        u32 (static_cast<std::uint32_t> (sr * 2));
        u16 (2);
        u16 (16);
        b += "data";
        u32 (static_cast<std::uint32_t> (frames * 2));
        for (int i = 0; i < frames; ++i)
        {
            const double v = std::sin (0.2 * i) * std::exp (-i / 800.0) * 20000.0;
            u16 (static_cast<std::uint16_t> (static_cast<std::int16_t> (v)));
        }
        return b;
    }

    struct TempFile
    {
        juce::File dir, file;
        TempFile (const juce::String& name, const std::string& bytes)
        {
            dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("zz_W6B_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));
            dir.createDirectory();
            file = dir.getChildFile (name);
            file.replaceWithData (bytes.data(), bytes.size());
        }
        ~TempFile() { dir.deleteRecursively(); }
    };

    struct Queue
    {
        std::mutex m;
        std::vector<std::function<void()>> items;
        void push (std::function<void()> f) { std::lock_guard<std::mutex> l (m); items.push_back (std::move (f)); }
        int runAll()
        {
            std::vector<std::function<void()>> now;
            { std::lock_guard<std::mutex> l (m); now.swap (items); }
            for (auto& f : now)
                f();
            return static_cast<int> (now.size());
        }
    };

    // A handle of a canvas by id (the provider is asked fresh).
    PicHandle handleOf (PicCanvas& c, int id)
    {
        for (auto& h : c.handles())
            if (h.id == id)
                return h;
        FAIL ("no such handle");
        return {};
    }

    // A drag like a mouse: press on the handle, move by dx, release.
    void dragBy (PicCanvas& c, int id, float dx)
    {
        const auto h = handleOf (c, id);
        const juce::Point<float> p0 (h.x, h.y);
        c.press (p0);
        c.move ({ p0.x + dx * 0.5f, p0.y }, false);
        c.move ({ p0.x + dx, p0.y }, false);
        c.release();
    }

    // Words of a text without the units that keep their case.
    bool lowerExceptUnits (juce::String s)
    {
        for (const char* u : { "kHz", "Hz", "dB", "MB", "ms" })
            s = s.replace (u, "");
        return s == s.toLowerCase();
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_fits_382_by_content_height")
{
    Env env;
    env.proc->setLayerSample (testSample());
    LayerSample tab (env.ctx);
    CHECK (tab.getWidth() == 382);
    CHECK (tab.getHeight() == LayerSample::contentHeight());
    CHECK (LayerSample::contentHeight() <= 380);   // Panel.h: the content under the head is 382 x <= 380
    const auto all = tab.getLocalBounds();
    for (auto* c : { static_cast<juce::Component*> (&tab.loadButton()), static_cast<juce::Component*> (&tab.followRow()),
                     static_cast<juce::Component*> (&tab.wavePic()), static_cast<juce::Component*> (&tab.specPic()) })
    {
        CHECK (all.contains (c->getBounds()));
        CHECK (c->isVisible());
    }
    CHECK (tab.wavePic().getBottom() <= tab.specPic().getY());
    CHECK (tab.specPic().getBottom() <= LayerSample::contentHeight());
    // it paints (no sample and a sample) and leaves a picture for review
    auto png = renderToPng (tab, 382, LayerSample::contentHeight(), 2.0f, "ui_layersample_loaded");
    CHECK (png.existsAsFile());
    env.proc->clearLayerSample();
    tab.refresh();
    png = renderToPng (tab, 382, LayerSample::contentHeight(), 2.0f, "ui_layersample_empty");
    CHECK (png.existsAsFile());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_texts_are_lower_case")
{
    Env env;
    env.proc->setLayerSample (testSample());
    LayerSample tab (env.ctx);
    for (const auto& s : LayerSample::fixedTexts())
        CHECK (lowerExceptUnits (s));
    CHECK (lowerExceptUnits (tab.statusLine()));
    CHECK (tab.sampleLabel() == "zz-knock.wav");   // the file name is the owner's data: shown as it is
    CHECK (tab.lengthText() == "0.50 s");
    // the plates of the handles, with a cut on and off
    for (auto* c : { &tab.wavePic(), &tab.specPic() })
        for (auto& h : c->handles())
            CHECK (lowerExceptUnits (h.hint()));
    setPlain (*env.proc, "sampleHp", 120.0);
    setPlain (*env.proc, "sampleLp", 8000.0);
    for (auto& h : tab.specPic().handles())
        CHECK (lowerExceptUnits (h.hint()));
    // the labels of the buttons
    CHECK (lowerExceptUnits (tab.followRow().blurbShown()));
    env.proc->clearLayerSample();
    tab.refresh();
    CHECK (tab.sampleLabel() == "no sample");
    CHECK (tab.lengthText().isEmpty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_low_cut_drag_is_one_step")
{
    Env env;
    env.proc->setLayerSample (testSample());
    LayerSample tab (env.ctx);
    REQUIRE (getPlain (*env.proc, "sampleHp") == Approx (20.0));
    CHECK_FALSE (tab.lowCutOn());

    dragBy (tab.specPic(), LayerSample::kLowCutId, 120.0f);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    const double hp = getPlain (*env.proc, "sampleHp");
    CHECK (hp > 100.0);
    CHECK (hp < 5000.0);
    CHECK (tab.lowCutOn());
    CHECK (getPlain (*env.proc, "sampleLp") == Approx (20000.0));   // the other cut did not move
    CHECK (getPlain (*env.proc, "sampleOffset") == Approx (0.0));

    // far left = off again, one more step
    dragBy (tab.specPic(), LayerSample::kLowCutId, -400.0f);
    CHECK (env.begins == 2);
    CHECK (env.ends == 2);
    CHECK (getPlain (*env.proc, "sampleHp") == Approx (20.0));
    CHECK_FALSE (tab.lowCutOn());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_high_cut_drag_is_one_step")
{
    Env env;
    env.proc->setLayerSample (testSample());
    LayerSample tab (env.ctx);
    CHECK_FALSE (tab.highCutOn());

    dragBy (tab.specPic(), LayerSample::kHighCutId, -150.0f);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    const double lp = getPlain (*env.proc, "sampleLp");
    CHECK (lp >= 200.0);
    CHECK (lp < 19500.0);
    CHECK (tab.highCutOn());
    CHECK (getPlain (*env.proc, "sampleHp") == Approx (20.0));

    // a double click on the node: off, then on at the default
    const auto h = handleOf (tab.specPic(), LayerSample::kHighCutId);
    tab.specPic().doubleClick ({ h.x, h.y });
    CHECK (env.begins == 2);
    CHECK (env.ends == 2);
    CHECK (getPlain (*env.proc, "sampleLp") == Approx (20000.0));
    const auto h2 = handleOf (tab.specPic(), LayerSample::kHighCutId);
    tab.specPic().doubleClick ({ h2.x, h2.y });
    CHECK (env.begins == 3);
    CHECK (getPlain (*env.proc, "sampleLp") == Approx (8000.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_esc_puts_the_cut_back")
{
    Env env;
    env.proc->setLayerSample (testSample());
    setPlain (*env.proc, "sampleHp", 200.0);
    LayerSample tab (env.ctx);
    const auto h = handleOf (tab.specPic(), LayerSample::kLowCutId);
    tab.specPic().press ({ h.x, h.y });
    tab.specPic().move ({ h.x + 60.0f, h.y }, false);
    CHECK (getPlain (*env.proc, "sampleHp") > 300.0);
    CHECK (tab.specPic().cancelGesture());
    CHECK (getPlain (*env.proc, "sampleHp") == Approx (200.0));
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_offset_drag_arrows_and_reset_are_one_step_each")
{
    Env env;
    env.proc->setLayerSample (testSample());
    LayerSample tab (env.ctx);
    CHECK (tab.offsetMs() == Approx (0.0));

    // a press on an empty place moves the main handle (relative) and does not jump
    tab.wavePic().press ({ 200.0f, 40.0f });
    tab.wavePic().move ({ 230.0f, 40.0f }, false);
    tab.wavePic().move ({ 260.0f, 40.0f }, false);
    tab.wavePic().release();
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    const double off = getPlain (*env.proc, "sampleOffset");
    CHECK (off > 0.0);
    CHECK (off <= 20.0);
    CHECK (getPlain (*env.proc, "sampleHp") == Approx (20.0));

    // the arrows: 0.5 ms, with Shift 0.1 ms, one step each
    CHECK (tab.wavePic().arrow (1, 0, false));
    CHECK (getPlain (*env.proc, "sampleOffset") == Approx (off + 0.5).margin (0.051));
    CHECK (env.begins == 2);
    CHECK (tab.wavePic().arrow (-1, 0, true));
    CHECK (getPlain (*env.proc, "sampleOffset") == Approx (off + 0.4).margin (0.051));
    CHECK (env.begins == 3);
    CHECK (env.ends == 3);

    // a double click = 0
    const auto h = handleOf (tab.wavePic(), LayerSample::kOffsetId);
    tab.wavePic().doubleClick ({ h.x, h.y });
    CHECK (getPlain (*env.proc, "sampleOffset") == Approx (0.0));
    CHECK (env.begins == 4);
    CHECK (env.ends == 4);

    // far to the right stops at 20 ms
    tab.wavePic().press ({ 10.0f, 40.0f });
    for (int i = 1; i <= 40; ++i)
        tab.wavePic().move ({ 10.0f + 20.0f * static_cast<float> (i), 40.0f }, false);
    tab.wavePic().release();
    CHECK (getPlain (*env.proc, "sampleOffset") == Approx (20.0));
    CHECK (env.begins == 5);
    CHECK (env.ends == 5);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_follow_row_is_one_step")
{
    Env env;
    LayerSample tab (env.ctx);
    CHECK_FALSE (tab.followsKey());
    CHECK (tab.followRow().selected() == 0);
    tab.followRow().click (1);
    CHECK (tab.followsKey());
    CHECK (getPlain (*env.proc, "hitFollow") == Approx (1.0));
    CHECK (tab.followRow().selected() == 1);
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    tab.followRow().click (0);
    CHECK_FALSE (tab.followsKey());
    CHECK (env.begins == 2);
    // the host (a preset, automation) changes it: the row follows
    setPlain (*env.proc, "hitFollow", 1.0);
    CHECK (tab.followRow().selected() == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_load_turns_the_track_on_in_one_step")
{
    Env env;
    TempFile t ("02-knock.wav", wavBytes());
    LayerSample tab (env.ctx);
    REQUIRE (getPlain (*env.proc, "mixSampleOn") == Approx (0.0));
    const double hitSource = getPlain (*env.proc, "hitSource");
    CHECK_FALSE (tab.hasSample());
    CHECK (tab.sampleLabel() == "no sample");

    Queue q;
    tab.loader().setPostForTest ([&q] (std::function<void()> f) { q.push (std::move (f)); });
    tab.loadFile (t.file);
    REQUIRE (tab.loader().waitWorkerForTest());
    CHECK (env.begins == 0);   // nothing is applied before the result reaches the message thread
    CHECK (q.runAll() == 1);

    CHECK (tab.hasSample());
    CHECK (env.proc->layerSample() != nullptr);
    CHECK (getPlain (*env.proc, "mixSampleOn") == Approx (1.0));
    CHECK (tab.trackOn());
    CHECK (getPlain (*env.proc, "hitSource") == Approx (hitSource));   // the old hit source is not touched
    CHECK (env.begins == 1);   // the sample and the switch: one history step
    CHECK (env.ends == 1);
    CHECK (tab.sampleLabel() == "02-knock.wav");
    CHECK (tab.lengthText() == "0.10 s");
    CHECK (tab.loader().message().isEmpty());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layersample_load_keeps_a_track_that_is_on_and_a_bad_file_changes_nothing")
{
    Env env;
    setPlain (*env.proc, "mixSampleOn", 1.0);
    setPlain (*env.proc, "mixSampleDb", -3.0);
    LayerSample tab (env.ctx);
    Queue q;
    tab.loader().setPostForTest ([&q] (std::function<void()> f) { q.push (std::move (f)); });

    TempFile good ("a.wav", wavBytes());
    tab.loadFile (good.file);
    REQUIRE (tab.loader().waitWorkerForTest());
    q.runAll();
    CHECK (getPlain (*env.proc, "mixSampleOn") == Approx (1.0));
    CHECK (getPlain (*env.proc, "mixSampleDb") == Approx (-3.0));
    const auto kept = env.proc->layerSample();
    const int steps = env.begins;

    TempFile bad ("b.wav", "not a wav");
    tab.loadFile (bad.file);
    REQUIRE (tab.loader().waitWorkerForTest());
    q.runAll();
    CHECK (env.proc->layerSample() == kept);
    CHECK (env.begins == steps);
    CHECK (tab.loader().message().isNotEmpty());
    CHECK (tab.statusLine() == tab.loader().message());
    CHECK (lowerExceptUnits (tab.statusLine()));
}

TEST_CASE ("ui_layersample_maths")
{
    // the wave axis: 80 ms over 382 px
    CHECK (LayerSample::xOfMs (0.0) == Approx (0.0));
    CHECK (LayerSample::xOfMs (80.0) == Approx (382.0));
    CHECK (LayerSample::msOfX (LayerSample::xOfMs (12.5)) == Approx (12.5));
    // the spectrum axis: 20 Hz .. 20 kHz
    CHECK (LayerSample::xOfHz (20.0) == Approx (0.0).margin (1e-9));
    CHECK (LayerSample::xOfHz (20000.0) == Approx (382.0));
    CHECK (LayerSample::hzOfX (LayerSample::xOfHz (440.0)) == Approx (440.0));
    // the cuts: the edge = off
    CHECK (LayerSample::lowCutOfX (5.0) == Approx (20.0));
    CHECK (LayerSample::lowCutOfX (LayerSample::xOfHz (300.0)) == Approx (300.0).margin (1.0));
    CHECK (LayerSample::highCutOfX (380.0) == Approx (20000.0));
    CHECK (LayerSample::highCutOfX (LayerSample::xOfHz (4000.0)) == Approx (4000.0).margin (1.0));
    // 12 dB / oct, -3 dB at the corner, off = 0 dB
    CHECK (LayerSample::cutDb (20.0, 20000.0, 1000.0) == Approx (0.0).margin (1e-9));
    CHECK (LayerSample::cutDb (200.0, 20000.0, 200.0) == Approx (-3.01).margin (0.02));
    CHECK (LayerSample::cutDb (200.0, 20000.0, 50.0) < -20.0);
    CHECK (LayerSample::cutDb (20.0, 2000.0, 2000.0) == Approx (-3.01).margin (0.02));
    CHECK (LayerSample::cutDb (20.0, 2000.0, 8000.0) < -20.0);
    // the spectrum of a sine peaks at its frequency, loudest = -3 dB
    std::vector<float> pcm (8192);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<float> (std::sin (2.0 * 3.14159265358979 * 1000.0 * static_cast<double> (i) / 48000.0));
    const auto sp = LayerSample::spectrumDb (pcm);
    int best = 0;
    for (int i = 0; i < LayerSample::kPoints; ++i)
        if (sp[static_cast<std::size_t> (i)] > sp[static_cast<std::size_t> (best)])
            best = i;
    CHECK (sp[static_cast<std::size_t> (best)] == Approx (-3.0).margin (1e-3));
    CHECK (LayerSample::hzOfX (LayerSample::xOfHz (20.0 * std::pow (1000.0, best / 160.0))) == Approx (1000.0).margin (100.0));
    // silence and nothing: the floor
    CHECK (LayerSample::spectrumDb ({})[10] == Approx (-90.0));
    CHECK (LayerSample::spectrumDb (std::vector<float> (4096, 0.0f))[10] == Approx (-90.0));
}
