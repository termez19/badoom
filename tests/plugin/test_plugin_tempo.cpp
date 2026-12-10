// W4-C: the glide time follows the host tempo. A fake play head gives the tempo; the processor works out the glide
// time once per block (effectiveGlideMsForTest) and the voice uses it for the next glide.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr int kNoteA = 33;                       // semi 0
constexpr int kNoteB = 45;                       // an octave up
constexpr int kNote14 = 4;                       // glideNote index of 1/4
constexpr int kNote116 = 10;                     // glideNote index of 1/16

// A host play head: a tempo (or none), or no position at all.
struct FakePlayHead : juce::AudioPlayHead
{
    bool hasPosition = true;
    juce::Optional<double> bpm;

    juce::Optional<PositionInfo> getPosition() const override
    {
        if (! hasPosition)
            return {};
        PositionInfo info;
        info.setBpm (bpm);
        return info;
    }
};

// The host loop: blocks of a fixed size, the left channel is collected, notes are fired at block starts.
struct Rig
{
    std::unique_ptr<bd::plugin::Processor> p;
    FakePlayHead head;
    double sr;
    int block;
    juce::AudioBuffer<float> buffer;

    explicit Rig (double sampleRate = 48000.0, int blockSize = 128)
        : p (makeProcessor (sampleRate, blockSize, 2)), sr (sampleRate), block (blockSize), buffer (2, blockSize)
    {
        setPlain (*p, "wave", 0.0);
        setPlain (*p, "glideMode", 1.0);   // legato
        p->pollParams();
    }

    void attachHead() { p->setPlayHead (&head); }

    void one (const juce::MidiBuffer& midi = {}, std::vector<float>* out = nullptr)
    {
        juce::MidiBuffer m (midi);
        buffer.clear();
        p->processBlock (buffer, m);
        if (out != nullptr)
            out->insert (out->end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
    }

    void blocks (int count, std::vector<float>* out = nullptr)
    {
        for (int i = 0; i < count; ++i)
            one ({}, out);
    }

    int blocksFor (double ms) const { return static_cast<int> (std::lround (ms * sr / 1000.0 / block)); }

    bool waitFor (int note)
    {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (3);
        while (! p->takeStore().hasCurrent (note - kNoteA))
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }
        return true;
    }

    // Requests the takes of a note (the first note-on only asks for them), waits, and silences the voice.
    void warm (int note)
    {
        juce::MidiBuffer on, off;
        on.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
        off.addEvent (juce::MidiMessage::controllerEvent (1, 120, 0), 0);
        one (on);
        REQUIRE (waitFor (note));
        one (off);
        blocks (4);
    }

    double glideMs() const { return p->effectiveGlideMsForTest(); }
};

juce::MidiBuffer noteOnBuf (int note)
{
    juce::MidiBuffer m;
    m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
    return m;
}

// Plays A, then B legato, and keeps both held. The play head, sync and glide settings are the caller's.
std::vector<float> playLegato (Rig& r, double totalMs, const std::function<void()>& beforeB = {})
{
    r.warm (kNoteA);
    r.warm (kNoteB);
    std::vector<float> out;
    r.one (noteOnBuf (kNoteA), &out);
    r.blocks (r.blocksFor (200.0), &out);
    if (beforeB)
        beforeB();
    r.one (noteOnBuf (kNoteB), &out);
    r.blocks (r.blocksFor (totalMs), &out);
    return out;
}

float maxDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    REQUIRE (a.size() == b.size());
    float m = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_100_bpm_quarter_note_is_600_ms")
{
    Rig r;
    r.attachHead();
    r.head.bpm = 100.0;
    setPlain (*r.p, "glideSync", 1.0);
    setPlain (*r.p, "glideNote", kNote14);
    r.one();
    CHECK (r.glideMs() == 600.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_no_play_head_uses_120_bpm")
{
    Rig r;   // no play head set
    setPlain (*r.p, "glideSync", 1.0);
    setPlain (*r.p, "glideNote", kNote116);
    r.one();
    CHECK (r.glideMs() == 125.0);
    setPlain (*r.p, "glideNote", kNote14);
    r.one();
    CHECK (r.glideMs() == 500.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_play_head_without_a_tempo_uses_120_bpm")
{
    Rig r;
    r.attachHead();
    setPlain (*r.p, "glideSync", 1.0);
    setPlain (*r.p, "glideNote", kNote116);

    r.head.bpm = {};
    r.one();
    CHECK (r.glideMs() == 125.0);

    r.head.hasPosition = false;   // a host that gives no position at all
    r.head.bpm = 60.0;
    r.one();
    CHECK (r.glideMs() == 125.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_unusable_tempo_uses_120_bpm")
{
    Rig r;
    r.attachHead();
    setPlain (*r.p, "glideSync", 1.0);
    setPlain (*r.p, "glideNote", kNote116);

    for (const double bad : { 0.0, -90.0, 5000.0, 9.99, std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity() })
    {
        INFO ("bpm " << bad);
        r.head.bpm = bad;
        r.one();
        CHECK (r.glideMs() == 125.0);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_sync_off_keeps_the_glide_time")
{
    Rig r;
    r.attachHead();
    r.head.bpm = 100.0;
    setPlain (*r.p, "glideSync", 0.0);
    setPlain (*r.p, "glideNote", kNote14);
    setPlain (*r.p, "glideMs", 333.0);
    r.one();
    CHECK (r.glideMs() == 333.0);
    setPlain (*r.p, "glideSync", 1.0);
    r.one();
    CHECK (r.glideMs() == 600.0);
    setPlain (*r.p, "glideSync", 0.0);
    r.one();
    CHECK (r.glideMs() == 333.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_change_between_blocks_follows_the_host")
{
    Rig r;
    r.attachHead();
    setPlain (*r.p, "glideSync", 1.0);
    setPlain (*r.p, "glideNote", kNote14);
    for (const double bpm : { 120.0, 60.0, 240.0, 90.0 })
    {
        r.head.bpm = bpm;
        r.one();
        CHECK (r.glideMs() == 60000.0 / bpm);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_change_between_two_notes_changes_the_second_glide")
{
    Rig synced;
    synced.attachHead();
    synced.head.bpm = 120.0;
    setPlain (*synced.p, "glideSync", 1.0);
    setPlain (*synced.p, "glideNote", kNote14);
    synced.p->pollParams();
    const auto got = playLegato (synced, 1500.0, [&synced] {
        synced.head.bpm = 60.0;   // 1/4 is now 1000 ms
    });

    Rig plain;
    setPlain (*plain.p, "glideSync", 0.0);
    setPlain (*plain.p, "glideMs", 1000.0);
    plain.p->pollParams();
    const auto want1000 = playLegato (plain, 1500.0);
    CHECK (maxDiff (got, want1000) <= 1e-6f);

    Rig fast;
    setPlain (*fast.p, "glideSync", 0.0);
    setPlain (*fast.p, "glideMs", 500.0);
    fast.p->pollParams();
    const auto want500 = playLegato (fast, 1500.0);
    CHECK (maxDiff (got, want500) > 0.01f);   // the tempo change really mattered
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_tempo_legato_sync_quarter_at_120_equals_500_ms_glide")
{
    Rig synced (48000.0, 128);
    synced.attachHead();
    synced.head.bpm = 120.0;
    setPlain (*synced.p, "glideSync", 1.0);
    setPlain (*synced.p, "glideNote", kNote14);
    synced.p->pollParams();
    const auto a = playLegato (synced, 1200.0);

    const auto plainRun = [] (double ms) {
        Rig r (48000.0, 128);
        r.attachHead();
        r.head.bpm = 120.0;
        setPlain (*r.p, "glideSync", 0.0);
        setPlain (*r.p, "glideMs", ms);
        r.p->pollParams();
        return playLegato (r, 1200.0);
    };

    const auto b = plainRun (500.0);
    CHECK (maxDiff (a, b) <= 1e-6f);

    // The check has teeth: a glide that is shorter or longer by 5 ms is a different signal, and so is no glide.
    CHECK (maxDiff (a, plainRun (495.0)) > 1e-4f);
    CHECK (maxDiff (a, plainRun (505.0)) > 1e-4f);
    CHECK (maxDiff (a, plainRun (0.0)) > 0.01f);
}
