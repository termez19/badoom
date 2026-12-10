#include "core/dsp/curves.h"

#include "core/jsmath.h"

namespace bd::dsp
{

// kick.js:23
double midiToHz (double m) noexcept
{
    return 440 * jsm::pow (2, (m - 69) / 12);
}

// kick.js:24
double hzToMidi (double f) noexcept
{
    return 69 + 12 * jsm::log2 (f / 440);
}

// kick.js:216-220
double curveY (double x, double c) noexcept
{
    const double k = c * 10;
    if (k > -1e-4 && k < 1e-4)
        return x;
    return (jsm::exp (k * x) - 1) / (jsm::exp (k) - 1);
}

// kick.js:230-234
double rootMidi (const TuneInfo& tune) noexcept
{
    if (tune.noteMode)
        return tune.note;
    return tune.hasRoot ? tune.root : jsRound (hzToMidi (tune.lastF));
}

// kick.js:222-228
double pitchRatio (const TuneInfo& tune, bool hasMidi, double midi) noexcept
{
    double r = 1;
    if (tune.noteMode)
        r = midiToHz (tune.note) / tune.lastF;
    if (hasMidi && tune.keytrack)
        r *= jsm::pow (2, (midi - rootMidi (tune)) / 12);
    return r;
}

// kick.js:235-247 (the constructor is the part before `return function next`)
CurveWalker::CurveWalker (const double* T, const double* V, const double* C, int n, bool logDomain, double fs) noexcept
    : T_ (T), V_ (V), C_ (C), n_ (n), logDomain_ (logDomain), fs_ (fs)
{
}

double CurveWalker::next() noexcept
{
    const double t = i_++ / fs_;
    while (s_ < n_ - 2 && t >= T_[s_ + 1])
        s_++;
    double y;
    if (t <= T_[0])
        y = V_[0];
    else if (t >= T_[n_ - 1])
        y = V_[n_ - 1];
    else
    {
        const double d = T_[s_ + 1] - T_[s_];
        y = V_[s_] + (V_[s_ + 1] - V_[s_]) * curveY (d > 0 ? (t - T_[s_]) / d : 1, C_[s_]);
    }
    return logDomain_ ? jsm::exp (y) : y;
}

} // namespace bd::dsp
