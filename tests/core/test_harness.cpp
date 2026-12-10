#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "support/golden.h"

namespace golden = bd::test::golden;
namespace fs = std::filesystem;

namespace {

// Sets BADOOM_GOLDEN_DIR for the scope, restores the previous value after.
class EnvGuard {
public:
    explicit EnvGuard(const std::string& value) {
        const char* old = std::getenv("BADOOM_GOLDEN_DIR");
        had_ = old != nullptr;
        if (had_) old_ = old;
        setenv("BADOOM_GOLDEN_DIR", value.c_str(), 1);
    }
    ~EnvGuard() {
        if (had_) setenv("BADOOM_GOLDEN_DIR", old_.c_str(), 1);
        else unsetenv("BADOOM_GOLDEN_DIR");
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

private:
    bool had_ = false;
    std::string old_;
};

// A fresh temp directory removed at the end of the scope.
class TempDir {
public:
    TempDir() {
        static int counter = 0;
        path_ = fs::temp_directory_path() / ("zz_harness_test_" + std::to_string(std::rand()) + "_" +
                                              std::to_string(counter++));
        fs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

// A reference signal and a copy with a constant offset (maxAbs = offset) and a given residual.
std::vector<float> sine(std::size_t n, float amp = 0.5f) {
    std::vector<float> v(n);
    for (std::size_t i = 0; i < n; ++i) v[i] = amp * static_cast<float>(std::sin(0.05 * static_cast<double>(i)));
    return v;
}

}  // namespace

TEST_CASE("harness_compare_tier_limits", "[harness]") {
    CHECK(golden::limits(golden::Tier::K).maxAbs == 1e-5);
    CHECK(golden::limits(golden::Tier::K).residualDb == -100.0);
    CHECK(golden::limits(golden::Tier::D).maxAbs == 1e-4);
    CHECK(golden::limits(golden::Tier::D).residualDb == -80.0);
    CHECK(golden::limits(golden::Tier::R).maxAbs == 1e-6);
    CHECK_FALSE(golden::limits(golden::Tier::R).checkResidual);
}

TEST_CASE("harness_compare_identical_passes_all_tiers", "[harness]") {
    auto a = sine(1000);
    for (auto t : {golden::Tier::K, golden::Tier::D, golden::Tier::R}) {
        auto r = golden::compare(a, a, t);
        CHECK(r.pass);
        CHECK(r.maxAbs == 0.0);
        CHECK(std::isinf(r.residualDb));
        CHECK(r.residualDb < 0);
        CHECK(r.firstBadIndex == static_cast<std::size_t>(-1));
        CHECK_FALSE(r.lengthMismatch);
    }
}

TEST_CASE("harness_compare_max_abs_edges", "[harness]") {
    // Amplitude 1 reference: one off sample (at a zero of the reference, so float spacing is tiny) keeps the
    // residual far below the dB limits, so only maxAbs decides.
    struct Case { golden::Tier tier; double limit; };
    std::vector<float> ref = sine(4000, 1.0f);
    ref[1234] = 0.0f;
    for (auto c : {Case{golden::Tier::K, 1e-5}, Case{golden::Tier::D, 1e-4}, Case{golden::Tier::R, 1e-6}}) {
        auto inside = ref;
        inside[1234] = static_cast<float>(c.limit * 0.99);
        auto rin = golden::compare(ref, inside, c.tier);
        INFO("inside maxAbs " << rin.maxAbs);
        CHECK(rin.maxAbs <= c.limit);
        CHECK(rin.pass);
        CHECK(rin.firstBadIndex == static_cast<std::size_t>(-1));

        auto outside = ref;
        outside[1234] = static_cast<float>(c.limit * 1.01);
        auto rout = golden::compare(ref, outside, c.tier);
        INFO("outside maxAbs " << rout.maxAbs);
        CHECK(rout.maxAbs > c.limit);
        CHECK_FALSE(rout.pass);
        CHECK(rout.firstBadIndex == 1234);

        // Negative direction counts the same.
        outside[1234] = -static_cast<float>(c.limit * 1.01);
        CHECK_FALSE(golden::compare(ref, outside, c.tier).pass);
    }
}

TEST_CASE("harness_compare_residual_edges", "[harness]") {
    // Ref amplitude 1, error is a sine of amplitude e (tiny maxAbs), residual = 20 log10(e) on equal power.
    const std::size_t n = 48000;
    auto ref = sine(n, 1.0f);
    auto make = [&](double residualDb) {
        std::vector<float> got = ref;
        const double e = std::pow(10.0, residualDb / 20.0);
        for (std::size_t i = 0; i < n; ++i) got[i] += static_cast<float>(e * std::sin(0.05 * double(i)));
        return got;
    };
    // K: -100 dB limit. maxAbs 1e-5 allows e up to 1e-5 = -100 dB exactly, so go slightly inside / outside via D.
    {
        // D tier: maxAbs 1e-4 (-80 dB equal-power sine). Inside: -81 dB, outside: -79 dB (maxAbs 1.1e-4 also fails).
        auto r = golden::compare(ref, make(-81.0), golden::Tier::D);
        CHECK(r.residualDb < -80.0);
        CHECK(r.residualDb > -82.0);
        CHECK(r.pass);
        auto r2 = golden::compare(ref, make(-79.0), golden::Tier::D);
        CHECK(r2.residualDb > -80.0);
        CHECK_FALSE(r2.pass);
    }
    {
        // K tier: maxAbs 1e-5 is -100 dB for amplitude 1; -101 dB passes, -99 dB fails on both criteria.
        auto r = golden::compare(ref, make(-101.0), golden::Tier::K);
        CHECK(r.residualDb < -100.0);
        CHECK(r.pass);
        auto r2 = golden::compare(ref, make(-99.0), golden::Tier::K);
        CHECK(r2.residualDb > -100.0);
        CHECK_FALSE(r2.pass);
    }
    {
        // Residual alone decides: a big reference level (maxAbs inside the limit would be 1e-4 at amplitude 1)
        // is not enough; use a quiet reference so a small absolute error is a poor residual.
        std::vector<float> quiet(n);
        for (std::size_t i = 0; i < n; ++i) quiet[i] = 1e-3f * static_cast<float>(std::sin(0.05 * double(i)));
        std::vector<float> got = quiet;
        for (std::size_t i = 0; i < n; ++i) got[i] += 5e-6f * static_cast<float>(std::sin(0.05 * double(i)));  // maxAbs 5e-6
        auto r = golden::compare(quiet, got, golden::Tier::K);
        CHECK(r.maxAbs <= 1e-5);
        CHECK(r.residualDb > -100.0);  // 20 log10(5e-3) = -46 dB
        CHECK_FALSE(r.pass);
        // R tier ignores the residual: same data passes when maxAbs <= 1e-6.
        std::vector<float> got2 = quiet;
        for (std::size_t i = 0; i < n; ++i) got2[i] += 5e-7f * static_cast<float>(std::sin(0.05 * double(i)));
        CHECK(golden::compare(quiet, got2, golden::Tier::R).pass);
    }
}

TEST_CASE("harness_compare_length_mismatch_fails", "[harness]") {
    std::vector<float> a(100, 0.25f), b(99, 0.25f);
    for (auto t : {golden::Tier::K, golden::Tier::D, golden::Tier::R}) {
        auto r = golden::compare(a, b, t);
        CHECK_FALSE(r.pass);
        CHECK(r.lengthMismatch);
        CHECK(r.firstBadIndex == 99);
        CHECK(golden::compare(b, a, t).lengthMismatch);
    }
    CHECK(golden::compare(std::vector<float>{}, std::vector<float>{}, golden::Tier::K).pass);
}

TEST_CASE("harness_compare_nan_and_zero_reference", "[harness]") {
    std::vector<float> ref(10, 0.0f), got(10, 0.0f);
    CHECK(golden::compare(ref, got, golden::Tier::K).pass);
    got[3] = 1e-6f;  // inside maxAbs, but the reference has no energy: residual is +inf
    auto r = golden::compare(ref, got, golden::Tier::K);
    CHECK_FALSE(r.pass);
    CHECK(r.residualDb > 0);
    CHECK(golden::compare(ref, got, golden::Tier::R).pass);  // R has no residual check
    got[3] = 2e-6f;
    CHECK_FALSE(golden::compare(ref, got, golden::Tier::R).pass);
    got[3] = std::numeric_limits<float>::quiet_NaN();
    for (auto t : {golden::Tier::K, golden::Tier::D, golden::Tier::R}) {
        auto rn = golden::compare(ref, got, t);
        CHECK_FALSE(rn.pass);
        CHECK(rn.firstBadIndex == 3);
    }
}

TEST_CASE("harness_rel_eq", "[harness]") {
    CHECK(golden::relEq(1000.0, 1000.0005, 1e-6));
    CHECK_FALSE(golden::relEq(1000.0, 1000.002, 1e-6));
    CHECK(golden::relEq(0.0, 0.0, 1e-6));
    CHECK_FALSE(golden::relEq(0.0, 1e-12, 1e-6));
    CHECK(golden::relEq(-5.0, -5.000001, 1e-6));
    CHECK_FALSE(golden::relEq(5.0, -5.0, 1e-6));
    CHECK_FALSE(golden::relEq(std::nan(""), 1.0, 1e-6));
    CHECK_FALSE(golden::relEq(std::numeric_limits<double>::infinity(), 1.0, 1e-6));
    CHECK(golden::relEq(std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), 1e-6));
}

TEST_CASE("harness_format_line", "[harness]") {
    golden::Result r;
    r.maxAbs = 1.25e-6;
    r.residualDb = -123.456;
    CHECK(golden::format("kick_01", r) == "kick_01 1.250e-06 -123.46");
}

TEST_CASE("harness_load_f32_temp_file", "[harness]") {
    TempDir dir;
    const float values[] = {0.0f, 1.0f, -2.5f, 3.14159274f, 1e-20f, -0.0f};
    fs::path file = dir.path() / "x.f32";
    {
        // Write little-endian bytes explicitly, independent of host order.
        std::ofstream f(file, std::ios::binary);
        for (float v : values) {
            std::uint32_t u;
            std::memcpy(&u, &v, 4);
            const char b[4] = {static_cast<char>(u & 0xFF), static_cast<char>((u >> 8) & 0xFF),
                               static_cast<char>((u >> 16) & 0xFF), static_cast<char>((u >> 24) & 0xFF)};
            f.write(b, 4);
        }
    }
    auto data = golden::loadF32(file);
    REQUIRE(data.size() == 6);
    for (std::size_t i = 0; i < 6; ++i) CHECK(std::memcmp(&data[i], &values[i], 4) == 0);

    std::vector<float> out;
    std::string err;
    CHECK_FALSE(golden::tryLoadF32(dir.path() / "missing.f32", out, err));
    CHECK_FALSE(err.empty());

    fs::path odd = dir.path() / "odd.f32";
    { std::ofstream f(odd, std::ios::binary); f.write("abcde", 5); }
    CHECK_FALSE(golden::tryLoadF32(odd, out, err));
    CHECK(err.find("multiple of 4") != std::string::npos);

    fs::path empty = dir.path() / "empty.f32";
    { std::ofstream f(empty, std::ios::binary); }
    CHECK(golden::loadF32(empty).empty());
}

TEST_CASE("harness_load_manifest_via_env_override", "[harness]") {
    TempDir dir;
    {
        std::ofstream f(dir.path() / "manifest.json");
        f << "{\"version\":1,\"sr\":48000,\"cases\":["
             "{\"id\":\"k1\",\"kind\":\"kick\",\"tier\":\"K\",\"n\":10},"
             "{\"id\":\"d1\",\"kind\":\"dirt\",\"tier\":\"D\"},"
             "{\"id\":\"k2\",\"kind\":\"kick\",\"tier\":\"K\",\"n\":20}]}";
    }
    EnvGuard guard(dir.path().string());
    CHECK(golden::goldenDir() == dir.path());
    auto m = golden::loadManifest();
    CHECK(m.num("sr") == 48000.0);
    auto kicks = golden::cases(m, "kick");
    REQUIRE(kicks.size() == 2);
    CHECK(kicks[0].str("id") == "k1");
    CHECK(kicks[1].str("id") == "k2");
    CHECK(kicks[1].num("n") == 20.0);
    CHECK(golden::cases("dirt").size() == 1);
    CHECK(golden::cases("sound").empty());
}

TEST_CASE("harness_missing_manifest_message", "[harness]") {
    TempDir dir;
    EnvGuard guard((dir.path() / "nope").string());
    std::string err;
    auto v = golden::tryLoadManifest(err);
    CHECK(v.isNull());
    CHECK(err.find("build target golden_data first") != std::string::npos);

    // A broken manifest is reported too.
    fs::create_directories(dir.path() / "bad");
    { std::ofstream f(dir.path() / "bad" / "manifest.json"); f << "{\"cases\":[1,]}"; }
    EnvGuard guard2((dir.path() / "bad").string());
    golden::tryLoadManifest(err);
    CHECK(err.find("not valid JSON") != std::string::npos);
}

TEST_CASE("harness_load_f64_temp_file", "[harness]") {
    TempDir dir;
    const double values[] = {0.0, 1.0, -2.5, 3.141592653589793, 1e-300, -0.0};
    fs::path file = dir.path() / "x.f64";
    {
        // Little-endian bytes written explicitly, independent of host order.
        std::ofstream f(file, std::ios::binary);
        for (double v : values) {
            std::uint64_t u;
            std::memcpy(&u, &v, 8);
            char b[8];
            for (int i = 0; i < 8; ++i) b[i] = static_cast<char>((u >> (8 * i)) & 0xFF);
            f.write(b, 8);
        }
    }
    auto data = golden::loadF64(file);
    REQUIRE(data.size() == 6);
    for (std::size_t i = 0; i < 6; ++i) CHECK(std::memcmp(&data[i], &values[i], 8) == 0);

    std::vector<double> out;
    std::string err;
    CHECK_FALSE(golden::tryLoadF64(dir.path() / "missing.f64", out, err));
    CHECK_FALSE(err.empty());

    fs::path odd = dir.path() / "odd.f64";
    { std::ofstream f(odd, std::ios::binary); f.write("abcdefghijkl", 12); }
    CHECK_FALSE(golden::tryLoadF64(odd, out, err));
    CHECK(err.find("multiple of 8") != std::string::npos);
}

TEST_CASE("harness_master_tier_limits_and_double_compare", "[harness]") {
    CHECK(golden::limits(golden::Tier::MS).maxAbs == 1e-9);
    CHECK(golden::limits(golden::Tier::MS).residualDb == -160.0);
    CHECK(golden::limits(golden::Tier::MS).checkResidual);
    CHECK(golden::limits(golden::Tier::M).maxAbs == 1e-6);
    CHECK(golden::limits(golden::Tier::M).residualDb == -120.0);
    CHECK(golden::limits(golden::Tier::M).checkResidual);
    // The older limits are unchanged.
    CHECK(golden::limits(golden::Tier::K).maxAbs == 1e-5);
    CHECK(golden::limits(golden::Tier::D).residualDb == -80.0);

    std::vector<double> ref(1000);
    for (std::size_t i = 0; i < ref.size(); ++i) ref[i] = 0.5 * std::sin(0.05 * static_cast<double>(i));
    CHECK(golden::compare(ref, ref, golden::Tier::MS).pass);

    // Offset 5e-10 on amplitude 0.5: max abs passes MS, the residual is about -177 dB, so MS passes.
    // Offset 5e-9: max abs fails MS (residual about -157 dB also fails), M passes.
    std::vector<double> near = ref, far = ref;
    for (auto& v : near) v += 5e-10;
    for (auto& v : far) v += 5e-9;
    CHECK(golden::compare(ref, near, golden::Tier::MS).pass);
    CHECK(golden::compare(ref, near, golden::Tier::M).pass);
    auto rf = golden::compare(ref, far, golden::Tier::MS);
    CHECK(rf.maxAbs > 1e-9);
    CHECK_FALSE(rf.pass);
    CHECK(golden::compare(ref, far, golden::Tier::M).pass);

    // The residual limit alone: amplitude 1e-5 with a 5e-10 offset (max abs under 1e-9, residual about -83 dB).
    std::vector<double> quiet(ref.size()), quietOff;
    for (std::size_t i = 0; i < quiet.size(); ++i) quiet[i] = 1e-5 * std::sin(0.05 * static_cast<double>(i));
    quietOff = quiet;
    for (auto& v : quietOff) v += 5e-10;
    auto rq = golden::compare(quiet, quietOff, golden::Tier::MS);
    CHECK(rq.maxAbs <= 1e-9);
    CHECK(rq.residualDb > -160.0);
    CHECK_FALSE(rq.pass);
    CHECK_FALSE(golden::compare(quiet, quietOff, golden::Tier::M).pass);  // residual above -120 dB too

    // Length mismatch fails; NaN fails.
    CHECK(golden::compare(ref, std::vector<double>(10), golden::Tier::MS).lengthMismatch);
    std::vector<double> nan = ref;
    nan[3] = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(golden::compare(ref, nan, golden::Tier::M).pass);
}
