// W6-A: the audio thread never allocates. The global operator new/delete of this runner are replaced by malloc/free
// versions that count only while a thread_local flag is set (around processBlock, on the test thread). Every other
// thread, and every other test, goes through plain malloc/free unchanged.
//
// Not covered: direct malloc/free calls (std::malloc in a library) and locks or IO. Locks and IO are covered by the
// take_store_ tests and by review; this test sees C++ heap use only.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/sample.h"
#include "core/sound.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"

namespace bd_rt
{
// Constant-initialised, trivially destructible: reading it never allocates, on any thread, at any time.
thread_local bool tInAudio = false;
std::atomic<std::size_t> gAllocs { 0 };
std::atomic<std::size_t> gFrees { 0 };
std::atomic<std::size_t> gLastSize { 0 };

inline void* take (std::size_t n)
{
    if (tInAudio)
    {
        gAllocs.fetch_add (1, std::memory_order_relaxed);
        gLastSize.store (n, std::memory_order_relaxed);
    }
    return std::malloc (n != 0 ? n : 1);
}

inline void* takeAligned (std::size_t n, std::size_t align)
{
    if (tInAudio)
    {
        gAllocs.fetch_add (1, std::memory_order_relaxed);
        gLastSize.store (n, std::memory_order_relaxed);
    }
    void* p = nullptr;
    if (::posix_memalign (&p, std::max (align, sizeof (void*)), n != 0 ? n : 1) != 0)
        return nullptr;
    return p;
}

inline void give (void* p) noexcept
{
    if (p == nullptr)
        return;
    if (tInAudio)
        gFrees.fetch_add (1, std::memory_order_relaxed);
    std::free (p);
}

struct AudioScope
{
    AudioScope() noexcept { tInAudio = true; }
    ~AudioScope() { tInAudio = false; }
};

void reset() noexcept
{
    gAllocs.store (0);
    gFrees.store (0);
    gLastSize.store (0);
}
}

