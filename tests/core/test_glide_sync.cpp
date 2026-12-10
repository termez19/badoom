#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <limits>
#include <string>

#include "core/json.h"
#include "core/sound_spec.h"
#include "core/voice/glide_sync.h"

using Catch::Matchers::WithinAbs;

namespace {
bd::json::Value parseText(const char* text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    return v;
}
}  // namespace

TEST_CASE("glide_sync_all_13_values_at_120_bpm", "[glide_sync]") {
    const double want[bd::kGlideNoteCount] = {2000.0,   1000.0, 1500.0, 2000.0 / 3.0, 500.0,   750.0,   1000.0 / 3.0,
                                              250.0,    375.0,  500.0 / 3.0, 125.0,    187.5,   250.0 / 3.0};
    for (int i = 0; i < bd::kGlideNoteCount; ++i) {
        INFO("note " << i);
        CHECK_THAT(bd::glideNoteMs(i, 120.0), WithinAbs(want[i], 1e-9));
    }
    CHECK_THAT(bd::glideNoteMs(9, 120.0), WithinAbs(166.6666666667, 1e-6));
    CHECK_THAT(bd::glideNoteMs(-3, 120.0), WithinAbs(2000.0, 1e-9));
    CHECK_THAT(bd::glideNoteMs(99, 120.0), WithinAbs(250.0 / 3.0, 1e-9));
}

TEST_CASE("glide_sync_other_tempo", "[glide_sync]") {
    CHECK_THAT(bd::glideNoteMs(4, 100.0), WithinAbs(600.0, 1e-9));
    CHECK_THAT(bd::glideNoteMs(4, 60.0), WithinAbs(1000.0, 1e-9));
}

TEST_CASE("glide_sync_sanitize_bpm", "[glide_sync]") {
    CHECK(bd::sanitizeBpm(100.0, true) == 100.0);
    CHECK(bd::sanitizeBpm(10.0, true) == 10.0);
    CHECK(bd::sanitizeBpm(1000.0, true) == 1000.0);
    CHECK(bd::sanitizeBpm(100.0, false) == 120.0);
    CHECK(bd::sanitizeBpm(std::numeric_limits<double>::quiet_NaN(), true) == 120.0);
    CHECK(bd::sanitizeBpm(std::numeric_limits<double>::infinity(), true) == 120.0);
    CHECK(bd::sanitizeBpm(0.0, true) == 120.0);
    CHECK(bd::sanitizeBpm(-5.0, true) == 120.0);
    CHECK(bd::sanitizeBpm(5.0, true) == 120.0);
    CHECK(bd::sanitizeBpm(2000.0, true) == 120.0);
    // the note math uses the sanitized tempo
    CHECK_THAT(bd::glideNoteMs(4, 0.0), WithinAbs(500.0, 1e-9));
}

TEST_CASE("glide_sync_effective_ms", "[glide_sync]") {
    CHECK(bd::effectiveGlideMs(false, 4, 90.0, 100.0) == 90.0);
    CHECK_THAT(bd::effectiveGlideMs(true, 4, 90.0, 100.0), WithinAbs(600.0, 1e-9));
}

TEST_CASE("glide_sync_labels", "[glide_sync]") {
    CHECK(std::string(bd::glideNoteLabel(0)) == "1 bar");
    CHECK(std::string(bd::glideNoteLabel(10)) == "1/16");
    CHECK(std::string(bd::glideNoteLabel(12)) == "1/16T");
    for (int i = 0; i < bd::kGlideNoteCount; ++i) CHECK(bd::glideNoteFromLabel(bd::glideNoteLabel(i)) == i);
    CHECK(bd::glideNoteFromLabel("nope") == bd::kGlideNoteDefault);
    CHECK(bd::glideNoteFromLabel("") == bd::kGlideNoteDefault);
    CHECK(bd::kGlideNoteDefault == 10);
}

TEST_CASE("glide_sync_json_round_trip", "[glide_sync]") {
    for (int i = 0; i < bd::kGlideNoteCount; ++i) {
        bd::SoundSpec s = bd::legacy808();
        s.glide.sync = true;
        s.glide.note = i;
        const bd::SoundSpec back = bd::fromJson(parseText(bd::json::write(bd::toJson(s)).c_str()));
        CHECK(back.glide.sync);
        CHECK(back.glide.note == i);
        CHECK(back.glide.ms == s.glide.ms);
    }
}

TEST_CASE("glide_sync_json_unknown_and_missing", "[glide_sync]") {
    bd::SoundSpec s = bd::legacy808();
    bd::json::Value j = bd::toJson(s);
    CHECK(j.find("glide")->find("sync") != nullptr);
    CHECK(j.find("glide")->find("note") != nullptr);

    const auto load = [](const char* text) { return bd::fromJson(parseText(text)); };
    const bd::SoundSpec unk = load(R"({"glide":{"mode":"always","ms":200,"sync":true,"note":"banana"}})");
    CHECK(unk.glide.sync);
    CHECK(unk.glide.note == 10);
    CHECK(std::string(bd::glideNoteLabel(unk.glide.note)) == "1/16");

    const bd::SoundSpec miss = load(R"({"glide":{"mode":"always","ms":200}})");
    CHECK_FALSE(miss.glide.sync);
    CHECK(miss.glide.note == 10);
    CHECK(miss.glide.ms == 200);

    const bd::SoundSpec wrong = load(R"({"glide":{"sync":"yes","note":5}})");
    CHECK_FALSE(wrong.glide.sync);
    CHECK(wrong.glide.note == 10);
}

TEST_CASE("glide_sync_old_spec_unchanged", "[glide_sync]") {
    const bd::SoundSpec def = bd::legacy808();
    bd::json::Value j = bd::toJson(def);
    // an old spec: the glide object without the new keys
    bd::json::Value g = bd::json::Value::object();
    g.set("mode", "legato");
    g.set("ms", 90.0);
    j.set("glide", std::move(g));
    const bd::SoundSpec old = bd::fromJson(j);
    CHECK(old.glide.mode == def.glide.mode);
    CHECK(old.glide.ms == def.glide.ms);
    CHECK_FALSE(old.glide.sync);
    CHECK(old.glide.note == 10);
    CHECK(old.version == 1);
    CHECK(def.version == 1);
}
