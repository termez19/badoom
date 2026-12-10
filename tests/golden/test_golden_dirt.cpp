// golden_dirt_: bd::dirt::processEx against node dirt.js processEx on every 'dirt' case of the golden manifest (tier D).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/dirt/dirt.h"
#include "core/dirt/dirt_shaper.h"
#include "core/dirt_params.h"
#include "core/json.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
namespace json = bd::json;
namespace dirt = bd::dirt;

namespace {

// One manifest case loaded: input, freq, settings, ctx (ctx.freq points into `freq`).
struct DirtCaseData {
    std::string id;
    std::vector<float> in, out, freq;
    dirt::DirtParams set;
    dirt::DirtCtx ctx;
    json::Value result;
};

DirtCaseData loadCase(const json::Value& c) {
    DirtCaseData k;
    k.id = c.str("id");
    const auto dir = golden::goldenDir();
    k.in = golden::loadF32(dir / c.obj("files").str("in"));
    k.out = golden::loadF32(dir / c.obj("files").str("out"));
    k.set = dirt::normalize(c.obj("setNorm"));
    const json::Value& cx = c.obj("ctx");
    auto opt = [&](const char* key, std::optional<double>& to) {
        if (const json::Value* v = cx.find(key); v && v->isNumber()) to = v->asNum();
    };
    opt("note", k.ctx.note);
    opt("level", k.ctx.level);
    opt("gain", k.ctx.gain);
    opt("ceiling", k.ctx.ceiling);
    if (const json::Value* v = cx.find("truePeak"); v && v->isNumber()) k.ctx.truePeak = v->asNum();
    k.ctx.loop = cx.boolean("loop", false);
    if (const json::Value* v = cx.find("freq"); v && v->isString()) {
        k.freq = golden::loadF32(dir / v->asStr());
        k.ctx.freq = k.freq.data();
        k.ctx.freqLen = static_cast<int>(k.freq.size());
    }
    k.result = c.obj("result");
    return k;
}

dirt::DirtResult run(const DirtCaseData& k) {
    return dirt::processEx(k.in.data(), static_cast<int>(k.in.size()), k.set, k.ctx);
}

bool bitEqual(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

const json::Value* findCase(const std::vector<json::Value>& cs, const std::string& id) {
    for (const json::Value& c : cs)
        if (c.str("id") == id) return &c;
    return nullptr;
}

}  // namespace

TEST_CASE("golden_dirt_cases", "[golden_dirt]") {
    const std::vector<json::Value> cs = golden::cases("dirt");
    REQUIRE(cs.size() >= 22);
    int passed = 0;
    for (const json::Value& c : cs) {
        const DirtCaseData k = loadCase(c);
        const dirt::DirtResult r = run(k);
        const golden::Result cmp = golden::compare(k.out, r.samples, golden::Tier::D);
        const double wantGain = k.result.num("gain", 1), wantHz = k.result.num("hz", 0);
        const int wantTries = static_cast<int>(k.result.num("tries", -1));
        std::printf("%s gain %.9g/%.9g tries %d/%d clipped %d/%d ok %d/%d lowAdd %.6g/%.6g kMin %.4g/%.4g hz %.6g/%.6g\n",
                    golden::format(k.id, cmp).c_str(), r.gain, wantGain, r.tries, wantTries, r.clipped,
                    k.result.boolean("clipped"), r.ok, k.result.boolean("ok"), r.lowAdd, k.result.num("lowAdd", 0), r.kMin,
                    k.result.num("kMin", 1), r.hz, wantHz);
        INFO(golden::format(k.id, cmp) << " first bad " << cmp.firstBadIndex);
        CHECK(cmp.pass);
        CHECK(golden::relEq(r.gain, wantGain, 1e-6));
        CHECK(r.tries == wantTries);
        CHECK(r.clipped == k.result.boolean("clipped"));
        CHECK(r.ok == k.result.boolean("ok"));
        CHECK(golden::relEq(r.hz, wantHz, 1e-6));
        if (cmp.pass && golden::relEq(r.gain, wantGain, 1e-6) && r.tries == wantTries && r.clipped == k.result.boolean("clipped") &&
            r.ok == k.result.boolean("ok"))
            ++passed;
    }
    REQUIRE(passed == static_cast<int>(cs.size()));
}

TEST_CASE("golden_dirt_amount0_bit_identical", "[golden_dirt]") {
    const std::vector<json::Value> cs = golden::cases("dirt");
    const json::Value* c = findCase(cs, "d_amount0");
    REQUIRE(c != nullptr);
    const DirtCaseData k = loadCase(*c);
    REQUIRE(k.set.amount == 0);
    const dirt::DirtResult r = run(k);
    REQUIRE(bitEqual(r.samples, k.in));
    REQUIRE(bitEqual(r.samples, k.out));
    REQUIRE(r.dirt.size() == k.in.size());
    for (float v : r.dirt) REQUIRE(v == 0.0f);
    REQUIRE(r.gain == 1);
    REQUIRE(r.tries == 0);
    REQUIRE(r.ok);
}

TEST_CASE("golden_dirt_same_call_twice", "[golden_dirt]") {
    const std::vector<json::Value> cs = golden::cases("dirt");
    REQUIRE(cs.size() >= 22);
    for (const char* id : {"d_damn_breakup1_bias1", "d_loop_torn_060", "d_disrespect_050"}) {
        const json::Value* c = findCase(cs, id);
        REQUIRE(c != nullptr);
        const DirtCaseData k = loadCase(*c);
        const dirt::DirtResult a = run(k), b = run(k);
        INFO(id);
        REQUIRE(bitEqual(a.samples, b.samples));
        REQUIRE(bitEqual(a.dirt, b.dirt));
        REQUIRE(a.gain == b.gain);
        REQUIRE(a.tries == b.tries);
        REQUIRE(a.lowAdd == b.lowAdd);
    }
}

TEST_CASE("golden_dirt_timing_torn_050", "[golden_dirt]") {
    const std::vector<json::Value> cs = golden::cases("dirt");
    const json::Value* c = findCase(cs, "d_torn_050");
    REQUIRE(c != nullptr);
    const DirtCaseData k = loadCase(*c);
    run(k);  // warm the table cache
    const auto t0 = std::chrono::steady_clock::now();
    const dirt::DirtResult r = run(k);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("d_torn_050 processEx %.2f ms for %zu samples (%.2f s of audio)\n", ms, k.in.size(), k.in.size() / 48000.0);
    REQUIRE(r.samples.size() == k.in.size());
}

// The shaper table cache key uses Number.prototype.toFixed(3) (dirt.js:182): exact ties go to the larger value.
TEST_CASE("golden_dirt_tofixed3_key", "[golden_dirt]") {
    REQUIRE(dirt::toFixed3(0) == "0.000");
    REQUIRE(dirt::toFixed3(0.0625) == "0.063");   // JS (0.0625).toFixed(3)
    REQUIRE(dirt::toFixed3(0.1875) == "0.188");
    REQUIRE(dirt::toFixed3(2.5625) == "2.563");
    REQUIRE(dirt::toFixed3(0.1235) == "0.123");   // binary value under the tie
    REQUIRE(dirt::toFixed3(22.387211385683397) == "22.387");
}
