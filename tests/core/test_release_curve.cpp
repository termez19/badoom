// release_curve_: the extra points on the release slope (release_curve.h, step 5 W1-A) and their place in the SoundSpec.
// With no points the release must be exactly the old one; a point added on the line must not move it.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "core/dsp/curves.h"
#include "core/json.h"
#include "core/release_curve.h"
#include "core/sound_spec.h"

using bd::RelPt;

namespace {

bd::json::Value P(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

std::string write(const bd::SoundSpec& s) { return bd::json::write(bd::toJson(s)); }

// the largest |before - after| of relK over 200 places in u (and the two ends)
double lineMove(double c0a, const std::vector<RelPt>& a, double c0b, const std::vector<RelPt>& b) {
    double worst = 0;
    for (int i = 0; i <= 200; ++i) {
        const double u = i / 200.0;
        worst = std::max(worst, std::fabs(bd::relK(u, c0a, a) - bd::relK(u, c0b, b)));
    }
    return worst;
}

}  // namespace

TEST_CASE("release_curve_no_points_is_exactly_the_old_expression", "[release_curve]") {
    const std::vector<RelPt> none;
    for (int ci = -100; ci <= 100; ci += 5) {
        const double c = ci / 100.0;
        for (int i = 0; i <= 400; ++i) {
            const double u = i / 400.0;
            CHECK(bd::relK(u, c, nullptr, 0) == 1.0 - bd::dsp::curveY(u, c));
            CHECK(bd::relK(u, c, none) == 1.0 - bd::dsp::curveY(u, c));
        }
    }
    // a few odd values too (u from the voice is any double in [0, 1))
    for (const double u : {1e-9, 0.123456789, 0.5, 0.999999})
        for (const double c : {-0.3, 0.37, -1.0, 1.0, 1e-6})
            CHECK(bd::relK(u, c, nullptr, 0) == 1.0 - bd::dsp::curveY(u, c));
}

TEST_CASE("release_curve_points_shape", "[release_curve]") {
    // one straight point in the middle: 1 -> 0.5 at u 0.5 -> 0 at u 1
    const std::vector<RelPt> one{{0.5, 0.5, 0.0}};
    CHECK(bd::relK(0.0, 0.0, one) == 1.0);
    CHECK(std::fabs(bd::relK(0.25, 0.0, one) - 0.75) < 1e-12);
    CHECK(bd::relK(0.5, 0.0, one) == 0.5);
    CHECK(std::fabs(bd::relK(0.75, 0.0, one) - 0.25) < 1e-12);
    CHECK(std::fabs(bd::relK(1.0, 0.0, one)) < 1e-12);
    // a plateau: 1 -> 0.8 fast, held to 0.7, then down
    const std::vector<RelPt> two{{0.1, 0.8, 0.0}, {0.7, 0.8, 0.5}};
    CHECK(std::fabs(bd::relK(0.4, -0.5, two) - 0.8) < 1e-12);
    CHECK(std::fabs(bd::relK(0.05, 0.0, two) - 0.9) < 1e-12);
}

TEST_CASE("release_curve_insert_keeps_the_line", "[release_curve]") {
    SECTION("straight line: the rounding is exact, the line does not move at all") {
        std::vector<RelPt> pts;
        double c0 = 0.0;
        const std::vector<RelPt> before = pts;
        REQUIRE(bd::relInsert(pts, c0, 0.5) == 0);
        REQUIRE(pts.size() == 1);
        CHECK(pts[0].u == 0.5);
        CHECK(pts[0].k == 0.5);
        CHECK(pts[0].c == 0.0);
        CHECK(lineMove(0.0, before, c0, pts) < 1e-9);
        REQUIRE(bd::relInsert(pts, c0, 0.25) == 0);
        REQUIRE(bd::relInsert(pts, c0, 0.75) == 2);
        CHECK(lineMove(0.0, before, c0, pts) < 1e-9);
    }
    SECTION("a bend split in halves: cL = cR = c / 2 exactly, only k is rounded to 0.001") {
        for (const double c : {-0.4, 0.6, -1.0, 0.2}) {
            CAPTURE(c);
            std::vector<RelPt> pts;
            double c0 = c;
            REQUIRE(bd::relInsert(pts, c0, 0.5) == 0);
            CHECK(c0 == std::round(c * 50) / 100);
            CHECK(pts[0].c == std::round(c * 50) / 100);
            const double exactK = 1.0 - bd::dsp::curveY(0.5, c);
            CHECK(std::fabs(pts[0].k - exactK) <= 0.0005 + 1e-12);
            // the bend split itself is exact: with the exact k the line does not move
            std::vector<RelPt> exact = pts;
            exact[0].k = exactK;
            CHECK(lineMove(c, {}, c0, exact) < 1e-9);
            // with the rounded k it moves no more than the rounding of k
            CHECK(lineMove(c, {}, c0, pts) < 0.0005 + 1e-9);
        }
    }
    SECTION("insert into the middle segment splits the bend of the left point") {
        std::vector<RelPt> pts{{0.2, 0.9, 0.0}, {0.6, 0.3, 0.8}};
        double c0 = -0.3;
        const std::vector<RelPt> before = pts;
        const int i = bd::relInsert(pts, c0, 0.8);   // x = 0.5 in segment 0.6 -> 1 with bend 0.8
        REQUIRE(i == 2);
        CHECK(c0 == -0.3);
        CHECK(pts[1].c == 0.4);
        CHECK(pts[2].c == 0.4);
        std::vector<RelPt> exact = pts;
        exact[2].k = 0.3 * (1.0 - bd::dsp::curveY(0.5, 0.8));
        CHECK(lineMove(-0.3, before, c0, exact) < 1e-9);
    }
    SECTION("u is rounded to 0.001") {
        std::vector<RelPt> pts;
        double c0 = 0.0;
        REQUIRE(bd::relInsert(pts, c0, 0.33333333) == 0);
        CHECK(pts[0].u == 0.333);
        CHECK(pts[0].k == 0.667);
    }
}

TEST_CASE("release_curve_remove_restores_the_bends", "[release_curve]") {
    std::vector<RelPt> pts;
    double c0 = -0.4;
    REQUIRE(bd::relInsert(pts, c0, 0.5) == 0);
    REQUIRE(bd::relRemove(pts, c0, 0));
    CHECK(pts.empty());
    CHECK(c0 == -0.4);

    std::vector<RelPt> q{{0.2, 0.9, 0.3}, {0.6, 0.3, 0.8}};
    double d0 = -0.3;
    REQUIRE(bd::relInsert(q, d0, 0.8) == 2);
    REQUIRE(bd::relRemove(q, d0, 2));
    CHECK(q.size() == 2);
    CHECK(q[1].c == 0.8);
    REQUIRE(bd::relRemove(q, d0, 0));   // the first: its bend goes to c0
    CHECK(d0 == 0.0);
    CHECK(q.size() == 1);
    // the sum is clamped to -1..1
    std::vector<RelPt> r{{0.5, 0.5, 0.9}};
    double r0 = 0.8;
    REQUIRE(bd::relRemove(r, r0, 0));
    CHECK(r0 == 1.0);
    // no such point
    CHECK_FALSE(bd::relRemove(r, r0, 0));
    CHECK_FALSE(bd::relRemove(q, d0, -1));
    CHECK_FALSE(bd::relRemove(q, d0, 1));
}

TEST_CASE("release_curve_insert_refusals", "[release_curve]") {
    SECTION("at most 6 points") {
        std::vector<RelPt> pts;
        double c0 = -0.3;
        for (int i = 1; i <= 6; ++i) REQUIRE(bd::relInsert(pts, c0, i / 7.0) == i - 1);
        CHECK(pts.size() == static_cast<std::size_t>(bd::kRelMaxPts));
        const std::vector<RelPt> full = pts;
        const double c0Full = c0;
        CHECK(bd::relInsert(pts, c0, 0.95) == -1);
        CHECK(pts == full);
        CHECK(c0 == c0Full);
    }
    SECTION("closer than the gap to a neighbour or an end") {
        std::vector<RelPt> pts{{0.5, 0.5, 0.0}};
        double c0 = 0.0;
        for (const double u : {0.0, 0.03, 0.02, 0.47, 0.5, 0.53, 0.97, 1.0, -0.2, 1.5, std::nan("")}) {
            CAPTURE(u);
            CHECK(bd::relInsert(pts, c0, u) == -1);
        }
        CHECK(pts.size() == 1);
        CHECK(bd::relInsert(pts, c0, 0.031) == 0);
        CHECK(bd::relInsert(pts, c0, 0.969) == 2);
    }
}

TEST_CASE("release_curve_normalize", "[release_curve]") {
    std::vector<RelPt> pts{{0.0, 1.5, 3.0},       // u up to the gap, k and c clamped
                           {0.04, 0.5, 0.0},      // too close to the previous one: dropped
                           {0.5, -1.0, std::nan("")},
                           {0.4, 0.2, 0.0},       // goes back: dropped
                           {std::nan(""), 0.2, 0.0},
                           {0.7, std::nan(""), 0.0},
                           {2.0, 0.1, -3.0}};     // u down to 1 - gap
    bd::relNormalize(pts);
    REQUIRE(pts.size() == 3);
    CHECK(pts[0] == RelPt{bd::kRelGap, 1.0, 1.0});
    CHECK(pts[1] == RelPt{0.5, 0.0, 0.0});
    CHECK(pts[2] == RelPt{1 - bd::kRelGap, 0.1, -1.0});

    std::vector<RelPt> many;
    for (int i = 1; i <= 9; ++i) many.push_back({i / 10.0, 0.5, 0.0});
    bd::relNormalize(many);
    CHECK(many.size() == static_cast<std::size_t>(bd::kRelMaxPts));
    CHECK(many.back().u == 0.6);

    // what relInsert makes survives
    std::vector<RelPt> ins;
    double c0 = -0.3;
    for (const double u : {0.031, 0.062, 0.5, 0.969}) REQUIRE(bd::relInsert(ins, c0, u) >= 0);
    std::vector<RelPt> again = ins;
    bd::relNormalize(again);
    CHECK(again == ins);
}

TEST_CASE("release_curve_spec_json", "[release_curve]") {
    SECTION("no points: the release prints as before, byte for byte") {
        bd::SoundSpec s = bd::factory808();
        const std::string text = write(s);
        CHECK(text.find("\"pts\"") == std::string::npos);
        // the same text through a trip, and with points added and taken away again
        CHECK(write(bd::fromJson(P(text))) == text);
        bd::SoundSpec t = s;
        REQUIRE(bd::relInsert(t.release.pts, t.release.c, 0.5) == 0);
        REQUIRE(bd::relRemove(t.release.pts, t.release.c, 0));
        CHECK(write(t) == text);
        bd::SoundSpec l = bd::legacy808();
        const std::string lt = write(l);
        CHECK(lt.find("\"pts\"") == std::string::npos);
        CHECK(lt.find(R"("release":{"mode":"curve","ms":100,"c":-0.3})") != std::string::npos);
    }
    SECTION("points: written inside release as [u, k, c] and read back the same") {
        bd::SoundSpec s = bd::factory808();
        s.release.mode = bd::SoundSpec::Release::Mode::time;
        s.release.c = -0.3;
        REQUIRE(bd::relInsert(s.release.pts, s.release.c, 0.4) == 0);
        REQUIRE(bd::relInsert(s.release.pts, s.release.c, 0.75) == 1);
        s.release.pts[1].k = 0.123;
        const std::string text = write(s);
        CHECK(text.find("\"pts\":[[0.4,") != std::string::npos);
        const bd::SoundSpec back = bd::fromJson(P(text));
        CHECK(back.release == s.release);
        CHECK(write(back) == text);
    }
    SECTION("bad points from outside are cleaned") {
        const bd::SoundSpec s = bd::fromJson(P(
            R"({"release":{"mode":"time","ms":200,"c":0.2,"pts":[[0.5,0.4],[0.52,0.3,0],"x",[0.8,"y",0],[0.9,2,-5],[1]]}})"));
        REQUIRE(s.release.pts.size() == 2);
        CHECK(s.release.pts[0] == RelPt{0.5, 0.4, 0.0});
        CHECK(s.release.pts[1] == RelPt{0.9, 1.0, -1.0});
        CHECK(s.release.c == 0.2);
        CHECK(s.release.ms == 200);
        const bd::SoundSpec e = bd::fromJson(P(R"({"release":{"mode":"time","ms":200,"c":0.2,"pts":5}})"));
        CHECK(e.release.pts.empty());
    }
}
