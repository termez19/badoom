// golden_sound_ and golden_takes_: bd::renderSoundParts / bd::buildNoteTake against node ref/js/takes.js chain 'master'
// (renderSoundParts, note with { chain: 'master' }) on the 'sound' and 'take' cases of the golden manifest, all channels.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "core/jsmath.h"
#include "core/json.h"
#include "core/dsp/curves.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"
#include "core/voice/sync_take_source.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
#include "core/master/master_limit.h"
#include "core/master/master_settings.h"

namespace golden = bd::test::golden;
namespace json = bd::json;

namespace {

// The take of the manifest case must be passable straight as a bd::RenderFn.
static_assert(std::is_convertible_v<decltype(&bd::buildNoteTake), bd::RenderFn>);

double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

golden::Tier tierOf(const json::Value& c) { return c.str("tier") == "D" ? golden::Tier::D : golden::Tier::K; }

const json::Value* findCase(const std::vector<json::Value>& cs, const std::string& id) {
    for (const json::Value& c : cs)
        if (c.str("id") == id) return &c;
    return nullptr;
}

// One channel of a case: compared with its file when the JS wrote one, else the C++ buffer must be empty (R: mono take,
// sub: no sub). Returns false on a mismatch; counts the compared buffers.
bool checkPart(const json::Value& c, const char* key, const std::vector<float>& got, golden::Tier tier, int& compared) {
    const std::string id = c.str("id");
    const json::Value& files = c.obj("files");
    if (!files.has(key)) {
        INFO(id << " " << key << ": no JS file, C++ has " << got.size() << " samples");
        CHECK(got.empty());
        return got.empty();
    }
    const golden::Result r = golden::compare(golden::loadF32(golden::goldenDir() / files.str(key)), got, tier);
    golden::print(id + "." + key, r);
    INFO(id << " " << key << " first bad " << r.firstBadIndex);
    CHECK(r.pass);
    ++compared;
    return r.pass;
}

// One take case checked against its files; returns true when everything matches.
bool checkTake(const json::Value& c, const bd::NoteTake& t, int& compared) {
    const std::string id = c.str("id");
    const golden::Tier tier = tierOf(c);
    bool ok = true;
    auto check = [&](bool v, const char* what) {
        if (!v) std::printf("  %s: %s differs\n", id.c_str(), what);
        CHECK(v);
        ok = ok && v;
    };
    check(checkPart(c, "o", t.o, tier, compared), "o");
    check(checkPart(c, "h", t.h, tier, compared), "h");
    check(checkPart(c, "oR", t.oR, tier, compared), "oR");
    check(checkPart(c, "hR", t.hR, tier, compared), "hR");
    check(checkPart(c, "rel", t.rel, golden::Tier::R, compared), "rel");
    check(t.oR.empty() == t.hR.empty(), "oR and hR");
    check(t.semi == static_cast<int>(c.num("semi", 0)), "semi");
    check(golden::relEq(t.th, c.num("th", -1), 0) && t.th == c.num("th", -1), "th");
    check(t.len == c.num("len", -1), "len");
    check(t.s0 == static_cast<int>(c.num("s0", -1)), "s0");
    check(t.s1 == static_cast<int>(c.num("s1", -1)), "s1");
    check(t.k == static_cast<int>(c.num("k", -1)), "k");
    check(golden::relEq(t.err, c.num("err", -1), 1e-9), "err");
    check(golden::relEq(t.fh, c.num("fh", -1), 1e-9), "fh");
    check(t.relDur == c.num("relDur", -1), "relDur");
    return ok;
}

std::vector<double> widen(const std::vector<float>& x) { return std::vector<double>(x.begin(), x.end()); }
double dB(double g) { return 20 * std::log10(g); }

// What the voice plays of h: h[0..s1) then turns of h[s0..s1) (resampler.h LoopAcc).
std::vector<double> played(const std::vector<float>& h, int s0, int s1, int turns) {
    std::vector<double> y(h.begin(), h.begin() + s1);
    for (int k = 0; k < turns; ++k) y.insert(y.end(), h.begin() + s0, h.begin() + s1);
    return y;
}

// Every knob of the master on, dirt and sub on: the most work a take can take.
bd::SoundSpec allOnSpec() {
    bd::SoundSpec s = bd::legacy808();
    s.sub.on = true;
    s.sub.db = -3;
    s.dirt.amount = 0.6;
    s.dirt.character = bd::dirt::Character::Torn;
    s.master.filter.amount = 0.3;
    s.master.filter.res = 0.5;
    s.master.filter.slope = 24;
    s.master.wide.amount = 1;
    s.master.out.push = 0.8;
    s.master.out.mode = bd::master::MasterSettings::Mode::both;
    return s;
}

template <class F>
double bestOf3(F&& f) {
    double best = 1e30;
    for (int i = 0; i < 3; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        best = std::min(best, msSince(t0));
    }
    return best;
}

}  // namespace

