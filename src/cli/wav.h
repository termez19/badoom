// WavWriter for the CLI: mono or stereo, 24-bit PCM, plain C++ (no JUCE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bd::cli {

struct WavResult {
    bool ok = false;
    std::string error;
    long clipped = 0;   // samples outside [-1, 1] (written clipped)
    double peak = 0;    // peak of the input (both channels) before clipping
};

// Writes samples (float, nominally -1..1) as 24-bit little-endian PCM at sampleRate Hz. NaN is written as 0.
// right == nullptr: mono. Otherwise a 2-channel file with interleaved L/R (right must be as long as samples, else an error).
WavResult writeWav24 (const std::string& path, const std::vector<float>& samples, int sampleRate,
                      const std::vector<float>* right = nullptr);

}  // namespace bd::cli
