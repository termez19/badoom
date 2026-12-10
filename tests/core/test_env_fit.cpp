// env_fit_: the v4 amp envelope model (PLAN C2, C4): fitEnv of the old sounds, envInsert, envRemove.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/env_fit.h"
#include "core/preset.h"
#include "core/sound_spec.h"

namespace {

using bd::Dot;
using bd::EnvFit;
using bd::EnvFitMode;

std::vector<bd::SoundSpec> factorySpecs() {
    std::vector<bd::SoundSpec> v;
    for (const bd::Preset& p : bd::factoryPresets()) v.push_back(p.spec);
    v.push_back(bd::factory808());
    return v;
}

// the drum fit of an old curve: [zero, attack 0.5 ms, old dots 1..n-2, last dot at level 0]; the curve is the old one from
// the first old dot on (strict 1e-6) and within a 0.5 ms shift of the first segment before it.
void checkDrumFit(const bd::SoundSpec& spec, const EnvFit& f) {
    const bd::LengthResult a = bd::applyLength(spec, spec.length);
    const std::vector<Dot>& old = a.amp;
    REQUIRE(f.amp.size() == old.size() + 1);
    CHECK(f.hold == static_cast<int>(f.amp.size()) - 1);
    CHECK(f.amp[0] == Dot{0, 0, 0});
    CHECK(f.amp[1].t == 0.5);
    CHECK(f.amp[1].v == old[0].v);
    CHECK(f.amp[1].c == old[0].c);
    for (std::size_t k = 1; k + 1 < old.size(); k++) {
        CHECK(std::abs(f.amp[k + 1].t - old[k].t) < 1e-9);
        CHECK(std::abs(f.amp[k + 1].v - old[k].v) < 1e-9);
        CHECK(std::abs(f.amp[k + 1].c - old[k].c) < 1e-9);
    }
    CHECK(std::abs(f.amp.back().t - old.back().t) < 1e-9);
    CHECK(f.amp.back().v == 0);
    CHECK(f.amp.back().c == 0);
    double worst = 0, worstFirst = 0;
    for (double t = 0; t <= old.back().t; t += 0.25) {
        const double d = std::abs(bd::envLevel(f.amp, t) - bd::envLevel(old, t));
        if (t < 0.5) continue;
        if (t < old[1].t) worstFirst = std::max(worstFirst, d);
        else worst = std::max(worst, d);
    }
    CHECK(worst < 1e-6);
    CHECK(worstFirst < 2e-3);  // the first segment starts at 0.5 ms instead of 0 (levels of the dots are kept)
    CHECK(f.release.mode == bd::SoundSpec::Release::Mode::time);
    CHECK(f.release.ms == 100);
    CHECK(f.release.c == -0.3);
}

}  // namespace

TEST_CASE("env_fit_factory_presets_drum", "[env_fit]") {
    const std::vector<bd::SoundSpec> specs = factorySpecs();
    REQUIRE(specs.size() == 8);  // 7 presets + factory808()
    for (const bd::SoundSpec& s : specs) checkDrumFit(s, bd::fitEnv(s, EnvFitMode::drum));
}

TEST_CASE("env_fit_factory808_guess_is_drum", "[env_fit]") {
    const bd::SoundSpec s = bd::factory808();  // the hold mark on dot 1 (200 ms of 1200), the last level 0
    const EnvFit g = bd::fitEnv(s);
    checkDrumFit(s, g);
    const EnvFit d = bd::fitEnv(s, EnvFitMode::drum);
    CHECK(g.amp == d.amp);
    CHECK(g.hold == d.hold);
}

TEST_CASE("env_fit_page_presets_without_mark_get_a_hold", "[env_fit]") {
    for (const bd::Preset& p : bd::factoryPresets()) {
        const EnvFit f = bd::fitEnv(p.spec);  // no mark: the page rule picks the dot
        REQUIRE(f.amp.size() >= 3);
        CHECK(f.hold == static_cast<int>(f.amp.size()) - 1);
        CHECK(f.amp.size() <= 8);
    }
}

TEST_CASE("env_fit_eight_dots_become_eight", "[env_fit]") {
    // 8 old dots: zero dot merged into the attack (level 1), 6 middle dots: one is over the limit of 5
    const std::vector<Dot> old = {{0, 1, 0},     {20, 0.85, -0.2}, {60, 0.7, 0},  {100, 0.5, 0},
                                  {140, 0.3, -0.1}, {300, 0.2, 0},   {600, 0.1, 0}, {1000, 0, 0}};
    const EnvFit f = bd::fitEnv(old, 7, 0, 2, EnvFitMode::drum);
    REQUIRE(f.amp.size() == 8);
    CHECK(f.hold == 7);
    for (const Dot& d : f.amp) CHECK(std::abs(d.t - 100) > 1e-9);  // (100, 0.5) lies on the line 60 -> 140: deviation 0, the smallest
    CHECK(f.amp[3].c == 0);                                       // the two bends added up (0 + 0)
    for (double t = 20; t <= 1000; t += 0.5)
        CHECK(std::abs(bd::envLevel(f.amp, t) - bd::envLevel(old, t)) < 1e-6);
}

