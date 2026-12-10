#include "core/dirt/dirt.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/dirt/dirt_filters.h"
#include "core/dirt/dirt_shaper.h"
#include "core/jsmath.h"

namespace bd::dirt {

namespace {

// dirt.js:25 num(v, 0): a finite number, else 0.
double num0(const std::optional<double>& v) noexcept { return v && std::isfinite(*v) ? *v : 0.0; }
double num0(double v) noexcept { return std::isfinite(v) ? v : 0.0; }

// ((j % m) + m) % m with JS % (sign of the dividend) on integers.
long wrapIdx(long j, long m) noexcept { return ((j % m) + m) % m; }

}  // namespace

// dirt.js:216-226
double estimateHz(const double* L, int n) {
    double pk = 0;
    for (int i = 0; i < n; ++i) {
        const double a = std::fabs(L[i]);
        if (a > pk) pk = a;
    }
    if (pk < 1e-7) return 0;
    int end = n - 1;
    while (end > 0 && std::fabs(L[end]) < 0.05 * pk) end--;
    const int from = static_cast<int>(std::floor(end * 0.45));
    const double th = 0.02 * pk;
    double first = -1, last = -1;
    int count = 0;
    bool armed = false;
    for (int i = std::max(1, from); i <= end; ++i) {
        if (L[i] < -th) armed = true;
        if (armed && L[i - 1] <= 0 && L[i] > 0) {
            const double t = (i - 1) + L[i - 1] / (L[i - 1] - L[i]);
            if (first < 0) first = t;
            else count++;
            last = t;
            armed = false;
        }
    }
    return count > 0 ? (kSR * count) / (last - first) : 0;
}

DirtResult processEx(const float* samples, int nIn, const DirtParams& s, const DirtCtx& ctx) {
    DirtResult res;
    const long n = nIn > 0 ? nIn : 0;
    auto copyOut = [&](bool ok) {  // dirt.js:242, 248
        res.samples.assign(samples, samples + n);
        res.dirt.assign(n, 0.0f);
        res.gain = 1; res.lowAdd = 0; res.kMin = 1; res.clipped = false; res.ok = ok; res.tries = 0; res.hz = 0;
        return res;
    };
    if (s.amount <= 0 || n == 0) return copyOut(true);  // dirt.js:242
    const CharacterDef& ch = characterDef(s.character);
    const double a = s.amount;
    const bool wrap = ctx.loop;  // dirt.js:244 (region form not ported)
    double pkC = 0, sqC = 0;
    for (long i = 0; i < n; ++i) {  // dirt.js:246
        const double v = samples[i], av = v < 0 ? -v : v;
        if (av > pkC) pkC = av;
        sqC += v * v;
    }
    const double rmsC = jsm::sqrt(sqC / n), ref = num0(ctx.level) > 0 ? *ctx.level : pkC;
    if (!(pkC > 1e-7) || !std::isfinite(pkC)) return copyOut(std::isfinite(pkC));  // dirt.js:248

    // dirt.js:250-253 padded working copy
    const long P0 = wrap ? 12000 : 48, P1 = wrap ? P0 : 96, N = P0 + n + P1;
    std::vector<double> x(N, 0.0);
    for (long i = 0; i < n; ++i) x[P0 + i] = samples[i];
    if (wrap) {
        for (long i = 0; i < P0; ++i) x[i] = samples[wrapIdx(i - P0, n)];
        for (long i = 0; i < P1; ++i) x[P0 + n + i] = samples[i % n];
    }

    const std::vector<double> low = lowBand(x.data(), N);  // dirt.js:255
    const float* freq = ctx.freq && ctx.freqLen > 0 ? ctx.freq : nullptr;  // dirt.js:256
    const long freqLen = freq ? ctx.freqLen : 0;
    double fEnd = num0(ctx.note);  // dirt.js:257-258
    if (!(fEnd > 0)) fEnd = freq ? static_cast<double>(freq[std::min(freqLen, n) - 1]) : estimateHz(low.data(), static_cast<int>(N));
    if (!(fEnd > 15)) fEnd = 55;
    auto fAt = [&](long i) -> double {  // dirt.js:259
        if (!freq) return fEnd;
        const long j = i - P0, m = std::min(freqLen, n);
        const double v = freq[j < 0 ? (wrap ? wrapIdx(j, m) : 0) : j >= m ? (wrap ? j % m : m - 1) : j];
        return v > 15 ? v : fEnd;
    };

    // dirt.js:261-266 envelope at a 64-sample control rate
    const long HOP = 64, nb = (N + HOP - 1) / HOP + 1;
    std::vector<double> bm(nb, 0.0), env(nb, 0.0);
    for (long i = 0; i < N; ++i) {
        const double av = x[i] < 0 ? -x[i] : x[i];
        const long b = i / HOP;
        if (av > bm[b]) bm[b] = av;
    }
    const long W = 16;
    for (long b = 0; b < nb; ++b) {
        double m = 0;
        const long e = std::min(nb - 1, b + W);
        for (long k = std::max(0L, b - W); k <= e; ++k)
            if (bm[k] > m) m = bm[k];
        env[b] = m;
    }
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<double> tmp = env;
        const long R = 6;
        for (long b = 0; b < nb; ++b) {
            double acc = 0;
            long cnt = 0;
            const long e = std::min(nb - 1, b + R);
            for (long k = std::max(0L, b - R); k <= e; ++k) { acc += tmp[k]; cnt++; }
            env[b] = jsMax(acc / cnt, bm[b]);
        }
    }
    const double floorE = 0.004 * ref;  // dirt.js:267
    const double biteLo = clamp(s.bite / 0.5, 0, 1), kNorm = smooth((s.bite - 0.5) / 0.5), driveDb = ch.drive * jsm::pow(a, ch.bend);
    double fMax = fEnd;  // dirt.js:269
    if (freq) {
        const long m = std::min(freqLen, n);
        for (long i = 0; i < m; i += 16)
            if (freq[i] > fMax) fMax = freq[i];
    }
    const double span = jsm::log(fMax / fEnd);
    const bool hasDrop = span > 0.05 && !wrap;
    std::vector<double> gB(nb + 1, 0.0), eB(nb + 1, 0.0), kB(nb + 1, 0.0);
    const double skew = ch.skew * s.bias * smooth(a / 0.1) * (0.55 + 0.45 * a);  // dirt.js:272
    for (long b = 0; b < nb; ++b) {  // dirt.js:273-279
        const long i = b * HOP;
        const double tMs = static_cast<double>(i - P0) / 48;
        double w = 0;
        if (!wrap && biteLo < 1) {
            w = tMs <= 0 ? 1 : jsm::exp(-tMs / 35);
            if (hasDrop) {
                const double pw = jsm::pow(clamp(jsm::log(fAt(std::min(N - 1, i)) / fEnd) / span, 0, 1), 0.6);
                if (pw > w) w = pw;
            }
        }
        const double en = jsMax(env[b], floorE) / ref, ek = jsm::pow(jsMin(en, 4), kNorm);
        gB[b] = jsm::pow(10, (driveDb * (biteLo + (1 - biteLo) * w)) / 20) / ek;
        eB[b] = ek * ref;
        kB[b] = skew * jsMin(en, 1) * gB[b];
    }
    gB[nb] = gB[nb - 1]; eB[nb] = eB[nb - 1]; kB[nb] = kB[nb - 1];

