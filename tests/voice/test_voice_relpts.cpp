// voice_relpts_ tests: the time release through extra points (VoiceEngine::setRelease with RelPt, step 5 W1-A). The gain
// after key up is relK (u, c, pts) times the 0.5 ms half cosine at the end; with no points the samples are the ones of the
// 3-argument setRelease, bit for bit.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

#include "core/release_curve.h"
#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

bool sameBits (const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

// The expected gain at u (an independent copy of the end rule: the last 0.5 ms times a half cosine down to 0).
double gPts (double u, double c, const std::vector<RelPt>& p, double ms)
{
    if (u >= 1.0)
        return 0.0;
    const double uu = std::max (u, 0.0);
    const double rem = 1.0 - uu;
    const double fn = 0.5 / ms;
    const double g = relK (uu, c, p);
    return rem >= fn ? g : g * (0.5 - 0.5 * std::cos (kPi * rem / fn));
}

// Note style, one key: down at 0, up at `up`; `setup` sets the release.
std::vector<float> run (int up, int total, const std::function<void (VoiceEngine&)>& setup)
{
    Rig rig;
    rig.src.add (0);
    setup (rig.eng);
    auto out = render (rig.eng, { on (0, midiOf (0)), off (up, midiOf (0)) }, total);
    CHECK (rig.src.outstanding == 0);
    return out;
}

}  // namespace

TEST_CASE ("voice_relpts_one_point_halves_the_level_at_half_the_release", "[voice]")
{
    const int up = 30000;
    const double ms = 200.0;
    const int rd = static_cast<int> (ms * 48.0);
    const int total = up + rd + 3000;
    const std::vector<RelPt> pts { { 0.5, 0.5, 0.0 } };
    for (const double c : { 0.0, -0.3, 0.6 })
    {
        CAPTURE (c);
        Rig plain;
        plain.src.add (0);
        const auto ref = render (plain.eng, { on (0, midiOf (0)) }, total);
        const auto out = run (up, total, [&] (VoiceEngine& e) { e.setRelease (true, ms, c, pts.data(), 1); });

        // before key up: untouched
        CHECK (sameBits (std::vector<float> (ref.begin(), ref.begin() + up), std::vector<float> (out.begin(), out.begin() + up)));
        // the gain follows relK through the point
        double worst = 0.0;
        for (int k = up; k < up + rd; ++k)
            worst = std::max (worst, std::fabs (out[static_cast<size_t> (k)] - ref[static_cast<size_t> (k)] * gPts ((k - up) / double (rd), c, pts, ms)));
        CHECK (worst < 1e-6);
        // at half the release: half of the held level (the tone keeps its own level, the gain is 0.5 there)
        const int mid = up + rd / 2;
        double midWorst = 0.0;
        for (int k = mid - 2; k <= mid + 2; ++k)
            midWorst = std::max (midWorst, std::fabs (out[static_cast<size_t> (k)] - 0.5 * ref[static_cast<size_t> (k)]));
        CHECK (midWorst < 1e-3 * kAmp * envAt (0.2));
        // and where the tone is loud within 0.5 ms of it, out / ref is 0.5 give or take the slope over those 0.5 ms
        int loud = mid;
        for (int k = mid - 24; k <= mid + 24; ++k)
            if (std::fabs (ref[static_cast<size_t> (k)]) > std::fabs (ref[static_cast<size_t> (loud)]))
                loud = k;
        REQUIRE (std::fabs (ref[static_cast<size_t> (loud)]) > 0.1 * kAmp * envAt (0.2));
        const double ratio = out[static_cast<size_t> (loud)] / ref[static_cast<size_t> (loud)];
        CHECK (ratio > 0.48);
        CHECK (ratio < 0.52);
        // the end is exact silence
        CHECK (maxAbs (out, up + rd, total) == 0.0);
        CHECK (out.back() == 0.0f);
        CHECK (allFinite (out));
    }
}

TEST_CASE ("voice_relpts_no_points_is_bit_for_bit_the_three_argument_release", "[voice]")
{
    const int up = 30000;
    for (const double ms : { 0.0, 0.5, 20.0, 300.0 })
    {
        for (const double c : { -0.3, 0.0, 0.9 })
        {
            CAPTURE (ms, c);
            const int total = up + static_cast<int> (ms * 48.0) + 3000;
            const auto ref = run (up, total, [&] (VoiceEngine& e) { e.setRelease (true, ms, c); });
            const RelPt one { 0.5, 0.5, 0.0 };
            CHECK (sameBits (ref, run (up, total, [&] (VoiceEngine& e) { e.setRelease (true, ms, c, nullptr, 0); })));
            CHECK (sameBits (ref, run (up, total, [&] (VoiceEngine& e) { e.setRelease (true, ms, c, &one, 0); })));
            // points set before, then the 3-argument form: the points are gone
            CHECK (sameBits (ref, run (up, total, [&] (VoiceEngine& e) {
                e.setRelease (true, ms, c, &one, 1);
                e.setRelease (true, ms, c);
            })));
        }
    }
}

TEST_CASE ("voice_relpts_points_are_latched_at_key_up_and_normalised", "[voice]")
{
    const int up = 30000;
    const double ms = 100.0;
    const int rd = static_cast<int> (ms * 48.0);
    const int total = up + rd + 3000;
    const std::vector<RelPt> pts { { 0.3, 0.8, -0.5 }, { 0.6, 0.2, 0.4 } };
    const auto ref = run (up, total, [&] (VoiceEngine& e) { e.setRelease (true, ms, -0.3, pts.data(), 2); });

    // a change after key up does not touch the running release
    Rig rig;
    rig.src.add (0);
    rig.eng.setRelease (true, ms, -0.3, pts.data(), 2);
    std::vector<float> out (static_cast<size_t> (total), 0.0f);
    std::vector<Ev> evs { on (0, midiOf (0)), off (up, midiOf (0)) };
    size_t e = 0;
    for (int b0 = 0; b0 < total; b0 += 64)
    {
        const int n = std::min (64, total - b0);
        if (b0 > up + 64 && b0 <= up + 128)
            rig.eng.setRelease (true, ms, 0.7, nullptr, 0);
        while (e < evs.size() && evs[e].at < b0 + n)
        {
            const int off = static_cast<int> (evs[e].at - b0);
            if (evs[e].op == Op::on)
                rig.eng.noteOn (evs[e].midi, off);
            else
                rig.eng.noteOff (evs[e].midi, off);
            ++e;
        }
        rig.eng.process (out.data() + b0, n);
    }
    CHECK (sameBits (ref, out));

    // bad points are cleaned like relNormalize does (out of order dropped, k / c clamped), more than 6 cut to 6
    std::vector<RelPt> bad { { 0.3, 0.8, -0.5 }, { 0.1, 0.5, 0.0 }, { 0.6, 0.2, 0.4 } };
    CHECK (sameBits (ref, run (up, total, [&] (VoiceEngine& eng) { eng.setRelease (true, ms, -0.3, bad.data(), 3); })));
    std::vector<RelPt> many;
    for (int i = 1; i <= 9; ++i)
        many.push_back ({ i / 10.0, 1.0 - i / 10.0, 0.0 });
    std::vector<RelPt> six (many.begin(), many.begin() + 6);
    const auto refSix = run (up, total, [&] (VoiceEngine& eng) { eng.setRelease (true, ms, 0.0, six.data(), 6); });
    CHECK (sameBits (refSix, run (up, total, [&] (VoiceEngine& eng) { eng.setRelease (true, ms, 0.0, many.data(), 9); })));
    CHECK (maxAbs (ref, up + rd, total) == 0.0);
}
