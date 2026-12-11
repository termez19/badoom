// Filters of the dirt (literal port of ref/js/dirt.js): biquad runs with the +1e-30 denormal guard, the zero-phase
// 120 Hz low band, the 47-tap half-band 2x up/down. Double math throughout, as in the JS (Float64Array).
// Not for the audio thread: lowBand/up2/down2 allocate.
#pragma once

#include <cstddef>
#include <vector>

#include "core/dsp/biquad.h"

namespace bd::dirt {

inline constexpr double kSR = kEngineSr;                     // dirt.js:23
using jsm::kPi;                                              // Math.PI
using jsm::kTwoPi;                                           // dirt.js:23 TWO_PI
inline constexpr double kSqrt1_2 = 0.7071067811865476;       // Math.SQRT1_2
inline constexpr double kLowHz = 120.0;                      // dirt.js:122 LOW_HZ

// dirt.js:95-111 biquad(type, f, fs, q, gainDb). The RBJ formulas are the same as kick.js, so the coefficients come
// from bd::dsp::biquad (q = 0 -> sqrt(1/2); the shelf ignores q and uses S = 1, dirt.js:105).
using Coeffs = dsp::BiquadCoeffs;

// Named ...G (guarded) so ADL does not mix it up with bd::dsp::bqRun (no +1e-30 there).
// dirt.js:112-116. Direct form II transposed from zero state, in place, with the +1e-30 guard on z1.
inline void bqRunG(const Coeffs& c, double* x, std::size_t n) noexcept {
    double z1 = 0, z2 = 0;
    const double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (std::size_t i = 0; i < n; ++i) {
        const double v = x[i], y = b0 * v + z1;
        z1 = b1 * v - a1 * y + z2 + 1e-30;
        z2 = b2 * v - a2 * y;
        x[i] = y;
    }
}

// dirt.js:117-121. The same, from the last sample to the first.
inline void bqRunRevG(const Coeffs& c, double* x, std::size_t n) noexcept {
    double z1 = 0, z2 = 0;
    const double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
    for (std::size_t k = n; k-- > 0;) {
        const double v = x[k], y = b0 * v + z1;
        z1 = b1 * v - a1 * y + z2 + 1e-30;
        z2 = b2 * v - a2 * y;
        x[k] = y;
    }
}

// dirt.js:122-125. Zero-phase low band (< 120 Hz): 'lp' 120 Hz Q 1/sqrt2 forwards, then backwards. New buffer.
std::vector<double> lowBand(const double* x, std::size_t n);

// dirt.js:127-136. Half-band FIR: HB_N 47 taps, HB_M 23 (centre), HB_K 12 non-zero odd taps each side.
inline constexpr int kHbM = 23;
inline constexpr int kHbK = 12;
struct HalfBand {
    double c[kHbK];  // normalized odd taps
    double mid;      // centre tap 0.5 / s
};
const HalfBand& halfBand();  // built once (thread-safe static init)

// dirt.js:137-149. 2x up, output (2n) delayed by 23 samples at the high rate.
std::vector<double> up2(const double* x, std::size_t n);
// dirt.js:150-160. 2x down to n samples, delayed by 23 samples at the high rate.
std::vector<double> down2(const double* y, std::size_t L, std::size_t n);

}  // namespace bd::dirt