    // dirt.js:282-299 the shaper at 2x
    const double mix = smooth(a / 0.1), late = 0.55 + 0.45 * a, rect = ch.rect * s.bias * mix * late, Bias = ch.dc * s.bias * mix;
    const std::shared_ptr<const ShaperTable> tabP = shaperTable(ch, rect, jsm::pow(10, driveDb / 20));
    const ShaperTable& tab = *tabP;
    const double sB = tabS(tab, Bias);
    const std::vector<double> xu = up2(x.data(), N);
    const long NU = 2 * N;
    std::vector<double> du(NU, 0.0);
    const double invRef = 1 / ref;
    const double droopK = ch.droop > 0 ? (kTwoPi * ch.droop * (0.5 + 0.5 * a)) / (2 * kSR) : 0;
    std::vector<double> aB(nb + 1, 0.0);
    if (droopK > 0)
        for (long b = 0; b <= nb; ++b) aB[b] = 1 - droopK * fAt(std::min(N - 1, b * HOP));
    double vPrev = 0, uPrev = Bias, FPrev = tabF(tab, Bias), hpY = 0, hpX = 0;
    const double invHop = 1.0 / HOP;
    for (long m = 0; m < NU; ++m) {
        const long i = (m - kHbM) >> 1, ii = i < 0 ? 0 : i;
        const double bp = ii * invHop;
        const long b = static_cast<long>(bp);
        const double fr = bp - b;
        const double g = gB[b] + (gB[b + 1] - gB[b]) * fr, ek = eB[b] + (eB[b + 1] - eB[b]) * fr;
        const double v = xu[m] * invRef, u = g * v + Bias + kB[b] + (kB[b + 1] - kB[b]) * fr, Fu = tabF(tab, u), dlt = u - uPrev;
        double sh = (dlt > 1e-6 || dlt < -1e-6) ? (Fu - FPrev) / dlt : tabS(tab, 0.5 * (u + uPrev));
        sh -= sB;
        if (droopK > 0) {  // the top cannot be held: it sags (AC-coupled, follows the note)
            hpY = aB[b] * (hpY + sh - hpX) + 1e-30;
            hpX = sh;
            sh = hpY;
        }
        du[m] = sh * ek - 0.5 * (v + vPrev) * ref;
        vPrev = v; uPrev = u; FPrev = Fu;
    }
    const std::vector<double> dFull = down2(du.data(), NU, N + kHbM);
    std::vector<double> d(dFull.begin() + kHbM, dFull.end());  // back in step with the clean signal (N samples)

