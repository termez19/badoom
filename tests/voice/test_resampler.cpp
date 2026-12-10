#include "core/voice/resampler.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

bd::Resampler makeResampler()
{
    bd::Resampler r;
    r.prepare();
    return r;
}

// 10log10(sum d^2 / sum ref^2)
double residualDb (const std::vector<double>& d, const std::vector<double>& ref)
{
    double sd = 0.0, sr = 0.0;
    for (size_t i = 0; i < d.size(); ++i)
    {
        sd += d[i] * d[i];
        sr += ref[i] * ref[i];
    }
    return 10.0 * std::log10 (sd / sr);
}

std::vector<float> sineAt (double freq, double rate, int n, double amp = 0.8)
{
    std::vector<float> x (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        x[static_cast<size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * kPi * freq * i / rate));
    return x;
}

// Reads a 1 kHz tone from 48k at the given step and compares with the analytic tone at the output rate.
double sineRateErrorDb (double outRate)
{
    const auto r = makeResampler();
    const int n = 48000;
    const auto x = sineAt (1000.0, 48000.0, n);
    const bd::OneShotAcc acc { x.data(), n };
    const double step = 48000.0 / outRate;

    std::vector<double> diff, ref;
    const int outLen = static_cast<int> ((n - 64) / step);
    for (int k = 32; k < outLen - 32; ++k)
    {
        const double want = 0.8 * std::sin (2.0 * kPi * 1000.0 * k / outRate);
        diff.push_back (static_cast<double> (r.read (acc, k * step, step)) - want);
        ref.push_back (want);
    }
    return residualDb (diff, ref);
}

// Gain in dB of a tone after reading at step 2.
double toneGainDb (double freq)
{
    const auto r = makeResampler();
    const int n = 48000;
    const auto x = sineAt (freq, 48000.0, n, 1.0);
    const bd::OneShotAcc acc { x.data(), n };

    double se = 0.0, si = 0.0;
    const int outLen = (n - 200) / 2;
    for (int k = 100; k < outLen; ++k)
    {
        const double y = r.read (acc, k * 2.0, 2.0);
        se += y * y;
        si += 0.5;   // unit-amplitude sine
    }
    return 10.0 * std::log10 (se / si);
}

} // namespace

TEST_CASE ("resampler_step_one_integer_positions_bit_exact")
{
    const auto r = makeResampler();
    std::uint32_t s = 12345u;
    std::vector<float> x (2000);
    for (auto& v : x)
    {
        s = s * 1664525u + 1013904223u;
        v = static_cast<float> (s >> 8) / 8388608.0f - 1.0f;
    }
    const bd::OneShotAcc acc { x.data(), static_cast<int> (x.size()) };

    for (int i = 0; i < static_cast<int> (x.size()); ++i)
        REQUIRE (r.read (acc, static_cast<double> (i), 1.0) == x[static_cast<size_t> (i)]);
    // Outside the take: silence, still exact.
    CHECK (r.read (acc, -3.0, 1.0) == 0.0f);
    CHECK (r.read (acc, 5000.0, 1.0) == 0.0f);
}

TEST_CASE ("resampler_48k_to_44k1_sine_error_below_minus_90_db")
{
    const double db = sineRateErrorDb (44100.0);
    std::printf ("resampler 48k->44.1k error %.1f dB\n", db);
    CHECK (db <= -90.0);
}

TEST_CASE ("resampler_48k_to_96k_sine_error_below_minus_90_db")
{
    const double db = sineRateErrorDb (96000.0);
    std::printf ("resampler 48k->96k error %.1f dB\n", db);
    CHECK (db <= -90.0);
}

TEST_CASE ("resampler_step_two_attenuates_20k_and_passes_5k")
{
    const double hi = toneGainDb (20000.0);
    const double lo = toneGainDb (5000.0);
    std::printf ("resampler step 2: 20 kHz %.1f dB, 5 kHz %.4f dB\n", hi, lo);
    CHECK (hi <= -60.0);
    CHECK (std::fabs (lo) <= 0.1);
}

TEST_CASE ("resampler_loop_acc_three_loop_lengths_match_analytic_sine")
{
    const auto r = makeResampler();
    const int n = 9600;   // exactly 11 periods of 55 Hz at 48 kHz
    const auto h = sineAt (55.0, 48000.0, n, 0.9);
    const bd::LoopAcc acc { h.data(), n, 0, n };

    const double start = 100.37;
    double maxErr = 0.0;
    for (int k = 0; k < 3 * n; ++k)
    {
        const double pos = start + k;
        const double want = 0.9 * std::sin (2.0 * kPi * 55.0 * pos / 48000.0);
        maxErr = std::max (maxErr, std::fabs (static_cast<double> (r.read (acc, pos, 1.0)) - want));
    }
    std::printf ("resampler loop max error %.3g\n", maxErr);
    CHECK (maxErr <= 1e-4);
}

