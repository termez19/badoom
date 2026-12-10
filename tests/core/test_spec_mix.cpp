// spec_mix_: the plugin path of the SoundSpec (PLAN v3.1 C1, C2 storage).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/kick_render.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace {

bd::json::Value P(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

bd::SoundSpec load(const std::string& text) { return bd::fromJson(P(text)); }
std::string write(const bd::SoundSpec& s) { return bd::json::write(bd::toJson(s)); }

std::uint64_t textHash(const std::string& s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

// a deterministic Float32 mono sine of n frames as base64
std::string tone(std::size_t n, double cycles = 7) {
    std::vector<float> f(n);
    for (std::size_t i = 0; i < n; ++i)
        f[i] = static_cast<float>(0.5 * std::sin(6.283185307179586 * cycles * static_cast<double>(i) / static_cast<double>(n)));
    return bd::f32ToB64(f);
}

// specs without mix (the page path): their sound must stay bit for bit what it was before the plugin path existed
std::vector<bd::SoundSpec> pageSpecs() {
    std::vector<bd::SoundSpec> v;
    v.push_back(bd::factory808());
    v.push_back(bd::legacy808());
    v.push_back(load(R"({"version":2,"layer":{"noise":{"level":1.2,"type":"hp","decay":80},)"
                     R"("hit":{"source":"click","level":0.9,"offset":2,"hp":300}},"dirt":{"amount":0.5},"sub":{"on":true,"db":-3}})"));
    v.push_back(load(R"({"version":2,"layer":{"hit":{"source":"sample","level":1.2,"offset":1,"hp":120,"follow":true,)"
                     R"("sample":{"name":"t","sr":48000,"b64":")" + tone(4800) + R"("}}},"sub":{"on":false}})"));
    return v;
}

struct Hashes {
    std::uint64_t json, sound, o0, h0, o5, h5;
};

Hashes hashesOf(const bd::SoundSpec& s) {
    Hashes r{};
    r.json = textHash(write(s));
    r.sound = bd::hashPcm(bd::renderSound(s));
    auto t0 = bd::buildNoteTake(s, 0);
    auto t5 = bd::buildNoteTake(s, 5);
    r.o0 = bd::hashPcm(t0->o);
    r.h0 = bd::hashPcm(t0->h);
    r.o5 = bd::hashPcm(t5->o);
    r.h5 = bd::hashPcm(t5->h);
    return r;
}

using Mix = bd::SoundSpec::Mix;

double peak(const std::vector<float>& x) {
    double m = 0;
    for (float v : x) m = std::max(m, static_cast<double>(std::fabs(v)));
    return m;
}

// samples >= from equal bit for bit
bool sameFrom(const std::vector<float>& a, const std::vector<float>& b, std::size_t from) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = from; i < a.size(); ++i)
        if (a[i] != b[i]) return false;
    return true;
}

// a plugin spec: the 808 curves with a mix (all lanes at their defaults: body 0 dB, sub -6 dB on, the rest off)
bd::SoundSpec plugin(const std::string& extra = "") {
    return load(R"({"version":2,"mix":{)" + extra + "}}");
}

}  // namespace

