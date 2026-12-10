#include "core/wave_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

#include "core/jsmath.h"
#include "core/kick_layers.h"
#include "core/kick_render.h"

namespace bd {

namespace {

constexpr std::size_t kSp = 48;            // samples per ms
constexpr double kSr = 48000.0;
constexpr double kPi = 3.141592653589793;

double clamp01(double x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }

double toDb(double lin) { return 20.0 * std::log10(std::max(lin, 1e-6)); }

// min/max of the left (and right when present) channel over blocks of 8 samples
void minMax8(const std::vector<float>& L, const std::vector<float>* R, std::vector<float>& mn, std::vector<float>& mx) {
    const std::size_t n = L.size(), nb = (n + 7) / 8, full = n / 8;
    mn.assign(nb, 0.f);
    mx.assign(nb, 0.f);
    const float* l = L.data();
    const float* r = R ? R->data() : nullptr;
    for (std::size_t b = 0; b < full; b++) {
        const float* p = l + b * 8;
        float lo = p[0], hi = p[0];
        for (int i = 1; i < 8; i++) {
            lo = std::min(lo, p[i]);
            hi = std::max(hi, p[i]);
        }
        if (r) {
            const float* q = r + b * 8;
            for (int i = 0; i < 8; i++) {
                lo = std::min(lo, q[i]);
                hi = std::max(hi, q[i]);
            }
        }
        mn[b] = lo;
        mx[b] = hi;
    }
    if (full < nb) {
        float lo = l[full * 8], hi = lo;
        for (std::size_t i = full * 8; i < n; i++) {
            lo = std::min(lo, l[i]);
            hi = std::max(hi, l[i]);
            if (r) {
                lo = std::min(lo, r[i]);
                hi = std::max(hi, r[i]);
            }
        }
        mn[full] = lo;
        mx[full] = hi;
    }
}

// The min/max over groups of `k` entries of a finer level (exact: the min of mins, the max of maxes)
void coarsen(const std::vector<float>& mn, const std::vector<float>& mx, std::size_t k, std::vector<float>& omn, std::vector<float>& omx) {
    const std::size_t nb = (mn.size() + k - 1) / k;
    omn.assign(nb, 0.f);
    omx.assign(nb, 0.f);
    for (std::size_t b = 0; b < nb; b++) {
        const std::size_t i0 = b * k, i1 = std::min(mn.size(), i0 + k);
        float lo = mn[i0], hi = mx[i0];
        for (std::size_t i = i0 + 1; i < i1; i++) {
            lo = std::min(lo, mn[i]);
            hi = std::max(hi, mx[i]);
        }
        omn[b] = lo;
        omx[b] = hi;
    }
}

// Page fxMaps flat tops (synth-fine.html:1912-1918) on one channel, per ms: how long the wave stays within a tenth of its local
// peak (window +-10 ms); max of the top and the bottom share. The window edges are ms edges, so the local max/min come from the
// per-ms blocks. up (optional, same size): the share of the top in the two, (pT + .05) / (pT + pB + .1), 0.5 where neither.
std::vector<float> flatMs(const std::vector<float>& x, const std::vector<float>& bmn, const std::vector<float>& bmx, double P,
                          std::vector<float>* up = nullptr) {
    const std::size_t n = x.size(), ms = (n + kSp - 1) / kSp;
    std::vector<float> out(ms, 0.f);
    if (up) up->assign(ms, 0.5f);
    for (std::size_t m = 0; m < ms; m++) {
        const std::size_t m0 = m > 10 ? m - 10 : 0, m1 = std::min(ms, m + 11);
        float a = 0.f, b = 0.f;   // the page starts both at 0: a >= 0 >= b
        for (std::size_t k = m0; k < m1; k++) {
            a = std::max(a, bmx[k]);
            b = std::min(b, bmn[k]);
        }
        if (!(a - b > 0.04 * P)) continue;
        const std::size_t i0 = m0 * kSp, i1 = std::min(n, m1 * kSp);
        const float ta = 0.9f * a, tb = 0.9f * b;
        int c1 = 0, c2 = 0;
        const float* d = x.data();
        for (std::size_t i = i0; i < i1; i++) {
            c1 += d[i] >= ta;
            c2 += d[i] <= tb;
        }
        const double cnt = static_cast<double>(i1 - i0);
        const double pT = clamp01((2 * c1 / cnt - 0.5) / 0.4), pB = clamp01((2 * c2 / cnt - 0.5) / 0.4);
        out[m] = static_cast<float>(std::max(pT, pB));
        if (up) (*up)[m] = static_cast<float>((pT + 0.05) / (pT + pB + 0.1));
    }
    return out;
}

// 161 points 20 Hz..20 kHz (log), the Goertzel power of the Hann-windowed first 8192 samples. Each point = the energy of a band of
// constant relative width (the power times f, as the page's fSpectrum, synth-fine.html:1587-1589). Max = -6 dB; silence = -120.
void spectrum(const std::vector<float>& x, std::array<float, 161>& out) {
    const std::size_t N = std::min<std::size_t>(8192, x.size());
    out.fill(-120.f);
    if (N < 16) return;
    std::vector<double> w(N);
    for (std::size_t i = 0; i < N; i++) w[i] = x[i] * (0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(N - 1)));
    double pw[161];
    constexpr int kLanes = 4;
    for (int i0 = 0; i0 < 161; i0 += kLanes) {
        double coef[kLanes], s1[kLanes] = {}, s2[kLanes] = {}, f[kLanes];
        for (int l = 0; l < kLanes; l++) {
            f[l] = 20.0 * std::pow(1000.0, std::min(160, i0 + l) / 160.0);
            coef[l] = 2.0 * std::cos(2 * kPi * f[l] / kSr);
        }
        for (std::size_t i = 0; i < N; i++) {
            const double v = w[i];
            for (int l = 0; l < kLanes; l++) {
                const double s0 = v + coef[l] * s1[l] - s2[l];
                s2[l] = s1[l];
                s1[l] = s0;
            }
        }
        for (int l = 0; l < kLanes && i0 + l < 161; l++)
            pw[i0 + l] = (s1[l] * s1[l] + s2[l] * s2[l] - coef[l] * s1[l] * s2[l]) * f[l];
    }
    double mx = 0;
    for (int i = 0; i < 161; i++) mx = std::max(mx, pw[i]);
    if (!(mx > 1e-20)) return;
    for (int i = 0; i < 161; i++) out[static_cast<std::size_t>(i)] = static_cast<float>(10.0 * std::log10(std::max(pw[i], 1e-30) / mx) - 6.0);
}

// Page cPeaks (synth-fine.html:1627-1631): the peak of every half wave above 0.02, in dB; here the 24 loudest, loudest first.
std::vector<float> inputPeaks(const std::vector<float>& x) {
    std::vector<float> db;
    float pk = 0;
    int sg = 0;
    for (std::size_t i = 0; i < x.size(); i++) {
        const float v = x[i];
        const int s = v < 0 ? -1 : 1;
        if (s != sg) {
            if (pk > 0.02f) db.push_back(static_cast<float>(toDb(pk)));
            pk = 0;
            sg = s;
        }
        const float a = v < 0 ? -v : v;
        if (a > pk) pk = a;
    }
    if (pk > 0.02f) db.push_back(static_cast<float>(toDb(pk)));
    const std::size_t keep = std::min<std::size_t>(24, db.size());
    std::partial_sort(db.begin(), db.begin() + static_cast<std::ptrdiff_t>(keep), db.end(), std::greater<float>());
    db.resize(keep);
    return db;
}

}  // namespace