    // dirt.js:301-307 dirt tone
    if (wrap) {
        double m = 0;
        for (long i = P0; i < P0 + n; ++i) m += d[i];
        m /= n;
        for (long i = 0; i < N; ++i) d[i] -= m;
    } else {
        const double al = 1 - (kTwoPi * 9) / kSR;
        double py = 0, px = 0;
        for (long i = 0; i < N; ++i) { const double v = d[i]; py = al * (py + v - px) + 1e-30; px = v; d[i] = py; }
        py = 0; px = 0;
        for (long i = N - 1; i >= 0; --i) { const double v = d[i]; py = al * (py + v - px) + 1e-30; px = v; d[i] = py; }
    }
    const double lpHz = s.tone < 0 ? ch.lp * jsm::pow(500 / ch.lp, -s.tone) : ch.lp * jsm::pow(18000 / ch.lp, s.tone);
    if (lpHz < 17500) bqRunG(dsp::biquad(dsp::BiquadType::lp, lpHz, kSR, kSqrt1_2), d.data(), N);
    const double shelfDb = (ch.shelf + ch.heat * a * a) * (1 + jsMin(0, s.tone)) + 9 * jsMax(0, s.tone);
    if (shelfDb > 0.05) bqRunG(dsp::biquad(dsp::BiquadType::highshelf, 2500, kSR, 0, shelfDb), d.data(), N);

    // dirt.js:309-332 break-up
    const double bu = s.breakup * mix;
    const long per = n;  // region form not ported
    auto ridx = [&](long i) -> long { long j = i - P0; if (wrap) j = wrapIdx(j, n); return j; };  // dirt.js:311
    if (bu > 0.001) {
        const double pDrop = 0.42 * jsm::pow(bu, 1.4) * (0.5 + 0.5 * a), depth = 0.55 + 0.4 * bu, th = 0.03 * ref;
        long start = -1, cyc = 0, cycBase = 0;
        bool armed = false;
        auto duck = [&](long from, long to, long id) {  // dirt.js:315
            if (hash01(id, s.seed) >= pDrop) return;
            const long len = to - from;
            const double dp = depth * (0.6 + 0.4 * hash01(id + 7919, s.seed));
            for (long i = from; i < to; ++i) d[i] *= 1 - dp * (0.5 - 0.5 * jsm::cos((kTwoPi * (i - from)) / len));
        };
        for (long i = 1; i < N; ++i) {
            if (low[i] < -th) armed = true;
            if (armed && low[i - 1] <= 0 && low[i] > 0) {
                armed = false;
                if (start >= 0 && i - start < 4000) duck(start, i, cycBase + cyc);
                start = i; cyc++;
                if (wrap) {  // the same cycle of the loop always gets the same fate (dirt.js:322)
                    const long j = ridx(i);
                    cycBase = 0;
                    cyc = static_cast<long>(jsRound((static_cast<double>(j - 0) / per) * 64));
                }
            }
        }
        std::vector<double> nz(N, 0.0);
        for (long i = 0; i < N; ++i) nz[i] = hash01(ridx(i) + 104729, s.seed) * 2 - 1;
        bqRunG(dsp::biquad(dsp::BiquadType::bp, 2600, kSR, 0.8), nz.data(), N);
        const double lvl = 0.55 * bu * (0.35 + 0.65 * a), thr = 0.5;
        for (long i = 0; i < N; ++i) {
            const long b = static_cast<long>(i * invHop);
            const double e = jsMax(env[b], floorE), exc = low[i] / e;
            if (exc > thr) {
                const double gt = (exc - thr) / (1 - thr), g2 = gt > 1 ? 1 : gt * gt;
                d[i] += nz[i] * g2 * lvl * e;
            }
        }
    }