// The hashes were taken from the build before the plugin path (plugin-step4 6c28861) with the same code (json text, renderSound,
// buildNoteTake o and h at semi 0 and 5).
TEST_CASE("spec_mix_page_specs_unchanged", "[spec_mix]") {
    const Hashes before[] = {
        {0xe005be245a77286fULL, 0xa18980a1382bd066ULL, 0x69b50877ffdf8655ULL, 0x8922cb2136436fceULL, 0x2259f22b11a21046ULL, 0x76378bc187dc73bdULL},
        {0x3bdd22df0c86abb7ULL, 0xa18980a1382bd066ULL, 0x69b50877ffdf8655ULL, 0x8922cb2136436fceULL, 0x2259f22b11a21046ULL, 0x76378bc187dc73bdULL},
        {0x0c286eac1c038948ULL, 0x68ecefc93c92ce98ULL, 0x0aaf21fce90bcc09ULL, 0xca4a6ced399a4c35ULL, 0x85de5c9608b0f0e4ULL, 0x68b0f57678e2399cULL},
        {0x02cd795174256e21ULL, 0xec27f8270f7e8543ULL, 0x9600ebf67573a0f3ULL, 0x16f850e3e8ec4b13ULL, 0xd36ee3bf4984e52eULL, 0x92604680e28b7501ULL},
    };
    const std::vector<bd::SoundSpec> specs = pageSpecs();
    REQUIRE(specs.size() == 4);
    for (std::size_t i = 0; i < specs.size(); ++i) {
        INFO("spec " << i);
        REQUIRE_FALSE(specs[i].mix.present);
        REQUIRE_FALSE(bd::buildKick(specs[i]).mixed);
        const Hashes h = hashesOf(specs[i]);
        CHECK(h.json == before[i].json);
        CHECK(h.sound == before[i].sound);
        CHECK(h.o0 == before[i].o0);
        CHECK(h.h0 == before[i].h0);
        CHECK(h.o5 == before[i].o5);
        CHECK(h.h5 == before[i].h5);
    }
}

TEST_CASE("spec_mix_from_legacy_values", "[spec_mix]") {
    const Mix d = bd::mixFromLegacy(bd::factory808());
    REQUIRE(d.present);
    REQUIRE(d.body == Mix::Lane{0, true});
    REQUIRE(d.hit.on == false);
    REQUIRE(std::fabs(d.hit.db - 20 * std::log10(0.4)) < 1e-12);  // the layer default level 0.4
    REQUIRE(d.sample.on == false);
    REQUIRE(d.noise == Mix::Lane{-6, false});  // noise level 0
    REQUIRE(d.sub == Mix::Lane{-6, true});
    REQUIRE(d.sample.lp == 20000);

    const std::vector<bd::SoundSpec> specs = pageSpecs();
    const Mix c = bd::mixFromLegacy(specs[2]);  // click 0.9, offset 2, hp 300, noise 1.2, sub -3
    REQUIRE(c.hit.on);
    REQUIRE(std::fabs(c.hit.db - 20 * std::log10(0.9)) < 1e-12);
    REQUIRE_FALSE(c.sample.on);
    REQUIRE(c.sample.offset == 2);
    REQUIRE(c.sample.hp == 300);
    REQUIRE(c.noise.on);
    REQUIRE(std::fabs(c.noise.db - 20 * std::log10(1.2)) < 1e-12);
    REQUIRE(c.sub == Mix::Lane{-3, true});

    const Mix s = bd::mixFromLegacy(specs[3]);  // sample 1.2, sub off
    REQUIRE_FALSE(s.hit.on);
    REQUIRE(s.sample.on);
    REQUIRE(std::fabs(s.sample.db - 20 * std::log10(1.2)) < 1e-12);
    REQUIRE(s.sub.on == false);

    // the old noise maximum 3 is +9.54 dB, inside the scale; level 0 of the hit: off with -8 dB
    bd::SoundSpec n = bd::factory808();
    n.layer.noise.level = 3;
    n.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::click;
    n.layer.hit.level = 0;
    const Mix m = bd::mixFromLegacy(n);
    REQUIRE(std::fabs(m.noise.db - 20 * std::log10(3.0)) < 1e-12);
    REQUIRE(m.hit == Mix::Lane{-8, false});
    REQUIRE(bd::laneGain(m.hit) == 0);
    REQUIRE(bd::laneGain(Mix::Lane{-60, true}) == 0);
    REQUIRE(bd::laneGain(Mix::Lane{0, false}) == 0);
    REQUIRE(bd::laneGain(Mix::Lane{0, true}) == 1);
}

