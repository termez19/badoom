// Tests for the first half of the master port (src/core/master/master_settings.*, master_dsp.*): settings, shared kernels,
// FILTER and WIDE. The golden comparison against master.js is in the golden_master_fw_ tests, not here.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

#include "core/master/master_dsp.h"
#include "core/master/master_settings.h"

namespace
{
using namespace bd::master;

constexpr double kPiT = 3.141592653589793;

// White-ish noise in [-1, 1): deterministic LCG, so every run (and every thread) sees the same input.
std::vector<double> noise (std::size_t n, std::uint32_t seed = 12345)
{
    std::vector<double> x (n);
    std::uint32_t s = seed;
    for (auto& v : x) {
        s = s * 1664525u + 1013904223u;
        v = static_cast<double> (s >> 8) / 8388608.0 - 1.0;
    }
    return x;
}

std::complex<double> dft (const std::vector<double>& x, double hz)
{
    std::complex<double> acc = 0;
    const double w = 2 * kPiT * hz / kSR;
    for (std::size_t i = 0; i < x.size(); ++i)
        acc += x[i] * std::polar (1.0, -w * static_cast<double> (i));
    return acc;
}

double dbAt (const std::vector<double>& x, double hz) { return 20 * std::log10 (std::abs (dft (x, hz))); }

// Analytic magnitude (dB) of an n-th order Butterworth after the bilinear transform with prewarping, which is what the
// RBJ biquads at Q = 1/sqrt(2) (12 dB) and Q = 0.5412 and 1.3066 (24 dB) are.
double butterDb (bool lowPass, int order, double fc, double f)
{
    const double r = std::tan (kPiT * f / kSR) / std::tan (kPiT * fc / kSR);
    const double ratio = lowPass ? r : 1.0 / r;
    return -10 * std::log10 (1 + std::pow (ratio, 2 * order));
}

std::vector<double> impulse (std::size_t n, std::size_t at)
{
    std::vector<double> x (n, 0.0);
    x[at] = 1;
    return x;
}
} // namespace

TEST_CASE ("master_fw_normalize_clamps", "[master_fw]")
{
    MasterSettings s;
    s.filter.amount = 5;
    s.filter.slope = 18;
    s.filter.res = 2;
    s.wide.amount = -1;
    s.wide.xover = 10;
    s.out.push = 9;
    s.out.knee = -3;
    s.out.release = 1;
    s.out.ceiling = 4;
    MasterSettings n = normalize (s);
    CHECK (n.filter.amount == 1);
    CHECK (n.filter.slope == 24);
    CHECK (n.filter.res == 0.9);
    CHECK (n.wide.amount == 0);
    CHECK (n.wide.xover == 300);
    CHECK (n.out.push == 1);
    CHECK (n.out.knee == 0);
    CHECK (n.out.release == 10);
    CHECK (n.out.ceiling == 0);

    s.filter.amount = -5;
    s.filter.slope = 17;
    s.filter.res = -1;
    s.wide.amount = 7;
    s.wide.xover = 1e6;
    s.out.push = -1;
    s.out.knee = 3;
    s.out.release = 1e5;
    s.out.ceiling = -50;
    n = normalize (s);
    CHECK (n.filter.amount == -1);
    CHECK (n.filter.slope == 12);
    CHECK (n.filter.res == 0);
    CHECK (n.wide.amount == 1);
    CHECK (n.wide.xover == 8000);
    CHECK (n.out.push == 0);
    CHECK (n.out.knee == 1);
    CHECK (n.out.release == 500);
    CHECK (n.out.ceiling == -12);

    // inside the ranges nothing moves
    MasterSettings ok;
    ok.filter.amount = -0.25;
    ok.filter.res = 0.4;
    ok.wide.xover = 2500;
    ok.out.mode = MasterSettings::Mode::both;
    n = normalize (ok);
    CHECK (n.filter.amount == -0.25);
    CHECK (n.filter.res == 0.4);
    CHECK (n.wide.xover == 2500);
    CHECK (n.out.mode == MasterSettings::Mode::both);
}

