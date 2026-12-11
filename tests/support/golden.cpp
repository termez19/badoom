#include "support/golden.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#ifndef BADOOM_GOLDEN_DIR
#define BADOOM_GOLDEN_DIR ""
#endif

namespace bd::test::golden {

namespace fs = std::filesystem;

fs::path goldenDir() {
    const char* env = std::getenv("BADOOM_GOLDEN_DIR");
    if (env && *env) return fs::path(env);
    return fs::path(BADOOM_GOLDEN_DIR);
}

json::Value tryLoadManifest(std::string& error) {
    fs::path path = goldenDir() / "manifest.json";
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "golden manifest not found: " + path.string() + " (build target golden_data first)";
        return json::Value();
    }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string perr;
    json::Value v = json::parse(text, perr);
    if (!perr.empty()) {
        error = "golden manifest " + path.string() + " is not valid JSON: " + perr;
        return json::Value();
    }
    error.clear();
    return v;
}

json::Value loadManifest() {
    std::string error;
    json::Value v = tryLoadManifest(error);
    if (!error.empty()) FAIL(error);
    return v;
}

std::vector<json::Value> cases(const json::Value& manifest, const std::string& kind) {
    std::vector<json::Value> out;
    for (const auto& c : manifest.arr("cases"))
        if (c.isObject() && c.str("kind") == kind) out.push_back(c);
    return out;
}

Tier tierOf(const json::Value& c) { return c.str("tier") == "D" ? Tier::D : Tier::K; }

const json::Value* findCase(const std::vector<json::Value>& cs, const std::string& id) {
    for (const json::Value& c : cs)
        if (c.str("id") == id) return &c;
    return nullptr;
}

std::vector<json::Value> cases(const std::string& kind) { return cases(loadManifest(), kind); }

bool tryLoadF64(const fs::path& path, std::vector<double>& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open " + path.string() + " (build target golden_data first)";
        return false;
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() % 8 != 0) {
        error = path.string() + ": size is not a multiple of 8";
        return false;
    }
    std::vector<double> data(bytes.size() / 8);
    for (std::size_t i = 0; i < data.size(); ++i) {
        const auto* p = reinterpret_cast<const unsigned char*>(bytes.data()) + i * 8;
        std::uint64_t u = 0;
        for (int b = 7; b >= 0; --b) u = (u << 8) | static_cast<std::uint64_t>(p[b]);
        std::memcpy(&data[i], &u, 8);
    }
    out = std::move(data);
    error.clear();
    return true;
}

std::vector<double> loadF64(const fs::path& path) {
    std::vector<double> out;
    std::string error;
    if (!tryLoadF64(path, out, error)) FAIL(error);
    return out;
}

bool tryLoadF32(const fs::path& path, std::vector<float>& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open " + path.string() + " (build target golden_data first)";
        return false;
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() % 4 != 0) {
        error = path.string() + ": size is not a multiple of 4";
        return false;
    }
    std::vector<float> data(bytes.size() / 4);
    for (std::size_t i = 0; i < data.size(); ++i) {
        const auto* p = reinterpret_cast<const unsigned char*>(bytes.data()) + i * 4;
        std::uint32_t u = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
                          (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
        std::memcpy(&data[i], &u, 4);
    }
    out = std::move(data);
    error.clear();
    return true;
}

std::vector<float> loadF32(const fs::path& path) {
    std::vector<float> out;
    std::string error;
    if (!tryLoadF32(path, out, error)) FAIL(error);
    return out;
}

Limits limits(Tier tier) {
    switch (tier) {
        case Tier::K: return {1e-5, -100.0, true};
        case Tier::D: return {1e-4, -80.0, true};
        case Tier::R: return {1e-6, 0.0, false};
        case Tier::MS: return {1e-9, -160.0, true};
        case Tier::M: return {1e-6, -120.0, true};
    }
    return {0.0, 0.0, false};
}

namespace {

template <typename T>
Result compareT(const T* ref, const T* got, std::size_t n, Tier tier) {
    const Limits lim = limits(tier);
    constexpr double kInf = std::numeric_limits<double>::infinity();
    Result r;
    double sumD2 = 0.0, sumR2 = 0.0, maxAbs = 0.0;
    bool nan = false;
    for (std::size_t i = 0; i < n; ++i) {
        const double a = ref[i], b = got[i];
        const double d = b - a;
        const double ad = std::fabs(d);
        if (!(ad <= lim.maxAbs) && r.firstBadIndex == static_cast<std::size_t>(-1)) r.firstBadIndex = i;
        if (std::isnan(ad)) nan = true;
        else maxAbs = std::max(maxAbs, ad);
        sumD2 += d * d;
        sumR2 += a * a;
    }
    r.maxAbs = nan ? kInf : maxAbs;
    if (sumD2 == 0.0) r.residualDb = -kInf;
    else if (sumR2 == 0.0) r.residualDb = kInf;
    else r.residualDb = 10.0 * std::log10(sumD2 / sumR2);
    if (std::isnan(r.residualDb)) r.residualDb = kInf;  // NaN samples
    r.pass = (r.maxAbs <= lim.maxAbs) && (!lim.checkResidual || r.residualDb <= lim.residualDb);
    return r;
}

template <typename T>
Result compareVecT(const std::vector<T>& ref, const std::vector<T>& got, Tier tier) {
    if (ref.size() != got.size()) {
        Result r;
        r.maxAbs = std::numeric_limits<double>::infinity();
        r.residualDb = std::numeric_limits<double>::infinity();
        r.firstBadIndex = std::min(ref.size(), got.size());
        r.lengthMismatch = true;
        r.pass = false;
        return r;
    }
    return compareT<T>(ref.data(), got.data(), ref.size(), tier);
}

}  // namespace

Result compare(const float* ref, const float* got, std::size_t n, Tier tier) { return compareT(ref, got, n, tier); }
Result compare(const double* ref, const double* got, std::size_t n, Tier tier) { return compareT(ref, got, n, tier); }
Result compare(const std::vector<double>& ref, const std::vector<double>& got, Tier tier) {
    return compareVecT(ref, got, tier);
}

Result compare(const std::vector<float>& ref, const std::vector<float>& got, Tier tier) {
    return compareVecT(ref, got, tier);
}

bool relEq(double a, double b, double rel) {
    if (a == b) return true;
    if (!std::isfinite(a) || !std::isfinite(b)) return false;
    const double scale = std::max(std::fabs(a), std::fabs(b));
    return std::fabs(a - b) <= rel * scale;  // NaN and infinities (unless identical) give false
}

std::string format(const std::string& id, const Result& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, " %.3e %.2f", r.maxAbs, r.residualDb);
    return id + buf;
}

void print(const std::string& id, const Result& r) { std::printf("%s\n", format(id, r).c_str()); }

}  // namespace bd::test::golden
