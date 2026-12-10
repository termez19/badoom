// voice_stereo_ tests: the voice with two-channel takes (oR / hR) and the process (L, R) overload.
// Reference for a channel: the same engine playing a MONO take made of that channel's buffers.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

enum class Right { none, negated, otherTone };

// A TakeSource over takes owned here: the left channel is makeTake (semi, periodsL); the right is a copy of
// the left, its negation, or the buffers of another tone (periodsR), or absent (a mono take).
class StereoSource final : public TakeSource {
public:
    Right right = Right::otherTone;
    int periodsL = 11;
    int periodsR = 7;

    const NoteTake* add (int semi)
    {
        auto t = makeTake (semi, periodsL);
        if (right == Right::negated)
        {
            t->oR = t->o;
            t->hR = t->h;
            for (auto& x : t->oR)
                x = -x;
            for (auto& x : t->hR)
                x = -x;
        }
        else if (right == Right::otherTone)
        {
            const auto other = makeTake (semi, periodsR);
            t->oR = other->o;
            t->hR = other->h;
        }
        const NoteTake* p = t.get();
        table_[static_cast<size_t> (semi + VoiceEngine::kRootNote)] = p;
        storage_.push_back (std::move (t));
        return p;
    }

    const NoteTake* acquire (int semi, double& rateCorr) noexcept override
    {
        rateCorr = 1.0;
        const int midi = semi + VoiceEngine::kRootNote;
        const NoteTake* t = (midi >= 0 && midi < 128) ? table_[static_cast<size_t> (midi)] : nullptr;
        if (t != nullptr)
        {
            const_cast<NoteTake*> (t)->users.fetch_add (1);
            ++outstanding;
        }
        return t;
    }
    void release (const NoteTake* t) noexcept override
    {
        const_cast<NoteTake*> (t)->users.fetch_sub (1);
        --outstanding;
    }
    void request (int) noexcept override {}

    int outstanding = 0;

private:
    std::vector<std::unique_ptr<NoteTake>> storage_;
    std::array<const NoteTake*, 128> table_ {};
};

struct StereoRig {
    StereoSource src;
    VoiceEngine eng;

    explicit StereoRig (double hostSr = 48000.0, GlideMode mode = GlideMode::legato, double glideMs = 90.0)
    {
        eng.prepare (hostSr, 512);
        eng.setSource (&src);
        eng.setGlide (mode, glideMs);
    }
    ~StereoRig() { eng.setSource (nullptr); }
};

struct Stereo2 {
    std::vector<float> l, r;
};

void applyEv (VoiceEngine& eng, const Ev& e, int off)
{
    switch (e.op)
    {
        case Op::on: eng.noteOn (e.midi, off); break;
        case Op::off: eng.noteOff (e.midi, off); break;
        case Op::allOff: eng.allNotesOff (off); break;
        case Op::soundOff: eng.allSoundOff (off); break;
    }
}

// process (L, R) in blocks, events as offsets inside their block (as render() does for the mono overload).
Stereo2 renderLR (VoiceEngine& eng, std::vector<Ev> evs, int total, int block = 64)
{
    std::stable_sort (evs.begin(), evs.end(), [] (const Ev& a, const Ev& b) { return a.at < b.at; });
    Stereo2 out { std::vector<float> (static_cast<size_t> (total), 0.0f), std::vector<float> (static_cast<size_t> (total), 0.0f) };
    size_t e = 0;
    for (int b0 = 0; b0 < total; b0 += block)
    {
        const int n = std::min (block, total - b0);
        while (e < evs.size() && evs[e].at < b0 + n)
        {
            applyEv (eng, evs[e], static_cast<int> (std::max<int64_t> (evs[e].at - b0, 0)));
            ++e;
        }
        eng.process (out.l.data() + b0, out.r.data() + b0, n);
    }
    return out;
}

int bitDiffs (const std::vector<float>& a, const std::vector<float>& b)
{
    int bad = 0;
    if (a.size() != b.size())
        return 1 << 30;
    for (size_t i = 0; i < a.size(); ++i)
        bad += std::memcmp (&a[i], &b[i], sizeof (float)) != 0;
    return bad;
}

// tap, a hold loop (several wraps), a glide up and back, a release
std::vector<Ev> longScenario()
{
    return { on (1000, midiOf (0)), on (30000, midiOf (3)), off (60000, midiOf (3)), off (90000, midiOf (0)) };
}
constexpr int kLong = 140000;