TEST_CASE("env_fit_removed_bends_add_up", "[env_fit]") {
    const std::vector<Dot> old = {{0, 1, 0},        {20, 0.9, 0.3},  {60, 0.2, 0.4}, {100, 0.7, 0.2},
                                  {140, 0.3, -0.1}, {300, 0.2, 0.3}, {600, 0.1, 0.4}, {1000, 0, 0}};
    const EnvFit f = bd::fitEnv(old, 7, 0, 2, EnvFitMode::drum);
    REQUIRE(f.amp.size() == 8);
    // the smallest deviation is (600, 0.1) (the line 300 -> 1000 gives 0.1143): gone, its bend 0.4 joins the dot before it
    for (const Dot& d : f.amp) CHECK(std::abs(d.t - 600) > 1e-9);
    REQUIRE(f.amp[6].t == 300);
    CHECK(std::abs(f.amp[6].c - 0.7) < 1e-12);
}

TEST_CASE("env_fit_not_drum_keeps_the_old_mark_as_sustain", "[env_fit]") {
    const std::vector<Dot> old = {{0, 1, 0}, {50, 0.8, -0.2}, {300, 0.6, -0.1}, {900, 0.4, 0}, {1500, 0.2, 0}};
    const EnvFit f = bd::fitEnv(old, 2, 0, 2);  // guess: the last level is 0.2: not a drum
    const std::vector<Dot> want = {{0, 0, 0}, {0.5, 1, 0}, {50, 0.8, -0.2}, {300, 0.6, 0}};
    CHECK(f.amp == want);
    CHECK(f.hold == 3);
    CHECK(f.release.ms == 100);
    CHECK(f.release.c == -0.3);
    const EnvFit s = bd::fitEnv(old, 2, 0, 2, EnvFitMode::sustain);
    CHECK(s.amp == want);
}

TEST_CASE("env_fit_zero_first_dot_gives_the_attack", "[env_fit]") {
    const std::vector<Dot> old = {{0, 0, 0.4}, {10, 1, -0.2}, {100, 0.5, 0}, {500, 0, 0}};
    const EnvFit f = bd::fitEnv(old, 2, 0, 2, EnvFitMode::sustain);
    const std::vector<Dot> want = {{0, 0, 0.4}, {10, 1, -0.2}, {100, 0.5, 0}};
    CHECK(f.amp == want);
    CHECK(f.hold == 2);
}

TEST_CASE("env_fit_release_from_the_spec", "[env_fit]") {
    bd::SoundSpec s = bd::factory808();
    s.release.mode = bd::SoundSpec::Release::Mode::time;
    s.release.ms = 250;
    s.release.c = 0.1;
    const EnvFit f = bd::fitEnv(s);
    CHECK(f.release.ms == 250);
    CHECK(f.release.c == 0.1);
    s.release.mode = bd::SoundSpec::Release::Mode::curve;  // the old tail curve: the time and the bend defaults
    const EnvFit g = bd::fitEnv(s);
    CHECK(g.release.ms == 100);
    CHECK(g.release.c == -0.3);
}

TEST_CASE("env_fit_insert_does_not_move_the_line", "[env_fit]") {
    const std::vector<Dot> base = {{0, 0, 0.2}, {5, 1, -0.4}, {300, 0.5, 0.35}, {900, 0.3, -0.6}, {1500, 0.1, 0}};
    for (double t : {7.0, 100.0, 298.5, 450.5, 898.5, 1100.0, 1498.0}) {
        std::vector<Dot> e = base;
        const int i = bd::envInsert(e, t);
        REQUIRE(i > 1);
        REQUIRE(e.size() == base.size() + 1);
        CHECK(e[static_cast<std::size_t>(i)].t == t);
        for (double x = 0; x <= 1600; x += 0.5)
            CHECK(std::abs(bd::envLevel(e, x) - bd::envLevel(base, x)) < 1e-9);
        // envRemove(envInsert) = the original
        REQUIRE(bd::envRemove(e, i));
        REQUIRE(e.size() == base.size());
        for (std::size_t k = 0; k < base.size(); k++) {
            CHECK(std::abs(e[k].t - base[k].t) < 1e-12);
            CHECK(std::abs(e[k].v - base[k].v) < 1e-12);
            CHECK(std::abs(e[k].c - base[k].c) < 1e-12);
        }
    }
}

