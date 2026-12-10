// B2-A: the processor side of the editor (PLAN 3.6). The root WaveView from the worker, PlayInfo from the audio thread, the
// preview note, the curves version, the UI listener of the 30 ms timer, captureSnapshot / applySnapshot and the Ui state.
// The runner has no message loop: tests call pollParams() and pollUiForTest() where the timer would.
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/sample.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/StateCodec.h"

using namespace bd::test::plugin_support;

namespace
{
using Clock = std::chrono::steady_clock;

// Polls cond every 2 ms for at most 10 s (a Release root render is tens of ms; the debounce is 30 ms).
template <typename Cond>
bool waitFor (Cond cond)
{
    const auto until = Clock::now() + std::chrono::seconds (10);
    while (! cond())
    {
        if (Clock::now() > until)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    return true;
}

// The root view of the current generation is there and the worker went on past the root (semi +1 is rendered after semi 0
// for a generation), so no root render of this generation is still on its way.
bool waitSettled (bd::plugin::Processor& p)
{
    return waitFor ([&p] {
        const auto v = p.waveView();
        return v != nullptr && v->generation == p.takeStore().generation() && p.takeStore().hasCurrent (1);
    });
}

// One processBlock of silence-in, n samples, the given MIDI. Returns the peak of the output.
float runBlock (bd::plugin::Processor& p, juce::MidiBuffer& midi, int n = 512)
{
    juce::AudioBuffer<float> buffer (2, n);
    buffer.clear();
    p.processBlock (buffer, midi);
    return std::max (buffer.getMagnitude (0, 0, n), buffer.getMagnitude (1, 0, n));
}

float runBlock (bd::plugin::Processor& p, int n = 512)
{
    juce::MidiBuffer midi;
    return runBlock (p, midi, n);
}

std::shared_ptr<const bd::LayerSample> testSample()
{
    std::vector<float> pcm (4800);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = 0.5f * std::sin (0.05f * static_cast<float> (i)) * std::exp (-0.001f * static_cast<float> (i));
    return bd::makeSample (48000, bd::f32ToB64 (pcm), "bridge", bd::kMaxSampleFrames);
}

// A processor that differs from the defaults in curves, the mark, c, the sample and a few parameters.
void makeDifferent (bd::plugin::Processor& p)
{
    auto c = p.curves();
    REQUIRE (c.amp.size() >= 3);
    c.amp[1].v = c.amp[1].v * 0.8;
    c.pitch[0].v = c.pitch[0].v + 37.0;
    p.setCurves (c.pitch, c.amp, 1, 0.42);
    p.setLayerSample (testSample());
    setPlain (p, "length", 900.0);
    setPlain (p, "dirtAmount", 35.0);
    setPlain (p, "wave", 2.0);
    setPlain (p, "subOn", 0.0);
    setPlain (p, "outCeiling", -3.0);
    setPlain (p, "hitSource", 2.0);
    // rows of step 4 (PLAN v3.1 C5): they travel with the snapshot and the state like every other row
    setPlain (p, "mixHitDb", -12.0);
    setPlain (p, "mixSubOn", 0.0);
    setPlain (p, "envReleaseMs", 640.0);
    setPlain (p, "envSustainMs", 300.0);
    setPlain (p, "waveBend", 0.5);
    setPlain (p, "noiseLen", 1.0);
    setPlain (p, "sampleLp", 3000.0);
    p.pollParams();
}

struct ParamCounter : juce::AudioProcessorListener
{
    int changes = 0, begins = 0, ends = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changes; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++begins; }
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++ends; }
};
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_root_view_follows_the_curves")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    // prepareToPlay rendered the root at once: the view is already there, of the current generation.
    auto first = p.waveView();
    REQUIRE (first != nullptr);
    CHECK (first->generation == p.takeStore().generation());
    CHECK (! first->raw.empty());

    auto c = p.curves();
    c.amp[1].v = c.amp[1].v * 0.5;
    p.setCurves (c.pitch, c.amp, c.ampHold, c.release.c);
    p.pollParams();
    const auto gen = p.takeStore().generation();
    CHECK (gen > first->generation);
    REQUIRE (waitFor ([&] { auto v = p.waveView(); return v != nullptr && v->generation == gen; }));
    const auto second = p.waveView();
    CHECK (second != first);
    CHECK (second->lenMs > 0.0);
    CHECK (! second->raw.empty());
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_only_the_root_publishes")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    REQUIRE (waitSettled (p));
    const auto view = p.waveView();
    // The worker renders the warm zone around the root (+1, -1, +2, ...): none of them replaces the root view.
    REQUIRE (waitFor ([&] { return p.takeStore().hasCurrent (5) && p.takeStore().hasCurrent (-5); }));
    CHECK (p.waveView() == view);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_preview_note_plays_the_root")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    REQUIRE (p.takeStore().hasCurrent (0));
    CHECK (p.playInfo().hits == 0);
    CHECK (runBlock (p) == 0.0f);

    p.previewNote (true);
    p.previewNote (true);   // the same value again: still one press
    const double before = juce::Time::getMillisecondCounterHiRes();
    const float peak = runBlock (p);
    CHECK (peak > 0.01f);
    auto info = p.playInfo();
    CHECK (info.hits == 1);
    CHECK (info.held);
    CHECK (info.sounding);
    CHECK (info.semi == 0);
    CHECK (info.hitMs >= before);

    runBlock (p);
    CHECK (p.playInfo().hits == 1);   // a held request does not strike again

    p.previewNote (false);
    runBlock (p);
    info = p.playInfo();
    CHECK (info.hits == 1);
    CHECK (! info.held);
    CHECK (info.upMs >= info.hitMs);

    p.previewNote (true);
    runBlock (p);
    CHECK (p.playInfo().hits == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_midi_notes_fill_play_info")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), 10);
    midi.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100), 20);
    runBlock (p, midi);
    auto info = p.playInfo();
    CHECK (info.hits == 2);
    CHECK (info.semi == 40 - 33);
    CHECK (info.held);

    juce::MidiBuffer up;
    up.addEvent (juce::MidiMessage::noteOff (1, 45), 0);
    up.addEvent (juce::MidiMessage::noteOff (1, 77), 0);   // a key that is not down
    runBlock (p, up);
    info = p.playInfo();
    CHECK (info.held);   // 40 is still down
    CHECK (info.upMs > 0.0);

    juce::MidiBuffer all;
    all.addEvent (juce::MidiMessage::allNotesOff (1), 0);
    runBlock (p, all);
    CHECK (! p.playInfo().held);
    CHECK (p.playInfo().hits == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_curves_version")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    const auto v0 = p.curvesVersion();
    auto c = p.curves();
    p.setCurves (c.pitch, c.amp, c.ampHold, c.release.c);   // nothing changes
    CHECK (p.curvesVersion() == v0);
    p.setCurves (c.pitch, c.amp, c.ampHold, 0.25);          // c only
    CHECK (p.curvesVersion() == v0 + 1);
    c.amp[1].v = c.amp[1].v * 0.9;
    p.setCurves (c.pitch, c.amp, c.ampHold, 0.25);
    CHECK (p.curvesVersion() == v0 + 2);
    p.setLayerSample (testSample());
    CHECK (p.curvesVersion() == v0 + 3);
    p.clearLayerSample();
    CHECK (p.curvesVersion() == v0 + 4);
    p.clearLayerSample();                                    // already none
    CHECK (p.curvesVersion() == v0 + 4);

    p.applySnapshot (p.captureSnapshot());                    // a load always counts
    CHECK (p.curvesVersion() == v0 + 5);
    loadBytes (p, stateBytes (p));
    CHECK (p.curvesVersion() == v0 + 6);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_listener_fires_once_per_change")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    REQUIRE (waitSettled (p));
    int calls = 0;
    p.setUiListener ([&calls] { ++calls; });
    p.pollUiForTest();
    CHECK (calls == 0);   // nothing moved since the listener was set

    // The curves: one call, then quiet.
    auto c = p.curves();
    p.setCurves (c.pitch, c.amp, c.ampHold, 0.1);   // c only: no re-render, so no new view
    p.pollUiForTest();
    CHECK (calls == 1);
    p.pollUiForTest();
    CHECK (calls == 1);

    // A hit: one call.
    p.previewNote (true);
    runBlock (p);
    p.pollUiForTest();
    CHECK (calls == 2);
    runBlock (p);
    p.pollUiForTest();
    CHECK (calls == 2);
    p.previewNote (false);
    runBlock (p);
    p.pollUiForTest();
    CHECK (calls == 2);   // a key up alone is not a change the listener reports

    // A new root view: one call when it lands (the curves bump comes first, in its own call).
    c.amp[1].v = c.amp[1].v * 0.5;
    p.setCurves (c.pitch, c.amp, c.ampHold, 0.1);
    p.pollUiForTest();   // before pollParams: the store has no new spec yet, only the version moved
    CHECK (calls == 3);
    p.pollParams();
    REQUIRE (waitSettled (p));
    p.pollUiForTest();
    CHECK (calls == 4);
    p.pollUiForTest();
    CHECK (calls == 4);

    // Cleared: no calls.
    p.setUiListener ({});
    p.setCurves (c.pitch, c.amp, c.ampHold, 0.2);
    p.pollUiForTest();
    CHECK (calls == 4);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_apply_equals_state_load")
{
    auto source = makeProcessor();
    makeDifferent (*source);
    const auto snap = source->captureSnapshot();
    REQUIRE (snap.values.size() == bd::plugin::kParamCount);
    REQUIRE (snap.curves.layer.hit.sample != nullptr);
    const auto plainOf = [] (const bd::plugin::state::Snapshot& s, const char* id) {
        for (const auto& v : s.values)
            if (std::string (v.def->id) == id)
                return v.plain;
        FAIL ("no row " << id);
        return 0.0;
    };
    CHECK (plainOf (snap, "mixHitDb") == -12.0);
    CHECK (plainOf (snap, "envReleaseMs") == 640.0);
    CHECK (plainOf (snap, "waveBend") == 0.5);

    auto applied = makeProcessor();
    applied->applySnapshot (snap);
    auto loaded = makeProcessor();
    loadBytes (*loaded, bd::plugin::state::encode (snap));

    const auto a = applied->captureSnapshot();
    const auto l = loaded->captureSnapshot();
    for (std::size_t i = 0; i < bd::plugin::kParamCount; ++i)
    {
        INFO (snap.values[i].def->id);
        CHECK (a.values[i].plain == snap.values[i].plain);
        CHECK (l.values[i].plain == snap.values[i].plain);
    }
    CHECK (a.curves.pitch == snap.curves.pitch);
    CHECK (a.curves.amp == snap.curves.amp);
    CHECK (a.curves.ampHold == 1);
    CHECK (a.curves.release.c == snap.curves.release.c);
    CHECK (a.curves.layer.hit.sample == snap.curves.layer.hit.sample);   // the same immutable sample
    CHECK (l.curves.amp == snap.curves.amp);
    CHECK (stateBytes (*applied) == stateBytes (*loaded));
    CHECK (stateBytes (*applied) == stateBytes (*source));
    // One transaction: the spec the store got already has every value.
    CHECK (bd::json::write (bd::toJson (applied->currentSpec())) == bd::json::write (bd::toJson (source->currentSpec())));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_apply_sends_only_changed_params_in_gestures")
{
    auto processor = makeProcessor();
    auto& p = *processor;
    makeDifferent (p);
    ParamCounter counter;
    p.addListener (&counter);

    const auto gen = p.takeStore().generation();
    p.applySnapshot (p.captureSnapshot());
    CHECK (counter.changes == 0);
    CHECK (counter.begins == 0);
    CHECK (counter.ends == 0);
    CHECK (p.takeStore().generation() == gen);   // nothing to render

    auto snap = p.captureSnapshot();
    for (auto& v : snap.values)
        if (std::string (v.def->id) == "dirtAmount")
            v.plain = 60.0;
    p.applySnapshot (snap);
    CHECK (counter.changes == 1);
    CHECK (counter.begins == 1);
    CHECK (counter.ends == 1);
    CHECK (getPlain (p, "dirtAmount") == 60.0);
    CHECK (p.takeStore().generation() == gen + 1);   // one pollParams, one new spec
    p.removeListener (&counter);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_ui_state_survives_save_and_load")
{
    auto a = makeProcessor();
    CHECK (stateBytes (*a).find ("<Ui") == std::string::npos);   // never set: the bytes are as before
    a->setUiState ({ 1200, 750, true });
    const auto ui = a->uiState();
    CHECK (ui.w == 1200);
    CHECK (ui.h == 750);
    CHECK (ui.snap);
    CHECK (a->uiSize().w == 1200);
    const auto bytes = stateBytes (*a);
    CHECK (bytes.find ("<Ui") != std::string::npos);

    auto b = makeProcessor();
    loadBytes (*b, bytes);
    CHECK (b->uiState().w == 1200);
    CHECK (b->uiState().h == 750);
    CHECK (b->uiState().snap);
    CHECK (stateBytes (*b) == bytes);

    // applySnapshot never resizes the window.
    auto c = makeProcessor();
    c->setUiState ({ 1600, 1000, false });
    c->applySnapshot (a->captureSnapshot());
    CHECK (c->uiState().w == 1600);
    CHECK (c->uiState().h == 1000);
    CHECK (! c->uiState().snap);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_uibridge_state_without_ui_keeps_the_editor_size")
{
    auto plain = makeProcessor();
    makeDifferent (*plain);
    const auto bytes = stateBytes (*plain);
    REQUIRE (bytes.find ("<Ui") == std::string::npos);

    auto p = makeProcessor();
    p->setUiState ({ 1400, 875, true });
    loadBytes (*p, bytes);
    CHECK (p->uiState().w == 1400);
    CHECK (p->uiState().h == 875);
    CHECK (p->uiState().snap);
    CHECK (getPlain (*p, "length") == 900.0);   // the rest of the state loaded
}
