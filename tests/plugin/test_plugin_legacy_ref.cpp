// W2-D (PLAN v3.1, C4): old projects still sound like they did. The reference (LegacyRef.h) was taken from the processor
// BEFORE the switch to the new voice: RMS of the stereo output in windows of 1 ms (dB) from the note on to the end of
// the sound, and the time the sound ended (|x| < 1e-5 for good). The test replays the same states through the current
// processor and compares. After W3-A and W4-A this file stays as it is: it is the criterion "old sounds as before".
//
// Rules of the comparison:
//   - windows from 1 ms (window 0 holds the new 0.5 ms fade-in, skipped) to the release (note: 300 ms, trigger: the end of
//     the reference minus 5 ms), only where the reference is above -60 dB: |difference| <= 0.1 dB;
//   - the end of the sound is not later than the reference end + 5 ms.
// Changed in W3-A by the coordinator's decision of 2026-12-08 (only these three, each marked "coordinator 2026-12-08" below):
//   a) windows 1..32 ms (kEntryMs, 30 widened to 33 by measure): |difference| <= 3 dB and the new one not quieter than the reference by more than 0.1 dB.
//      The old start had a click (x[0..1] ~ 0.6, 0.95), the new one enters in 0.5 ms (owner's complaint no. 1); before the
//      master they agree from 1 ms on (journal of W3-A), but the master's limiter remembers the old click and holds the level
//      down for tens of ms, so after the master the new sound is up to +2.2 dB louder at 1 ms, +0.13 dB at 16 ms (measured).
//      From kEntryMs on: 0.1 dB as before.
//   b) the changes PLAN v3.1 §3 allows: a held Start 808 no longer holds 90 % at its old hold mark (the v4 sustain is at the
//      end of the fall); a trigger preset that is not a drum loses the dots after its sustain. Such a case is compared only up
//      to the time of that sustain point (the old hold mark, or the v4 sustain of the non-drum trigger preset).
//   c) the end: the new length is ts + 10 ms (PLAN v3.1 C2), so the end may be 15 ms later (was 5), and the trigger windows
//      end at min(reference end, new end) - 15 ms.
//
// Making the reference (once, on the old processor): BADOOM_DUMP_LEGACY_REF=1 badoom_plugin_tests "plugin_legacyref_*" 2> f
// prints the new LegacyRef.h to stderr between the lines "//BEGIN LegacyRef.h" and "//END LegacyRef.h".
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "LegacyRef.h"
#include "PluginTestSupport.h"
#include "Step2States.h"
#include "core/json.h"
#include "core/sample.h"
#include "core/sound_spec.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr double kSr = 48000.0;
constexpr int kBlock = 512;
constexpr int kNote = 33;                  // semi 0, the picture as drawn (as in test_plugin_play)
constexpr int kWindow = 48;                // 1 ms
constexpr int kTotal = 4 * 48000;          // 4 s: every state is over long before
constexpr int kNoteOffMs = 300;            // note mode: the key is released after 300 ms
constexpr float kSilent = 1e-5f;
// coordinator 2026-12-08 (a): the windows the master's memory of the old click moves. 30 ms, widened to 33 by the rule of the
// decision (up to where the difference falls under 0.1 dB, at most 50): v3_tick_noise (the tick and the noise lift the level
// into the limiter for longer) measured +0.21 dB at 26..31 ms, +0.15 at 32, +0.03 at 33, |d| <= 0.001 from 34 on.
constexpr int kEntryMs = 33;
constexpr float kEntryDb = 3.0f;           // coordinator 2026-12-08 (a)
constexpr int kEndSlackMs = 15;            // coordinator 2026-12-08 (c): was 5

struct Case
{
    const char* name;
    bool trigger;                          // trigger: noteOff is not sent (the old trigger ignores it anyway)
    bool frozen;                           // the text goes to LegacyRef.h (a case built by the test), else it is in Step2States.h
    std::function<std::string()> build;    // the state text at the time of the dump
};

std::shared_ptr<const bd::LayerSample> testSample()
{
    std::vector<float> pcm (static_cast<std::size_t> (std::lround (kSr * 0.04)));
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = 0.5f * std::sin (0.05f * static_cast<float> (i));
    return bd::makeSample (static_cast<int> (kSr), bd::f32ToB64 (pcm), "legacy ref hit", 0);
}

