#include "core/master/master_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/jsmath.h"
#include "core/jsval.h"

namespace bd::master {

namespace {
// master.js:21 clamp (NaN passes through), master.js:22 num
using jsval::clamp;
using jsval::num;
} // namespace

// master.js:24
double smooth (double x)
{
    x = clamp (x, 0, 1);
    return x * x * (3 - 2 * x);
}

// master.js:27
double i0 (double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 50; k++) {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
        if (t < 1e-14 * s) break;
    }
    return s;
}

// master.js:28
double kaiser (double r, double beta)
{
    return std::fabs (r) >= 1 ? 0 : i0 (beta * jsm::sqrt (1 - r * r)) / i0 (beta);
}

// master.js:67-72
Coeffs biquad (BqType type, double f, double q)
{
    const double w0 = (kTwoPi * clamp (f, 1, kSR * 0.49)) / kSR, cw = jsm::cos (w0), sw = jsm::sin (w0), alpha = sw / (2 * q);
    double b0, b1, b2;
    const double a0 = 1 + alpha, a1 = -2 * cw, a2 = 1 - alpha;
    if (type == BqType::lp) { b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; }
    else { b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; }
    return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
}

// master.js:73-77
void bqFwd (const Coeffs& c, double* x, std::size_t n)
{
    dsp::bqRun (c, x, n);   // the same transposed direct form II from zero state, op for op
}

// master.js:78-82
void bqRev (const Coeffs& c, double* x, std::size_t n)
{
    double z1 = 0, z2 = 0;
    const double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (std::size_t i = n; i-- > 0;) {
        const double v = x[i], y = b0 * v + z1;
        z1 = b1 * v - a1 * y + z2;
        z2 = b2 * v - a2 * y;
        x[i] = y;
    }
}

namespace {
// bqFwd (c1, x) then bqFwd (c2, x) in one pass: stage 2 at sample i needs only stage 1 at i, so the two recursions overlap.
// Each stage does the arithmetic of bqFwd op for op.
void bqFwd2 (const Coeffs& c1, const Coeffs& c2, double* x, std::size_t n)
{
    double p1 = 0, p2 = 0, q1 = 0, q2 = 0;
    const double b0 = c1.b0, b1 = c1.b1, b2 = c1.b2, a1 = c1.a1, a2 = c1.a2;
    const double d0 = c2.b0, d1 = c2.b1, d2 = c2.b2, e1 = c2.a1, e2 = c2.a2;
    for (std::size_t i = 0; i < n; i++) {
        const double v = x[i], y = b0 * v + p1;
        p1 = b1 * v - a1 * y + p2;
        p2 = b2 * v - a2 * y;
        const double w = d0 * y + q1;
        q1 = d1 * y - e1 * w + q2;
        q2 = d2 * y - e2 * w;
        x[i] = w;
    }
}

// bqRev (c1, x) then bqRev (c2, x) in one pass, the same way.
void bqRev2 (const Coeffs& c1, const Coeffs& c2, double* x, std::size_t n)
{
    double p1 = 0, p2 = 0, q1 = 0, q2 = 0;
    const double b0 = c1.b0, b1 = c1.b1, b2 = c1.b2, a1 = c1.a1, a2 = c1.a2;
    const double d0 = c2.b0, d1 = c2.b1, d2 = c2.b2, e1 = c2.a1, e2 = c2.a2;
    for (std::size_t i = n; i-- > 0;) {
        const double v = x[i], y = b0 * v + p1;
        p1 = b1 * v - a1 * y + p2;
        p2 = b2 * v - a2 * y;
        const double w = d0 * y + q1;
        q1 = d1 * y - e1 * w + q2;
        q2 = d2 * y - e2 * w;
        x[i] = w;
    }
}
} // namespace

// master.js:174-179
std::vector<double> halfband (int N, double beta)
{
    const int Mid = (N - 1) / 2;
    std::vector<double> c (static_cast<std::size_t> ((Mid + 1) / 2));
    double s = 0;
    for (std::size_t i = 0; i < c.size(); i++) {
        const double o = static_cast<double> (2 * i + 1);
        c[i] = (jsm::sin ((kPi * o) / 2) / (kPi * o)) * kaiser (o / (Mid + 1), beta);
        s += c[i];
    }
    for (std::size_t i = 0; i < c.size(); i++) c[i] *= 0.25 / s; // centre tap exactly 0.5, odd taps sum to 0.5
    return c;
}

// master.js:180
const std::vector<double>& hb1()
{
    static const std::vector<double> t = halfband (71, 8);
    return t;
}

const std::vector<double>& hb2()
{
    static const std::vector<double> t = halfband (23, 8);
    return t;
}