    // dirt.js:334-387 never weak
    for (long i = 0; i < N; ++i) d[i] *= mix;
    std::vector<double> y(N);
    for (long i = 0; i < N; ++i) y[i] = x[i] + d[i];
    const double lowTarget = jsm::pow(10, ((0.1 + 1.9 * s.sub) * mix) / 10);
    const double need = 1 - 1e-7 + 0.035 * mix;
    const bool one = N < 4096 || wrap;
    const long FR = one ? N : 2048, HP2 = one ? N : 1024, nf = one ? 0 : (N + HP2 - 1) / HP2;
    std::vector<double> cF(nf + 2, 0.0), kF(nf + 2, 1.0), Ec(nf + 2, 0.0);
    std::vector<double> win(FR);
    for (long i = 0; i < FR; ++i) win[i] = one ? 1 : 0.5 - 0.5 * jsm::cos((kTwoPi * (i + 0.5)) / FR);
    struct { double cc = 0, yy = 0, cy = 0; } st;
    double eps = 0;
    auto frameStats = [&](const std::vector<double>& ly, long f) {  // dirt.js:345
        const long s0 = one ? 0 : f * HP2 - HP2, k0 = s0 < 0 ? -s0 : 0, k1 = std::min(FR, N - s0);
        double ecc = 0, eyy = 0, ecy = 0;
        for (long k = k0; k < k1; ++k) {
            const double w = win[k], lc = low[s0 + k], l2 = ly[s0 + k];
            ecc += w * lc * lc; eyy += w * l2 * l2; ecy += w * lc * l2;
        }
        st.cc = ecc; st.yy = eyy; st.cy = ecy;
    };
    std::vector<double> Ex(nf + 2, 0.0);
    double epsX = 0;
    auto frameEnergy = [&](const std::vector<double>& buf, long f) {  // dirt.js:347
        const long s0 = one ? 0 : f * HP2 - HP2, k0 = s0 < 0 ? -s0 : 0, k1 = std::min(FR, N - s0);
        double e = 0;
        for (long k = k0; k < k1; ++k) { const double v = buf[s0 + k]; e += win[k] * v * v; }
        return e;
    };
    for (long f = 0; f <= nf; ++f) { Ex[f] = frameEnergy(x, f); if (Ex[f] > epsX) epsX = Ex[f]; }
    epsX *= 1e-5;
    for (long f = 0; f <= nf; ++f) { frameStats(low, f); if (st.cc > eps) eps = st.cc; }
    eps = jsMax(eps * 1e-5, 1e-12 * ref * ref * FR);  // frames more than 50 dB under the heaviest one are left alone
    {
        const std::vector<double> lowY = lowBand(y.data(), N);
        for (long f = 0; f <= nf; ++f) {
            frameStats(lowY, f);
            Ec[f] = st.cc;
            if (st.cc > eps) {
                const double p = st.cy / st.cc, er = jsMax(0, st.yy - p * p * st.cc) / st.cc;
                cF[f] = jsMax(0, jsm::sqrt(jsMax(0, lowTarget - er)) - p);
            }
        }
    }
    cF[nf + 1] = cF[nf];
    auto build = [&]() {  // dirt.js:358-361 y = clean + k * dirt + c * clean low band
        if (one) {
            const double c = cF[0], k = kF[0];
            for (long i = 0; i < N; ++i) y[i] = x[i] + k * d[i] + c * low[i];
            return;
        }
        for (long f = 0; f < nf; ++f) {
            const double c0 = cF[f], dc = (cF[f + 1] - c0) / HP2, k0 = kF[f], dk = (kF[f + 1] - k0) / HP2;
            const long i0 = f * HP2, i1 = std::min(N, i0 + HP2);
            for (long i = i0; i < i1; ++i) {
                const double t = static_cast<double>(i - i0);
                y[i] = x[i] + (k0 + dk * t) * d[i] + (c0 + dc * t) * low[i];
            }
        }
    };
    const double ceil = num0(ctx.ceiling) > 0 ? *ctx.ceiling : pkC;  // dirt.js:362
    const ShaperTable& CEIL_TAB = ceilTable();
    bool clipped = false, ok = false, outIsBuf = false;
    double lowAdd = 0, g = 1;
    int tries = 0;
    const double tpCeil = num0(ctx.truePeak) > 0 ? ctx.truePeak : 0.97;
    const bool forced = num0(ctx.gain) > 0;
    std::vector<double> outBuf(N, 0.0);
    const double ic = 1 / ceil;
    for (int it = 0; it < 9; ++it) {  // dirt.js:368-386
        tries = it + 1;
        build();
        double pk = 0;
        for (long i = 0; i < N; ++i) { const double v = y[i] < 0 ? -y[i] : y[i]; if (v > pk) pk = v; }
        if (it == 0) g = forced ? *ctx.gain : clamp(ceil / pk, 1, 4);  // make-up only upwards
        if (g != 1) { for (long i = 0; i < N; ++i) y[i] *= g; pk *= g; }
        clipped = pk > ceil * 0.96;
        if (clipped) {
            outIsBuf = true;
            double uP = 0, FP = tabF(CEIL_TAB, 0);
            for (long i = 0; i < N; ++i) {
                const double u = y[i] * ic, Fu = tabF(CEIL_TAB, u), dl = u - uP;
                outBuf[i] = ceil * ((dl > 1e-6 || dl < -1e-6) ? (Fu - FP) / dl : tabS(CEIL_TAB, 0.5 * (u + uP)));
                uP = u; FP = Fu;
            }
        } else {
            outIsBuf = false;
        }
        std::vector<double>& out = outIsBuf ? outBuf : y;
        if (jsMin(pk, ceil) > tpCeil * 0.72) tpGuard(out.data(), N, tpCeil);
        double sq = 0;
        for (long i = P0; i < P0 + n; ++i) sq += out[i] * out[i];
        const bool quiet = jsm::sqrt(sq / n) < rmsC * (1 + 0.0005 * mix);
        const std::vector<double> lo = lowBand(out.data(), N);
        bool grew = false;
        for (long f = 0; f <= nf; ++f) {
            if (!(Ec[f] > eps)) continue;
            frameStats(lo, f);
            double r = st.yy / Ec[f];
            if (Ex[f] > epsX) { const double rx = frameEnergy(out, f) / Ex[f]; if (rx < r) r = rx; }  // the whole band too
            if (r < need || quiet) {
                cF[f] += jsMax(0.05 * mix + 1e-4, (jsm::sqrt((need * 1.05) / jsMax(r, 0.01)) - 1) * (1 + cF[f]));
                if (it >= 2) kF[f] *= 0.6;
                grew = true;
            }
        }
        cF[nf + 1] = cF[nf]; kF[nf + 1] = kF[nf];
        if (!grew) { ok = true; break; }
    }
    for (long f = 0; f <= nf; ++f) if (cF[f] > lowAdd) lowAdd = cF[f];

    // dirt.js:389-392
    const std::vector<double>& out = outIsBuf ? outBuf : y;
    res.samples.resize(n);
    res.dirt.resize(n);
    for (long i = 0; i < n; ++i) {
        const double v = out[P0 + i];
        res.samples[i] = static_cast<float>(v);
        res.dirt[i] = static_cast<float>(v - g * x[P0 + i]);
    }
    double kMin = 1;
    for (long f = 0; f <= nf; ++f) if (kF[f] < kMin) kMin = kF[f];
    res.gain = g; res.lowAdd = lowAdd; res.kMin = kMin; res.clipped = clipped; res.ok = ok; res.tries = tries; res.hz = fEnd;
    return res;
}

}  // namespace bd::dirt