std::vector<Case> makeCases()
{
    std::vector<Case> c;
    // 1. the factory Start 808 in trigger
    c.push_back ({ "factory_trigger", true, true, [] {
        auto p = makeProcessor (kSr, kBlock);
        putStep4Default (*p);
        setPlain (*p, "playStyle", 0.0);
        return stateBytes (*p);
    } });
    // 2. the real step-2 state: every parameter moved, 4 pitch and 5 amp dots (the play style comes from the state: trigger)
    c.push_back ({ "step2_interesting", true, false, [] { return std::string (bd::test::step2_states::kInteresting); } });
    // 3. v3 with the sample layer (hit source = sample) and the noise layer, in note mode
    c.push_back ({ "v3_sample_noise", false, true, [] {
        auto p = makeProcessor (kSr, kBlock);
        putStep4Default (*p);
        p->setLayerSample (testSample());
        setPlain (*p, "hitSource", 2.0);
        setPlain (*p, "hitLevel", 0.9);
        setPlain (*p, "hitOffset", 1.5);
        setPlain (*p, "noiseLevel", 0.6);
        setPlain (*p, "noiseDecay", 80.0);
        p->pollParams();
        return stateBytes (*p);
    } });
    // 4. v3 with the tick (hit source = click) and the noise layer, in note mode
    c.push_back ({ "v3_tick_noise", false, true, [] {
        auto p = makeProcessor (kSr, kBlock);
        putStep4Default (*p);
        p->setLayerSample (testSample());   // stays in the state, the tick is the source
        setPlain (*p, "hitSource", 1.0);
        setPlain (*p, "hitLevel", 0.8);
        setPlain (*p, "clickDecay", 9.0);
        setPlain (*p, "noiseLevel", 0.4);
        p->pollParams();
        return stateBytes (*p);
    } });
    // 5. the Curve release in note mode: the key is held 300 ms, then released
    c.push_back ({ "curve_release_note", false, true, [] {
        auto p = makeProcessor (kSr, kBlock);
        putStep4Default (*p);
        setPlain (*p, "playStyle", 1.0);
        setPlain (*p, "ampRelMode", 0.0);
        p->pollParams();
        return stateBytes (*p);
    } });
    return c;
}

struct Measured
{
    std::vector<float> db;   // the RMS of both channels, 1 ms windows, from 0 to the end of the sound (+1 window)
    int endSample = 0;
};

// Load the state, wait for the takes, play note 33 (and release it after 300 ms in note mode), measure.
Measured play (const std::string& text, bool trigger)
{
    auto p = makeProcessor (kSr, kBlock);
    loadBytes (*p, text);
    p->pollParams();
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (5);
    while (! p->takeStore().hasCurrent (0))
    {
        if (std::chrono::steady_clock::now() > until)
        {
            REQUIRE (p->takeStore().renderNow (0));
            break;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }

    const int noteOffAt = static_cast<int> (std::lround (kNoteOffMs * kSr / 1000.0));
    std::vector<float> l, r;
    l.reserve (kTotal);
    r.reserve (kTotal);
    juce::AudioBuffer<float> buffer (2, kBlock);
    for (int pos = 0; pos < kTotal; pos += kBlock)
    {
        const int len = std::min (kBlock, kTotal - pos);
        juce::MidiBuffer midi;
        if (pos == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, kNote, (juce::uint8) 100), 0);
        if (! trigger && noteOffAt >= pos && noteOffAt < pos + len)
            midi.addEvent (juce::MidiMessage::noteOff (1, kNote), noteOffAt - pos);
        buffer.clear();
        juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, len);
        p->processBlock (view, midi);
        l.insert (l.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
        r.insert (r.end(), view.getReadPointer (1), view.getReadPointer (1) + len);
    }

    Measured m;
    for (int i = kTotal - 1; i >= 0; --i)
        if (std::abs (l[static_cast<std::size_t> (i)]) >= kSilent || std::abs (r[static_cast<std::size_t> (i)]) >= kSilent)
        {
            m.endSample = i + 1;
            break;
        }
    const int windows = (m.endSample + kWindow - 1) / kWindow + 1;
    for (int w = 0; w < windows; ++w)
    {
        double sum = 0.0;
        for (int i = w * kWindow; i < (w + 1) * kWindow && i < kTotal; ++i)
            sum += 0.5 * (double (l[static_cast<std::size_t> (i)]) * l[static_cast<std::size_t> (i)]
                          + double (r[static_cast<std::size_t> (i)]) * r[static_cast<std::size_t> (i)]);
        const double db = 10.0 * std::log10 (sum / kWindow + 1e-12);
        m.db.push_back (static_cast<float> (std::max (db, -120.0)));
    }
    return m;
}

// coordinator 2026-12-08 (b): the time of the old hold mark of a state text (a v3 Spec with a mark), else -1. v1/v2 have no mark.
double oldHoldMs (const std::string& text)
{
    const auto xml = juce::XmlDocument::parse (juce::String::fromUTF8 (text.data(), static_cast<int> (text.size())));
    if (xml == nullptr || xml->getIntAttribute ("version", 0) < 3)
        return -1.0;
    const auto* spec = xml->getChildByName ("Spec");
    if (spec == nullptr)
        return -1.0;
    std::string error;
    const bd::SoundSpec c = bd::fromJson (bd::json::parse (spec->getStringAttribute ("json").toStdString(), error));
    if (! error.empty() || c.ampHold < 1 || c.ampHold >= static_cast<int> (c.amp.size()))
        return -1.0;
    return c.amp[static_cast<std::size_t> (c.ampHold)].t;
}