// Each channel of the stereo take equals the same engine playing a mono take made of that channel's buffers.
void checkChannelsFollowTheirBuffers (double hostSr, GlideMode mode, const std::vector<Ev>& evs, int total, int block)
{
    StereoRig st (hostSr, mode);
    st.src.add (0);
    st.src.add (3);
    const Stereo2 out = renderLR (st.eng, evs, total, block);
    CHECK (st.src.outstanding == 0);

    Rig refL (hostSr, mode), refR (hostSr, mode);
    refL.src.add (0, 11);
    refL.src.add (3, 11);
    refR.src.add (0, 7);
    refR.src.add (3, 7);
    const auto wantL = render (refL.eng, evs, total, block);
    const auto wantR = render (refR.eng, evs, total, block);

    CHECK (maxAbs (out.l, 0, total) > 0.1);
    CHECK (maxAbs (out.r, 0, total) > 0.1);
    CHECK (bitDiffs (out.l, wantL) == 0);
    CHECK (bitDiffs (out.r, wantR) == 0);
    CHECK (bitDiffs (out.l, out.r) > 1000);   // the channels really differ
}

}  // namespace

TEST_CASE ("voice_stereo_channels_follow_their_own_buffers_through_tap_hold_glide_release", "[voice]")
{
    checkChannelsFollowTheirBuffers (48000.0, GlideMode::legato, longScenario(), kLong, 64);
}

TEST_CASE ("voice_stereo_channels_follow_their_own_buffers_at_44100_and_odd_blocks", "[voice]")
{
    checkChannelsFollowTheirBuffers (44100.0, GlideMode::legato, longScenario(), kLong, 37);
    checkChannelsFollowTheirBuffers (96000.0, GlideMode::always, longScenario(), kLong, 512);
}

TEST_CASE ("voice_stereo_channels_follow_their_own_buffers_with_kill_fade", "[voice]")
{
    // glide off: a new key fades the old voice out while the new one starts; allSoundOff kills with a fade
    const std::vector<Ev> evs { on (1000, midiOf (0)), on (20000, midiOf (3)), off (40000, midiOf (3)), on (50000, midiOf (0)),
                                { 70000, Op::soundOff }, on (80000, midiOf (3)), off (82000, midiOf (3)) };
    checkChannelsFollowTheirBuffers (48000.0, GlideMode::off, evs, 150000, 64);
}

TEST_CASE ("voice_stereo_negated_right_is_exactly_minus_left", "[voice]")
{
    StereoRig st;
    st.src.right = Right::negated;
    st.src.add (0);
    st.src.add (3);
    const Stereo2 out = renderLR (st.eng, longScenario(), kLong);
    CHECK (maxAbs (out.l, 0, kLong) > 0.1);
    int bad = 0;
    for (int i = 0; i < kLong; ++i)
        bad += out.r[static_cast<size_t> (i)] != -out.l[static_cast<size_t> (i)];
    CHECK (bad == 0);
}

TEST_CASE ("voice_stereo_mono_take_gives_left_equal_right_equal_the_mono_overload", "[voice]")
{
    for (const double sr : { 48000.0, 44100.0 })
    {
        StereoRig st (sr);
        st.src.right = Right::none;
        st.src.add (0);
        st.src.add (3);
        const Stereo2 out = renderLR (st.eng, longScenario(), kLong);

        StereoRig mono (sr);
        mono.src.right = Right::none;
        mono.src.add (0);
        mono.src.add (3);
        const auto m = render (mono.eng, longScenario(), kLong);

        CHECK (maxAbs (out.l, 0, kLong) > 0.1);
        CHECK (bitDiffs (out.l, out.r) == 0);
        CHECK (bitDiffs (out.l, m) == 0);   // 0.5 * (l + l) is exactly l
    }
}

TEST_CASE ("voice_stereo_mono_take_tap_is_sample_exact_in_both_channels", "[voice]")
{
    StereoRig st;
    st.src.right = Right::none;
    const NoteTake* t = st.src.add (0);
    const Stereo2 out = renderLR (st.eng, { on (1000, midiOf (0)), off (1000 + 4800, midiOf (0)) }, 1000 + kOLen + 100);
    int bad = 0;
    for (int k = 0; k < kOLen; ++k)
    {
        bad += out.l[static_cast<size_t> (1000 + k)] != t->o[static_cast<size_t> (k)];
        bad += out.r[static_cast<size_t> (1000 + k)] != t->o[static_cast<size_t> (k)];
    }
    CHECK (bad == 0);
}

TEST_CASE ("voice_stereo_mono_overload_of_a_stereo_take_is_the_mean_of_the_channels", "[voice]")
{
    StereoRig a;
    a.src.add (0);
    a.src.add (3);
    const Stereo2 lr = renderLR (a.eng, longScenario(), kLong);

    StereoRig b;
    b.src.add (0);
    b.src.add (3);
    const auto mono = render (b.eng, longScenario(), kLong);

    // 0.5 * (L + R) is formed in double before the one float rounding; L and R are each rounded: 2e-7 covers it
    double worst = 0.0;
    for (int i = 0; i < kLong; ++i)
    {
        const double want = 0.5 * (static_cast<double> (lr.l[static_cast<size_t> (i)]) + lr.r[static_cast<size_t> (i)]);
        worst = std::max (worst, std::fabs (want - mono[static_cast<size_t> (i)]));
    }
    CHECK (maxAbs (mono, 0, kLong) > 0.05);
    CHECK (worst < 2e-7);
}

