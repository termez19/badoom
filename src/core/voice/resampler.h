#pragma once

// Windowed-sinc interpolator the voice uses to read 48 kHz takes at any host rate and glide rate.
// The table is built once in prepare() (all allocation is there); read() allocates nothing and takes no locks.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "core/jsmath.h"

namespace bd {

// Take with silence outside [0, n).
struct OneShotAcc {
    const float* x;
    int n;

    double operator() (int i) const noexcept { return (i >= 0 && i < n) ? static_cast<double> (x[i]) : 0.0; }
};

// Take with a loop [s0, s1): before 0 it is silence, from s1 on it repeats h[s0 .. s1).
// Samples between n and s1 (if n < s1) read as silence.
struct LoopAcc {
    const float* h;
    int n, s0, s1;

    double operator() (int i) const noexcept
    {
        if (i < 0)
            return 0.0;
        if (i >= s1)
        {
            const int len = s1 - s0;
            if (len <= 0)
                return 0.0;
            return static_cast<double> (h[s0 + (i - s1) % len]);
        }
        return i < n ? static_cast<double> (h[i]) : 0.0;
    }
};

class Resampler {
public:
    static constexpr int kZeroCrossings = 16;
    static constexpr int kPhases = 1024;
    static constexpr double kBeta = 9.0;

    // Kaiser-windowed sinc, one half (x in [0, 16]), kPhases entries per unit, plus a guard entry.
    void prepare()
    {
        const int count = kZeroCrossings * kPhases + 2;
        table_.assign (static_cast<size_t> (count), 0.0);

        const double pi = 3.14159265358979323846;
        const double i0Beta = besselI0 (kBeta);
        for (int k = 0; k < count; ++k)
        {
            const double x = static_cast<double> (k) / kPhases;
            const double sinc = (k == 0) ? 1.0 : jsm::sin (pi * x) / (pi * x);
            const double r = x / kZeroCrossings;
            const double w = (r >= 1.0) ? 1.0 / i0Beta : besselI0 (kBeta * jsm::sqrt (1.0 - r * r)) / i0Beta;
            table_[static_cast<size_t> (k)] = sinc * w;
        }
    }


    // acc (i) returns sample i for any int i. pos is the read position in source samples, step the
    // source samples per output sample. Needs prepare() first (else returns 0).
    template <class Acc>
    float read (const Acc& acc, double pos, double step) const noexcept
    {
        if (step == 1.0)
        {
            const double fl = std::floor (pos);
            if (fl == pos)
                return static_cast<float> (acc (static_cast<int> (fl)));
        }
        if (table_.empty())
            return 0.0f;

        double fc = 1.0;   // cutoff relative to the source Nyquist
        int half = kZeroCrossings;
        if (step > 1.0)
        {
            const double s = std::min (step, 4.0);
            fc = 0.97 / s;
            half = static_cast<int> (std::ceil (kZeroCrossings * s));
        }

        const double fl = std::floor (pos);
        const int base = static_cast<int> (fl);
        const double* tab = table_.data();
        const double scale = fc * kPhases;
        const double top = static_cast<double> (kZeroCrossings * kPhases);   // index past the last tap
        // Taps left of pos are i = base, base-1, ... at distance frac + j; right taps are i = base+1, ... at
        // distance 1 - frac + j. Taps whose distance is past the last zero crossing are dropped (step just
        // above 1: ceil(16 s) can reach beyond it). Two partial sums, since one chain of adds is the bottleneck.
        const double frac = pos - fl;
        int nLeft = half, nRight = half;
        while (nLeft > 0 && (frac + (nLeft - 1)) * scale >= top)
            --nLeft;
        while (nRight > 0 && ((1.0 - frac) + (nRight - 1)) * scale >= top)
            --nRight;

        double sum0 = 0.0, sum1 = 0.0;
        double idx = frac * scale;
        int j = 0;
        for (; j + 1 < nLeft; j += 2)
        {
            sum0 += acc (base - j) * weightAt (tab, idx);
            idx += scale;
            sum1 += acc (base - j - 1) * weightAt (tab, idx);
            idx += scale;
        }
        if (j < nLeft)
            sum0 += acc (base - j) * weightAt (tab, idx);

        idx = (1.0 - frac) * scale;
        j = 0;
        for (; j + 1 < nRight; j += 2)
        {
            sum0 += acc (base + 1 + j) * weightAt (tab, idx);
            idx += scale;
            sum1 += acc (base + 2 + j) * weightAt (tab, idx);
            idx += scale;
        }
        if (j < nRight)
            sum0 += acc (base + 1 + j) * weightAt (tab, idx);
        const double sum = sum0 + sum1;
        return static_cast<float> (sum * fc);
    }

