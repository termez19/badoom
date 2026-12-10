#include "core/kick_render.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/dsp/biquad.h"
#include "core/dsp/curves.h"
#include "core/dsp/kaiser.h"
#include "core/dsp/limiter.h"
#include "core/dsp/noise.h"
#include "core/dsp/waves.h"
#include "core/jsmath.h"
#include "core/kick_layers.h"

namespace bd {

namespace {

constexpr double kSR = 48000.0;                  // kick.js:16
constexpr double kPi = 3.141592653589793;        // Math.PI
constexpr double kTwoPi = kPi * 2;               // kick.js:17

int waveIndex(Wave w) {
    switch (w) {
        case Wave::Sine: return 0;
        case Wave::Triangle: return 1;
        case Wave::Saw: return 2;
        case Wave::Square: return 3;
    }
    return 0;
}

// curveWalker input arrays (kick.js:236): time in seconds, value (ln() for the log-domain pitch curve), curvature.
struct CurveData {
    std::vector<double> T, V, C;
    CurveData(const std::vector<Dot>& pts, bool logDomain) {
        for (const Dot& q : pts) {
            T.push_back(q.t / 1000);
            V.push_back(logDomain ? jsm::log(q.v) : q.v);
            C.push_back(q.c);
        }
    }
    dsp::CurveWalker walker(bool logDomain, double fs) const {
        return dsp::CurveWalker(T.data(), V.data(), C.data(), static_cast<int>(T.size()), logDomain, fs);
    }
};

// kick.js:331-340 dsp::decimate with the same sums: every output is h[k] * x[c - k] added in k order from 0, as in the
// header. The outputs whose window lies inside x are taken four at a time (four independent sums, so the adds of one output
// do not wait on each other); the edge outputs use the loop of the header. Bit for bit dsp::decimate (-ffp-contract=off).
std::vector<double> decimateFast(const double* x, std::size_t L, int os, std::size_t outLen) {
    if (os == 1) return dsp::decimate(x, L, os, outLen);
    const std::vector<double>& hv = dsp::decimFir(os);
    const double* h = hv.data();
    const long long N = static_cast<long long>(hv.size()), D = (N - 1) / 2, Li = static_cast<long long>(L), o = os;
    std::vector<double> y(outLen);
    auto one = [&](std::size_t m) {
        const long long c = static_cast<long long>(m) * o + D;
        double acc = 0;
        const long long k0 = std::max<long long>(0, c - (Li - 1)), k1 = std::min<long long>(N - 1, c);
        for (long long k = k0; k <= k1; ++k) acc += h[k] * x[c - k];
        y[m] = acc;
    };
    // inner outputs: c - (N - 1) >= 0 and c <= Li - 1, c = m os + D
    const long long mLo = (N - 1 - D + o - 1) / o;
    const long long mHi = std::min<long long>(static_cast<long long>(outLen), Li - 1 - D >= 0 ? (Li - 1 - D) / o + 1 : 0);
    std::size_t m = 0;
    for (; static_cast<long long>(m) < std::min<long long>(mLo, static_cast<long long>(outLen)); ++m) one(m);
    for (; static_cast<long long>(m) + 8 <= mHi; m += 8) {
        const double* x0 = x + static_cast<long long>(m) * o + D;
        const double *x1 = x0 + o, *x2 = x1 + o, *x3 = x2 + o, *x4 = x3 + o, *x5 = x4 + o, *x6 = x5 + o, *x7 = x6 + o;
        double a0 = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0, a6 = 0, a7 = 0;
        for (long long k = 0; k < N; ++k) {
            const double hk = h[k];
            a0 += hk * x0[-k];
            a1 += hk * x1[-k];
            a2 += hk * x2[-k];
            a3 += hk * x3[-k];
            a4 += hk * x4[-k];
            a5 += hk * x5[-k];
            a6 += hk * x6[-k];
            a7 += hk * x7[-k];
        }
        y[m] = a0;
        y[m + 1] = a1;
        y[m + 2] = a2;
        y[m + 3] = a3;
        y[m + 4] = a4;
        y[m + 5] = a5;
        y[m + 6] = a6;
        y[m + 7] = a7;
    }
    for (; static_cast<long long>(m) + 4 <= mHi; m += 4) {
        const double* x0 = x + static_cast<long long>(m) * o + D;
        const double *x1 = x0 + o, *x2 = x1 + o, *x3 = x2 + o;
        double a0 = 0, a1 = 0, a2 = 0, a3 = 0;
        for (long long k = 0; k < N; ++k) {
            const double hk = h[k];
            a0 += hk * x0[-k];
            a1 += hk * x1[-k];
            a2 += hk * x2[-k];
            a3 += hk * x3[-k];
        }
        y[m] = a0;
        y[m + 1] = a1;
        y[m + 2] = a2;
        y[m + 3] = a3;
    }
    for (; m < outLen; ++m) one(m);
    return y;
}

// The sizes and the pitch of one render (kick.js:544-549).
struct Geo {
    int os = 4, lenS = 1;
    double fs = kSR, ratio = 1, finalF = 0;
    std::size_t N = 0;
};

Geo geoOf(const KickParams& p, const RenderOpts& opts) {
    Geo g;
    g.os = opts.oversample == 1 || opts.oversample == 2 ? opts.oversample : 4;
    g.fs = kSR * g.os;
    const double maxMs = opts.maxMs != 0 && !std::isnan(opts.maxMs) ? opts.maxMs : std::numeric_limits<double>::infinity();
    g.lenS = static_cast<int>(std::max(1.0, jsRound((std::min(p.length, maxMs) / 1000) * kSR)));
    g.N = static_cast<std::size_t>(g.lenS) * static_cast<std::size_t>(g.os);
    const auto& b = p.body;
    dsp::TuneInfo tune;
    tune.lastF = b.pitch.back().v;
    tune.noteMode = b.tune.mode == TuneMode::Note;
    tune.note = b.tune.note;
    tune.hasRoot = b.tune.root.has_value();
    tune.root = b.tune.root ? *b.tune.root : 0.0;
    tune.keytrack = b.tune.keytrack;
    g.ratio = dsp::pitchRatio(tune, opts.midi.has_value(), opts.midi ? *opts.midi : 0.0);
    g.finalF = b.pitch.back().v * g.ratio;
    return g;
}

// What the oscillator pass hands to the rest of the render.
struct Osc {
    std::vector<double> pre;    // the oversampled body at the level lvl
    std::vector<double> pre2;   // the same body at the level lvl2 (only when asked for)
    std::vector<double> sub;    // the oversampled sub (empty = off)
    std::vector<double> amp48;  // the body amp at 48 kHz for the noise of the whole note (empty = off)
    KickRender out;             // freq and amp filled
};

// kick.js:549-594: the body (and the sub) at the oversample. lvl is the body level (0 when the body is muted). two: the body
// is also written at the level lvl2 into pre2: the same oscillator, so one pass gives the bodies of two renders that differ
// only in their mutes (renderBodyAndSub). Each output is the arithmetic of the one-render loop, op for op.
Osc oscPass(const KickParams& p, const Geo& g, double lvl, bool subOn, bool noiseNote, bool two, double lvl2) {
    const auto& b = p.body;
    const int os = g.os, lenS = g.lenS;
    const double fs = g.fs, ratio = g.ratio, finalF = g.finalF;
    const std::size_t N = g.N;

    const CurveData pitchData(b.pitch, true), ampData(b.amp, false);
    dsp::CurveWalker pitchNext = pitchData.walker(true, fs), ampNext = ampData.walker(false, fs);

    Osc r;
    r.pre.assign(N, 0.0);
    if (two) r.pre2.assign(N, 0.0);
    KickRender& out = r.out;
    out.freq.assign(static_cast<std::size_t>(lenS), 0.0f);
    out.amp.assign(static_cast<std::size_t>(lenS), 0.0f);
    std::vector<double>& sub = r.sub;
    if (subOn) sub.assign(N, 0.0);
    // the noise of the whole note (PLAN v3.1 C8) follows the body amp: a (not times the body level) at 48 kHz
    std::vector<double>& amp48 = r.amp48;
    if (noiseNote) amp48.assign(static_cast<std::size_t>(lenS), 0.0);
    double* const pre = r.pre.data();
    double* const pre2 = two ? r.pre2.data() : nullptr;

    // the bend (PLAN v3.1 C7): a sine or a triangle only; |bend| >= 0.99 plays the Saw (bend > 0 the rising ramp: the Saw
    // with the sign flipped), else dsp::waveBend. bend 0: waveId, wGain and the samples are the old ones bit for bit.
    const int baseId = waveIndex(b.wave);
    const double bend = baseId == 0 || baseId == 1 ? b.bend : 0;
    const bool bendSaw = std::abs(bend) >= 0.99, bent = bend != 0 && !bendSaw;

    // kick.js:549-563
    double ph = ((b.phase + (b.invert ? 180 : 0)) * kPi) / 180;
    const int waveId = bendSaw ? 2 : baseId;
    const double wGain = dsp::WAVE_GAIN[waveId] * (b.invert ? -1 : 1) * (bendSaw && bend > 0 ? -1 : 1);
    // a bent sine is inverted by its sign, not by the half period in ph (the bent wave is not odd under a half period shift)
    const double bendU0 = bent && waveId == 0 && b.invert ? 0.5 : 0, bendSign = bendU0 != 0 ? -1 : 1;
    double sph = ph;  // sub phase: sine convention, locked to the body start
    if (waveId == 1 || waveId == 3) ph = (b.phase * kPi) / 180;
    else if (waveId == 2) ph = 1.5 * kPi - (2 * b.phase * kPi) / 180;
    const bool subFollow = p.sub.follow, subBodyAmp = p.sub.amp == SubAmp::Body;
    const double subMul = jsm::pow(2, p.sub.octave);
    const bool subOwn = subOn && (waveId != 0 || p.sub.octave != 0 || bent);  // the sub is a pure sine under a bent body too
    const double shK = b.shape > 0 ? 0.05 + 10 * jsm::pow(b.shape, 1.5) : 0, shN = shK != 0 ? jsm::tanh(shK) : 1;
    const double fadeMs = b.phase != 0 && b.phase != 90 ? std::max(1.0, b.fadeIn) : b.fadeIn;
    const double fadeN = jsRound((fadeMs / 1000) * fs);
    const double nyq = fs * 0.45;
    const double subAtt = jsRound(0.004 * fs), subDecK = -3 / ((p.sub.decay / 1000) * fs);
    long long subStart = -1;
    double aS = p.body.amp[0].v;
    const double aK = 1 - jsm::exp(-1 / (0.00015 * fs));

    // kick.js:566-594
    for (std::size_t i = 0; i < N; ++i) {
        const double fRaw = pitchNext.next() * ratio;
        const double f = fRaw < nyq ? fRaw : nyq;  // Math.min
        aS += (ampNext.next() - aS) * aK;
        const double a = aS;
        const double s = bent ? bendSign * dsp::waveBend(waveId, bend, ph * dsp::INV_TWO_PI - bendU0, f / fs)
                              : dsp::waveSample(waveId, ph, f, fs);
        double w = shK != 0 ? jsm::tanh(shK * s) / shN : s;
        if (waveId != 0) w *= wGain;
        double v = w * (a * lvl), v2 = two ? w * (a * lvl2) : 0;  // v *= a * lvl
        double fadeG = 1;
        const double di = static_cast<double>(i);
        if (di < fadeN) {
            fadeG = 0.5 - 0.5 * jsm::cos((kPi * di) / fadeN);
            v *= fadeG;
            v2 *= fadeG;
        }
        pre[i] = v;
        if (two) pre2[i] = v2;
        if (subOn) {
            const double ss = subOwn ? jsm::sin(sph) : s;  // sub is always a pure sine
            if (subFollow) {
                sub[i] = ss * (subBodyAmp ? a : jsm::pow(10, di * subDecK)) * fadeG * p.sub.level;
            } else {
                if (subStart < 0 && f <= finalF * 1.5) subStart = static_cast<long long>(i);
                if (subStart >= 0) {
                    const double k = di - static_cast<double>(subStart);
                    const double env = (k < subAtt ? 0.5 - 0.5 * jsm::cos((kPi * k) / subAtt) : 1) *
                                       jsm::pow(10, std::max(0.0, k - subAtt) * subDecK);
                    sub[i] = ss * env * p.sub.level;
                }
            }
            if (subOwn) {
                sph += (kTwoPi * f * subMul) / fs;
                if (sph > kTwoPi) sph -= kTwoPi;
            }
        }
        if (i % static_cast<std::size_t>(os) == 0) {
            out.freq[i / static_cast<std::size_t>(os)] = static_cast<float>(f);
            out.amp[i / static_cast<std::size_t>(os)] = static_cast<float>(a * b.level);
            if (noiseNote) amp48[i / static_cast<std::size_t>(os)] = a;
        }
        ph += (kTwoPi * f) / fs;
        if (ph > kTwoPi) ph -= kTwoPi;
    }
    return r;
}

// kick.js:596-660: the rest of the render after the oscillator pass. pre (the oversampled body) is changed in place; sub: the
// oversampled sub (nullptr = off); amp48: the amp of the noise of the whole note (nullptr = that noise is off); out: the pass's
// freq and amp.
KickRender tail(const KickParams& p, const RenderOpts& opts, const Geo& g, std::vector<double>& pre, const std::vector<double>* sub,
                const std::vector<double>* amp48, KickRender out) {
    using dsp::BiquadType;
    const int os = g.os, lenS = g.lenS;
    const double fs = g.fs, finalF = g.finalF;
    const std::size_t N = g.N;
    const auto& mute = opts.mute;
    const bool subOn = sub != nullptr, noiseNote = amp48 != nullptr;

    // synth click, goes through the drive (kick.js:596-614)
    const auto& c = p.click;
    int clickEnd = 0;
    if (c.source == ClickSource::Synth && c.level > 0 && !mute.click) {
        const auto& s = c.synth;
        const double offD = jsRound((c.offset / 1000) * fs), decN = (s.decay / 1000) * fs;
        const double lenD = std::min(static_cast<double>(N) - offD, std::ceil(decN * 1.4));
        if (lenD > 0) {
            const std::size_t len = static_cast<std::size_t>(lenD);
            const long long off = static_cast<long long>(offD);
            std::vector<double> nz(len), ck(len);
            dsp::Noise rnd = dsp::makeNoise(0x9e3779b9u);
            for (std::size_t i = 0; i < len; ++i) nz[i] = rnd.next();
            dsp::bqRun(dsp::biquad(BiquadType::bp, s.tone, fs, 0.9), nz.data(), len);
            for (std::size_t i = 0; i < len; ++i) {
                const double di = static_cast<double>(i);
                const double env = jsm::pow(10, (-3 * di) / decN);
                ck[i] = (s.noise * 2.2 * nz[i] + s.blip * jsm::sin((kTwoPi * s.pitch * di) / fs)) * env * c.level;
            }
            if (c.hp > 25) dsp::bqRun(dsp::biquad(BiquadType::hp, c.hp, fs, 0.707), ck.data(), len);
            if (c.lp < 19000) dsp::bqRun(dsp::biquad(BiquadType::lp, c.lp, fs, 0.707), ck.data(), len);  // plugin path only
            // the plugin path: the tick starts on a step of its noise, so 0.5 ms in at its offset and 0.5 ms out when it stops
            // before the sound (owner: no click at any end); the page path keeps the old tick bit for bit
            if (p.mixed)
                layerFades(ck.data(), static_cast<int>(len), static_cast<int>(std::max(1.0, jsRound(0.0005 * fs))),
                           offD + lenD < static_cast<double>(N));
            for (std::size_t i = 0; i < len; ++i) {
                const long long idx = off + static_cast<long long>(i);
                if (idx >= 0) pre[static_cast<std::size_t>(idx)] += ck[i];
            }
            clickEnd = static_cast<int>(std::ceil((offD + lenD) / os));
        }
    }

    // drive, oversampled (kick.js:616-629)
    const auto& d = p.drive;
    if (d.amount > 0 && d.mix > 0 && !opts.noDrive) {
        const double g = jsm::pow(10, (d.amount * 36) / 20), mix = d.mix, dry = 1 - mix;
        if (d.character == DriveCharacter::Soft) {
            const double n = jsm::tanh(g);
            for (std::size_t i = 0; i < N; ++i) pre[i] = mix * (jsm::tanh(g * pre[i]) / n) + dry * pre[i];
        } else if (d.character == DriveCharacter::Hard) {
            for (std::size_t i = 0; i < N; ++i) {
                const double u = g * pre[i];
                pre[i] = mix * (u > 1 ? 1 : u < -1 ? -1 : u) + dry * pre[i];
            }
        } else {
            const double bias = 0.45, tb = jsm::tanh(bias), n = jsm::tanh(g + bias) - tb;
            for (std::size_t i = 0; i < N; ++i) pre[i] = mix * ((jsm::tanh(g * pre[i] + bias) - tb) / n) + dry * pre[i];
            dsp::bqRun(dsp::biquad(BiquadType::hp, 8, fs, 0.6), pre.data(), N);
        }
    }
    if (subOn)
        for (std::size_t i = 0; i < N; ++i) pre[i] += (*sub)[i];

    // EQ at fs (kick.js:631-635)
    const auto& e = p.eq;
    if (std::abs(e.low.g) > 0.01) dsp::bqRun(dsp::biquad(BiquadType::lowshelf, e.low.f, fs, 0.707, e.low.g), pre.data(), N);
    if (std::abs(e.bell.g) > 0.01) dsp::bqRun(dsp::biquad(BiquadType::peak, e.bell.f, fs, e.bell.q, e.bell.g), pre.data(), N);
    if (std::abs(e.high.g) > 0.01) dsp::bqRun(dsp::biquad(BiquadType::highshelf, e.high.f, fs, 0.707, e.high.g), pre.data(), N);
    std::vector<double> y = decimateFast(pre.data(), N, os, static_cast<std::size_t>(lenS));

    // noise + rumble at 48 kHz, same EQ at 48 kHz, added after decimation (kick.js:639-642)
    std::vector<double> gN, gR;
    if (noiseNote) gN = renderNoiseNote(p.noise, amp48->data(), lenS);
    else if (!mute.noise && !p.noise.whole) gN = renderNoise(p.noise, lenS);
    // the plugin path: an attack of 0 starts on a step (wave_view.cpp stemsOf does the same to the noise stem)
    if (p.mixed) noiseLaneFades(gN, p.noise, lenS);
    if (!mute.rumble) gR = renderRumble(p.rumble, lenS, finalF);
    if (!gN.empty() || !gR.empty()) {
        std::vector<double>& g = !gN.empty() ? gN : gR;
        if (!gN.empty() && !gR.empty())
            for (int i = 0; i < lenS; ++i) g[static_cast<std::size_t>(i)] += gR[static_cast<std::size_t>(i)];
        eqRun48(e, g.data(), g.size());
        for (int i = 0; i < lenS; ++i) y[static_cast<std::size_t>(i)] += g[static_cast<std::size_t>(i)];
    }

    // captured click, post EQ (a finished sound), before the out gain (kick.js:643-652)
    if (c.source == ClickSource::Captured && c.level > 0 && !mute.click && c.captured) {
        const std::vector<float>& cap = c.captured->pcm;
        const int off = static_cast<int>(jsRound((c.offset / 1000) * kSR));  // kick.js:645
        const int n = std::min(static_cast<int>(cap.size()), lenS - off);
        std::vector<double> hp;
        if (c.hp > 25) {  // kick.js:647: HP biquad over a double copy of the whole sample
            hp.assign(cap.begin(), cap.end());
            dsp::bqRun(dsp::biquad(BiquadType::hp, c.hp, kSR, 0.707), hp.data(), hp.size());
        }
        for (int i = 0; i < n; ++i) {  // kick.js:649
            const std::size_t si = static_cast<std::size_t>(i);
            const double v = hp.empty() ? static_cast<double>(cap[si]) : hp[si];
            y[static_cast<std::size_t>(off + i)] += v * c.level;
        }
        clickEnd = std::max(clickEnd, off + n);  // kick.js:650
    }

    // the sample lane of the plugin path (PLAN v3.1 C1): the Captured code above on p.sample, played with the synth click
    const auto& sl = p.sample;
    if (sl.level > 0 && !mute.click && sl.captured) {
        const std::vector<float>& cap = sl.captured->pcm;
        const int off = static_cast<int>(jsRound((sl.offset / 1000) * kSR));
        const int n = std::min(static_cast<int>(cap.size()), lenS - off);
        std::vector<double> f;
        if (sl.hp > 25 || sl.lp < 19000) {
            f.assign(cap.begin(), cap.end());
            if (sl.hp > 25) dsp::bqRun(dsp::biquad(BiquadType::hp, sl.hp, kSR, 0.707), f.data(), f.size());
            if (sl.lp < 19000) dsp::bqRun(dsp::biquad(BiquadType::lp, sl.lp, kSR, 0.707), f.data(), f.size());
        }
        if (p.mixed && n > 0) {
            // the pcm may start and stop at any level: 0.5 ms in at its offset and, when it stops before the sound, 0.5 ms out
            // to exactly 0 (owner: no click at any end); a sample cut by the sound end gets the end fade below
            std::vector<double> lane(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                const std::size_t si = static_cast<std::size_t>(i);
                lane[si] = f.empty() ? static_cast<double>(cap[si]) : f[si];
            }
            layerFades(lane.data(), n, static_cast<int>(jsRound(0.0005 * kSR)), off + n < lenS);
            for (int i = 0; i < n; ++i) y[static_cast<std::size_t>(off + i)] += lane[static_cast<std::size_t>(i)] * sl.level;
        } else {
            for (int i = 0; i < n; ++i) {
                const std::size_t si = static_cast<std::size_t>(i);
                const double v = f.empty() ? static_cast<double>(cap[si]) : f[si];
                y[static_cast<std::size_t>(off + i)] += v * sl.level;
            }
        }
        clickEnd = std::max(clickEnd, off + n);
    }

    // output gain, end fade, limiter (kick.js:655-660)
    const double og = jsm::pow(10, p.out.gain / 20);
    for (int i = 0; i < lenS; ++i) y[static_cast<std::size_t>(i)] *= og;
    const int fl = static_cast<int>(std::min(jsRound(0.005 * kSR), std::floor(lenS * 0.1)));
    for (int i = 0; i < fl; ++i)
        y[static_cast<std::size_t>(lenS - 1 - i)] *= 0.5 - 0.5 * jsm::cos((kPi * i) / fl);
    if (p.out.limit && !opts.noLimit) dsp::limit(y.data(), y.size(), jsm::pow(10, p.out.ceiling / 20));

    out.samples.resize(y.size());
    for (std::size_t i = 0; i < y.size(); ++i) out.samples[i] = static_cast<float>(y[i]);
    out.clickEnd = clickEnd;
    return out;
}

}  // namespace

KickRender render(const KickParams& p, const RenderOpts& opts) {
    const Geo g = geoOf(p, opts);
    const auto& mute = opts.mute;
    const bool subOn = p.sub.level > 0 && !mute.sub;
    const bool noiseNote = p.noise.whole && p.noise.level > 0 && !mute.noise;
    Osc o = oscPass(p, g, mute.body ? 0 : p.body.level, subOn, noiseNote, false, 0);
    return tail(p, opts, g, o.pre, subOn ? &o.sub : nullptr, noiseNote ? &o.amp48 : nullptr, std::move(o.out));
}

// Declared in core/sound.cpp (its only user; kick_render.h is outside the W12-A file list). The main = render(p, opts with mute.sub),
// the sub = render(p, opts with mute.body, click, noise and rumble) bit for bit, with one oscillator pass for both (PLAN v3.1 C15).
// opts.mute must be all false.
void renderBodyAndSub(const KickParams& p, const RenderOpts& opts, KickRender& main, KickRender& sub) {
    RenderOpts om = opts, osb = opts;
    om.mute.sub = true;                                                       // synth-dirt.html:184 NOSUB
    osb.mute.body = osb.mute.click = osb.mute.noise = osb.mute.rumble = true;  // synth-dirt.html:537 SUBMUTE
    const bool subOn = p.sub.level > 0 && !osb.mute.sub;
    if (!subOn) {
        main = render(p, om);
        sub = render(p, osb);
        return;
    }
    const Geo g = geoOf(p, opts);
    const bool noiseNote = p.noise.whole && p.noise.level > 0 && !om.mute.noise;
    Osc o = oscPass(p, g, om.mute.body ? 0 : p.body.level, true, noiseNote, true, 0);
    KickRender outSub;
    outSub.freq = o.out.freq;
    outSub.amp = o.out.amp;
    sub = tail(p, osb, g, o.pre2, &o.sub, nullptr, std::move(outSub));
    main = tail(p, om, g, o.pre, nullptr, noiseNote ? &o.amp48 : nullptr, std::move(o.out));
}

}  // namespace bd
