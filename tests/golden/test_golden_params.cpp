// golden_params_: the C++ normalizers equal the JS normalize on every case of the golden manifest.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/dirt_params.h"
#include "core/json.h"
#include "core/kick_params.h"
#include "core/sample.h"
#include "core/sound_spec.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
namespace json = bd::json;

namespace {

// Exact comparison of two JSON trees (doubles with ==). `want` is the manifest, `got` is ours. Keys in `skip` are ignored
// on both sides (non-schema keys like "name"). Returns "" when equal, else the path of the first difference. rel > 0: numbers
// may differ by that relative amount (used only where a JS Math.exp/log result is compared, see golden_layer_ below).
std::string diff(const std::string& path, const json::Value& want, const json::Value& got,
                 const std::vector<std::string>& skip, double rel = 0) {
    if (want.type() != got.type()) return path + ": type";
    switch (want.type()) {
        case json::Value::Type::Null: return "";
        case json::Value::Type::Bool: return want.asBool() == got.asBool() ? "" : path + ": bool";
        case json::Value::Type::Number:
            if (want.asNum() == got.asNum() ||
                (rel > 0 && std::fabs(want.asNum() - got.asNum()) <= rel * std::max(std::fabs(want.asNum()), std::fabs(got.asNum()))))
                return "";
            {
                char b[96];
                std::snprintf(b, sizeof b, ": number %.17g vs %.17g", want.asNum(), got.asNum());
                return path + b;
            }
        case json::Value::Type::String: return want.asStr() == got.asStr() ? "" : path + ": string " + want.asStr() + " vs " + got.asStr();
        case json::Value::Type::Array: {
            if (want.items().size() != got.items().size()) return path + ": array size";
            for (std::size_t i = 0; i < want.items().size(); ++i) {
                std::string d = diff(path + "[" + std::to_string(i) + "]", want.items()[i], got.items()[i], skip, rel);
                if (!d.empty()) return d;
            }
            return "";
        }
        case json::Value::Type::Object: {
            auto skipped = [&skip](const std::string& k) {
                for (const std::string& s : skip)
                    if (s == k) return true;
                return false;
            };
            for (const auto& [k, v] : want.members()) {
                if (skipped(k)) continue;
                const json::Value* g = got.find(k);
                if (g == nullptr) return path + "." + k + ": missing in C++";
                std::string d = diff(path + "." + k, v, *g, skip, rel);
                if (!d.empty()) return d;
            }
            for (const auto& [k, v] : got.members()) {
                (void)v;
                if (!skipped(k) && want.find(k) == nullptr) return path + "." + k + ": extra in C++";
            }
            return "";
        }
    }
    return "";
}

}  // namespace

TEST_CASE("golden_params_kick_normalize", "[golden_params]") {
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> cases = golden::cases(manifest, "kick");
    REQUIRE(cases.size() >= 41);
    for (const json::Value& c : cases) {
        const std::string id = c.str("id");
        DYNAMIC_SECTION(id) {
            const bd::KickParams p = bd::normalize(c.obj("params"));
            const std::string d = diff(id, c.obj("normalized"), bd::toJson(p), {"name"});
            INFO(d);
            REQUIRE(d.empty());
            // normalizing the normalized form changes nothing
            const bd::KickParams again = bd::normalize(c.obj("normalized"));
            const std::string d2 = diff(id, bd::toJson(p), bd::toJson(again), {});
            INFO(d2);
            REQUIRE(d2.empty());
        }
    }
}

TEST_CASE("golden_params_dirt_normalize", "[golden_params]") {
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> cases = golden::cases(manifest, "dirt");
    REQUIRE(cases.size() >= 22);
    for (const json::Value& c : cases) {
        const std::string id = c.str("id");
        DYNAMIC_SECTION(id) {
            const bd::dirt::DirtParams p = bd::dirt::normalize(c.obj("set"));
            const std::string d = diff(id, c.obj("setNorm"), bd::dirt::toJson(p), {});
            INFO(d);
            REQUIRE(d.empty());
        }
    }
}

TEST_CASE("golden_params_build_kick_factory808", "[golden_params]") {
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> cases = golden::cases(manifest, "kick");
    const json::Value* k808 = nullptr;
    for (const json::Value& c : cases)
        if (c.str("id") == "k_808_os4") k808 = &c;
    REQUIRE(k808 != nullptr);

    const bd::KickParams built = bd::buildKick(bd::legacy808());
    const std::string d = diff("k_808_os4", k808->obj("normalized"), bd::toJson(built), {"name"});
    INFO(d);
    REQUIRE(d.empty());
    REQUIRE(built.name == "808");
    REQUIRE(k808->obj("normalized").str("name") == "808");

    // U3: no +2 dB push with the sub on
    REQUIRE(k808->obj("normalized").obj("out").num("gain") == -1.2);
    REQUIRE(built.out.gain == -1.2);
}