// R1 (owner: no click at any end of the sound): in the plugin path the tick and the sample lane get their own 0.5 ms
// half-cosine in at their start and out at their end when they stop before the sound; the page path keeps its steps there.
// The windows [from, to) of 48 kHz samples around those edges, each widened by 1 ms (48 samples): the tick is added at the
// oversampled rate, the decimation filter spreads its edge (as the body fade-in to sample 46). Outside them the two paths
// stay bit for bit.
using Windows = std::vector<std::pair<std::size_t, std::size_t>>;

Windows laneEdges(const bd::KickParams& k) {
    Windows w;
    const auto add = [&w](double from, double to) {
        w.push_back({static_cast<std::size_t>(std::max(0.0, from - 48)), static_cast<std::size_t>(to + 48)});
    };
    if (k.click.level > 0 && k.click.source == bd::ClickSource::Synth) {
        const double start = k.click.offset * 48, end = start + std::ceil(1.4 * k.click.synth.decay * 48);
        add(start, start + 24);
        add(end - 24, end);
    }
    if (k.sample.level > 0 && k.sample.captured) {
        const double start = std::round(k.sample.offset * 48), end = start + static_cast<double>(k.sample.captured->pcm.size());
        add(start, start + 24);
        add(end - 24, end);
    }
    return w;
}

// samples >= from equal bit for bit, except inside the windows
bool sameOutside(const std::vector<float>& a, const std::vector<float>& b, std::size_t from, const Windows& w) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = from; i < a.size(); ++i) {
        bool inside = false;
        for (const auto& [lo, hi] : w) inside = inside || (i >= lo && i < hi);
        if (!inside && a[i] != b[i]) return false;
    }
    return true;
}

// PLAN v3.1 C1 invariant: the page settings through mixFromLegacy sound as the page path, except the 0.5 ms fade-in at the
// start. Compared before the master (PreMaster: the master's limiter would carry the changed start further). The fade-in
// changes the 4x render in its first 0.5 ms, the decimation filter spreads that to sample 46 at 48 kHz: from 1 ms (48
// samples) on every buffer is bit for bit the page one. The dirt spec is compared without its dirt: the dirt is scaled by
// the clean peak, and that peak was the click at sample 0 of the page path (so the whole dirty buffer moves a little).
// R1: besides, the edges of the tick and the sample lane (laneEdges) are the plugin path's own 0.5 ms half cosines (owner:
// no click at any end); spec 2 (the tick at 2 ms) and spec 3 (the sample) are bit for bit outside them. That the edges are
// really faded is test_spec_mix spec_mix_lane_edges_* (below).
TEST_CASE("spec_mix_from_legacy_sounds_as_page_path", "[spec_mix]") {
    std::vector<bd::SoundSpec> specs = pageSpecs();
    specs[2].dirt.amount = 0;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        bd::SoundSpec m = specs[i];
        m.mix = bd::mixFromLegacy(specs[i]);
        const bd::KickParams ka = bd::buildKick(specs[i]), kb = bd::buildKick(m);
        REQUIRE(ka.body.fadeIn == 0);
        REQUIRE(kb.body.fadeIn == 0.5);
        REQUIRE(kb.mixed);
        REQUIRE(kb.sub.level == ka.sub.level);
        for (int semi : {0, 5}) {
            INFO("spec " << i << " semi " << semi);
            const bd::PreMaster a = bd::buildPreMaster(specs[i], semi), b = bd::buildPreMaster(m, semi);
            REQUIRE(a.th == b.th);
            REQUIRE(a.s0 == b.s0);
            REQUIRE(a.s1 == b.s1);
            REQUIRE(a.rel == b.rel);
            const Windows w = laneEdges(bd::buildKick(m, semi));
            REQUIRE(w.empty() == (i < 2));   // specs 0, 1: no tick, no sample
            REQUIRE(sameOutside(a.oMain, b.oMain, 48, w));
            REQUIRE(sameOutside(a.oSub, b.oSub, 48, w));
            REQUIRE(sameOutside(a.hMain, b.hMain, 48, w));
            REQUIRE(sameOutside(a.hSub, b.hSub, 48, w));
            // the head is the fade-in: the page path starts on a step (phase 90), the plugin path near 0
            REQUIRE(a.oMain[0] != b.oMain[0]);
            REQUIRE(std::fabs(b.oMain[0]) < 0.25 * std::fabs(a.oMain[0]));
        }
    }
}

