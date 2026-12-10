// Step 5 (W2-A): the extra release points in the processor. They live in curves_ (setCurves with points), are saved and
// loaded with the state (version stays 4, the JSON "pts" only when there are some), reach the voice and the preview voice
// through plain atomics (the release seqlock), and a change of the points alone moves curvesVersion but renders nothing.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "Step2States.h"
#include "core/release_curve.h"
#include "core/sound.h"
#include "plugin/PluginProcessor.h"
#include "plugin/StateCodec.h"

using namespace bd::test::plugin_support;

namespace
{
namespace st = bd::plugin::state;
using Pts = std::vector<bd::RelPt>;

constexpr int kBlock = 512;
constexpr int kNote = 33;   // the root (semi 0)

// Values the editor makes (relInsert rounds u and k to 0.001, c to 0.01): the JSON carries them exactly.
const Pts kTwo { { 0.25, 0.6, -0.2 }, { 0.62, 0.15, 0.35 } };

std::uint64_t fnv1a (const std::string& s)
{
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const unsigned char ch : s)
    {
        h ^= ch;
        h *= 0x100000001b3ull;
    }
    return h;
}

void setPoints (bd::plugin::Processor& p, const Pts& pts)
{
    const auto c = p.curves();
    p.setCurves (c.pitch, c.amp, c.ampHold, c.release.c, pts);
}

// Release 200 ms, the root rendered now. Note style (the key down holds the note).
void prepareSound (bd::plugin::Processor& p)
{
    setPlain (p, "envReleaseMs", 200.0);
    setPlain (p, "playStyle", 1);
    p.pollParams();
    REQUIRE (p.takeStore().renderNow (0));
    REQUIRE (p.takeStore().hasCurrent (0));
}

// The left channel: a MIDI note down at 0, up at the start of block upBlock, `blocks` blocks in all.
std::vector<float> renderNote (bd::plugin::Processor& p, int upBlock, int blocks)
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer (2, kBlock);
    for (int k = 0; k < blocks; ++k)
    {
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, kNote, (juce::uint8) 100), 0);
        if (k == upBlock)
            midi.addEvent (juce::MidiMessage::noteOff (1, kNote), 0);
        buffer.clear();
        p.processBlock (buffer, midi);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + kBlock);
    }
    return out;
}

// The preview voice: the snapshot take pressed at 0 and let go at the start of block upBlock (with or without points).
std::vector<float> renderPreview (bd::plugin::Processor& p, const std::shared_ptr<const bd::NoteTake>& take, const Pts& pts,
                                  int upBlock, int blocks)
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer (2, kBlock);
    const double relC = p.curves().release.c;
    for (int k = 0; k < blocks; ++k)
    {
        if (k == 0)
            REQUIRE (p.previewSnapshot (take, 200.0, relC, pts, bd::PlayStyle::note, true));
        if (k == upBlock)
            REQUIRE (p.previewSnapshot ({}, 200.0, relC, pts, bd::PlayStyle::note, false));
        juce::MidiBuffer midi;
        buffer.clear();
        p.processBlock (buffer, midi);
        p.collectPreview();
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + kBlock);
    }
    return out;
}

