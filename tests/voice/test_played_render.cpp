// The played picture of the root note (core/voice/played_render.h, PLAN v3.1 C6): one press of the root key run offline through
// a VoiceEngine; it must be the engine's output bit for bit and end on exactly 0.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take_source.h"
#include "core/voice/played_render.h"
#include "core/voice/voice_engine.h"

namespace {

bd::SoundSpec specFrom(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    return bd::fromJson(v);
}

class Src final : public bd::TakeSource {
public:
    explicit Src(const bd::NoteTake& t) : t_(t) {}
    const bd::NoteTake* acquire(int semi, double& rateCorr) noexcept override {
        if (semi != t_.semi) return nullptr;
        rateCorr = 1.0;
        return &t_;
    }
    void release(const bd::NoteTake*) noexcept override {}
    void request(int) noexcept override {}

private:
    const bd::NoteTake& t_;
};

// The same press played straight on a VoiceEngine, in blocks of `block` samples, `total` samples long.
void directRun(const bd::NoteTake& take, const bd::PlayedOpts& o, int64_t keyUp, int block, int64_t total, std::vector<float>& L,
               std::vector<float>& R) {
    Src src(take);
    bd::VoiceEngine e;
    e.prepare(48000.0, block);
    e.setSource(&src);
    e.setGlide(bd::GlideMode::off, 0.0);
    e.setPlayStyle(o.style);
    e.setRelease(o.relTime, o.relMs, o.relC, o.relPts.data(), static_cast<int>(o.relPts.size()));
    e.setTriggerRelease(o.triggerRelease);
    L.assign(static_cast<std::size_t>(total), 1.0f);
    R.assign(static_cast<std::size_t>(total), 1.0f);
    const int midi = bd::VoiceEngine::kRootNote + take.semi;
    for (int64_t pos = 0; pos < total; pos += block) {
        const int n = static_cast<int>(std::min<int64_t>(block, total - pos));
        if (pos == 0) e.noteOn(midi, 0);
        if (keyUp >= pos && keyUp < pos + n) e.noteOff(midi, static_cast<int>(keyUp - pos));
        e.process(L.data() + pos, R.data() + pos, n);
    }
    e.reset();
    e.setSource(nullptr);
}

// played == the direct run (blocks of 480, not 512), and the direct run is 0 after it
void checkSame(const bd::NoteTake& take, const bd::PlayedOpts& o) {
    const bd::Played p = bd::renderPlayed(take, o);
    REQUIRE(p.L.size() > 2);
    const int64_t n = static_cast<int64_t>(p.L.size());
    std::vector<float> L, R;
    directRun(take, o, p.keyUp, 480, n + 48000, L, R);
    const bool stereo = !p.R.empty();
    CHECK(stereo == (!take.oR.empty() || !take.hR.empty()));
    bool same = true, after = true;
    for (int64_t i = 0; i < n; i++) {
        const float r = stereo ? p.R[static_cast<std::size_t>(i)] : p.L[static_cast<std::size_t>(i)];
        if (std::memcmp(&L[static_cast<std::size_t>(i)], &p.L[static_cast<std::size_t>(i)], sizeof(float)) != 0 ||
            std::memcmp(&R[static_cast<std::size_t>(i)], &r, sizeof(float)) != 0)
            same = false;
    }
    for (std::size_t i = static_cast<std::size_t>(n); i < L.size(); i++)
        if (L[i] != 0.0f || R[i] != 0.0f) after = false;
    CHECK(same);
    CHECK(after);
    // ends on exactly one 0: the sample before it sounds
    CHECK(p.L.back() == 0.0f);
    if (stereo) CHECK(p.R.back() == 0.0f);
    CHECK((p.L[p.L.size() - 2] != 0.0f || (stereo && p.R[p.R.size() - 2] != 0.0f)));
    CHECK(p.endMs() == static_cast<double>(p.L.size()) / 48.0);
}

}  // namespace

