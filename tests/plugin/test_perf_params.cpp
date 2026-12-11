// Hidden perf case (tag [.perf][params]): CPU time of the thread for specFromValues4 / specFromValues over the parameter values.
// Run: badoom_plugin_tests "[params][.perf]". Prints the mean time of one call in microseconds ("spec_from_values_us").
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <ctime>

#include "plugin/Params.h"
#include "plugin/SpecParams.h"

namespace
{
    double threadCpuUs()
    {
        timespec ts {};
        clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
        return static_cast<double> (ts.tv_sec) * 1e6 + static_cast<double> (ts.tv_nsec) * 1e-3;
    }
}

TEST_CASE ("perf_spec_from_values_cpu", "[.perf][params]")
{
    using namespace bd::plugin;
    constexpr int kRuns = 10000;
    constexpr int kBest = 5;

    const auto s4 = fromSpec4 (defaultSpec4());
    const std::array<float, kParamCount> values = s4.values;
    const bd::SoundSpec& curves = s4.curves;

    double sink = 0.0;
    double best4 = 1e30, best1 = 1e30;
    for (int round = 0; round < kBest; ++round)
    {
        double t0 = threadCpuUs();
        for (int i = 0; i < kRuns; ++i)
            sink += specFromValues4 (curves, values).length;
        best4 = std::min (best4, (threadCpuUs() - t0) / kRuns);

        t0 = threadCpuUs();
        for (int i = 0; i < kRuns; ++i)
            sink += specFromValues (curves, values).length;
        best1 = std::min (best1, (threadCpuUs() - t0) / kRuns);
    }

    std::printf ("cpu spec_from_values4_us %.4f\n", best4);
    std::printf ("cpu spec_from_values_us %.4f\n", best1);
    std::printf ("sink %.3f\n", sink);
    CHECK (sink > 0.0);
}
