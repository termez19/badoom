// W6-A: the noise tab of LAYERS (LayerNoise). The xy node changes freq and q in one step, the end mark and the time handles
// change their own parameters, whole hides attack / hold / decay (sweep stays), the word sets and the type / length row
// set their parameters in one step, every text is lowercase, the tab fits 382 x 380.
#include <algorithm>
#include <cmath>
#include <memory>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/LayerNoise.h"
#include "plugin/ui/UiContext.h"

using namespace bd::test::plugin_support;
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

        double plain (const char* id) const
        {
            auto* p = proc->apvts.getParameter (id);
            return static_cast<double> (p->convertFrom0to1 (p->getValue()));
        }
        void set (const char* id, double v) { setPlain (*proc, id, v); }
        void flat()   // a plain bp noise, flat sweep, short, the noise lane on
        {
            set ("noiseType", 1);
            set ("noiseFreq", 3000);
            set ("noiseFreqEnd", 3000);
            set ("noiseQ", 0.8);
            set ("noiseSweep", 30);
            set ("noiseAttack", 0.5);
            set ("noiseHold", 0);
            set ("noiseDecay", 40);
            set ("noiseLen", 0);
            set ("mixNoiseOn", 1);
        }
    };

    struct GestureCount final : juce::AudioProcessorParameter::Listener
    {
        int begins = 0, ends = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
    };

    struct Watch
    {
        Watch (Env& e, const char* id) : param (e.proc->apvts.getParameter (id)) { param->addListener (&count); }
        ~Watch() { param->removeListener (&count); }
        juce::RangedAudioParameter* param;
        GestureCount count;
    };

    const PicHandle* find (const std::vector<PicHandle>& hs, int id)
    {
        for (const auto& h : hs)
            if (h.id == id)
                return &h;
        return nullptr;
    }

    // units stay as they are (Hz, kHz, dB, ms)
    bool lower (const juce::String& s)
    {
        const auto t = s.replace ("Hz", "hz").replace ("dB", "db");
        return t == t.toLowerCase();
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_xy_node_sets_freq_and_q_in_one_step")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    L t (env.ctx);
    Watch wf (env, "noiseFreq"), wq (env, "noiseQ"), we (env, "noiseFreqEnd");

    const auto n = t.nodePos();
    CHECK (n.x == Approx (L::xOfHz (3000.0)));
    CHECK (n.y == Approx (L::yOfDb (L::qToDb (0.8))));
    const auto hs = t.spectrum().handles();
    const auto* node = find (hs, L::kNodeId);
    REQUIRE (node != nullptr);
    CHECK (node->main);
    CHECK (PicCanvas::axisOf (*node) == HandleArt::Axis::xy);

    // right and up in one drag: freq and q change, the flat end follows; one history step, one host gesture each
    t.spectrum().press (n);
    t.spectrum().move (n + juce::Point<float> (40.0f, -15.0f), false);
    t.spectrum().move (n + juce::Point<float> (60.0f, -20.0f), false);
    t.spectrum().release();
    const double f = env.plain ("noiseFreq");
    CHECK (f == Approx (L::hzOfX (n.x + 60.0)).margin (1.0));
    CHECK (f > 3000.0);
    CHECK (env.plain ("noiseQ") == Approx (L::dbToQ (L::dbOfY (n.y - 20.0))).margin (0.01));
    CHECK (env.plain ("noiseQ") > 0.8);
    CHECK (env.plain ("noiseFreqEnd") == Approx (f).margin (0.5));
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    for (auto* w : { &wf, &wq, &we })
    {
        CHECK (w->count.begins == 1);
        CHECK (w->count.ends == 1);
    }

    // a swept noise: the node leaves the end where it is
    env.flat();
    env.set ("noiseFreqEnd", 1200);
    Watch we2 (env, "noiseFreqEnd");
    const auto n2 = t.nodePos();
    t.spectrum().press (n2);
    t.spectrum().move (n2 + juce::Point<float> (-30.0f, 10.0f), false);
    t.spectrum().release();
    CHECK (env.plain ("noiseFreq") < 3000.0);
    CHECK (env.plain ("noiseQ") < 0.8);
    CHECK (env.plain ("noiseFreqEnd") == Approx (1200.0));
    CHECK (we2.count.begins == 0);

    // the node stays on the page: far right is 14 kHz, far down is q 0.3, far up is q 8
    t.spectrum().press (t.nodePos());
    t.spectrum().move (t.nodePos() + juce::Point<float> (900.0f, 900.0f), false);
    t.spectrum().release();
    CHECK (env.plain ("noiseFreq") == Approx (L::kFreqHi).margin (30.0));
    CHECK (env.plain ("noiseQ") == Approx (L::kQLo).margin (0.01));
    t.spectrum().press (t.nodePos());
    t.spectrum().move (t.nodePos() + juce::Point<float> (0.0f, -900.0f), false);
    t.spectrum().release();
    CHECK (env.plain ("noiseQ") == Approx (L::kQHi).margin (0.02));

    // Esc puts the values of the press back
    env.flat();
    env.set ("noiseFreqEnd", 1200);
    const auto n3 = t.nodePos();
    t.spectrum().press (n3);
    t.spectrum().move (n3 + juce::Point<float> (50.0f, 0.0f), false);
    CHECK (env.plain ("noiseFreq") > 3000.0);
    CHECK (t.spectrum().cancelGesture());
    CHECK (env.plain ("noiseFreq") == Approx (3000.0));
    CHECK (env.plain ("noiseQ") == Approx (0.8));

    // a double-click is the default as one step
    env.set ("noiseFreq", 700);
    env.set ("noiseQ", 3);
    const int b0 = env.begins;
    t.spectrum().doubleClick (t.nodePos());
    CHECK (env.begins == b0 + 1);
    CHECK (env.plain ("noiseFreq") == Approx (3000.0));
    CHECK (env.plain ("noiseFreqEnd") == Approx (3000.0));
    CHECK (env.plain ("noiseQ") == Approx (0.8));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_end_mark_sets_only_the_end")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    L t (env.ctx);
    Watch wf (env, "noiseFreq"), we (env, "noiseFreqEnd");

    const auto e = t.endPos();
    const auto hs = t.spectrum().handles();
    const auto* end = find (hs, L::kEndId);
    REQUIRE (end != nullptr);
    CHECK (PicCanvas::axisOf (*end) == HandleArt::Axis::x);
    CHECK (end->x == Approx (e.x));
    CHECK (e.y > L::kBase);   // on the bottom axis, under the node

    t.spectrum().press (e);
    t.spectrum().move (e + juce::Point<float> (-60.0f, 0.0f), false);
    t.spectrum().release();
    CHECK (env.plain ("noiseFreqEnd") == Approx (L::hzOfX (e.x - 60.0)).margin (1.0));
    CHECK (env.plain ("noiseFreqEnd") < 3000.0);
    CHECK (env.plain ("noiseFreq") == Approx (3000.0));
    CHECK (env.begins == 1);
    CHECK (we.count.begins == 1);
    CHECK (wf.count.begins == 0);

    // near the node it snaps to it (no sweep)
    t.spectrum().press (t.endPos());
    t.spectrum().move (t.endPos() + juce::Point<float> (57.0f, 0.0f), false);
    t.spectrum().release();
    CHECK (env.plain ("noiseFreqEnd") == Approx (3000.0));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_time_handles_move_attack_hold_decay_and_sweep")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    L t (env.ctx);

    const auto hs = t.timeline().handles();
    REQUIRE (hs.size() == 4);
    const auto* A = find (hs, L::kAttackId);
    const auto* H = find (hs, L::kHoldId);
    const auto* D = find (hs, L::kDecayId);
    const auto* S = find (hs, L::kSweepId);
    REQUIRE ((A && H && D && S));
    for (const auto* h : { A, H, D })
        CHECK (PicCanvas::axisOf (*h) == HandleArt::Axis::x);   // the arrows go left / right
    CHECK (PicCanvas::axisOf (*S) == HandleArt::Axis::x);
    CHECK (S->kind == PicHandle::Kind::vline);
    CHECK (A->x == Approx (L::xOfMs (0.5)).margin (3.0));
    CHECK (D->x == Approx (L::xOfMs (40.5)));
    CHECK (S->x == Approx (L::xOfMs (30)));

    {   // decay: sideways, one step, only its parameter
        Watch wd (env, "noiseDecay"), wa (env, "noiseAttack");
        t.timeline().press ({ D->x, D->y });
        t.timeline().move ({ D->x + 30.0f, D->y }, false);
        t.timeline().release();
        const double want = std::clamp (std::floor (L::msOfX (L::xOfMs (40.5) + 30.0) - 0.5 + 0.5), 2.0, 500.0);
        CHECK (env.plain ("noiseDecay") == Approx (want).margin (1.0));
        CHECK (env.plain ("noiseDecay") > 40.0);
        CHECK (env.begins == 1);
        CHECK (wd.count.begins == 1);
        CHECK (wd.count.ends == 1);
        CHECK (wa.count.begins == 0);
    }
    {   // hold: from the end of the attack
        env.begins = 0;
        const auto hs2 = t.timeline().handles();
        const auto* H2 = find (hs2, L::kHoldId);
        Watch wh (env, "noiseHold");
        t.timeline().press ({ H2->x, H2->y });
        t.timeline().move ({ H2->x + 25.0f, H2->y }, false);
        t.timeline().release();
        CHECK (env.plain ("noiseHold") > 0.0);
        CHECK (env.begins == 1);
        CHECK (wh.count.begins == 1);
    }
    {   // attack: clamped to 60 ms, can reach 0.1
        env.begins = 0;
        const auto hs2 = t.timeline().handles();
        const auto* A2 = find (hs2, L::kAttackId);
        t.timeline().press ({ A2->x, A2->y });
        t.timeline().move ({ A2->x + 400.0f, A2->y }, false);
        t.timeline().release();
        CHECK (env.plain ("noiseAttack") == Approx (60.0).margin (0.5));
        CHECK (env.begins == 1);
        t.timeline().doubleClick ({ t.timeline().handles()[0].x, t.timeline().handles()[0].y });
        CHECK (env.plain ("noiseAttack") == Approx (0.5));
    }
    {   // sweep: the line
        env.begins = 0;
        env.flat();
        Watch ws (env, "noiseSweep");
        const auto hs2 = t.timeline().handles();
        const auto* S2 = find (hs2, L::kSweepId);
        t.timeline().press ({ S2->x, 30.0f });
        t.timeline().move ({ S2->x + 40.0f, 30.0f }, false);
        t.timeline().release();
        CHECK (env.plain ("noiseSweep") > 30.0);
        CHECK (env.plain ("noiseSweep") <= L::kSweepHi);
        CHECK (env.begins == 1);
        CHECK (ws.count.begins == 1);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_whole_hides_attack_hold_decay")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    L t (env.ctx);

    CHECK_FALSE (t.whole());
    CHECK (t.timeline().handles().size() == 4);

    // the length button: one step, the handles go, the sweep line stays and takes presses on empty places
    t.modes().click (4);
    CHECK (t.whole());
    CHECK (env.plain ("noiseLen") == 1.0);
    CHECK (env.begins == 1);
    CHECK (t.modes().isOn (4));
    CHECK_FALSE (t.modes().isOn (3));
    const auto hs = t.timeline().handles();
    REQUIRE (hs.size() == 1);
    CHECK (hs[0].id == L::kSweepId);
    CHECK (hs[0].main);
    CHECK (find (hs, L::kAttackId) == nullptr);
    CHECK (find (hs, L::kHoldId) == nullptr);
    CHECK (find (hs, L::kDecayId) == nullptr);
    CHECK (t.timeline().pickId ({ static_cast<float> (L::xOfMs (0.5)), static_cast<float> (L::kTT) }) == PicCanvas::kNone);

    // the sweep still moves in whole mode
    t.timeline().press ({ hs[0].x, 30.0f });
    t.timeline().move ({ hs[0].x + 30.0f, 30.0f }, false);
    t.timeline().release();
    CHECK (env.plain ("noiseSweep") > 30.0);

    // the host changes the length: the row and the handles follow
    env.set ("noiseLen", 0);
    CHECK (t.modes().isOn (3));
    CHECK (t.timeline().handles().size() == 4);

    // back to short through the button
    t.modes().click (4);
    t.modes().click (3);
    CHECK_FALSE (t.whole());
    CHECK (env.plain ("noiseLen") == 0.0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_type_row_and_word_sets_in_one_step")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    L t (env.ctx);

    CHECK (t.modes().isOn (1));   // bp
    t.modes().click (2);          // hp
    CHECK (env.plain ("noiseType") == 2.0);
    CHECK (t.modes().isOn (2));
    CHECK_FALSE (t.modes().isOn (1));
    CHECK (env.begins == 1);
    t.modes().click (0);          // lp
    CHECK (env.plain ("noiseType") == 0.0);
    CHECK (env.begins == 2);

    // a word set: five parameters, one history step
    env.begins = env.ends = 0;
    Watch wf (env, "noiseFreq"), wq (env, "noiseQ"), wt (env, "noiseType"), ws (env, "noiseSweep"), we (env, "noiseFreqEnd");
    t.words().click (2);   // snap
    const auto& w = L::word (2);
    CHECK (env.plain ("noiseType") == w.type);
    CHECK (env.plain ("noiseFreq") == Approx (w.freq));
    CHECK (env.plain ("noiseFreqEnd") == Approx (w.freqEnd));
    CHECK (env.plain ("noiseSweep") == Approx (w.sweep));
    CHECK (env.plain ("noiseQ") == Approx (w.q).margin (0.01));
    CHECK (env.begins == 1);
    CHECK (env.ends == 1);
    for (auto* x : { &wf, &wq, &wt, &ws, &we })
        CHECK (x->count.begins == 1);
    CHECK (t.wordIndex() == 2);
    CHECK (t.words().isOn (2));
    CHECK (env.plain ("noiseFreq") > env.plain ("noiseFreqEnd"));   // snap sweeps down

    // a node move makes it custom: no word is on
    const auto n = t.nodePos();
    t.spectrum().press (n);
    t.spectrum().move (n + juce::Point<float> (20.0f, 0.0f), false);
    t.spectrum().release();
    CHECK (t.wordIndex() == -1);
    for (int i = 0; i < L::kWordCount; ++i)
        CHECK_FALSE (t.words().isOn (i));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_off_in_mix_dims_the_handles")
{
    using L = LayerNoise;
    Env env;
    env.flat();
    env.set ("mixNoiseOn", 0);
    L t (env.ctx);
    CHECK (t.offInMix());
    for (const auto& h : t.spectrum().handles())
        CHECK (h.off);
    for (const auto& h : t.timeline().handles())
        CHECK (h.off);
    env.set ("mixNoiseOn", 1);
    CHECK_FALSE (t.offInMix());
    for (const auto& h : t.spectrum().handles())
        CHECK_FALSE (h.off);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_texts_are_lowercase")
{
    Env env;
    env.flat();
    LayerNoise t (env.ctx);
    for (int mode = 0; mode < 2; ++mode)
    {
        env.set ("noiseLen", mode);
        for (int type = 0; type < 3; ++type)
        {
            env.set ("noiseType", type);
            for (const auto& s : t.texts())
            {
                INFO (s.toStdString());
                CHECK (lower (s));
            }
        }
    }
    CHECK (t.modes().blurbShown().isNotEmpty());
    CHECK (lower (t.modes().blurbShown()));
    // the texts the tab names: lp bp hp short whole, the five word sets
    const auto all = t.texts();
    for (const char* name : { "lp", "bp", "hp", "short", "whole", "air", "hiss", "snap", "crunch", "thump" })
        CHECK (std::find (all.begin(), all.end(), juce::String (name)) != all.end());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_fits_the_slot")
{
    Env env;
    env.flat();
    LayerNoise t (env.ctx);
    CHECK (t.getWidth() == 382);
    CHECK (LayerNoise::contentHeight() <= 380);
    CHECK (t.getHeight() == LayerNoise::contentHeight());
    const auto whole = t.getLocalBounds();
    for (auto* c : { static_cast<juce::Component*> (&t.spectrum()), static_cast<juce::Component*> (&t.timeline()),
                     static_cast<juce::Component*> (&t.words()), static_cast<juce::Component*> (&t.modes()) })
        CHECK (whole.contains (c->getBounds()));
    for (int i = 0; i < t.modes().count(); ++i)
        CHECK (t.modes().getLocalBounds().contains (t.modes().buttonBounds (i)));
    for (int i = 0; i < t.words().count(); ++i)
    {
        INFO ("word " << i << " " << t.words().buttonBounds (i).toString().toStdString());
        CHECK (t.words().getLocalBounds().contains (t.words().buttonBounds (i)));
    }

    // with a view (the spectrum and a noise stem) it paints too, and a view without stems (pending) does not break it
    auto view = std::make_shared<bd::WaveView>();
    view->specDb.fill (-30.0f);
    auto& stem = view->stems[static_cast<size_t> (bd::WaveView::noise)];
    stem.topMs.assign (400, 0.4f);
    stem.botMs.assign (400, -0.4f);
    t.setView (view);
    CHECK (bd::test::ui_support::renderImage (t, 382, LayerNoise::contentHeight(), 1.0f).getWidth() == 382);
    auto pending = std::make_shared<bd::WaveView>();
    pending->stemsPending = true;
    t.setView (pending);
    CHECK (bd::test::ui_support::renderImage (t, 382, LayerNoise::contentHeight(), 1.0f).getWidth() == 382);
    t.setView (view);

    // it paints (both modes, off in mix) and leaves a picture for a human look
    for (int pass = 0; pass < 3; ++pass)
    {
        env.set ("noiseLen", pass == 1 ? 1 : 0);
        env.set ("mixNoiseOn", pass == 2 ? 0 : 1);
        const auto img = bd::test::ui_support::renderImage (t, 382, LayerNoise::contentHeight(), 1.0f);
        CHECK (img.getWidth() == 382);
    }
    env.set ("noiseLen", 0);
    env.set ("mixNoiseOn", 1);
    struct Black : juce::Component
    {
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    } black;
    black.addAndMakeVisible (t);
    for (int pass = 0; pass < 2; ++pass)
    {
        env.set ("noiseLen", pass);
        const auto png = bd::test::ui_support::renderToPng (black, 382, LayerNoise::contentHeight(), 2.0f, pass == 0 ? "layer_noise_short" : "layer_noise_whole");
        CHECK (png.existsAsFile());
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_layer_noise_maths_roundtrip")
{
    using L = LayerNoise;
    for (double hz : { 20.0, 100.0, 3000.0, 20000.0 })
        CHECK (L::hzOfX (L::xOfHz (hz)) == Approx (hz).epsilon (1e-9));
    for (double db : { 12.0, 0.0, -36.0 })
        CHECK (L::dbOfY (L::yOfDb (db)) == Approx (db).margin (1e-9));
    for (double q : { 0.3, 0.8, 8.0 })
        CHECK (L::dbToQ (L::qToDb (q)) == Approx (q).epsilon (1e-9));
    CHECK (L::qToDb (0.8) == Approx (-16.0));
    for (double ms : { 0.0, 1.0, 40.0, 500.0 })
        CHECK (L::msOfX (L::xOfMs (ms)) == Approx (ms).margin (1e-9));
    // lp falls above the corner, hp below it, bp peaks at it
    CHECK (L::responseDb (0, 1000, 0.8, 100) > L::responseDb (0, 1000, 0.8, 10000));
    CHECK (L::responseDb (2, 1000, 0.8, 10000) > L::responseDb (2, 1000, 0.8, 100));
    CHECK (L::responseDb (1, 1000, 2.0, 1000) > L::responseDb (1, 1000, 2.0, 250));
    CHECK (L::responseDb (1, 1000, 2.0, 1000) > L::responseDb (1, 1000, 2.0, 4000));
    // the colour grows brighter with the frequency
    CHECK (L::freqColour (8000).getBrightness() > L::freqColour (100).getBrightness());
}
