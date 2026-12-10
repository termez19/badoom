#include "core/ui_math.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/jsmath.h"
#include "core/master/master_dsp.h"

namespace bd::uimath
{
namespace
{
using master::MasterSettings;

double clampD (double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }   // master.js:21

struct Cx { double re, im; };

// master.js:83-86 bqH: complex response at f Hz
Cx bqH (const master::Coeffs& c, double f)
{
    const double w = (master::kTwoPi * f) / master::kSR;
    const double cr = jsm::cos (w), ci = -jsm::sin (w), c2r = jsm::cos (2 * w), c2i = -jsm::sin (2 * w);
    const double nr = c.b0 + c.b1 * cr + c.b2 * c2r, ni = c.b1 * ci + c.b2 * c2i;
    const double dr = 1 + c.a1 * cr + c.a2 * c2r, di = c.a1 * ci + c.a2 * c2i, d = dr * dr + di * di;
    return { (nr * dr + ni * di) / d, (ni * dr - nr * di) / d };
}

double dbG (double d) { return jsm::pow (10, d / 20); }                         // S:333
double toDb (double g) { return 20 * jsm::log10 (std::max (g, 1e-9)); }         // S:1741
constexpr double kPushDb = 18;                                                  // master.js:Mpush db
} // namespace

// master.js:121-134
std::vector<double> filterResponseDb (const MasterSettings::Filter& filter, const std::vector<double>& freqs)
{
    MasterSettings in;
    in.filter = filter;
    const MasterSettings::Filter f = master::normalize (in).filter;   // master.js:122
    std::vector<double> out (freqs.size(), 0.0);

    const master::Cut c = master::cutoff (f.amount);                  // master.js:100 filterCoefs
    if (c.type == master::kCutOff)
        return out;

    const master::BqType type = c.type == master::kCutLp ? master::BqType::lp : master::BqType::hp;
    const double k = jsm::pow (1 - clampD (f.res, 0, 0.9), -0.6);     // master.js:99 resK
    std::vector<master::Coeffs> list;
    if (f.slope == 24)
    {
        list.push_back (master::biquad (type, c.hz, master::kBW4[0]));
        list.push_back (master::biquad (type, c.hz, master::kBW4[1] * k));
    }
    else
        list.push_back (master::biquad (type, c.hz, master::kSqrt1_2 * k));
    const double t = master::smooth (std::fabs (f.amount) / master::kTravel);
    const bool keep = f.keepSub && type == master::BqType::hp;
    const master::Coeffs split = master::biquad (master::BqType::lp, master::kSubSplit, master::kSqrt1_2);   // master.js:112

    for (std::size_t j = 0; j < freqs.size(); ++j)
    {
        double re = 1, im = 0;
        for (const master::Coeffs& cf : list)
        {
            const Cx h = bqH (cf, freqs[j]);
            const double r = re * h.re - im * h.im;
            im = re * h.im + im * h.re;
            re = r;
        }
        if (keep)   // master.js:127
        {
            const Cx h = bqH (split, freqs[j]);
            const double G = h.re * h.re + h.im * h.im;
            re = G + (1 - G) * re;
            im = (1 - G) * im;
        }
        re = 1 + t * (re - 1);   // master.js:128
        im = t * im;
        out[j] = 10 * jsm::log10 (std::max (re * re + im * im, 1e-30));
    }
    return out;
}

// master.js:165-172
double sideGain (double xover, double f)
{
    const master::Coeffs c1 = master::biquad (master::BqType::hp, xover, master::kBW4[0]);
    const master::Coeffs c2 = master::biquad (master::BqType::hp, xover, master::kBW4[1]);
    const Cx a = bqH (c1, f), b = bqH (c2, f);
    const double hp2 = (a.re * a.re + a.im * a.im) * (b.re * b.re + b.im * b.im);
    const std::vector<double>& h = master::hilbert (xover);
    const double w = (master::kTwoPi * f) / master::kSR;
    double s = 0;
    for (std::size_t j = 0; j < h.size(); ++j)
        s += 2 * h[j] * jsm::sin (w * static_cast<double> (2 * j + 1));
    return hp2 * std::fabs (s);
}

std::string toFixed (double x, int digits)
{
    if (! std::isfinite (x))
        return std::isnan (x) ? "NaN" : (x < 0 ? "-Infinity" : "Infinity");
    const double ax = std::fabs (x);
    char buf[400];
    // printf rounds an exact tie to even, JS takes the larger: handle the ties (x.5 for 0 digits, x.25 and x.75 for 1).
    const double q = digits == 0 ? ax * 2 : ax * 4;   // exact
    const bool tie = q == std::floor (q) && std::fmod (q, 2.0) == 1.0;
    if (tie && digits == 0)
        std::snprintf (buf, sizeof buf, "%.0f", std::floor (ax) + 1);
    else if (tie)
        std::snprintf (buf, sizeof buf, "%.1f", ax + 0.05);   // x.25 / x.75 + 0.05 is no tie and lies between x.3 and x.4
    else
        std::snprintf (buf, sizeof buf, "%.*f", digits, ax);
    return (x < 0 ? "-" : "") + std::string (buf);   // JS: (-0.04).toFixed(1) is '-0.0', -0 is '0.0'
}

// master.js:419-426
std::string labelOf (Stage stage, const MasterSettings& settings)
{
    const MasterSettings s = master::normalize (settings);
    auto hz = [] (double f)   // master.js:421
    {
        if (f >= 1000)
            return toFixed (f / 1000, f >= 10000 ? 0 : 1) + "k";
        return toFixed (jsRound (f), 0);
    };
    if (stage == Stage::filter)   // master.js:422
    {
        const master::Cut c = master::cutoff (s.filter.amount);
        if (c.type == master::kCutOff)
            return "off";
        return std::string (c.type == master::kCutLp ? "LP " : "HP ") + hz (c.hz);
    }
    if (stage == Stage::wide)   // master.js:423
        return s.wide.amount > 0 ? toFixed (jsRound (s.wide.amount * 100), 0) + "%" : "mono";
    return "+" + toFixed (kPushDb * s.out.push, 1) + " dB";   // master.js:424
}

// S:1523
double clipCurve (double x, double k)
{
    const double a = std::fabs (x), s = x < 0 ? -1 : 1;
    if (a <= 1 - k)
        return x;
    if (k > 0 && a < 1 + k)
    {
        const double t = a - (1 - k);
        return s * (a - t * t / (4 * k));
    }
    return s;
}

// S:1742
double clipOutDb (double inDb, double push, MasterSettings::Mode mode, double knee, double ceilingDb)
{
    const double c = dbG (ceilingDb), u = dbG (inDb + kPushDb * push);
    if (mode == MasterSettings::Mode::limit)
        return toDb (std::min (u, c));
    const double top = mode == MasterSettings::Mode::both ? c * dbG (3) : c;
    return toDb (std::min (c, top * clipCurve (u / top, 0.9 * knee)));
}

// S:1437-1441
std::vector<double> dirtGlyph (const dirt::DirtParams& set, int points)
{
    constexpr int per = kGlyphPeriod;
    std::vector<float> prev (static_cast<std::size_t> (per) * 5);   // S:1432
    for (std::size_t i = 0; i < prev.size(); ++i)
        prev[i] = static_cast<float> (0.9 * jsm::sin (2 * 3.141592653589793 * static_cast<double> (i) / per));

    std::vector<float> processed;
    const float* y = prev.data();
    if (set.amount > 0)   // S:1434
    {
        dirt::DirtCtx ctx;
        ctx.note = 48000.0 / per;
        processed = dirt::processEx (prev.data(), static_cast<int> (prev.size()), set, ctx).samples;
        y = processed.data();
    }

    const int N = std::max (1, points);
    std::vector<double> out;
    out.reserve (static_cast<std::size_t> (N) + 1);
    for (int j = 0; j <= N; ++j)
    {
        const long i = per * 2 + static_cast<long> (jsRound (static_cast<double> (j) / N * per * 2));   // S:1439
        out.push_back (clampD (static_cast<double> (y[i]), -0.95, 0.95));
    }
    return out;
}

// S:1438
double glyphScale (double h) { return (h / 2 - 1) / 0.9; }

// S:1257
double gOfU (double u) { return 10 * (jsm::exp (u * jsm::log (101)) - 1); }
double uOfG (double g) { return jsm::log (1 + g / 10) / jsm::log (101); }

// S:1258
double gRound (double v)
{
    return v < 100 ? jsRound (v) : v < 300 ? jsRound (v / 5) * 5 : jsRound (v / 10) * 10;
}

// S:1556
double fAmtOf (bool lowPass, double hz)
{
    return (lowPass ? -clampD (jsm::log (20000 / hz) / jsm::log (250), 0, 1)
                    : clampD (jsm::log (hz / 20) / jsm::log (100), 0, 1)) + 0;
}

// S:1555 (open end) and master.js:92-97
double hzOf (bool lowPass, double amount)
{
    const double a = clampD (amount, -1, 1);
    if (lowPass)
        return a < 0 ? 20000 * jsm::pow (80.0 / 20000, -a) : 20000.0;
    return a > 0 ? 20 * jsm::pow (2000.0 / 20, a) : 20.0;
}

// ---------------------------------------------------------------- StageGeom

void StageGeom::setBounds (double w, double h)
{
    W = std::max (300.0, std::floor (w));    // S:587
    H = std::max (200.0, std::floor (h));
    PL = 20; PR = W - 64; PT = 36; PB = H - 26;
    WB = PB - kGap;
    ST = WB + kGap;
    ampMargin = 8;
    FT = (PT + WB) / 2 + 8;
    FB = WB - 4;
}

void StageGeom::setViewMs (double ms) { V = ms; }

double StageGeom::outGain() { return jsm::pow (10, kOutDb / 20); }

double StageGeom::pxPerMs() const { return (PR - PL) / V; }
double StageGeom::xOf (double t) const { return PL + t / V * (PR - PL); }
double StageGeom::tOf (double x) const { return (x - PL) / (PR - PL) * V; }
double StageGeom::zeroY() const { return (PT + WB) / 2; }
double StageGeom::ampPx() const { return (WB - PT) / 2 - ampMargin; }
double StageGeom::yOfG (double g) const { return zeroY() - g * ampPx(); }
double StageGeom::gOfY (double y) const { return (zeroY() - y) / ampPx(); }

double StageGeom::yOfF (double f) const
{
    const double y0 = FT, y1 = FB, lnR = jsm::log (kFmax / kFmin);
    return y1 - (y1 - y0) * clampD (jsm::log (clampD (f, kFmin, kFmax) / kFmin) / lnR, 0, 1);
}

double StageGeom::fOfY (double y) const
{
    const double y0 = FT, y1 = FB, lnR = jsm::log (kFmax / kFmin);
    return kFmin * jsm::exp (lnR * clampD ((y1 - y) / (y1 - y0), 0, 1));
}

double StageGeom::gridStepMs() const
{
    for (const double s : { 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0 })
        if (s * pxPerMs() >= 80)
            return s;
    return 1000;
}

} // namespace bd::uimath