// The replaceable global allocation functions, all variants (C++20). Memory from the aligned ones is freed with free()
// as well (posix_memalign), so any delete variant may release any new variant.
void* operator new (std::size_t n)
{
    if (void* p = bd_rt::take (n))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n)
{
    if (void* p = bd_rt::take (n))
        return p;
    throw std::bad_alloc();
}
void* operator new (std::size_t n, const std::nothrow_t&) noexcept { return bd_rt::take (n); }
void* operator new[] (std::size_t n, const std::nothrow_t&) noexcept { return bd_rt::take (n); }
void* operator new (std::size_t n, std::align_val_t a)
{
    if (void* p = bd_rt::takeAligned (n, static_cast<std::size_t> (a)))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n, std::align_val_t a)
{
    if (void* p = bd_rt::takeAligned (n, static_cast<std::size_t> (a)))
        return p;
    throw std::bad_alloc();
}
void* operator new (std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept
{
    return bd_rt::takeAligned (n, static_cast<std::size_t> (a));
}
void* operator new[] (std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept
{
    return bd_rt::takeAligned (n, static_cast<std::size_t> (a));
}

void operator delete (void* p) noexcept { bd_rt::give (p); }
void operator delete[] (void* p) noexcept { bd_rt::give (p); }
void operator delete (void* p, std::size_t) noexcept { bd_rt::give (p); }
void operator delete[] (void* p, std::size_t) noexcept { bd_rt::give (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { bd_rt::give (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { bd_rt::give (p); }
void operator delete (void* p, std::align_val_t) noexcept { bd_rt::give (p); }
void operator delete[] (void* p, std::align_val_t) noexcept { bd_rt::give (p); }
void operator delete (void* p, std::size_t, std::align_val_t) noexcept { bd_rt::give (p); }
void operator delete[] (void* p, std::size_t, std::align_val_t) noexcept { bd_rt::give (p); }
void operator delete (void* p, std::align_val_t, const std::nothrow_t&) noexcept { bd_rt::give (p); }
void operator delete[] (void* p, std::align_val_t, const std::nothrow_t&) noexcept { bd_rt::give (p); }

using namespace bd::test::plugin_support;

namespace
{
struct alignas (64) Wide
{
    char bytes[64];
};

// A host play head whose tempo the test changes between blocks (a tempo, none, or one the processor must refuse).
struct TempoHead : juce::AudioPlayHead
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

struct Scenario
{
    double sr = 48000.0;
    int block = 512;
    int channels = 2;
    int blocks = 200;
    int glideMode = 1;     // 0 off, 1 legato, 2 always
    int playStyle = 1;     // 0 trigger, 1 note
    bool cycleGlide = false;
};

bool waitCurrent (bd::plugin::Processor& p, int semi)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (3);
    while (! p.takeStore().hasCurrent (semi))
    {
        if (std::chrono::steady_clock::now() > until)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    return true;
}

// One processBlock under the allocation counter. The MIDI buffer and the buffer view are made before the scope.
void processCounted (bd::plugin::Processor& p, juce::AudioBuffer<float>& buffer, int len, juce::MidiBuffer& midi,
                     float& peak, bool& finite)
{
    juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), len);
    {
        bd_rt::AudioScope scope;
        p.processBlock (view, midi);
    }
    for (int c = 0; c < view.getNumChannels(); ++c)
        for (int i = 0; i < len; ++i)
        {
            const float v = view.getSample (c, i);
            finite = finite && std::isfinite (v);
            peak = std::max (peak, std::abs (v));
        }
}

void runScenario (const Scenario& sc)
{
    auto processor = makeProcessor (sc.sr, sc.block, sc.channels);
    auto& p = *processor;
    setPlain (p, "glideMode", sc.glideMode);
    setPlain (p, "playStyle", sc.playStyle);
    p.pollParams();

    TempoHead head;
    head.bpm = 100.0;
    p.setPlayHead (&head);

    juce::AudioBuffer<float> buffer (sc.channels, sc.block);
    float peak = 0.0f;
    bool finite = true;
    std::uint32_t rng = 12345u;
    const auto next = [&rng] (int n) {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
    };

    // Warm-up: first notes (the voice and the take request path), one render change and its published takes.
    for (int k = 0; k < 40; ++k)
    {
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 0);
        if (k == 5)
            midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), 0);
        if (k == 20)
            midi.addEvent (juce::MidiMessage::noteOff (1, 45), 0);
        processCounted (p, buffer, sc.block, midi, peak, finite);
        if (k == 10)
        {
            setPlain (p, "dirtAmount", 30.0);
            p.pollParams();
            waitCurrent (p, 0);
        }
    }

    const auto gen0 = p.takeStore().generation();
    peak = 0.0f;
    bd_rt::reset();

    std::uint32_t relRng = 777u;   // its own stream: the release automation does not move the MIDI draws above
    const auto relNext = [&relRng] (int n) {
        relRng = relRng * 1664525u + 1013904223u;
        return static_cast<int> ((relRng >> 8) % static_cast<std::uint32_t> (n));
    };

    std::vector<int> down;
    for (int k = 0; k < sc.blocks; ++k)
    {
        // The amp release of the voice: mode and time automated between blocks (0 and 2000 are the ends of the range).
        if (k % 3 == 1)
            setPlain (p, "ampRelMode", relNext (2));
        if (k % 4 == 2)
            setPlain (p, "ampRelMs", relNext (5) == 0 ? 0.0 : (relNext (5) == 0 ? 2000.0 : 0.1 * relNext (20001)));
        // Step 4 (W4-A, PLAN v3.1 C5): the release the voice plays is envReleaseMs (0.5 and 4000 are the ends of the range);
        // the legacy rows above stay automated (dead, but a host may still move them).
        if (k % 5 == 4)
            setPlain (p, "envReleaseMs", relNext (5) == 0 ? 0.5 : (relNext (5) == 0 ? 4000.0 : 0.5 + 0.1 * relNext (39996)));
        // Between blocks, like a host: parameter changes and the message-thread poll, never inside processBlock.
        if (k % 25 == 3)
            setPlain (p, "wave", next (4));
        if (k % 31 == 7)
            setPlain (p, "dirtAmount", next (101));
        if (k % 29 == 11)
            setPlain (p, "subDb", -36.0 + next (37));
        if (k % 17 == 5)
            setPlain (p, "outDb", -24.0 + next (31));
        if (k % 19 == 9)
            setPlain (p, "glideMs", next (400));
        if (k % 41 == 13)
            setPlain (p, "length", 300 + next (1500));
        if (sc.cycleGlide && k % 23 == 1)
            setPlain (p, "glideMode", next (3));
        if (k % 47 == 17)
            setPlain (p, "playStyle", next (2));
        if (k % 23 == 9)
            setPlain (p, "outCeiling", (k / 23) % 2 == 0 ? -0.3 : -6.0);   // the ceiling the fade is ducked under
        // Glide tied to the tempo: sync and note value toggled, the tempo moving, missing or unusable.
        if (k % 13 == 4)
            setPlain (p, "glideSync", next (2));
        if (k % 11 == 6)
            setPlain (p, "glideNote", next (13));
        if (k % 9 == 2)
        {
            static constexpr double kTempos[] = { 60.0, 90.0, 120.0, 174.0, 0.0, 5000.0, 33.3 };
            head.hasPosition = next (6) != 0;
            if (next (5) == 0)
                head.bpm = {};
            else
                head.bpm = kTempos[next (7)];
        }
        // Master params between blocks (they only change what the worker renders).
        if (k % 21 == 8)
            setPlain (p, "filterAmount", -1.0 + 0.002 * next (1001));
        if (k % 33 == 12)
            setPlain (p, "filterSlope", next (2));
        if (k % 37 == 14)
            setPlain (p, "wideAmount", 0.01 * next (101));
        if (k % 39 == 16)
            setPlain (p, "outPush", 0.01 * next (101));
        if (k % 51 == 18)
            setPlain (p, "outMode", next (3));
        if (k % 4 == 0)
            p.pollParams();
        if (k % 3 == 0)
            std::this_thread::sleep_for (std::chrono::milliseconds (2));   // let the worker publish while we run

        juce::MidiBuffer midi;
        const int off = sc.block > 1 ? next (sc.block) : 0;
        if (k % 5 == 0)
        {
            const int note = next (8) == 0 ? next (128) : 21 + next (48);   // warm range mostly, now and then far notes
            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) (1 + next (127))), off);
            down.push_back (note);
        }
        if (k % 7 == 3 && ! down.empty())
        {
            midi.addEvent (juce::MidiMessage::noteOff (1, down.back()), sc.block > 1 ? sc.block - 1 : 0);
            down.pop_back();
        }
        if (k % 37 == 30)
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 120, 0), off);
        if (k % 53 == 40)
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 123, 0), off);
        if (k % 61 == 50 && sc.block > 1)
            midi.addEvent (juce::MidiMessage (0x90, 33, 0), off);   // note-on with velocity 0
        if (k % 43 == 20)
            midi.addEvent (juce::MidiMessage::pitchWheel (1, 9000), off);   // an ignored message
        if (k % 29 == 11)
        {
            // A 12-byte sysex: reading it as a MidiMessage would malloc (std::malloc, which this counter does not see),
            // so the processor must skip it by its size. Here it must at least pass without harm.
            static const juce::uint8 sysex[] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a };
            midi.addEvent (juce::MidiMessage::createSysExMessage (sysex, static_cast<int> (sizeof (sysex))), off);
        }

        processCounted (p, buffer, sc.block, midi, peak, finite);
    }

    const auto allocs = bd_rt::gAllocs.load();
    const auto frees = bd_rt::gFrees.load();
    INFO ("allocations " << allocs << " frees " << frees << " last size " << bd_rt::gLastSize.load());
    CHECK (allocs == 0);
    CHECK (frees == 0);
    CHECK (finite);
    CHECK (peak > 0.1f);                                  // the run really sounded
    CHECK (p.takeStore().generation() > gen0);            // and the render changes really reached the store
}
}

