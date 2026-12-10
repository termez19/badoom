#include "core/voice/played_render.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/curves.h"
#include "core/take_source.h"
#include "core/voice/voice_engine.h"

namespace bd {

namespace {

constexpr double kSp = 48.0;          // samples per ms
constexpr int kBlock = 512;
constexpr int64_t kMaxSamples = 30 * 48000;   // a safety stop: no picture is longer than 30 s

// Only this take, for the root semi; anything else is not there (nullptr).
class OneTake final : public TakeSource {
public:
    explicit OneTake(const NoteTake& t) : t_(t) {}
    const NoteTake* acquire(int semi, double& rateCorr) noexcept override {
        if (semi != t_.semi) return nullptr;
        rateCorr = 1.0;
        return &t_;
    }
    void release(const NoteTake*) noexcept override {}
    void request(int) noexcept override {}

private:
    const NoteTake& t_;
};

}  // namespace

double playedPlatMs(double) { return 0.0; }

double sustainLevelOf(const SoundSpec& spec, double thMs) {
    const std::vector<Dot>& a = spec.amp;
    const std::size_t n = a.size();
    if (n == 0) return 0.0;
    double g;
    if (spec.ampHold >= 1 && static_cast<std::size_t>(spec.ampHold) < n) {
        g = a[static_cast<std::size_t>(spec.ampHold)].v;
    } else if (thMs <= a[0].t) {
        g = a[0].v;
    } else if (thMs >= a[n - 1].t) {
        g = a[n - 1].v;
    } else {
        std::size_t s = 0;
        while (s < n - 2 && thMs >= a[s + 1].t) s++;
        const double d = a[s + 1].t - a[s].t, x = d > 0 ? (thMs - a[s].t) / d : 1.0;
        g = a[s].v + (a[s + 1].v - a[s].v) * dsp::curveY(x, a[s].c);
    }
    return std::min(1.0, std::max(0.0, g));
}

PlayedOpts playedOptsOf(const SoundSpec& spec, double thMs) {
    PlayedOpts o;
    o.style = spec.playStyle;
    o.relTime = true;
    o.relMs = spec.release.ms;
    o.relC = spec.release.c;
    o.triggerRelease = true;
    o.platMs = playedPlatMs(sustainLevelOf(spec, thMs));
    o.relPts = spec.release.pts;
    return o;
}

std::shared_ptr<const NoteTake> copyTake(const NoteTake& t) {
    auto c = std::make_shared<NoteTake>();
    c->semi = t.semi;
    c->o = t.o;
    c->h = t.h;
    c->oR = t.oR;
    c->hR = t.hR;
    c->rel = t.rel;
    c->th = t.th;
    c->len = t.len;
    c->relDur = t.relDur;
    c->fh = t.fh;
    c->err = t.err;
    c->s0 = t.s0;
    c->s1 = t.s1;
    c->k = t.k;
    c->generation = t.generation;
    return c;
}

Played renderPlayed(const NoteTake& take, const PlayedOpts& opts) {
    OneTake src(take);
    VoiceEngine engine;
    engine.prepare(48000.0, kBlock);
    engine.setSource(&src);
    engine.setGlide(GlideMode::off, 0.0);
    engine.setPlayStyle(opts.style);
    engine.setRelease(opts.relTime, opts.relMs, opts.relC, opts.relPts.data(), static_cast<int>(opts.relPts.size()));
    engine.setTriggerRelease(opts.triggerRelease);

    Played out;
    const bool note = opts.style == PlayStyle::note;
    if (note) out.keyUp = std::max<int64_t>(0, std::llround((take.th + std::max(0.0, opts.platMs)) * kSp));
    const int midi = VoiceEngine::kRootNote + take.semi;

    // a first guess of the length, grown block by block while the voice sounds
    std::vector<float> L, R;
    const double guessMs = take.th + (note ? opts.platMs : 0.0) + std::max(opts.relMs, take.len - take.th) + 50.0;
    const std::size_t guess = static_cast<std::size_t>(std::max(1.0, guessMs) * kSp) + kBlock;
    L.reserve(guess);
    R.reserve(guess);
    bool offSent = !note;
    int64_t pos = 0;
    for (; pos < kMaxSamples; pos += kBlock) {
        if (pos == 0) engine.noteOn(midi, 0);
        if (!offSent && out.keyUp < pos + kBlock) {
            engine.noteOff(midi, static_cast<int>(out.keyUp - pos));
            offSent = true;
        }
        const std::size_t at = L.size();
        L.resize(at + kBlock);
        R.resize(at + kBlock);
        engine.process(L.data() + at, R.data() + at, kBlock);
        if (offSent && !engine.active()) break;
    }
    engine.reset();
    engine.setSource(nullptr);

    // cut after the first silent sample that follows the sound
    std::size_t last = 0;   // one past the last non-zero sample
    for (std::size_t i = L.size(); i > 0; i--) {
        if (L[i - 1] != 0.0f || R[i - 1] != 0.0f) {
            last = i;
            break;
        }
    }
    const std::size_t n = std::min(L.size(), last + 1);
    L.resize(n);
    R.resize(n);
    out.L = std::move(L);
    if (!take.oR.empty() || !take.hR.empty()) out.R = std::move(R);
    return out;
}

}  // namespace bd
