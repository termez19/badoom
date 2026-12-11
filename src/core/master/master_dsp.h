// Shared kernels and the first two stages (FILTER, WIDE) of the master: literal port of ref/js/master.js (:20-180, :252-258,
// :339). Double math, same loop order as the JS. Not for the audio thread (the stage functions allocate); the kernel
// tables are immutable function-local statics (C++ magic statics, thread-safe init, read-only afterwards).
// Owned by one package: W2-A (clip) and W2-D (limit) include this header from their own headers.
#pragma once

#include <cstddef>
#include <vector>

#include "core/dsp/biquad.h"
#include "core/jsmath.h"
#include "core/master/master_settings.h"

namespace bd::master {

inline constexpr double kSR = kEngineSr;                     // master.js:20
using jsm::kPi;                                              // Math.PI
using jsm::kTwoPi;                                           // master.js:20 TWO_PI
inline constexpr double kSqrt1_2 = 0.7071067811865476;       // Math.SQRT1_2
inline constexpr double kSubSplit = 90.0;                    // master.js:31 SUB_SPLIT
inline constexpr double kTravel = 0.05;                      // master.js:31 TRAVEL
inline constexpr double kBW4[2] = { 0.5411961001461969, 1.3065629648763766 }; // master.js:88

// master.js:24 smooth
double smooth (double x);
// master.js:27 i0 (50 terms, stop at 1e-14), master.js:28 kaiser. NOT core/dsp/kaiser.h.
double i0 (double x);
double kaiser (double r, double beta);

// master.js:67-72 RBJ biquad (low-pass or high-pass), freq clamped to [1, 0.49 SR]
enum class BqType { lp, hp };
using Coeffs = dsp::BiquadCoeffs;   // the same RBJ coefficients as kick.js:274 (b0 b1 b2 a1 a2)
Coeffs biquad (BqType type, double f, double q);
// master.js:73-82 transposed direct form II from zero state, in place
void bqFwd (const Coeffs& c, double* x, std::size_t n);
void bqRev (const Coeffs& c, double* x, std::size_t n);
inline void bqFwd (const Coeffs& c, std::vector<double>& x) { bqFwd (c, x.data(), x.size()); }
inline void bqRev (const Coeffs& c, std::vector<double>& x) { bqRev (c, x.data(), x.size()); }

// master.js:174-179 halfband(N, beta): the odd taps of one side (centre tap 0.5 implicit)
std::vector<double> halfband (int N, double beta);
// master.js:180 HB1 (71 taps, 48 -> 96 kHz), HB2 (23 taps, 96 -> 192 kHz)
const std::vector<double>& hb1();
const std::vector<double>& hb2();

// master.js:252-254 TPK: 32-tap interpolation kernel for the phase p/8, p = 1..7 (TPK[p - 1])
const std::vector<double>& tpk (int p);
// master.js:256-258 TPKE: 64-tap kernel for the edges, p = 1..7
const std::vector<double>& tpkE (int p);

// master.js:139-145 Hilbert half taps h[i] for the offset 2i+1, K = min(255, max(15, round(3 SR / xover) | 1)).
// Table for every odd K 15..255 built once; thread safe; the reference stays valid for the whole run.
int hilbertK (double xover);
const std::vector<double>& hilbert (double xover);

// master.js:92-97: type 0 = off, 1 = lp, 2 = hp
inline constexpr int kCutOff = 0;
inline constexpr int kCutLp = 1;
inline constexpr int kCutHp = 2;
struct Cut { int type; double hz; };
Cut cutoff (double amount);

// master.js:107-119 (M._filter). Called for amount != 0 only; for 0 it returns a copy.
std::vector<double> filterRun (const std::vector<double>& x, const MasterSettings::Filter& f);

// master.js:147-163 (M._side): the side signal S for a mid signal, L = M + S, R = M - S. Called for amount != 0 only.
std::vector<double> wideSide (const std::vector<double>& x, double amount, double xover, bool fade);

// master.js:339: the last min(round(0.005 SR), floor(n 0.1)) samples of x[0..n) fade to zero
void fadeEnd (std::vector<double>& x, std::size_t n);

} // namespace bd::master
