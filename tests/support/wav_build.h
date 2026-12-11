// A small WAV file in memory for tests (no JUCE): 16-bit PCM mono, a decaying sine.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

namespace bd::test {

// RIFF/WAVE bytes: 16-bit mono at `sr`, `frames` frames of sin(0.2 i) * exp(-i / 800) * 20000.
inline std::string wavBytes(int sr = 48000, int frames = 4800) {
    std::string b;
    auto u32 = [&b](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
    };
    auto u16 = [&b](std::uint16_t v) {
        for (int i = 0; i < 2; ++i) b.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
    };
    b += "RIFF";
    u32(static_cast<std::uint32_t>(36 + frames * 2));
    b += "WAVEfmt ";
    u32(16);
    u16(1);
    u16(1);
    u32(static_cast<std::uint32_t>(sr));
    u32(static_cast<std::uint32_t>(sr * 2));
    u16(2);
    u16(16);
    b += "data";
    u32(static_cast<std::uint32_t>(frames * 2));
    for (int i = 0; i < frames; ++i) {
        const double v = std::sin(0.2 * i) * std::exp(-i / 800.0) * 20000.0;
        u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(v)));
    }
    return b;
}

}  // namespace bd::test
