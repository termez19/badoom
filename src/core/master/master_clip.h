// CLIP stage of the master (4x oversampled, anti-aliased soft clipper, zero delay): literal port of ref/js/master.js
// :181-231. Double math, same loop and summation order as the JS. Worker/offline only (allocates). Pure functions, no
// state. Kernels (HB1/HB2) come from master_dsp.h. Orchestration (push gain, skip rule, thr) is not here.
#pragma once

#include <vector>

#include "core/master/master_dsp.h"

namespace bd::master {

// master.js:181-191 up2: 2x interpolation with a half-band kernel c (zero outside), result length 2 * x.size()
std::vector<double> up2 (const std::vector<double>& x, const std::vector<double>& c);
// master.js:192-202 down2: 2x decimation with the same kernel (zero outside), result length y.size() / 2
std::vector<double> down2 (const std::vector<double>& y, const std::vector<double>& c);
// master.js:203-208 the curve: straight to 1 - k, quadratic knee, exactly 1 from 1 + k
double clipF (double u, double k);
// master.js:209-214 its antiderivative (k <= 0 is the hard-clip branch)
double clipFI (double u, double k);
// master.js:215-231 clipRun: x clipped against thr with knee k. thrPerSample != nullptr: per-sample thr (size x.size()),
// else the scalar thrScalar. Returns a new vector of x.size().
std::vector<double> clipRun (const std::vector<double>& x, const double* thrPerSample, double thrScalar, double k);

} // namespace bd::master