namespace {
// master.js:252-258: 7 interpolation kernels (phase p/8, p = 1..7) of len taps, centre offset, kaiser radius and beta
std::array<std::vector<double>, 7> makeTp (int len, int centre, double radius, double beta)
{
    std::array<std::vector<double>, 7> out;
    for (int p = 1; p < 8; p++) {
        const double f = p / 8.0;
        std::vector<double> h (static_cast<std::size_t> (len));
        double s = 0;
        for (int k = 0; k < len; k++) {
            const double t = k - centre - f;
            h[static_cast<std::size_t> (k)] = (jsm::sin (kPi * t) / (kPi * t)) * kaiser (t / radius, beta);
            s += h[static_cast<std::size_t> (k)];
        }
        for (int k = 0; k < len; k++) h[static_cast<std::size_t> (k)] /= s;
        out[static_cast<std::size_t> (p - 1)] = std::move (h);
    }
    return out;
}
} // namespace

// master.js:252-254 (32 taps, kaiser(t / 16.5, 8))
const std::vector<double>& tpk (int p)
{
    static const std::array<std::vector<double>, 7> t = makeTp (32, 15, 16.5, 8);
    return t[static_cast<std::size_t> (std::clamp (p, 1, 7) - 1)];
}

// master.js:256-258 (64 taps, kaiser(t / 32.5, 9))
const std::vector<double>& tpkE (int p)
{
    static const std::array<std::vector<double>, 7> t = makeTp (64, 31, 32.5, 9);
    return t[static_cast<std::size_t> (std::clamp (p, 1, 7) - 1)];
}

// master.js:140
int hilbertK (double xover)
{
    // Math.round((3 * SR) / xover) | 1: ToInt32 of the rounded value, then | 1
    const std::int32_t r = static_cast<std::int32_t> (u32 (jsRound ((3 * kSR) / xover))) | 1;
    return std::min (255, std::max (15, static_cast<int> (r)));
}

namespace {
// master.js:142-143 for one K
std::vector<double> makeHilbert (int K)
{
    std::vector<double> h (static_cast<std::size_t> ((K + 1) / 2)); // h[i] for offset 2i+1
    for (std::size_t i = 0; i < h.size(); i++) {
        const double k = static_cast<double> (2 * i + 1);
        h[i] = (2 / (kPi * k)) * kaiser (k / (K + 2), 8);
    }
    return h;
}

// every odd K 15..255 (121 tables), built once, read-only afterwards
const std::vector<std::vector<double>>& hilbertTables()
{
    static const std::vector<std::vector<double>> t = [] {
        std::vector<std::vector<double>> v;
        for (int K = 15; K <= 255; K += 2) v.push_back (makeHilbert (K));
        return v;
    }();
    return t;
}
} // namespace

// master.js:139-145
const std::vector<double>& hilbert (double xover)
{
    return hilbertTables()[static_cast<std::size_t> ((hilbertK (xover) - 15) / 2)];
}

// master.js:92-97
Cut cutoff (double amount)
{
    const double a = clamp (num (amount, 0), -1, 1);
    if (a < 0) return { kCutLp, 20000 * jsm::pow (80.0 / 20000.0, -a) };
    if (a > 0) return { kCutHp, 20 * jsm::pow (2000.0 / 20.0, a) };
    return { kCutOff, 0 };
}

// master.js:107-119 (with filterCoefs, master.js:98-104)
std::vector<double> filterRun (const std::vector<double>& x, const MasterSettings::Filter& f)
{
    const Cut c = cutoff (f.amount);
    if (c.type == kCutOff) return x; // master.js:108 Float64Array.from(x)

    // master.js:98 resK, master.js:100-103 filterCoefs
    const double k = jsm::pow (1 - clamp (f.res, 0, 0.9), -0.6);
    const BqType type = c.type == kCutLp ? BqType::lp : BqType::hp;
    Coeffs list[2];
    std::size_t nList;
    if (f.slope == 24) {
        list[0] = biquad (type, c.hz, kBW4[0]);
        list[1] = biquad (type, c.hz, kBW4[1] * k);
        nList = 2;
    } else {
        list[0] = biquad (type, c.hz, kSqrt1_2 * k);
        nList = 1;
    }
    const double t = smooth (std::fabs (f.amount) / kTravel);
    const bool keep = f.keepSub && c.type == kCutHp;

    const std::size_t n = x.size();
    std::vector<double> low, y;
    if (keep) { // master.js:110-113 zero-phase split
        const Coeffs split = biquad (BqType::lp, kSubSplit, kSqrt1_2); // master.js:111
        low = x;
        bqFwd (split, low);
        bqRev (split, low);
        y.resize (n);
        for (std::size_t i = 0; i < n; i++) y[i] = x[i] - low[i];
    } else {
        y = x; // master.js:114
    }
    if (nList == 2) bqFwd2 (list[0], list[1], y.data(), n); // master.js:115, the two stages in one pass
    else bqFwd (list[0], y);
    if (keep)
        for (std::size_t i = 0; i < n; i++) y[i] += low[i]; // master.js:116
    if (t < 1)
        for (std::size_t i = 0; i < n; i++) y[i] = x[i] + t * (y[i] - x[i]); // master.js:117
    return y;
}

