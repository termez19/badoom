#pragma once

// Oscillator building blocks: literal port of ref/js/kick.js:493-533 (and the call at 570).

namespace bd::dsp
{

// kick.js:493  RMS match per wave id (0 sine, 1 triangle, 2 saw, 3 square)
extern const double WAVE_GAIN[4];

// kick.js:494  1 / (2 pi)
extern const double INV_TWO_PI;

// kick.js:498-508  cubic B-spline residual of a unit step. t phase 0..1, dt increment per sample.
double blep (double t, double dt) noexcept;

// kick.js:509-518  cubic B-spline residual of a unit slope change.
double blamp (double t, double dt) noexcept;

// kick.js:519-533  kind 1 triangle, 2 saw, 3 square. u phase in cycles, du increment per sample.
double waveBL (int kind, double u, double du) noexcept;

// New (plugin step 4, mockup part2.html:161-172): phase-distorted sine or triangle. kind 0 sine, 1 triangle; bend in
// -0.99..0.99 (clamped, |b| >= 0.99 is the Saw wave for the caller); u phase in cycles, du increment per sample.
// The crest sits at 0.25 + 0.25 * bend of the period, the rising zero crossing stays at 0. Sine: (1 - m) sin + m tri
// with m = |bend|^3 (no loudness compensation). Triangle kinks are PolyBLAMP-corrected. The caller does not call it
// for bend == 0 (the old waveSample path is bit-exact).
double waveBend (int kind, double bend, double u, double du) noexcept;

// kick.js:570  one oscillator sample: waveId 0 is the sine (ph in radians), others waveBL(ph / 2pi, f / fs).
double waveSample (int waveId, double ph, double f, double fs) noexcept;

} // namespace bd::dsp
