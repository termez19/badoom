// Property tests of bd::master::processEx / processLoop (src/core/master/master.h): a port of the checks of the reference page
// that matter for the plugin (ref-page master-check.js sections 1, 2, 4, 5, 6, 8, 9). Synthetic inputs only, no golden files:
// kick-like decaying sines with a hard start, white noise from an LCG, tones. Tolerances are the ones of the page checks.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "core/master/master.h"
#include "core/master/master_settings.h"

namespace
{
using namespace bd::master;
using Vec = std::vector<double>;

constexpr double kPiP = 3.141592653589793;
constexpr double kSRP = 48000.0; // master.js SR

double db (double v) { return 20.0 * std::log10 (std::max (v, 1e-15)); } // master-check.js:8

// The page rounds its sources to Float32: so do these.
double asFloat (double v) { return static_cast<double> (static_cast<float> (v)); }

// ---------- independent measures (master-check.js:34-55) ----------

// master-check.js:34 i0 (own, 50 terms; not the code under test)
double besselI0 (double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 50; ++k) {
        const double q = x / (2.0 * k);
        t *= q * q;
        s += t;
    }
    return s;
}

// 15 fractional-delay phases, 64-tap Kaiser sinc (beta 10), each normalised to a unit sum
const std::array<std::array<double, 64>, 15>& tp16Table()
{
    static const auto table = [] {
        std::array<std::array<double, 64>, 15> out {};
        for (int p = 1; p < 16; ++p) {
            const double f = p / 16.0;
            std::array<double, 64>& h = out[static_cast<std::size_t> (p - 1)];
            double sum = 0;
            for (int k = 0; k < 64; ++k) {
                const double t = k - 31 - f, r = t / 32.5;
                h[static_cast<std::size_t> (k)] = (std::sin (kPiP * t) / (kPiP * t)) * (std::abs (r) < 1 ? besselI0 (10 * std::sqrt (1 - r * r)) / besselI0 (10) : 0.0);
                sum += h[static_cast<std::size_t> (k)];
            }
            for (double& v : h)
                v /= sum;
        }
        return out;
    }();
    return table;
}

// master-check.js:37 truePeak16: brute 16x on every interval with a sample above `near` x peak
double truePeak16 (const Vec& x, double nearFrac = 0.5)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (x.size());
    double pk = 0;
    for (double v : x)
        pk = std::max (pk, std::abs (v));
    const double lim = nearFrac * pk;
    for (std::ptrdiff_t i = 0; i + 1 < n; ++i) {
        if (std::abs (x[static_cast<std::size_t> (i)]) < lim && std::abs (x[static_cast<std::size_t> (i + 1)]) < lim)
            continue;
        for (const auto& h : tp16Table()) {
            double a = 0;
            for (int k = 0; k < 64; ++k) {
                const std::ptrdiff_t j = i - 31 + k;
                if (j >= 0 && j < n)
                    a += h[static_cast<std::size_t> (k)] * x[static_cast<std::size_t> (j)];
            }
            pk = std::max (pk, std::abs (a));
        }
    }
    return pk;
}

double rmsOf (const Vec& x)
{
    double s = 0;
    for (double v : x)
        s += v * v;
    return std::sqrt (s / static_cast<double> (std::max<std::size_t> (1, x.size())));
}

// master-check.js:47 rms2 (right empty = right is left)
double rms2 (const Result& r)
{
    const Vec& rr = r.right.empty() ? r.left : r.right;
    return std::sqrt ((rmsOf (r.left) * rmsOf (r.left) + rmsOf (rr) * rmsOf (rr)) / 2);
}

bool allFinite (const Vec& v)
{
    for (double a : v)
        if (! std::isfinite (a))
            return false;
    return true;
}

struct Spec {
    Vec re, im;
    std::size_t n = 0;
};

// master-check.js:48 fft: zero-padded to a power of two, radix-2 with a running twiddle
Spec fft (const Vec& x)
{
    std::size_t n = 1;
    while (n < x.size())
        n <<= 1;
    Spec F;
    F.n = n;
    F.re.assign (n, 0.0);
    F.im.assign (n, 0.0);
    std::copy (x.begin(), x.end(), F.re.begin());
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap (F.re[i], F.re[j]);
            std::swap (F.im[i], F.im[j]);
        }
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2 * kPiP / static_cast<double> (len), wr = std::cos (ang), wi = std::sin (ang);
        for (std::size_t i = 0; i < n; i += len) {
            double cr = 1, ci = 0;
            for (std::size_t j = 0; j < len / 2; ++j) {
                const std::size_t a = i + j, b = a + len / 2;
                const double tr = F.re[b] * cr - F.im[b] * ci, ti = F.re[b] * ci + F.im[b] * cr;
                F.re[b] = F.re[a] - tr;
                F.im[b] = F.im[a] - ti;
                F.re[a] += tr;
                F.im[a] += ti;
                const double nc = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nc;
            }
        }
    }
    return F;
}