// A new-expression may be elided by the compiler when its result is never used: keep the pointer alive.
template <typename T>
void escape (T* p)
{
    asm volatile ("" : : "r" (p) : "memory");
}

TEST_CASE ("plugin_rt_counter_sees_every_allocation_variant")
{
    // The override must count what the audio thread does, or the tests below prove nothing.
    bd_rt::reset();
    {
        bd_rt::AudioScope scope;
        auto* a = new int (1);
        auto* b = new int[8];
        auto* c = new (std::nothrow) int (2);
        auto* d = new (std::nothrow) int[4];
        auto* e = new Wide;
        auto* f = new Wide[2];
        auto* g = new (std::nothrow) Wide;
        std::vector<int> v;
        v.push_back (1);
        escape (a);
        escape (b);
        escape (c);
        escape (d);
        escape (e);
        escape (f);
        escape (g);
        escape (v.data());
        delete a;
        delete[] b;
        delete c;
        delete[] d;
        delete e;
        delete[] f;
        delete g;
        CHECK (bd_rt::gAllocs.load() >= 8);   // seven variants and the vector
        CHECK (bd_rt::gFrees.load() >= 7);
    }

    // Outside the scope nothing is counted, and an aligned block really is aligned.
    bd_rt::reset();
    auto* w = new Wide;
    escape (w);
    CHECK (reinterpret_cast<std::uintptr_t> (w) % 64 == 0);
    std::vector<int> big (1000);
    escape (big.data());
    delete w;
    CHECK (bd_rt::gAllocs.load() == 0);
    CHECK (bd_rt::gFrees.load() == 0);

    // Another thread never sets the flag: what it allocates is not counted even while this thread is in the scope.
    std::atomic<bool> go { false };
    std::thread t ([&go] {
        while (! go.load())
            std::this_thread::yield();
        std::vector<int> x (100);
        escape (x.data());
    });
    {
        bd_rt::AudioScope scope;
        const auto before = bd_rt::gAllocs.load();
        go.store (true);
        t.join();
        CHECK (bd_rt::gAllocs.load() == before);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_legato_stereo_512")
{
    runScenario ({ 48000.0, 512, 2, 200, 1, 1, false });
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_always_glide_44k_64")
{
    runScenario ({ 44100.0, 64, 2, 200, 2, 1, false });
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_glide_off_mono_96k_511")
{
    runScenario ({ 96000.0, 511, 1, 200, 0, 1, false });
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_trigger_style_88k_128")
{
    runScenario ({ 88200.0, 128, 2, 200, 1, 0, false });
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_one_sample_blocks")
{
    runScenario ({ 48000.0, 1, 2, 600, 2, 1, true });
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_glide_and_style_changing_every_few_blocks")
{
    runScenario ({ 48000.0, 256, 2, 300, 1, 1, true });
}

// A held note while the release mode and time move every block, a c-only change of the curves in between (message thread),
// then the key goes up and the release plays out: no allocation, no lock waits, finite and audible.
TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_amp_release_automation_on_held_note")
{
    auto processor = makeProcessor (48000.0, 256, 2);
    auto& p = *processor;
    setPlain (p, "playStyle", 1);
    p.pollParams();

    juce::AudioBuffer<float> buffer (2, 256);
    float peak = 0.0f;
    bool finite = true;

    for (int k = 0; k < 30; ++k)   // warm-up: the note, the take request path, the published takes
    {
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 0);
        if (k == 5)
        {
            p.pollParams();
            waitCurrent (p, 0);
        }
        if (k == 20)
            midi.addEvent (juce::MidiMessage::noteOff (1, 33), 0);
        processCounted (p, buffer, 256, midi, peak, finite);
    }

    peak = 0.0f;
    bd_rt::reset();
    std::uint32_t rng = 4242u;
    const auto next = [&rng] (int n) {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
    };
    for (int k = 0; k < 160; ++k)
    {
        setPlain (p, "ampRelMode", k % 2);
        setPlain (p, "ampRelMs", k % 7 == 0 ? 0.0 : (k % 11 == 0 ? 2000.0 : 0.1 * next (20001)));
        setPlain (p, "envReleaseMs", k % 7 == 0 ? 0.5 : (k % 11 == 0 ? 4000.0 : 0.5 + 0.1 * next (39996)));   // W4-A: the live row
        if (k % 5 == 2)
        {
            auto c = p.curves();
            p.setCurves (c.pitch, c.amp, c.ampHold, -1.0 + 0.002 * next (1001));   // c only: no re-render
        }
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 110), 0);
        if (k == 80)
            midi.addEvent (juce::MidiMessage::noteOff (1, 33), 100);
        processCounted (p, buffer, 256, midi, peak, finite);
    }
    INFO ("allocations " << bd_rt::gAllocs.load() << " frees " << bd_rt::gFrees.load());
    CHECK (bd_rt::gAllocs.load() == 0);
    CHECK (bd_rt::gFrees.load() == 0);
    CHECK (finite);
    CHECK (peak > 0.1f);
}

// Step 5 (W2-A): the release points change between blocks (message thread) and, in a second phase, all the time from another
// thread while the audio thread runs (the release seqlock: a torn read keeps the last whole copy, never waits). Notes go
// down and up so the voice and its latch take the points: no allocation, finite, audible.
TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_release_points_moving")
{
    auto processor = makeProcessor (48000.0, 128, 2);
    auto& p = *processor;
    setPlain (p, "playStyle", 1);
    setPlain (p, "envReleaseMs", 60.0);
    p.pollParams();

    juce::AudioBuffer<float> buffer (2, 128);
    float peak = 0.0f;
    bool finite = true;
    for (int k = 0; k < 30; ++k)   // warm-up
    {
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 0);
        if (k == 5)
            waitCurrent (p, 0);
        if (k == 20)
            midi.addEvent (juce::MidiMessage::noteOff (1, 33), 0);
        processCounted (p, buffer, 128, midi, peak, finite);
    }

    std::uint32_t rng = 9090u;
    const auto next = [&rng] (int n) {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
    };
    const auto somePoints = [] (std::uint32_t& r) {
        const auto draw = [&r] (int n) {
            r = r * 1664525u + 1013904223u;
            return static_cast<int> ((r >> 8) % static_cast<std::uint32_t> (n));
        };
        std::vector<bd::RelPt> pts;
        const int n = draw (bd::kRelMaxPts + 2);   // 0 .. 7: the cap is kept by relNormalize
        for (int i = 0; i < n; ++i)
            pts.push_back ({ 0.05 + 0.13 * i + 0.001 * draw (30), 0.001 * draw (1001), -1.0 + 0.01 * draw (201) });
        return pts;
    };

    peak = 0.0f;
    bd_rt::reset();
    const auto gen0 = p.takeStore().generation();
    std::vector<int> down;
    const auto play = [&] (int k) {
        juce::MidiBuffer midi;
        if (k % 6 == 0)
        {
            const int note = 28 + next (12);
            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), next (128));
            down.push_back (note);
        }
        if (k % 6 == 4 && ! down.empty())
        {
            midi.addEvent (juce::MidiMessage::noteOff (1, down.back()), next (128));
            down.pop_back();
        }
        processCounted (p, buffer, 128, midi, peak, finite);
    };

    // Phase 1: between blocks.
    for (int k = 0; k < 120; ++k)
    {
        if (k % 3 == 1)
        {
            const auto c = p.curves();
            p.setCurves (c.pitch, c.amp, c.ampHold, -1.0 + 0.01 * next (201), somePoints (rng));
        }
        if (k % 4 == 0)
            p.pollParams();
        play (k);
    }

    // Phase 2: a writer thread changes the points as fast as it can while the audio thread plays.
    std::atomic<bool> stop { false };
    std::thread writer ([&p, &stop, &somePoints] {
        std::uint32_t r = 31337u;
        const auto c = p.curves();
        while (! stop.load())
            p.setCurves (c.pitch, c.amp, c.ampHold, c.release.c, somePoints (r));
    });
    for (int k = 120; k < 360; ++k)
        play (k);
    stop.store (true);
    writer.join();

    INFO ("allocations " << bd_rt::gAllocs.load() << " frees " << bd_rt::gFrees.load());
    CHECK (bd_rt::gAllocs.load() == 0);
    CHECK (bd_rt::gFrees.load() == 0);
    CHECK (finite);
    CHECK (peak > 0.1f);
    CHECK (p.takeStore().generation() == gen0);   // points and shape only: nothing rendered
}

// Step 3: the layer parameters (all of them, from the amp release rows on) move between blocks, the user sample is set and
// cleared between blocks, the hold mark and the shape move too, notes play and release: no allocation on the audio thread.
// The message thread side (setPlain, setLayerSample, pollParams) allocates, but outside the counted scope.
TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_layer_params_and_sample_swapped_between_blocks")
{
    std::vector<std::shared_ptr<const bd::LayerSample>> samples;
    for (const int frames : { 1200, 24000, 100000 })
    {
        std::vector<float> pcm (static_cast<std::size_t> (frames));
        for (int i = 0; i < frames; ++i)
            pcm[static_cast<std::size_t> (i)] = static_cast<float> (0.7 * std::sin (0.07 * i) * std::exp (-i / 8000.0));
        auto smp = bd::makeSample (48000, bd::f32ToB64 (pcm), "rt", bd::kMaxSampleFrames);
        REQUIRE (smp != nullptr);
        samples.push_back (std::move (smp));
    }

    auto processor = makeProcessor (48000.0, 128, 2);
    auto& p = *processor;
    setPlain (p, "playStyle", 1);
    setPlain (p, "hitSource", 2);
    setPlain (p, "noiseLevel", 1.0);
    p.setLayerSample (samples[0]);
    p.pollParams();

    const auto& defs = bd::plugin::paramDefs();
    std::size_t first = 0;
    while (first < defs.size() && std::string (defs[first].id) != "ampRelMode")
        ++first;
    REQUIRE (first < defs.size());

    juce::AudioBuffer<float> buffer (2, 128);
    float peak = 0.0f;
    bool finite = true;
    std::uint32_t rng = 31337u;
    const auto next = [&rng] (int n) {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
    };

    for (int k = 0; k < 40; ++k)   // warm-up: the voice, the take request path, the first published takes
    {
        juce::MidiBuffer midi;
        if (k == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 33, (juce::uint8) 100), 0);
        if (k == 6)
            midi.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100), 0);
        if (k == 25)
            midi.addEvent (juce::MidiMessage::noteOff (1, 40), 0);
        if (k == 3)
        {
            p.pollParams();
            waitCurrent (p, 0);
        }
        processCounted (p, buffer, 128, midi, peak, finite);
    }

    const auto gen0 = p.takeStore().generation();
    peak = 0.0f;
    bd_rt::reset();
    std::vector<int> down;
    for (int k = 0; k < 600; ++k)
    {
        for (int j = 0; j < 2; ++j)
        {
            const auto& d = defs[first + static_cast<std::size_t> (next (static_cast<int> (defs.size() - first)))];
            const double u = static_cast<double> (next (10001)) / 10000.0;
            const double v = d.kind == bd::plugin::ParamKind::Float ? d.min + (d.max - d.min) * u
                                                                    : std::floor (d.min + (d.max - d.min + 1.0) * u);
            setPlain (p, d.id, std::min (v, d.max));
        }
        if (k % 17 == 3)
        {
            const int pick = next (4);
            if (pick == 0)
                p.clearLayerSample();
            else
                p.setLayerSample (samples[static_cast<std::size_t> (pick - 1)]);
        }
        if (k % 29 == 9)
        {
            auto c = p.curves();
            p.setCurves (c.pitch, c.amp, 1 + next (2) % 2, -1.0 + 0.002 * next (1001));   // mark and shape (the mark re-renders)
        }
        if (k % 4 == 0)
            p.pollParams();
        if (k % 3 == 0)
            std::this_thread::sleep_for (std::chrono::milliseconds (2));   // let the worker publish while we run

        juce::MidiBuffer midi;
        const int off = next (128);
        if (k % 6 == 0)
        {
            const int note = 24 + next (36);
            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) (1 + next (127))), off);
            down.push_back (note);
        }
        if (k % 9 == 4 && ! down.empty())
        {
            midi.addEvent (juce::MidiMessage::noteOff (1, down.front()), 127);
            down.erase (down.begin());
        }
        processCounted (p, buffer, 128, midi, peak, finite);
    }

    INFO ("allocations " << bd_rt::gAllocs.load() << " frees " << bd_rt::gFrees.load() << " last size " << bd_rt::gLastSize.load());
    CHECK (bd_rt::gAllocs.load() == 0);
    CHECK (bd_rt::gFrees.load() == 0);
    CHECK (finite);
    CHECK (peak > 0.1f);                           // the run sounded
    CHECK (p.takeStore().generation() > gen0);     // and the layer changes reached the store
}

