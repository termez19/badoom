// Glide math of one voice (port of synth-dirt.html:610-611, :619).
// A slide is {t0, a, b, d}: the rate goes from a to b over d, soft at both ends (smoothstep on the pitch, so the
// rate follows a geometric curve). The time unit is free (host samples in the engine), t0 and d use the same one.
#pragma once

#include "core/jsmath.h"

namespace bd {

struct GlideSeg {
    double t0 = 0.0;  // start of the slide
    double a = 1.0;   // rate at t0
    double b = 1.0;   // rate it goes to
    double d = 0.0;   // duration, <= 0: a jump to b
};

// synth-dirt.html:610
inline double ease (double u) noexcept
{
    return u * u * (3.0 - 2.0 * u);
}

// synth-dirt.html:611
inline double segRate (const GlideSeg& g, double t) noexcept
{
    if (g.d <= 0.0 || t >= g.t0 + g.d)
        return g.b;
    if (t <= g.t0)
        return g.a;
    return g.a * jsm::pow (g.b / g.a, ease ((t - g.t0) / g.d));
}

// synth-dirt.html:619: where the voice is, in semitones from the picture's note (baseSemi is that note).
inline double semiNow (double baseSemi, const GlideSeg& g, double t) noexcept
{
    return baseSemi + 12.0 * jsm::log2 (segRate (g, t));
}

}  // namespace bd