// master-check.js:53 bandE
double bandE (const Spec& F, double f0, double f1)
{
    double e = 0;
    const std::size_t k0 = static_cast<std::size_t> (std::max (1.0, std::floor (f0 * static_cast<double> (F.n) / kSRP)));
    const std::size_t k1 = static_cast<std::size_t> (std::min (static_cast<double> (F.n / 2), std::ceil (f1 * static_cast<double> (F.n) / kSRP)));
    for (std::size_t k = k0; k < k1; ++k)
        e += F.re[k] * F.re[k] + F.im[k] * F.im[k];
    return e;
}

// ---------- synthetic sources ----------

// ref/js/kick.js:216 curveY: segment shape, c in -1..1 (0 straight, < 0 fast then slow)
double curveY (double x, double c)
{
    const double k = c * 10;
    if (k > -1e-4 && k < 1e-4)
        return x;
    return (std::exp (k * x) - 1) / (std::exp (k) - 1);
}

struct Pt {
    double t, v, c; // ms, value (Hz or gain), curve of the segment that starts here
};

// Piecewise value at t ms: log-frequency interpolation for the pitch, linear for the amp (as the page's start shapes)
double segAt (const std::vector<Pt>& pts, double tMs, bool logDomain)
{
    std::size_t s = 0;
    while (s + 2 < pts.size() && tMs >= pts[s + 1].t)
        ++s;
    const Pt &a = pts[s], &b = pts[s + 1];
    const double d = b.t - a.t, x = std::min (1.0, std::max (0.0, d > 0 ? (tMs - a.t) / d : 1.0));
    if (logDomain)
        return std::exp (std::log (a.v) + (std::log (b.v) - std::log (a.v)) * curveY (x, a.c));
    return a.v + (b.v - a.v) * curveY (x, a.c);
}

// Kick-like: a sine whose pitch and amplitude follow the page's start shapes (master-check.js:14-16), phase starts at pi/2 so the
// first sample is already at full level (a hard start). Mild saturation (tanh), normalised to `peak`, rounded to float.
Vec kickSource (const std::vector<Pt>& pitch, const std::vector<Pt>& amp, double drive, double peak)
{
    const std::size_t n = static_cast<std::size_t> (amp.back().t * kSRP / 1000.0);
    Vec x (n);
    double ph = kPiP / 2, mx = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double tMs = static_cast<double> (i) * 1000.0 / kSRP;
        x[i] = std::tanh (drive * std::sin (ph)) * segAt (amp, tMs, false);
        ph += 2 * kPiP * segAt (pitch, tMs, true) / kSRP;
        mx = std::max (mx, std::abs (x[i]));
    }
    for (double& v : x)
        v = asFloat (v * peak / mx);
    return x;
}

// the clean sub: 55 Hz decaying sine (sine start), sample peak `peak` (before the float rounding)
Vec subSource (std::size_t n, double peak)
{
    Vec x (n);
    double mx = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double> (i) / kSRP, len = static_cast<double> (n) / kSRP;
        x[i] = std::exp (-t / 0.4) * std::max (0.0, 1.0 - t / len) * std::sin (2 * kPiP * 55.0 * t);
        mx = std::max (mx, std::abs (x[i]));
    }
    for (double& v : x)
        v = asFloat (v * peak / mx);
    return x;
}

struct Source {
    const char* name;
    Vec x;
    Vec sub; // empty = no sub
};