TEST_CASE ("resampler_loop_acc_maps_indices")
{
    const std::vector<float> h { 1.f, 2.f, 3.f, 4.f, 5.f, 6.f };
    const bd::LoopAcc acc { h.data(), 6, 2, 5 };   // loop = {3, 4, 5}
    CHECK (acc (-1) == 0.0);
    CHECK (acc (0) == 1.0);
    CHECK (acc (4) == 5.0);
    CHECK (acc (5) == 3.0);
    CHECK (acc (6) == 4.0);
    CHECK (acc (7) == 5.0);
    CHECK (acc (8) == 3.0);
}

TEST_CASE ("resampler_speed_one_second_at_96k_step_half")
{
    const auto r = makeResampler();
    const int n = 48000;
    const auto x = sineAt (440.0, 48000.0, n);
    const bd::OneShotAcc acc { x.data(), n };

    // Best of five runs: a busy machine only makes a run slower, never faster.
    const int outLen = 96000;
    float sink = 0.0f;
    double ms = 1e9;
    for (int run = 0; run < 5; ++run)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < outLen; ++k)
            sink += r.read (acc, 100.25 + k * 0.5, 0.5);
        const auto t1 = std::chrono::steady_clock::now();
        ms = std::min (ms, std::chrono::duration<double, std::milli> (t1 - t0).count());
    }
    std::printf ("resampler speed: %.2f ms for 1 s at 96 kHz (sink %g)\n", ms, static_cast<double> (sink));
#ifdef NDEBUG
    CHECK (ms < 5.0);
#endif
}

// ---- read2: two channels, taps computed once ---------------------------------------------------------------

namespace {

bool sameBits (float a, float b)
{
    return std::memcmp (&a, &b, sizeof (float)) == 0;
}

}  // namespace

TEST_CASE ("resampler_read2_equals_read_per_channel_bit_for_bit_one_shot")
{
    const auto r = makeResampler();
    const int n = 6000;
    const auto a = sineAt (1234.5, 48000.0, n, 0.7);
    auto b = sineAt (321.0, 48000.0, n, 0.9);
    for (int i = 0; i < n; i += 7)
        b[static_cast<size_t> (i)] = -b[static_cast<size_t> (i)] * 0.5f;
    const bd::OneShotAcc accA { a.data(), n };
    const bd::OneShotAcc accB { b.data(), n };

    int bad = 0, count = 0;
    for (const double step : { 1.0, 0.5, 1.37, 3.9, 4.0, 5.5, 1.0000001, 2.0 })
    {
        // starts inside, before and past the ends (silence outside [0, n)), integer and fractional positions
        for (const double start : { -40.0, -3.25, 0.0, 17.5, 100.37, 2999.0, 2999.9, 5990.0, 5999.5 })
        {
            for (int k = 0; k < 400; ++k)
            {
                const double pos = start + k * step;
                float l = 0.0f, rr = 0.0f;
                r.read2 (accA, accB, pos, step, l, rr);
                bad += ! sameBits (l, r.read (accA, pos, step));
                bad += ! sameBits (rr, r.read (accB, pos, step));
                ++count;
            }
        }
    }
    CHECK (count > 0);
    CHECK (bad == 0);
}

TEST_CASE ("resampler_read2_equals_read_per_channel_bit_for_bit_loop")
{
    const auto r = makeResampler();
    const int n = 2400;
    const auto a = sineAt (55.0, 48000.0, n, 0.9);
    const auto b = sineAt (110.0, 48000.0, n, 0.4);
    const bd::LoopAcc accA { a.data(), n, 300, 2100 };
    const bd::LoopAcc accB { b.data(), n, 300, 2100 };

    int bad = 0;
    for (const double step : { 1.0, 0.5, 1.37, 3.9 })
    {
        for (const double start : { 0.5, 1000.0, 2099.25, 2100.0, 4000.75, 9000.0 })
        {
            for (int k = 0; k < 400; ++k)
            {
                const double pos = start + k * step;
                float l = 0.0f, rr = 0.0f;
                r.read2 (accA, accB, pos, step, l, rr);
                bad += ! sameBits (l, r.read (accA, pos, step));
                bad += ! sameBits (rr, r.read (accB, pos, step));
            }
        }
    }
    CHECK (bad == 0);
}

TEST_CASE ("resampler_read2_mixed_accessors_and_unprepared")
{
    const auto r = makeResampler();
    const int n = 3000;
    const auto a = sineAt (700.0, 48000.0, n);
    const auto b = sineAt (90.0, 48000.0, n);
    const bd::OneShotAcc accA { a.data(), n };
    const bd::LoopAcc accB { b.data(), n, 100, 2000 };
    int bad = 0;
    for (int k = 0; k < 500; ++k)
    {
        const double pos = 1800.3 + k * 1.37;
        float l = 0.0f, rr = 0.0f;
        r.read2 (accA, accB, pos, 1.37, l, rr);
        bad += ! sameBits (l, r.read (accA, pos, 1.37));
        bad += ! sameBits (rr, r.read (accB, pos, 1.37));
    }
    CHECK (bad == 0);

    const bd::Resampler cold;   // prepare() not called: zero, like read()
    float l = 1.0f, rr = 1.0f;
    cold.read2 (accA, accB, 10.5, 0.5, l, rr);
    CHECK (l == 0.0f);
    CHECK (rr == 0.0f);
}