// B2-A: the editor bridge on the audio thread. The preview note toggles between blocks (message thread), MIDI notes come and
// go, the UI check and the root view are read between blocks: the audio thread only stores atomics (lock-free, asserted
// here) and never allocates.
static_assert (std::atomic<double>::is_always_lock_free);
static_assert (std::atomic<bool>::is_always_lock_free);
static_assert (std::atomic<int>::is_always_lock_free);
static_assert (std::atomic<std::uint32_t>::is_always_lock_free);

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_preview_note_and_play_info")
{
    auto processor = makeProcessor (48000.0, 256, 2);
    auto& p = *processor;
    REQUIRE (waitCurrent (p, 0));
    int uiCalls = 0;
    p.setUiListener ([&uiCalls] { ++uiCalls; });

    juce::AudioBuffer<float> buffer (2, 256);
    float peak = 0.0f;
    bool finite = true;
    for (int k = 0; k < 10; ++k)   // warm-up: one preview hit and one MIDI hit
    {
        juce::MidiBuffer midi;
        p.previewNote (k < 4);
        if (k == 5)
            midi.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 90), 3);
        if (k == 8)
            midi.addEvent (juce::MidiMessage::noteOff (1, 40), 0);
        processCounted (p, buffer, 256, midi, peak, finite);
    }

    peak = 0.0f;
    bd_rt::reset();
    const auto hits0 = p.playInfo().hits;
    std::uint32_t expected = 0;
    bool previewDown = false;
    for (int k = 0; k < 200; ++k)
    {
        if (k % 7 == 0)   // the editor presses and lets go of the preview between blocks
        {
            previewDown = ! previewDown;
            p.previewNote (previewDown);
            if (previewDown)
                ++expected;
        }
        juce::MidiBuffer midi;
        if (k % 11 == 3)
        {
            midi.addEvent (juce::MidiMessage::noteOn (1, 33 + k % 12, (juce::uint8) 100), 17);
            ++expected;
        }
        if (k % 11 == 8)
            midi.addEvent (juce::MidiMessage::noteOff (1, 33 + (k - 5) % 12), 40);
        if (k == 150)
            midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        processCounted (p, buffer, 256, midi, peak, finite);
        p.pollUiForTest();   // message thread side, outside the counted scope
        (void) p.waveView();
    }
    INFO ("allocations " << bd_rt::gAllocs.load() << " frees " << bd_rt::gFrees.load() << " last size " << bd_rt::gLastSize.load());
    CHECK (bd_rt::gAllocs.load() == 0);
    CHECK (bd_rt::gFrees.load() == 0);
    CHECK (finite);
    CHECK (peak > 0.1f);
    CHECK (p.playInfo().hits - hits0 == expected);
    CHECK (uiCalls > 0);
    p.setUiListener ({});
}

