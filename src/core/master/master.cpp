#include "core/master/master.h"

#include <cmath>

#include "core/jsmath.h"
#include "core/master/master_clip.h"
#include "core/master/master_dsp.h"
#include "core/master/master_limit.h"

namespace bd::master {

namespace {

double dbToGain (double db) { return jsm::pow (10.0, db / 20.0); }                        // master.js:25
double gainToDb (double g) { return 20.0 * jsm::log10 (limit_detail::jsMax (g, 1e-12)); } // master.js:26

// master.js:340 wrapCopy: N samples, x[i] = src[(i - P0) mod n]
std::vector<double> wrapCopy (const double* src, std::size_t n, std::size_t P0, std::size_t N)
{
    const std::ptrdiff_t nn = static_cast<std::ptrdiff_t> (n), pp = static_cast<std::ptrdiff_t> (P0);
    std::vector<double> x (N);
    for (std::size_t i = 0; i < N; ++i)
        x[i] = src[(((static_cast<std::ptrdiff_t> (i) - pp) % nn) + nn) % nn];
    return x;
}

} // namespace

Result processEx (const double* mono, std::size_t n, const MasterSettings& settings, const Ctx& ctx)
{
    const MasterSettings s = normalize (settings); // master.js:352
    const bool wrap = ctx.loop && n > 0;           // master.js:353
    const double* const subIn = ctx.sub;           // master.js:354, length n by contract (see master.h)
    Result res;
    if (n == 0) // master.js:356
        return res;

    // master.js:357 the loop is padded by P0 turns on both sides so the filters settle: whole turns, at least 0.5 s and 6 releases
    std::size_t P0 = 0;
    if (wrap) {
        const double need = limit_detail::jsMax (24000.0, (6.0 * s.out.release * kSR) / 1000.0);
        P0 = static_cast<std::size_t> (std::ceil (need / static_cast<double> (n))) * n;
    }
    const std::size_t N = P0 + n + P0;
    std::vector<double> x = wrap ? wrapCopy (mono, n, P0, N) : std::vector<double> (mono, mono + n); // master.js:358
    const double c = dbToGain (s.out.ceiling);                                                    // master.js:359

    // master.js:362-368 the sub: untouched, except one static cap if its own true peak is over the ceiling
    std::vector<double> sub;
    double subGain = 1;
    if (subIn) {
        if (wrap) {
            const std::vector<double> orig (subIn, subIn + n);
            const double tp = truePeak (orig);
            if (tp > 0.999 * c)
                subGain = (0.999 * c) / tp; // master.js:364 leave the main a sliver of room
            sub = wrapCopy (subIn, n, P0, N);
        } else {
            sub.assign (subIn, subIn + n);
            const double tp = truePeak (sub);
            if (tp > 0.999 * c)
                subGain = (0.999 * c) / tp;
        }
        if (subGain != 1)
            for (std::size_t i = 0; i < N; ++i)
                sub[i] *= subGain; // master.js:366
    }
    const double* const subp = subIn ? sub.data() : nullptr;

    // master.js:370-372 FILTER
    if (s.filter.amount != 0) {
        x = filterRun (x, s.filter);
        if (! wrap)
            fadeEnd (x, n);
    }
    // master.js:373-380 WIDE
    std::vector<double> L, R;
    bool hasR = false;
    if (s.wide.amount > 0) {
        std::vector<double> S = wideSide (x, s.wide.amount, s.wide.xover, ! wrap);
        if (! wrap)
            fadeEnd (S, n);
        L.resize (N);
        R.resize (N);
        for (std::size_t i = 0; i < N; ++i) {
            L[i] = x[i] + S[i];
            R[i] = x[i] - S[i];
        }
        hasR = true;
    } else
        L = std::move (x);
    const std::size_t nch = hasR ? 2 : 1;
    std::vector<std::vector<double>*> chv;
    chv.push_back (&L);
    if (hasR)
        chv.push_back (&R);

    // master.js:383-398 push gain, CLIP
    const double G = dbToGain (kPushDb * s.out.push);
    if (G != 1)
        for (std::vector<double>* m : chv)
            for (std::size_t i = 0; i < N; ++i)
                (*m)[i] *= G;
    double clipDb = 0;
    if (s.out.mode != MasterSettings::Mode::limit) {
        const double top = s.out.mode == MasterSettings::Mode::both ? c * dbToGain (kBothDb) : c;
        const double k = 0.9 * s.out.knee;
        std::vector<double> thr;
        if (subIn) { // master.js:390
            const std::vector<double> env = subEnvelope (sub);
            thr.resize (N);
            for (std::size_t i = 0; i < N; ++i)
                thr[i] = limit_detail::jsMax (0.05 * top, top - env[i]);
        }
        for (std::size_t ch = 0; ch < nch; ++ch) {
            std::vector<double>& m = *chv[ch];
            double over = 0;
            for (std::size_t i = 0; i < N; ++i) {
                const double t = subIn ? thr[i] : top, a = std::abs (m[i]) / t;
                if (a > over)
                    over = a;
            }
            const bool need = over * 1.25 > 1 - k; // master.js:395 under the knee: the stage is a straight line, skip it
            clipDb = limit_detail::jsMax (clipDb, gainToDb (over));
            if (need)
                m = clipRun (m, subIn ? thr.data() : nullptr, top, k);
        }
    }
    // master.js:399 the limiter: CATCH_MS in clip mode, else the release
    std::vector<double*> chp;
    for (std::vector<double>* m : chv)
        chp.push_back (m->data());
    const double gMin = limitRun (chp, N, subp, c, s.out.mode == MasterSettings::Mode::clip ? kCatchMs : s.out.release, 0, N);

    // master.js:402-406 out: + sub, mono check, cut the middle turn of a loop
    const bool mono2 = s.wide.monoCheck && hasR;
    res.left.resize (n);
    if (hasR && ! mono2)
        res.right.resize (n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = P0 + i;
        const double sv = subIn ? sub[j] : 0.0, l = L[j], r = hasR ? R[j] : l;
        if (mono2) {
            res.left[i] = 0.5 * (l + r) + sv;
        } else {
            res.left[i] = l + sv;
            if (hasR)
                res.right[i] = r + sv;
        }
    }
    // master.js:408 right == left when R is null or the mono check applies: the same values, one pass over left
    const std::vector<double>& rightOrLeft = res.right.empty() ? res.left : res.right;
    double pk = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double a = limit_detail::jsMax (std::abs (res.left[i]), std::abs (rightOrLeft[i]));
        if (a > pk)
            pk = a;
    }
    res.subGain = subGain;
    res.peakDb = gainToDb (pk);
    // master.js:409 truePeak(left), truePeak(right) when R (with the mono check right == left: the same value)
    const double tpL = truePeak (res.left);
    const double tpR = hasR ? (res.right.empty() ? tpL : truePeak (res.right)) : 0.0;
    res.truePeakDb = gainToDb (limit_detail::jsMax (tpL, tpR));
    res.grDb = -gainToDb (gMin);
    res.clipDb = clipDb;
    if (ctx.parts) { // master.js:411
        res.mainL.assign (L.begin() + static_cast<std::ptrdiff_t> (P0), L.begin() + static_cast<std::ptrdiff_t> (P0 + n));
        if (hasR)
            res.mainR.assign (R.begin() + static_cast<std::ptrdiff_t> (P0), R.begin() + static_cast<std::ptrdiff_t> (P0 + n));
    }
    return res;
}

Result processLoop (const double* mono, std::size_t n, const MasterSettings& s, const Ctx& c)
{
    Ctx lc = c;
    lc.loop = true; // master.js:431
    return processEx (mono, n, s, lc);
}

} // namespace bd::master
