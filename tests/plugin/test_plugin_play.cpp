// W6-A: the plugin plays correctly at every host setting (sample rates, block sizes, channel layouts), MIDI is
// sample-accurate, and a parameter change never breaks a sounding note. The runner has no message loop: tests call
// pollParams() themselves and wait for the take store by polling it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/env_fit.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "plugin/PluginProcessor.h"

using namespace bd::test::plugin_support;

namespace
{
constexpr int kNote = 33;                       // semi 0, the picture as drawn
constexpr double kRates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
constexpr int kBlocks[] = { 1, 64, 511, 512 };

struct Event
{
    int at;                  // sample, from the start of the run() call
    juce::MidiMessage msg;
};

Event noteOn (int at, int note = kNote) { return { at, juce::MidiMessage::noteOn (1, note, (juce::uint8) 100) }; }
Event noteOff (int at, int note = kNote) { return { at, juce::MidiMessage::noteOff (1, note) } ; }
Event noteOnVel0 (int at, int note = kNote) { return { at, juce::MidiMessage (0x90, note, 0) }; }
Event cc (int at, int number) { return { at, juce::MidiMessage::controllerEvent (1, number, 0) }; }

struct Out
{
    std::vector<float> l, r;   // r stays empty for a mono layout
};

// A processor and the host loop around it: blocks of a fixed size, events at absolute sample positions.
struct Rig
{
    std::unique_ptr<bd::plugin::Processor> p;
    double sr;
    int block, channels;
    juce::AudioBuffer<float> buffer;

    Rig (double sampleRate, int blockSize, int outChannels = 2)
        : p (makeProcessor (sampleRate, blockSize, outChannels)),
          sr (sampleRate), block (blockSize), channels (outChannels), buffer (outChannels, blockSize)
    {
    }

    int ms (double v) const { return static_cast<int> (std::lround (v * sr / 1000.0)); }

    Out run (int total, const std::vector<Event>& events = {})
    {
        Out out;
        out.l.reserve (static_cast<std::size_t> (total));
        if (channels > 1)
            out.r.reserve (static_cast<std::size_t> (total));
        for (int pos = 0; pos < total; pos += block)
        {
            const int len = std::min (block, total - pos);
            juce::MidiBuffer midi;
            for (const auto& e : events)
                if (e.at >= pos && e.at < pos + len)
                    midi.addEvent (e.msg, e.at - pos);
            buffer.clear();
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), channels, len);
            p->processBlock (view, midi);
            out.l.insert (out.l.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
            if (channels > 1)
                out.r.insert (out.r.end(), view.getReadPointer (1), view.getReadPointer (1) + len);
        }
        return out;
    }
};

float peakOf (const std::vector<float>& v, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::abs (v[i]));
    return m;
}

bool allFinite (const std::vector<float>& v)
{
    return std::all_of (v.begin(), v.end(), [] (float x) { return std::isfinite (x); });
}

float maxDiff (const std::vector<float>& a, const std::vector<float>& b, std::size_t from = 0)
{
    REQUIRE (a.size() == b.size());
    float m = 0.0f;
    for (std::size_t i = from; i < a.size(); ++i)
        m = std::max (m, std::abs (a[i] - b[i]));
    return m;
}

// Wait (up to 3 s) until the store holds a take of the current generation for the note.
bool waitCurrent (bd::plugin::Processor& p, int note)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (3);
    while (! p.takeStore().hasCurrent (note - kNote))
    {
        if (std::chrono::steady_clock::now() > until)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    return true;
}

// A host render change (the 0..1 value, then the message-thread poll) and the wait for the new takes.
void changeRender (bd::plugin::Processor& p, const char* id, double plain, bool wait = true)
{
    const auto gen = p.takeStore().generation();
    setPlain (p, id, plain);
    p.pollParams();
    REQUIRE (p.takeStore().generation() > gen);
    if (wait)
        REQUIRE (waitCurrent (p, kNote));
}