TEST_CASE("golden_sound_cases", "[golden_sound]") {
    const std::vector<json::Value> cs = golden::cases("sound");
    REQUIRE(cs.size() >= 22);
    int passed = 0, compared = 0;
    for (const json::Value& c : cs) {
        const std::string id = c.str("id");
        const golden::Tier tier = tierOf(c);
        const bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        const auto t0 = std::chrono::steady_clock::now();
        const bd::SoundParts p = bd::renderSoundParts(spec, static_cast<int>(c.num("q", 4)));
        const double ms = msSince(t0);
        std::printf("%s render %.0f ms\n", id.c_str(), ms);
        bool ok = checkPart(c, "samples", p.samples, tier, compared);
        ok = checkPart(c, "samplesR", p.samplesR, tier, compared) && ok;
        ok = checkPart(c, "main", p.main, tier, compared) && ok;
        ok = checkPart(c, "mainR", p.mainR, tier, compared) && ok;
        ok = checkPart(c, "sub", p.sub, tier, compared) && ok;
        CHECK(static_cast<double>(p.samples.size()) == c.num("n", -1));
        CHECK(static_cast<double>(p.samples.size()) == std::round(c.num("len", -1) * 48));
        CHECK(p.samplesR.empty() == p.mainR.empty());
        CHECK(golden::relEq(p.subGain, c.obj("meters").num("subGain", -1), 1e-9));
        // renderSound is the left samples of the parts
        if (id == "sm_808" || id == "sm_trim_500") CHECK(bd::renderSound(spec, static_cast<int>(c.num("q", 4))) == p.samples);
        if (ok) ++passed;
    }
    std::printf("golden_sound_cases: %zu cases, %d buffers compared\n", cs.size(), compared);
    REQUIRE(passed == static_cast<int>(cs.size()));
}

TEST_CASE("golden_sound_out_minus_main_is_scaled_sub", "[golden_sound]") {
    // U3 + the master's one static cap: per channel output - main == sub * subGain (float rounding only)
    const std::vector<json::Value> cs = golden::cases("sound");
    REQUIRE(cs.size() >= 22);
    int stereo = 0;
    for (const json::Value& c : cs) {
        const bd::SoundParts p = bd::renderSoundParts(bd::fromJson(c.obj("spec")), static_cast<int>(c.num("q", 4)));
        auto worstOf = [&](const std::vector<float>& out, const std::vector<float>& main) {
            REQUIRE(main.size() == out.size());
            REQUIRE((p.sub.empty() || p.sub.size() == out.size()));
            double w = 0;
            for (std::size_t i = 0; i < out.size(); ++i)
                w = std::max(w, std::fabs(static_cast<double>(out[i]) - static_cast<double>(main[i]) -
                                          (p.sub.empty() ? 0.0 : static_cast<double>(p.sub[i]))));
            return w;
        };
        const double wl = worstOf(p.samples, p.main);
        INFO(c.str("id") << " L worst " << wl);
        CHECK(wl < 2e-7);
        if (!p.samplesR.empty()) {
            ++stereo;
            const double wr = worstOf(p.samplesR, p.mainR);
            INFO(c.str("id") << " R worst " << wr);
            CHECK(wr < 2e-7);
        }
    }
    CHECK(stereo >= 1);
}

TEST_CASE("golden_takes_cases", "[golden_takes]") {
    const std::vector<json::Value> cs = golden::cases("take");
    REQUIRE(cs.size() >= 30);
    int passed = 0, compared = 0;
    for (const json::Value& c : cs) {
        const bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        const auto t0 = std::chrono::steady_clock::now();
        bd::TakeMeters m;
        const std::unique_ptr<bd::NoteTake> t = bd::finishTake(bd::buildPreMaster(spec, static_cast<int>(c.num("semi", 0))), spec.master, &m);
        const double ms = msSince(t0);
        REQUIRE(t != nullptr);
        std::printf("%s take %.0f ms\n", c.str("id").c_str(), ms);
        bool ok = checkTake(c, *t, compared);
        const json::Value& mt = c.obj("meters");
        const bool meters = golden::relEq(m.subGain, mt.num("subGain", -1), 1e-9) && golden::relEq(m.subGainO, mt.num("subGainO", -1), 1e-9) &&
                            golden::relEq(m.loopSubGain, mt.num("loopSubGain", -1), 1e-9);
        INFO(c.str("id") << " subGain " << m.subGain << " subGainO " << m.subGainO << " loopSubGain " << m.loopSubGain);
        CHECK(meters);
        if (ok && meters) ++passed;
    }
    std::printf("golden_takes_cases: %zu cases, %d buffers compared\n", cs.size(), compared);
    REQUIRE(passed == static_cast<int>(cs.size()));
}

