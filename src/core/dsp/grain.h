#pragma once

// Noise grain envelope and normalisation: literal port of ref/js/kick.js:431-447.

namespace bd::dsp
{

// kick.js:431-440  delay, raised-cosine attack, hold, exponential decay (-60 dB after decayMs).
// Fills env[0..n) (zeros elsewhere) and returns lastIndex (the JS second return value). holdMs 0 is the JS undefined.
// sr is the grain sample rate (kick.js SR = 48000).
int grainEnv (double* env, int n, double delayMs, double attackMs, double decayMs, double holdMs, double sr = 48000.0) noexcept;

// kick.js:441-447  scales f[0..last] by env so the envelope-weighted RMS equals gain, zeros f[last+1..n).
void normGrain (double* f, int n, const double* env, int last, double gain) noexcept;

} // namespace bd::dsp
