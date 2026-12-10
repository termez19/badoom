// The whole master as one call: literal port of ref/js/master.js processEx / processLoop (:338-430). Pure C++20, no JUCE.
// Worker / offline only (allocates). Output stays double: callers round to float once. Stages come from master_dsp.h
// (filter, wide, fade), master_clip.h (clip) and master_limit.h (limiter, true peak).
#pragma once

#include <cstddef>
#include <vector>

#include "core/master/master_settings.h"

namespace bd::master {

// master.js:31 PUSH_DB, BOTH_DB, CATCH_MS (the limiter's own CATCH_MS for later passes is kLimitCatchMs in master_limit.h)
inline constexpr double kPushDb = 18.0;
inline constexpr double kBothDb = 3.0;
inline constexpr double kCatchMs = 10.0;

struct Ctx {
    // The clean sub: exactly n samples (the same count as mono; contract, the caller passes n samples, the length is not
    // checked here, JS throws on a mismatch). Added after everything, never processed. nullptr = no sub.
    const double* sub = nullptr;
    // true = the buffers repeat end to start (a seamless held loop: every turn is the same).
    bool loop = false;
    // true = also return mainL / mainR (the main channels before the sub is added).
    bool parts = false;
};

struct Result {
    // n samples each. right is EMPTY when JS R is null (wide.amount == 0) or when the mono check applies (then the caller uses
    // left for both channels).
    std::vector<double> left, right;
    // Only with ctx.parts: the main channels before the sub. mainR is EMPTY when R is null (the caller uses mainL).
    std::vector<double> mainL, mainR;
    double subGain = 1, peakDb = -240, truePeakDb = -240, grDb = 0, clipDb = 0;
};

// master.js:351-430 processEx. mono: n samples (48 kHz), not changed. The settings are normalized inside (master.js:352).
// NaN in the input is not sanitized (JS does not either).
Result processEx (const double* mono, std::size_t n, const MasterSettings& s, const Ctx& c);

// master.js:431 processLoop: processEx with loop = true.
Result processLoop (const double* mono, std::size_t n, const MasterSettings& s, const Ctx& c);

} // namespace bd::master