TEST_CASE("golden_takes_build_is_premaster_then_finish", "[golden_takes]") {
    // buildNoteTake == finishTake(buildPreMaster(spec, semi), spec.master), bit for bit
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_m_wide060_torn");
    REQUIRE(c != nullptr);
    const bd::SoundSpec spec = bd::fromJson(c->obj("spec"));
    const std::unique_ptr<bd::NoteTake> a = bd::buildNoteTake(spec, 0);
    const std::unique_ptr<bd::NoteTake> b = bd::finishTake(bd::buildPreMaster(spec, 0), spec.master);
    REQUIRE(!a->hR.empty());
    CHECK(a->o == b->o);
    CHECK(a->h == b->h);
    CHECK(a->oR == b->oR);
    CHECK(a->hR == b->hR);
    CHECK(a->rel == b->rel);
}

TEST_CASE("golden_takes_808_semi_0_known_values", "[golden_takes]") {
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_808_semi_0");
    REQUIRE(c != nullptr);
    const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(bd::fromJson(c->obj("spec")), 0);
    REQUIRE(t != nullptr);
    CHECK(t->th == 200);
    CHECK(t->s0 == 9984);
    CHECK(t->k == 11);
    CHECK(t->s1 == 19584);
    CHECK(t->semi == 0);
    CHECK(t->oR.empty());   // master defaults: wide 0, the take stays mono
    CHECK(t->hR.empty());
    CHECK(t->generation == 0);
    CHECK(t->users.load() == 0);
}

namespace {

// A decaying tone at 48 kHz, n frames, as a layer sample (timing only).
std::shared_ptr<const bd::LayerSample> timingSample(int n) {
    std::vector<float> x(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        x[static_cast<std::size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.141592653589793 * 900.0 * i / 48000) * std::exp(-i / 9000.0));
    return bd::makeSample(48000, bd::f32ToB64(x), "timing", bd::kMaxSampleFrames);
}

struct TimingCase {
    std::string id;
    bd::SoundSpec spec;
    int semi = 0;
};

}  // namespace

TEST_CASE("golden_takes_render_time", "[golden_takes]") {
    // Release timing (printed, no asserts): master defaults (clean, dirt) and everything on; the split shows what a PreMaster cache saves.
    // Step 3 rows: the factory, the hold mark, the noise layer with hold 1500, a click, a 1 s sample (fixed and following the key),
    // and every layer together with dirt TORN 0.6. 1200 ms 808 with sub, 48 kHz.
    const std::vector<json::Value> cs = golden::cases("take");
    std::vector<TimingCase> specs;
    for (const char* id : {"tm_808_semi_0", "tm_dirt_torn_060_semi_0"}) {
        const json::Value* c = findCase(cs, id);
        REQUIRE(c != nullptr);
        specs.push_back({id, bd::fromJson(c->obj("spec")), 0});
    }
    specs.push_back({"all_on", allOnSpec(), 0});
    specs.push_back({"s3_factory808", bd::factory808(), 0});
    {
        bd::SoundSpec s = bd::legacy808();
        s.ampHold = 1;
        specs.push_back({"s3_hold_mark", s, 0});
        s = bd::legacy808();
        s.layer.noise.level = 0.7;
        s.layer.noise.hold = 1500;
        s.layer.noise.decay = 300;
        specs.push_back({"s3_noise_hold_1500", s, 0});
        s = bd::legacy808();
        s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::click;
        s.layer.hit.level = 0.6;
        specs.push_back({"s3_click", s, 0});
        s = bd::legacy808();
        s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::sample;
        s.layer.hit.level = 0.8;
        s.layer.hit.sample = timingSample(48000);
        specs.push_back({"s3_sample_1s", s, 0});
        specs.push_back({"s3_sample_1s_semi_7_fixed", s, 7});
        s.layer.hit.follow = true;
        specs.push_back({"s3_sample_1s_follow_semi_7", s, 7});
        s = bd::factory808();
        s.layer.noise.level = 0.7;
        s.layer.noise.hold = 1500;
        s.layer.noise.decay = 300;
        s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::sample;
        s.layer.hit.level = 0.8;
        s.layer.hit.sample = timingSample(48000);
        s.dirt.amount = 0.6;
        s.dirt.character = bd::dirt::Character::Torn;
        specs.push_back({"s3_all_layers_dirt_torn_060", s, 0});
    }
    for (const auto& tc : specs) {
        const auto& spec = tc.spec;
        const int semi = tc.semi;
        const double full = bestOf3([&] { REQUIRE(bd::buildNoteTake(spec, semi) != nullptr); });
        const double pre = bestOf3([&] { REQUIRE(bd::buildPreMaster(spec, semi).s1 > 0); });
        const bd::PreMaster pm = bd::buildPreMaster(spec, semi);
        const double fin = bestOf3([&] { REQUIRE(bd::finishTake(pm, spec.master) != nullptr); });
        std::printf("TIMING buildNoteTake %s best of 3: %.1f ms (buildPreMaster %.1f ms, finishTake %.1f ms)\n", tc.id.c_str(), full, pre, fin);
    }
}