    // Two channels at the same pos and step: the taps (weights) are computed once and applied to both
    // accessors. Per channel the result is bit-identical to read(): same summation order, same two partial
    // sums, same step == 1 integer shortcut.
    template <class AccA, class AccB>
    void read2 (const AccA& a, const AccB& b, double pos, double step, float& outA, float& outB) const noexcept
    {
        if (step == 1.0)
        {
            const double fl = std::floor (pos);
            if (fl == pos)
            {
                const int i = static_cast<int> (fl);
                outA = static_cast<float> (a (i));
                outB = static_cast<float> (b (i));
                return;
            }
        }
        if (table_.empty())
        {
            outA = 0.0f;
            outB = 0.0f;
            return;
        }

        double fc = 1.0;
        int half = kZeroCrossings;
        if (step > 1.0)
        {
            const double s = std::min (step, 4.0);
            fc = 0.97 / s;
            half = static_cast<int> (std::ceil (kZeroCrossings * s));
        }

        const double fl = std::floor (pos);
        const int base = static_cast<int> (fl);
        const double* tab = table_.data();
        const double scale = fc * kPhases;
        const double top = static_cast<double> (kZeroCrossings * kPhases);
        const double frac = pos - fl;
        int nLeft = half, nRight = half;
        while (nLeft > 0 && (frac + (nLeft - 1)) * scale >= top)
            --nLeft;
        while (nRight > 0 && ((1.0 - frac) + (nRight - 1)) * scale >= top)
            --nRight;

        double a0 = 0.0, a1 = 0.0, b0 = 0.0, b1 = 0.0;
        double idx = frac * scale;
        int j = 0;
        for (; j + 1 < nLeft; j += 2)
        {
            const double w0 = weightAt (tab, idx);
            idx += scale;
            const double w1 = weightAt (tab, idx);
            idx += scale;
            a0 += a (base - j) * w0;
            b0 += b (base - j) * w0;
            a1 += a (base - j - 1) * w1;
            b1 += b (base - j - 1) * w1;
        }
        if (j < nLeft)
        {
            const double w0 = weightAt (tab, idx);
            a0 += a (base - j) * w0;
            b0 += b (base - j) * w0;
        }

        idx = (1.0 - frac) * scale;
        j = 0;
        for (; j + 1 < nRight; j += 2)
        {
            const double w0 = weightAt (tab, idx);
            idx += scale;
            const double w1 = weightAt (tab, idx);
            idx += scale;
            a0 += a (base + 1 + j) * w0;
            b0 += b (base + 1 + j) * w0;
            a1 += a (base + 2 + j) * w1;
            b1 += b (base + 2 + j) * w1;
        }
        if (j < nRight)
        {
            const double w0 = weightAt (tab, idx);
            a0 += a (base + 1 + j) * w0;
            b0 += b (base + 1 + j) * w0;
        }
        outA = static_cast<float> ((a0 + a1) * fc);
        outB = static_cast<float> ((b0 + b1) * fc);
    }

private:
    // Table value at idx (in table entries, 0 <= idx <= top), linear between entries.
    static double weightAt (const double* tab, double idx) noexcept
    {
        const int k = static_cast<int> (idx);
        const double f = idx - static_cast<double> (k);
        return tab[k] + f * (tab[k + 1] - tab[k]);
    }

    static double besselI0 (double x) noexcept
    {
        const double q = 0.25 * x * x;
        double term = 1.0, sum = 1.0;
        for (int k = 1; k < 60; ++k)
        {
            term *= q / (static_cast<double> (k) * static_cast<double> (k));
            sum += term;
            if (term < sum * 1e-18)
                break;
        }
        return sum;
    }

    std::vector<double> table_;
};

} // namespace bd
