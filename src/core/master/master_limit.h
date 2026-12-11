// LIMIT stage of the master (true peak, stereo-linked, sub-aware): literal port of ref/js/master.js (:233-251 subEnvelope,
// :259-336 required / gainCurve / limitRun / truePeak). Double math, same loop order as the JS. Header only, inline.
// Worker / offline only: the functions allocate (once per call, never per sample). No fast-math: a division by m = 0 follows
// IEEE double exactly like JS. Kernels TPK / TPKE come from master_dsp.h (tpk(p), tpkE(p), p = 1..7).
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/jsmath.h"
#include "core/master/master_dsp.h"

namespace bd::master
{

inline constexpr double kLimitCatchMs = 10.0; // master.js:31 CATCH_MS (limit passes after the first)

namespace limit_detail
{
// Math.max for two doubles: NaN wins
inline double jsMax (double a, double b) noexcept
{
    if (a != a || b != b)
        return std::nan ("");
    return a > b ? a : b;
}
// Math.min for two doubles: NaN wins
inline double jsMin (double a, double b) noexcept
{
    if (a != a || b != b)
        return std::nan ("");
    return a < b ? a : b;
}
} // namespace limit_detail

// master.js:239-251 max |s| over [i - back, i + ahead], monotone queue
inline std::vector<double> slidingMax (const std::vector<double>& s, std::ptrdiff_t back, std::ptrdiff_t ahead)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (s.size());
    std::vector<double> out (s.size());
    std::vector<std::int32_t> q (s.size());
    std::ptrdiff_t h = 0, t = 0, r = 0;
    for (std::ptrdiff_t i = 0; i < n; ++i) {
        const std::ptrdiff_t e = (n - 1 < i + ahead) ? n - 1 : i + ahead; // master.js:242
        while (r <= e) {
            const double v = std::abs (s[static_cast<std::size_t> (r)]);
            while (t > h && std::abs (s[static_cast<std::size_t> (q[static_cast<std::size_t> (t - 1)])]) <= v)
                --t;
            q[static_cast<std::size_t> (t++)] = static_cast<std::int32_t> (r);
            ++r;
        }
        while (q[static_cast<std::size_t> (h)] < i - back)
            ++h;
        out[static_cast<std::size_t> (i)] = std::abs (s[static_cast<std::size_t> (q[static_cast<std::size_t> (h)])]);
    }
    return out;
}

// master.js:233-238 slow envelope of |sub|, never below |sub|: sliding max +-20 ms, then +-10 ms box average
inline std::vector<double> subEnvelope (const std::vector<double>& s)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (s.size());
    const std::ptrdiff_t W = static_cast<std::ptrdiff_t> (jsRound (0.02 * kSR)); // master.js:234
    const std::ptrdiff_t B = static_cast<std::ptrdiff_t> (jsRound (0.01 * kSR));
    const std::vector<double> mx = slidingMax (s, W, W);
    std::vector<double> env (s.size());
    double acc = 0;
    std::vector<double> pre (s.size() + 1, 0.0);
    for (std::ptrdiff_t i = 0; i < n; ++i) { // master.js:235
        acc += mx[static_cast<std::size_t> (i)];
        pre[static_cast<std::size_t> (i + 1)] = acc;
    }
    for (std::ptrdiff_t i = 0; i < n; ++i) { // master.js:236
        const std::ptrdiff_t a = (0 > i - B) ? 0 : i - B;
        const std::ptrdiff_t b = (n < i + B + 1) ? n : i + B + 1;
        env[static_cast<std::size_t> (i)] = limit_detail::jsMax (
            (pre[static_cast<std::size_t> (b)] - pre[static_cast<std::size_t> (a)]) / static_cast<double> (b - a),
            std::abs (s[static_cast<std::size_t> (i)]));
    }
    return env;
}

// master.js:263-268 value at i + p/8 with the 32-tap kernel h, outside the buffer = 0
inline double interp (const double* x, std::ptrdiff_t n, std::ptrdiff_t i, const double* h)
{
    double acc = 0;
    if (i >= 15 && i + 16 < n) {
        for (int k = 0; k < 32; ++k)
            acc += h[k] * x[i - 15 + k];
    } else {
        for (int k = 0; k < 32; ++k) {
            const std::ptrdiff_t j = i - 15 + k;
            if (j >= 0 && j < n)
                acc += h[k] * x[j];
        }
    }
    return acc;
}

