#pragma once

// RBJ biquads, literal port of ref/js/kick.js (biquad, bqRun).

#include <cstddef>

#include "core/jsmath.h"

namespace bd::dsp
{

enum class BiquadType { lp, hp, bp, peak, lowshelf, highshelf };

struct BiquadCoeffs
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

// kick.js:274-298. Frequency is clamped to [1, 0.49 fs]; q == 0 gives sqrt(1/2); shelves use S = 1 (q ignored).
inline BiquadCoeffs biquad (BiquadType type, double f, double fs, double q = 0.0, double gainDb = 0.0)
{
    constexpr double twoPi = 3.141592653589793 * 2.0;      // kick.js:17
    constexpr double sqrt1_2 = 0.7071067811865476;          // Math.SQRT1_2
    constexpr double sqrt2 = 1.4142135623730951;            // Math.SQRT2

    const double fc = f < 1.0 ? 1.0 : (f > fs * 0.49 ? fs * 0.49 : f);   // clamp, kick.js:20
    const double w0 = (twoPi * fc) / fs, cw = jsm::cos (w0), sw = jsm::sin (w0);
    if (! (q != 0.0))                                       // q = q || Math.SQRT1_2 (NaN counts as falsy)
        q = sqrt1_2;
    const double A = jsm::pow (10.0, (gainDb != 0.0 ? gainDb : 0.0) / 40.0);
    double b0 = 0, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0, alpha = sw / (2 * q);

    switch (type)
    {
        case BiquadType::lp:
            b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case BiquadType::hp:
            b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case BiquadType::bp:
            b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case BiquadType::peak:
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
            break;
        case BiquadType::lowshelf:
        case BiquadType::highshelf:
        {
            alpha = (sw / 2) * sqrt2;
            const double sA = 2 * jsm::sqrt (A) * alpha;
            if (type == BiquadType::lowshelf)
            {
                b0 = A * ((A + 1) - (A - 1) * cw + sA); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sA);
                a0 = (A + 1) + (A - 1) * cw + sA; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sA;
            }
            else
            {
                b0 = A * ((A + 1) + (A - 1) * cw + sA); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sA);
                a0 = (A + 1) - (A - 1) * cw + sA; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sA;
            }
            break;
        }
    }
    return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
}

// kick.js:299-303. Direct Form II transposed, state from zero, in place on x[from, to).
inline void bqRun (const BiquadCoeffs& c, double* x, std::size_t from, std::size_t to)
{
    double z1 = 0, z2 = 0;
    const double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (std::size_t i = from; i < to; ++i)
    {
        const double v = x[i], y = b0 * v + z1;
        z1 = b1 * v - a1 * y + z2;
        z2 = b2 * v - a2 * y;
        x[i] = y;
    }
}

// Whole buffer, as bqRun(c, x) with from = 0, to = x.length.
inline void bqRun (const BiquadCoeffs& c, double* x, std::size_t n)
{
    bqRun (c, x, 0, n);
}

} // namespace bd::dsp
