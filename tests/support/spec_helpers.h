// Shared spec helpers for tests: parse JSON text, build a SoundSpec from it, write it back, a base64 test tone.
// Header-only (no TEST_CASE in tests/support/*.cpp, see tests/CMakeLists.txt). Needs Catch2 (INFO/REQUIRE).
#pragma once

#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/json.h"
#include "core/sample.h"
#include "core/sound_spec.h"

namespace bd::test {

// Parses JSON text; fails the test (with the parser message in INFO) when the text is not valid JSON.
inline json::Value parseOk(const std::string& text) {
    std::string err;
    json::Value v = json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

// SoundSpec from JSON text (parseOk + fromJson).
inline SoundSpec specFrom(const std::string& text) { return fromJson(parseOk(text)); }

// SoundSpec back to JSON text (toJson + write).
inline std::string specText(const SoundSpec& s) { return json::write(toJson(s)); }

// A deterministic Float32 mono sine of n frames (amplitude 0.5, `cycles` periods) as base64.
inline std::string tone(std::size_t n, double cycles = 7) {
    std::vector<float> f(n);
    for (std::size_t i = 0; i < n; ++i)
        f[i] = static_cast<float>(0.5 * std::sin(6.283185307179586 * cycles * static_cast<double>(i) / static_cast<double>(n)));
    return f32ToB64(f);
}

}  // namespace bd::test