TEST_CASE("spec_mix_build_kick_levels", "[spec_mix]") {
    // sub not times the body; gains above the normalize clamps (body.level 0..1, sub.level 0..1, noise 0..3, click 0..1.5)
    const bd::SoundSpec s = plugin(R"("body":{"db":-6},"sub":{"db":-6,"on":true})");
    const bd::KickParams k = bd::buildKick(s);
    REQUIRE(k.mixed);
    REQUIRE(k.body.level == std::pow(10, -6 / 20.0));
    REQUIRE(k.sub.level == std::pow(10, -6 / 20.0));
    REQUIRE(k.click.source == bd::ClickSource::None);
    REQUIRE(k.noise.level == 0);
    REQUIRE(k.sample.level == 0);

    const bd::SoundSpec loud = plugin(R"("body":{"db":12},"hit":{"db":12,"on":true},"noise":{"db":12,"on":true},"sub":{"db":12,"on":true})");
    const bd::KickParams l = bd::buildKick(loud);
    const double g12 = std::pow(10, 12 / 20.0);
    REQUIRE(std::fabs(l.body.level - g12) < 1e-12);
    REQUIRE(std::fabs(l.click.level - g12) < 1e-12);
    REQUIRE(l.click.source == bd::ClickSource::Synth);
    REQUIRE(std::fabs(l.noise.level - g12) < 1e-12);
    REQUIRE(std::fabs(l.sub.level - g12) < 1e-12);

    // the mix decides, the page keys (sub.on, hit source) do not
    bd::SoundSpec off = plugin(R"("sub":{"on":false},"hit":{"db":-6,"on":true})");
    off.sub.on = true;
    REQUIRE(bd::buildKick(off).sub.level == 0);
    REQUIRE(off.layer.hit.source == bd::SoundSpec::Layer::Hit::Source::off);
    REQUIRE(bd::buildKick(off).click.source == bd::ClickSource::Synth);
    // -60 dB is off
    REQUIRE(bd::buildKick(plugin(R"("body":{"db":-60})")).body.level == 0);
}

// the render keeps the mix levels past normalize (renderK): -6 dB and +6 dB on the body move the peak by 6 dB (no dirt, no sub)
TEST_CASE("spec_mix_body_db_moves_the_peak", "[spec_mix]") {
    const double p0 = peak(bd::buildPreMaster(plugin(R"("sub":{"on":false})"), 0).oMain);
    const double pm = peak(bd::buildPreMaster(plugin(R"("sub":{"on":false},"body":{"db":-6})"), 0).oMain);
    const double pp = peak(bd::buildPreMaster(plugin(R"("sub":{"on":false},"body":{"db":6})"), 0).oMain);
    REQUIRE(p0 > 0.1);
    const double dm = 20 * std::log10(pm / p0), dp = 20 * std::log10(pp / p0);
    INFO("-6: " << dm << " dB, +6: " << dp << " dB");
    REQUIRE(std::fabs(dm + 6) <= 0.5);
    REQUIRE(std::fabs(dp - 6) <= 0.5);
}