TEST_CASE("env_fit_insert_and_remove_refusals", "[env_fit]") {
    std::vector<Dot> e = {{0, 0, 0}, {5, 1, 0}, {300, 0.5, 0.2}, {900, 0, 0}};
    CHECK(bd::envInsert(e, 2.5) == -1);    // on the first segment (zero -> attack)
    CHECK(bd::envInsert(e, 5.5) == -1);    // less than 1 ms from the attack
    CHECK(bd::envInsert(e, 299.5) == -1);  // less than 1 ms from a dot
    CHECK(bd::envInsert(e, 1000) == -1);   // after the sustain dot
    CHECK(e.size() == 4);
    CHECK_FALSE(bd::envRemove(e, 0));  // never the zero dot
    CHECK_FALSE(bd::envRemove(e, 1));  // never the attack
    CHECK_FALSE(bd::envRemove(e, 3));  // never the sustain dot
    CHECK_FALSE(bd::envRemove(e, 9));
    CHECK(e.size() == 4);
    // the limit of 8 dots
    for (double t : {50.0, 100.0, 150.0, 200.0}) CHECK(bd::envInsert(e, t) > 1);
    REQUIRE(e.size() == 8);
    CHECK(bd::envInsert(e, 600) == -1);
    // the sum of two bends is clamped to -1..1
    std::vector<Dot> b = {{0, 0, 0}, {5, 1, 0.9}, {100, 0.6, 0.8}, {200, 0.3, 0}, {900, 0, 0}};
    REQUIRE(bd::envRemove(b, 2));
    CHECK(b[1].c == 1);
}

namespace {

// the factory 808 in the v4 layout: the drum fit of factory808() put back into a spec
bd::SoundSpec fitted808() {
    bd::SoundSpec s = bd::factory808();
    const EnvFit f = bd::fitEnv(s, EnvFitMode::drum);
    s.amp = f.amp;
    s.ampHold = f.hold;
    s.release = f.release;
    return s;
}

}  // namespace

TEST_CASE("env_fit3_factory808_three_nodes", "[env_fit]") {
    bd::SoundSpec s = fitted808();
    const std::vector<Dot> old = s.amp;
    REQUIRE(old.size() > 4);
    const bd::SoundSpec::Release rel = s.release;
    bd::envFit3(s);
    REQUIRE(s.amp.size() == 3);  // zero, attack, hold
    CHECK(s.ampHold == 2);
    CHECK(s.amp[0] == old[0]);
    CHECK(s.amp[1].t == 0.5);
    CHECK(s.amp[1].v == 1);
    CHECK(s.amp[2].t == 1200);
    CHECK(s.amp[2].v == 0);
    CHECK(s.amp[2].c == 0);
    CHECK(std::abs(s.amp[1].c - (-0.05)) < 0.03);  // the mockup NOTES: about -0.05
    CHECK(s.release == rel);
    // how close one bend gets to the old line: rms 4.5 %, max 10 % of the mockup (levels are 0..1)
    double sum = 0, worst = 0;
    int n = 0;
    for (double t = 0.5; t <= 1200; t += 1200.0 / 96) {
        const double d = std::abs(bd::envLevel(s.amp, t) - bd::envLevel(old, t));
        sum += d * d;
        worst = std::max(worst, d);
        n++;
    }
    CHECK(std::sqrt(sum / n) < 0.06);
    CHECK(worst < 0.12);
    // the result survives the spec reader unchanged
    const bd::SoundSpec back = bd::fromJson(bd::toJson(s));
    CHECK(back.amp == s.amp);
    CHECK(back.ampHold == s.ampHold);
    CHECK(back.release == s.release);
}

TEST_CASE("env_fit3_without_extra_dots_changes_nothing", "[env_fit]") {
    bd::SoundSpec s = fitted808();
    bd::envFit3(s);
    const bd::SoundSpec three = s;
    bd::envFit3(s);  // already three nodes
    CHECK(s.amp == three.amp);
    CHECK(s.ampHold == three.ampHold);
    CHECK(s.release == three.release);
    bd::SoundSpec two = bd::factory808();
    two.amp = {Dot{0, 0, 0.2}, Dot{300, 1, 0}};
    two.ampHold = -1;
    const bd::SoundSpec keep = two;
    bd::envFit3(two);
    CHECK(two.amp == keep.amp);
    CHECK(two.ampHold == keep.ampHold);
}

TEST_CASE("env_fit3_keeps_the_ends_and_the_bend_before_the_attack", "[env_fit]") {
    bd::SoundSpec s = bd::factory808();
    s.amp = {Dot{0, 0, 0.4}, Dot{2, 0.8, 0.3}, Dot{100, 0.5, -0.5}, Dot{400, 0.3, 0.2}, Dot{900, 0.1, 0}};
    s.ampHold = 4;
    bd::envFit3(s);
    REQUIRE(s.amp.size() == 3);
    CHECK(s.ampHold == 2);
    CHECK(s.amp[0] == Dot{0, 0, 0.4});
    CHECK(s.amp[1].t == 2);
    CHECK(s.amp[1].v == 0.8);
    CHECK(s.amp[2] == Dot{900, 0.1, 0});
    CHECK(std::abs(s.amp[1].c) <= 1);
}