// W5-A: the snapshot preview (C11). The message thread presses and lets go of snapshot takes between blocks (and drops its
// own references, so a take lives on only in the processor); the main voice plays MIDI meanwhile. The audio thread takes
// the requests through atomics only (lock-free, asserted here): no allocation and no free (the last reference of a take is
// never dropped there, collectPreview lets it go on the message thread).
static_assert (std::atomic<const bd::NoteTake*>::is_always_lock_free);

TEST_CASE_METHOD (PluginTestFixture, "plugin_rt_no_allocation_snapshot_preview")
{
    for (const int playStyle : { 1, 0 })
    {
        INFO ("style " << playStyle);
        auto processor = makeProcessor (48000.0, 256, 2);
        auto& p = *processor;
        setPlain (p, "playStyle", playStyle);
        p.pollParams();
        REQUIRE (waitCurrent (p, 0));
        const auto style = playStyle == 0 ? bd::PlayStyle::trigger : bd::PlayStyle::note;

        std::vector<std::shared_ptr<const bd::NoteTake>> takes;
        for (int i = 0; i < 3; ++i)
            takes.emplace_back (bd::buildNoteTake (p.currentSpec(), 0));
        const std::vector<std::weak_ptr<const bd::NoteTake>> cells (takes.begin(), takes.end());

        juce::AudioBuffer<float> buffer (2, 256);
        float peak = 0.0f;
        bool finite = true;
        for (int k = 0; k < 10; ++k)   // warm-up: one preview hit, one MIDI hit
        {
            juce::MidiBuffer midi;
            if (k == 0)
                REQUIRE (p.previewSnapshot (takes[0], 20.0, -0.3, style, true));
            if (k == 4)
                REQUIRE (p.previewSnapshot (takes[0], 20.0, -0.3, style, false));
            if (k == 5)
                midi.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 90), 3);
            if (k == 8)
                midi.addEvent (juce::MidiMessage::noteOff (1, 40), 0);
            processCounted (p, buffer, 256, midi, peak, finite);
        }

        peak = 0.0f;
        bd_rt::reset();
        std::uint32_t rng = 777u;
        const auto next = [&rng] (int n) {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<int> ((rng >> 8) % static_cast<std::uint32_t> (n));
        };
        bool down = false;
        for (int k = 0; k < 300; ++k)
        {
            if (k % 3 == 0)   // the editor, between blocks: press / let go / another cell, sometimes twice in a row
            {
                const bool want = next (4) != 0 ? ! down : down;
                const auto t = cells[static_cast<std::size_t> (next (3))].lock();   // null once let go
                if (p.previewSnapshot (want ? t : nullptr, 0.5 + 0.1 * next (1000), -1.0 + 0.002 * next (1001), style, want))
                    down = want;
            }
            if (k == 200)
                takes.clear();   // only the processor holds them now
            juce::MidiBuffer midi;
            if (k % 13 == 2)
                midi.addEvent (juce::MidiMessage::noteOn (1, 33 + k % 12, (juce::uint8) 100), 17);
            if (k % 13 == 9)
                midi.addEvent (juce::MidiMessage::noteOff (1, 33 + (k - 7) % 12), 40);
            processCounted (p, buffer, 256, midi, peak, finite);
            p.pollUiForTest();   // message thread side, outside the counted scope
        }
        CHECK (p.previewSnapshot (nullptr, 1.0, 0.0, style, false));
        for (int k = 0; k < 400; ++k)   // let every voice end
        {
            juce::MidiBuffer midi;
            if (k == 0)
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
            processCounted (p, buffer, 256, midi, peak, finite);
            p.collectPreview();   // message thread
        }
        INFO ("allocations " << bd_rt::gAllocs.load() << " frees " << bd_rt::gFrees.load() << " last size " << bd_rt::gLastSize.load());
        CHECK (bd_rt::gAllocs.load() == 0);
        CHECK (bd_rt::gFrees.load() == 0);
        CHECK (finite);
        CHECK (peak > 0.1f);
        CHECK (p.collectPreview() <= 1);   // all but the current one went, on this (message) thread
        CHECK (std::count_if (cells.begin(), cells.end(), [] (const auto& w) { return w.expired(); }) >= 2);
    }
}