float maxDiff (const std::vector<float>& a, const std::vector<float>& b, std::size_t from, std::size_t to)
{
    float d = 0.0f;
    for (std::size_t i = from; i < to && i < a.size() && i < b.size(); ++i)
        d = std::max (d, std::abs (a[i] - b[i]));
    return d;
}
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_state_round_trip_keeps_two_points_exactly")
{
    auto a = makeProcessor();
    setPoints (*a, kTwo);
    REQUIRE (a->curves().release.pts == kTwo);
    REQUIRE (a->currentSpec().release.pts == kTwo);   // the spec the worker gets carries them too

    const auto bytes = stateBytes (*a);
    CHECK (bytes.rfind ("<Badoom version=\"4\">", 0) == 0);   // decision D1: the version stays 4
    CHECK (bytes.find ("&quot;pts&quot;") != std::string::npos);

    auto b = makeProcessor();
    loadBytes (*b, bytes);
    CHECK (b->curves().release.pts == kTwo);   // exact (RelPt ==, double ==)
    CHECK (b->curves().release.c == a->curves().release.c);
    CHECK (stateBytes (*b) == bytes);

    // The codec alone.
    st::Snapshot snap;
    REQUIRE (st::decode (bytes.data(), bytes.size(), snap));
    CHECK (snap.curves.release.pts == kTwo);
    CHECK (st::encode (snap) == bytes);

    // The points go again when set to none, and the state is the one without points.
    auto fresh = makeProcessor();
    setPoints (*b, {});
    CHECK (b->curves().release.pts.empty());
    CHECK (stateBytes (*b) == stateBytes (*fresh));
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_state_without_points_is_the_same_bytes_as_before")
{
    // The v4 bytes of the step-2 fixtures as the build before W2-A wrote them (plugin-step5 86495e4, the test
    // plugin_step2real_reencoded_as_v4_keeps_all_values_and_curves): length and FNV-1a 64 of the whole text.
    struct Case
    {
        const char* name;
        const char* text;
        std::size_t size;
        std::uint64_t hash;
    };
    const Case cases[] = { { "fresh", bd::test::step2_states::kFresh, 3873, 0x3b181625d62b1b90ull },
                           { "interesting", bd::test::step2_states::kInteresting, 4021, 0xf7bae79b40c4e066ull } };
    for (const auto& c : cases)
    {
        INFO (c.name);
        const std::string text = c.text;
        st::Snapshot snap;
        REQUIRE (st::decode (text.data(), text.size(), snap));
        CHECK (snap.curves.release.pts.empty());
        const auto v4 = st::encode (snap);
        CHECK (v4.find ("pts") == std::string::npos);
        CHECK (v4.size() == c.size);
        CHECK (fnv1a (v4) == c.hash);

        // Through the processor: the same bytes.
        auto p = makeProcessor();
        loadBytes (*p, text);
        CHECK (stateBytes (*p) == v4);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_old_state_with_points_in_its_json_loads_none")
{
    // Only a v4 state holds release points: a v1-v3 text that has some in its JSON (a hand-made or broken one) plays without.
    auto a = makeProcessor();
    setPoints (*a, kTwo);
    std::string bytes = stateBytes (*a);
    const auto at = bytes.find ("version=\"4\"");
    REQUIRE (at != std::string::npos);
    bytes.replace (at, 11, "version=\"3\"");
    st::Snapshot snap;
    REQUIRE (st::decode (bytes.data(), bytes.size(), snap));
    CHECK (snap.curves.release.pts.empty());
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_points_only_bump_the_version_and_render_nothing")
{
    auto p = makeProcessor();
    prepareSound (*p);
    const auto gen0 = p->takeStore().generation();
    const auto v0 = p->curvesVersion();

    setPoints (*p, kTwo);
    CHECK (p->curvesVersion() == v0 + 1);
    p->pollParams();
    CHECK (p->takeStore().generation() == gen0);   // no new render

    setPoints (*p, kTwo);   // the same points: nothing moves
    CHECK (p->curvesVersion() == v0 + 1);

    // Points from outside are cleaned (relNormalize): unsorted, out of range and too many become what a project reads back.
    Pts messy { { 0.9, 2.0, 0.0 }, { 0.1, 0.5, -3.0 }, { 0.5, 0.5, 0.0 }, { 0.51, 0.4, 0.0 } };
    setPoints (*p, messy);
    Pts clean = messy;
    bd::relNormalize (clean);
    CHECK (p->curves().release.pts == clean);
    CHECK (p->curvesVersion() == v0 + 2);
    p->pollParams();
    CHECK (p->takeStore().generation() == gen0);

    // The 4-argument form means no points.
    const auto c = p->curves();
    p->setCurves (c.pitch, c.amp, c.ampHold, c.release.c);
    CHECK (p->curves().release.pts.empty());
    CHECK (p->curvesVersion() == v0 + 3);
    p->pollParams();
    CHECK (p->takeStore().generation() == gen0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_points_change_the_release_the_voice_plays")
{
    // Key up at ~320 ms (block 30), release 200 ms: the release ends by block 30 + 19; 60 blocks hold it all.
    constexpr int up = 30, blocks = 60;
    const auto upAt = static_cast<std::size_t> (up * kBlock);
    const auto relEnd = upAt + static_cast<std::size_t> (200 * 48);

    auto plain = makeProcessor();
    prepareSound (*plain);
    const auto a = renderNote (*plain, up, blocks);

    auto withPts = makeProcessor();
    prepareSound (*withPts);
    setPoints (*withPts, { { 0.3, 0.9, 0.0 } });   // the release stays high longer than the bent single segment
    const auto b = renderNote (*withPts, up, blocks);

    REQUIRE (a.size() == b.size());
    CHECK (maxDiff (a, b, 0, upAt) == 0.0f);          // the same until the key goes up
    CHECK (maxDiff (a, b, upAt, relEnd) > 0.01f);     // the release differs
    CHECK (maxDiff (a, b, relEnd + 512, a.size()) == 0.0f);   // both silent after the release

    // Points set and taken away again: bit for bit the sound without points (the seqlock carries the "none" too).
    auto back = makeProcessor();
    prepareSound (*back);
    setPoints (*back, { { 0.3, 0.9, 0.0 } });
    {
        juce::AudioBuffer<float> buffer (2, kBlock);
        juce::MidiBuffer midi;
        back->processBlock (buffer, midi);   // the audio thread takes the points
    }
    setPoints (*back, {});
    const auto c = renderNote (*back, up, blocks);
    CHECK (maxDiff (a, c, 0, a.size()) == 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_relpts_preview_voice_plays_the_points")
{
    constexpr int up = 20, blocks = 50;
    const auto upAt = static_cast<std::size_t> (up * kBlock);
    const auto relEnd = upAt + static_cast<std::size_t> (200 * 48);

    auto p = makeProcessor();
    prepareSound (*p);
    const std::shared_ptr<const bd::NoteTake> take (bd::buildNoteTake (p->currentSpec(), 0));
    const auto a = renderPreview (*p, take, {}, up, blocks);

    auto q = makeProcessor();
    prepareSound (*q);
    const auto b = renderPreview (*q, take, { { 0.3, 0.9, 0.0 } }, up, blocks);

    REQUIRE (a.size() == b.size());
    CHECK (maxDiff (a, b, 0, upAt) == 0.0f);
    CHECK (maxDiff (a, b, upAt, relEnd) > 0.01f);

    // The old form (no points) is the same as an empty list.
    auto r = makeProcessor();
    prepareSound (*r);
    std::vector<float> c;
    {
        juce::AudioBuffer<float> buffer (2, kBlock);
        const double relC = r->curves().release.c;
        for (int k = 0; k < blocks; ++k)
        {
            if (k == 0)
                REQUIRE (r->previewSnapshot (take, 200.0, relC, bd::PlayStyle::note, true));
            if (k == up)
                REQUIRE (r->previewSnapshot ({}, 200.0, relC, bd::PlayStyle::note, false));
            juce::MidiBuffer midi;
            buffer.clear();
            r->processBlock (buffer, midi);
            r->collectPreview();
            c.insert (c.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + kBlock);
        }
    }
    CHECK (maxDiff (a, c, 0, a.size()) == 0.0f);
}