// coordinator 2026-12-08 (b): the v4 sustain (time, level) the state is moved to on load.
std::pair<double, double> newSustain (const std::string& text)
{
    auto p = makeProcessor (kSr, kBlock);
    loadBytes (*p, text);
    return { getPlain (*p, "envSustainMs"), getPlain (*p, "envSustainLevel") };
}

void dumpHeader (const std::vector<Case>& cases, const std::vector<std::string>& texts, const std::vector<Measured>& ms)
{
    std::string out;
    out += "//BEGIN LegacyRef.h\n";
    out += "// The reference of test_plugin_legacy_ref.cpp: taken from the OLD processor (before the new voice), do not edit.\n";
    out += "// Per case: the frozen state text (\"\" = the test builds it), the end of the sound in samples (|x| < 1e-5 for good),\n";
    out += "// the RMS of both channels in dB, windows of 1 ms (48 kHz) from the note on. Generated by BADOOM_DUMP_LEGACY_REF=1.\n";
    out += "#pragma once\n\nnamespace bd::test::legacy_ref\n{\n";
    out += "struct Ref\n{\n    const char* name;\n    const char* state;\n    int endSample;\n    int windows;\n    const float* db;\n};\n\n";
    for (std::size_t i = 0; i < cases.size(); ++i)
    {
        out += "inline constexpr float kDb" + std::to_string (i) + "[] = {\n";
        char buf[32];
        for (std::size_t w = 0; w < ms[i].db.size(); ++w)
        {
            std::snprintf (buf, sizeof buf, "%.3ff,", ms[i].db[w]);
            out += buf;
            out += (w % 12 == 11 || w + 1 == ms[i].db.size()) ? "\n" : " ";
        }
        out += "};\n\n";
    }
    for (std::size_t i = 0; i < cases.size(); ++i)
        if (cases[i].frozen)
            out += "inline constexpr const char* kState" + std::to_string (i) + " =\nR\"xml(" + texts[i] + ")xml\";\n\n";
    out += "inline constexpr int kCount = " + std::to_string (cases.size()) + ";\n";
    out += "inline constexpr Ref kRefs[] = {\n";
    for (std::size_t i = 0; i < cases.size(); ++i)
        out += std::string ("    { \"") + cases[i].name + "\", " + (cases[i].frozen ? "kState" + std::to_string (i) : std::string ("\"\""))
               + ", " + std::to_string (ms[i].endSample) + ", " + std::to_string (ms[i].db.size()) + ", kDb" + std::to_string (i) + " },\n";
    out += "};\n}\n//END LegacyRef.h\n";
    std::fputs (out.c_str(), stderr);
}
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_legacyref_old_projects_sound_as_before")
{
    const auto cases = makeCases();

    if (const char* dump = std::getenv ("BADOOM_DUMP_LEGACY_REF"); dump != nullptr && std::string (dump) == "1")
    {
        std::vector<std::string> texts;
        std::vector<Measured> ms;
        for (const auto& c : cases)
        {
            texts.push_back (c.build());
            ms.push_back (play (texts.back(), c.trigger));
        }
        dumpHeader (cases, texts, ms);
        SUCCEED ("reference printed to stderr");
        return;
    }

    namespace lr = bd::test::legacy_ref;
    REQUIRE (lr::kCount == static_cast<int> (cases.size()));
    for (std::size_t i = 0; i < cases.size(); ++i)
    {
        const auto& c = cases[i];
        const auto& ref = lr::kRefs[i];
        INFO (c.name);
        REQUIRE (std::string (ref.name) == c.name);
        REQUIRE (ref.windows > 100);

        const std::string text = c.frozen ? std::string (ref.state) : c.build();
        REQUIRE (! text.empty());
        const auto now = play (text, c.trigger);

        // the end: not later than the reference + 15 ms (coordinator 2026-12-08 (c): length = ts + 10, PLAN v3.1 C2; was 5 ms)
        CHECK (now.endSample <= ref.endSample + kEndSlackMs * kWindow);

        // the windows: from 1 ms to the release (note) or to min(reference end, new end) minus 15 ms (trigger; coordinator
        // 2026-12-08 (c), was the reference end minus 5 ms)
        const int refEndMs = (ref.endSample + kWindow - 1) / kWindow;
        const int nowEndMs = (now.endSample + kWindow - 1) / kWindow;
        int limit = c.trigger ? std::min (refEndMs, nowEndMs) - kEndSlackMs : kNoteOffMs;
        // coordinator 2026-12-08 (b): the changes PLAN v3.1 §3 allows, compared up to the sustain point
        const auto [sustainMs, sustainLevel] = newSustain (text);
        const double holdMs = oldHoldMs (text);
        if (! c.trigger && holdMs > 0.0 && std::abs (sustainMs - holdMs) > 0.05)
            limit = std::min (limit, static_cast<int> (holdMs));   // a held key: the old hold mark is no longer the sustain
        if (c.trigger && sustainLevel > 0.0)
            limit = std::min (limit, static_cast<int> (sustainMs));   // a non-drum trigger preset: the dots after S are gone
        // coordinator 2026-12-08 (d, R1): the layers of the plugin path (the tick, the sample lane, the noise with an attack
        // under 0.5 ms) now end on their own 0.5 ms half cosine (owner: no click at any end of the sound), where the old sound
        // stopped on a step: a click, as the old start of (a). The windows from 1.5 ms before the end of such a layer to 25 ms after it
        // (the limiter lookahead and its memory of the old click, measured 1 ms before .. 22-25 ms after) allow 1 dB, and the new sound is not quieter there by more than 1 dB. The
        // entry windows keep (a), everything else 0.1 dB. The reference is not taken again.
        std::vector<std::pair<int, int>> layerEnds;   // [from, to] in ms (windows)
        {
            auto q = makeProcessor (kSr, kBlock);
            loadBytes (*q, text);
            q->pollParams();
            const bd::KickParams k = bd::buildKick (q->currentSpec(), 0);
            const auto add = [&layerEnds] (double endMs)
            { layerEnds.push_back ({ static_cast<int> (std::floor (endMs - 1.5)), static_cast<int> (std::ceil (endMs + 25.0)) }); };
            if (k.mixed && k.click.level > 0 && k.click.source == bd::ClickSource::Synth)
                add (k.click.offset + 1.4 * k.click.synth.decay);
            if (k.mixed && k.sample.level > 0 && k.sample.captured)
                add (k.sample.offset + static_cast<double> (k.sample.captured->pcm.size()) / 48.0);
            if (k.mixed && k.noise.level > 0 && ! k.noise.whole && k.noise.attack < 0.5)
                add (k.noise.attack + k.noise.hold + k.noise.decay * 5.0 / 3.0);   // the grain falls under 1e-5 there
        }
        const auto atLayerEnd = [&layerEnds] (int w)
        {
            return std::any_of (layerEnds.begin(), layerEnds.end(), [w] (const auto& e) { return w >= e.first && w <= e.second; });
        };
        int compared = 0, worstAt = -1, entryAt = -1, layerAt = -1;
        float worst = 0.0f, entryWorst = 0.0f, entryQuieter = 0.0f, layerWorst = 0.0f, layerQuieter = 0.0f;
        for (int w = 1; w < limit && w < ref.windows && w < static_cast<int> (now.db.size()); ++w)
        {
            if (ref.db[w] <= -60.0f)
                continue;
            ++compared;
            const float signedD = now.db[static_cast<std::size_t> (w)] - ref.db[w];
            const float d = std::abs (signedD);
            if (w < kEntryMs)
            {
                // coordinator 2026-12-08 (a): the entry windows
                if (d > entryWorst)
                {
                    entryWorst = d;
                    entryAt = w;
                }
                entryQuieter = std::max (entryQuieter, -signedD);
                continue;
            }
            if (atLayerEnd (w))
            {
                // coordinator 2026-12-08 (d, R1): the end of a layer
                if (d > layerWorst)
                {
                    layerWorst = d;
                    layerAt = w;
                }
                layerQuieter = std::max (layerQuieter, -signedD);
                continue;
            }
            if (d > worst)
            {
                worst = d;
                worstAt = w;
            }
        }
        INFO ("windows compared " << compared << " (up to " << limit << " ms), worst " << worst << " dB at " << worstAt
              << " ms, entry worst " << entryWorst << " dB at " << entryAt << " ms, entry quieter by " << entryQuieter
              << " dB, end now " << now.endSample << " ref " << ref.endSample << "; layer ends " << layerEnds.size()
              << ", worst " << layerWorst << " dB at " << layerAt << " ms, quieter by " << layerQuieter << " dB");
        REQUIRE (compared >= 50);
        CHECK (worst <= 0.1f);
        CHECK (entryWorst <= kEntryDb);      // coordinator 2026-12-08 (a)
        CHECK (entryQuieter <= 0.1f);        // coordinator 2026-12-08 (a): never quieter than before
        CHECK (layerWorst <= 1.0f);          // coordinator 2026-12-08 (d, R1)
        CHECK (layerQuieter <= 1.0f);        // coordinator 2026-12-08 (d, R1)
    }
}