// master.js:259 the same with the 64-tap edge kernel
inline double interpE (const double* x, std::ptrdiff_t n, std::ptrdiff_t i, const double* h)
{
    double acc = 0;
    for (int k = 0; k < 64; ++k) {
        const std::ptrdiff_t j = i - 31 + k;
        if (j >= 0 && j < n)
            acc += h[k] * x[j];
    }
    return acc;
}

// interp for NK kernels at once: the same sums as NK calls of interp (each acc adds h[k] * x[j] in k order from 0, the
// outside-the-buffer taps are skipped), but the NK independent chains overlap and x is read once.
template <int NK>
inline void interpMulti (const double* x, std::ptrdiff_t n, std::ptrdiff_t i, const std::array<const double*, 7>& K, double* out)
{
    double acc[NK];
    for (int q = 0; q < NK; ++q)
        acc[q] = 0;
    if (i >= 15 && i + 16 < n) {
        const double* xp = x + (i - 15);
        for (int k = 0; k < 32; ++k) {
            const double xv = xp[k];
            for (int q = 0; q < NK; ++q)
                acc[q] += K[static_cast<std::size_t> (q)][k] * xv;
        }
    } else {
        for (int k = 0; k < 32; ++k) {
            const std::ptrdiff_t j = i - 15 + k;
            if (j >= 0 && j < n) {
                const double xv = x[j];
                for (int q = 0; q < NK; ++q)
                    acc[q] += K[static_cast<std::size_t> (q)][k] * xv;
            }
        }
    }
    for (int q = 0; q < NK; ++q)
        out[q] = acc[q];
}

// master.js:269 main gain g so that |g m + s| <= c (0 when the sub alone is at the ceiling); m = 0 divides like IEEE double
inline double needG (double m, double s, double c)
{
    const double v = m + s;
    const double g = v > c ? (c - s) / m : v < -c ? (-c - s) / m : 1.0;
    return g > 0 ? g : 0.0; // NaN -> 0 as in JS
}

