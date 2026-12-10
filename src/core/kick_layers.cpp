#include "core/kick_layers.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/biquad.h"
#include "core/dsp/grain.h"
#include "core/dsp/noise.h"
#include "core/dsp/svf.h"
#include "core/jsmath.h"

namespace bd {

namespace {

constexpr double kSR = 48000.0;  // kick.js:16
constexpr double kPi = 3.141592653589793;  // Math.PI

dsp::SvfMode svfMode(NoiseType t) {
    switch (t) {
        case NoiseType::Lp: return dsp::SvfMode::lp;
        case NoiseType::Bp: return dsp::SvfMode::bp;
        case NoiseType::Hp: return dsp::SvfMode::hp;
    }
    return dsp::SvfMode::bp;
}

}  // namespace

// kick.js:449-458
std::vector<double> renderNoise(const KickParams::Noise& nz, int n) {
    if (!(nz.level > 0) || n < 1) return {};
    std::vector<double> env(static_cast<std::size_t>(n)), f(static_cast<std::size_t>(n));
    const int last = dsp::grainEnv(env.data(), n, 0, nz.attack, nz.decay, nz.hold);
    dsp::Noise rnd = dsp::seededNoise(u32(static_cast<double>(nz.seed)));
    dsp::Svf flt(svfMode(nz.type), kSR);
    const double swN = (nz.sweep / 1000) * kSR, lr = jsm::log(nz.freqEnd / nz.freq);
    for (int i = 0; i <= last; ++i) {
        if ((i & 15) == 0) {
            const double x = swN > 0 ? std::min(1.0, i / swN) : 1.0;
            flt.set(nz.freq * jsm::exp(lr * x), nz.q);
        }
        f[static_cast<std::size_t>(i)] = flt.run(rnd.next());
    }
    dsp::normGrain(f.data(), n, env.data(), last, 0.5 * nz.level);
    return f;
}

// PLAN v3.1 C8 (mockup part2.html:127-136, noiseBurst with envA)
std::vector<double> renderNoiseNote(const KickParams::Noise& nz, const double* env, int n) {
    if (!(nz.level > 0) || n < 1) return {};
    // the calibration: the RMS of the filter at the start frequency on a fixed noise, after it settles (part2.html:129)
    double s = 0;
    {
        dsp::Noise cal = dsp::makeNoise(99u);
        dsp::Svf c(svfMode(nz.type), kSR);
        c.set(nz.freq, nz.q);
        for (int i = 0; i < 6000; ++i) {
            const double y = c.run(cal.next());
            if (i >= 1000) s += y * y;
        }
    }
    const double g = 0.5 * nz.level / std::max(std::sqrt(s / 5000), 0.01);  // at most 100x (the mockup: min(30, 0.3 / rms))
    std::vector<double> f(static_cast<std::size_t>(n));
    dsp::Noise rnd = dsp::seededNoise(u32(static_cast<double>(nz.seed)));
    dsp::Svf flt(svfMode(nz.type), kSR);
    const double swN = (nz.sweep / 1000) * kSR, lr = jsm::log(nz.freqEnd / nz.freq);
    for (int i = 0; i < n; ++i) {
        if ((i & 15) == 0) {
            const double x = swN > 0 ? std::min(1.0, i / swN) : 1.0;
            flt.set(nz.freq * jsm::exp(lr * x), nz.q);
        }
        f[static_cast<std::size_t>(i)] = flt.run(rnd.next()) * env[i] * g;
    }
    return f;
}

// kick.js:460-476
std::vector<double> renderRumble(const KickParams::Rumble& ru, int n, double finalF) {
    if (!(ru.level > 0) || n < 1) return {};
    const double c = ru.tone * finalF, lo = c / jsm::pow(2, ru.width / 2), hi = c * jsm::pow(2, ru.width / 2);
    std::vector<double> env(static_cast<std::size_t>(n)), f(static_cast<std::size_t>(n));
    const int last = dsp::grainEnv(env.data(), n, ru.delay, ru.attack, ru.decay, ru.hold);
    dsp::Noise rnd = dsp::seededNoise(u32(static_cast<double>(ru.seed) + 7919));
    dsp::Svf h(dsp::SvfMode::hp, kSR), l(dsp::SvfMode::lp, kSR);
    h.set(std::max(10.0, lo), 0.707);
    l.set(hi, 0.707);
    // pre-roll so the filters are settled when the envelope opens
    const long long pre = static_cast<long long>(jsRound(kSR / std::max(10.0, lo)));
    int start = 0;  // Math.max(0, env.findIndex((v) => v > 0))
    for (int i = 0; i < n; ++i)
        if (env[static_cast<std::size_t>(i)] > 0) { start = i; break; }
    for (long long i = 0; i < pre; ++i) l.run(h.run(rnd.next()));
    for (int i = start; i <= last; ++i) f[static_cast<std::size_t>(i)] = l.run(h.run(rnd.next()));
    dsp::normGrain(f.data(), n, env.data(), last, 1);
    if (ru.drive > 0) {
        const double a = 0.35 * jsm::pow(10, (ru.drive * 30) / 20), na = jsm::tanh(a);
        for (int i = 0; i <= last; ++i) {
            double& v = f[static_cast<std::size_t>(i)];
            v = jsm::tanh(a * v) / na;
        }
    }
    for (int i = 0; i <= last; ++i) f[static_cast<std::size_t>(i)] *= 0.5 * ru.level;
    return f;
}

void layerFades(double* x, int n, int fadeN, bool fadeOut) {
    if (n < 1 || fadeN < 1) return;
    const int m = std::min(fadeN, n);
    for (int i = 0; i < m; ++i) {
        const double g = 0.5 - 0.5 * jsm::cos((kPi * i) / fadeN);
        x[i] *= g;
        if (fadeOut) x[n - 1 - i] *= g;
    }
}

void noiseLaneFades(std::vector<double>& x, const KickParams::Noise& nz, int lenS) {
    // the short noise with an attack of 0.5 ms or more already starts on its own half cosine of that length (dsp::grainEnv):
    // nothing to add, and the plugin sounds made before keep their bits
    if (!nz.whole && nz.attack >= 0.5) return;
    const int n = std::min(static_cast<int>(x.size()), lenS);
    int end = n;
    while (end > 0 && x[static_cast<std::size_t>(end - 1)] == 0) --end;
    layerFades(x.data(), end, static_cast<int>(jsRound(0.0005 * kSR)), end < n);
}

// kick.js:478-490
void eqRun48(const KickParams::Eq& e, double* x, std::size_t n) {
    using dsp::BiquadType;
    if (std::abs(e.low.g) > 0.01) dsp::bqRun(dsp::biquad(BiquadType::lowshelf, e.low.f, kSR, 0.707, e.low.g), x, n);
    if (std::abs(e.bell.g) > 0.01) dsp::bqRun(dsp::biquad(BiquadType::peak, e.bell.f, kSR, e.bell.q, e.bell.g), x, n);
    if (std::abs(e.high.g) > 0.01)
        dsp::bqRun(dsp::biquad(BiquadType::highshelf, std::min(e.high.f, kSR * 0.45), kSR, 0.707, e.high.g), x, n);
}

}  // namespace bd
