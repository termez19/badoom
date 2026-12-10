// Tests for the CLIP stage of the master (src/core/master/master_clip.*). The golden comparison against master.js is in
// the W3-A golden tests, not here.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <vector>

#include "core/master/master_clip.h"

namespace
{
using namespace bd::master;

std::vector<double> sine (std::size_t n, double hz, double amp)
{
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = amp * std::sin (2 * kPi * hz * static_cast<double> (i) / kSR);
    return x;
}

double rms (const std::vector<double>& x, std::size_t from, std::size_t to)
{
    double s = 0;
    for (std::size_t i = from; i < to; ++i)
        s += x[i] * x[i];
    return std::sqrt (s / static_cast<double> (to - from));
}
} // namespace

TEST_CASE ("master_clip_clipF_continuous", "[master_clip]")
{
    for (double k : { 0.0, 0.35, 1.0 }) {
        for (double edge : { 1 - k, 1 + k }) {
            if (edge <= 0)
                continue;
            const double lo = clipF (edge - 1e-12, k), hi = clipF (edge + 1e-12, k);
            CHECK (std::abs (hi - lo) < 1e-9);
            CHECK (std::abs (clipF (-edge + 1e-12, k) - clipF (-edge - 1e-12, k)) < 1e-9);
        }
        CHECK (clipF (5.0, k) == 1.0);
        CHECK (clipF (-5.0, k) == -1.0);
        CHECK (clipF (0.0, k) == 0.0);
        // monotone, odd
        double prev = clipF (-3.0, k);
        for (double u = -3.0; u <= 3.0; u += 0.001) {
            const double v = clipF (u, k);
            CHECK (v >= prev - 1e-15);
            CHECK (v == -clipF (-u, k));
            prev = v;
        }
    }
}

TEST_CASE ("master_clip_clipFI_derivative_is_clipF", "[master_clip]")
{
    const double h = 1e-5;
    const std::vector<double> pts0 = { 0.3, 0.7, 0.99, 1.01, 1.5, 2.5, -0.7, -1.5 };
    const std::vector<double> pts35 = { 0.3, 0.6, 0.7, 0.9, 1.1, 1.3, 1.4, 2.5, -0.8, -1.2 };
    for (double k : { 0.0, 0.35 }) {
        for (double u : (k == 0 ? pts0 : pts35)) {
            const double num = (clipFI (u + h, k) - clipFI (u - h, k)) / (2 * h);
            const double ref = clipF (u, k);
            INFO ("k=" << k << " u=" << u << " num=" << num << " ref=" << ref);
            CHECK (std::abs (num - ref) <= 1e-6 * std::abs (ref));
        }
    }
}

TEST_CASE ("master_clip_up2_down2_roundtrip", "[master_clip]")
{
    const std::size_t n = 4800;
    const auto x = sine (n, 1000.0, 0.7);
    const auto y = down2 (down2 (up2 (up2 (x, hb1()), hb2()), hb2()), hb1());
    REQUIRE (y.size() == n);
    std::vector<double> e (n, 0.0);
    for (std::size_t i = 0; i < n; ++i)
        e[i] = y[i] - x[i];
    const double db = 20 * std::log10 (rms (e, 200, n - 200) / rms (x, 200, n - 200));
    std::printf ("master_clip roundtrip residual: %.2f dB\n", db);
    CHECK (db <= -60.0);

    // lengths
    CHECK (up2 (x, hb1()).size() == 2 * n);
    CHECK (down2 (up2 (x, hb1()), hb1()).size() == n);
    // the even samples of up2 are the input
    const auto u = up2 (x, hb1());
    bool same = true;
    for (std::size_t i = 0; i < n; ++i)
        same = same && u[2 * i] == x[i];
    CHECK (same);
}

TEST_CASE ("master_clip_clipRun_identity_under_knee", "[master_clip]")
{
    const std::size_t n = 4800;
    const double thr = 0.9, k = 0.35;
    for (double hz : { 1000.0, 10000.0 }) {
        const auto x = sine (n, hz, 0.4); // |u| = 0.444 < 1 - k
        const auto y = clipRun (x, nullptr, thr, k);
        REQUIRE (y.size() == n);
        const double db = 20 * std::log10 (rms (y, 200, n - 200) / rms (x, 200, n - 200));
        std::printf ("master_clip under knee %.0f Hz: gain %.5f dB\n", hz, db);
        CHECK (std::abs (db) <= 0.03);
    }
}

TEST_CASE ("master_clip_clipRun_hard_drive_bounded", "[master_clip]")
{
    const std::size_t n = 4800;
    const double thr = 0.8;
    for (double k : { 0.0, 0.35 }) {
        const auto x = sine (n, 1000.0, 4 * thr);
        const auto y = clipRun (x, nullptr, thr, k);
        double peak = 0;
        for (double v : y)
            peak = std::max (peak, std::abs (v));
        std::printf ("master_clip hard drive k=%.2f: peak/thr = %.6f\n", k, peak / thr);
        CHECK (peak <= thr * (1 + 5e-3));   // the half-band decimation rings ~0.37 % over thr, same in ref/js/master.js (1.003665); the LIMIT stage holds the ceiling
        CHECK (peak > 0.5 * thr);
    }
}

TEST_CASE ("master_clip_clipRun_per_sample_thr_equals_scalar", "[master_clip]")
{
    const std::size_t n = 2000;
    const double thr = 0.7, k = 0.35;
    const auto x = sine (n, 3000.0, 2.0);
    const std::vector<double> t (n, thr);
    const auto a = clipRun (x, nullptr, thr, k);
    const auto b = clipRun (x, t.data(), 0.0, k);
    REQUIRE (a.size() == b.size());
    bool same = true;
    for (std::size_t i = 0; i < n; ++i)
        same = same && a[i] == b[i];
    CHECK (same);
}

TEST_CASE ("master_clip_clipRun_short_inputs", "[master_clip]")
{
    for (std::size_t n : { std::size_t (0), std::size_t (1), std::size_t (3), std::size_t (40) }) {
        const auto x = sine (n, 1000.0, 2.0);
        const auto y = clipRun (x, nullptr, 1.0, 0.35);
        CHECK (y.size() == n);
        for (double v : y)
            CHECK (std::isfinite (v));
    }
}