TEST_CASE("golden_params_sound_spec_cases", "[golden_params]") {
    // every 'sound' and 'take' spec of the manifest reads, writes and reads again to the same spec text, and builds
    // a normalized kick with the render length of applyLength
    const json::Value manifest = golden::loadManifest();
    std::vector<json::Value> all = golden::cases(manifest, "sound");
    for (const json::Value& c : golden::cases(manifest, "take")) all.push_back(c);
    REQUIRE(all.size() >= 50);  // sound 22 + take 28 (counted before the sections: Catch reruns the body per section)
    for (const json::Value& c : all) {
        const std::string id = c.str("id");
        DYNAMIC_SECTION(id) {
            const json::Value& raw = c.obj("spec");
            const bd::SoundSpec s = bd::fromJson(raw);
            const std::string text = json::write(bd::toJson(s));
            std::string err;
            const json::Value back = json::parse(text, err);
            REQUIRE(err.empty());
            REQUIRE(json::write(bd::toJson(bd::fromJson(back))) == text);
            // the manifest spec carries the same numbers
            REQUIRE(s.length == raw.num("length"));
            REQUIRE(s.pitch.size() == raw.arr("pitch").size());
            REQUIRE(s.amp.size() == raw.arr("amp").size());
            const bd::KickParams k = bd::buildKick(s);
            REQUIRE(k.length == bd::effectiveLength(s));
            REQUIRE(k.body.amp.back().t <= k.length);
            REQUIRE(k.body.pitch.back().t <= k.length);
        }
    }
}

TEST_CASE("golden_layer_build_kick_equals_js_params", "[golden_layer]") {
    // PLAN 3.6: bd::buildKick(fromJson(spec)) equals the JS engine params of the spec (takes.js fromSpec(spec).K, written to
    // the manifest as kparams) on every sound and take case. The layer cases (noise, synth click, captured sample): exact.
    // The others: exact except a pitch dot born at the U2 cut (applyLength evalRaw, Math.exp/log in JS): 1e-14 relative.
    const json::Value manifest = golden::loadManifest();
    std::vector<json::Value> all = golden::cases(manifest, "sound");
    for (const json::Value& c : golden::cases(manifest, "take")) all.push_back(c);
    REQUIRE(all.size() >= 50);  // sound 22 + take 28
    int layer = 0;
    for (const json::Value& c : all)
        if (c.str("id").find("_layer_") != std::string::npos) ++layer;
    REQUIRE(layer >= 5);
    for (const json::Value& c : all) {
        const std::string id = c.str("id");
        DYNAMIC_SECTION(id) {
            REQUIRE(c.has("kparams"));
            const bd::KickParams k = bd::buildKick(bd::fromJson(c.obj("spec")));
            const bool layerCase = id.find("_layer_") != std::string::npos;
            const std::string d = diff(id, c.obj("kparams"), bd::toJson(k), {"name"}, layerCase ? 0 : 1e-14);
            INFO(d);
            REQUIRE(d.empty());
        }
    }
}

TEST_CASE("golden_layer_kick_captured_cases", "[golden_layer]") {
    // the three captured kick cases: the JS keeps the captured source, C++ too, with the sample decoded once (48 kHz pcm)
    const json::Value manifest = golden::loadManifest();
    int n = 0;
    for (const json::Value& c : golden::cases(manifest, "kick")) {
        const std::string id = c.str("id");
        if (id.rfind("k_captured_", 0) != 0) continue;
        ++n;
        INFO(id);
        REQUIRE(c.obj("normalized").obj("click").str("source") == "captured");
        const bd::KickParams p = bd::normalize(c.obj("params"));
        REQUIRE(p.click.source == bd::ClickSource::Captured);
        REQUIRE(p.click.captured != nullptr);
        const double sr = c.obj("params").obj("click").obj("captured").num("sr");
        const std::size_t frames = bd::b64ToF32(c.obj("params").obj("click").obj("captured").str("b64")).size();
        CHECK(p.click.captured->srcSr == static_cast<int>(sr));
        // resampled to 48 kHz: the length scales by 48000 / sr (kick.js:344 resample: floor(n * srOut / srIn))
        CHECK(static_cast<double>(p.click.captured->pcm.size()) == std::floor(static_cast<double>(frames) * 48000 / sr));
    }
    REQUIRE(n == 3);
}
