// Golden comparison harness: manifest, raw float32 files, tiered comparison (rules.md tolerance table).
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "core/json.h"

namespace bd::test::golden {

// Golden directory: env BADOOM_GOLDEN_DIR (if set and non-empty) overrides the BADOOM_GOLDEN_DIR macro.
std::filesystem::path goldenDir();

// Manifest loading. The try- variant reports errors in `error`; loadManifest() calls Catch2 FAIL with
// the same message (it names the build target golden_data when the manifest is missing).
json::Value tryLoadManifest(std::string& error);
json::Value loadManifest();

// Case objects of the manifest with "kind" == kind (manifest order).
std::vector<json::Value> cases(const json::Value& manifest, const std::string& kind);
std::vector<json::Value> cases(const std::string& kind);  // loads the manifest, FAIL if missing

// Raw little-endian float64 file (master golden data, manifest version 2). Same contract as loadF32.
bool tryLoadF64(const std::filesystem::path& path, std::vector<double>& out, std::string& error);
std::vector<double> loadF64(const std::filesystem::path& path);

// Raw little-endian float32 file. The try- variant returns false and sets `error`; loadF32() calls FAIL.
bool tryLoadF32(const std::filesystem::path& path, std::vector<float>& out, std::string& error);
std::vector<float> loadF32(const std::filesystem::path& path);

enum class Tier { K, D, R, MS, M };

struct Limits {
    double maxAbs;
    double residualDb;  // < 0 limit; ignored when checkResidual is false
    bool checkResidual;
};
// K: 1e-5, -100 dB; D: 1e-4, -80 dB; R: 1e-6, no residual check;
// MS (master filter/wide/up/down): 1e-9, -160 dB; M (master clip/limit/chain): 1e-6, -120 dB
Limits limits(Tier tier);

struct Result {
    double maxAbs = 0;
    double residualDb = 0;  // 10 log10(sum d^2 / sum ref^2); -inf for identical data
    std::size_t firstBadIndex = static_cast<std::size_t>(-1);  // first |d| over the limit, else npos
    bool lengthMismatch = false;
    bool pass = false;
};

Result compare(const float* ref, const float* got, std::size_t n, Tier tier);
// A length mismatch is a fail (maxAbs and residualDb are +inf, firstBadIndex = the shorter length).
Result compare(const std::vector<float>& ref, const std::vector<float>& got, Tier tier);

// |a - b| <= rel * max(|a|, |b|); equal values (including both zero) are always equal; NaN and unequal infinities are never equal.
// Double buffers (master golden data), same rules as the float overloads.
Result compare(const double* ref, const double* got, std::size_t n, Tier tier);
Result compare(const std::vector<double>& ref, const std::vector<double>& got, Tier tier);

// Tier of a manifest case: "D" -> D, anything else -> K (take cases).
Tier tierOf(const json::Value& c);

// The case with "id" == id in cs, or nullptr.
const json::Value* findCase(const std::vector<json::Value>& cs, const std::string& id);

bool relEq(double a, double b, double rel);

// "id maxAbs residualDb" (maxAbs and residualDb printed with %.3e / %.2f).
std::string format(const std::string& id, const Result& r);
void print(const std::string& id, const Result& r);  // writes format() and a newline to stdout

}  // namespace bd::test::golden
