#pragma once

// Small number helpers shared by the panels: one copy instead of one per .cpp.

#include <algorithm>

#include "core/jsmath.h"

namespace bd::plugin::ui
{

// Math.round of the JS reference (bd::jsRound in core/jsmath.h).
using ::bd::jsRound;

// min(hi, max(lo, v)): lo first, hi second, as in the reference clamp.
inline double clampD (double v, double lo, double hi) { return std::min (hi, std::max (lo, v)); }

} // namespace bd::plugin::ui