TEST_CASE("golden_takes_render_fn_through_sync_source", "[golden_takes]") {
    // buildNoteTake goes straight into a SyncTakeSource.
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_808_semi_0");
    REQUIRE(c != nullptr);
    bd::SyncTakeSource src(bd::buildNoteTake);
    src.setSpec(bd::fromJson(c->obj("spec")));
    double corr = 0;
    const bd::NoteTake* t = src.acquire(0, corr);
    REQUIRE(t != nullptr);
    CHECK(t->s0 == 9984);
    CHECK(corr == 1);
    src.release(t);
}

TEST_CASE("golden_takes_factory_tp_under_ceiling", "[golden_takes]") {
    // The factory sound and its take (o, and h as the voice plays it: h[0..s1) then 4 loop turns): true peak <= the master
    // ceiling + 0.02 dB. The raw h buffer is printed only: past s1 it is never played and it stops mid-wave at its end, so the
    // true peak's zero padding there reads an overshoot that no one hears (+0.07 dBTP for the factory 808).
    const bd::SoundSpec spec = bd::legacy808();
    REQUIRE(spec.sub.on);
    const double ceilDb = bd::master::normalize(spec.master).out.ceiling;
    const bd::SoundParts p = bd::renderSoundParts(spec, 4);
    const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(spec, 0);
    REQUIRE(t != nullptr);
    const double tpS = dB(bd::master::truePeak(widen(p.samples))), tpO = dB(bd::master::truePeak(widen(t->o))),
                 tpH = dB(bd::master::truePeak(widen(t->h))), tpP = dB(bd::master::truePeak(played(t->h, t->s0, t->s1, 4)));
    std::printf("factory TP dBTP: sound %.3f, o %.3f, h raw %.3f (not checked), h played %.3f (ceiling %.2f)\n", tpS, tpO, tpH, tpP, ceilDb);
    CHECK(tpS <= ceilDb + 0.02);
    CHECK(tpO <= ceilDb + 0.02);
    CHECK(tpP <= ceilDb + 0.02);
    CHECK(tpS > ceilDb - 3);   // the master works, it does not mute
}

TEST_CASE("golden_takes_loop_seam_master", "[golden_takes]") {
    // wide 1 + both with push 0.8: over 4 loop turns of h the step at the seam is no bigger than the biggest step inside.
    // Dirt on, so the loop has highs above the wide crossover and R really differs from L.
    bd::SoundSpec spec = bd::legacy808();
    spec.dirt.amount = 0.6;
    spec.dirt.character = bd::dirt::Character::Torn;
    spec.master.wide.amount = 1;
    spec.master.out.push = 0.8;
    spec.master.out.mode = bd::master::MasterSettings::Mode::both;
    const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(spec, 0);
    REQUIRE(t != nullptr);
    REQUIRE(!t->hR.empty());
    CHECK(t->hR != t->h);
    const std::size_t Lp = static_cast<std::size_t>(t->s1 - t->s0);
    for (const std::vector<float>* ch : {&t->h, &t->hR}) {
        std::vector<double> y;
        for (int k = 0; k < 4; ++k) y.insert(y.end(), ch->begin() + t->s0, ch->begin() + t->s1);
        double seam = 0, inner = 0;
        for (std::size_t i = 0; i + 1 < y.size(); ++i) {
            const double d = std::fabs(y[i + 1] - y[i]);
            if ((i + 1) % Lp == 0) seam = std::max(seam, d);
            else inner = std::max(inner, d);
        }
        std::printf("loop seam %s: seam step %.6f, max inner step %.6f\n", ch == &t->h ? "L" : "R", seam, inner);
        CHECK(seam <= 1.001 * inner);
    }
}

