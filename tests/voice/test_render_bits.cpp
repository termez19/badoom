// render_bits_: the guard of the render speed work (PLAN v3.1 C15, W12-A). The takes of buildNoteTake (o, h, oR, hR, rel and
// the loop numbers) are hashed for a set of specs that covers the render paths: the 7 factory presets, factory808(), the layers
// of the page path, the plugin path (mix with tick + sample, the noise of the whole note, bend 0.5), dirt, a sub one octave down
// under a triangle and the master all on. The hashes were taken before the speed changes; a speed change must keep every bit.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/preset.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace {

using bd::SoundSpec;

// FNV-1a 64 over raw bytes
struct Fnv {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    }
    void vec(const std::vector<float>& v) {
        const std::uint64_t n = v.size();
        bytes(&n, sizeof n);
        if (!v.empty()) bytes(v.data(), v.size() * sizeof(float));
    }
    template <class T>
    void val(T v) {
        bytes(&v, sizeof v);
    }
};

std::uint64_t takeHash(const bd::NoteTake& t) {
    Fnv f;
    f.vec(t.o);
    f.vec(t.h);
    f.vec(t.oR);
    f.vec(t.hR);
    f.vec(t.rel);
    f.val(t.th);
    f.val(t.len);
    f.val(t.relDur);
    f.val(t.fh);
    f.val(t.err);
    f.val(t.s0);
    f.val(t.s1);
    f.val(t.k);
    f.val(t.semi);
    return f.h;
}

// A decaying tone, 0.3 s at 48 kHz, as a layer sample.
std::shared_ptr<const bd::LayerSample> sample300ms() {
    std::vector<float> x(14400);
    for (int i = 0; i < 14400; ++i)
        x[static_cast<std::size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.141592653589793 * 700.0 * i / 48000) * std::exp(-i / 4000.0));
    return bd::makeSample(48000, bd::f32ToB64(x), "render_bits", bd::kMaxSampleFrames);
}

void masterAllOn(SoundSpec& s) {
    s.master.filter.amount = 0.3;
    s.master.filter.res = 0.5;
    s.master.filter.slope = 24;
    s.master.wide.amount = 1;
    s.master.out.push = 0.8;
    s.master.out.mode = bd::master::MasterSettings::Mode::both;
}

struct Case {
    std::string id;
    SoundSpec spec;
    int semi;
};

std::vector<Case> cases() {
    std::vector<Case> c;
    const auto& f = bd::factoryPresets();
    for (std::size_t i = 0; i < f.size(); ++i) c.push_back({"factory_" + std::to_string(i), f[i].spec, 0});
    c.push_back({"factory808_0", bd::factory808(), 0});
    c.push_back({"factory808_m12", bd::factory808(), -12});
    c.push_back({"factory808_p7", bd::factory808(), 7});
    {
        SoundSpec s = bd::legacy808();
        s.layer.noise.level = 0.7;
        s.layer.noise.hold = 300;
        s.layer.noise.decay = 200;
        c.push_back({"layer_noise", s, 0});
        s = bd::legacy808();
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::click;
        s.layer.hit.level = 0.6;
        c.push_back({"layer_click", s, 0});
        s = bd::legacy808();
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::sample;
        s.layer.hit.level = 0.8;
        s.layer.hit.sample = sample300ms();
        c.push_back({"layer_sample_fixed", s, 3});
        s.layer.hit.follow = true;
        c.push_back({"layer_sample_follow", s, 3});
    }
    {
        // the plugin path: tick + sample on, the noise of the whole note, bend 0.5
        SoundSpec s = bd::factory808();
        s.mix = bd::mixFromLegacy(s);
        s.mix.present = true;
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::click;
        s.layer.hit.sample = sample300ms();
        s.layer.hit.lp = 9000;
        s.mix.hit = {-4, true};
        s.mix.sample.db = -6;
        s.mix.sample.on = true;
        s.mix.sample.hp = 60;
        s.mix.sample.lp = 12000;
        s.layer.noise.level = 0.5;
        s.layer.noise.len = SoundSpec::Layer::Noise::Len::note;
        s.mix.noise = {-10, true};
        s.mix.sub = {-3, true};
        s.bend = 0.5;
        c.push_back({"mix_tick_sample_noisewhole_bend", s, 0});
        c.push_back({"mix_tick_sample_noisewhole_bend_m5", s, -5});
        SoundSpec d = s;
        d.dirt.amount = 0.5;
        d.dirt.character = bd::dirt::Character::Torn;
        c.push_back({"mix_dirt", d, 2});
    }
    {
        SoundSpec s = bd::legacy808();
        s.dirt.amount = 0.6;
        s.dirt.character = bd::dirt::Character::Torn;
        c.push_back({"dirt_torn", s, 0});
        masterAllOn(s);
        c.push_back({"dirt_torn_master_all_on", s, -7});
        s = bd::legacy808();
        s.wave = bd::Wave::Triangle;
        s.sub.octave = -1;
        s.sub.db = -3;
        c.push_back({"triangle_sub_oct", s, 0});
        s = bd::legacy808();
        masterAllOn(s);
        c.push_back({"clean_master_all_on", s, 0});
    }
    return c;
}

