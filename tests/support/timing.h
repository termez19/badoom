// Timing helpers for tests. Wall clock for coarse timing, thread CPU time when the machine may be busy.
#pragma once

#include <algorithm>
#include <chrono>
#include <ctime>

namespace bd::test {

// Milliseconds since t0 (steady clock).
inline double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// Best (smallest) wall time in ms of N runs of fn.
template <int N, class F>
double bestOf(F&& fn) {
    double best = 1e30;
    for (int i = 0; i < N; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        best = std::min(best, msSince(t0));
    }
    return best;
}

// CPU time of this thread in ms (the wall clock lies when other builds run on the machine).
inline double cpuMsThread() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

}  // namespace bd::test