TEST_CASE("golden_takes_hot_sub_loop_sub_level", "[golden_takes]") {
    // The sub level never steps: with the main zeroed, h is the sub at gs everywhere, through the loop and its cross-fade.
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_m_hotsub_loop");
    REQUIRE(c != nullptr);
    const bd::SoundSpec spec = bd::fromJson(c->obj("spec"));
    const bd::PreMaster pm = bd::buildPreMaster(spec, 0);
    REQUIRE(!pm.hSub.empty());

    // the real hot-sub case (printed)
    bd::TakeMeters real;
    const std::unique_ptr<bd::NoteTake> t = bd::finishTake(pm, spec.master, &real);
    const double ceilDb = bd::master::normalize(spec.master).out.ceiling;
    std::vector<double> turnsL, turnsR;
    for (int k = 0; k < 4; ++k) {
        turnsL.insert(turnsL.end(), t->h.begin() + t->s0, t->h.begin() + t->s1);
        if (!t->hR.empty()) turnsR.insert(turnsR.end(), t->hR.begin() + t->s0, t->hR.begin() + t->s1);
    }
    const double tpTurn = std::max(bd::master::truePeak(turnsL), turnsR.empty() ? 0.0 : bd::master::truePeak(turnsR));
    std::printf("hot sub: subGain %.6f subGainO %.6f loopSubGain %.6f, loop-turn TP %.3f dB over the ceiling\n", real.subGain,
                real.subGainO, real.loopSubGain, dB(tpTurn) - ceilDb);

    // the main zeroed
    bd::PreMaster z = pm;
    std::fill(z.oMain.begin(), z.oMain.end(), 0.0f);
    std::fill(z.hMain.begin(), z.hMain.end(), 0.0f);
    std::fill(z.loopMain.begin(), z.loopMain.end(), 0.0f);
    bd::TakeMeters m;
    const std::unique_ptr<bd::NoteTake> s = bd::finishTake(z, spec.master, &m);
    const double gs = m.subGain;
    REQUIRE(gs < 1);   // the sub is hot: the master caps it
    REQUIRE(s->h.size() == pm.hSub.size());
    // expected: the sub at gs, cross-faded into the same sub at gs one loop later (the cross-fade of heldLoop)
    const long long n = static_cast<long long>(pm.hSub.size()), Lp = pm.s1 - pm.s0;
    const long long xa = static_cast<long long>(std::floor(pm.th * 48 + 0.5)) + 48, xb = pm.s0 - 48;
    double worst = 0;
    for (long long i = 0; i < n; ++i) {
        double e = static_cast<double>(static_cast<float>(static_cast<double>(pm.hSub[static_cast<std::size_t>(i)]) * gs));
        if (i >= xa) {
            const double w = i >= xb ? 1 : static_cast<double>(i - xa) / static_cast<double>(xb - xa), ww = w * w * (3 - 2 * w);
            const long long k = (((i - pm.s0) % Lp) + Lp) % Lp;
            e = e * (1 - ww) + static_cast<double>(pm.hSub[static_cast<std::size_t>(pm.s0 + k)]) * gs * ww;
        }
        worst = std::max(worst, std::fabs(static_cast<double>(s->h[static_cast<std::size_t>(i)]) - e));
        if (!s->hR.empty()) worst = std::max(worst, std::fabs(static_cast<double>(s->hR[static_cast<std::size_t>(i)]) - e));
    }
    std::printf("hot sub, main zeroed: gs %.6f, loopSubGain %.6f, worst |h - sub * gs| %.3e\n", gs, m.loopSubGain, worst);
    CHECK(worst < 2e-7);
}

// ---- step 3: the hold mark on an amp dot (PLAN 3.3, W2-B) ----

TEST_CASE("golden_hold_200_equals_unmarked_808_take", "[golden_hold]") {
    // the mark on the dot at t 200 of the factory: th is today's 200, so the take is the take of the unmarked sound, bit for bit
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* a = findCase(cs, "tm_hold_200_semi_0");
    const json::Value* b = findCase(cs, "tm_808_semi_0");
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    const bd::SoundSpec sa = bd::fromJson(a->obj("spec")), sb = bd::fromJson(b->obj("spec"));
    CHECK(sa.ampHold == 1);
    CHECK(sb.ampHold == -1);
    const std::unique_ptr<bd::NoteTake> ta = bd::buildNoteTake(sa, 0), tb = bd::buildNoteTake(sb, 0);
    REQUIRE(ta != nullptr);
    REQUIRE(tb != nullptr);
    CHECK(ta->th == 200);
    CHECK(ta->o == tb->o);
    CHECK(ta->h == tb->h);
    CHECK(ta->rel == tb->rel);
    CHECK(ta->s0 == tb->s0);
    CHECK(ta->s1 == tb->s1);
}

TEST_CASE("golden_hold_time_of_matches_manifest", "[golden_hold]") {
    // holdTimeOf = the th of the manifest and of the take, for the marked cases and for an unmarked one
    const std::vector<json::Value> cs = golden::cases("take");
    int n = 0;
    for (const json::Value& c : cs) {
        const std::string id = c.str("id");
        if (id.rfind("tm_hold_", 0) != 0 && id != "tm_808_semi_0" && id != "tm_trim300_semi_0") continue;
        const bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        const int semi = static_cast<int>(c.num("semi", 0));
        const double th = c.num("th", -1);
        INFO(id << " manifest th " << th << " holdTimeOf " << bd::holdTimeOf(spec, semi));
        CHECK(bd::holdTimeOf(spec, semi) == th);
        CHECK(bd::buildPreMaster(spec, semi).th == th);
        ++n;
    }
    CHECK(n >= 8);
    // the defaults of the helper, and the clamps: a mark never leaves 1..min(len, 2400)
    bd::SoundSpec far = bd::legacy808();
    far.length = 3000;
    far.amp = {bd::Dot{0, 1, 0}, bd::Dot{2800, 0.8, -0.2}, bd::Dot{3000, 0, 0}};
    far.ampHold = 1;
    CHECK(bd::holdTimeOf(far) == 2400);
    far.amp[1].t = 0;   // all marked time at 0 (a degenerate drawing): the floor of 1 ms
    CHECK(bd::holdTimeOf(far) == 1);
}

TEST_CASE("golden_hold_trim_moves_the_mark", "[golden_hold]") {
    // U2: the squeezed dot carries the mark; th is its new time (820 * 500 / 1200 on the factory, the loudest dot at 0)
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_hold_trim500_semi_0");
    REQUIRE(c != nullptr);
    const bd::SoundSpec spec = bd::fromJson(c->obj("spec"));
    const bd::LengthResult a = bd::applyLength(spec, spec.length);
    REQUIRE(a.ampHold == 2);
    CHECK(bd::holdTimeOf(spec) == a.amp[2].t);
    CHECK(a.amp[2].t < 400);
}