TEST_CASE("spec_mix_tick_and_sample_together", "[spec_mix]") {
    const std::string smp = R"({"version":2,"layer":{"hit":{"source":"off","offset":1,"hp":20,"sample":{"name":"t","sr":48000,"b64":")" +
                            tone(4800) + R"("}}},"mix":{"sub":{"on":false})";
    auto take = [&](const std::string& lanes) { return bd::buildPreMaster(load(smp + lanes + "}}"), 0); };
    const bd::PreMaster none = take("");
    const bd::PreMaster tick = take(R"(,"hit":{"db":-3,"on":true})");
    const bd::PreMaster sam = take(R"(,"sample":{"db":-3,"on":true,"offset":3})");
    const bd::PreMaster both = take(R"(,"hit":{"db":-3,"on":true},"sample":{"db":-3,"on":true,"offset":3})");
    REQUIRE(tick.oMain != none.oMain);
    REQUIRE(sam.oMain != none.oMain);
    REQUIRE(both.oMain != tick.oMain);
    REQUIRE(both.oMain != sam.oMain);
    // no drive, no EQ, no limiter before the master: the lanes add up
    REQUIRE(both.oMain.size() == none.oMain.size());
    double err = 0;
    for (std::size_t i = 0; i < both.oMain.size(); ++i)
        err = std::max(err, std::fabs(static_cast<double>(both.oMain[i]) - tick.oMain[i] - sam.oMain[i] + none.oMain[i]));
    REQUIRE(err < 1e-5);
    // the sample lane starts at its offset (3 ms = 144 samples): before it, both == tick
    REQUIRE(sameFrom(std::vector<float>(both.oMain.begin(), both.oMain.begin() + 144),
                     std::vector<float>(tick.oMain.begin(), tick.oMain.begin() + 144), 0));
    // the sample lane is muted in the sub render (as the click)
    const bd::PreMaster subA = bd::buildPreMaster(load(smp + R"(,"sub":{"on":true}}})"), 0);
    const bd::PreMaster subB = bd::buildPreMaster(load(smp + R"(,"sub":{"on":true},"sample":{"db":0,"on":true}}})"), 0);
    REQUIRE_FALSE(subA.oSub.empty());
    REQUIRE(subA.oSub == subB.oSub);
    REQUIRE(subA.oMain != subB.oMain);
    // follow: the note gets its own resampled copy, the spec's sample is shared at semi 0
    const bd::SoundSpec f = load(R"({"version":2,"layer":{"hit":{"follow":true,"sample":{"name":"t","sr":48000,"b64":")" + tone(4800) +
                                 R"("}}},"mix":{"sample":{"on":true}}})");
    REQUIRE(bd::buildKick(f, 0).sample.captured == f.layer.hit.sample);
    const bd::KickParams up = bd::buildKick(f, 12);
    REQUIRE(up.sample.captured != f.layer.hit.sample);
    REQUIRE(up.sample.captured->pcm.size() == 2400);  // an octave up: half
}

// a low-pass at 20000 (or anything >= 19000) is no filter: bit for bit; below it the tick and the sample are filtered
TEST_CASE("spec_mix_lp_20000_is_bit_exact", "[spec_mix]") {
    auto spec = [](double hitLp, double sampleLp) {
        bd::SoundSpec s = load(R"({"version":2,"layer":{"hit":{"sample":{"name":"t","sr":48000,"b64":")" + tone(4800, 300) +
                               R"("}}},"mix":{"hit":{"on":true,"db":0},"sample":{"on":true,"db":0}}})");
        s.layer.hit.lp = hitLp;
        s.mix.sample.lp = sampleLp;
        return bd::buildPreMaster(s, 0).oMain;
    };
    const std::vector<float> ref = spec(20000, 20000);
    REQUIRE(spec(19000, 19000) == ref);
    REQUIRE(spec(2000, 20000) != ref);
    REQUIRE(spec(20000, 2000) != ref);
    // the default spec has lp 20000 on both
    REQUIRE(bd::SoundSpec().layer.hit.lp == 20000);
    REQUIRE(bd::SoundSpec().mix.sample.lp == 20000);
}