TEST_CASE("played_render_plat_and_sustain_level", "[played_render]") {
    // owner v11c: no held stretch, the key goes up at the hold whatever the sustain level
    CHECK(bd::playedPlatMs(0.0) == 0.0);
    CHECK(bd::playedPlatMs(0.02) == 0.0);
    CHECK(bd::playedPlatMs(0.04) == 0.0);
    CHECK(bd::playedPlatMs(0.9) == 0.0);
    CHECK(bd::playedPlatMs(-1.0) == 0.0);
    const bd::SoundSpec f = bd::factory808();
    REQUIRE(f.ampHold == 1);
    CHECK(bd::sustainLevelOf(f, 200.0) == f.amp[1].v);
    // no mark: the amp curve at th (a straight segment here: c 0)
    bd::SoundSpec s = f;
    s.ampHold = -1;
    s.amp = {{0, 1, 0}, {100, 0.5, 0}, {300, 0, 0}};
    CHECK(std::fabs(bd::sustainLevelOf(s, 50.0) - 0.75) < 1e-12);
    CHECK(bd::sustainLevelOf(s, 400.0) == 0.0);
    const bd::PlayedOpts o = bd::playedOptsOf(f, 200.0);
    CHECK(o.style == f.playStyle);
    CHECK(o.relTime);
    CHECK(o.triggerRelease);
    CHECK(o.relMs == f.release.ms);
    CHECK(o.relC == f.release.c);
    CHECK(o.platMs == 0.0);
    CHECK(o.relPts.empty());
    // the release points of the spec go into the options
    bd::SoundSpec sp = f;
    sp.release.pts = {{0.4, 0.5, 0.1}, {0.7, 0.2, 0.0}};
    CHECK(bd::playedOptsOf(sp, 200.0).relPts == sp.release.pts);
}

TEST_CASE("played_render_copy_take_is_the_same_take", "[played_render]") {
    const auto t = bd::buildNoteTake(bd::factory808(), 0);
    const auto c = bd::copyTake(*t);
    CHECK(c->o == t->o);
    CHECK(c->h == t->h);
    CHECK(c->oR == t->oR);
    CHECK(c->hR == t->hR);
    CHECK(c->rel == t->rel);
    CHECK(c->th == t->th);
    CHECK(c->len == t->len);
    CHECK(c->s0 == t->s0);
    CHECK(c->s1 == t->s1);
    CHECK(c->k == t->k);
    CHECK(c->users.load() == 0);
}

TEST_CASE("played_render_equals_the_engine_bit_for_bit_note", "[played_render]") {
    const bd::SoundSpec spec = bd::factory808();
    const auto take = bd::buildNoteTake(spec, 0);
    bd::PlayedOpts o = bd::playedOptsOf(spec, take->th);
    REQUIRE(o.style == bd::PlayStyle::note);
    checkSame(*take, o);
    // the key goes up at th (no held stretch, owner v11c), then the release: the sound lasts about th + release
    const bd::Played p = bd::renderPlayed(*take, o);
    CHECK(p.keyUp == std::llround(take->th * 48.0));
    CHECK(p.endMs() >= take->th + o.relMs - 1.0);
    CHECK(p.endMs() <= take->th + o.relMs + 2.0);
    // a held stretch asked for by the options is still played (platMs stays a field)
    bd::PlayedOpts held = o;
    held.platMs = 250.0;
    const bd::Played ph = bd::renderPlayed(*take, held);
    CHECK(ph.keyUp == std::llround((take->th + 250.0) * 48.0));
    CHECK(ph.endMs() >= take->th + 250.0 + o.relMs - 1.0);
    checkSame(*take, held);
    // release points: bit for bit the engine too, and not the plain bend
    bd::PlayedOpts pts = o;
    pts.relPts = {{0.3, 0.7, -0.2}, {0.6, 0.25, 0.3}};
    checkSame(*take, pts);
    const bd::Played pp = bd::renderPlayed(*take, pts);
    CHECK(pp.keyUp == p.keyUp);
    CHECK(pp.L != p.L);
    // a 0.5 ms release and a long one
    o.relMs = 0.5;
    checkSame(*take, o);
    o.relMs = 700;
    o.relC = 0.4;
    checkSame(*take, o);
    // the take's own release curve
    o.relTime = false;
    checkSame(*take, o);
}

TEST_CASE("played_render_equals_the_engine_bit_for_bit_trigger_and_stereo", "[played_render]") {
    bd::SoundSpec spec = bd::factory808();
    spec.playStyle = bd::PlayStyle::trigger;
    spec.master.wide.amount = 1;
    spec.master.wide.xover = 300;
    const auto take = bd::buildNoteTake(spec, 0);
    REQUIRE_FALSE(take->oR.empty());
    bd::PlayedOpts o = bd::playedOptsOf(spec, take->th);
    REQUIRE(o.style == bd::PlayStyle::trigger);
    checkSame(*take, o);
    const bd::Played p = bd::renderPlayed(*take, o);
    CHECK(p.keyUp == -1);
    // trigger: the release follows the sustain dot (th), the key does not matter
    CHECK(p.endMs() >= take->th + o.relMs - 1.0);
    CHECK(p.endMs() <= take->th + o.relMs + 2.0);
    // the old trigger (no release): the o take plays whole
    o.triggerRelease = false;
    checkSame(*take, o);
    CHECK(bd::renderPlayed(*take, o).endMs() >= take->len - 1.0);
}
