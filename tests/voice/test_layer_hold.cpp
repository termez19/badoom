// golden_layer_held_ (W4-C, PLAN 3.6): a held note with a long noise layer through the VoiceEngine. The h take is rendered as
// long as o and cut back, so the loop it plays must still be seamless: the largest sample step within +-64 samples of every
// loop restart is no bigger than the largest step inside the loop.
#include "core/voice/voice_engine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"
#include "core/voice/sync_take_source.h"
#include "voice/voice_test_support.h"

using namespace bd;
using namespace bd::test::voice;

namespace {

constexpr int kWin = 64;          // samples around a loop restart
constexpr int kTotal = 2 * 48000;  // the note is held 2 s

// factory808 (hold mark on dot 1, th 200) with a noise layer held 1500 ms: h ~0.4 s, o 1.2 s
SoundSpec noiseHoldSpec(bool dirt) {
    SoundSpec s = bd::factory808();
    s.layer.noise.level = 0.8;
    s.layer.noise.type = bd::NoiseType::Lp;
    s.layer.noise.freq = 2500;
    s.layer.noise.freqEnd = 900;
    s.layer.noise.sweep = 300;
    s.layer.noise.q = 0.9;
    s.layer.noise.attack = 2;
    s.layer.noise.hold = 1500;
    s.layer.noise.decay = 400;
    if (dirt) {
        s.dirt.amount = 0.6;
        s.dirt.character = bd::dirt::Character::Torn;
    }
    return s;
}

struct Seam {
    double seam = 0, inner = 0;
    int lag = -1, restarts = 0;
};

// Plays the held note (playStyle note, glide off) for 2 s and measures the steps at and between the loop restarts.
Seam heldSeam(const SoundSpec& spec, int semi) {
    SyncTakeSource source(bd::buildNoteTake);
    source.setSpec(spec);
    double rc = 1;
    const NoteTake* t = source.acquire(semi, rc);
    REQUIRE(t != nullptr);
    const std::vector<float> h = t->h;
    const int s0 = t->s0, s1 = t->s1, Lp = s1 - s0;
    source.release(t);
    REQUIRE(Lp > 2 * kWin);

    VoiceEngine eng;
    eng.prepare(48000.0, 512);
    eng.setSource(&source);
    eng.setGlide(GlideMode::off, 0.0);
    eng.setPlayStyle(PlayStyle::note);
    const std::vector<float> y = render(eng, {on(0, midiOf(semi))}, kTotal, 64);
    eng.setSource(nullptr);

    // where h starts in the output (the voice plays h[0..s1) then turns of h[s0..s1) at rate 1)
    Seam r;
    double best = 1e30;
    for (int lag = 0; lag <= 256; ++lag) {
        double w = 0;
        for (int i = 2000; i < 8000; ++i) w = std::max(w, std::fabs(static_cast<double>(y[static_cast<std::size_t>(i + lag)]) - h[static_cast<std::size_t>(i)]));
        if (w < best) { best = w; r.lag = lag; }
    }
    INFO("output vs h before the loop: worst " << best << " at lag " << r.lag);
    std::printf("golden_layer_held voice vs h: worst %.3g at lag %d\n", best, r.lag);
    REQUIRE(best < 1e-2);

    std::vector<int> restarts;
    for (int p = r.lag + s1; p < kTotal - kWin; p += Lp) restarts.push_back(p);
    r.restarts = static_cast<int>(restarts.size());
    std::vector<char> nearSeam(static_cast<std::size_t>(kTotal), 0);
    for (const int p : restarts)
        for (int n = std::max(1, p - kWin); n <= std::min(kTotal - 1, p + kWin); ++n) {
            nearSeam[static_cast<std::size_t>(n)] = 1;
            r.seam = std::max(r.seam, std::fabs(static_cast<double>(y[static_cast<std::size_t>(n)]) - y[static_cast<std::size_t>(n - 1)]));
        }
    for (int n = r.lag + s0 + 1; n < kTotal; ++n)
        if (!nearSeam[static_cast<std::size_t>(n)])
            r.inner = std::max(r.inner, std::fabs(static_cast<double>(y[static_cast<std::size_t>(n)]) - y[static_cast<std::size_t>(n - 1)]));
    return r;
}

}  // namespace

TEST_CASE("golden_layer_held_loop_seam_through_the_voice", "[golden_layer]") {
    for (const bool dirt : {false, true})
        for (const int semi : {0, 2}) {
            const Seam s = heldSeam(noiseHoldSpec(dirt), semi);
            std::printf("golden_layer_held loop seam dirt %d semi %d: %d restarts, max step at the seams %.6f, max step inside %.6f (lag %d)\n",
                        dirt ? 1 : 0, semi, s.restarts, s.seam, s.inner, s.lag);
            INFO("dirt " << dirt << " semi " << semi << " seam " << s.seam << " inner " << s.inner);
            CHECK(s.restarts >= 4);
            CHECK(s.inner > 0);
            CHECK(s.seam <= s.inner);
        }
}