TEST_CASE ("master_fw_normalize_nan_defaults", "[master_fw]")
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    MasterSettings s;
    s.filter.amount = nan;
    s.filter.res = inf;
    s.wide.amount = -inf;
    s.wide.xover = nan;
    s.out.push = nan;
    s.out.knee = inf;
    s.out.release = nan;
    s.out.ceiling = -inf;
    const MasterSettings n = normalize (s);
    CHECK (n.filter.amount == 0);
    CHECK (n.filter.slope == 12);
    CHECK (n.filter.res == 0);
    CHECK (n.filter.keepSub == false);
    CHECK (n.wide.amount == 0);
    CHECK (n.wide.xover == 1500);
    CHECK (n.out.push == 0);
    CHECK (n.out.mode == MasterSettings::Mode::limit);
    CHECK (n.out.knee == 0.35);
    CHECK (n.out.release == 60);
    CHECK (n.out.ceiling == -0.3);
}

TEST_CASE ("master_fw_mode_names", "[master_fw]")
{
    MasterSettings::Mode m = MasterSettings::Mode::limit;
    CHECK (modeFromName ("clip", m));
    CHECK (m == MasterSettings::Mode::clip);
    CHECK (modeFromName ("both", m));
    CHECK (m == MasterSettings::Mode::both);
    CHECK (modeFromName ("limit", m));
    CHECK (m == MasterSettings::Mode::limit);
    m = MasterSettings::Mode::both;
    CHECK_FALSE (modeFromName ("Clip", m));
    CHECK_FALSE (modeFromName ("", m));
    CHECK (m == MasterSettings::Mode::both); // untouched on failure
    CHECK (std::string_view (modeName (MasterSettings::Mode::clip)) == "clip");
    CHECK (std::string_view (modeName (MasterSettings::Mode::limit)) == "limit");
    CHECK (std::string_view (modeName (MasterSettings::Mode::both)) == "both");
}

TEST_CASE ("master_fw_cutoff", "[master_fw]")
{
    // amount 0: the stage is off (filterRun is only called for amount != 0)
    CHECK (cutoff (0).type == kCutOff);
    CHECK (cutoff (std::numeric_limits<double>::quiet_NaN()).type == kCutOff);
    const Cut lp = cutoff (-0.5);
    CHECK (lp.type == kCutLp);
    CHECK (lp.hz == Catch::Approx (1264.9).epsilon (1e-4)); // 20000 * (80 / 20000)^0.5
    const Cut hp = cutoff (0.5);
    CHECK (hp.type == kCutHp);
    CHECK (hp.hz == Catch::Approx (200).epsilon (1e-12));
    CHECK (cutoff (-1).hz == Catch::Approx (80).epsilon (1e-12));
    CHECK (cutoff (1).hz == Catch::Approx (2000).epsilon (1e-12));
    CHECK (cutoff (-7).hz == Catch::Approx (80).epsilon (1e-12)); // clamped
}