// 808 1200 ms and kick 320 ms (the page start shapes, peak -1.2 dBFS), and the same two with a clean sub
const std::array<Source, 4>& sources()
{
    static const std::array<Source, 4> s = [] {
        const double pk = std::pow (10.0, -1.2 / 20.0);
        Vec s808 = kickSource ({ { 0, 110, -0.55 }, { 60, 60, -0.35 }, { 200, 55, 0 } }, { { 0, 1, 0 }, { 200, 0.9, -0.2 }, { 820, 0.32, -0.3 }, { 1200, 0, 0 } }, 1.3, pk),
             skick = kickSource ({ { 0, 330, -0.65 }, { 24, 98, -0.45 }, { 100, 55, 0 } }, { { 0, 1, 0 }, { 45, 0.94, -0.2 }, { 200, 0.3, -0.3 }, { 320, 0, 0 } }, 1.3, pk);
        Vec sub808 = subSource (s808.size(), 0.434), subKick = subSource (skick.size(), 0.434);
        return std::array<Source, 4> { Source { "808 1200 ms", s808, {} }, Source { "kick 320 ms", skick, {} },
                                       Source { "808 + sub", s808, sub808 }, Source { "kick + sub", skick, subKick } };
    }();
    return s;
}

Result run (const Vec& x, const MasterSettings& s, const Vec* sub = nullptr, bool parts = false, bool loop = false)
{
    Ctx c;
    c.sub = (sub && ! sub->empty()) ? sub->data() : nullptr;
    c.parts = parts;
    c.loop = loop;
    return loop ? processLoop (x.data(), x.size(), s, c) : processEx (x.data(), x.size(), s, c);
}

