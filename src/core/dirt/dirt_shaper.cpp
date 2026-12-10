#include "core/dirt/dirt_shaper.h"

#include <array>
#include <cstdio>
#include <unordered_map>

#include "core/dirt/dirt_filters.h"
#include "core/jsmath.h"

namespace bd::dirt {

// dirt.js:31
double clipK(double u, double k) noexcept {
    const double a = std::fabs(u);
    if (a <= 1 - k) return u;
    if (a >= 1 + k) return u < 0 ? -1 : 1;
    const double r = 1 + k - a, v = 1 - (r * r) / (4 * k);
    return u < 0 ? -v : v;
}

// dirt.js:33
double softS(double u) noexcept {
    const double a = std::fabs(u);
    return u / jsm::pow(1 + jsm::pow(a, 2.5), 0.4);
}

// dirt.js:35
double foldS(double u) noexcept {
    const double a = std::fabs(u);
    if (a >= 3) return u < 0 ? 1 : -1;
    return jsm::sin(1.5707963267948966 * u);
}

double curve(const CharacterDef& ch, double u, double G) noexcept {
    switch (ch.curve) {
        case CurveKind::Soft: return softS(u);             // dirt.js:47
        case CurveKind::ClipK: return clipK(u, ch.curveK);  // dirt.js:50,53,59
        case CurveKind::Fold: return foldS(u);             // dirt.js:56
        case CurveKind::Damn:                              // dirt.js:64
            return u >= 0 ? clipK((1 + 0.8 * smooth((G - 1) / 3)) * u, 0.05)
                          : -(0.6 * foldS(2.6 * jsm::tanh((-1.2 * u) / jsm::pow(G, 0.7))) + 0.4 * clipK(-u, 0.1));
    }
    return u;
}

std::string toFixed3(double x) {
    char buf[64];
    const double s = x * 16;  // exact for the values used here (x < 2^48)
    if (s == std::floor(s) && std::fmod(s, 2.0) == 1.0) {
        // x = odd / 16 is the only kind of exact tie at 3 decimals; JS takes the larger n, printf rounds to even
        const double n = x * 1000 + 0.5;  // exact: x * 1000 = odd * 62.5
        const long long ni = static_cast<long long>(n);
        std::snprintf(buf, sizeof buf, "%lld.%03lld", ni / 1000, ni % 1000);
        return buf;
    }
    std::snprintf(buf, sizeof buf, "%.3f", x);  // correctly rounded from the exact binary value
    return buf;
}

std::shared_ptr<const ShaperTable> shaperTable(const CharacterDef& ch, double rect, double G) {
    thread_local std::unordered_map<std::string, std::shared_ptr<const ShaperTable>> cache;  // dirt.js:180
    std::string key = std::string(ch.id) + '|' + toFixed3(rect);
    if (ch.usesDrive) key += '|' + toFixed3(G);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const CharacterDef* c = &ch;
    std::shared_ptr<const ShaperTable> t;
    if (rect > 0) {
        t = std::make_shared<const ShaperTable>(makeTable([c, G, rect](double u) {
            const double v = curve(*c, u, G);
            return u < 0 ? v * (1 - rect) - 0.85 * rect * v : v;  // dirt.js:184
        }));
    } else {
        t = std::make_shared<const ShaperTable>(makeTable([c, G](double u) { return curve(*c, u, G); }));
    }
    if (cache.size() > 24) cache.clear();  // dirt.js:185
    cache.emplace(std::move(key), t);
    return t;
}

const ShaperTable& ceilTable() {
    static const ShaperTable t = makeTable([](double u) { return clipK(u, 0.04); });
    return t;
}

// dirt.js:190-193
double hash01(int64_t i, int64_t seed) noexcept {
    const uint32_t ii = static_cast<uint32_t>(i), ss = static_cast<uint32_t>(seed);  // ToInt32 of an integer
    uint32_t h = (ii ^ (ss * 0x9E3779B1u)) * 0x85EBCA6Bu;
    h ^= h >> 13;
    h = h * 0xC2B2AE35u;
    h ^= h >> 16;
    return static_cast<double>(h) / 4294967296.0;
}

namespace {

// dirt.js:196-197 TPK: three 16-tap Kaiser(8) fractional-delay probes at phases 0.25, 0.5, 0.75.
struct Tpk {
    double h[3][16];
};
const Tpk& tpk() {
    static const Tpk t = [] {
        auto i0 = [](double x) {
            double s = 1, tt = 1;
            for (int k = 1; k < 30; ++k) {
                tt *= (x / (2 * k)) * (x / (2 * k));
                s += tt;
            }
            return s;
        };
        Tpk r{};
        const double phs[3] = {0.25, 0.5, 0.75};
        for (int p = 0; p < 3; ++p)
            for (int k = 0; k < 16; ++k) {
                const double t = k - 7 - phs[p], q = t / 8.5;
                r.h[p][k] = (jsm::sin(kPi * t) / (kPi * t)) * (i0(8 * jsm::sqrt(jsMax(0, 1 - q * q))) / i0(8));
            }
        return r;
    }();
    return t;
}

}  // namespace

// dirt.js:198-213
bool tpGuard(double* o, std::size_t NN, double lim) noexcept {
    const Tpk& T = tpk();
    const long N = static_cast<long>(NN);
    bool any = false;
    const double thr = 0.6 * lim, bend = 0.004 * lim;
    const long R = 32;
    for (long i = 8; i < N - 9; ++i) {
        const double a0 = o[i] < 0 ? -o[i] : o[i], a1 = o[i + 1] < 0 ? -o[i + 1] : o[i + 1];
        if (a0 < thr && a1 < thr) continue;
        const double c0 = o[i - 1] - 2 * o[i] + o[i + 1], c1 = o[i] - 2 * o[i + 1] + o[i + 2];
        if (c0 < bend && c0 > -bend && c1 < bend && c1 > -bend) continue;
        double mx = a0 > a1 ? a0 : a1;
        for (int p = 0; p < 3; ++p) {
            const double* h = T.h[p];
            double acc = 0;
            for (int k = 0; k < 16; ++k) acc += h[k] * o[i - 7 + k];
            if (acc < 0) acc = -acc;
            if (acc > mx) mx = acc;
        }
        if (mx > lim) {  // dip, widest where it is needed; later samples see the already lowered wave
            const double r = lim / mx;
            any = true;
            for (long j = -R; j <= R + 1; ++j) {
                const long q = i + j;
                if (q < 0 || q >= N) continue;
                const long dist = j <= 0 ? -j : j - 1;
                o[q] *= 1 - (1 - r) * (dist <= 1 ? 1 : 0.5 + 0.5 * jsm::cos((kPi * (dist - 1)) / (R - 1)));
            }
        }
    }
    return any;
}

}  // namespace bd::dirt