TEST_CASE("spec_mix_json_round_trip", "[spec_mix]") {
    // without the plugin keys the text has none of them (the page specs' text hashes: spec_mix_page_specs_unchanged)
    const std::string f = write(bd::factory808());
    for (const char* k : {R"("mix")", R"("bend")", R"("env")", R"("lp")", R"("len")"}) {
        INFO(k);
        REQUIRE(f.find(k) == std::string::npos);
    }
    REQUIRE_FALSE(bd::factory808().mix.present);
    REQUIRE(bd::factory808().bend == 0);
    REQUIRE(bd::factory808().env == 0);

    bd::SoundSpec s = bd::factory808();
    s.mix = bd::mixFromLegacy(s);
    s.mix.body.db = 3.5;
    s.mix.hit = {-12, true};
    s.mix.sample.db = -20;
    s.mix.sample.on = true;
    s.mix.sample.offset = 4;
    s.mix.sample.hp = 150;
    s.mix.sample.lp = 6000;
    s.mix.noise = {-30, true};
    s.mix.sub = {-60, false};
    s.bend = -0.25;
    s.env = 1;
    s.layer.hit.lp = 5000;
    s.layer.noise.len = bd::SoundSpec::Layer::Noise::Len::note;
    const std::string text = write(s);
    const bd::SoundSpec b = load(text);
    REQUIRE(b.mix == s.mix);
    REQUIRE(b.bend == -0.25);
    REQUIRE(b.env == 1);
    REQUIRE(b.layer.hit.lp == 5000);
    REQUIRE(b.layer.noise.len == bd::SoundSpec::Layer::Noise::Len::note);
    REQUIRE(write(b) == text);
    // the places of the new keys
    REQUIRE(text.find(R"("release":{"mode":"time","ms":100,"c":-0.3},"env":1,"layer":)") != std::string::npos);
    REQUIRE(text.find(R"("hp":20,"lp":5000,"follow")") != std::string::npos);
    REQUIRE(text.find(R"("decay":40,"len":"note"})") != std::string::npos);
    REQUIRE(text.find(R"("wave":"sine","bend":-0.25,"sub":)") != std::string::npos);
    REQUIRE(text.find(R"(,"mix":{"body":{"db":3.5,"on":true},"hit":{"db":-12,"on":true},"sample":{"db":-20,"on":true,"offset":4,"hp":150,)"
                      R"("lp":6000},"noise":{"db":-30,"on":true},"sub":{"db":-60,"on":false}},"length":)") != std::string::npos);
}

TEST_CASE("spec_mix_json_clamps_and_defaults", "[spec_mix]") {
    // an empty mix object is a present mix with the default lanes
    const bd::SoundSpec e = load(R"({"mix":{}})");
    REQUIRE(e.mix.present);
    REQUIRE(e.mix == [] {
        Mix m;
        m.present = true;
        return m;
    }());
    REQUIRE(e.mix.body == Mix::Lane{0, true});
    REQUIRE(e.mix.hit == Mix::Lane{-8, false});
    REQUIRE(e.mix.sample.db == -8);
    REQUIRE_FALSE(e.mix.sample.on);
    REQUIRE(e.mix.noise == Mix::Lane{-6, false});
    REQUIRE(e.mix.sub == Mix::Lane{-6, true});
    // not an object: no mix
    REQUIRE_FALSE(load(R"({"mix":3})").mix.present);
    REQUIRE_FALSE(load(R"({"mix":null})").mix.present);

    const bd::SoundSpec c = load(R"({"mix":{"body":{"db":40,"on":"yes"},"hit":{"db":-100,"on":true},)"
                                 R"("sample":{"db":"x","offset":99,"hp":1,"lp":50},"noise":{"db":-61},"sub":{"on":false}},)"
                                 R"("bend":7,"env":1.4,"layer":{"hit":{"lp":100000},"noise":{"len":"long"}}})");
    REQUIRE(c.mix.body == Mix::Lane{12, true});  // a non-bool "on" keeps the default
    REQUIRE(c.mix.hit == Mix::Lane{-60, true});
    REQUIRE(bd::laneGain(c.mix.hit) == 0);
    REQUIRE(c.mix.sample.db == -8);
    REQUIRE(c.mix.sample.offset == 20);
    REQUIRE(c.mix.sample.hp == 20);
    REQUIRE(c.mix.sample.lp == 200);
    REQUIRE(c.mix.noise.db == -60);
    REQUIRE(c.mix.sub == Mix::Lane{-6, false});
    REQUIRE(c.bend == 1);
    REQUIRE(c.env == 1);
    REQUIRE(c.layer.hit.lp == 20000);
    REQUIRE(c.layer.noise.len == bd::SoundSpec::Layer::Noise::Len::short_);
    const bd::SoundSpec n = load(R"({"bend":-3,"env":-2,"layer":{"hit":{"lp":10},"noise":{"len":"note"}}})");
    REQUIRE(n.bend == -1);
    REQUIRE(n.env == 0);
    REQUIRE(n.layer.hit.lp == 200);
    REQUIRE(n.layer.noise.len == bd::SoundSpec::Layer::Noise::Len::note);
    REQUIRE_FALSE(n.mix.present);
}

