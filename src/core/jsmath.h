#pragma once

// JS number semantics for the literal port of the reference code (ref/js/).
// Transcendentals go through bd::jsm so there is one switch point if a different libm is ever needed.

#include <cmath>
#include <cstdint>

namespace bd
{

// The engine sample rate kick.js:16 / master.js:20 / dirt.js:23.
inline constexpr double kEngineSr = 48000.0;

// Math.round: floor(x + 0.5) without the x + 0.5 rounding error; -0 stays -0 for x in [-0.5, -0].
inline double jsRound (double x) noexcept
{
    if (! std::isfinite (x))
        return x;

    double r = std::floor (x);
    if (x - r >= 0.5)
        r += 1.0;
    if (r == 0.0 && std::signbit (x))
        return -0.0;
    return r;
}

// Math.imul: 32-bit wrapping multiply, signed result.
inline int32_t imul (uint32_t a, uint32_t b) noexcept
{
    return static_cast<int32_t> (a * b);
}

// x >>> 0 for integer-valued x: wraps modulo 2^32.
inline uint32_t u32 (double x) noexcept
{
    if (! std::isfinite (x))
        return 0;

    const double t = std::trunc (x);
    const double m = std::fmod (t, 4294967296.0);
    return static_cast<uint32_t> (m < 0.0 ? m + 4294967296.0 : m);
}

namespace jsm
{
    // Math.PI and kick.js:17 TWO_PI. Kept in jsm (not in bd): the tests that "use namespace bd" have their own kPi.
    inline constexpr double kPi = 3.141592653589793;
    inline constexpr double kTwoPi = kPi * 2;

    inline double sin (double x) noexcept   { return std::sin (x); }
    inline double cos (double x) noexcept   { return std::cos (x); }
    inline double tan (double x) noexcept   { return std::tan (x); }
    inline double exp (double x) noexcept   { return std::exp (x); }
    inline double log (double x) noexcept   { return std::log (x); }
    inline double log2 (double x) noexcept  { return std::log2 (x); }
    inline double log10 (double x) noexcept { return std::log10 (x); }
    inline double pow (double x, double y) noexcept { return std::pow (x, y); }
    inline double tanh (double x) noexcept  { return std::tanh (x); }
    inline double sqrt (double x) noexcept  { return std::sqrt (x); }
} // namespace jsm

} // namespace bd
