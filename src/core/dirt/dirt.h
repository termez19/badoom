// The dirt: literal port of ref/js/dirt.js processEx (dirt.js:239-393). Mono, 48 kHz, offline whole buffer
// (zero-phase filters, look-ahead guards, up to 9 guard passes). Runs on worker threads, never on the audio thread:
// it allocates and keeps a thread_local shaper table cache.
#pragma once

#include <optional>
#include <vector>

#include "core/dirt_params.h"

namespace bd::dirt {

// dirt.js:233-237 ctx. A value that is missing, non-finite or <= 0 counts as not given (JS num(v, 0) > 0).
struct DirtCtx {
    std::optional<double> note;     // Hz of the final note
    std::optional<double> level;    // peak of the whole note when the buffer is only a part of it
    std::optional<double> gain;     // forced make-up gain (the `gain` of another take of the same note)
    std::optional<double> ceiling;  // linear peak limit (default: the clean peak)
    double truePeak = 0.97;         // linear limit between the samples (<= 0 or non-finite: 0.97)
    const float* freq = nullptr;    // Hz per sample (kick render().freq), freqLen values; nullptr or 0 = none
    int freqLen = 0;
    bool loop = false;              // ctx.loop === true: the buffer repeats end to start
    // The region form ctx.loop = {start, end} (dirt.js:244, 310-311, 322) is not ported: the page never uses it.
};

// dirt.js:242, 392. The input type is Float32 (samples are float), so the output is Float32 as in the JS.
struct DirtResult {
    std::vector<float> samples;  // the processed buffer, same length
    std::vector<float> dirt;     // samples - gain * clean
    double gain = 1;
    double lowAdd = 0;
    double kMin = 1;
    bool clipped = false;
    bool ok = true;
    int tries = 0;
    double hz = 0;
};

// dirt.js:239-393. `set` must be normalized (bd::dirt::normalize); the JS normalize is idempotent on it.
DirtResult processEx(const float* x, int n, const DirtParams& set, const DirtCtx& ctx = {});

// dirt.js:216-226: note of a buffer in Hz from its low band (L = lowBand(x)), 0 when there is none.
double estimateHz(const double* low, int n);

}  // namespace bd::dirt