TEST_CASE("golden_hold_s0", "[golden_hold]") {
    // S = 0: the marked dot has gain 0. gh = 0, the rel curve is all zeros (guarded, no division by zero), h is silent after th
    const std::vector<json::Value> cs = golden::cases("take");
    const json::Value* c = findCase(cs, "tm_hold_s0_semi_0");
    REQUIRE(c != nullptr);
    const bd::SoundSpec spec = bd::fromJson(c->obj("spec"));
    REQUIRE(spec.ampHold == 1);
    const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(spec, 0);
    REQUIRE(t != nullptr);
    CHECK(t->th == 200);
    for (float v : t->h) REQUIRE(std::isfinite(v));
    for (float v : t->o) REQUIRE(std::isfinite(v));
    REQUIRE(!t->rel.empty());
    // The curve is the page's smoothed ramp: the first wn = 24 pad entries are 1 (D = 160 ms, 6 ms window at 0.25 ms) and the
    // Hann window slides over them, so rel starts at 1 and falls to 0 within 24 steps; from step 24 on every window sees only
    // the gh = 0 zeros: exactly 0. (The gain curve itself is all zeros: gh = 0 is guarded in buildPreMaster.)
    CHECK(t->rel[0] == 1.0f);
    for (std::size_t i = 0; i < t->rel.size(); ++i) {
        REQUIRE(std::isfinite(t->rel[i]));
        if (i > 0) CHECK(t->rel[i] <= t->rel[i - 1]);
        if (i >= 24) CHECK(t->rel[i] == 0.0f);
    }
    double peakAfter = 0;
    // the first 5 ms after th hold the ring of the filters (8.7e-4 at the sample th itself, 5e-19 after 5 ms)
    for (std::size_t i = static_cast<std::size_t>(std::lround(t->th * 48)) + 240; i < t->h.size(); ++i)
        peakAfter = std::max(peakAfter, static_cast<double>(std::fabs(t->h[i])));
    std::printf("golden_hold_s0: th %.1f, h peak from th + 5 ms %.3g\n", t->th, peakAfter);
    CHECK(peakAfter < 1e-6);
}

namespace {

// The spec of a golden case with the layer switched off (noise level 0, hit off): everything else equal.
bd::SoundSpec layerOff(bd::SoundSpec s) {
    s.layer = bd::SoundSpec::Layer();
    return s;
}

std::vector<json::Value> layerCases(const char* kind) {
    std::vector<json::Value> r;
    for (const json::Value& c : golden::cases(kind))
        if (c.str("id").find("_layer_") != std::string::npos) r.push_back(c);
    return r;
}

double maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
    double w = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        w = std::max(w, std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
    return w;
}

}  // namespace

TEST_CASE("golden_layer_sound_into_main_sub_untouched", "[golden_layer]") {
    // U3 with the layer (PLAN 3.6): the layer goes into the main before dirt; the sub of the sound is the same as without
    // the layer, bit for bit; output - main == sub * subGain (float rounding only) on the sm_layer_* cases.
    const std::vector<json::Value> cs = layerCases("sound");
    REQUIRE(cs.size() == 3);
    int withSub = 0;
    for (const json::Value& c : cs) {
        const std::string id = c.str("id");
        INFO(id);
        const int q = static_cast<int>(c.num("q", 4));
        const bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        const bd::SoundParts p = bd::renderSoundParts(spec, q);
        const bd::SoundParts off = bd::renderSoundParts(layerOff(spec), q);
        REQUIRE(p.samples.size() == p.main.size());
        double w = 0;
        for (std::size_t i = 0; i < p.samples.size(); ++i)
            w = std::max(w, std::fabs(static_cast<double>(p.samples[i]) - static_cast<double>(p.main[i]) -
                                      (p.sub.empty() ? 0.0 : static_cast<double>(p.sub[i]))));
        INFO("out - main - sub worst " << w);
        CHECK(w < 2e-7);
        // the scaled sub = the clean sub * subGain: the clean sub is the one without the layer
        REQUIRE(p.sub.empty() == off.sub.empty());
        if (!p.sub.empty()) {
            ++withSub;
            REQUIRE(p.sub.size() == off.sub.size());
            for (std::size_t i = 0; i < p.sub.size(); ++i) {
                const double a = p.subGain > 0 ? static_cast<double>(p.sub[i]) / p.subGain : 0;
                const double b = off.subGain > 0 ? static_cast<double>(off.sub[i]) / off.subGain : 0;
                if (std::fabs(a - b) > 1e-6 * std::max(1.0, std::fabs(b))) {
                    INFO("sub differs at " << i << ": " << a << " vs " << b);
                    CHECK(false);
                    break;
                }
            }
        }
        const double dm = maxDiff(p.main, off.main);
        INFO("main with - without the layer " << dm);
        CHECK(dm > 1e-3);  // the layer is heard, in the main
    }
    CHECK(withSub >= 2);
}