// master.js:147-163
std::vector<double> wideSide (const std::vector<double>& x, double amount, double xover, bool fade)
{
    using std::ptrdiff_t;
    const std::size_t n = x.size();
    std::vector<double> hp = x; // master.js:148
    const Coeffs c1 = biquad (BqType::hp, xover, kBW4[0]), c2 = biquad (BqType::hp, xover, kBW4[1]);

    // master.js:151 soft start: F samples
    std::size_t F = 0;
    if (fade) {
        const double fd = std::min (static_cast<double> (n), jsRound (kSR * std::max (0.0005, 1.5 / xover)));
        if (fd > 0) F = static_cast<std::size_t> (fd); // NaN or <= 0: the loops do not run
    }
    const double Fd = static_cast<double> (F);
    for (std::size_t i = 0; i < F; i++) hp[i] *= 0.5 - 0.5 * jsm::cos ((kPi * static_cast<double> (i)) / Fd); // master.js:152

    // master.js:153 order: forward c1, forward c2, reverse c1, reverse c2
    bqFwd2 (c1, c2, hp.data(), n);
    bqRev2 (c1, c2, hp.data(), n);

    // master.js:154-160 Hilbert, direct convolution, no allocation inside the loop
    const std::vector<double>& hv = hilbert (xover);
    const double* h = hv.data();
    const ptrdiff_t H = static_cast<ptrdiff_t> (hv.size()), K = 2 * H - 1, N = static_cast<ptrdiff_t> (n);
    const double* p = hp.data();
    std::vector<double> S (n);
    ptrdiff_t i = 0;
    for (; i < N && i < K; i++) { // the head: the edge loop below
        double acc = 0;
        ptrdiff_t k = 1;
        for (ptrdiff_t j = 0; j < H; j++, k += 2) {
            const ptrdiff_t a = i - k, b = i + k;
            acc += h[j] * ((a >= 0 ? p[a] : 0) - (b < N ? p[b] : 0));
        }
        S[static_cast<std::size_t> (i)] = amount * acc;
    }
    // the middle (master.js:157 i >= K && i + K < N), four outputs at a time: four independent sums, each adds in j order
    for (; i + 3 + K < N; i += 4) {
        double a0 = 0, a1 = 0, a2 = 0, a3 = 0;
        ptrdiff_t k = 1;
        for (ptrdiff_t j = 0; j < H; j++, k += 2) {
            const double hj = h[j];
            a0 += hj * (p[i - k] - p[i + k]);
            a1 += hj * (p[i + 1 - k] - p[i + 1 + k]);
            a2 += hj * (p[i + 2 - k] - p[i + 2 + k]);
            a3 += hj * (p[i + 3 - k] - p[i + 3 + k]);
        }
        S[static_cast<std::size_t> (i)] = amount * a0;
        S[static_cast<std::size_t> (i + 1)] = amount * a1;
        S[static_cast<std::size_t> (i + 2)] = amount * a2;
        S[static_cast<std::size_t> (i + 3)] = amount * a3;
    }
    for (; i < N; i++) {
        double acc = 0;
        if (i >= K && i + K < N) { // master.js:157
            ptrdiff_t k = 1;
            for (ptrdiff_t j = 0; j < H; j++, k += 2) acc += h[j] * (p[i - k] - p[i + k]);
        } else { // master.js:158
            ptrdiff_t k = 1;
            for (ptrdiff_t j = 0; j < H; j++, k += 2) {
                const ptrdiff_t a = i - k, b = i + k;
                acc += h[j] * ((a >= 0 ? p[a] : 0) - (b < N ? p[b] : 0));
            }
        }
        S[static_cast<std::size_t> (i)] = amount * acc; // master.js:159
    }
    for (std::size_t i = 0; i < F; i++) S[i] *= 0.5 - 0.5 * jsm::cos ((kPi * static_cast<double> (i)) / Fd); // master.js:161
    return S;
}

// master.js:339
void fadeEnd (std::vector<double>& x, std::size_t n)
{
    const double fl = std::min (jsRound (0.005 * kSR), std::floor (static_cast<double> (n) * 0.1));
    for (std::size_t i = 0; static_cast<double> (i) < fl; i++)
        x[n - 1 - i] *= 0.5 - 0.5 * jsm::cos ((kPi * static_cast<double> (i)) / fl);
}

} // namespace bd::master
