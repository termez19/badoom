#include "core/master/master_clip.h"

#include <cstddef>

namespace bd::master {

// master.js:181-191
std::vector<double> up2 (const std::vector<double>& x, const std::vector<double>& c)
{
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t> (x.size()), K = static_cast<std::ptrdiff_t> (c.size());
    std::vector<double> y (static_cast<std::size_t> (2 * n));
    const double* xp = x.data();
    const double* cp = c.data();
    auto edgeOne = [&] (std::ptrdiff_t j) { // master.js:187
        double acc = 0;
        for (std::ptrdiff_t i = 0; i < K; ++i) {
            const std::ptrdiff_t a = j - i, b = j + 1 + i;
            acc += cp[i] * ((a >= 0 ? xp[a] : 0.0) + (b < n ? xp[b] : 0.0));
        }
        return acc;
    };
    for (std::ptrdiff_t j = 0; j < n; ++j)
        y[static_cast<std::size_t> (2 * j)] = xp[j]; // master.js:184
    std::ptrdiff_t j = 0;
    for (; j < n && ! (j - K + 1 >= 0 && j + K < n); ++j)
        y[static_cast<std::size_t> (2 * j + 1)] = 2 * edgeOne (j); // master.js:188
    // master.js:186 fast path, four outputs at a time (four independent sums, each adds in i order)
    for (; j + 3 + K < n && j + 3 - K + 1 >= 0; j += 4) {
        double a0 = 0, a1 = 0, a2 = 0, a3 = 0;
        for (std::ptrdiff_t i = 0; i < K; ++i) {
            const double ci = cp[i];
            a0 += ci * (xp[j - i] + xp[j + 1 + i]);
            a1 += ci * (xp[j + 1 - i] + xp[j + 2 + i]);
            a2 += ci * (xp[j + 2 - i] + xp[j + 3 + i]);
            a3 += ci * (xp[j + 3 - i] + xp[j + 4 + i]);
        }
        y[static_cast<std::size_t> (2 * j + 1)] = 2 * a0;
        y[static_cast<std::size_t> (2 * j + 3)] = 2 * a1;
        y[static_cast<std::size_t> (2 * j + 5)] = 2 * a2;
        y[static_cast<std::size_t> (2 * j + 7)] = 2 * a3;
    }
    for (; j < n; ++j) {
        double acc = 0;
        if (j - K + 1 >= 0 && j + K < n) {
            for (std::ptrdiff_t i = 0; i < K; ++i)
                acc += cp[i] * (xp[j - i] + xp[j + 1 + i]);
        } else {
            acc = edgeOne (j);
        }
        y[static_cast<std::size_t> (2 * j + 1)] = 2 * acc; // master.js:188
    }
    return y;
}

// master.js:192-202
std::vector<double> down2 (const std::vector<double>& y, const std::vector<double>& c)
{
    const std::ptrdiff_t L = static_cast<std::ptrdiff_t> (y.size()), n = L >> 1, K = static_cast<std::ptrdiff_t> (c.size());
    std::vector<double> out (static_cast<std::size_t> (n));
    const double* yp = y.data();
    const double* cp = c.data();
    auto oneAt = [&] (std::ptrdiff_t j) {
        const std::ptrdiff_t m = 2 * j;
        double acc = 0.5 * yp[m]; // master.js:195
        if (m - 2 * K + 1 >= 0 && m + 2 * K - 1 < L) { // master.js:196 fast path
            std::ptrdiff_t o = 1;
            for (std::ptrdiff_t i = 0; i < K; ++i, o += 2)
                acc += cp[i] * (yp[m - o] + yp[m + o]);
        } else { // master.js:197
            std::ptrdiff_t o = 1;
            for (std::ptrdiff_t i = 0; i < K; ++i, o += 2) {
                const std::ptrdiff_t a = m - o, b = m + o;
                acc += cp[i] * ((a >= 0 ? yp[a] : 0.0) + (b < L ? yp[b] : 0.0));
            }
        }
        return acc;
    };
    std::ptrdiff_t j = 0;
    for (; j < n && ! (2 * j - 2 * K + 1 >= 0 && 2 * j + 2 * K - 1 < L); ++j)
        out[static_cast<std::size_t> (j)] = oneAt (j);
    // the fast path, four outputs at a time (four independent sums, each adds in i order)
    for (; j + 3 < n && 2 * (j + 3) + 2 * K - 1 < L; j += 4) {
        const std::ptrdiff_t m = 2 * j;
        double a0 = 0.5 * yp[m], a1 = 0.5 * yp[m + 2], a2 = 0.5 * yp[m + 4], a3 = 0.5 * yp[m + 6];
        std::ptrdiff_t o = 1;
        for (std::ptrdiff_t i = 0; i < K; ++i, o += 2) {
            const double ci = cp[i];
            a0 += ci * (yp[m - o] + yp[m + o]);
            a1 += ci * (yp[m + 2 - o] + yp[m + 2 + o]);
            a2 += ci * (yp[m + 4 - o] + yp[m + 4 + o]);
            a3 += ci * (yp[m + 6 - o] + yp[m + 6 + o]);
        }
        out[static_cast<std::size_t> (j)] = a0;
        out[static_cast<std::size_t> (j + 1)] = a1;
        out[static_cast<std::size_t> (j + 2)] = a2;
        out[static_cast<std::size_t> (j + 3)] = a3;
    }
    for (; j < n; ++j)
        out[static_cast<std::size_t> (j)] = oneAt (j); // master.js:199
    return out;
}

// master.js:203-208
double clipF (double u, double k)
{
    const double a = u < 0 ? -u : u;
    double v;
    if (a <= 1 - k)
        v = a;
    else if (a >= 1 + k)
        v = 1;
    else {
        const double r = 1 + k - a;
        v = 1 - (r * r) / (4 * k);
    }
    return u < 0 ? -v : v;
}

// master.js:209-214
double clipFI (double u, double k)
{
    const double a = u < 0 ? -u : u, e = 1 - k;
    if (a <= e)
        return 0.5 * a * a;
    if (k <= 0)
        return 0.5 + (a - 1);
    if (a < 1 + k) {
        const double r = 1 + k - a;
        return 0.5 * e * e + (a - e) - (8 * k * k * k - r * r * r) / (12 * k);
    }
    return 0.5 * e * e + 2 * k - (2 * k * k) / 3 + (a - 1 - k);
}

namespace
{
constexpr double kAdaaFix = 0.27; // master.js:215 ADAA_FIX
}

// master.js:217-231
std::vector<double> clipRun (const std::vector<double>& x, const double* thrPerSample, double thrScalar, double k)
{
    const std::size_t n = x.size();
    const bool flat = thrPerSample == nullptr;
    std::vector<double> u0 (n);
    for (std::size_t i = 0; i < n; ++i)
        u0[i] = x[i] / (flat ? thrScalar : thrPerSample[i]); // master.js:220
    const std::vector<double> u = up2 (up2 (u0, hb1()), hb2()); // master.js:221
    const std::size_t N = u.size();
    std::vector<double> d (N), Fu (N);
    for (std::size_t i = 0; i < N; ++i)
        Fu[i] = clipFI (u[i], k); // master.js:222
    for (std::size_t i = 0; i + 1 < N; ++i) { // master.js:223
        const double a = u[i], b = u[i + 1], dd = b - a;
        d[i] = dd > 1e-5 || dd < -1e-5 ? (Fu[i + 1] - Fu[i]) / dd : clipF (0.5 * (a + b), k);
    }
    if (N > 0)
        d[N - 1] = clipF (u[N - 1], k); // master.js:224
    std::vector<double> v (N);
    if (N > 0) {
        v[0] = d[0]; // master.js:225
        for (std::size_t i = 1; i < N; ++i)
            v[i] = 0.5 * (d[i - 1] + d[i]);
    }
    std::vector<double> w (N);
    const double A = kAdaaFix; // master.js:226
    if (N > 0) {
        w[0] = v[0]; // master.js:227
        w[N - 1] = v[N - 1];
        for (std::size_t i = 1; i + 1 < N; ++i)
            w[i] = (1 + 2 * A) * v[i] - A * (v[i - 1] + v[i + 1]);
    }
    std::vector<double> y = down2 (down2 (w, hb2()), hb1()); // master.js:228
    for (std::size_t i = 0; i < n; ++i)
        y[i] *= flat ? thrScalar : thrPerSample[i]; // master.js:229
    return y;
}

} // namespace bd::master