constexpr double kSine = 0.0, kSquare = 3.0;
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_every_sample_rate_and_block_size")
{
    float refPeak = 0.0f;
    for (const double sr : kRates)
    {
        for (const int block : kBlocks)
        {
            INFO ("sr " << sr << " block " << block);
            Rig rig (sr, block);
            const int hold = rig.ms (500);
            const auto out = rig.run (hold + rig.ms (400), { noteOn (0), noteOff (hold) });

            CHECK (allFinite (out.l));
            const float peak = peakOf (out.l);
            CHECK (peak > 0.1f);
            // U3 (owner): the sub goes straight to the output after the limiter, so the factory hit peaks near 1.12:
            // main <= -0.3 dBFS plus a sub that is scaled to the same ceiling, never more than twice the ceiling.
            CHECK (peak < 2.0f * 0.966f);
            // no host setting changes the level: every rate and block size gives the same peak within 2 %
            if (refPeak == 0.0f)
                refPeak = peak;
            CHECK (std::abs (peak - refPeak) < 0.02f * refPeak);
            CHECK (peakOf (out.l, 0, static_cast<std::size_t> (hold)) > 0.1f);   // alive while held
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_note_on_is_sample_accurate")
{
    for (const double sr : kRates)
    {
        for (const int block : kBlocks)
        {
            INFO ("sr " << sr << " block " << block);
            Rig rig (sr, block);
            const int at = 100;
            const auto out = rig.run (at + rig.ms (50), { noteOn (at) });

            CHECK (peakOf (out.l, 0, at) == 0.0f);                                  // silence before sample 100
            CHECK (peakOf (out.l, at, static_cast<std::size_t> (at + rig.ms (50))) > 0.05f);   // sound right after
            CHECK (peakOf (out.l, at, static_cast<std::size_t> (at + 64)) > 0.0f);
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_note_on_inside_a_block_offset_100")
{
    // The same, with the event inside a block (offset 100 of a 512 block, and of a block that starts later).
    Rig rig (48000.0, 512);
    const auto out = rig.run (1024, { noteOn (100), noteOn (512 + 100, 40) });
    CHECK (peakOf (out.l, 0, 100) == 0.0f);
    CHECK (peakOf (out.l, 100, 140) > 0.0f);
    CHECK (peakOf (out.l, 512, 612) > 0.0f);   // the second event arrives while the first voice already plays
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_note_on_velocity_zero_is_note_off")
{
    for (const double sr : { 44100.0, 96000.0 })
    {
        for (const int block : { 64, 511 })
        {
            INFO ("sr " << sr << " block " << block);
            Rig a (sr, block), b (sr, block);
            const int off = a.ms (120), total = a.ms (900);
            const auto real = a.run (total, { noteOn (0), noteOff (off) });
            const auto vel0 = b.run (total, { noteOn (0), noteOnVel0 (off) });
            CHECK (maxDiff (real.l, vel0.l) == 0.0f);

            // and it is a real release: the same hit held to the end is louder at the end
            Rig c (sr, block);
            const auto held = c.run (total, { noteOn (0) });
            CHECK (maxDiff (real.l, held.l) > 0.0f);
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_cc120_all_sound_off_silences_within_5_ms")
{
    for (const double sr : kRates)
    {
        for (const int block : { 1, 64, 511 })
        {
            INFO ("sr " << sr << " block " << block);
            Rig rig (sr, block);
            const int at = rig.ms (100);
            const int fade = rig.ms (5);
            const auto out = rig.run (at + rig.ms (80), { noteOn (0), cc (at, 120) });

            CHECK (peakOf (out.l, 0, static_cast<std::size_t> (at)) > 0.1f);   // sounding until CC120
            CHECK (peakOf (out.l, static_cast<std::size_t> (at + fade + 2)) == 0.0f);
            CHECK (allFinite (out.l));
            // the fade is a ramp down, not a click: the sample right before the cut is not louder than the take itself
            CHECK (peakOf (out.l, static_cast<std::size_t> (at), static_cast<std::size_t> (at + fade + 2)) <= 1.05f);
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_cc123_all_notes_off_releases")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const int block : { 64, 511 })
        {
            INFO ("sr " << sr << " block " << block);
            Rig a (sr, block), b (sr, block);
            const int at = a.ms (150), total = a.ms (2500);
            // two keys down, then CC123: the same as both keys going up (the older key first, so legato has no glide left)
            const auto viaCc = a.run (total, { noteOn (0), noteOn (a.ms (20), 40), cc (at, 123) });
            const auto viaOff = b.run (total, { noteOn (0), noteOn (b.ms (20), 40), noteOff (at), noteOff (at, 40) });
            CHECK (maxDiff (viaCc.l, viaOff.l) == 0.0f);

            CHECK (peakOf (viaCc.l, 0, static_cast<std::size_t> (at)) > 0.1f);
            CHECK (allFinite (viaCc.l));
            // released: the sound ends well inside 2.5 s (not a kill: it rings a little first)
            CHECK (peakOf (viaCc.l, static_cast<std::size_t> (total - a.ms (100))) == 0.0f);
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_render_param_change_keeps_a_sounding_note")
{
    for (const int block : { 64, 512 })
    {
        INFO ("block " << block);
        Rig control (48000.0, block), changed (48000.0, block);
        const int total = control.ms (900), mid = control.ms (60);
        const std::vector<Event> events { noteOn (0), noteOff (control.ms (400)) };

        const auto ref = control.run (total, events);

        // the wave changes in the middle of the note: the host sets it, the message thread polls
        auto first = changed.run (mid, events);
        const auto gen = changed.p->takeStore().generation();
        setPlain (*changed.p, "wave", kSquare);
        changed.p->pollParams();
        REQUIRE (changed.p->takeStore().generation() > gen);
        // let the worker render the square takes while the note still plays (some blocks are run in between)
        waitCurrent (*changed.p, kNote);
        std::vector<Event> later;   // the events not yet delivered, from the start of the second run
        for (const auto& e : events)
            if (e.at >= mid)
                later.push_back ({ e.at - mid, e.msg });
        const auto rest = changed.run (total - mid, later);

        first.l.insert (first.l.end(), rest.l.begin(), rest.l.end());
        CHECK (maxDiff (ref.l, first.l) == 0.0f);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_new_note_after_render_change_uses_new_takes")
{
    Rig rig (48000.0, 512);
    const int hold = rig.ms (150);
    const std::vector<Event> hit { noteOn (0), noteOff (hold) };
    const int total = rig.ms (700);

    const auto before = rig.run (total, hit);
    rig.run (rig.ms (1500));   // the voice dies

    changeRender (*rig.p, "wave", kSquare);
    const auto after = rig.run (total, hit);
    CHECK (peakOf (after.l) > 0.1f);
    CHECK (maxDiff (before.l, after.l) > 0.05f);   // another wave: another sound

    // it is the sound a plugin gets when it starts with that wave
    Rig fresh (48000.0, 512);
    changeRender (*fresh.p, "wave", kSquare);
    const auto reference = fresh.run (total, hit);
    CHECK (maxDiff (after.l, reference.l) == 0.0f);

    // and back: the first sound returns exactly
    rig.run (rig.ms (1500));
    changeRender (*rig.p, "wave", kSine);
    const auto again = rig.run (total, hit);
    CHECK (maxDiff (before.l, again.l) == 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_stereo_and_mono_layouts_carry_the_same_signal")
{
    for (const double sr : { 44100.0, 96000.0 })
    {
        for (const int block : { 64, 511 })
        {
            INFO ("sr " << sr << " block " << block);
            Rig stereo (sr, block, 2), mono (sr, block, 1);
            const int total = stereo.ms (700);
            const std::vector<Event> hit { noteOn (stereo.ms (3)), noteOff (stereo.ms (300)) };
            const auto s = stereo.run (total, hit);
            const auto m = mono.run (total, hit);

            REQUIRE (s.r.size() == s.l.size());
            CHECK (m.r.empty());
            CHECK (maxDiff (s.l, s.r) == 0.0f);
            CHECK (maxDiff (s.l, m.l) == 0.0f);
            CHECK (peakOf (m.l) > 0.1f);
        }
    }
}

// Master wide (step 2): a dirty sound has highs, so wide 1 puts different signals on the two channels; a mono bus plays the
// mid of the same run, 0.5 * (L + R) (VoiceEngine::process(mono)); wide 0 stays a plain copy on both channels.
TEST_CASE_METHOD (PluginTestFixture, "plugin_play_wide_stereo_bus_differs_and_mono_bus_is_the_mid")
{
    for (const double sr : { 44100.0, 48000.0 })
    {
        for (const int block : { 64, 511 })
        {
            INFO ("sr " << sr << " block " << block);
            Rig stereo (sr, block, 2), mono (sr, block, 1);
            for (Rig* rig : { &stereo, &mono })
            {
                changeRender (*rig->p, "dirtAmount", 60.0, false);
                changeRender (*rig->p, "wideAmount", 1.0);
            }
            const int total = stereo.ms (700);
            const std::vector<Event> hit { noteOn (stereo.ms (3)), noteOff (stereo.ms (300)) };
            const auto s = stereo.run (total, hit);
            const auto m = mono.run (total, hit);

            REQUIRE (s.r.size() == s.l.size());
            REQUIRE (m.l.size() == s.l.size());
            CHECK (m.r.empty());
            CHECK (peakOf (s.l) > 0.1f);
            CHECK (maxDiff (s.l, s.r) > 1.0e-3f);   // L != R: the sides are real
            float worst = 0.0f;
            for (std::size_t i = 0; i < s.l.size(); ++i)
                worst = std::max (worst, std::abs (m.l[i] - 0.5f * (s.l[i] + s.r[i])));
            CHECK (worst <= 1.0e-6f);
        }
    }

    // wide 0 on a dirty sound: both channels carry the same signal
    Rig flat (48000.0, 512, 2);
    changeRender (*flat.p, "dirtAmount", 60.0);
    const auto f = flat.run (flat.ms (700), { noteOn (0), noteOff (flat.ms (300)) });
    CHECK (peakOf (f.l) > 0.1f);
    CHECK (maxDiff (f.l, f.r) == 0.0f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_style_trigger_follows_the_key_and_ignores_note_off")
{
    const int total = 48000;
    auto trigger = [&] (const std::vector<Event>& ev) {
        Rig rig (48000.0, 512);
        putStep4Default (*rig.p);   // this case means the old drum (hold 1200 ms at 0, release 100 ms), not the step 5 default
        setPlain (*rig.p, "playStyle", 0.0);   // the choice index: trigger (read on the audio thread, no re-render)
        REQUIRE (getPlain (*rig.p, "playStyle") == 0.0);
        rig.p->takeStore().renderNow (12);
        return rig.run (total, ev);
    };

    const auto low = trigger ({ noteOn (50, 33) });
    const auto octave = trigger ({ noteOn (50, 45) });
    const auto offEarly = trigger ({ noteOn (50, 45), noteOff (50 + 480, 45) });
    const auto offLate = trigger ({ noteOn (50, 45), noteOff (50 + 20000, 45) });
    const auto fastTap = trigger ({ noteOn (50, 45), noteOff (51, 45) });
    CHECK (peakOf (low.l) > 0.1f);
    CHECK (maxDiff (low.l, octave.l) > 0.05f);       // the key is the pitch: another note is another sound
    CHECK (maxDiff (octave.l, offEarly.l) == 0.0f);  // the note-off is ignored: the take plays to its end
    CHECK (maxDiff (octave.l, offLate.l) == 0.0f);
    CHECK (maxDiff (octave.l, fastTap.l) == 0.0f);   // even a very fast key plays the whole note

    // the same key in note style, released early (a tap), is the trigger sound up to the key up, then the time release of
    // envReleaseMs (100 ms) to exactly 0. Step 4 (W4-A, PLAN v3.1 C5): the release is always by time, the legacy Curve row
    // (the drawn tail, where the tap was the trigger sound bit for bit) no longer reaches the voice.
    Rig noteRig (48000.0, 512);
    putStep4Default (*noteRig.p);   // the old drum, see above
    REQUIRE (getPlain (*noteRig.p, "playStyle") == 1.0);
    REQUIRE (getPlain (*noteRig.p, "envReleaseMs") == 100.0);
    setPlain (*noteRig.p, "ampRelMode", 0.0);   // the old Curve mode: dead
    noteRig.p->takeStore().renderNow (12);
    const auto tap = noteRig.run (total, { noteOn (50, 45), noteOff (50 + 480, 45) });
    CHECK (maxDiff (std::vector<float> (octave.l.begin(), octave.l.begin() + 50 + 480),
                    std::vector<float> (tap.l.begin(), tap.l.begin() + 50 + 480)) == 0.0f);
    CHECK (maxDiff (octave.l, tap.l) > 0.01f);
    CHECK (peakOf (tap.l, 50 + 480 + 4800 + 96) == 0.0f);
    // a late note-off (past the hold point) ends the note sooner in note style, never in trigger
    Rig briefRig (48000.0, 512);
    putStep4Default (*briefRig.p);
    briefRig.p->takeStore().renderNow (12);
    const auto brief = briefRig.run (total, { noteOn (50, 45), noteOff (50 + 20000, 45) });
    CHECK (maxDiff (octave.l, brief.l) > 0.01f);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_play_style_trigger_overlapping_hits_retrigger")
{
    Rig rig (48000.0, 512);
    setPlain (*rig.p, "playStyle", 0.0);
    const int gap = 2400;   // 50 ms
    const int fade = 240;   // the old voice fades out over 5 ms
    const auto out = rig.run (48000, { noteOn (100, 33), noteOn (100 + gap, 33), noteOn (100 + 2 * gap, 33) });

    Rig single (48000.0, 512);
    setPlain (*single.p, "playStyle", 0.0);
    const auto one = single.run (48000, { noteOn (100, 33) });

    // up to the second hit it is the single hit
    for (int i = 0; i < 100 + gap; ++i)
        REQUIRE (out.l[static_cast<std::size_t> (i)] == one.l[static_cast<std::size_t> (i)]);
    // after the fade each new hit plays the take from its start (the same key: no pitch change, no glide start offset)
    float worst = 0.0f;
    for (int hit = 1; hit <= 2; ++hit)
        for (int i = 100 + hit * gap + fade + 2; i < 100 + (hit + 1) * gap && i < 48000; ++i)
            worst = std::max (worst, std::abs (out.l[static_cast<std::size_t> (i)] - one.l[static_cast<std::size_t> (i - hit * gap)]));
    CHECK (worst < 1e-5f);
    // the retrigger is smooth: the fade of the old voice and the new attack never exceed the take's own peak
    CHECK (peakOf (out.l) < 1.5f);
    CHECK (allFinite (out.l));
}

// Owner 2026-12-06: the 5 ms fade of the cut voice is ducked so old + new never goes over the master ceiling. Trigger
// style with glide always (the worst case measured at 1.21 before), hits 30 ms apart, both channels, two ceilings.
TEST_CASE_METHOD (PluginTestFixture, "plugin_play_retrigger_stays_under_the_ceiling")
{
    for (const double ceilingDb : { -0.3, -6.0 })
    {
        Rig rig (48000.0, 512);
        setPlain (*rig.p, "playStyle", 0.0);
        setPlain (*rig.p, "glideMode", 2.0);
        setPlain (*rig.p, "glideMs", 120.0);
        if (ceilingDb != -0.3)
            changeRender (*rig.p, "outCeiling", ceilingDb);
        const int gap = 1440;   // 30 ms
        const auto out = rig.run (48000, { noteOn (100, 33), noteOn (100 + gap, 38), noteOn (100 + 2 * gap, 31),
                                           noteOn (100 + 3 * gap, 45), noteOn (100 + 4 * gap, 33) });
        const double ceiling = std::pow (10.0, ceilingDb / 20.0);
        INFO ("ceiling dB " << ceilingDb);
        CHECK (peakOf (out.l) > 0.1f);   // it sounded
        CHECK (static_cast<double> (peakOf (out.l)) <= ceiling + 1e-6);
        CHECK (static_cast<double> (peakOf (out.r)) <= ceiling + 1e-6);
        CHECK (allFinite (out.l));
    }
}

// Step 3 (owner 2026-12-06, a new instance is the ADSR factory): the old sound is still reachable and plays bit for bit as in
// step 2. A step-2 state (version 2, the legacy curves, no release rows) loads as the drawn tail with no hold mark.
TEST_CASE_METHOD (PluginTestFixture, "plugin_play_v2_state_plays_as_step_2_bit_for_bit")
{
    const std::string curves = "{&quot;version&quot;:1,&quot;pitch&quot;:[{&quot;t&quot;:0,&quot;f&quot;:110,&quot;c&quot;:-0.55},{&quot;t&quot;:60,&quot;f&quot;:60,&quot;c&quot;:-0.35},"
                               "{&quot;t&quot;:200,&quot;f&quot;:55,&quot;c&quot;:0}],&quot;amp&quot;:[{&quot;t&quot;:0,&quot;g&quot;:1,&quot;c&quot;:0},"
                               "{&quot;t&quot;:200,&quot;g&quot;:0.9,&quot;c&quot;:-0.2},{&quot;t&quot;:820,&quot;g&quot;:0.32,&quot;c&quot;:-0.3},{&quot;t&quot;:1200,&quot;g&quot;:0,&quot;c&quot;:0}]}";
    const std::string state = "<Badoom version=\"2\"><Spec json=\"" + curves + "\"/></Badoom>";

    const int total = 48000;
    auto fromV2 = [&] (double playStyle, const std::vector<Event>& ev) {
        Rig rig (48000.0, 512);
        loadBytes (*rig.p, state);
        // step 4 (W3-A, coordinator 2026-12-08): the Curve release of the old state becomes the time release of the v4 form
        REQUIRE (getPlain (*rig.p, "ampRelMode") == 1.0);
        REQUIRE (getPlain (*rig.p, "ampRelMs") == getPlain (*rig.p, "envReleaseMs"));
        // step 4 (W3-A, PLAN v3.1 C4): moved to v4 on load, the envelope by fitEnv over the step-2 curve, the mark on the sustain
        REQUIRE (rig.p->curves().ampHold == static_cast<int> (rig.p->curves().amp.size()) - 1);
        setPlain (*rig.p, "playStyle", playStyle);
        rig.p->pollParams();
        REQUIRE (rig.p->takeStore().renderNow (12));
        return rig.run (total, ev);
    };

    // trigger: the whole take, sample for sample (the voice adds nothing at semi 12, 48 kHz). Step 4 (W3-A, PLAN v3.1 C4, §3):
    // the take is that of the moved v4 spec (the step-2 factory curve through fitEnv, entry 0.5 ms), no longer legacy808 bit for
    // bit; that it sounds as legacy808 but the start is plugin_step2real_fresh_state_plays_like_legacy808_in_curve_mode.
    const auto trigger = fromV2 (0.0, { noteOn (50, 45) });
    bd::SoundSpec step2 = bd::legacy808();
    step2.ampHold = -1;   // a v2 state has no mark
    Rig moved (48000.0, 512);
    loadBytes (*moved.p, state);
    setPlain (*moved.p, "playStyle", 0.0);
    CHECK (moved.p->curves().amp == bd::fitEnv (step2).amp);
    const auto take = bd::buildNoteTake (moved.p->currentSpec(), 12);
    REQUIRE (take->o.size() + 50 >= static_cast<std::size_t> (total));
    float worst = 0.0f;
    for (int i = 0; i < total - 50; ++i)
        worst = std::max (worst, std::abs (trigger.l[static_cast<std::size_t> (50 + i)] - take->o[static_cast<std::size_t> (i)]));
    CHECK (worst == 0.0f);
    CHECK (peakOf (trigger.l) > 0.1f);

    // note style, released early. Step 2 played the drawn tail (Curve), so the tap was the trigger sound; since W3-A the old
    // Curve release is moved to the time release of v4 (PLAN v3.1 §3, coordinator 2026-12-08): the same up to the key up,
    // then gone within the release time (100 ms) and 2 ms.
    const auto tap = fromV2 (1.0, { noteOn (50, 45), noteOff (50 + 480, 45) });
    CHECK (maxDiff (std::vector<float> (trigger.l.begin(), trigger.l.begin() + 50 + 480),
                    std::vector<float> (tap.l.begin(), tap.l.begin() + 50 + 480)) == 0.0f);
    CHECK (peakOf (tap.l, 50 + 480 + 4800 + 96) < 1e-4f * peakOf (trigger.l));

    // and the new factory is the same sound (the hold mark sits on the dot that was the hold point): the trigger, and the tap.
    // Step 4 (W4-A, PLAN v3.1 C5): was the factory in the legacy Curve mode tapped against the trigger; the Curve row is dead,
    // so the factory is compared style for style.
    auto freshRun = [&] (double playStyle, const std::vector<Event>& ev) {
        Rig fresh (48000.0, 512);
        putStep4Default (*fresh.p);   // the step 4 factory = the sound of the old state (the step 5 default is another envelope)
        setPlain (*fresh.p, "playStyle", playStyle);
        fresh.p->pollParams();
        REQUIRE (fresh.p->takeStore().renderNow (12));
        return fresh.run (total, ev);
    };
    CHECK (maxDiff (trigger.l, freshRun (0.0, { noteOn (50, 45), noteOff (50 + 480, 45) }).l) == 0.0f);
    CHECK (maxDiff (tap.l, freshRun (1.0, { noteOn (50, 45), noteOff (50 + 480, 45) }).l) == 0.0f);
}