TEST_CASE("golden_layer_take_sub_untouched", "[golden_layer]") {
    // the PreMaster subs (o and h) of a layer take are the subs without the layer, bit for bit; the mains differ
    const std::vector<json::Value> cs = layerCases("take");
    REQUIRE(cs.size() >= 2);
    for (const json::Value& c : cs) {
        const std::string id = c.str("id");
        INFO(id);
        const int semi = static_cast<int>(c.num("semi", 0));
        const bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        const bd::PreMaster a = bd::buildPreMaster(spec, semi);
        const bd::PreMaster b = bd::buildPreMaster(layerOff(spec), semi);
        CHECK(a.oSub == b.oSub);
        CHECK(a.hSub == b.hSub);
        CHECK(a.th == b.th);
        CHECK(a.s0 == b.s0);
        CHECK(a.s1 == b.s1);
        CHECK(maxDiff(a.oMain, b.oMain) > 1e-3);
    }
}

/* ------------------------------------------------------------------ W4-C: noise in the held take (PLAN 3.6) */
namespace {

constexpr int kFl = 240;       // the end fade at 48 kHz: min(round(5 ms), floor(n * 0.1)), n here is far above 2400
constexpr int kLoopXf = 240;    // sound.cpp LOOP_XF: the melt writes h[s1 - 240 .. s1)

const json::Value& heldCase(const std::vector<json::Value>& cs, const char* id) {
    const json::Value* c = findCase(cs, id);
    REQUIRE(c != nullptr);
    return *c;
}

// sound.cpp evalRaw / cutAt (synth-dirt.html:262-269, 570-577), the same lines: the h curves of a held take
double evalRawRef(const std::vector<bd::Dot>& pts, bool log, double t) {
    const std::size_t n = pts.size();
    if (t <= pts[0].t) return pts[0].v;
    if (t >= pts[n - 1].t) return pts[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t) s++;
    const bd::Dot& a = pts[s];
    const bd::Dot& b = pts[s + 1];
    const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = bd::dsp::curveY(x, a.c);
    return log ? bd::jsm::exp(bd::jsm::log(a.v) + (bd::jsm::log(b.v) - bd::jsm::log(a.v)) * y) : a.v + (b.v - a.v) * y;
}
std::vector<bd::Dot> cutAtRef(const std::vector<bd::Dot>& pts, bool log, double th) {
    std::vector<bd::Dot> out;
    std::size_t i = 0;
    for (; i < pts.size() && pts[i].t < th - 1e-6; i++) out.push_back(bd::Dot{pts[i].t, pts[i].v, pts[i].c});
    if (i < pts.size() && !out.empty()) {
        bd::Dot& a = out.back();
        a.c = a.c * (th - a.t) / (pts[i].t - a.t);
    }
    out.push_back(bd::Dot{th, evalRawRef(pts, log, th), 0});
    return out;
}

// The h main render of a semi-0 held take (sound.cpp buildPreMaster / renderK) at `lengthMs`: NOSUB, oversample 2, no limiter.
std::vector<float> hRender(const bd::SoundSpec& spec, const bd::PreMaster& pm, double lengthMs) {
    REQUIRE(pm.semi == 0);
    const bd::KickParams K = bd::buildKick(spec);
    bd::KickParams ph = K;
    ph.length = lengthMs;
    ph.body.pitch = cutAtRef(K.body.pitch, true, pm.th);
    ph.body.amp = cutAtRef(K.body.amp, false, pm.th);
    bd::RenderOpts o;
    o.oversample = 2;
    o.noLimit = true;
    o.mute.sub = true;
    return bd::render(bd::normalize(bd::toJson(ph)), o).samples;
}

}  // namespace

TEST_CASE("golden_layer_held_noise_level_0_is_bit_for_bit", "[golden_layer]") {
    // noise level 0 never takes the long render: every other noise field set, the take equals the one without the layer
    const std::vector<json::Value> cs = golden::cases("take");
    for (const char* id : {"tm_layer_noise_hold1500_semi_0", "tm_layer_noise_sub_m1_semi_2"}) {
        INFO(id);
        const json::Value& c = heldCase(cs, id);
        const int semi = static_cast<int>(c.num("semi", 0));
        bd::SoundSpec zero = bd::fromJson(c.obj("spec"));
        REQUIRE(zero.layer.noise.hold >= 600);
        zero.layer.noise.level = 0;
        const bd::PreMaster a = bd::buildPreMaster(zero, semi), b = bd::buildPreMaster(layerOff(zero), semi);
        CHECK(a.oMain == b.oMain);
        CHECK(a.hMain == b.hMain);
        CHECK(a.loopMain == b.loopMain);
        const std::unique_ptr<bd::NoteTake> ta = bd::buildNoteTake(zero, semi), tb = bd::buildNoteTake(layerOff(zero), semi);
        CHECK(ta->h == tb->h);
        CHECK(ta->o == tb->o);
    }
}

