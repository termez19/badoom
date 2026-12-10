// Noise and rumble layers of the kick, all at 48 kHz (kick.js:449-490). Literal port, offline (allocates).
#pragma once

#include <cstddef>
#include <vector>

#include "core/kick_params.h"

namespace bd {

// kick.js:449-458. n = lenS samples. Empty vector = JS null (level <= 0 or n < 1).
std::vector<double> renderNoise(const KickParams::Noise& nz, int n);

// The noise of the whole note (PLAN v3.1 C8, nz.whole): the same seeded noise and swept SVF as renderNoise, times env[i] (the
// body amp curve at 48 kHz, 0..1, n values) and a gain set by a calibration of the filter on a fixed noise (mockup
// part2.html:129): where env is 1 the noise RMS is about 0.5 * level, whatever the length of the buffer or the shape of env.
// Empty vector = level <= 0 or n < 1.
std::vector<double> renderNoiseNote(const KickParams::Noise& nz, const double* env, int n);

// kick.js:460-476. finalF = last pitch dot * pitch ratio (with keytrack/tune). Empty vector = JS null.
std::vector<double> renderRumble(const KickParams::Rumble& ru, int n, double finalF);

// The plugin path only (KickParams::mixed; owner: no click at any end of the sound): the 0.5 ms half-cosine edges of a layer
// x[0, n). In: x[i] *= 0.5 - 0.5 cos(pi i / fadeN) for i < fadeN (x[0] becomes 0); out (fadeOut, the layer stops before the
// sound): the same mirrored at the end (x[n - 1] becomes 0). A layer shorter than fadeN gets both over what it has.
void layerFades(double* x, int n, int fadeN, bool fadeOut);

// The plugin path: layerFades on the noise of the render (48 kHz, lenS values, from renderNoise / renderNoiseNote): in at
// sample 0, out at its last non-zero sample when that is before the end of the sound. Empty x: nothing. The short noise
// (not nz.whole) with nz.attack >= 0.5 ms is left as it is: its own envelope already rises on a half cosine of that length
// and ends below 1e-5 of its level (dsp::grainEnv).
void noiseLaneFades(std::vector<double>& x, const KickParams::Noise& nz, int lenS);

// kick.js:478-490. EQ at 48 kHz in place on x[0, n): low shelf, bell, high shelf (each only when |g| > 0.01).
void eqRun48(const KickParams::Eq& e, double* x, std::size_t n);

}  // namespace bd