TEST_CASE ("master_fw_kernels", "[master_fw]")
{
    CHECK (i0 (0) == 1);
    CHECK (kaiser (1, 8) == 0);
    CHECK (kaiser (-1.5, 8) == 0);
    CHECK (kaiser (0, 8) == 1);

    // halfband: 71 taps -> 18 odd taps on one side, 23 -> 6; the odd taps of both sides sum to 0.5
    CHECK (hb1().size() == 18);
    CHECK (hb2().size() == 6);
    double s1 = 0, s2 = 0;
    for (double v : hb1()) s1 += v;
    for (double v : hb2()) s2 += v;
    CHECK (s1 == Catch::Approx (0.25).epsilon (1e-14));
    CHECK (s2 == Catch::Approx (0.25).epsilon (1e-14));
    CHECK (&hb1() == &hb1()); // one immutable table

    // true-peak kernels: normalized to sum 1
    for (int p = 1; p < 8; ++p) {
        double a = 0, b = 0;
        for (double v : tpk (p)) a += v;
        for (double v : tpkE (p)) b += v;
        CHECK (tpk (p).size() == 32);
        CHECK (tpkE (p).size() == 64);
        CHECK (a == Catch::Approx (1).epsilon (1e-14));
        CHECK (b == Catch::Approx (1).epsilon (1e-14));
    }

    // Hilbert K and table sizes
    CHECK (hilbertK (1500) == 97);  // round(96) | 1
    CHECK (hilbertK (300) == 255);  // 480, capped
    CHECK (hilbertK (8000) == 19);  // round(18) | 1
    CHECK (hilbertK (1e9) == 15);   // floor of 15
    CHECK (hilbertK (std::numeric_limits<double>::quiet_NaN()) == 15);
    for (double x : { 300.0, 477.0, 1500.0, 4000.0, 8000.0 }) {
        const int K = hilbertK (x);
        CHECK (hilbert (x).size() == static_cast<std::size_t> ((K + 1) / 2));
        CHECK (&hilbert (x) == &hilbert (x));
    }
    // h[i] = 2 / (pi k) * kaiser(k / (K + 2), 8), first tap of K = 97
    const double k0 = 1;
    CHECK (hilbert (1500)[0] == (2 / (kPiT * k0)) * kaiser (k0 / 99.0, 8));
}

TEST_CASE ("master_fw_filter_lowpass_response", "[master_fw]")
{
    // LP at amount -0.5 (1265 Hz): the travel is complete (t = 1), so the response is the biquad itself
    const std::size_t n = 16384;
    const double fc = cutoff (-0.5).hz;

    MasterSettings::Filter f12;
    f12.amount = -0.5;
    const auto y12 = filterRun (impulse (n, 0), f12);
    for (double hz : { 100.0, 500.0, 1000.0, 1265.0, 2000.0, 4000.0, 8000.0 }) {
        INFO ("12 dB at " << hz);
        CHECK (std::fabs (dbAt (y12, hz) - butterDb (true, 2, fc, hz)) < 0.2);
    }
    // the sanity numbers from the brief
    CHECK (std::fabs (dbAt (y12, 1000) - (-1.4)) < 0.2);
    CHECK (std::fabs (dbAt (y12, 2000) - (-8.7)) < 0.2);

    MasterSettings::Filter f24;
    f24.amount = -0.5;
    f24.slope = 24;
    const auto y24 = filterRun (impulse (n, 0), f24);
    for (double hz : { 100.0, 800.0, 1265.0, 1800.0, 3000.0 }) {
        INFO ("24 dB at " << hz);
        CHECK (std::fabs (dbAt (y24, hz) - butterDb (true, 4, fc, hz)) < 0.2);
    }
}

TEST_CASE ("master_fw_filter_highpass_response", "[master_fw]")
{
    const std::size_t n = 32768;
    const double fc = cutoff (0.5).hz; // 200 Hz
    MasterSettings::Filter f;
    f.amount = 0.5;
    const auto y12 = filterRun (impulse (n, 0), f);
    for (double hz : { 50.0, 100.0, 200.0, 400.0, 1000.0, 10000.0 }) {
        INFO ("12 dB at " << hz);
        CHECK (std::fabs (dbAt (y12, hz) - butterDb (false, 2, fc, hz)) < 0.2);
    }
    f.slope = 24;
    const auto y24 = filterRun (impulse (n, 0), f);
    for (double hz : { 50.0, 120.0, 200.0, 300.0, 1000.0 }) {
        INFO ("24 dB at " << hz);
        CHECK (std::fabs (dbAt (y24, hz) - butterDb (false, 4, fc, hz)) < 0.2);
    }
}

