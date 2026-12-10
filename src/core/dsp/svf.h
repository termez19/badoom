#pragma once

// TPT state-variable filter (Zavalishin), literal port of kick.js:419-429.

#include "core/jsmath.h"

namespace bd::dsp
{

enum class SvfMode { lp, bp, hp };

class Svf
{
public:
    Svf (SvfMode m, double sampleRate) noexcept : mode (m), fs (sampleRate) {}

    // kick.js:422. q is the resonance (k = 1 / q); cutoff is clamped to 0.49 fs.
    void set (double fc, double q) noexcept
    {
        constexpr double pi = 3.141592653589793;
        const double g = jsm::tan ((pi * (fc < fs * 0.49 ? fc : fs * 0.49)) / fs);   // Math.min(fc, fs*0.49)
        k = 1 / q;
        a1 = 1 / (1 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    // kick.js:423-427.
    double run (double v0) noexcept
    {
        const double v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return mode == SvfMode::lp ? v2 : mode == SvfMode::bp ? k * v1 : v0 - k * v1 - v2;
    }

private:
    SvfMode mode;
    double fs;
    double ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0, k = 1;
};

} // namespace bd::dsp
