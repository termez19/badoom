#pragma once

// Kaiser-window decimation FIR and decimate(), literal port of kick.js:316-340.

#include <algorithm>
#include <cstddef>
#include <vector>

#include "core/jsmath.h"

namespace bd::dsp
{

// kick.js:316. Zeroth-order modified Bessel function, series to 40 terms.
inline double besselI0 (double x) noexcept
{
    double s = 1, t = 1;
    for (int k = 1; k < 40; ++k)
    {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
        if (t < 1e-12 * s)
            break;
    }
    return s;
}

// kick.js:318-330. Taps for os 2 (95), 4 (191), anything else 255; beta 8.6, fc = 20500 / (48000 os), sum = 1.
inline std::vector<double> decimFirDesign (int os)
{
    constexpr double pi = 3.141592653589793, twoPi = pi * 2.0;
    constexpr double sr = 48000.0;   // kick.js:16
    const int N = os == 2 ? 95 : os == 4 ? 191 : 255;
    const double beta = 8.6, fc = 20500.0 / (sr * os), M = (N - 1) / 2;
    std::vector<double> h (static_cast<std::size_t> (N));
    double sum = 0;
    const double i0b = besselI0 (beta);
    for (int k = 0; k < N; ++k)
    {
        const double m = k - M, sinc = m == 0 ? 2 * fc : jsm::sin (twoPi * fc * m) / (pi * m);
        const double r = m / M, w = besselI0 (beta * jsm::sqrt (std::max (0.0, 1 - r * r))) / i0b;
        h[static_cast<std::size_t> (k)] = sinc * w;
        sum += h[static_cast<std::size_t> (k)];
    }
    for (int k = 0; k < N; ++k)
        h[static_cast<std::size_t> (k)] /= sum;
    return h;
}

// kick.js:319 firCache, one table per os value (built once, thread-safe static init).
inline const std::vector<double>& decimFir (int os)
{
    static const std::vector<double> h2 = decimFirDesign (2);
    static const std::vector<double> h4 = decimFirDesign (4);
    static const std::vector<double> h255 = decimFirDesign (3);
    return os == 2 ? h2 : os == 4 ? h4 : h255;
}

// kick.js:331-340. x has L samples; returns outLen samples (os 1 returns the input, cut to outLen).
inline std::vector<double> decimate (const double* x, std::size_t L, int os, std::size_t outLen)
{
    if (os == 1)
        return std::vector<double> (x, x + std::min (L, outLen));

    const std::vector<double>& h = decimFir (os);
    const long long N = static_cast<long long> (h.size()), D = (N - 1) / 2, Li = static_cast<long long> (L);
    std::vector<double> y (outLen);
    for (std::size_t m = 0; m < outLen; ++m)
    {
        const long long c = static_cast<long long> (m) * os + D;
        double acc = 0;
        const long long k0 = std::max<long long> (0, c - (Li - 1)), k1 = std::min<long long> (N - 1, c);
        for (long long k = k0; k <= k1; ++k)
            acc += h[static_cast<std::size_t> (k)] * x[c - k];
        y[m] = acc;
    }
    return y;
}

} // namespace bd::dsp