// JS: 'both' etc. in the same spelling
MasterSettings::Mode modeOf (int i) { return i == 0 ? MasterSettings::Mode::clip : i == 1 ? MasterSettings::Mode::limit : MasterSettings::Mode::both; }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// 1. bypass identities (master-check.js:59-68)
TEST_CASE ("master_props_bypass", "[master_props]")
{
    for (const Source& src : sources()) {
        if (! src.sub.empty())
            continue;
        Vec x = src.x;
        const double pk = truePeak16 (x);
        if (pk > 0.89)
            for (double& v : x)
                v = asFloat (v * (0.89 / pk)); // under -0.3 dBFS: the limiter has nothing to do
        INFO (src.name);

        const Result r = run (x, MasterSettings {});
        REQUIRE (r.left.size() == x.size());
        CHECK (r.right.empty());
        std::size_t bad = 0;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (static_cast<float> (r.left[i]) != static_cast<float> (x[i]))
                ++bad;
        CHECK (bad == 0);

        MasterSettings w0; // wide 0: the filter is on, the right channel is not created
        w0.filter.amount = -0.4;
        w0.filter.res = 0.5;
        w0.wide.amount = 0;
        CHECK (run (x, w0).right.empty());

        MasterSettings f0; // filter 0 with res / slope / keepSub set: identical to the input
        f0.filter.amount = 0;
        f0.filter.res = 0.9;
        f0.filter.slope = 24;
        f0.filter.keepSub = true;
        const Result rf = run (x, f0);
        REQUIRE (rf.left.size() == x.size());
        CHECK (rf.right.empty());
        bad = 0;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (static_cast<float> (rf.left[i]) != static_cast<float> (x[i]))
                ++bad;
        CHECK (bad == 0);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// 2. wide: L + R = 2M, lows mono (master-check.js:70-81)
TEST_CASE ("master_props_wide_sum_and_lows", "[master_props]")
{
    for (const Source& src : sources()) {
        if (! src.sub.empty())
            continue;
        Vec x = src.x;
        for (double& v : x)
            v = asFloat (v * 0.5);
        for (double w : { 0.5, 1.0 })
            for (double xo : { 300.0, 1500.0, 8000.0 }) {
                INFO (src.name << " w " << w << " xover " << xo);
                MasterSettings midSet; // the mid: filter only
                midSet.filter.amount = 0.15;
                MasterSettings set = midSet;
                set.wide.amount = w;
                set.wide.xover = xo;
                const Vec mid = run (x, midSet).left;
                const Result r = run (x, set);
                REQUIRE (r.left.size() == mid.size());
                REQUIRE (r.right.size() == mid.size());
                double e64 = 0;
                Vec S (mid.size());
                for (std::size_t i = 0; i < mid.size(); ++i) {
                    e64 = std::max (e64, std::abs (r.left[i] + r.right[i] - 2 * mid[i]));
                    S[i] = (r.left[i] - r.right[i]) / 2;
                }
                const Spec FS = fft (S), FM = fft (mid);
                const double lowRel = 10 * std::log10 (bandE (FS, 20, xo / 2) / bandE (FM, 20, xo / 2));
                const double subRel = 10 * std::log10 (bandE (FS, 20, 120) / bandE (FM, 20, 120));
                CHECK (e64 < 1e-15);
                CHECK (lowRel < -55);
                CHECK (subRel < -60);
            }
    }
}

// L / R correlation above the crossover on white noise (master-check.js:87-94)
TEST_CASE ("master_props_wide_correlation", "[master_props]")
{
    // master-check.js:87: the page LCG runs in doubles (seed * 1103515245 loses low bits above 2^53), then ToUint32
    double seed = 7;
    Vec nz (48000);
    for (double& v : nz) {
        seed = std::fmod (seed * 1103515245.0 + 12345.0, 4294967296.0);
        v = asFloat (0.2 * asFloat (seed / 4294967296.0 - 0.5));
    }
    for (double w : { 0.25, 0.5, 1.0 }) {
        MasterSettings set;
        set.wide.amount = w;
        set.wide.xover = 1500;
        const Result r = run (nz, set);
        REQUIRE (r.right.size() == nz.size());
        const Spec FL = fft (r.left), FR = fft (r.right);
        double lr = 0, ll = 0, rr = 0;
        const std::size_t k0 = static_cast<std::size_t> (std::floor (3000.0 * static_cast<double> (FL.n) / kSRP));
        const std::size_t k1 = static_cast<std::size_t> (std::floor (18000.0 * static_cast<double> (FL.n) / kSRP));
        for (std::size_t k = k0; k < k1; ++k) {
            lr += FL.re[k] * FR.re[k] + FL.im[k] * FR.im[k];
            ll += FL.re[k] * FL.re[k] + FL.im[k] * FL.im[k];
            rr += FR.re[k] * FR.re[k] + FR.im[k] * FR.im[k];
        }
        const double cor = lr / std::sqrt (ll * rr), want = (1 - w * w) / (1 + w * w);
        INFO ("width " << w << " correlation " << cor << " designed " << want);
        CHECK (std::abs (cor - want) < 0.03);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// 4 / 5. no NaN, true peak <= ceiling on 120 random settings, edge inputs (master-check.js:126-152)
TEST_CASE ("master_props_random_finite_and_true_peak", "[master_props]")
{
    std::uint32_t seed = 11; // master-check.js:129 (the products stay below 2^53 there, so uint32 arithmetic is the same)
    auto rnd = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double> (seed) / 4294967296.0;
    };
    auto ext = [&rnd] (double lo, double hi) {
        const double u = rnd();
        return u < 0.15 ? lo : u > 0.85 ? hi : lo + (hi - lo) * rnd();
    };
    auto pickIdx = [&rnd] (std::size_t len) { return static_cast<std::size_t> (std::floor (rnd() * static_cast<double> (len))); };

    double worst = -99;
    bool nanFree = true;
    int withSub = 0, withoutSub = 0;
    for (int t = 0; t < 120; ++t) {
        const Source& src = sources()[pickIdx (4)];
        MasterSettings set; // same draw order as the page
        set.filter.amount = ext (-1, 1);
        set.filter.slope = pickIdx (2) == 0 ? 12 : 24;
        set.filter.res = ext (0, 0.9);
        set.filter.keepSub = rnd() < 0.3;
        set.wide.amount = ext (0, 1);
        set.wide.xover = ext (300, 8000);
        set.wide.monoCheck = rnd() < 0.15;
        set.out.push = ext (0, 1);
        set.out.mode = modeOf (static_cast<int> (pickIdx (3)));
        set.out.knee = ext (0, 1);
        set.out.release = ext (10, 500);
        set.out.ceiling = ext (-12, 0);
        const double gain = std::array<double, 3> { 1, 2, 4 }[pickIdx (3)]; // also hot inputs (+6, +12 dB)
        Vec x = src.x;
        for (double& v : x)
            v = asFloat (v * gain);
        (src.sub.empty() ? withoutSub : withSub)++;
        const Result r = run (x, set, &src.sub);
        const Vec& rr = r.right.empty() ? r.left : r.right;
        REQUIRE (r.left.size() == x.size());
        if (! allFinite (r.left) || ! allFinite (rr))
            nanFree = false;
        const double tp = std::max (truePeak16 (r.left), truePeak16 (rr));
        const double over = db (tp) - set.out.ceiling;
        worst = std::max (worst, over);
        INFO ("render " << t << " " << src.name << " gain " << gain << " filter " << set.filter.amount << " slope " << set.filter.slope << " res "
                        << set.filter.res << " keepSub " << set.filter.keepSub << " wide " << set.wide.amount << " xover " << set.wide.xover
                        << " mono " << set.wide.monoCheck << " push " << set.out.push << " mode " << modeName (set.out.mode) << " knee "
                        << set.out.knee << " release " << set.out.release << " ceiling " << set.out.ceiling << " over " << over);
        CHECK (over <= 0.2);
    }
    CHECK (nanFree);
    CHECK (withSub > 0);
    CHECK (withoutSub > 0);
    INFO ("worst true peak vs ceiling " << worst << " dB");
    CHECK (worst <= 0.2);
}

TEST_CASE ("master_props_edge_inputs", "[master_props]")
{
    MasterSettings set; // master-check.js:150
    set.filter.amount = 0.7;
    set.filter.res = 0.9;
    set.wide.amount = 1;
    set.out.push = 1;
    set.out.mode = MasterSettings::Mode::both;

    const Vec none;
    const Result r0 = processEx (none.data(), 0, set, Ctx {});
    CHECK (r0.left.empty());
    CHECK (r0.right.empty());

    for (std::size_t n : { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 7 } }) {
        INFO ("n " << n);
        Vec x (n, 0.5);
        const Result r = run (x, set);
        CHECK (r.left.size() == n);
        CHECK (r.right.size() == n);
        CHECK (allFinite (r.left));
        CHECK (allFinite (r.right));
    }
    for (const Vec& x : { Vec (1000, 0.0), Vec (10, 1e-30) }) {
        INFO ("n " << x.size() << " first " << x[0]);
        const Result r = run (x, set);
        CHECK (r.left.size() == x.size());
        CHECK (r.right.size() == x.size());
        CHECK (allFinite (r.left));
        CHECK (allFinite (r.right));
        CHECK (std::isfinite (r.truePeakDb));
        CHECK (std::isfinite (r.grDb));
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// 6. never weak: RMS non-decreasing with push (master-check.js:154-164)
TEST_CASE ("master_props_rms_monotone_with_push", "[master_props]")
{
    for (std::size_t si = 0; si < 2; ++si) {
        const Source& src = sources()[si];
        for (int mi = 0; mi < 3; ++mi)
            for (double w : { 0.0, 1.0 }) {
                double prev = -std::numeric_limits<double>::infinity(), minStep = std::numeric_limits<double>::infinity();
                for (int i = 0; i <= 20; ++i) {
                    MasterSettings set;
                    set.wide.amount = w;
                    set.out.push = i / 20.0;
                    set.out.mode = modeOf (mi);
                    const double v = db (rms2 (run (src.x, set)));
                    if (i > 0)
                        minStep = std::min (minStep, v - prev);
                    prev = v;
                }
                INFO (src.name << " mode " << modeName (modeOf (mi)) << " wide " << w << " min step " << minStep);
                CHECK (minStep >= -1e-6);
            }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// 8. the sub goes straight to the out (master-check.js:177-188)
TEST_CASE ("master_props_sub_untouched", "[master_props]")
{
    std::vector<MasterSettings> sets (4);
    sets[1].filter.amount = 0.6;
    sets[1].filter.res = 0.8;
    sets[1].wide.amount = 1;
    sets[1].out.push = 1;
    sets[1].out.mode = MasterSettings::Mode::clip;
    sets[2].filter.amount = -0.4;
    sets[2].wide.amount = 0.5;
    sets[2].out.push = 0.7;
    sets[2].out.mode = MasterSettings::Mode::both;
    sets[2].out.ceiling = -3;
    sets[3].out.push = 1;
    sets[3].out.mode = MasterSettings::Mode::limit;

    for (std::size_t si = 2; si < 4; ++si) {
        const Source& src = sources()[si];
        for (std::size_t k = 0; k < sets.size(); ++k) {
            const MasterSettings& set = sets[k];
            const Result r = run (src.x, set, &src.sub, true);
            INFO (src.name << " set " << k);
            REQUIRE (r.left.size() == src.sub.size());
            REQUIRE (r.mainL.size() == src.sub.size());
            const Vec& oR = r.right.empty() ? r.left : r.right;
            const Vec& mR = r.mainR.empty() ? r.mainL : r.mainR;
            double mx = 0;
            for (std::size_t i = 0; i < src.sub.size(); ++i) {
                mx = std::max (mx, std::abs (r.left[i] - r.mainL[i] - src.sub[i] * r.subGain));
                mx = std::max (mx, std::abs (oR[i] - mR[i] - src.sub[i] * r.subGain));
            }
            CHECK (mx < 1e-15);
            CHECK (r.subGain == 1.0);
            const double tp = std::max (truePeak16 (r.left), truePeak16 (oR));
            CHECK (db (tp) <= normalize (set).out.ceiling + 0.02);
        }
    }

    // a sub that is alone over the ceiling: one static cap (master-check.js:187)
    const Source& s808 = sources()[2];
    Vec hot (s808.sub.size());
    for (std::size_t i = 0; i < hot.size(); ++i)
        hot[i] = asFloat (s808.sub[i] * 3);
    const Result r = run (s808.x, MasterSettings {}, &hot);
    const Vec& oR = r.right.empty() ? r.left : r.right;
    Vec capped (hot.size());
    for (std::size_t i = 0; i < hot.size(); ++i)
        capped[i] = asFloat (hot[i] * r.subGain);
    INFO ("subGain " << db (r.subGain) << " dB");
    CHECK (std::abs (db (r.subGain) - (-2.61)) < 0.05);
    CHECK (std::abs (db (truePeak16 (capped)) - (-0.31)) < 0.03);
    CHECK (db (std::max (truePeak16 (r.left), truePeak16 (oR))) <= -0.3 + 0.02);
}

// ---------------------------------------------------------------------------------------------------------------------
// 9. held loop: seam step vs inner step, every turn the same (master-check.js:190-205)
TEST_CASE ("master_props_loop_seam_and_turns", "[master_props]")
{
    const std::size_t per = 872, n = per * 4; // 4 cycles of 55.05 Hz + a little fizz, a whole number of samples
    Vec main (n), sub (n);
    for (std::size_t i = 0; i < n; ++i) {
        const double ph = 2 * kPiP * static_cast<double> (i) / static_cast<double> (per);
        main[i] = asFloat (0.5 * std::tanh (2 * std::sin (ph)) + 0.05 * std::sin (37 * ph + std::sin (3 * ph)));
        sub[i] = asFloat (0.35 * std::sin (ph + 0.3));
    }
    std::vector<MasterSettings> sets (4);
    sets[0].filter.amount = 0.3;
    sets[0].filter.res = 0.7;
    sets[1].filter.amount = -0.6;
    sets[1].filter.res = 0.9;
    sets[1].filter.slope = 24;
    sets[1].wide.amount = 1;
    sets[1].wide.xover = 600;
    sets[2].wide.amount = 1;
    sets[2].out.push = 1;
    sets[2].out.mode = MasterSettings::Mode::both;
    sets[2].out.release = 300;
    sets[3].filter.amount = 0.5;
    sets[3].filter.keepSub = true;
    sets[3].wide.amount = 0.7;
    sets[3].out.push = 0.8;
    sets[3].out.mode = MasterSettings::Mode::clip;
    sets[3].out.knee = 0;

    for (std::size_t k = 0; k < sets.size(); ++k) {
        const MasterSettings& set = sets[k];
        const Result r = run (main, set, &sub, false, true);
        REQUIRE (r.left.size() == n);
        const Vec& rR = r.right.empty() ? r.left : r.right;
        double inner = 0;
        for (std::size_t i = 1; i < n; ++i)
            inner = std::max ({ inner, std::abs (r.left[i] - r.left[i - 1]), std::abs (rR[i] - rR[i - 1]) });
        const double seam = std::max (std::abs (r.left[0] - r.left[n - 1]), std::abs (rR[0] - rR[n - 1]));

        const std::size_t K = 7;
        Vec m7 (n * K), s7 (n * K);
        for (std::size_t t = 0; t < K; ++t) {
            std::copy (main.begin(), main.end(), m7.begin() + static_cast<std::ptrdiff_t> (t * n));
            std::copy (sub.begin(), sub.end(), s7.begin() + static_cast<std::ptrdiff_t> (t * n));
        }
        const Result r7 = run (m7, set, &s7, false, true);
        REQUIRE (r7.left.size() == n * K);
        const Vec& r7R = r7.right.empty() ? r7.left : r7.right;
        double turn = 0;
        for (std::size_t t = 0; t < K; ++t)
            for (std::size_t i = 0; i < n; ++i)
                turn = std::max ({ turn, std::abs (r7.left[t * n + i] - r.left[i]), std::abs (r7R[t * n + i] - rR[i]) });
        INFO ("set " << k << " seam " << seam << " inner max " << inner << " 7 turns vs one " << turn);
        CHECK (seam <= inner * 1.001);
        CHECK (turn < 1e-5);
    }
}
