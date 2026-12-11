#pragma once

#include <cstddef>

#include "core/jsmath.h"

// Curve and pitch helpers: literal port of ref/js/kick.js:16-35 and 216-247.
// Curve points are plain arrays (no dependency on the parameter struct):
//   T[] time in SECONDS (kick.js: q.t / 1000), V[] value (already ln() for a log-domain curve), C[] segment curvature.

namespace bd::dsp
{

// kick.js:23  midiToHz = 440 * 2^((m - 69) / 12)
double midiToHz (double m) noexcept;

// kick.js:24  hzToMidi = 69 + 12 * log2(f / 440)
double hzToMidi (double f) noexcept;

// kick.js:216-220  segment shape: x in 0..1, c in -1..1 (0 straight)
double curveY (double x, double c) noexcept;

// synth-dirt.html:262-269 (ref/js/takes.js evalRaw): the value of a piecewise curve at t. Pts is any random-access list of
// points with .t, .v, .c (bd::Dot, the same ms unit as t); at least 2 points. logDomain: interpolate ln(v) (pitch), else v (amp).
// A template so that dsp stays free of the parameter structs.
template <class Pts>
double evalRaw (const Pts& pts, bool logDomain, double t) noexcept
{
    const std::size_t n = pts.size();
    if (t <= pts[0].t)
        return pts[0].v;
    if (t >= pts[n - 1].t)
        return pts[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t)
        ++s;
    const auto& a = pts[s];
    const auto& b = pts[s + 1];
    const double d = b.t - a.t;
    const double x = d > 0 ? (t - a.t) / d : 1;
    const double y = curveY (x, a.c);
    return logDomain ? jsm::exp (jsm::log (a.v) + (jsm::log (b.v) - jsm::log (a.v)) * y) : a.v + (b.v - a.v) * y;
}

// What kick.js:222-234 reads from the params: p.body.pitch[last].f and p.body.tune.*.
struct TuneInfo
{
    double lastF = 0.0;      // last pitch point frequency in Hz
    bool noteMode = false;   // tune.mode === 'note'
    double note = 0.0;       // tune.note (used in note mode)
    bool hasRoot = false;    // tune.root != null
    double root = 0.0;       // tune.root
    bool keytrack = false;   // tune.keytrack
};

// kick.js:230-234  MIDI note that plays the kick untransposed
double rootMidi (const TuneInfo& tune) noexcept;

// kick.js:222-228  pitch ratio; hasMidi == false is the JS `midi == null`
double pitchRatio (const TuneInfo& tune, bool hasMidi, double midi) noexcept;

// kick.js:235-247  curveWalker: one value per next() call, sample i is at t = i / fs.
// Does not copy the arrays: T, V, C must outlive the walker. n >= 1.
class CurveWalker
{
public:
    CurveWalker (const double* T, const double* V, const double* C, int n, bool logDomain, double fs) noexcept;

    double next() noexcept;

private:
    const double* T_;
    const double* V_;
    const double* C_;
    int n_;
    bool logDomain_;
    double fs_;
    int s_ = 0;
    double i_ = 0.0; // sample counter (JS number), exact up to 2^53
};

} // namespace bd::dsp
