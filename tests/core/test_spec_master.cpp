#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

#include "core/json.h"
#include "core/sound_spec.h"

using Catch::Matchers::WithinAbs;
using bd::master::MasterSettings;

namespace {
bd::SoundSpec specFrom(const char* text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    return bd::fromJson(v);
}
}  // namespace

TEST_CASE("spec_master_defaults", "[spec_master]") {
    const bd::SoundSpec s = bd::legacy808();
    CHECK(s.master.filter.amount == 0);
    CHECK(s.master.filter.slope == 12);
    CHECK(s.master.filter.res == 0);
    CHECK_FALSE(s.master.filter.keepSub);
    CHECK(s.master.wide.amount == 0);
    CHECK(s.master.wide.xover == 1500);
    CHECK_FALSE(s.master.wide.monoCheck);
    CHECK(s.master.out.push == 0);
    CHECK(s.master.out.mode == MasterSettings::Mode::limit);
    CHECK_THAT(s.master.out.knee, WithinAbs(0.35, 1e-12));
    CHECK(s.master.out.release == 60);
    CHECK_THAT(s.master.out.ceiling, WithinAbs(-0.3, 1e-12));
}

TEST_CASE("spec_master_old_json_without_master", "[spec_master]") {
    const bd::SoundSpec s = specFrom("{\"version\":1,\"length\":900}");
    CHECK(s.length == 900);
    CHECK(s.master.filter.slope == 12);
    CHECK(s.master.out.mode == MasterSettings::Mode::limit);
    CHECK(s.master.wide.xover == 1500);
    const bd::SoundSpec w = specFrom("{\"master\":5}");
    CHECK(w.master.out.release == 60);
}

TEST_CASE("spec_master_round_trip", "[spec_master]") {
    bd::SoundSpec a = bd::legacy808();
    a.master.filter = {-0.5, 24, 0.4, true};
    a.master.wide = {0.7, 2500, true};
    a.master.out = {0.6, MasterSettings::Mode::both, 0.8, 120, -2};
    const std::string text = bd::json::write(bd::toJson(a));
    std::string err;
    const bd::SoundSpec b = bd::fromJson(bd::json::parse(text, err));
    REQUIRE(err.empty());
    CHECK(b.master.filter.amount == -0.5);
    CHECK(b.master.filter.slope == 24);
    CHECK(b.master.filter.res == 0.4);
    CHECK(b.master.filter.keepSub);
    CHECK(b.master.wide.amount == 0.7);
    CHECK(b.master.wide.xover == 2500);
    CHECK(b.master.wide.monoCheck);
    CHECK(b.master.out.push == 0.6);
    CHECK(b.master.out.mode == MasterSettings::Mode::both);
    CHECK(b.master.out.knee == 0.8);
    CHECK(b.master.out.release == 120);
    CHECK(b.master.out.ceiling == -2);
    CHECK(bd::json::write(bd::toJson(b)) == text);
}

TEST_CASE("spec_master_clamps", "[spec_master]") {
    const bd::SoundSpec s = specFrom(
        "{\"master\":{\"filter\":{\"amount\":5,\"slope\":18},\"wide\":{\"xover\":50},"
        "\"out\":{\"release\":9999,\"ceiling\":3,\"mode\":\"loud\"}}}");
    CHECK(s.master.filter.amount == 1);
    CHECK(s.master.filter.slope == 24);
    CHECK(s.master.wide.xover == 300);
    CHECK(s.master.out.release == 500);
    CHECK(s.master.out.ceiling == 0);
    CHECK(s.master.out.mode == MasterSettings::Mode::limit);
    CHECK(specFrom("{\"master\":{\"filter\":{\"slope\":17}}}").master.filter.slope == 12);
}

TEST_CASE("spec_master_wrong_types_default", "[spec_master]") {
    const bd::SoundSpec s = specFrom("{\"master\":{\"filter\":\"x\",\"wide\":{\"amount\":\"a\",\"monoCheck\":3},\"out\":{\"mode\":7}}}");
    CHECK(s.master.filter.slope == 12);
    CHECK(s.master.wide.amount == 0);
    CHECK_FALSE(s.master.wide.monoCheck);
    CHECK(s.master.out.mode == MasterSettings::Mode::limit);
}