// ---------------------------------------------------------------------------------------------------------------------
// R1 (review should-1; owner: no click at any end of the sound): in the plugin path (a spec with mix) every layer starts on
// a 0.5 ms half cosine at its own start and, when it stops before the sound, ends on one to exactly 0. Checked on the
// engine (bd::render) against the same KickParams with mixed = false (the old, unfaded lane): equal outside the edges,
// the old lane times the half cosine inside them.
namespace {

constexpr double kEdgePi = 3.14159265358979323846;

double halfCos(int i, int fadeN) { return 0.5 - 0.5 * std::cos((kEdgePi * i) / fadeN); }

std::vector<float> renderLaneOnly(bd::KickParams k, bool mixed, int os, bool click, bool noise) {
    k.mixed = mixed;
    bd::RenderOpts o;
    o.oversample = os;
    o.noLimit = true;
    o.mute.body = o.mute.sub = o.mute.rumble = true;
    o.mute.click = !click;
    o.mute.noise = !noise;
    return bd::render(k, o).samples;
}

double maxStepOf(const std::vector<float>& x) {
    double m = 0;
    for (std::size_t i = 1; i < x.size(); ++i) m = std::max(m, std::fabs(static_cast<double>(x[i]) - x[i - 1]));
    return m;
}

// x[from, from + fadeN) == old * the half cosine in (out: mirrored at the end), every other sample bit for bit
void requireEdge(const std::vector<float>& now, const std::vector<float>& old, std::size_t from, std::size_t len, int fadeN,
                 bool out) {
    REQUIRE(now.size() == old.size());
    for (std::size_t i = 0; i < now.size(); ++i) {
        double g = 1;
        if (i >= from && i < from + static_cast<std::size_t>(fadeN)) g *= halfCos(static_cast<int>(i - from), fadeN);
        const std::size_t last = from + len - 1;
        if (out && i <= last && i + static_cast<std::size_t>(fadeN) > last) g *= halfCos(static_cast<int>(last - i), fadeN);
        INFO("sample " << i << " g " << g);
        if (g == 1) REQUIRE(now[i] == old[i]);
        else REQUIRE(std::fabs(static_cast<double>(now[i]) - g * old[i]) <= 1e-6 * (1 + std::fabs(old[i])));
    }
}

}  // namespace

