// waveBend (src/core/dsp/waves): phase-distorted sine / triangle, shape reference mockup part2.html:161-172.

#include "core/dsp/waves.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

namespace
{
constexpr double kTwoPi = 6.283185307179586;
constexpr double kTinyDu = 1e-9; // the correction vanishes: the bare waveform

double bare (int kind, double b, double q)
{
    return bd::dsp::waveBend (kind, b, q, kTinyDu);
}

double rmsOf (int kind, double b)
{
    const int n = 200000;
    double s = 0;
    for (int i = 0; i < n; i++)
    {
        const double v = bare (kind, b, (i + 0.5) / n);
        s += v * v;
    }
    return std::sqrt (s / n);
}

// in-place radix-2 FFT
void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const std::complex<double> wl = std::polar (1.0, -kTwoPi / (double) len);
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w = 1;
            for (size_t k = 0; k < len / 2; k++, w *= wl)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

// Hann-windowed spectrum of 131072 samples at fs = 96 kHz. Energy in the bins that are not within 8 Hz of a harmonic
// m * f (m = 1..47) is the fold-over from above Nyquist; in dB against the fundamental (+-3 bins).
double aliasDb (int kind, double b, double f, bool corrected)
{
    const double fs = 96000;
    const size_t n = 131072;
    std::vector<std::complex<double>> a (n);
    double ph = 0;
    const double du = f / fs;
    for (size_t i = 0; i < n; i++)
    {
        const double w = 0.5 - 0.5 * std::cos (kTwoPi * (double) i / (double) n);
        a[i] = w * bd::dsp::waveBend (kind, b, ph, corrected ? du : kTinyDu);
        ph += du;
        if (ph >= 1)
            ph -= 1;
    }
    fft (a);
    const double binHz = fs / (double) n;
    double fund = 0, alias = 0;
    for (size_t k = 5; k < n / 2; k++)
    {
        const double hz = (double) k * binHz, e = std::norm (a[k]);
        const double m = std::round (hz / f);
        if (m >= 1 && m <= 47 && std::fabs (hz - m * f) < 8)
        {
            if (m == 1 && std::fabs (hz - f) < 3 * binHz)
                fund += e;
            continue;
        }
        alias += e;
    }
    return 10 * std::log10 (alias / fund);
}
} // namespace

TEST_CASE ("wave_bend_crest_at_quarter_plus", "[wave_bend]")
{
    for (int kind = 0; kind < 2; kind++)
        for (double b : { -0.9, -0.5, -0.2, 0.2, 0.5, 0.9 })
        {
            double best = -9, at = 0;
            const int n = 100000;
            for (int i = 0; i < n; i++)
            {
                const double q = (double) i / n, v = bare (kind, b, q);
                if (v > best)
                    best = v, at = q;
            }
            INFO ("kind " << kind << " bend " << b);
            REQUIRE (std::fabs (at - (0.25 + 0.25 * b)) < 1e-3);
            REQUIRE (std::fabs (best - 1) < 1e-3);
        }
}

TEST_CASE ("wave_bend_zero_crossing_fixed", "[wave_bend]")
{
    for (int kind = 0; kind < 2; kind++)
        for (double b : { -0.9, -0.4, 0.4, 0.9 })
        {
            INFO ("kind " << kind << " bend " << b);
            REQUIRE (std::fabs (bare (kind, b, 0.0)) < 1e-6);
            REQUIRE (bare (kind, b, 1e-4) > 0);
            REQUIRE (bare (kind, b, 1 - 1e-4) < 0);
            // phase wraps: u and u + 1 give the same sample
            REQUIRE (std::fabs (bare (kind, b, 0.3) - bare (kind, b, 1.3)) < 1e-9);
        }
}

TEST_CASE ("wave_bend_tiny_bend_is_sine", "[wave_bend]")
{
    double worst = 0;
    for (int i = 0; i < 4000; i++)
    {
        const double q = (double) i / 4000;
        worst = std::fmax (worst, std::fabs (bd::dsp::waveBend (0, 0.0001, q, kTinyDu) - std::sin (kTwoPi * q)));
    }
    INFO ("worst " << worst);
    REQUIRE (worst < 1e-3);
}

TEST_CASE ("wave_bend_rms_does_not_follow_bend", "[wave_bend]")
{
    // a warped half-wave spends the same energy as the plain one: the pure triangle keeps 1/sqrt3 at any bend, the
    // sine (m = |b|^3 small) keeps 1/sqrt2
    for (double b : { -0.9, -0.5, 0.0001, 0.5, 0.9 })
    {
        INFO ("bend " << b);
        REQUIRE (std::fabs (rmsOf (1, b) / (1 / std::sqrt (3.0)) - 1) < 0.003);
    }
    for (double b : { -0.3, -0.1, 0.0001, 0.1, 0.3 })
    {
        INFO ("bend " << b);
        REQUIRE (std::fabs (rmsOf (0, b) / (1 / std::sqrt (2.0)) - 1) < 0.015);
    }
}

TEST_CASE ("wave_bend_alias_below_minus_50_db", "[wave_bend]")
{
    // f = 1000 Hz at fs = 96 kHz has 96 samples per period: every harmonic past Nyquist is reflected exactly onto another
    // harmonic, so no spectrum can tell it from the real one. The frequency is nudged to 1001.3 Hz: reflected harmonics
    // then fall between the real ones (the nearest ones 120 Hz away or more). Method: Hann FFT of 1.36 s, energy
    // outside +-8 Hz of the harmonics 1..47 against the fundamental.
    for (int kind = 0; kind < 2; kind++)
    {
        const double fixed = aliasDb (kind, 0.9, 1001.3, true), naive = aliasDb (kind, 0.9, 1001.3, false);
        std::printf ("wave_bend alias kind %d bend 0.9 f 1001.3: corrected %.1f dB, naive %.1f dB\n", kind, fixed, naive);
        INFO ("kind " << kind << " corrected " << fixed << " dB, naive " << naive << " dB");
        REQUIRE (fixed < -50);
        REQUIRE (fixed < naive - 5);
    }
}
