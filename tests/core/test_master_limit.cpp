// Tests for the LIMIT stage of the master port (src/core/master/master_limit.h). The golden comparison against master.js is
// in the golden_master_chain_ tests (W3-A), not here.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "core/master/master_limit.h"

namespace
{
using namespace bd::master;

constexpr double kPiL = 3.141592653589793;

double dbToLin (double db) { return std::pow (10.0, db / 20.0); }
double linToDb (double lin) { return 20.0 * std::log10 (lin); }

// 808-like: decaying 50 Hz sine plus a click on the first samples, peak well above the ceiling.
std::vector<double> synth808 (std::size_t n, double amp)
{
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double> (i) / kSR;
        x[i] = amp * std::exp (-3.0 * t) * std::sin (2 * kPiL * 50.0 * t);
    }
    for (std::size_t i = 0; i < 6 && i < n; ++i)
        x[i] += (i % 2 ? -0.9 : 1.1) * (1.0 - static_cast<double> (i) / 6.0);
    return x;
}

// Hard start: a 1 kHz tone that begins with a jump at sample 0.
std::vector<double> hardStart (std::size_t n, double amp)
{
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = amp * std::sin (2 * kPiL * 1000.0 * static_cast<double> (i) / kSR + kPiL / 2);
    return x;
}

std::vector<double> sineSub (std::size_t n, double amp)
{
    std::vector<double> s (n);
    for (std::size_t i = 0; i < n; ++i)
        s[i] = amp * std::exp (-2.0 * static_cast<double> (i) / kSR) * std::sin (2 * kPiL * 40.0 * static_cast<double> (i) / kSR);
    return s;
}

std::vector<double> sumOf (const std::vector<double>& a, const std::vector<double>* b)
{
    std::vector<double> r = a;
    if (b)
        for (std::size_t i = 0; i < r.size(); ++i)
            r[i] += (*b)[i];
    return r;
}
} // namespace

TEST_CASE ("master_limit_808_ceiling_samples_and_true_peak", "[master_limit]")
{
    const double c = dbToLin (-1.0);
    for (const bool withSub : { false, true }) {
        const std::size_t n = 24000;
        std::vector<double> m = synth808 (n, 1.8);
        const std::vector<double> sub = sineSub (n, 0.3);
        std::vector<double*> chs { m.data() };
        const double gMin = limitRun (chs, n, withSub ? sub.data() : nullptr, c, 50.0, 0, n);
        CHECK (gMin < 1.0);
        CHECK (gMin > 0.0);
        double worst = 0;
        for (std::size_t i = 0; i < n; ++i)
            worst = std::max (worst, std::abs (m[i] + (withSub ? sub[i] : 0.0)));
        CHECK (worst <= c + 1e-12);
        const double tp = truePeak (m, withSub ? &sub : nullptr);
        CHECK (linToDb (tp) <= linToDb (c) + 0.02);
    }
}

TEST_CASE ("master_limit_hard_start_true_peak", "[master_limit]")
{
    const double c = dbToLin (-0.3);
    const std::size_t n = 4800;
    std::vector<double> m = hardStart (n, 1.6);
    std::vector<double*> chs { m.data() };
    limitRun (chs, n, nullptr, c, 50.0, 0, n);
    CHECK (linToDb (truePeak (m)) <= linToDb (c) + 0.2);
}

TEST_CASE ("master_limit_gain_never_above_one_and_quiet_input_untouched", "[master_limit]")
{
    const double c = dbToLin (-1.0);
    const std::size_t n = 12000;
    const std::vector<double> in = synth808 (n, 1.8);
    std::vector<double> m = in;
    std::vector<double*> chs { m.data() };
    limitRun (chs, n, nullptr, c, 30.0, 0, n);
    for (std::size_t i = 0; i < n; ++i)
        REQUIRE (std::abs (m[i]) <= std::abs (in[i]) + 1e-15);

    std::vector<double> quiet = synth808 (n, 0.1);
    for (std::size_t i = 0; i < 6; ++i)
        quiet[i] = 0.0; // no click
    const std::vector<double> ref = quiet;
    std::vector<double*> qc { quiet.data() };
    CHECK (limitRun (qc, n, nullptr, c, 30.0, 0, n) == 1.0);
    CHECK (quiet == ref);
}

TEST_CASE ("master_limit_stereo_linked_same_gain", "[master_limit]")
{
    const double c = dbToLin (-1.0);
    const std::size_t n = 12000;
    std::vector<double> r = synth808 (n, 1.2);
    std::vector<double> l (n);
    for (std::size_t i = 0; i < n; ++i)
        l[i] = 2.0 * r[i];
    std::vector<double*> chs { l.data(), r.data() };
    limitRun (chs, n, nullptr, c, 40.0, 0, n);
    double worst = 0;
    for (std::size_t i = 0; i < n; ++i)
        worst = std::max (worst, std::abs (l[i] - 2.0 * r[i]));
    CHECK (worst <= 1e-12);
    double peak = 0;
    for (std::size_t i = 0; i < n; ++i)
        peak = std::max (peak, std::abs (l[i]));
    CHECK (peak <= c + 1e-12);
}

