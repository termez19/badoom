// spec_bend_noise_: the plugin path of the wave bend (PLAN v3.1 C7), the noise of the whole note (C8) and the hold ceiling of
// a marked dot (C2).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"
#include "core/voice/played_render.h"

namespace {

bd::json::Value P(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

bd::SoundSpec load(const std::string& text) { return bd::fromJson(P(text)); }

struct Hashes {
    std::uint64_t sound, o0, h0, o5, h5;
};

Hashes hashesOf(const bd::SoundSpec& s) {
    Hashes r{};
    r.sound = bd::hashPcm(bd::renderSound(s));
    auto t0 = bd::buildNoteTake(s, 0);
    auto t5 = bd::buildNoteTake(s, 5);
    r.o0 = bd::hashPcm(t0->o);
    r.h0 = bd::hashPcm(t0->h);
    r.o5 = bd::hashPcm(t5->o);
    r.h5 = bd::hashPcm(t5->h);
    return r;
}

// plugin specs (mix present) with bend 0 and the short noise: their sound must stay what it was before W3-B
std::vector<bd::SoundSpec> oldPluginSpecs() {
    std::vector<bd::SoundSpec> v;
    v.push_back(load(R"({"version":2,"mix":{}})"));
    v.push_back(load(R"({"version":2,"wave":"triangle","layer":{"noise":{"level":1,"type":"hp","decay":80}},)"
                     R"("mix":{"noise":{"on":true,"db":-3}}})"));
    v.push_back(load(R"({"version":2,"amp":[{"t":0,"g":1,"c":0},{"t":200,"g":0.9,"c":-0.2,"hold":true},)"
                     R"({"t":820,"g":0.32,"c":-0.3},{"t":1200,"g":0,"c":0}],"sub":{"on":true,"db":-3,"octave":-1},)"
                     R"("layer":{"noise":{"level":0.8,"type":"bp","freq":2000,"sweep":100,"freqEnd":6000}},)"
                     R"("mix":{"noise":{"on":true},"sub":{"on":true,"db":-3}}})"));
    v.push_back(load(R"({"version":2,"wave":"square","dirt":{"amount":0.4},"mix":{"sub":{"on":false}}})"));
    return v;
}

// a flat 100 Hz body at gain 1 (no sub, no layers): the wave shape of one period is easy to read
bd::SoundSpec flat(const std::string& wave, double bend, bool sub = false) {
    char b[64];
    std::snprintf(b, sizeof b, "%.17g", bend);
    return load(std::string(R"({"version":2,"env":1,"length":400,"wave":")") + wave + R"(","bend":)" + b +
                R"(,"pitch":[{"t":0,"f":100,"c":0},{"t":400,"f":100,"c":0}],)"
                R"("amp":[{"t":0,"g":0,"c":0},{"t":5,"g":1,"c":0},{"t":390,"g":1,"c":0,"hold":true}],)"
                R"("mix":{"sub":{"on":)" + (sub ? std::string("true") : std::string("false")) + R"(,"db":0}}})");
}

// the body (or only the sub) of buildKick(spec) through the engine, 4x oversampled, no limiter
std::vector<float> renderPart(const bd::SoundSpec& s, bool subOnly) {
    bd::RenderOpts o;
    o.noLimit = true;
    if (subOnly) o.mute.body = o.mute.click = o.mute.noise = o.mute.rumble = true;
    else o.mute.sub = true;
    return bd::render(bd::buildKick(s), o).samples;
}

// the samples after the first rising zero crossing at or after `from`, as the offset of the crest within one 480-sample period
int crestOffset(const std::vector<float>& x, std::size_t from) {
    std::size_t z = from;
    while (z + 1 < x.size() && !(x[z] <= 0 && x[z + 1] > 0)) ++z;
    REQUIRE(z + 481 < x.size());
    std::size_t best = z + 1;
    for (std::size_t i = z + 1; i < z + 1 + 480; ++i)
        if (x[i] > x[best]) best = i;
    return static_cast<int>(best - z);
}

double rms(const std::vector<float>& x, std::size_t a, std::size_t b) {
    double s = 0;
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(b - a));
}

// body off, sub off, a band of noise on the whole note: attack 10 ms to 0.5, sustain dot at th ms (held), length th + 10
bd::SoundSpec wholeNoise(const char* type = "bp", double th = 300) {
    char t[96];
    std::snprintf(t, sizeof t, R"("length":%g,)", th + 10);
    char d[96];
    std::snprintf(d, sizeof d, R"({"t":%g,"g":0.5,"c":0,"hold":true}],)", th);
    return load(std::string(R"({"version":2,"env":1,)") + t + R"("dirt":{"amount":0},)"
                R"("amp":[{"t":0,"g":0,"c":0},{"t":10,"g":0.5,"c":0},)" + d +
                R"("layer":{"noise":{"level":1,"type":")" + type + R"(","freq":3000,"freqEnd":3000,"q":0.8,"len":"note"}},)"
                R"("mix":{"body":{"on":false},"sub":{"on":false},"noise":{"on":true,"db":0}}})");
}

}  // namespace

// Hashes taken from the build before W3-B (plugin-step4 827e690) with the same code.
TEST_CASE("spec_bend_noise_old_plugin_sounds_unchanged", "[spec_bend_noise]") {
    const Hashes before[] = {
        {0xcf6eca9f8647d40bULL, 0x4404f0db5a835db1ULL, 0xf80b8d354c5dd37aULL, 0xa4a0d50d9ffda44cULL, 0xad377542152df77fULL},
        {0x288c05b7cd666187ULL, 0x336d8977a1c8cd0fULL, 0x493102e8ba32f457ULL, 0xf34c37c8171011ccULL, 0x9c125bf1c7feaba5ULL},
        {0x6b5576b554f90b5aULL, 0x4b88071b5343af8bULL, 0xb98686143ea5c2c6ULL, 0xd5b09d3b62dfdc14ULL, 0xedc109411b2bf159ULL},
        {0xefbad5c8d0e795ffULL, 0x46d3c3632a0822eeULL, 0xf1d4be2d6f3704f6ULL, 0x3d122bc419d6a443ULL, 0xcb727a3ba2a57ab7ULL},
    };
    const std::vector<bd::SoundSpec> specs = oldPluginSpecs();
    REQUIRE(specs.size() == 4);
    for (std::size_t i = 0; i < specs.size(); ++i) {
        REQUIRE(specs[i].mix.present);
        REQUIRE(specs[i].bend == 0);
        const Hashes h = hashesOf(specs[i]);
        INFO("spec " << i);
        CHECK(h.sound == before[i].sound);
        CHECK(h.o0 == before[i].o0);
        CHECK(h.h0 == before[i].h0);
        CHECK(h.o5 == before[i].o5);
        CHECK(h.h5 == before[i].h5);
    }
}

TEST_CASE("spec_bend_noise_bend_moves_the_crest", "[spec_bend_noise]") {
    // a 100 Hz period is 480 samples: the crest at 0.25 of it at bend 0, at 0.25 + 0.25 * 0.5 = 0.375 at bend 0.5
    for (const char* w : {"sine", "triangle"}) {
        INFO(w);
        const std::vector<float> z = renderPart(flat(w, 0), false), x = renderPart(flat(w, 0.5), false);
        CHECK(std::abs(crestOffset(z, 4800) - 120) <= 3);
        CHECK(std::abs(crestOffset(x, 4800) - 180) <= 3);
        CHECK(std::abs(crestOffset(x, 9600) - 180) <= 3);
        // the whole spec path carries the bend (renderK goes through normalize, which does not know it)
        CHECK(bd::hashPcm(bd::renderSound(flat(w, 0.5))) != bd::hashPcm(bd::renderSound(flat(w, 0))));
        CHECK(bd::buildNoteTake(flat(w, 0.5), 0)->h != bd::buildNoteTake(flat(w, 0), 0)->h);
    }
    // a square ignores the bend
    CHECK(renderPart(flat("square", 0.5), false) == renderPart(flat("square", 0), false));
}

TEST_CASE("spec_bend_noise_bend_one_is_the_saw", "[spec_bend_noise]") {
    // |bend| >= 0.99 on a sine or a triangle plays the Saw: -1 the falling ramp (the old saw bit for bit), +1 the rising one
    const std::vector<float> saw = renderPart(flat("saw", 0), false);
    CHECK(renderPart(flat("sine", -1), false) == saw);
    CHECK(renderPart(flat("triangle", -0.995), false) == saw);
    const std::vector<float> up = renderPart(flat("sine", 1), false);
    REQUIRE(up.size() == saw.size());
    bool neg = true;
    for (std::size_t i = 0; i < up.size(); ++i) neg = neg && up[i] == -saw[i];
    CHECK(neg);
    // the saw ignores the bend
    CHECK(renderPart(flat("saw", 0.5), false) == saw);
}

TEST_CASE("spec_bend_noise_sub_stays_a_pure_sine", "[spec_bend_noise]") {
    for (const char* w : {"sine", "triangle"}) {
        INFO(w);
        const std::vector<float> s0 = renderPart(flat(w, 0, true), true), s5 = renderPart(flat(w, 0.5, true), true);
        REQUIRE(s0.size() == s5.size());
        double d = 0, pk = 0;
        for (std::size_t i = 0; i < s0.size(); ++i) {
            d = std::max(d, std::fabs(static_cast<double>(s0[i]) - s5[i]));
            pk = std::max(pk, std::fabs(static_cast<double>(s5[i])));
        }
        CHECK(pk > 0.5);
        CHECK(d <= 1e-6);
        // and it is a sine: the crest a quarter period after the rising zero crossing
        CHECK(std::abs(crestOffset(s5, 4800) - 120) <= 3);
    }
}

TEST_CASE("spec_bend_noise_whole_noise_level_in_o_and_loop", "[spec_bend_noise]") {
    for (const char* type : {"bp", "hp", "lp"}) {
        for (int semi : {0, 7}) {
            INFO(type << " semi " << semi);
            const bd::SoundSpec s = wholeNoise(type);
            REQUIRE(bd::buildKick(s, semi).noise.whole);
            const bd::PreMaster pm = bd::buildPreMaster(s, semi);
            REQUIRE(pm.th == 300);
            const int L = pm.s1 - pm.s0;
            CHECK(L >= 48000);                    // at least 1 s: the loop does not hum at its period
            CHECK(L <= 48000 * 13 / 10 + 1000);   // within LOOP_NOISE + LOOP_MAX (and one period)
            REQUIRE(pm.loopMain.size() == static_cast<std::size_t>(L));
            const double ro = rms(pm.oMain, 100 * 48, 290 * 48), rl = rms(pm.loopMain, 0, pm.loopMain.size());
            INFO("o " << ro << " loop " << rl);
            CHECK(ro > 0.05);
            CHECK(std::fabs(20 * std::log10(rl / ro)) <= 0.5);
            // the take keeps it through the master
            const auto t = bd::buildNoteTake(s, semi);
            REQUIRE(t->h.size() >= static_cast<std::size_t>(t->s1));
            const double to = rms(t->o, 100 * 48, 290 * 48), tl = rms(t->h, static_cast<std::size_t>(t->s0), static_cast<std::size_t>(t->s1));
            CHECK(std::fabs(20 * std::log10(tl / to)) <= 0.5);
        }
    }
    // the short noise keeps the short loop (and the page rule of the loop)
    bd::SoundSpec sh = wholeNoise();
    sh.layer.noise.len = bd::SoundSpec::Layer::Noise::Len::short_;
    const bd::PreMaster ps = bd::buildPreMaster(sh, 0);
    CHECK(ps.s1 - ps.s0 <= 48 * 300 + 1000);
}

TEST_CASE("spec_bend_noise_whole_noise_loop_does_not_hum", "[spec_bend_noise]") {
    // the held note played 8 s: the RMS envelope of the noise (2 ms frames, 500 Hz) in the looped part has no line 3..55 Hz
    // 6 dB above the floor (Welch, 1 s Hann segments, half overlap: a 0.3 s loop puts lines every 3.3 Hz). The loop is
    // periodic, so one note gives few independent looks at its lines: the power is summed over 12 notes (two hold points =
    // two stretches of the noise, three filters, two semitones).
    const int seg = 500, hop = 250, bins = seg / 2;
    std::vector<double> pw(bins, 0.0);
    for (double th : {300.0, 1700.0}) {
        for (const char* type : {"bp", "hp", "lp"}) {
            for (int semi : {0, 5}) {
                const auto take = bd::buildNoteTake(wholeNoise(type, th), semi);
                REQUIRE(take->th == th);
                bd::PlayedOpts po;
                po.style = bd::PlayStyle::note;
                po.platMs = 8000;
                const bd::Played pl = bd::renderPlayed(*take, po);
                REQUIRE(pl.keyUp > 0);
                const std::size_t a = static_cast<std::size_t>(take->s1) + 4800, b = static_cast<std::size_t>(pl.keyUp) - 2400;
                REQUIRE(b > a + 48000 * 5);
                std::vector<double> env;
                for (std::size_t i = a; i + 96 <= b; i += 96) env.push_back(rms(pl.L, i, i + 96));
                double mean = 0;
                for (double v : env) mean += v;
                mean /= static_cast<double>(env.size());
                for (std::size_t s0 = 0; s0 + seg <= env.size(); s0 += hop) {
                    for (int k = 0; k < bins; ++k) {
                        double re = 0, im = 0;
                        for (int j = 0; j < seg; ++j) {
                            const double w = 0.5 - 0.5 * std::cos(6.283185307179586 * j / seg);
                            const double v = (env[s0 + static_cast<std::size_t>(j)] - mean) * w;
                            const double ang = 6.283185307179586 * k * j / seg;
                            re += v * std::cos(ang);
                            im -= v * std::sin(ang);
                        }
                        pw[static_cast<std::size_t>(k)] += re * re + im * im;
                    }
                }
            }
        }
    }
    std::vector<double> band(pw.begin() + 3, pw.begin() + 56);  // 1 Hz bins 3..55
    std::sort(band.begin(), band.end());
    const double floor = band[band.size() / 2], top = band.back();
    INFO("peak over floor " << 10 * std::log10(top / floor) << " dB");
    CHECK(floor > 0);
    CHECK(top <= floor * std::pow(10, 6.0 / 10));
}

TEST_CASE("spec_bend_noise_release_takes_the_noise_with_the_body", "[spec_bend_noise]") {
    bd::SoundSpec s = wholeNoise();
    s.mix.body.on = true;  // the body and the noise together
    const auto take = bd::buildNoteTake(s, 0);
    bd::PlayedOpts po;
    po.style = bd::PlayStyle::note;
    po.relTime = true;
    po.relMs = 100;
    po.platMs = 1500;   // released inside the noise loop
    const bd::Played pl = bd::renderPlayed(*take, po);
    REQUIRE(pl.keyUp > take->s1);
    const std::size_t up = static_cast<std::size_t>(pl.keyUp);
    CHECK(rms(pl.L, up - 4800, up) > 0.05);                   // the noise and the body are there while the key is down
    CHECK(pl.L.size() <= up + static_cast<std::size_t>(48 * 105));   // all of it is gone 100 ms (the release) after the key
    CHECK(pl.L.back() == 0.0f);
    CHECK(rms(pl.L, pl.L.size() - 48, pl.L.size()) < rms(pl.L, up - 480, up) * 0.05);
}

TEST_CASE("spec_bend_noise_hold_mark_up_to_3000", "[spec_bend_noise]") {
    // the plugin path: a sustain dot at 2800 ms holds at 2800 (the page rule kept 2400); the h take is longer than 3000 ms
    const std::string amp = R"("amp":[{"t":0,"g":0,"c":0},{"t":10,"g":1,"c":0},{"t":2800,"g":0.5,"c":0,"hold":true}],)";
    for (const char* noise : {R"("layer":{"noise":{"level":1}},"mix":{})", R"("layer":{"noise":{"level":1,"len":"note"}},"mix":{"noise":{"on":true}})"}) {
        INFO(noise);
        const bd::SoundSpec s = load(std::string(R"({"version":2,"env":1,"length":2810,)") + amp + noise + "}");
        REQUIRE(s.mix.present);
        CHECK(bd::holdTimeOf(s) == 2800);
        const auto t = bd::buildNoteTake(s, 0);
        CHECK(t->th == 2800);
        REQUIRE(t->h.size() >= static_cast<std::size_t>(t->s1));
        CHECK(t->h.size() > static_cast<std::size_t>(3000 * 48));
        CHECK(rms(t->h, static_cast<std::size_t>(t->s0), static_cast<std::size_t>(t->s1)) > 0.05);
    }
    // without the mix (the page path) the ceiling stays 2400
    const bd::SoundSpec page = load(std::string(R"({"version":2,"env":1,"length":2810,)") + amp + R"("sub":{"on":true}})");
    REQUIRE_FALSE(page.mix.present);
    CHECK(bd::holdTimeOf(page) == 2400);
}
