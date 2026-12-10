// golden_kick_: bd::render equals kick.js render() on every kick case of the golden manifest (tier K).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
namespace json = bd::json;

namespace {

bd::RenderOpts optsFrom(const json::Value& o) {
    bd::RenderOpts r;
    const json::Value* midi = o.find("midi");
    if (midi != nullptr && midi->isNumber()) r.midi = static_cast<int>(midi->asNum());
    r.oversample = static_cast<int>(o.num("oversample", 4));
    r.noLimit = o.boolean("noLimit");
    r.noDrive = o.boolean("noDrive");
    const json::Value& m = o.obj("mute");
    r.mute.body = m.boolean("body");
    r.mute.click = m.boolean("click");
    r.mute.sub = m.boolean("sub");
    r.mute.noise = m.boolean("noise");
    r.mute.rumble = m.boolean("rumble");
    return r;
}

}  // namespace

TEST_CASE("golden_kick_render", "[golden_kick]") {
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> cases = golden::cases(manifest, "kick");
    REQUIRE(cases.size() >= 41);
    for (const json::Value& c : cases) {
        const std::string id = c.str("id");
        DYNAMIC_SECTION(id) {
            const bd::KickParams p = bd::normalize(c.obj("params"));
            const bd::RenderOpts opts = optsFrom(c.obj("opts"));
            const auto t0 = std::chrono::steady_clock::now();
            const bd::KickRender got = bd::render(p, opts);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (id == "k_808_os2") std::printf("golden_kick_render time %s: %.1f ms\n", id.c_str(), ms);

            const json::Value& files = c.obj("files");
            const std::vector<float> refS = golden::loadF32(golden::goldenDir() / files.str("samples"));
            const std::vector<float> refF = golden::loadF32(golden::goldenDir() / files.str("freq"));

            REQUIRE(static_cast<double>(got.samples.size()) == c.num("n", -1));
            REQUIRE(static_cast<double>(got.clickEnd) == c.num("clickEnd", -1));

            const golden::Result r = golden::compare(refS, got.samples, golden::Tier::K);
            golden::print(id, r);
            INFO("first bad index " << r.firstBadIndex);
            CHECK_FALSE(r.lengthMismatch);
            CHECK(r.maxAbs <= golden::limits(golden::Tier::K).maxAbs);
            CHECK(r.residualDb <= golden::limits(golden::Tier::K).residualDb);
            REQUIRE(r.pass);

            REQUIRE(refF.size() == got.freq.size());
            for (std::size_t i = 0; i < refF.size(); ++i) {
                if (!golden::relEq(refF[i], got.freq[i], 1e-6)) {
                    INFO("freq index " << i << " ref " << refF[i] << " got " << got.freq[i]);
                    FAIL("freq mismatch");
                }
            }
        }
    }
}