TEST_CASE ("master_fw_filter_keepsub", "[master_fw]")
{
    // HP at 2 kHz with keepSub: everything under ~90 Hz stays; the impulse sits mid-buffer (the split is zero-phase)
    const std::size_t n = 32768;
    MasterSettings::Filter f;
    f.amount = 1;
    f.keepSub = true;
    const auto in = impulse (n, n / 2);
    const auto y = filterRun (in, f);
    CHECK (std::fabs (dbAt (y, 30)) < 0.2);
    CHECK (std::fabs (dbAt (y, 60) - 20 * std::log10 (1 / (1 + std::pow (60.0 / 90.0, 4)))) < 0.2);
    CHECK (std::fabs (dbAt (y, 10000)) < 0.2);
    // the same filter without keepSub removes the 30 Hz (a 2 kHz high-pass is about -70 dB there)
    f.keepSub = false;
    CHECK (dbAt (filterRun (in, f), 30) < -50);
}

TEST_CASE ("master_fw_filter_travel_blend", "[master_fw]")
{
    // under 5 % of the travel the output is y = x + t (wet - x) with t = smooth(|amount| / 0.05)
    CHECK (smooth (0.5) == 0.5);
    CHECK (smooth (-1) == 0);
    CHECK (smooth (2) == 1);

    // amount 0.025: t = 0.5, so wet = 2 y - x; the wet high-pass sits at 20 * 100^0.025 = 22.4 Hz (-3 dB there)
    const std::size_t n = 65536;
    MasterSettings::Filter f;
    f.amount = 0.025;
    const auto in = impulse (n, 0);
    const auto y = filterRun (in, f);
    std::vector<double> wet (n);
    for (std::size_t i = 0; i < n; ++i) wet[i] = 2 * y[i] - in[i];
    const double fc = cutoff (0.025).hz;
    CHECK (std::fabs (dbAt (wet, fc) - butterDb (false, 2, fc, fc)) < 0.2);

    // a hair above zero: practically the dry signal
    const auto x = noise (4096);
    f.amount = 0.0001;
    const auto y0 = filterRun (x, f);
    double maxErr = 0;
    for (std::size_t i = 0; i < x.size(); ++i) maxErr = std::max (maxErr, std::fabs (y0[i] - x[i]));
    CHECK (maxErr < 1e-3);
}

TEST_CASE ("master_fw_wide_side_no_lows", "[master_fw]")
{
    const std::size_t n = 48000;
    const double xover = 1500;
    // The filters are non-causal and cut at the buffer edges, so a buffer that starts and ends with a jump leaks a little
    // under the crossover (white noise cut at both ends: about -41 dB, with the soft start only: about -53 dB). The chain
    // fades the end (fadeEnd, master.js:339) and asks for the soft start (fade = true), so the test does the same.
    auto x = noise (n);
    fadeEnd (x, n);
    const auto S = wideSide (x, 1.0, xover, true);
    REQUIRE (S.size() == n);
    double eS = 0, eX = 0;
    for (double hz = 20; hz <= 120; hz += 20) { // naive DFT, six bins
        eS += std::norm (dft (S, hz));
        eX += std::norm (dft (x, hz));
    }
    INFO ("side energy re input " << 10 * std::log10 (eS / eX) << " dB");
    CHECK (10 * std::log10 (eS / eX) < -60);

    // the same without the soft start and the end fade, on a noise that is tapered at both ends by hand
    auto y = noise (n);
    for (std::size_t i = 0; i < 2400; ++i) {
        const double w = 0.5 - 0.5 * std::cos (kPiT * static_cast<double> (i) / 2400.0);
        y[i] *= w;
        y[n - 1 - i] *= w;
    }
    const auto Sy = wideSide (y, 1.0, xover, false);
    double eSy = 0, eY = 0;
    for (double hz = 20; hz <= 120; hz += 20) {
        eSy += std::norm (dft (Sy, hz));
        eY += std::norm (dft (y, hz));
    }
    CHECK (10 * std::log10 (eSy / eY) < -100);
    // and the highs do pass: well above the crossover the side is within 1 dB of the mid
    double hS = 0, hX = 0;
    for (double hz = 6000; hz <= 12000; hz += 1000) {
        hS += std::norm (dft (S, hz));
        hX += std::norm (dft (x, hz));
    }
    CHECK (std::fabs (10 * std::log10 (hS / hX)) < 1.5);
}