// The hashes taken before the speed changes (W12-A, HEAD 66ccc1c).
const std::vector<std::pair<const char*, std::uint64_t>>& expected() {
    static const std::vector<std::pair<const char*, std::uint64_t>> e = {
        {"clean_master_all_on", 0x6dfaec1876d88604ull},
        {"dirt_torn_master_all_on", 0x39bd8fba28d755aaull},
        {"dirt_torn", 0xfbacb5dbcf84f67eull},
        {"factory_0", 0xfd0b306aedeeb627ull},
        {"factory_1", 0xe3dbcda9f1e6011bull},
        {"factory_2", 0x3846050e1f1cb749ull},
        {"factory_3", 0x41769fde2852ab35ull},
        {"factory_4", 0x6c5ec9d1698d2113ull},
        {"factory_5", 0x8cd213d3b3d20c4bull},
        {"factory_6", 0xf0c269fd0144a8b9ull},
        {"factory808_0", 0xfd0b306aedeeb627ull},
        {"factory808_m12", 0x311681c4acb21881ull},
        {"factory808_p7", 0x40b0e7d0da51c79aull},
        {"layer_click", 0xea385216919231dfull},
        {"layer_noise", 0x8cff20b16a93f8a5ull},
        {"layer_sample_fixed", 0x5016d28a590166b3ull},
        {"layer_sample_follow", 0x116769b18547d7d1ull},
        {"mix_dirt", 0x33caff407114b9a1ull},   // R1: the same plugin-path spec with dirt (see below); was 0x2c3cbe6c2397696a
        // R1 (review should-1, owner: no click at any end of the sound): the tick, the sample lane and the noise of the whole
        // note of the plugin path got their own 0.5 ms half-cosine edges, so these plugin-path takes (and mix_dirt above) changed on purpose
        // (the page path and every other case keep their hashes). Was 0x70a375e16ffe29fc and 0x00bb3b3774b0eef7.
        {"mix_tick_sample_noisewhole_bend_m5", 0x8751244796e51e33ull},
        {"mix_tick_sample_noisewhole_bend", 0x14fe480002dfafd2ull},
        {"triangle_sub_oct", 0xd9ed21ffe4f4dfadull},
    };
    return e;
}

}  // namespace

TEST_CASE("render_bits_takes_are_unchanged_by_the_speed_work", "[render_bits]") {
    const std::vector<Case> cs = cases();
    const auto& e = expected();
    for (const Case& c : cs) {
        const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(c.spec, c.semi);
        REQUIRE(t != nullptr);
        const std::uint64_t h = takeHash(*t);
        std::printf("RENDER_BITS {\"%s\", 0x%016llxull},\n", c.id.c_str(), static_cast<unsigned long long>(h));
        bool found = false;
        for (const auto& [id, v] : e) {
            if (c.id == id) {
                found = true;
                INFO(c.id);
                CHECK(h == v);
            }
        }
        INFO(c.id);
        CHECK(found);
    }
    CHECK(e.size() == cs.size());
}
