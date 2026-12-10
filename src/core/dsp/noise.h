#pragma once

// xorshift32 white noise, literal port of kick.js:363 and kick.js:414-417 (uint32 math).

#include <cstdint>

#include "core/jsmath.h"

namespace bd::dsp
{

// makeNoise, kick.js:363. Values in [-1, 1).
class Noise
{
public:
    // s = seed >>> 0 || 1
    explicit Noise (uint32_t seed) noexcept : s (seed != 0 ? seed : 1u) {}

    double next() noexcept
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<double> (s) / 2147483648.0 - 1.0;
    }

private:
    uint32_t s;
};

inline Noise makeNoise (uint32_t seed) noexcept
{
    return Noise (seed);
}

// seededNoise, kick.js:414-417: hashed seed, 16 warm-up values dropped.
inline Noise seededNoise (uint32_t seed) noexcept
{
    uint32_t h = static_cast<uint32_t> (imul (seed != 0 ? seed : 1u, 0x9e3779b1u)) ^ 0x85ebca6bu;
    h = static_cast<uint32_t> (imul (h ^ (h >> 13), 0xc2b2ae35u)) ^ 0x27d4eb2fu;
    Noise r (h != 0 ? h : 1u);
    for (int i = 0; i < 16; ++i)
        r.next();
    return r;
}

} // namespace bd::dsp