TEST_CASE ("master_fw_wide_side_amount_and_sum", "[master_fw]")
{
    // L = x + S, R = x - S: the mid of the pair is x again; S scales linearly with the amount
    const auto x = noise (6000);
    const auto S1 = wideSide (x, 1.0, 1500, true);
    const auto S5 = wideSide (x, 0.5, 1500, true);
    double maxErr = 0, maxLin = 0, maxX = 0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double L = x[i] + S1[i], R = x[i] - S1[i];
        maxErr = std::max (maxErr, std::fabs ((L + R) - 2 * x[i]));
        maxLin = std::max (maxLin, std::fabs (S5[i] - 0.5 * S1[i]));
        maxX = std::max (maxX, std::fabs (x[i]));
    }
    INFO ("max |L + R - 2x| = " << maxErr);
    CHECK (maxErr <= 2 * std::numeric_limits<double>::epsilon() * (maxX + 1));
    CHECK (maxLin == 0); // the amount is the last multiplication, 0.5 is exact
    // amount 0 is never called by the chain (the stage is skipped, R == L); with it the side is exactly 0
    const auto S0 = wideSide (x, 0.0, 1500, true);
    for (double v : S0) REQUIRE (v == 0);
}

TEST_CASE ("master_fw_wide_side_fade_start", "[master_fw]")
{
    // a buffer that starts with a jump (a kick at its peak): the soft start keeps the side quieter under the crossover
    const std::size_t n = 24000;
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i) x[i] = std::exp (-static_cast<double> (i) / 2400.0); // starts at 1, decays
    fadeEnd (x, n);
    const auto Sf = wideSide (x, 1.0, 1500, true);
    const auto Sn = wideSide (x, 1.0, 1500, false);
    REQUIRE (Sf.size() == n);
    CHECK (Sf[0] == 0); // fw(0) = 0
    double ef = 0, en = 0;
    for (double hz = 20; hz <= 120; hz += 20) {
        ef += std::norm (dft (Sf, hz));
        en += std::norm (dft (Sn, hz));
    }
    INFO ("with soft start " << 10 * std::log10 (ef) << " dB, without " << 10 * std::log10 (en) << " dB");
    CHECK (ef < en);
}

TEST_CASE ("master_fw_fade_end", "[master_fw]")
{
    std::vector<double> x (10000, 1.0);
    fadeEnd (x, 10000); // min(round(240), floor(1000)) = 240 samples
    CHECK (x[0] == 1);
    CHECK (x[9999 - 240] == 1);
    CHECK (x[9999] == 0);                      // i = 0: 0.5 - 0.5 cos 0
    CHECK (x[9999 - 239] > 0.99);              // the start of the fade, nearly full level
    CHECK (x[9999 - 120] == Catch::Approx (0.5).epsilon (1e-12));
    // short buffer: floor(n * 0.1) rules
    std::vector<double> y (50, 1.0);
    fadeEnd (y, 50); // 5 samples
    CHECK (y[44] == 1);
    CHECK (y[49] == 0);
    CHECK (y[45] < 1);
    std::vector<double> z (5, 1.0);
    fadeEnd (z, 5); // 0 samples: unchanged
    for (double v : z) CHECK (v == 1);
}

TEST_CASE ("master_fw_tables_two_threads", "[master_fw]")
{
    // The kernel tables are built lazily and shared: two threads with different K read them at the same time and get the
    // same bits as a single thread.
    const auto x = noise (3000);
    const auto ref300 = wideSide (x, 1.0, 300, true);
    const auto ref8000 = wideSide (x, 1.0, 8000, true);
    REQUIRE (hilbertK (300) != hilbertK (8000));

    std::vector<std::vector<double>> r300 (20), r8000 (20);
    std::thread a ([&] { for (auto& r : r300) r = wideSide (x, 1.0, 300, true); });
    std::thread b ([&] { for (auto& r : r8000) r = wideSide (x, 1.0, 8000, true); });
    a.join();
    b.join();
    for (const auto& r : r300) CHECK (r == ref300);
    for (const auto& r : r8000) CHECK (r == ref8000);
}
