// Port of ref/js/takes.js, chain 'master' (the sound path of synth-dirt.html with U2 and U3, then master.js; head comment of
// takes.js). Same operation order, double math; float32 only where the JS has Float32Array. Comments name the JS source.
#include "core/sound.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <stdexcept>

#include "core/dirt/dirt.h"
#include "core/dsp/curves.h"
#include "core/jsmath.h"
#include "core/jsval.h"
#include "core/json.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "core/master/master.h"
#include "core/wave_view.h"

namespace bd {

// Defined in core/kick_render.cpp (kick_render.h is outside the W12-A file list): render(p, opts with mute.sub) into main and
// render(p, opts with mute.body, click, noise, rumble) into sub, bit for bit, with one oscillator pass. opts.mute all false.
void renderBodyAndSub(const KickParams& p, const RenderOpts& opts, KickRender& main, KickRender& sub);

namespace {

using jsval::clamp;

constexpr double kPi = 3.14159265358979323846;                          // Math.PI
constexpr double SP = 48, SR = 48000;                                   // synth-dirt.html:148
constexpr double NOTE_Q = 2, HOLD_FLOOR = 0.25, HOLD_MAX = 2400, REL_MAX = 160, LOOP_MAX = 0.3;  // synth-dirt.html:562
// The plugin path (K.mixed): a marked hold dot may sit up to the end of the longest sound (PLAN v3.1 C2). The noise of the
// whole note (C8) loops at least LOOP_NOISE s, so the loop does not hum at its period (3..55 Hz with LOOP_MAX).
constexpr double HOLD_MAX_PLUGIN = 3000, LOOP_NOISE = 1.0;
constexpr int LOOP_XF = 240;

using Vec = std::vector<float>;

// kick.js render() normalizes its params (kick.js:544); bd::render wants them normalized. K.mixed (the plugin path): the mix
// fields of K are put back after normalize (kick_params.h KickParams::mixed).
KickParams normalizedK(const KickParams& K) {
    // The sample goes around toJson/normalize (they would encode b64, decode and resample it per render): normalize sees the
    // click without a sample, the shared pointer is put back after it.
    KickParams src = K;
    const bool captured = src.click.source == ClickSource::Captured && src.click.captured != nullptr;
    src.click.captured.reset();
    KickParams n = normalize(toJson(src));
    if (captured) {
        n.click.source = ClickSource::Captured;
        n.click.captured = K.click.captured;  // shared, never copied
    }
    // the bend (C7) and the noise of the whole note (C8) are not JS keys either; an h render longer than 3000 ms (a hold dot
    // near 3000 ms, or the 1 s loop of the whole noise) keeps its length: the old paths never get there (th <= 2400, the loop
    // <= 0.3 s: h <= 2718 ms)
    n.body.bend = K.body.bend;
    n.noise.whole = K.noise.whole;
    if (K.length > 3000) n.length = K.length;
    if (K.mixed) {  // the plugin path (PLAN v3.1 C1): its levels may pass the normalize clamps and toJson has no mix fields
        n.mixed = true;
        n.body.level = K.body.level;
        n.body.fadeIn = K.body.fadeIn;
        n.click.level = K.click.level;
        n.click.lp = K.click.lp;
        n.sub.level = K.sub.level;
        n.noise.level = K.noise.level;
        n.sample = K.sample;  // the sample pointer is shared, never copied
    }
    return n;
}

RenderOpts optsOf(double q) {
    RenderOpts o;
    o.oversample = static_cast<int>(q);
    o.noLimit = true;
    return o;
}

// q: oversample, subOnly: mute = SUBMUTE (body, click, noise, rumble), else NOSUB (sub). noLimit is always on (U3).
KickRender renderK(const KickParams& K, double q, bool subOnly) {
    RenderOpts o = optsOf(q);
    if (subOnly) {
        o.mute.body = o.mute.click = o.mute.noise = o.mute.rumble = true;   // synth-dirt.html:537 SUBMUTE
    } else {
        o.mute.sub = true;                                                  // synth-dirt.html:184 NOSUB
    }
    return render(normalizedK(K), o);
}

// renderK(K, q, false) and renderK(K, q, true) bit for bit with one oscillator pass (PLAN v3.1 C15: the sub render ran the body
// oscillator, its walkers and its shape again at the oversample).
struct MainSub {
    KickRender main, sub;
};
MainSub renderKBoth(const KickParams& K, double q) {
    MainSub r;
    renderBodyAndSub(normalizedK(K), optsOf(q), r.main, r.sub);
    return r;
}

// synth-dirt.html:185
double peakOf(const Vec& x) {
    double m = 0;
    for (std::size_t i = 0; i < x.size(); i++) {
        const double a = x[i] < 0 ? -static_cast<double>(x[i]) : static_cast<double>(x[i]);
        if (a > m) m = a;
    }
    return m;
}
// synth-dirt.html:186
double dTp(double pk) { return 0.97 * std::max(1.0, pk / 0.949); }

// synth-dirt.html:262-269 (key f = log domain over Dot.v, key g = linear)
double evalRaw(const std::vector<Dot>& pts, bool log, double t) {
    const std::size_t n = pts.size();
    if (t <= pts[0].t) return pts[0].v;
    if (t >= pts[n - 1].t) return pts[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t) s++;
    const Dot& a = pts[s];
    const Dot& b = pts[s + 1];
    const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = dsp::curveY(x, a.c);
    return log ? jsm::exp(jsm::log(a.v) + (jsm::log(b.v) - jsm::log(a.v)) * y) : a.v + (b.v - a.v) * y;
}
// synth-dirt.html:270-271
double fAt(const KickParams& K, double t) { return evalRaw(K.body.pitch, true, t); }
double gAt(const KickParams& K, double t) { return evalRaw(K.body.amp, false, t); }

// The end fade of the engine / cutTo: y[n-1-i] *= 0.5 - 0.5 * cos(PI * i / fl)
double endFade(int i, int fl) { return 0.5 - 0.5 * jsm::cos(kPi * i / fl); }

// synth-dirt.html:233-240
Vec cutTo(const Vec& x, double ms) {
    const double nd = std::max(1.0, jsRound(ms * SP));
    if (nd >= static_cast<double>(x.size())) return x;
    const std::size_t n = static_cast<std::size_t>(nd);
    Vec y(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(n));
    const int fl = static_cast<int>(std::min(jsRound(0.005 * SR), std::floor(static_cast<double>(n) * 0.1)));
    for (int i = 0; i < fl; i++) {
        float& v = y[n - 1 - static_cast<std::size_t>(i)];
        v = static_cast<float>(v * endFade(i, fl));
    }
    return y;
}
/* ------------------------------------------------------------------ one sound */
struct Clean {
    Vec body, freq;
    double pk = 0;
    Vec sub;   // empty = null (no sub)
};
// synth-dirt.html:188-194 (no cache). U3: the body render has no limiter and no sub; out.gain has no push.
Clean cleanParts(const KickParams& K, double q) {
    Clean c;
    KickRender b;
    if (K.sub.level > 0) {
        MainSub both = renderKBoth(K, q);
        b = std::move(both.main);
        c.sub = std::move(both.sub.samples);
    } else {
        b = renderK(K, q, false);
    }
    c.body = std::move(b.samples);
    c.freq = std::move(b.freq);
    c.pk = peakOf(c.body);
    return c;
}

double oversampleOf(int q) { return q == 0 ? 4 : q; }  // q || 4

/* ------------------------------------------------------------------ step 2: the chain 'master' (takes.js head comment) */
using master::MasterSettings;

std::vector<double> widen(const Vec& x) { return std::vector<double>(x.begin(), x.end()); }
// f32(x) = Float32Array.from(x)
Vec f32(const std::vector<double>& x) {
    Vec y(x.size());
    for (std::size_t i = 0; i < x.size(); i++) y[i] = static_cast<float>(x[i]);
    return y;
}

// takes.js fadeMain: the end fade of mixParts on a Float64 copy of the main
std::vector<double> fadeMain(const Vec& x) {
    const std::size_t n = x.size();
    std::vector<double> main = widen(x);
    const int fl = static_cast<int>(std::min(jsRound(0.005 * SR), std::floor(static_cast<double>(n) * 0.1)));
    for (int i = 0; i < fl; i++) main[n - 1 - static_cast<std::size_t>(i)] *= endFade(i, fl);
    return main;
}

// takes.js masterParts / heldLoop: hasR = wide.amount > 0, mc = hasR && monoCheck, stereo = hasR && !mc (ms normalized)
struct Stereo {
    bool hasR, mc, stereo;
};
Stereo stereoOf(const MasterSettings& ms) {
    const bool hasR = ms.wide.amount > 0, mc = hasR && ms.wide.monoCheck;
    return Stereo{hasR, mc, hasR && !mc};
}

struct MParts {
    Vec out, outR, main, mainR, sub;   // outR / mainR empty when R does not exist, sub empty without sub
    double subGain = 1;
};
// takes.js masterParts: dirty main (+ end fade) -> Master.processEx with the unscaled sub. ms normalized. parts = false skips
// main / mainR / sub (the takes do not use them; out, outR and subGain are the same either way).
MParts masterParts(const MasterSettings& ms, const Vec& dirty, const Vec& sub0, bool parts) {
    const std::size_t n = dirty.size();
    const bool hasSub = !sub0.empty();   // sub0 && sub0.length
    if (hasSub && sub0.size() != n) throw std::invalid_argument("masterParts: the sub length differs from the main length");
    const std::vector<double> main = fadeMain(dirty), sub = hasSub ? widen(sub0) : std::vector<double>();
    master::Ctx c;
    c.sub = hasSub ? sub.data() : nullptr;
    c.parts = parts;
    const master::Result r = master::processEx(main.data(), n, ms, c);
    const Stereo st = stereoOf(ms);
    MParts p;
    p.out = f32(r.left);
    if (st.stereo) p.outR = f32(r.right);
    p.subGain = r.subGain;
    if (!parts) return p;
    p.main.resize(n);
    for (std::size_t i = 0; i < n; i++)
        p.main[i] = static_cast<float>(st.mc ? 0.5 * (r.mainL[i] + r.mainR[i]) : r.mainL[i]);
    if (st.stereo) p.mainR = f32(r.mainR);
    if (hasSub) {
        p.sub.resize(n);
        for (std::size_t i = 0; i < n; i++) p.sub[i] = static_cast<float>(sub[i] * r.subGain);
    }
    return p;
}

/* ------------------------------------------------------------------ notes */
// synth-dirt.html:563-569
// Step 3 (PLAN 3.3): markT >= 0 is the time of the marked amp dot (after applyLength): th = clamp(markT, 1, min(len, HOLD_MAX)),
// no 25 % floor; the plugin path (K.mixed, PLAN v3.1 C2): min(len, 3000). markT < 0 (no mark): the rule of the page, unchanged.
double holdPoint(const KickParams& K, double len, double markT) {
    if (markT >= 0) return clamp(markT, 1, std::min(len, K.mixed ? HOLD_MAX_PLUGIN : HOLD_MAX));   // takes.js holdPoint (step 3)
    const std::vector<Dot>& Q = K.body.pitch;
    double th = std::min(std::min(Q.back().t, len), HOLD_MAX), peak = 0;
    for (double t = 0; t <= len; t += 1) peak = std::max(peak, gAt(K, t));
    while (th > 1 && gAt(K, th) < peak * HOLD_FLOOR) th -= 1;
    return std::max(1.0, th);
}
// synth-dirt.html:570-577 (the value of a dot is Dot.v for both keys)
std::vector<Dot> cutAt(const std::vector<Dot>& pts, bool log, double th) {
    std::vector<Dot> out;
    std::size_t i = 0;
    for (; i < pts.size() && pts[i].t < th - 1e-6; i++) out.push_back(Dot{pts[i].t, pts[i].v, pts[i].c});
    if (i < pts.size() && !out.empty()) {
        Dot& a = out.back();
        a.c = a.c * (th - a.t) / (pts[i].t - a.t);
    }
    out.push_back(Dot{th, evalRaw(pts, log, th), 0});
    return out;
}

struct HoldGeom {
    double ratio, len, th, fh, per, k, err;
    int s0, s1;
};
// synth-dirt.html:585-591 (the geometry of the loop, taken out of note() with the same lines)
HoldGeom holdGeom(const KickParams& K, double len, int semi, double markT) {
    HoldGeom g;
    g.ratio = jsm::pow(2, semi / 12.0);
    g.len = len;
    g.th = holdPoint(K, len, markT);
    g.fh = clamp(fAt(K, g.th) * g.ratio, 20, 5000);
    g.per = SR / g.fh;
    const double MM = K.sub.level > 0 ? jsm::pow(2, -static_cast<double>(K.sub.octave)) : 1;
    double k = MM, err = 9;
    // the whole noise (C8) with a sustain above 0: the loop is LOOP_NOISE..LOOP_NOISE + LOOP_MAX s long, the best fit inside
    const bool longLoop = K.noise.whole && K.noise.level > 0 && gAt(K, g.th) > 0;
    const double j0 = longLoop ? MM * std::ceil(SR * LOOP_NOISE / (g.per * MM)) : MM;
    const double jMax = SR * (longLoop ? LOOP_NOISE + LOOP_MAX : LOOP_MAX);
    k = j0;
    for (double j = j0; j == j0 || j * g.per <= jMax; j += MM) {
        const double e = std::fabs(j * g.per - jsRound(j * g.per));
        if (e < err - 1e-9) { err = e; k = j; }
        if (err < 1e-6) break;
    }
    g.k = k;
    g.err = err;
    g.s0 = static_cast<int>(jsRound((g.th + 8) * SP));
    g.s1 = g.s0 + static_cast<int>(jsRound(k * g.per));
    return g;
}

// The time of the marked amp dot of the spec's render (K.body.amp[ampHold].t = takes.js st.hold), -1 = no mark.
double markTime(const SoundSpec& spec, const KickParams& K) {
    const LengthResult a = applyLength(spec, spec.length);
    if (a.ampHold < 0 || static_cast<std::size_t>(a.ampHold) >= K.body.amp.size()) return -1;
    return K.body.amp[static_cast<std::size_t>(a.ampHold)].t;
}

// the up() of note(): clamp(q.f * ratio, 20, 5000)
std::vector<Dot> upPitch(const std::vector<Dot>& pts, double ratio) {
    std::vector<Dot> o;
    o.reserve(pts.size());
    for (const Dot& q : pts) o.push_back(Dot{q.t, clamp(q.v * ratio, 20, 5000), q.c});
    return o;
}

// takes.js meltLoop: the loop end crossfades to the loop start (in place, Float32)
void melt(Vec& x, int s0, int s1) {
    for (int i = 0; i < LOOP_XF; i++) {
        const double w = (i + 1.0) / LOOP_XF;
        float& v = x[static_cast<std::size_t>(s1 - LOOP_XF + i)];
        v = static_cast<float>(v * (1 - w) + static_cast<double>(x[static_cast<std::size_t>(s0 - LOOP_XF + i)]) * w);
    }
}

// takes.js renderHMain (PLAN 3.6, the held take with a noise layer). The noise grain is normalised over the whole buffer
// (grain.cpp:46-60), so a short h render would change the noise level. With noise (level > 0) and o longer than h, the h main is
// rendered max(h, o) long and cut back to the h sample count; the render's own end fade (kick_render.cpp:233-235) is then put at
// the h end with fl from the h count, as in the short render. freq is cut too (the dirt reads it). Noise level 0: the plain render.
// sub: when not null, gets renderK(ph, NOTE_Q, true).samples (the h sub; one oscillator pass with the plain h main).
KickRender renderHMain(const KickParams& ph, const KickParams& po, Vec* sub) {
    // kick.js:544 lenS of the normalized length (kick_params.cpp:105: clamp 30..3000)
    // (renderK keeps a length above 3000 ms: the plugin h of a late hold dot or of the 1 s noise loop)
    auto lenS = [](double ms) { return static_cast<std::size_t>(std::max(1.0, jsRound((std::max(ms, 30.0) / 1000) * SR))); };
    const std::size_t n = lenS(ph.length);
    // the whole noise (C8) is not normalised over the buffer: the plain render
    if (!(ph.noise.level > 0) || ph.noise.whole || lenS(po.length) <= n) {
        if (!sub) return renderK(ph, NOTE_Q, false);
        MainSub both = renderKBoth(ph, NOTE_Q);
        *sub = std::move(both.sub.samples);
        return std::move(both.main);
    }
    if (sub) *sub = renderK(ph, NOTE_Q, true).samples;
    KickParams pl = ph;
    pl.length = po.length;
    KickRender r = renderK(pl, NOTE_Q, false);
    r.samples.resize(n);
    r.freq.resize(n);
    r.amp.resize(n);
    const int fl = static_cast<int>(std::min(jsRound(0.005 * SR), std::floor(static_cast<double>(n) * 0.1)));
    for (int i = 0; i < fl; i++) {
        float& v = r.samples[n - 1 - static_cast<std::size_t>(i)];
        v = static_cast<float>(v * endFade(i, fl));
    }
    return r;
}

// Page fxMaps heat (synth-fine.html:1899-1925): per ms the RMS of the added dirt over P (the clean render's peak), a box of
// +-10 ms around each ms, then clamp(x / 0.3, 0, 1) ^ 0.8. One value per ms (48 samples), ceil(n / 48) of them.
Vec dirtHeat(const Vec& dirt, double pk) {
    const std::size_t n = dirt.size(), spn = static_cast<std::size_t>(SP);
    const std::size_t ms = std::max<std::size_t>(1, (n + spn - 1) / spn);
    const double P = pk != 0 ? pk : 1;
    std::vector<double> cs(ms + 1, 0.0);
    for (std::size_t m = 0; m < ms; m++) {
        const std::size_t i0 = m * spn, i1 = std::min(n, i0 + spn);
        double q = 0;
        for (std::size_t i = i0; i < i1; i++) {
            const double v = dirt[i];
            q += v * v;
        }
        const double cnt = static_cast<double>(std::max<std::size_t>(1, i1 > i0 ? i1 - i0 : 0));
        cs[m + 1] = cs[m] + std::sqrt(q / cnt) / P;
    }
    Vec heat(ms);
    for (std::size_t m = 0; m < ms; m++) {
        const std::size_t lo = m > 10 ? m - 10 : 0, hi = std::min(ms, m + 11);
        const double h = (cs[hi] - cs[lo]) / static_cast<double>(hi - lo);
        heat[m] = static_cast<float>(std::pow(clamp(h / 0.3, 0, 1), 0.8));
    }
    return heat;
}

// takes.js dirtTakesM up to the master: the dirty o main, the melted dirty h main, the dirty loop, the clean subs
void dirtPre(const SoundSpec& spec, const KickParams& po, const KickParams& ph, int s0, int s1, double fh, PreMaster& pm) {
    const dirt::DirtParams set = dirtSet(spec);
    const bool sub = po.sub.level > 0;
    KickRender ro;
    if (sub) {
        MainSub both = renderKBoth(po, NOTE_Q);
        ro = std::move(both.main);
        pm.oSub = std::move(both.sub.samples);
    } else {
        ro = renderK(po, NOTE_Q, false);
    }
    const double pk = peakOf(ro.samples), tp = dTp(pk);
    dirt::DirtCtx c1;
    c1.freq = ro.freq.data();
    c1.freqLen = static_cast<int>(ro.freq.size());
    c1.truePeak = tp;
    dirt::DirtResult ex = dirt::processEx(ro.samples.data(), static_cast<int>(ro.samples.size()), set, c1);
    pm.heatMs = dirtHeat(ex.dirt, pk);   // before ex.samples is moved; ex.dirt is a separate vector
    pm.oMain = std::move(ex.samples);
    KickRender rh = renderHMain(ph, po, sub ? &pm.hSub : nullptr);   // PLAN 3.6: the noise layer renders h as long as o, cut back
    Vec& hb = rh.samples;
    melt(hb, s0, s1);
    if (sub) melt(pm.hSub, s0, s1);
    // same = { level: pk, gain: ex.gain, ceiling: pk, truePeak: tp }
    auto same = [&](dirt::DirtCtx& c) {
        c.level = pk;
        c.gain = ex.gain;
        c.ceiling = pk;
        c.truePeak = tp;
    };
    dirt::DirtCtx c2;
    c2.freq = rh.freq.data();
    c2.freqLen = static_cast<int>(rh.freq.size());
    same(c2);
    pm.hMain = dirt::processEx(hb.data(), static_cast<int>(hb.size()), set, c2).samples;
    dirt::DirtCtx c3;
    c3.note = fh;
    c3.loop = true;
    same(c3);
    pm.loopMain = dirt::processEx(hb.data() + s0, s1 - s0, set, c3).samples;
}

// takes.js plainTakesM up to the master: the clean renders, the loop cut is the melted hb[s0..s1]
void plainPre(const KickParams& po, const KickParams& ph, int s0, int s1, PreMaster& pm) {
    const bool sub = po.sub.level > 0;
    if (sub) {
        MainSub both = renderKBoth(po, NOTE_Q);
        pm.oMain = std::move(both.main.samples);
        pm.oSub = std::move(both.sub.samples);
    } else {
        pm.oMain = renderK(po, NOTE_Q, false).samples;
    }
    pm.hMain = renderHMain(ph, po, sub ? &pm.hSub : nullptr).samples;   // PLAN 3.6: the noise layer renders h as long as o, cut back
    melt(pm.hMain, s0, s1);
    if (sub) melt(pm.hSub, s0, s1);
    pm.loopMain.assign(pm.hMain.begin() + s0, pm.hMain.begin() + s1);
}

// takes.js heldLoop: the loop through Master.processEx(loop: true), the sub added outside at gs = hp.subGain, cross-faded
// into hp.out / hp.outR in place. cut = the loop main (s1 - s0), hs = the melted unscaled sub of h (empty = null).
// Returns y.subGain (meter loopSubGain). ms normalized.
double heldLoop(const MasterSettings& ms, MParts& hp, const float* cut, std::size_t cutN, const Vec& hs, double th, int s0, int s1) {
    const int Lp = s1 - s0;
    const std::size_t n = static_cast<std::size_t>(Lp);
    if (cutN != n) throw std::invalid_argument("heldLoop: the loop cut length differs from s1 - s0");
    const double gs = hp.subGain;
    std::vector<double> subcut;
    if (!hs.empty()) {
        subcut.resize(n);
        for (std::size_t i = 0; i < n; i++) subcut[i] = static_cast<double>(hs[static_cast<std::size_t>(s0) + i]) * gs;
    }
    const std::vector<double> x(cut, cut + n);
    master::Ctx c;
    c.sub = hs.empty() ? nullptr : subcut.data();
    c.parts = true;
    const master::Result y = master::processLoop(x.data(), n, ms, c);
    const Stereo st = stereoOf(ms);
    std::vector<double> lL(n), lR(st.stereo ? n : 0);
    for (std::size_t i = 0; i < n; i++) {
        const double sv = hs.empty() ? 0 : subcut[i];
        lL[i] = (st.mc ? 0.5 * (y.mainL[i] + y.mainR[i]) : y.mainL[i]) + sv;
        if (st.stereo) lR[i] = y.mainR[i] + sv;
    }
    Vec& h = hp.out;
    Vec& hR = hp.outR;
    const long long xa = static_cast<long long>(jsRound(th * SP)) + 48, xb = s0 - 48;
    for (long long i = xa; i < static_cast<long long>(h.size()); i++) {
        const double w = i >= xb ? 1 : static_cast<double>(i - xa) / static_cast<double>(xb - xa), ww = w * w * (3 - 2 * w);
        const std::size_t k = static_cast<std::size_t>((((i - s0) % Lp) + Lp) % Lp);
        float& hv = h[static_cast<std::size_t>(i)];
        hv = static_cast<float>(hv * (1 - ww) + lL[k] * ww);
        if (!hR.empty()) {
            float& rv = hR[static_cast<std::size_t>(i)];
            rv = static_cast<float>(rv * (1 - ww) + lR[k] * ww);
        }
    }
    return y.subGain;
}

}  // namespace

SoundParts renderSoundParts(const SoundSpec& spec, int q) {
    KickParams K = buildKick(spec);
    const double E = K.length;   // E = TF(st) = K.length (U2)
    K.length = E;                // TF(st)
    const Clean c = cleanParts(K, oversampleOf(q));
    std::optional<dirt::DirtResult> ex;
    const Vec* dirty = &c.body;
    if (spec.dirt.amount > 0) {
        const dirt::DirtParams set = dirtSet(spec);
        dirt::DirtCtx ctx;
        ctx.freq = c.freq.data();
        ctx.freqLen = static_cast<int>(c.freq.size());
        ctx.truePeak = dTp(c.pk);
        ex = dirt::processEx(c.body.data(), static_cast<int>(c.body.size()), set, ctx);
        dirty = &ex->samples;
    }
    const MParts p = masterParts(master::normalize(spec.master), *dirty, c.sub, true);
    SoundParts r;
    r.samples = cutTo(p.out, E);
    if (!p.outR.empty()) r.samplesR = cutTo(p.outR, E);
    r.main = cutTo(p.main, E);
    if (!p.mainR.empty()) r.mainR = cutTo(p.mainR, E);
    if (!p.sub.empty()) r.sub = cutTo(p.sub, E);
    r.peak = c.pk;
    r.subGain = p.subGain;
    return r;
}

std::vector<float> renderSound(const SoundSpec& spec, int q) { return renderSoundParts(spec, q).samples; }

PreMaster buildPreMaster(const SoundSpec& spec, int semi) {
    const KickParams K = buildKick(spec, semi);
    const double len = K.length;   // st.E
    const HoldGeom g = holdGeom(K, len, semi, markTime(spec, K));
    const double th = g.th;
    KickParams po = K;
    po.length = K.length;
    po.body.pitch = upPitch(K.body.pitch, g.ratio);
    KickParams ph = K;
    ph.length = (g.s1 + 480) / SP;
    ph.body.pitch = upPitch(cutAt(K.body.pitch, true, th), g.ratio);
    ph.body.amp = cutAt(K.body.amp, false, th);
    PreMaster pm;
    if (spec.dirt.amount > 0)
        dirtPre(spec, po, ph, g.s0, g.s1, g.fh, pm);
    else
        plainPre(po, ph, g.s0, g.s1, pm);

    const double gh = gAt(K, th), D = std::max(5.0, std::min(len - th, REL_MAX)), dt = 0.25;
    const int m = static_cast<int>(jsRound(D / dt)) + 1, wn = std::max(2, static_cast<int>(jsRound(std::min(6.0, D / 2) / dt)));
    Vec pad(static_cast<std::size_t>(m + 2 * wn), 0.0f), win(static_cast<std::size_t>(wn), 0.0f), rel(static_cast<std::size_t>(m + wn + 1), 0.0f);
    double ws = 0;
    for (int i = 0; i < wn; i++) pad[static_cast<std::size_t>(i)] = 1;   // .fill(1, 0, wn)
    for (int i = 0; i < m - 1; i++)
        pad[static_cast<std::size_t>(wn + i)] = static_cast<float>(gh > 0 ? clamp(gAt(K, th + (len - th) * i / (m - 1)) / gh, 0, 4) : 0);
    for (int j = 0; j < wn; j++) {
        win[static_cast<std::size_t>(j)] = static_cast<float>(1 - jsm::cos(2 * kPi * (j + 0.5) / wn));
        ws += win[static_cast<std::size_t>(j)];
    }
    for (std::size_t i = 0; i < rel.size(); i++) {
        double a = 0;
        for (int j = 0; j < wn; j++) a += static_cast<double>(win[static_cast<std::size_t>(j)]) * pad[i + static_cast<std::size_t>(j)];
        rel[i] = static_cast<float>(a / ws);
    }
    rel[0] = 1;
    rel.back() = 0;

    pm.semi = semi;
    pm.rel = std::move(rel);
    pm.th = th;
    pm.len = len;
    pm.relDur = static_cast<double>(pm.rel.size() - 1) * dt / 1000;
    pm.fh = g.fh;
    pm.err = g.err;
    pm.s0 = g.s0;
    pm.s1 = g.s1;
    pm.k = static_cast<int>(g.k);
    return pm;
}

double holdTimeOf(const SoundSpec& spec, int semi) {
    const KickParams K = buildKick(spec);
    return holdGeom(K, K.length, semi, markTime(spec, K)).th;
}

std::unique_ptr<NoteTake> finishTake(const PreMaster& pm, const master::MasterSettings& settings, TakeMeters* meters) {
    const MasterSettings ms = master::normalize(settings);   // Master.normalize(st.master)
    const MParts op = masterParts(ms, pm.oMain, pm.oSub, false);
    MParts hp = masterParts(ms, pm.hMain, pm.hSub, false);
    if (pm.loopIsH && (pm.s0 < 0 || pm.s1 < pm.s0 || static_cast<std::size_t>(pm.s1) > pm.hMain.size()))
        throw std::invalid_argument("finishTake: the loop indices are outside hMain");
    const float* loop = pm.loopIsH ? pm.hMain.data() + pm.s0 : pm.loopMain.data();   // the clean branch: hb[s0..s1]
    const std::size_t loopN = pm.loopIsH ? static_cast<std::size_t>(pm.s1 - pm.s0) : pm.loopMain.size();
    const double loopSubGain = heldLoop(ms, hp, loop, loopN, pm.hSub, pm.th, pm.s0, pm.s1);
    if (meters) {
        meters->subGain = hp.subGain;
        meters->subGainO = op.subGain;
        meters->loopSubGain = loopSubGain;
    }
    auto take = std::make_unique<NoteTake>();
    take->semi = pm.semi;
    take->o = cutTo(op.out, pm.len);
    if (!op.outR.empty()) take->oR = cutTo(op.outR, pm.len);
    take->h = std::move(hp.out);
    take->hR = std::move(hp.outR);
    take->rel = pm.rel;
    take->th = pm.th;
    take->len = pm.len;
    take->relDur = pm.relDur;
    take->fh = pm.fh;
    take->err = pm.err;
    take->s0 = pm.s0;
    take->s1 = pm.s1;
    take->k = pm.k;
    return take;
}

std::unique_ptr<NoteTake> buildNoteTake(const SoundSpec& spec, int semi) { return finishTake(buildPreMaster(spec, semi), spec.master); }

// ---- the PreMaster cache (NoteRenderer) ----

namespace {

std::size_t preMasterBytes(const PreMaster& pm) {
    std::size_t n = sizeof(PreMaster);
    for (const Vec* v : {&pm.oMain, &pm.oSub, &pm.hMain, &pm.hSub, &pm.loopMain, &pm.rel, &pm.heatMs}) n += v->capacity() * sizeof(float);
    return n;
}

void shrink(Vec& v) {
    if (v.capacity() != v.size()) v.shrink_to_fit();
}

}  // namespace

// The spec text that decides a PreMaster: master, outDb, playStyle, glide and release do not (buildPreMaster reads buildKick
// and dirtSet of the spec only), so they are reset to the defaults before writing. The layer sample is written as its hash
// (PLAN 3.6: toJson sampleAsHash), never as base64.
std::string preMasterKey(const SoundSpec& spec) {
    SoundSpec s = spec;
    s.master = master::MasterSettings();
    s.release = SoundSpec().release;   // the voice reads it at key up; the takes do not
    s.outDb = 0;
    s.playStyle = SoundSpec().playStyle;
    s.glide = SoundSpec().glide;
    return json::write(toJson(s, true));
}

NoteRenderer::NoteRenderer(std::size_t capBytes) : cap_(capBytes) {}

NoteRenderer::Stats NoteRenderer::stats() const {
    const std::lock_guard<std::mutex> lock(mu_);
    Stats st;
    st.hits = hits_;
    st.misses = misses_;
    st.bytes = bytes_;
    st.entries = map_.size();
    return st;
}

// A call with another spec key: it becomes current, the old current becomes previous, the entries of every other key go.
void NoteRenderer::switchKeyLocked(const std::string& key) {
    if (key == curKey_) return;
    prevKey_ = std::move(curKey_);
    curKey_ = key;
    for (auto it = map_.begin(); it != map_.end();) {
        if (it->first.first != curKey_ && it->first.first != prevKey_) {
            bytes_ -= it->second.bytes;
            it = map_.erase(it);
        } else {
            ++it;
        }
    }
}

// Drops entries while bytes > cap: first those of another spec key (stale), then the farthest from lastSemi, ties the oldest.
void NoteRenderer::evictLocked(const std::string& curKey, int lastSemi) {
    while (bytes_ > cap_ && !map_.empty()) {
        auto victim = map_.end();
        bool vStale = false;
        long long vDist = -1;
        for (auto it = map_.begin(); it != map_.end(); ++it) {
            const bool stale = it->first.first != curKey;
            const long long dist = std::llabs(static_cast<long long>(it->first.second) - lastSemi);
            bool better = victim == map_.end();
            if (!better) {
                if (stale != vStale) better = stale;
                else if (dist != vDist) better = dist > vDist;
                else better = it->second.seq < victim->second.seq;
            }
            if (better) {
                victim = it;
                vStale = stale;
                vDist = dist;
            }
        }
        bytes_ -= victim->second.bytes;
        map_.erase(victim);
    }
}

std::unique_ptr<NoteTake> NoteRenderer::operator()(const SoundSpec& spec, int semi) { return render(spec, semi, ViewSink()); }

std::unique_ptr<NoteTake> NoteRenderer::render(const SoundSpec& spec, int semi, const ViewSink& sink) {
    Key key(preMasterKey(spec), semi);
    std::shared_ptr<const PreMaster> pm;
    {
        const std::lock_guard<std::mutex> lock(mu_);
        switchKeyLocked(key.first);
        const auto it = map_.find(key);
        if (it != map_.end()) {
            ++hits_;
            pm = it->second.pm;
        } else {
            ++misses_;
        }
    }
    if (!pm) {
        auto built = std::make_shared<PreMaster>(buildPreMaster(spec, semi));
        if (spec.dirt.amount <= 0) {   // the clean branch: loopMain is a copy of hMain[s0..s1], keep it as indices
            built->loopIsH = true;
            Vec().swap(built->loopMain);
        }
        for (Vec* v : {&built->oMain, &built->oSub, &built->hMain, &built->hSub, &built->rel, &built->heatMs}) shrink(*v);
        pm = built;
        const std::lock_guard<std::mutex> lock(mu_);
        // another thread may have moved on by two spec keys while this one rendered: then the result is not stored
        if (key.first == curKey_ || key.first == prevKey_) {
            Entry e;
            e.pm = built;
            e.bytes = preMasterBytes(*built);
            e.seq = ++seq_;
            const auto ins = map_.try_emplace(key, e);
            if (ins.second) bytes_ += e.bytes;   // a concurrent render of the same note may have stored it first
            evictLocked(curKey_, semi);
        }
    }
    std::unique_ptr<NoteTake> take = finishTake(*pm, spec.master);
    if (sink && semi == 0 && take) sink(makeWaveView(*take, *pm, spec));
    return take;
}

RenderFn makeCachedRenderFn(std::size_t capBytes) {
    return [r = std::make_shared<NoteRenderer>(capBytes)](const SoundSpec& s, int semi) { return (*r)(s, semi); };
}

RenderFn makeCachedRenderFn(std::size_t capBytes, ViewSink sink) {
    return [r = std::make_shared<NoteRenderer>(capBytes), sink = std::move(sink)](const SoundSpec& s, int semi) {
        return r->render(s, semi, sink);
    };
}

}  // namespace bd