// master.js:270-296 required main gain per sample (<= 1), at samples and between them (local extrema of main + sub).
// chs: 1 or 2 channels of n samples, sub: nullptr = none. fine: all 7 phases from 0.9 c (check passes); else phases 2/8,
// 4/8, 6/8 from 0.5 c. Returns false when nothing needs limiting (JS: null), req is then not meaningful.
inline bool required (const std::vector<double*>& chs, std::size_t nn, const double* sub, double c, std::size_t fromU,
                      std::size_t toU, bool fine, std::vector<double>& req)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (nn);
    const std::ptrdiff_t from = static_cast<std::ptrdiff_t> (fromU), to = static_cast<std::ptrdiff_t> (toU);
    req.assign (nn, 1.0);
    bool any = false;
    const double lo = (fine ? 0.9 : 0.5) * c; // master.js:272
    std::array<const double*, 7> K {};         // master.js:270 TPK3 = TPK[1], TPK[3], TPK[5]
    std::size_t nK = 0;
    if (fine) {
        for (int p = 1; p <= 7; ++p)
            K[nK++] = tpk (p).data();
    } else {
        K[nK++] = tpk (2).data();
        K[nK++] = tpk (4).data();
        K[nK++] = tpk (6).data();
    }
    std::array<const double*, 7> KE {};
    for (int p = 1; p <= 7; ++p)
        KE[static_cast<std::size_t> (p - 1)] = tpkE (p).data();

    for (double* const m : chs) {
        for (std::ptrdiff_t i = 0; i < n; ++i) { // master.js:274
            const double s = sub ? sub[i] : 0.0;
            const double g = needG (m[i], s, c);
            if (g < req[static_cast<std::size_t> (i)]) {
                req[static_cast<std::size_t> (i)] = g;
                any = true;
            }
        }
        // master.js:277 y(i): main + sub, silence outside
        auto y = [&] (std::ptrdiff_t i) { return (i >= 0 && i < n) ? m[i] + (sub ? sub[i] : 0.0) : 0.0; };
        const std::ptrdiff_t iEnd = (n + 31 < to + 31) ? n + 31 : to + 31;
        for (std::ptrdiff_t i = (-32 > from - 32 ? -32 : from - 32); i < iEnd; ++i) { // master.js:278
            if (i >= 32 && i < n - 33) {
                const double s0 = sub ? sub[i] : 0.0, s1 = sub ? sub[i + 1] : 0.0;
                const double y0 = m[i] + s0, y1 = m[i + 1] + s1;
                if ((y0 < 0 ? -y0 : y0) < lo && (y1 < 0 ? -y1 : y1) < lo)
                    continue;
                const double d0 = y0 - y (i - 1), d1 = y1 - y0, d2 = y (i + 2) - y1;
                if (d0 * d1 > 0 && d1 * d2 > 0)
                    continue; // no extremum near (i, i+1)
            }
            const std::ptrdiff_t a = i < 0 ? 0 : i >= n ? n - 1 : i;         // master.js:285
            const std::ptrdiff_t b = i + 1 < 0 ? 0 : i + 1 >= n ? n - 1 : i + 1;
            if (i < 32 || i > n - 33) { // master.js:286 the edges: all 7 phases, long kernel
                for (std::size_t pi = 0; pi < 7; ++pi) {
                    const double* h = KE[pi];
                    const double mp = interpE (m, n, i, h), sp = sub ? interpE (sub, n, i, h) : 0.0;
                    const double g = needG (mp, sp, c);
                    if (g < 1) {
                        any = true;
                        if (g < req[static_cast<std::size_t> (a)])
                            req[static_cast<std::size_t> (a)] = g;
                        if (g < req[static_cast<std::size_t> (b)])
                            req[static_cast<std::size_t> (b)] = g;
                    }
                }
                continue;
            }
            double mpv[7], spv[7];
            if (nK == 7) {
                interpMulti<7> (m, n, i, K, mpv);
                if (sub)
                    interpMulti<7> (sub, n, i, K, spv);
            } else {
                interpMulti<3> (m, n, i, K, mpv);
                if (sub)
                    interpMulti<3> (sub, n, i, K, spv);
            }
            for (std::size_t ki = 0; ki < nK; ++ki) { // master.js:290
                const double mp = mpv[ki], sp = sub ? spv[ki] : 0.0;
                const double g = needG (mp, sp, c);
                if (g < 1) {
                    any = true;
                    if (g < req[static_cast<std::size_t> (a)])
                        req[static_cast<std::size_t> (a)] = g;
                    if (g < req[static_cast<std::size_t> (b)])
                        req[static_cast<std::size_t> (b)] = g;
                }
            }
        }
    }
    return any;
}

// master.js:297-310 look-ahead (1.5 ms = 72 samples) minimum, release, box average L + 1 (gain <= required by construction)
inline std::vector<double> gainCurve (const std::vector<double>& req, double relMs)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (req.size());
    const std::ptrdiff_t L = static_cast<std::ptrdiff_t> (jsRound (0.0015 * kSR)); // master.js:298
    const double rel = 1 - jsm::exp (-1 / ((relMs / 1000) * kSR));
    std::vector<double> m (req.size());
    std::vector<std::int32_t> q (req.size());
    std::ptrdiff_t h = 0, t = 0, r = 0;
    // master.js:300 min over [i, i + L], master.js:305 release and master.js:307 box average L + 1 in one pass. The minimum
    // comes from a deque filled from the left: a min is exact, so it is the value of the JS deque from the right (req holds
    // no NaN and no -0), and its compares overlap the release chain. The box reads the finished gains m[i - L - 1].
    double g = 1;
    std::vector<double> out (req.size());
    double acc = 0;
    for (std::ptrdiff_t i = 0; i < n; ++i) {
        const std::ptrdiff_t e = (n - 1 < i + L) ? n - 1 : i + L;
        while (r <= e) {
            const double v = req[static_cast<std::size_t> (r)];
            while (t > h && req[static_cast<std::size_t> (q[static_cast<std::size_t> (t - 1)])] >= v)
                --t;
            q[static_cast<std::size_t> (t++)] = static_cast<std::int32_t> (r);
            ++r;
        }
        while (q[static_cast<std::size_t> (h)] < i)
            ++h;
        const double a = g + (1 - g) * rel;
        const double mi = req[static_cast<std::size_t> (q[static_cast<std::size_t> (h)])];
        g = limit_detail::jsMin (mi, a);
        m[static_cast<std::size_t> (i)] = g;
        acc += g;
        if (i > L)
            acc -= m[static_cast<std::size_t> (i - L - 1)];
        const std::ptrdiff_t cnt = (i + 1 < L + 1) ? i + 1 : L + 1;
        out[static_cast<std::size_t> (i)] = acc / static_cast<double> (cnt);
    }
    return out;
}