namespace {

// levels, topMs, botMs and peakDb of v.played (and v.playedR)
void playedLevels(WaveView& v) {
    const std::vector<float>& L = v.played;
    const std::size_t n = L.size();
    const std::vector<float>* R = (!v.playedR.empty() && v.playedR.size() == n) ? &v.playedR : nullptr;
    constexpr int steps[3] = {8, 64, 512};
    for (std::size_t k = 0; k < 3; k++) {
        v.levels[k].step = steps[k];
        v.levels[k].mn.clear();
        v.levels[k].mx.clear();
    }
    v.topMs.clear();
    v.botMs.clear();
    if (n > 0) {
        minMax8(L, R, v.levels[0].mn, v.levels[0].mx);
        coarsen(v.levels[0].mn, v.levels[0].mx, 8, v.levels[1].mn, v.levels[1].mx);
        coarsen(v.levels[1].mn, v.levels[1].mx, 8, v.levels[2].mn, v.levels[2].mx);
        coarsen(v.levels[0].mn, v.levels[0].mx, kSp / 8, v.botMs, v.topMs);   // 48 = 6 blocks of 8
    }
    float peak = 0;
    for (std::size_t b = 0; b < v.levels[2].mn.size(); b++) peak = std::max({peak, std::fabs(v.levels[2].mn[b]), std::fabs(v.levels[2].mx[b])});
    v.peakDb = peak > 1e-6f ? 20.f * std::log10(peak) : -120.f;
    // loudMs: the largest |sample| in the ms blocks m - 6 .. m + 6 over the peak (the shake under the playhead, part5i-fx loud)
    const std::size_t ms = v.topMs.size();
    v.loudMs.assign(ms, 0.f);
    if (ms > 0 && peak > 1e-6f) {
        constexpr std::size_t w = 6;
        for (std::size_t m = 0; m < ms; m++) {
            float a = 0;
            for (std::size_t k = m > w ? m - w : 0, e = std::min(ms, m + w + 1); k < e; k++)
                a = std::max({a, std::fabs(v.topMs[k]), std::fabs(v.botMs[k])});
            v.loudMs[m] = std::min(1.f, a / peak);
        }
    }
}

void setPlayed(WaveView& v, Played&& p) {
    v.played = std::move(p.L);
    v.playedR = std::move(p.R);
    v.playedEndMs = static_cast<double>(v.played.size()) / static_cast<double>(kSp);
    playedLevels(v);
}

bool sameVec(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

bool sameTake(const NoteTake& a, const NoteTake& b) {
    return a.semi == b.semi && a.th == b.th && a.len == b.len && a.relDur == b.relDur && a.fh == b.fh && a.err == b.err && a.s0 == b.s0 &&
           a.s1 == b.s1 && a.k == b.k && sameVec(a.o, b.o) && sameVec(a.oR, b.oR) && sameVec(a.h, b.h) && sameVec(a.hR, b.hR) &&
           sameVec(a.rel, b.rel);
}

// Per ms max / min of one signal (no R).
WaveView::Stem stemOf(const std::vector<float>& x) {
    WaveView::Stem s;
    if (x.empty()) return s;
    std::vector<float> mn, mx;
    minMax8(x, nullptr, mn, mx);
    coarsen(mn, mx, kSp / 8, s.botMs, s.topMs);
    return s;
}

// The memo of makeWaveView (PLAN C6: the cache hit calls it again with the same take). Content keyed, so it is right for any
// caller; a few entries, shared by every instance of the process. The lock is held only around the lists, never in a render.
// played part: the take copy, played, playedR, playedEndMs, playedOpts, levels, topMs, botMs, peakDb.
struct PlayedMemo {
    PlayedOpts opts;
    std::shared_ptr<const WaveView> part;
};
struct StemMemo {
    std::string key;
    std::size_t n = 0;   // pm.oMain size
    std::shared_ptr<const std::array<WaveView::Stem, 5>> stems;
};
constexpr std::size_t kMemo = 4;
std::mutex gMemoMu;
std::vector<PlayedMemo> gPlayed;   // newest last
std::vector<StemMemo> gStems;

template <class T>
void remember(std::vector<T>& list, T&& e) {
    if (list.size() >= kMemo) list.erase(list.begin());
    list.push_back(std::move(e));
}

std::shared_ptr<const WaveView> findPlayed(const NoteTake& take, const PlayedOpts& opts) {
    std::vector<PlayedMemo> list;
    {
        const std::lock_guard<std::mutex> lock(gMemoMu);
        list = gPlayed;   // a few shared_ptr copies; the compare runs without the lock
    }
    for (auto it = list.rbegin(); it != list.rend(); ++it)
        if (it->opts == opts && sameTake(*it->part->take, take)) return it->part;
    return nullptr;
}

std::shared_ptr<const std::array<WaveView::Stem, 5>> findStems(const std::string& key, std::size_t n) {
    const std::lock_guard<std::mutex> lock(gMemoMu);
    for (auto it = gStems.rbegin(); it != gStems.rend(); ++it)
        if (it->n == n && it->key == key) return it->stems;
    return nullptr;
}

// The take copy found again (same bits), so a new opts on the same take does not copy it once more.
std::shared_ptr<const NoteTake> findTake(const NoteTake& take) {
    std::vector<PlayedMemo> list;
    {
        const std::lock_guard<std::mutex> lock(gMemoMu);
        list = gPlayed;
    }
    for (auto it = list.rbegin(); it != list.rend(); ++it)
        if (sameTake(*it->part->take, take)) return it->part->take;
    return nullptr;
}

// A render of the sound path (NOTE_Q 2 of core/sound.cpp, noLimit as every render there, U3) with mutes, cut at maxMs. A cut
// render is the start of the full one (every stage before the end fade runs forward in time) as long as the end fade (the last
// 5 ms) falls where the lane is already silent: the callers add a margin after the lane's own end.
std::vector<float> renderLane(const KickParams& K, const RenderOpts::Mute& mute, double maxMs) {
    RenderOpts o;
    o.oversample = 2;
    o.noLimit = true;
    o.mute = mute;
    o.maxMs = maxMs;
    return render(K, o).samples;
}

constexpr double kCutMarginMs = 20;   // after a short lane's end: the decimation and filter ring-out plus the 5 ms end fade

}  // namespace

struct WaveView::StemSource {
    SoundSpec spec;
    std::string key;           // preMasterKey(spec)
    std::size_t n = 0;         // the PreMaster's oMain size
    std::vector<float> oSub;   // the PreMaster's oSub
};

namespace {

// stemSignals on its parts: cleanMain = the clean main (no dirt: the PreMaster's oMain) or nullptr (rendered again here)
std::array<std::vector<float>, 5> stemsOf(const SoundSpec& spec, const std::vector<float>* cleanMain, const std::vector<float>& oSub,
                                          std::size_t n);

std::shared_ptr<const std::array<WaveView::Stem, 5>> buildStems(const SoundSpec& spec, const std::vector<float>* cleanMain,
                                                                const std::vector<float>& oSub, std::size_t n, const std::string& key) {
    const auto sig = stemsOf(spec, cleanMain, oSub, n);
    auto made = std::make_shared<std::array<WaveView::Stem, 5>>();
    for (std::size_t k = 0; k < 5; k++) (*made)[k] = stemOf(sig[k]);
    const std::lock_guard<std::mutex> lock(gMemoMu);
    remember(gStems, StemMemo{key, n, made});
    return made;
}

}  // namespace

std::array<std::vector<float>, 5> stemSignals(const PreMaster& pm, const SoundSpec& spec) {
    return stemsOf(spec, spec.dirt.amount > 0 ? nullptr : &pm.oMain, pm.oSub, pm.oMain.size());
}

namespace {

std::array<std::vector<float>, 5> stemsOf(const SoundSpec& spec, const std::vector<float>* cleanMain, const std::vector<float>& oSub,
                                          std::size_t n) {
    std::array<std::vector<float>, 5> out;
    for (auto& x : out) x.assign(n, 0.f);
    if (n == 0) return out;
    const KickParams K = buildKick(spec, 0);
    const double fullMs = K.length;
    RenderOpts::Mute clickOnly;   // the tick and the sample ride on the click
    clickOnly.body = clickOnly.noise = clickOnly.sub = clickOnly.rumble = true;
    // the clean sum of the main (no sub): the PreMaster's own when there is no dirt, else the clean render again (root: po == K)
    std::vector<float> sumOwn;
    if (!cleanMain) {
        RenderOpts::Mute m;
        m.sub = true;
        sumOwn = renderLane(K, m, fullMs);
        sumOwn.resize(n, 0.f);
    }
    const std::vector<float>& sum = cleanMain ? *cleanMain : sumOwn;
    std::vector<double> rest(sum.begin(), sum.end());   // the sum minus every layer = the body
    auto put = [&](std::vector<float>& dst, const std::vector<float>& x, double g) {
        const std::size_t m = std::min(n, x.size());
        for (std::size_t i = 0; i < m; i++) {
            rest[i] -= x[i];
            dst[i] = static_cast<float>(x[i] / g);
        }
    };
    // the click: the synth tick (kick_render.cpp: ceil(1.4 x decay) long from its offset), or a Captured click (the sample of
    // the page path)
    if (K.click.level > 0 && K.click.source == ClickSource::Synth) {
        KickParams k = K;
        k.sample.level = 0;
        put(out[WaveView::tick], renderLane(k, clickOnly, K.click.offset + 1.4 * K.click.synth.decay + kCutMarginMs), K.click.level);
    } else if (K.click.level > 0 && K.click.source == ClickSource::Captured && K.click.captured) {
        KickParams k = K;
        k.sample.level = 0;
        put(out[WaveView::sample], renderLane(k, clickOnly, K.click.offset + K.click.captured->pcm.size() / 48.0 + kCutMarginMs),
            K.click.level);
    }
    // the sample lane of the plugin path
    if (K.sample.level > 0 && K.sample.captured) {
        KickParams k = K;
        k.click.level = 0;
        put(out[WaveView::sample], renderLane(k, clickOnly, K.sample.offset + K.sample.captured->pcm.size() / 48.0 + kCutMarginMs),
            K.sample.level);
    }
    // the noise as the render adds it (kick_render.cpp: renderNoise, the EQ at 48 kHz, the out gain, the end fade), whole length
    if (K.noise.level > 0) {
        std::vector<double> g = renderNoise(K.noise, static_cast<int>(n));
        if (K.mixed) noiseLaneFades(g, K.noise, static_cast<int>(n));  // the plugin path edges, as kick_render.cpp tail
        if (!g.empty()) {
            eqRun48(K.eq, g.data(), g.size());
            const double og = jsm::pow(10, K.out.gain / 20);
            const int fl = static_cast<int>(std::min(jsRound(0.005 * kSr), std::floor(static_cast<double>(n) * 0.1)));
            std::vector<float> x(n);
            for (std::size_t i = 0; i < n; i++) x[i] = static_cast<float>(g[i] * og);
            for (int i = 0; i < fl; i++) {
                float& v = x[n - 1 - static_cast<std::size_t>(i)];
                v = static_cast<float>(v * (0.5 - 0.5 * jsm::cos((kPi * i) / fl)));
            }
            put(out[WaveView::noise], x, K.noise.level);
        }
    }
    if (K.body.level > 0)
        for (std::size_t i = 0; i < n; i++) out[WaveView::body][i] = static_cast<float>(rest[i] / K.body.level);
    if (K.sub.level > 0 && !oSub.empty()) {
        const std::size_t m = std::min(n, oSub.size());
        for (std::size_t i = 0; i < m; i++) out[WaveView::sub][i] = static_cast<float>(oSub[i] / K.sub.level);
    }
    return out;
}

}  // namespace

std::shared_ptr<const WaveView> withStems(const WaveView& view) {
    auto v = std::make_shared<WaveView>(view);
    if (!view.stemsPending || !view.stemSource) return v;
    const WaveView::StemSource& src = *view.stemSource;
    auto stems = findStems(src.key, src.n);
    if (!stems) stems = buildStems(src.spec, nullptr, src.oSub, src.n, src.key);
    v->stems = *stems;
    v->stemsPending = false;
    v->stemSource.reset();
    return v;
}

std::shared_ptr<const WaveView> withRelease(const WaveView& view, double relMs, double relC, const std::vector<RelPt>& pts) {
    auto v = std::make_shared<WaveView>(view);
    if (!view.take) return v;
    v->playedOpts.relMs = relMs;
    v->playedOpts.relC = relC;
    v->playedOpts.relPts = pts;
    setPlayed(*v, renderPlayed(*view.take, v->playedOpts));
    return v;
}

std::shared_ptr<const WaveView> makeWaveView(const NoteTake& take, const PreMaster& pm, const SoundSpec& spec) {
    auto v = std::make_shared<WaveView>();
    v->generation = take.generation;
    v->lenMs = take.len;
    v->thMs = take.th;
    v->raw = take.o;
    const std::vector<float>& L = take.o;
    const std::size_t n = L.size();

    // played (PLAN C6), from the memo when this take was played the same way before
    const PlayedOpts opts = playedOptsOf(spec, take.th);
    if (auto part = findPlayed(take, opts)) {
        v->take = part->take;
        v->played = part->played;
        v->playedR = part->playedR;
        v->playedEndMs = part->playedEndMs;
        v->levels = part->levels;
        v->topMs = part->topMs;
        v->botMs = part->botMs;
        v->loudMs = part->loudMs;
        v->peakDb = part->peakDb;
    } else {
        v->take = findTake(take);
        if (!v->take) v->take = copyTake(take);
        setPlayed(*v, renderPlayed(*v->take, opts));
        auto memo = std::make_shared<WaveView>();
        memo->take = v->take;
        memo->played = v->played;
        memo->playedR = v->playedR;
        memo->playedEndMs = v->playedEndMs;
        memo->levels = v->levels;
        memo->topMs = v->topMs;
        memo->botMs = v->botMs;
        memo->loudMs = v->loudMs;
        memo->peakDb = v->peakDb;
        const std::lock_guard<std::mutex> lock(gMemoMu);
        remember(gPlayed, PlayedMemo{opts, std::move(memo)});
    }
    v->playedOpts = opts;

    // the MIX stems, from the memo when this PreMaster key had them before
    const std::string key = preMasterKey(spec);
    const bool dirty = spec.dirt.amount > 0;
    const std::size_t nMain = pm.oMain.size();
    auto stems = findStems(key, nMain);
    if (!stems && (!dirty || static_cast<double>(nMain) / static_cast<double>(kSp) <= kStemsInlineMs))
        stems = buildStems(spec, dirty ? nullptr : &pm.oMain, pm.oSub, nMain, key);
    if (stems) {
        v->stems = *stems;
    } else {
        auto src = std::make_shared<WaveView::StemSource>();
        src->spec = spec;
        src->key = key;
        src->n = nMain;
        src->oSub = pm.oSub;
        v->stemSource = std::move(src);
        v->stemsPending = true;
    }

    // heat and bite of o (the flat tops are measured on the left channel of raw alone)
    const std::size_t ms = (n + kSp - 1) / kSp;
    if (spec.dirt.amount > 0 && !pm.heatMs.empty() && ms > 0) {
        v->heatMs.assign(ms, 0.f);
        std::copy_n(pm.heatMs.begin(), std::min(ms, pm.heatMs.size()), v->heatMs.begin());
        std::vector<float> lmn, lmx, fmn, fmx;
        minMax8(L, nullptr, lmn, lmx);
        coarsen(lmn, lmx, kSp / 8, fmn, fmx);
        float pl = 0;
        for (std::size_t m = 0; m < ms; m++) pl = std::max({pl, std::fabs(fmn[m]), std::fabs(fmx[m])});
        const std::vector<float> flat = flatMs(L, fmn, fmx, pl > 0 ? pl : 1.0, &v->biteUpMs);
        v->biteMs.resize(ms);
        for (std::size_t m = 0; m < ms; m++) {
            const double h = v->heatMs[m];
            v->biteMs[m] = static_cast<float>(clamp01(std::max(0.7 * flat[m], 0.55 * h * h)));
        }
    }
    spectrum(L, v->specDb);
    v->inPeakDb = inputPeaks(pm.oMain);
    return v;
}

}  // namespace bd