TEST_CASE ("master_limit_sub_envelope_not_below_sub", "[master_limit]")
{
    const std::size_t n = 30000;
    const std::vector<double> s = sineSub (n, 0.8);
    const std::vector<double> env = subEnvelope (s);
    REQUIRE (env.size() == n);
    for (std::size_t i = 0; i < n; ++i)
        REQUIRE (env[i] >= std::abs (s[i]));
    CHECK (subEnvelope ({}).empty());

    // an isolated spike is spread over +-20 ms (sliding max) and then averaged: env stays positive at +-20 ms from it
    std::vector<double> sp (n, 0.0);
    sp[15000] = 1.0;
    const std::vector<double> e2 = subEnvelope (sp);
    CHECK (e2[15000] >= 1.0);
    CHECK (e2[15000 + 960] > 0.0);
    CHECK (e2[15000 + 960 + 481] == 0.0);
}

TEST_CASE ("master_limit_true_peak_of_quarter_rate_sine", "[master_limit]")
{
    // fs/4, phase 45 deg: the samples are +-0.7071, the real peak (1.0) lies half a sample away.
    const std::size_t n = 512;
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = std::sin (kPiL / 2.0 * static_cast<double> (i) + kPiL / 4.0);
    double samplePeak = 0;
    for (const double v : x)
        samplePeak = std::max (samplePeak, std::abs (v));
    CHECK (samplePeak < 0.71);

    // the interpolation itself (what truePeak evaluates between the samples) reaches 1.0 within 0.01 in the steady state
    double inner = 0;
    for (int p = 1; p <= 7; ++p)
        for (std::ptrdiff_t i = 40; i < static_cast<std::ptrdiff_t> (n) - 40; ++i)
            inner = std::max (inner, std::abs (interp (x.data(), static_cast<std::ptrdiff_t> (n), i, tpk (p).data())));
    CHECK (std::abs (inner - 1.0) < 0.01);

    // truePeak of the whole buffer also measures the cut-off edges (a jump into silence), which ring: master.js gives
    // 1.010618 for this buffer (node, master.js:322-336), so the buffer reads 1.0106 and never less than 1.0
    const double tp = truePeak (x);
    CHECK (tp >= 1.0);
    CHECK (std::abs (tp - 1.010618) < 1e-6);
}

TEST_CASE ("master_limit_true_peak_skip_rule_matches_js", "[master_limit]")
{
    // master.js:330 skips pairs below 0.9 of the running peak. With a slow fade the running peak reaches 0.9 on the way up and
    // the steady-state intersample peak is never measured: master.js gives 0.894186 (node) for this buffer. Literal port: same.
    const std::size_t n = 512, fade = 64;
    std::vector<double> x (n);
    for (std::size_t i = 0; i < n; ++i) {
        double w = 1.0;
        if (i < fade)
            w = 0.5 - 0.5 * std::cos (kPiL * static_cast<double> (i) / static_cast<double> (fade));
        if (i >= n - fade)
            w = 0.5 - 0.5 * std::cos (kPiL * static_cast<double> (n - 1 - i) / static_cast<double> (fade));
        x[i] = w * std::sin (kPiL / 2.0 * static_cast<double> (i) + kPiL / 4.0);
    }
    CHECK (std::abs (truePeak (x) - 0.894186) < 1e-6);
}

TEST_CASE ("master_limit_true_peak_add_equals_sum", "[master_limit]")
{
    const std::size_t n = 6000;
    const std::vector<double> a = synth808 (n, 0.9);
    const std::vector<double> b = sineSub (n, 0.4);
    const double withAdd = truePeak (a, &b);
    const double summed = truePeak (sumOf (a, &b));
    CHECK (std::abs (withAdd - summed) <= 1e-12);
}

TEST_CASE ("master_limit_division_by_zero_follows_ieee", "[master_limit]")
{
    // m = 0 with the sub alone above the ceiling: (c - s) / 0 = -inf for s > c -> 0; s < -c gives (-c - s) / 0 = +inf
    CHECK (needG (0.0, 2.0, 1.0) == 0.0);
    CHECK (needG (0.0, -2.0, 1.0) == std::numeric_limits<double>::infinity());
    CHECK (needG (0.0, 0.5, 1.0) == 1.0);

    // silent main with a hot sub does not crash and stays silent
    const std::size_t n = 2000;
    std::vector<double> m (n, 0.0);
    const std::vector<double> sub (n, 1.5);
    std::vector<double*> chs { m.data() };
    limitRun (chs, n, sub.data(), 0.9, 30.0, 0, n);
    for (const double v : m)
        REQUIRE (v == 0.0);

    // empty buffer
    std::vector<double*> e { m.data() };
    CHECK (limitRun (e, 0, nullptr, 0.9, 30.0, 0, 0) == 1.0);
}