// master.js:311-321 limit the main channels in place so main x g + sub stays under c (true peak); returns the lowest gain
// used. chs: 1 or 2 channels of n samples, sub: nullptr = none.
inline double limitRun (std::vector<double*>& chs, std::size_t n, const double* sub, double c, double relMs, std::size_t from,
                        std::size_t to)
{
    double gMin = 1;
    std::vector<double> req;
    for (int pass = 0; pass < 4; ++pass) { // master.js:313
        if (! required (chs, n, sub, c * (1 - 3e-4 * pass), from, to, pass > 0, req))
            break;
        const std::vector<double> g = gainCurve (req, pass ? (relMs < kLimitCatchMs ? relMs : kLimitCatchMs) : relMs);
        for (std::size_t i = 0; i < g.size(); ++i)
            if (g[i] < gMin)
                gMin = g[i];
        for (double* const m : chs)
            for (std::size_t i = 0; i < n; ++i)
                m[i] *= g[i];
    }
    return gMin;
}

// master.js:322-336 true peak (linear) of a buffer: samples plus 8x interpolation at local extrema. add (same length) is added.
inline double truePeak (const std::vector<double>& x, const std::vector<double>* add = nullptr)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (x.size());
    const double* xp = x.data();
    const double* ap = add ? add->data() : nullptr;
    double pk = 0;
    std::array<const double*, 7> KI {};
    for (int p = 1; p <= 7; ++p)
        KI[static_cast<std::size_t> (p - 1)] = tpk (p).data();
    auto at = [&] (std::ptrdiff_t i) { return (i >= 0 && i < n) ? xp[i] + (ap ? ap[i] : 0.0) : 0.0; };
    for (std::ptrdiff_t i = 0; i < n; ++i) { // master.js:325
        const double v = std::abs (at (i));
        if (v > pk)
            pk = v;
    }
    for (std::ptrdiff_t i = -32; i < n + 31; ++i) { // master.js:326 silence before and after: the edges are always measured
        if (i >= 32 && i < n - 33) {
            const double d0 = at (i) - at (i - 1), d1 = at (i + 1) - at (i), d2 = at (i + 2) - at (i + 1);
            if (d0 * d1 > 0 && d1 * d2 > 0)
                continue;
            if (std::abs (at (i)) < 0.9 * pk && std::abs (at (i + 1)) < 0.9 * pk)
                continue; // master.js:330
        }
        const bool edge = i < 32 || i > n - 33; // master.js:332
        if (! edge) { // the 7 phases at once (same sums, same order of the max)
            double av[7], bv[7];
            interpMulti<7> (xp, n, i, KI, av);
            if (ap)
                interpMulti<7> (ap, n, i, KI, bv);
            for (int q = 0; q < 7; ++q) {
                const double v = std::abs (av[q] + (ap ? bv[q] : 0.0));
                if (v > pk)
                    pk = v;
            }
            continue;
        }
        for (int p = 1; p <= 7; ++p) {
            const double* h = edge ? tpkE (p).data() : tpk (p).data();
            const double a = edge ? interpE (xp, n, i, h) : interp (xp, n, i, h);
            const double b = ap ? (edge ? interpE (ap, n, i, h) : interp (ap, n, i, h)) : 0.0;
            const double v = std::abs (a + b);
            if (v > pk)
                pk = v;
        }
    }
    return pk;
}

} // namespace bd::master
