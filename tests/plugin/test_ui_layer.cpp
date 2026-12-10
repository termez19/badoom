// The LAYERS panel (tabs tick / sample / noise, PLAN v3.1 section 1) and the SampleLoader. Logic without pixels; PNGs of the
// panel go to build/ui-snapshots for human review. WAV bytes are built here in memory and written to a temp file that the test deletes (no .wav in git).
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
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/SampleLoader.h"
#include "plugin/ui/Theme.h"

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif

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

    // 16-bit PCM mono WAV, a decaying sine.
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

    // A temp file the test removes. `name` makes the file name (the sample takes it).
    struct TempFile
    {
        juce::File dir, file;
        TempFile (const juce::String& name, const std::string& bytes)
        {
            dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("zz_B3G_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));
            dir.createDirectory();
            file = dir.getChildFile (name);
            file.replaceWithData (bytes.data(), bytes.size());
        }
        ~TempFile() { dir.deleteRecursively(); }
    };

    // The result of a load waits here until the test runs it (a stand-in for the message loop).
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

    void useQueue (SampleLoader& l, Queue& q)
    {
        l.setPostForTest ([&q] (std::function<void()> f) { q.push (std::move (f)); });
    }

    // The runner has no dispatch loop of its own and JUCE modal loops are off, so on the Mac the main run loop is run
    // by hand (JUCE posts callAsync there). Elsewhere nothing is pumped and the tests of the real loop are skipped.
    constexpr bool kCanPump = JUCE_MAC != 0;

    void pump ([[maybe_unused]] int ms)
    {
#if JUCE_MAC
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, static_cast<double> (ms) / 1000.0, false);
#endif
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_iswav_by_extension_and_existence")
{
    TempFile a ("kick.WAV", "x"), b ("kick.txt", "x");
    CHECK (SampleLoader::isWav (a.file));
    CHECK_FALSE (SampleLoader::isWav (b.file));
    CHECK_FALSE (SampleLoader::isWav (a.dir.getChildFile ("none.wav")));
    CHECK_FALSE (SampleLoader::isWav (a.dir));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_valid_wav_sets_sample_and_source")
{
    Env env;
    TempFile t ("02-knock.wav", wavBytes());
    int edits = 0, changed = 0;
    {
        SampleLoader loader (*env.proc);
        loader.beginEdit = [&] { ++edits; };
        loader.endEdit = [&] { ++edits; };
        loader.onChanged = [&] { ++changed; };
        Queue q;
        useQueue (loader, q);
        const auto ver = env.proc->curvesVersion();

        loader.load (t.file);
        CHECK (loader.busy());
        REQUIRE (loader.waitWorkerForTest());
        CHECK (env.proc->layerSample() == nullptr);   // nothing before the message thread runs the result
        CHECK (q.runAll() == 1);

        const auto s = env.proc->layerSample();
        REQUIRE (s != nullptr);
        CHECK (s->name == "02-knock.wav");
        CHECK_FALSE (s->pcm.empty());
        CHECK (getPlain (*env.proc, "hitSource") == Approx (2.0));
        CHECK (env.proc->curvesVersion() > ver);
        CHECK_FALSE (loader.busy());
        CHECK (loader.message().isEmpty());
        CHECK (edits == 2);
        CHECK (changed >= 1);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_keeps_click_source_when_it_was_not_off")
{
    Env env;
    setPlain (*env.proc, "hitSource", 1.0);
    TempFile t ("a.wav", wavBytes());
    SampleLoader loader (*env.proc);
    Queue q;
    useQueue (loader, q);
    loader.load (t.file);
    REQUIRE (loader.waitWorkerForTest());
    q.runAll();
    CHECK (env.proc->layerSample() != nullptr);
    CHECK (getPlain (*env.proc, "hitSource") == Approx (1.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_real_message_loop")
{
    if (! kCanPump)
        SKIP ("no run loop to pump");
    Env env;
    TempFile t ("loop.wav", wavBytes());
    SampleLoader loader (*env.proc);
    loader.load (t.file);
    for (int i = 0; i < 200 && loader.busy(); ++i)
        pump (10);
    CHECK_FALSE (loader.busy());
    REQUIRE (env.proc->layerSample() != nullptr);
    CHECK (getPlain (*env.proc, "hitSource") == Approx (2.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_errors_change_nothing")
{
    Env env;
    SampleLoader loader (*env.proc);
    Queue q;
    useQueue (loader, q);
    const auto before = stateBytes (*env.proc);

    SECTION ("not a wav")
    {
        TempFile t ("junk.wav", "this is not a wav file at all");
        loader.load (t.file);
        REQUIRE (loader.waitWorkerForTest());
        q.runAll();
        CHECK (loader.messageIsError());
        CHECK (loader.message().endsWith ("nothing changed"));
    }
    SECTION ("empty file")
    {
        TempFile t ("empty.wav", "");
        loader.load (t.file);
        REQUIRE (loader.waitWorkerForTest());
        q.runAll();
        CHECK (loader.messageIsError());
    }
    SECTION ("a file that is not there")
    {
        TempFile t ("x.wav", "x");
        auto gone = t.dir.getChildFile ("gone.wav");
        loader.load (gone);
        REQUIRE (loader.waitWorkerForTest());
        q.runAll();
        CHECK (loader.messageIsError());
        CHECK (loader.message().containsIgnoreCase ("find"));
    }
    SECTION ("over 64 MB is refused before reading")
    {
        TempFile t ("big.wav", "x");
        {
            juce::FileOutputStream out (t.file);
            REQUIRE (out.openedOk());
            out.setPosition (SampleLoader::kMaxBytes);   // a sparse file: one byte more than the limit
            out.writeByte (1);
        }
        REQUIRE (t.file.getSize() > SampleLoader::kMaxBytes);
        loader.load (t.file);
        REQUIRE (loader.waitWorkerForTest());
        q.runAll();
        CHECK (loader.messageIsError());
        CHECK (loader.message().containsIgnoreCase ("64 MB"));
    }

    CHECK (env.proc->layerSample() == nullptr);
    CHECK (getPlain (*env.proc, "hitSource") == Approx (0.0));
    CHECK (stateBytes (*env.proc) == before);
    CHECK_FALSE (loader.busy());

    // a good load afterwards clears the line
    TempFile ok ("ok.wav", wavBytes());
    loader.load (ok.file);
    REQUIRE (loader.waitWorkerForTest());
    q.runAll();
    CHECK (loader.message().isEmpty());
    CHECK (env.proc->layerSample() != nullptr);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_the_last_load_wins")
{
    Env env;
    TempFile a ("first.wav", wavBytes (48000, 4800)), b ("second.wav", wavBytes (44100, 3000));
    SampleLoader loader (*env.proc);
    Queue q;
    useQueue (loader, q);
    loader.load (a.file);
    loader.load (b.file);
    REQUIRE (loader.waitWorkerForTest());
    q.runAll();
    REQUIRE (env.proc->layerSample() != nullptr);
    CHECK (env.proc->layerSample()->name == "second.wav");
    CHECK_FALSE (loader.busy());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_loader_destroyed_mid_load_is_quiet")
{
    Env env;
    TempFile t ("late.wav", wavBytes (48000, 100000));
    Queue q;
    int changed = 0;
    {
        SampleLoader loader (*env.proc);
        loader.onChanged = [&] { ++changed; };
        useQueue (loader, q);
        loader.load (t.file);
        // destroyed at once: the worker may be anywhere in its job
    }
    q.runAll();   // a result that was posted before the destructor finds nobody
    CHECK (env.proc->layerSample() == nullptr);
    CHECK (getPlain (*env.proc, "hitSource") == Approx (0.0));
    CHECK (changed == 0);

    // the same through the real message loop
    {
        SampleLoader loader (*env.proc);
        loader.load (t.file);
    }
    pump (150);
    CHECK (env.proc->layerSample() == nullptr);
}

// ---- the panel: tabs, tick, the built-in tabs ------------------------------------------------------------------------------------

namespace
{
    const PicHandle* findHandle (const std::vector<PicHandle>& hs, int id)
    {
        for (const auto& h : hs)
            if (h.id == id)
                return &h;
        return nullptr;
    }

    constexpr const char* kTickIds[8] = { "clickNoise", "clickBlip", "clickDecay", "clickTone", "clickPitch", "hitOffset", "hitHp", "hitLp" };

    std::array<double, 8> tickValues (bd::plugin::Processor& p)
    {
        std::array<double, 8> v {};
        for (size_t i = 0; i < v.size(); ++i)
            v[i] = getPlain (p, kTickIds[i]);
        return v;
    }

    // Which of the eight tick parameters moved between two readings, as a bit mask (bit i = kTickIds[i]).
    int movedBits (const std::array<double, 8>& a, const std::array<double, 8>& b)
    {
        int m = 0;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::abs (a[i] - b[i]) > 1e-9)
                m |= 1 << i;
        return m;
    }

    constexpr int bit (int i) { return 1 << i; }
    enum { kNoise = 0, kBlip, kDecay, kTone, kPitch, kOffset, kHp, kLp };

    // A drag of a handle on a canvas: press on it, two moves, release. Returns the position of the handle before.
    juce::Point<float> dragHandle (PicCanvas& pic, int id, float dx, float dy)
    {
        const auto hs = pic.handles();
        const auto* h = findHandle (hs, id);
        REQUIRE (h != nullptr);
        const juce::Point<float> at (h->x, h->y);
        REQUIRE (pic.pickId (at) == id);
        pic.press (at);
        pic.move (at + juce::Point<float> (dx * 0.5f, dy * 0.5f), false);
        pic.move (at + juce::Point<float> (dx, dy), false);
        pic.release();
        return at;
    }

    bool lowerText (const juce::String& s)
    {
        const auto t = s.replace ("Hz", "hz").replace ("dB", "db").replace ("MB", "mb");   // units as they are
        return t == t.toLowerCase();
    }
}

static_assert (PanelLayer::laneOf (PanelLayer::tick) == MixStrip::tick && PanelLayer::laneOf (PanelLayer::sample) == MixStrip::sample
               && PanelLayer::laneOf (PanelLayer::noise) == MixStrip::noise);

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_tabs_switch_and_select_tab_takes_a_lane_of_mix")
{
    Env env;
    PanelLayer panel (env.ctx);
    const auto size = panel.getBounds();

    // it opens on tick: only that tab is shown, the tab bar says so
    CHECK (panel.tab() == PanelLayer::tick);
    CHECK (panel.tickTab().isVisible());
    CHECK_FALSE (panel.sampleTab().isVisible());
    CHECK_FALSE (panel.noiseTab().isVisible());
    CHECK (panel.tabs().current() == 0);
    CHECK (juce::String (LayerTabs::name (0)) == "tick");
    CHECK (juce::String (LayerTabs::name (1)) == "sample");
    CHECK (juce::String (LayerTabs::name (2)) == "noise");

    // a tap on a tab (the real mouse path: the tab bar finds the tab by its bounds)
    for (int i : { 1, 2, 0, 2 })
    {
        const auto at = panel.tabs().tabBounds (i).getPosition() + juce::Point<int> (3, 3);
        REQUIRE (panel.tabs().indexAt (at) == i);
        REQUIRE_FALSE (panel.tabs().onPip (at));
        panel.tabs().click (panel.tabs().indexAt (at));
        CHECK (static_cast<int> (panel.tab()) == i);
        CHECK (panel.tabs().current() == i);
        CHECK (panel.tickTab().isVisible() == (i == 0));
        CHECK (panel.sampleTab().isVisible() == (i == 1));
        CHECK (panel.noiseTab().isVisible() == (i == 2));
    }

    // selectTab(lane): the lanes of MIX 1 tick, 2 sample, 3 noise; body and sub have no tab and change nothing
    CHECK (panel.selectTab (MixStrip::tick));
    CHECK (panel.tab() == PanelLayer::tick);
    CHECK (panel.selectTab (MixStrip::sample));
    CHECK (panel.tab() == PanelLayer::sample);
    CHECK (panel.selectTab (MixStrip::noise));
    CHECK (panel.tab() == PanelLayer::noise);
    CHECK_FALSE (panel.selectTab (MixStrip::body));
    CHECK_FALSE (panel.selectTab (MixStrip::sub));
    CHECK_FALSE (panel.selectTab (-1));
    CHECK_FALSE (panel.selectTab (9));
    CHECK (panel.tab() == PanelLayer::noise);
    CHECK (panel.selectTab (1));
    CHECK (panel.tab() == PanelLayer::tick);

    // the panel never changes its size, and switching the tab writes no parameter and makes no history step
    CHECK (panel.getBounds() == size);
    CHECK (env.begins == 0);
    CHECK (env.ends == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_pip_switches_the_lane_in_mix_in_one_step")
{
    Env env;
    PanelLayer panel (env.ctx);
    const char* onIds[3] = { "mixHitOn", "mixSampleOn", "mixNoiseOn" };
    const char* dbIds[3] = { "mixHitDb", "mixSampleDb", "mixNoiseDb" };
    for (int i = 0; i < 3; ++i)
    {
        INFO (onIds[i]);
        setPlain (*env.proc, onIds[i], 0.0);
        panel.refresh();
        CHECK_FALSE (panel.tabs().isOn (i));
        const auto at = panel.tabs().pipBounds (i).getCentre();
        REQUIRE (panel.tabs().indexAt (at) == i);
        CHECK (panel.tabs().onPip (at));

        const int b = env.begins, e = env.ends;
        const auto tab = panel.tab();
        panel.tabs().clickPip (i);
        CHECK (getPlain (*env.proc, onIds[i]) == Approx (1.0));
        CHECK (panel.tabs().isOn (i));
        CHECK (env.begins == b + 1);
        CHECK (env.ends == e + 1);
        CHECK (panel.tab() == tab);   // the pip does not change the tab

        panel.tabs().clickPip (i);
        CHECK (getPlain (*env.proc, onIds[i]) == Approx (0.0));
        CHECK_FALSE (panel.tabs().isOn (i));
        CHECK (env.begins == b + 2);

        // a lane at -60 dB comes back at its default level when it is turned on (like the tap on its glyph in MIX)
        setPlain (*env.proc, dbIds[i], -60.0);
        panel.tabs().clickPip (i);
        CHECK (getPlain (*env.proc, onIds[i]) == Approx (1.0));
        CHECK (getPlain (*env.proc, dbIds[i]) > -60.0);
        CHECK (env.begins == b + 3);
        CHECK (env.begins == env.ends);
    }

    // the pips follow a change made outside
    setPlain (*env.proc, "mixNoiseOn", 0.0);
    panel.refresh();
    CHECK_FALSE (panel.tabs().isOn (2));
    CHECK (panel.tabs().isOn (0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_tick_slices_change_only_their_own_parameters")
{
    Env env;
    PanelLayer panel (env.ctx);
    auto& t = panel.tickTab();
    using T = LayerTick;
    setPlain (*env.proc, "mixHitOn", 1.0);

    // defaults: the nodes are where the maths puts them
    CHECK (t.toneHz() == Approx (4000.0));
    CHECK (t.pitchHz() == Approx (1500.0));
    CHECK (t.tonePos().x == Approx (LayerNoise::xOfHz (4000.0)));
    CHECK (t.tonePos().y == Approx (LayerNoise::yOfDb (T::dbOf (0.5))));
    CHECK (t.pitchPos().x == Approx (LayerNoise::xOfHz (1500.0)));
    CHECK_FALSE (t.lowCutOn());
    CHECK_FALSE (t.highCutOn());

    struct Case
    {
        const char* what;
        bool spectrum;
        int id;
        float dx, dy;
        int moved;
    };
    const Case cases[] = {
        { "tone node: tone and hiss", true, T::kToneId, 30.0f, -10.0f, bit (kTone) | bit (kNoise) },
        { "pitch node: pitch and blip", true, T::kPitchId, 20.0f, -8.0f, bit (kPitch) | bit (kBlip) },
        { "low cut node: only hitHp", true, T::kLowCutId, 60.0f, 0.0f, bit (kHp) },
        { "high cut node: only hitLp", true, T::kHighCutId, -80.0f, 0.0f, bit (kLp) },
        { "start handle: only hitOffset", false, T::kOffsetId, 30.0f, 0.0f, bit (kOffset) },
        { "decay handle: only clickDecay", false, T::kDecayId, 30.0f, 0.0f, bit (kDecay) },
    };
    for (const auto& c : cases)
    {
        INFO (c.what);
        const auto before = tickValues (*env.proc);
        const int b = env.begins, e = env.ends;
        dragHandle (c.spectrum ? t.spectrum() : t.timeline(), c.id, c.dx, c.dy);
        const auto after = tickValues (*env.proc);
        CHECK (movedBits (before, after) == c.moved);
        CHECK (env.begins == b + 1);   // one drag = one history step
        CHECK (env.ends == e + 1);
    }

    // the directions: right = higher / later, up = louder
    CHECK (getPlain (*env.proc, "clickTone") > 4000.0);
    CHECK (getPlain (*env.proc, "clickNoise") > 0.5);
    CHECK (getPlain (*env.proc, "clickPitch") > 1500.0);
    CHECK (getPlain (*env.proc, "clickBlip") > 0.5);
    CHECK (t.lowCutOn());
    CHECK (t.highCutOn());
    CHECK (getPlain (*env.proc, "hitHp") == Approx (T::kWidth > 0 ? LayerSample::lowCutOfX (65.0) : 0.0).margin (2.0));
    CHECK (getPlain (*env.proc, "hitOffset") == Approx (std::floor (T::msOfX (30.0) * 10.0 + 0.5) / 10.0).margin (0.11));
    CHECK (getPlain (*env.proc, "clickDecay") > 6.0);
    CHECK (env.begins == env.ends);

    // the values are as the host sees them: nothing outside the parameter ranges
    CHECK (getPlain (*env.proc, "hitHp") >= 20.0);
    CHECK (getPlain (*env.proc, "hitLp") <= 20000.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_tick_gestures_escape_double_click_and_arrows")
{
    Env env;
    PanelLayer panel (env.ctx);
    auto& t = panel.tickTab();
    using T = LayerTick;

    // Esc during a drag puts both parameters of the node back
    {
        const auto before = tickValues (*env.proc);
        const auto hs = t.spectrum().handles();
        const auto* n = findHandle (hs, T::kToneId);
        REQUIRE (n != nullptr);
        const juce::Point<float> at (n->x, n->y);
        t.spectrum().press (at);
        t.spectrum().move (at + juce::Point<float> (25.0f, -12.0f), false);
        CHECK (movedBits (before, tickValues (*env.proc)) == (bit (kTone) | bit (kNoise)));
        CHECK (t.spectrum().cancelGesture());
        CHECK (tickValues (*env.proc) == before);
    }

    // a double-click on a node puts its two defaults back in one step
    setPlain (*env.proc, "clickTone", 1800.0);
    setPlain (*env.proc, "clickNoise", 0.9);
    {
        const int b = env.begins;
        const auto hs = t.spectrum().handles();
        const auto* n = findHandle (hs, T::kToneId);
        REQUIRE (n != nullptr);
        t.spectrum().doubleClick ({ n->x, n->y });
        CHECK (getPlain (*env.proc, "clickTone") == Approx (4000.0));
        CHECK (getPlain (*env.proc, "clickNoise") == Approx (0.5));
        CHECK (env.begins == b + 1);
    }

    // the arrows go to the node last hovered or pressed (else the main one): up / down = hiss, left / right = tone
    {
        const int b = env.begins;
        const double tone = getPlain (*env.proc, "clickTone");
        CHECK (t.spectrum().arrow (1, 0, false));
        CHECK (getPlain (*env.proc, "clickTone") > tone);
        CHECK (t.spectrum().arrow (0, 1, false));
        CHECK (getPlain (*env.proc, "clickNoise") == Approx (0.55));
        CHECK (env.begins == b + 2);   // one complete edit per key
    }

    // the time handles: the start moves by 0.5 ms (Shift 0.1 ms) per arrow, never below 0
    {
        auto& pic = t.timeline();
        pic.setHover ({ 0.0f, 33.0f });
        CHECK (pic.arrow (1, 0, false));
        CHECK (getPlain (*env.proc, "hitOffset") == Approx (0.5));
        CHECK (pic.arrow (1, 0, true));
        CHECK (getPlain (*env.proc, "hitOffset") == Approx (0.6));
        for (int i = 0; i < 4; ++i)
            pic.arrow (-1, 0, false);
        CHECK (getPlain (*env.proc, "hitOffset") == Approx (0.0));
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_tick_word_sets_set_five_parameters_in_one_step")
{
    Env env;
    PanelLayer panel (env.ctx);
    auto& t = panel.tickTab();
    using T = LayerTick;
    auto& words = t.words();
    CHECK (words.count() == T::kWordCount + 1);   // thin knock snap beep, custom
    setPlain (*env.proc, "hitOffset", 2.5);
    setPlain (*env.proc, "hitHp", 300.0);

    for (int i = 0; i < T::kWordCount; ++i)
    {
        INFO ("word " << i);
        const auto& w = T::word (i);
        const int b = env.begins, e = env.ends;
        words.click (i);
        CHECK (getPlain (*env.proc, "clickNoise") == Approx (w.noise));
        CHECK (getPlain (*env.proc, "clickBlip") == Approx (w.blip));
        CHECK (getPlain (*env.proc, "clickDecay") == Approx (w.decay));
        CHECK (getPlain (*env.proc, "clickTone") == Approx (w.tone));
        CHECK (getPlain (*env.proc, "clickPitch") == Approx (w.pitch));
        CHECK (env.begins == b + 1);
        CHECK (env.ends == e + 1);
        CHECK (t.wordIndex() == i);
        for (int k = 0; k <= T::kWordCount; ++k)
            CHECK (words.isOn (k) == (k == i));
        // what a word does not own stays
        CHECK (getPlain (*env.proc, "hitOffset") == Approx (2.5));
        CHECK (getPlain (*env.proc, "hitHp") == Approx (300.0));
    }

    // a tweak lights "custom"; a click on it sets nothing
    setPlain (*env.proc, "clickTone", 1234.0);
    t.refresh();
    CHECK (t.wordIndex() == T::kWordCount);
    CHECK (words.isOn (T::kWordCount));
    const int b = env.begins;
    words.click (T::kWordCount);
    CHECK (env.begins == b);
    CHECK (getPlain (*env.proc, "clickTone") == Approx (1234.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_tick_maths_and_ranges")
{
    using T = LayerTick;
    // the height of a level and back: 0 is below the floor (off), 1 is 0 dB
    CHECK (T::dbOf (0.0) == Approx (-48.0));
    CHECK (T::dbOf (1.0) == Approx (0.0));
    CHECK (T::vOf (-48.0) == Approx (0.0));
    CHECK (T::vOf (0.0) == Approx (1.0));
    CHECK (T::vOf (-36.0) == Approx (0.0));
    CHECK (T::vOf (-60.0) == Approx (0.0));
    CHECK (T::vOf (5.0) == Approx (1.0));
    for (double v : { 0.01, 0.1, 0.25, 0.5, 0.9, 1.0 })
        CHECK (T::vOf (T::dbOf (v)) == Approx (v).margin (1e-9));
    // the time axis: linear 0 .. 60 ms over the picture
    CHECK (T::xOfMs (0.0) == Approx (0.0));
    CHECK (T::xOfMs (60.0) == Approx (382.0));
    CHECK (T::msOfX (T::xOfMs (13.7)) == Approx (13.7));
    // the hump peaks at its tone
    CHECK (T::responseDb (4000.0, 4000.0) == Approx (0.0).margin (1e-6));
    CHECK (T::responseDb (4000.0, 400.0) < -10.0);
    // the words match their own values and nothing near the others
    for (int i = 0; i < T::kWordCount; ++i)
    {
        const auto& w = T::word (i);
        CHECK (T::matches (w, w.noise, w.blip, w.decay, w.tone, w.pitch));
        CHECK_FALSE (T::matches (w, w.noise + 0.05, w.blip, w.decay, w.tone, w.pitch));
        CHECK_FALSE (T::matches (w, w.noise, w.blip, w.decay + 1.0, w.tone, w.pitch));
        CHECK_FALSE (T::matches (w, w.noise, w.blip, w.decay, w.tone + 10.0, w.pitch));
    }
    // what the pictures may reach lies inside the parameter ranges
    Env env;
    const auto range = [&] (const char* id) { return env.proc->apvts.getParameter (id)->getNormalisableRange(); };
    CHECK (range ("clickTone").start <= T::kToneLo);
    CHECK (range ("clickTone").end >= T::kToneHi);
    CHECK (range ("clickPitch").start <= T::kPitchLo);
    CHECK (range ("clickPitch").end >= T::kPitchHi);
    CHECK (range ("clickDecay").start <= T::kDecayLo);
    CHECK (range ("clickDecay").end >= T::kDecayHi);
    CHECK (range ("hitOffset").end >= T::kMaxOffsetMs);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_built_in_noise_and_sample_tabs_work_inside_it")
{
    Env env;
    PanelLayer panel (env.ctx);

    // noise: the xy node of its spectrum sets freq and q
    panel.showTab (PanelLayer::noise);
    {
        auto& n = panel.noiseTab();
        CHECK (n.isVisible());
        const auto hs = n.spectrum().handles();
        const auto* node = findHandle (hs, LayerNoise::kNodeId);
        REQUIRE (node != nullptr);
        const double f0 = getPlain (*env.proc, "noiseFreq");
        const int b = env.begins;
        const juce::Point<float> at (node->x, node->y);
        n.spectrum().press (at);
        n.spectrum().move (at + juce::Point<float> (40.0f, -10.0f), false);
        n.spectrum().release();
        CHECK (getPlain (*env.proc, "noiseFreq") > f0);
        CHECK (env.begins == b + 1);
        // and the noise word row / mode row are the tab's own
        n.modes().click (2);
        CHECK (getPlain (*env.proc, "noiseType") == Approx (2.0));
    }

    // sample: follows key and the wave handle are the tab's own
    panel.showTab (PanelLayer::sample);
    {
        auto& s = panel.sampleTab();
        CHECK (s.isVisible());
        CHECK_FALSE (s.followsKey());
        s.followRow().click (1);
        CHECK (getPlain (*env.proc, "hitFollow") == Approx (1.0));
        s.setOffsetMs (3.5);
        CHECK (getPlain (*env.proc, "hitOffset") == Approx (0.0));   // not the tick offset: the sample has its own
        CHECK (getPlain (*env.proc, "sampleOffset") == Approx (3.5));
        s.lowCutHz();
        CHECK (s.loadButton().isShowing() == s.isShowing());
    }

    // the old sample code is gone from the panel: no source row, no strips, the loader is the tab's
    CHECK (&panel.loader() == &panel.sampleTab().loader());

    // tick changes did not touch the others, and the panel still has one tab shown
    CHECK (getPlain (*env.proc, "clickTone") == Approx (4000.0));
    CHECK (panel.tickTab().isVisible() == false);
    CHECK (panel.noiseTab().isVisible() == false);
    CHECK (env.begins == env.ends);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_size_and_children_stay_inside_the_slot")
{
    Env env;
    PanelLayer panel (env.ctx);
    // the slot of the console is 420 x 432 (frame::slot); the content under the head is at most 380 high and 382 wide
    CHECK (PanelLayer::kContentW == 382);
    CHECK (PanelLayer::contentHeight() <= 380);
    CHECK (LayerTick::contentHeight() <= 380 - LayerTabs::kHeight - PanelLayer::kTabGap);
    CHECK (LayerSample::contentHeight() <= 380 - LayerTabs::kHeight - PanelLayer::kTabGap);
    CHECK (LayerNoise::contentHeight() <= 380 - LayerTabs::kHeight - PanelLayer::kTabGap);
    CHECK (panel.getWidth() == Panel::outerW (PanelLayer::kContentW));
    CHECK (panel.getHeight() == Panel::outerH (PanelLayer::contentHeight()));
    CHECK (panel.getWidth() <= 420);
    CHECK (panel.getHeight() <= 432);

    const auto content = panel.contentBounds();
    for (auto* c : { static_cast<juce::Component*> (&panel.tabs()), static_cast<juce::Component*> (&panel.tickTab()),
                     static_cast<juce::Component*> (&panel.sampleTab()), static_cast<juce::Component*> (&panel.noiseTab()) })
        CHECK (content.contains (c->getBounds()));
    // the three tabs sit on the same place, under the tab bar
    CHECK (panel.tickTab().getPosition() == panel.sampleTab().getPosition());
    CHECK (panel.tickTab().getPosition() == panel.noiseTab().getPosition());
    CHECK (panel.tickTab().getY() >= panel.tabs().getBottom());

    // inside the tick tab: every part inside the tab, the words and the tab bar cells inside their rows
    auto& t = panel.tickTab();
    CHECK (t.getWidth() == 382);
    for (auto* c : { static_cast<juce::Component*> (&t.words()), static_cast<juce::Component*> (&t.spectrum()), static_cast<juce::Component*> (&t.timeline()) })
        CHECK (t.getLocalBounds().contains (c->getBounds()));
    for (int i = 0; i < t.words().count(); ++i)
        CHECK (t.words().getLocalBounds().contains (t.words().buttonBounds (i)));
    for (int i = 0; i < LayerTabs::kCount; ++i)
    {
        CHECK (panel.tabs().getLocalBounds().contains (panel.tabs().tabBounds (i)));
        CHECK (panel.tabs().tabBounds (i).contains (panel.tabs().pipBounds (i).getCentre()));
    }
    // every handle of the tick pictures lies inside its picture
    for (auto* pic : { &t.spectrum(), &t.timeline() })
        for (const auto& h : pic->handles())
        {
            INFO ("handle " << h.id);
            CHECK (pic->getLocalBounds().toFloat().contains (juce::Point<float> (h.x, h.y)));
        }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_follows_changes_made_outside_and_readout_names_the_tab")
{
    Env env;
    PanelLayer panel (env.ctx);

    // tick: tone / pitch / decay
    setPlain (*env.proc, "clickTone", 4000.0);
    setPlain (*env.proc, "clickPitch", 1500.0);
    setPlain (*env.proc, "clickDecay", 6.0);
    panel.refresh();
    auto r = stripEmph (panel.readout());
    CHECK (r.startsWith ("tick"));
    CHECK (r.contains ("4k / 1.5k"));
    CHECK (r.contains ("decay 6 ms"));
    setPlain (*env.proc, "clickTone", 1800.0);
    panel.refresh();
    CHECK (stripEmph (panel.readout()).contains ("1.8k / 1.5k"));
    CHECK (panel.tickTab().toneHz() == Approx (1800.0));

    // noise: type, freq, the end of the sweep, decay or whole
    panel.showTab (PanelLayer::noise);
    setPlain (*env.proc, "noiseType", 1.0);
    setPlain (*env.proc, "noiseFreq", 3000.0);
    setPlain (*env.proc, "noiseFreqEnd", 3000.0);
    setPlain (*env.proc, "noiseDecay", 40.0);
    setPlain (*env.proc, "noiseLen", 0.0);
    panel.refresh();
    r = stripEmph (panel.readout());
    CHECK (r.startsWith ("noise"));
    CHECK (r.contains ("bp 3k"));
    CHECK (r.contains ("40 ms"));
    setPlain (*env.proc, "noiseFreqEnd", 900.0);
    setPlain (*env.proc, "noiseLen", 1.0);
    panel.refresh();
    r = stripEmph (panel.readout());
    CHECK (r.contains ("bp 3k"));
    CHECK (r.contains ("900"));
    CHECK (r.contains ("whole"));

    // sample: none, then the cut
    panel.showTab (PanelLayer::sample);
    r = stripEmph (panel.readout());
    CHECK (r.startsWith ("sample"));
    CHECK (r.contains ("none"));
    CHECK_FALSE (r.contains ("low cut"));
    setPlain (*env.proc, "sampleHp", 150.0);
    panel.refresh();
    CHECK (stripEmph (panel.readout()).contains ("low cut 150"));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_sample_name_error_line_and_drop_hint")
{
    Env env;
    PanelLayer panel (env.ctx);
    Queue q;
    useQueue (panel.loader(), q);
    panel.showTab (PanelLayer::tick);

    // a bad file: the sample tab is shown (its lines carry the error), nothing changed
    TempFile bad ("broken.wav", "nope");
    panel.loadFile (bad.file);
    CHECK (panel.tab() == PanelLayer::sample);
    REQUIRE (panel.loader().waitWorkerForTest());
    q.runAll();
    CHECK (panel.sampleTab().statusLine().endsWith ("nothing changed"));
    CHECK (panel.sampleTab().sampleLabel() == "no sample");
    CHECK_FALSE (panel.sampleTab().hasSample());

    // a good one: the name and the length, the sample lane of MIX on in the same step, the tab bar and the head follow
    setPlain (*env.proc, "mixSampleOn", 0.0);
    panel.refresh();
    panel.showTab (PanelLayer::noise);
    TempFile good ("02-knock.wav", wavBytes());
    const int b = env.begins;
    panel.loadFile (good.file);
    CHECK (panel.tab() == PanelLayer::sample);
    REQUIRE (panel.loader().waitWorkerForTest());
    q.runAll();
    CHECK (panel.sampleTab().sampleLabel() == "02-knock.wav");
    CHECK (panel.sampleTab().lengthText() == "0.10 s");
    CHECK (getPlain (*env.proc, "mixSampleOn") == Approx (1.0));
    CHECK (env.begins == b + 1);
    CHECK (env.begins == env.ends);
    CHECK (panel.tabs().isOn (1));
    CHECK (stripEmph (panel.readout()).contains ("02-knock.wav"));
    CHECK (panel.sampleTab().statusLine().containsIgnoreCase ("drag"));   // the hint, the error is gone

    // the drop is over the panel: a framed hint
    CHECK_FALSE (panel.dropOver());
    panel.setDropOver (true);
    CHECK (panel.dropOver());
    CHECK (renderImage (panel, panel.getWidth(), panel.getHeight(), 1.0f).getWidth() == panel.getWidth());
    panel.setDropOver (false);
    CHECK_FALSE (panel.dropOver());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_all_texts_are_lower_case")
{
    Env env;
    PanelLayer panel (env.ctx);
    CHECK (lowerText (panel.getName()));
    CHECK (panel.getName() == "layers");
    for (const auto& s : LayerTick::fixedTexts())
    {
        INFO (s.toStdString());
        CHECK (lowerText (s));
    }
    for (const auto& s : LayerSample::fixedTexts())
    {
        INFO ("sample: " << s.toStdString());
        CHECK (lowerText (s));
    }
    for (const auto& s : panel.noiseTab().texts())
    {
        INFO ("noise: " << s.toStdString());
        CHECK (lowerText (s));
    }
    for (int i = 0; i < LayerTabs::kCount; ++i)
        CHECK (lowerText (LayerTabs::name (i)));
    for (auto tab : { PanelLayer::tick, PanelLayer::sample, PanelLayer::noise })
    {
        panel.showTab (tab);
        CHECK (lowerText (stripEmph (panel.readout())));
    }
    for (int i = 0; i < panel.tickTab().words().count(); ++i)
        CHECK (lowerText (i < LayerTick::kWordCount ? juce::String (LayerTick::word (i).name) : juce::String ("custom")));
    for (const auto& h : panel.tickTab().spectrum().handles())
        if (h.hint)
            CHECK (lowerText (h.hint()));
    for (const auto& h : panel.tickTab().timeline().handles())
        if (h.hint)
            CHECK (lowerText (h.hint()));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_destroyed_while_loading_is_quiet")
{
    Env env;
    TempFile good ("late.wav", wavBytes (48000, 100000));
    {
        PanelLayer panel (env.ctx);
        panel.loadFile (good.file);
    }
    pump (150);
    CHECK (env.proc->layerSample() == nullptr);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_panel_png_1x_2x_and_cache")
{
    Env env;
    const auto before = cacheBytes();
    {
        PanelLayer panel (env.ctx);
        Queue q;
        useQueue (panel.loader(), q);

        // a view: the spectrum of the sound and the stems the pictures draw (tick, body, noise)
        auto view = std::make_shared<bd::WaveView>();
        for (size_t i = 0; i < view->specDb.size(); ++i)
            view->specDb[i] = -6.0f - 30.0f * static_cast<float> (i) / 160.0f;
        for (auto lane : { bd::WaveView::body, bd::WaveView::tick, bd::WaveView::noise })
        {
            auto& st = view->stems[static_cast<size_t> (lane)];
            st.topMs.assign (400, 0.0f);
            st.botMs.assign (400, 0.0f);
            for (size_t i = 0; i < 400; ++i)
            {
                const float e = lane == bd::WaveView::tick ? std::exp (-static_cast<float> (i) / 4.0f) : 0.6f * std::exp (-static_cast<float> (i) / 120.0f);
                st.topMs[i] = e;
                st.botMs[i] = -e * 0.8f;
            }
        }
        panel.setView (view);

        auto shot = [&] (const char* name)
        {
            for (float scale : { 1.0f, 2.0f })
            {
                const auto f = renderToPng (panel, panel.getWidth(), panel.getHeight(), scale,
                                            std::string ("ui_layer_") + name + (scale == 1.0f ? "_1x" : "_2x"));
                INFO (f.getFullPathName().toStdString());
                CHECK (f.existsAsFile());
                CHECK (f.getSize() > 1000);
            }
        };

        setPlain (*env.proc, "mixHitOn", 1.0);
        setPlain (*env.proc, "hitHp", 400.0);
        setPlain (*env.proc, "hitLp", 9000.0);
        setPlain (*env.proc, "hitOffset", 2.0);
        panel.refresh();
        shot ("tick");

        // a held node: ring, plate
        {
            auto& pic = panel.tickTab().spectrum();
            const auto hs = pic.handles();
            const auto* n = findHandle (hs, LayerTick::kToneId);
            REQUIRE (n != nullptr);
            pic.press ({ n->x, n->y });
            pic.move ({ n->x + 12.0f, n->y - 6.0f }, false);
            shot ("tick_held");
            pic.release();
        }

        // off in mix: the pictures are dimmed and say so
        setPlain (*env.proc, "mixHitOn", 0.0);
        panel.refresh();
        shot ("tick_off");
        setPlain (*env.proc, "mixHitOn", 1.0);

        panel.showTab (PanelLayer::sample);
        shot ("sample_empty");
        TempFile good ("02-knock.wav", wavBytes());
        panel.loadFile (good.file);
        REQUIRE (panel.loader().waitWorkerForTest());
        q.runAll();
        REQUIRE (panel.sampleTab().sampleLabel() == "02-knock.wav");
        shot ("sample");
        panel.setDropOver (true);
        shot ("drop");
        panel.setDropOver (false);
        TempFile bad ("junk.wav", "nope");
        panel.loadFile (bad.file);
        REQUIRE (panel.loader().waitWorkerForTest());
        q.runAll();
        shot ("error");

        panel.showTab (PanelLayer::noise);
        shot ("noise");
        setPlain (*env.proc, "noiseLen", 1.0);
        panel.refresh();
        shot ("noise_whole");

        // the glows are baked once per look: painting the same picture again bakes nothing new
        panel.showTab (PanelLayer::tick);
        shot ("tick_again");
        renderImage (panel, panel.getWidth(), panel.getHeight(), 1.0f);
        const int bakes = panel.tickTab().glow().bakes();
        renderImage (panel, panel.getWidth(), panel.getHeight(), 1.0f);
        CHECK (panel.tickTab().glow().bakes() == bakes);
    }
    CHECK (cacheBytes() == before);   // freed with the components
}
