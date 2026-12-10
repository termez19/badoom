#include "core/dirt/dirt_filters.h"

#include "core/jsmath.h"

namespace bd::dirt {

namespace {

// dirt.js:123 LOWC, built on first use.
const Coeffs& lowCoeffs() {
    static const Coeffs c = dsp::biquad(dsp::BiquadType::lp, kLowHz, kSR, kSqrt1_2);
    return c;
}

// dirt.js:130 i0, series to 40 terms.
double i0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 40; ++k) {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
    }
    return s;
}

}  // namespace

std::vector<double> lowBand(const double* x, std::size_t n) {
    std::vector<double> y(x, x + n);
    bqRunG(lowCoeffs(), y.data(), n);
    bqRunRevG(lowCoeffs(), y.data(), n);
    return y;
}

// dirt.js:129-136
const HalfBand& halfBand() {
    static const HalfBand hb = [] {
        HalfBand h{};
        const double beta = 7.5;
        for (int i = 0; i < kHbK; ++i) {
            const double o = 2 * i + 1, r = o / (kHbM + 1);
            h.c[i] = (jsm::sin(kPi * o / 2) / (kPi * o)) * (i0(beta * jsm::sqrt(1 - r * r)) / i0(beta));
        }
        double s = 0.5;
        for (int i = 0; i < kHbK; ++i) s += 2 * h.c[i];
        for (int i = 0; i < kHbK; ++i) h.c[i] /= s;
        h.mid = 0.5 / s;
        return h;
    }();
    return hb;
}

// dirt.js:138-149
std::vector<double> up2(const double* x, std::size_t nn) {
    const HalfBand& hb = halfBand();
    const long n = static_cast<long>(nn);
    std::vector<double> y(2 * nn, 0.0);
    const double* c = hb.c;
    const double mid = 2 * hb.mid;
    for (long j = 0; j < n; ++j) {
        if (j >= 11) y[2 * j + 1] = mid * x[j - 11];
        double acc = 0;
        const long lo = j - 12, hi = j - 11;
        if (lo - 11 >= 0 && hi + 11 < n) {
            for (int i = 0; i < kHbK; ++i) acc += c[i] * (x[lo - i] + x[hi + i]);
        } else {
            for (int i = 0; i < kHbK; ++i) {
                const long a = lo - i, b = hi + i;
                acc += c[i] * ((a >= 0 && a < n ? x[a] : 0) + (b >= 0 && b < n ? x[b] : 0));
            }
        }
        y[2 * j] = 2 * acc;
    }
    return y;
}

// dirt.js:151-160
std::vector<double> down2(const double* y, std::size_t LL, std::size_t nn) {
    const HalfBand& hb = halfBand();
    const long L = static_cast<long>(LL), n = static_cast<long>(nn);
    std::vector<double> out(nn, 0.0);
    const double* c = hb.c;
    const double mid = hb.mid;
    for (long j = 0; j < n; ++j) {
        const long m = 2 * j - kHbM;
        double acc = m >= 0 && m < L ? mid * y[m] : 0;
        if (m - 23 >= 0 && m + 23 < L) {
            for (int i = 0; i < kHbK; ++i) {
                const long o = 2 * i + 1;
                acc += c[i] * (y[m - o] + y[m + o]);
            }
        } else {
            for (int i = 0; i < kHbK; ++i) {
                const long o = 2 * i + 1, a = m - o, b = m + o;
                acc += c[i] * ((a >= 0 && a < L ? y[a] : 0) + (b >= 0 && b < L ? y[b] : 0));
            }
        }
        out[j] = acc;
    }
    return out;
}

}  // namespace bd::dirt