TEST_CASE ("voice_stereo_silent_when_idle_and_overwrites_both_buffers", "[voice]")
{
    StereoRig st;
    st.src.add (0);
    std::vector<float> l (64, 7.0f), r (64, -7.0f);
    st.eng.process (l.data(), r.data(), 64);
    CHECK (maxAbs (l, 0, 64) == 0.0);
    CHECK (maxAbs (r, 0, 64) == 0.0);
    st.eng.process (l.data(), r.data(), 0);   // n = 0 touches nothing
}

// ---- timing: prints only ----------------------------------------------------------------------------------

namespace {

constexpr int kTimingVoices = 16;
constexpr int kTimingTotal = 48000;
constexpr int kTimingBlock = 512;

struct Bank {
    StereoSource src;
    std::vector<std::unique_ptr<VoiceEngine>> eng;

    Bank (double sr, Right right)
    {
        src.right = right;
        src.add (0);
        for (int i = 0; i < kTimingVoices; ++i)
        {
            eng.push_back (std::make_unique<VoiceEngine>());
            eng.back()->prepare (sr, kTimingBlock);
            eng.back()->setSource (&src);
            eng.back()->noteOn (midiOf (0), 0);
        }
    }
    ~Bank()
    {
        for (auto& e : eng)
            e->setSource (nullptr);
    }
};

// best of 3, ms for kTimingTotal samples of 16 held voices in kTimingBlock blocks
double timeBank (double sr, Right right, bool stereoOut, bool timeRelease = false)
{
    double best = 1e9;
    float sink = 0.0f;
    for (int run = 0; run < 3; ++run)
    {
        Bank bank (sr, right);
        std::vector<float> l (kTimingBlock), r (kTimingBlock);
        // start from the hold loop: 0.5 s of warm-up so the voices are past the hold point (not timed)
        for (int b0 = 0; b0 < 24000; b0 += kTimingBlock)
            for (auto& e : bank.eng)
                e->process (l.data(), r.data(), kTimingBlock);
        if (timeRelease)
        {
            // key up with a 2 s time release (longer than the timed second), so every voice is releasing for the whole timed run;
            // the key-up block itself is not timed
            for (auto& e : bank.eng)
            {
                e->setRelease (true, 2000.0, -0.3);
                e->noteOff (midiOf (0), 0);
                e->process (l.data(), r.data(), kTimingBlock);
            }
        }
        const auto t0 = std::chrono::steady_clock::now();
        for (int b0 = 0; b0 < kTimingTotal; b0 += kTimingBlock)
        {
            for (auto& e : bank.eng)
            {
                if (stereoOut)
                    e->process (l.data(), r.data(), kTimingBlock);
                else
                    e->process (l.data(), kTimingBlock);
                sink += l[0];
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        best = std::min (best, std::chrono::duration<double, std::milli> (t1 - t0).count());
    }
    if (sink == 12345.678f)
        std::printf ("sink\n");
    return best;
}

}  // namespace

TEST_CASE ("voice_stereo_timing", "[voice][timing]")
{
    for (const double sr : { 48000.0, 44100.0 })
    {
        const double st = timeBank (sr, Right::otherTone, true);
        const double monoLR = timeBank (sr, Right::none, true);
        const double mono = timeBank (sr, Right::none, false);
        std::printf ("TIMING voice 16 held voices, %.0f samples at %.0f Hz, 512 blocks, best of 3: stereo takes process(L,R) %.2f ms, "
                     "mono takes process(L,R) %.2f ms, mono takes process(mono) %.2f ms (L,R vs mono: %+.1f%%)\n",
                     static_cast<double> (kTimingTotal), sr, st, monoLR, mono, 100.0 * (monoLR / mono - 1.0));
        CHECK (st > 0.0);
        // step 3: the same bank released with a time release (gain 1 - curveY per sample while releasing), stereo takes
        const double rel = timeBank (sr, Right::otherTone, true, true);
        const double blocks = static_cast<double> (kTimingTotal) / kTimingBlock;
        std::printf ("TIMING voice 16 voices, time release on and all releasing, %.0f Hz, best of 3: stereo takes process(L,R) %.2f ms "
                     "(held %.2f ms, %+.1f%%), %.1f us per block of %d for 16 voices (held %.1f us)\n",
                     sr, rel, st, 100.0 * (rel / st - 1.0), 1000.0 * rel / blocks, kTimingBlock, 1000.0 * st / blocks);
        CHECK (rel > 0.0);
    }
}
