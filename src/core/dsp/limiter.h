#pragma once

// Offline look-ahead peak limiter, literal port of kick.js:669-684.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "core/jsmath.h"

namespace bd::dsp
{

// kick.js:669-684. In place on y[0, n); ceil is a linear amplitude. 1.5 ms look-ahead (72 samples at 48 kHz),
// 60 ms release, box average of the look-ahead minimum. Returns without change if no sample exceeds ceil.
inline void limit (double* y, std::size_t n, double ceil)
{
    constexpr double sr = 48000.0;   // kick.js:16
    const long long L = static_cast<long long> (jsRound (0.0015 * sr));
    const double rel = 1 - jsm::exp (-1 / (0.06 * sr));
    bool over = false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::fabs (y[i]) > ceil) { over = true; break; }
    if (! over)
        return;

    std::vector<double> req (n);
    for (std::size_t i = 0; i < n; ++i) { const double a = std::fabs (y[i]); req[i] = a > ceil ? ceil / a : 1; }

    std::vector<double> m (n);
    const long long ni = static_cast<long long> (n);
    for (long long i = 0; i < ni; ++i)
    {
        double v = 1;
        const long long e = std::min (ni - 1, i + L);
        for (long long k = i; k <= e; ++k)
            if (req[static_cast<std::size_t> (k)] < v)
                v = req[static_cast<std::size_t> (k)];
        m[static_cast<std::size_t> (i)] = v;
    }

    double r = 1;
    for (std::size_t i = 0; i < n; ++i) { r = std::min (m[i], r + (1 - r) * rel); m[i] = r; }

    double acc = 0;
    std::vector<double> g (n);
    for (long long i = 0; i < ni; ++i)
    {
        acc += m[static_cast<std::size_t> (i)];
        if (i > L)
            acc -= m[static_cast<std::size_t> (i - L - 1)];
        g[static_cast<std::size_t> (i)] = acc / static_cast<double> (std::min (i + 1, L + 1));
    }
    for (std::size_t i = 0; i < n; ++i)
        y[i] *= g[i];
}

} // namespace bd::dsp
