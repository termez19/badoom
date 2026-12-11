// Bit-for-bit comparison of floats for tests (memcmp, so -0 != +0 and equal NaN payloads are equal).
#pragma once

#include <cstddef>
#include <cstring>
#include <vector>

namespace bd::test {

// Same size and same bytes. Policy for empty vectors: two empty vectors are the same (true).
inline bool sameBits(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return false;
    return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

// The first n floats of both are the same. Policy: n == 0 is true; a vector shorter than n is false (never reads past the end).
inline bool sameBitsN(const std::vector<float>& a, const std::vector<float>& b, std::size_t n) {
    if (n == 0) return true;
    if (a.size() < n || b.size() < n) return false;
    return std::memcmp(a.data(), b.data(), n * sizeof(float)) == 0;
}

inline bool sameBits(float a, float b) { return std::memcmp(&a, &b, sizeof(float)) == 0; }

}  // namespace bd::test