TEST_CASE("spec_mix_lane_edges_sample_starts_and_stops_on_half_cosines", "[spec_mix]") {
    // a wav at full level on both ends: 0.8 cos of 100 Hz, 50 ms (5 whole periods), at 3 ms (144 samples)
    std::vector<float> pcm(2400);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<float>(0.8 * std::cos(6.283185307179586 * 100 * static_cast<double>(i) / 48000));
    REQUIRE(std::fabs(pcm.back()) > 0.79f);
    const bd::SoundSpec s = load(R"({"version":2,"layer":{"hit":{"source":"off","sample":{"name":"t","sr":48000,"b64":")" +
                                 bd::f32ToB64(pcm) + R"("}}},"mix":{"body":{"on":false},"sub":{"on":false},)"
                                 R"("sample":{"on":true,"db":0,"offset":3}}})");
    const bd::KickParams k = bd::buildKick(s, 0);
    REQUIRE(k.mixed);
    REQUIRE(k.sample.level == 1);
    const auto now = renderLaneOnly(k, true, 4, true, false), old = renderLaneOnly(k, false, 4, true, false);
    REQUIRE(144 + 2400 < now.size());   // the lane stops before the sound
    requireEdge(now, old, 144, 2400, 24, true);
    CHECK(now[144] == 0.0f);
    CHECK(now[144 + 2399] == 0.0f);
    // the old lane jumped by its full level at both ends; the new one moves no more than the half cosine and the tone
    const double level = 0.8 * std::pow(10, k.out.gain / 20);
    CHECK(maxStepOf(old) > 0.9 * level);
    CHECK(maxStepOf(now) <= 1.5 * (level * 0.5 * kEdgePi / 24 + level * 6.283185307179586 * 100 / 48000));
}

TEST_CASE("spec_mix_lane_edges_noise_with_attack_0_starts_on_a_half_cosine", "[spec_mix]") {
    for (const char* type : {"hp", "bp", "lp"}) {
        INFO("type " << type);
        const bd::SoundSpec s = load(std::string(R"({"version":2,"layer":{"noise":{"level":1,"type":")") + type +
                                     R"(","freq":3000,"attack":0,"decay":60}},"mix":{"body":{"on":false},"sub":{"on":false},)"
                                     R"("noise":{"on":true,"db":0}}})");
        const bd::KickParams k = bd::buildKick(s, 0);
        REQUIRE(k.noise.attack == 0);
        const auto now = renderLaneOnly(k, true, 4, false, true), old = renderLaneOnly(k, false, 4, false, true);
        // the grain stops (below 1e-5 of its level) before the sound: there it also ends on the half cosine
        std::size_t end = old.size();
        while (end > 0 && old[end - 1] == 0) --end;
        REQUIRE(end > 48);
        REQUIRE(end < old.size());
        requireEdge(now, old, 0, end, 24, true);
        CHECK(now[0] == 0.0f);
        CHECK(now[end - 1] == 0.0f);
    }
    // the short noise with its own attack of 0.5 ms (the default) already rises on a half cosine: kept bit for bit
    const bd::SoundSpec d = load(R"({"version":2,"layer":{"noise":{"level":1,"type":"hp","attack":0.5}},)"
                                 R"("mix":{"body":{"on":false},"sub":{"on":false},"noise":{"on":true,"db":0}}})");
    const bd::KickParams kd = bd::buildKick(d, 0);
    REQUIRE(kd.noise.attack == 0.5);
    CHECK(renderLaneOnly(kd, true, 4, false, true) == renderLaneOnly(kd, false, 4, false, true));
}

TEST_CASE("spec_mix_lane_edges_tick_starts_and_stops_on_half_cosines", "[spec_mix]") {
    // at oversample 1 the tick is added at 48 kHz (no decimation filter): the edge is exact; offset 2 ms = 96 samples
    const bd::SoundSpec s = load(R"({"version":2,"layer":{"hit":{"offset":2,"click":{"decay":10}}},)"
                                 R"("mix":{"body":{"on":false},"sub":{"on":false},"hit":{"on":true,"db":0}}})");
    const bd::KickParams k = bd::buildKick(s, 0);
    REQUIRE(k.click.source == bd::ClickSource::Synth);
    REQUIRE(k.click.level == 1);
    const auto now = renderLaneOnly(k, true, 1, true, false), old = renderLaneOnly(k, false, 1, true, false);
    const std::size_t len = static_cast<std::size_t>(std::ceil(k.click.synth.decay * 48 * 1.4));
    REQUIRE(96 + len < now.size());
    requireEdge(now, old, 96, len, 24, true);
    CHECK(now[96] == 0.0f);
    CHECK(std::fabs(old[96]) > 0);   // the old tick starts on a step
}