TEST_CASE("golden_layer_held_same_noise_as_the_one_shot_before_the_hold_point", "[golden_layer]") {
    // without dirt: (h with layer - h without) == (o with layer - o without) on [0, th) within 1e-6 (the PreMaster mains);
    // the hold1500 case at semi 0 and the sub_m1 case with the dirt off at semi 2
    const std::vector<json::Value> cs = golden::cases("take");
    for (const char* id : {"tm_layer_noise_hold1500_semi_0", "tm_layer_noise_sub_m1_semi_2"}) {
        INFO(id);
        const json::Value& c = heldCase(cs, id);
        const int semi = static_cast<int>(c.num("semi", 0));
        bd::SoundSpec spec = bd::fromJson(c.obj("spec"));
        spec.dirt.amount = 0;
        const bd::PreMaster a = bd::buildPreMaster(spec, semi), b = bd::buildPreMaster(layerOff(spec), semi);
        REQUIRE(a.th == b.th);
        REQUIRE(a.hMain.size() == b.hMain.size());
        REQUIRE(a.hMain.size() < a.oMain.size());   // h is shorter than o: the case the rule is for
        const std::size_t nth = static_cast<std::size_t>(bd::jsRound(a.th * 48));
        REQUIRE(nth < a.hMain.size());
        double worst = 0, noisePk = 0;
        for (std::size_t i = 0; i < nth; ++i) {
            const double dh = static_cast<double>(a.hMain[i]) - b.hMain[i], dO = static_cast<double>(a.oMain[i]) - b.oMain[i];
            worst = std::max(worst, std::fabs(dh - dO));
            noisePk = std::max(noisePk, std::fabs(dO));
        }
        std::printf("golden_layer_held %s: |dh - do| on [0, th) worst %.3g (noise peak there %.3f)\n", id, worst, noisePk);
        CHECK(noisePk > 1e-2);   // the noise is there
        CHECK(worst <= 1e-6);
    }
}

TEST_CASE("golden_layer_held_end_fade_is_the_cut_long_render", "[golden_layer]") {
    // The h main of the noise take is the h render at the o length, cut to the h count; the last fl samples are that render
    // times endFade(i, fl). The reference render is checked first on the layer-off take (equal to its h main, melt aside).
    const std::vector<json::Value> cs = golden::cases("take");
    const bd::SoundSpec spec = bd::fromJson(heldCase(cs, "tm_layer_noise_hold1500_semi_0").obj("spec"));
    REQUIRE(spec.dirt.amount == 0);
    const bd::PreMaster pm = bd::buildPreMaster(spec, 0), off = bd::buildPreMaster(layerOff(spec), 0);
    const std::size_t n = pm.hMain.size(), meltA = static_cast<std::size_t>(pm.s1 - kLoopXf), meltB = static_cast<std::size_t>(pm.s1);
    REQUIRE(n == static_cast<std::size_t>(pm.s1 + 480));
    REQUIRE(meltB + kFl <= n);
    const double hLen = (pm.s1 + 480) / 48.0;
    // the reference: the layer-off h render equals the layer-off h main outside the melt
    const std::vector<float> refOff = hRender(layerOff(spec), off, hLen);
    REQUIRE(refOff.size() == n);
    std::size_t badOff = 0;
    for (std::size_t i = 0; i < n; ++i)
        if ((i < meltA || i >= meltB) && refOff[i] != off.hMain[i]) ++badOff;
    CHECK(badOff == 0);
    // the long render cut back: equal before the end fade (melt aside), times endFade(i, fl) in it
    const std::vector<float> lng = hRender(spec, pm, bd::buildKick(spec).length);   // po.length = K.length
    REQUIRE(lng.size() == pm.oMain.size());
    REQUIRE(lng.size() > n);
    std::size_t badBody = 0, badFade = 0;
    for (std::size_t i = 0; i + kFl < n; ++i)
        if ((i < meltA || i >= meltB) && lng[i] != pm.hMain[i]) ++badBody;
    for (int i = 0; i < kFl; ++i) {
        const std::size_t k = n - 1 - static_cast<std::size_t>(i);
        const float want = static_cast<float>(lng[k] * (0.5 - 0.5 * bd::jsm::cos(3.141592653589793 * i / kFl)));
        if (want != pm.hMain[k]) ++badFade;
    }
    // the short render (the old way) has another noise level: it really is a different h
    const std::vector<float> shortR = hRender(spec, pm, hLen);
    double dShort = 0;
    for (std::size_t i = 0; i < meltA; ++i) dShort = std::max(dShort, std::fabs(static_cast<double>(shortR[i]) - pm.hMain[i]));
    std::printf("golden_layer_held end fade: n %zu, body mismatches %zu, fade mismatches %zu, the short render differs by %.3g\n", n,
                badBody, badFade, dShort);
    CHECK(badBody == 0);
    CHECK(badFade == 0);
    CHECK(dShort > 1e-3);
}
