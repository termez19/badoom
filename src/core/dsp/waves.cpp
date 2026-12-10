#include "core/dsp/waves.h"

#include "core/jsmath.h"

#include <cmath>

namespace bd::dsp
{

namespace
{
    constexpr double kPi = 3.141592653589793; // Math.PI
    constexpr double kSqrt1_2 = 0.7071067811865476; // Math.SQRT1_2
    constexpr double kTwoPi = kPi * 2; // kick.js:17
} // namespace

// kick.js:493
const double WAVE_GAIN[4] = { 1, kSqrt1_2 / jsm::sqrt (1.0 / 3), kSqrt1_2 / jsm::sqrt (1.0 / 3), kSqrt1_2 };

// kick.js:494
const double INV_TWO_PI = 1 / kTwoPi;

// kick.js:498-508
double blep (double t, double dt) noexcept
{
    double x;
    if (t < 2 * dt)
        x = t / dt;
    else if (t > 1 - 2 * dt)
        x = (t - 1) / dt;
    else
        return 0;
    if (x < 0)
    {
        if (x < -1)
        {
            const double y = x + 2;
            return (y * y * y * y) / 24;
        }
        return 0.5 + (2.0 / 3) * x - (x * x * x) / 3 - (x * x * x * x) / 8;
    }
    if (x < 1)
        return -0.5 + (2.0 / 3) * x - (x * x * x) / 3 + (x * x * x * x) / 8;
    const double y = 2 - x;
    return -(y * y * y * y) / 24;
}

// kick.js:509-518
double blamp (double t, double dt) noexcept
{
    double x;
    if (t < 2 * dt)
        x = t / dt;
    else if (t > 1 - 2 * dt)
        x = (t - 1) / dt;
    else
        return 0;
    if (x < 0)
    {
        if (x < -1)
        {
            const double y = x + 2;
            return (y * y * y * y * y) / 120;
        }
        return 7.0 / 30 + x / 2 + (x * x) / 3 - (x * x * x * x) / 12 - (x * x * x * x * x) / 40;
    }
    if (x < 1)
        return 7.0 / 30 - x / 2 + (x * x) / 3 - (x * x * x * x) / 12 + (x * x * x * x * x) / 40;
    const double y = 2 - x;
    return (y * y * y * y * y) / 120;
}

// kick.js:519-533
double waveBL (int kind, double u, double du) noexcept
{
    if (u >= 1)
        u -= 1;
    if (kind == 2)
    {
        double t = u - 0.25;
        if (t < 0)
            t += 1;
        return 1 - 2 * t + 2 * blep (t, du);
    }
    if (kind == 3)
    {
        double t = u + 0.5;
        if (t >= 1)
            t -= 1;
        return (u < 0.5 ? 1 : -1) + 2 * (blep (u, du) - blep (t, du));
    }
    double t1 = u - 0.25, t2 = u - 0.75;
    if (t1 < 0)
        t1 += 1;
    if (t2 < 0)
        t2 += 1;
    const double v = u < 0.25 ? 4 * u : u < 0.75 ? 2 - 4 * u : 4 * u - 4;
    return v - 8 * du * blamp (t1, du) + 8 * du * blamp (t2, du);
}

// part2.html:161-172 (bendR, waveAt) with PolyBLAMP on the two kinks of the triangle part
double waveBend (int kind, double bend, double u, double du) noexcept
{
    constexpr double kMaxBend = 0.99;
    const double b = bend > kMaxBend ? kMaxBend : bend < -kMaxBend ? -kMaxBend : bend;
    const double R = 0.5 + 0.5 * b; // crest at R / 2 of the period (the mockup 1e-6 guard is not needed at |b| <= 0.99)
    const double q = u - std::floor (u); // 0..1
    const double x = q - std::floor (q + R / 2); // -R/2 .. 1-R/2
    const double w = x < R / 2 ? x / (2 * R) : 0.5 + (x - 0.5) / (2 * (1 - R)); // warped phase -0.25 .. 0.75
    const double m = kind == 0 ? std::fabs (b) * std::fabs (b) * std::fabs (b) : 1.0;
    const double tri = w < 0.25 ? 4 * w : w < 0.75 ? 2 - 4 * w : 4 * w - 4;
    double v = m * tri;
    if (kind == 0)
        v += (1 - m) * jsm::sin (kTwoPi * w);
    // the slope change of the triangle part at the crest (q = R/2) and at the trough (q = 1 - R/2), per unit phase
    const double d = m * 2 / (R * (1 - R));
    double t1 = q - R / 2, t2 = q - (1 - R / 2);
    if (t1 < 0)
        t1 += 1;
    if (t2 < 0)
        t2 += 1;
    return v - d * du * blamp (t1, du) + d * du * blamp (t2, du);
}

// kick.js:570
double waveSample (int waveId, double ph, double f, double fs) noexcept
{
    return waveId == 0 ? jsm::sin (ph) : waveBL (waveId, ph * INV_TWO_PI, f / fs);
}

} // namespace bd::dsp
