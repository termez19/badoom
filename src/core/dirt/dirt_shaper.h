// Shaper of the dirt (literal port of ref/js/dirt.js): the curves, the table with its exact antiderivative, the table
// cache, hash01 and the true-peak guard. Not for the audio thread (tables allocate; the cache is thread_local).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/dirt_params.h"

namespace bd::dirt {

// dirt.js:24 clamp: NaN passes through as in the JS.
inline double clamp(double v, double lo, double hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }
// dirt.js:27
inline double smooth(double x) noexcept {
    x = clamp(x, 0, 1);
    return x * x * (3 - 2 * x);
}
// Math.max / Math.min of two numbers (NaN wins, as in the JS).
inline double jsMax(double a, double b) noexcept { return std::isnan(a) || std::isnan(b) ? NAN : (a > b ? a : b == a && std::signbit(b) ? a : b); }
inline double jsMin(double a, double b) noexcept { return std::isnan(a) || std::isnan(b) ? NAN : (a < b ? a : b == a && std::signbit(a) ? a : b); }

// dirt.js:31 clip with a rounded corner.
double clipK(double u, double k) noexcept;
// dirt.js:33
double softS(double u) noexcept;
// dirt.js:35
double foldS(double u) noexcept;
// dirt.js:47,50,53,56,59,64: the curve of a character; G = drive gain (used by damn only).
double curve(const CharacterDef& ch, double u, double G) noexcept;

// dirt.js:164 TAB_R, TAB_N, TAB_H, TAB_IH
inline constexpr double kTabR = 8;
inline constexpr int kTabN = 8192;
inline constexpr double kTabH = (2 * kTabR) / kTabN;
inline constexpr double kTabIH = 1 / kTabH;

// dirt.js:165-171: S = curve sampled at TAB_N + 2 points over [-8, 8 + h], F = its trapezoid integral, F(0) = 0.
struct ShaperTable {
    std::vector<double> S, F;
};
template <class Fn>
ShaperTable makeTable(Fn fn) {
    ShaperTable t;
    t.S.assign(kTabN + 2, 0.0);
    t.F.assign(kTabN + 2, 0.0);
    for (int i = 0; i <= kTabN + 1; ++i) t.S[i] = fn(-kTabR + i * kTabH);
    for (int i = 1; i <= kTabN + 1; ++i) t.F[i] = t.F[i - 1] + 0.5 * (t.S[i - 1] + t.S[i]) * kTabH;
    const int mid = kTabN >> 1;
    const double f0 = t.F[mid];
    for (int i = 0; i <= kTabN + 1; ++i) t.F[i] -= f0;
    return t;
}

// `p | 0` for 0 <= p < 2^31 (NaN -> 0 as in the JS).
inline int jsIntIndex(double p) noexcept { return std::isnan(p) ? 0 : static_cast<int>(p); }

// dirt.js:172-175
inline double tabS(const ShaperTable& t, double u) noexcept {
    if (u <= -kTabR) return t.S[0];
    if (u >= kTabR) return t.S[kTabN];
    const double p = (u + kTabR) * kTabIH;
    const int i = jsIntIndex(p);
    const double d = p - i;
    return t.S[i] + (t.S[i + 1] - t.S[i]) * d;
}
// dirt.js:176-179
inline double tabF(const ShaperTable& t, double u) noexcept {
    if (u <= -kTabR) return t.F[0] + t.S[0] * (u + kTabR);
    if (u >= kTabR) return t.F[kTabN] + t.S[kTabN] * (u - kTabR);
    const double p = (u + kTabR) * kTabIH;
    const int i = jsIntIndex(p);
    const double d = (p - i) * kTabH, s0 = t.S[i];
    return t.F[i] + d * (s0 + 0.5 * d * (t.S[i + 1] - s0) * kTabIH);
}

// Number.prototype.toFixed(3) for finite 0 <= x < 1e21 (exact decimal value, ties to the larger n).
std::string toFixed3(double x);

// dirt.js:180-187. Key id|rect.toFixed(3)[|G.toFixed(3)]; a key already in the cache returns the table built for the
// first values with that key, as the JS Map does. The JS module-level Map is a thread_local cache here (more than 24
// keys: cleared before the insert).
std::shared_ptr<const ShaperTable> shaperTable(const CharacterDef& ch, double rect, double G);

// dirt.js:363 CEIL_TAB = makeTable(clipK(u, 0.04)), built once.
const ShaperTable& ceilTable();

// dirt.js:190-193. i and seed are JS numbers that ToInt32 turns into 32-bit ints (integers here).
double hash01(int64_t i, int64_t seed) noexcept;

// dirt.js:196-213. True-peak dip in place on o[0, N); true when something was lowered.
bool tpGuard(double* o, std::size_t N, double lim) noexcept;

}  // namespace bd::dirt
