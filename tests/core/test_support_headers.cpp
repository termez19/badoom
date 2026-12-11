// support_headers_: self-check of the header-only helpers in tests/support/ (hash, bits, spec, wav, tempdir, timing).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "core/sample.h"
#include "core/sound_spec.h"
#include "support/bits.h"
#include "support/hash.h"
#include "support/spec_helpers.h"
#include "support/tempdir.h"
#include "support/timing.h"
#include "support/wav_build.h"

namespace t = bd::test;

TEST_CASE("support_headers_fnv_bases_are_pinned", "[support]") {
    // the two bases never change: the pinned one carries the hashes of test_render_bits / test_spec_mix
    CHECK(t::kFnvPinned == 1469598103934665603ull);
    CHECK(t::kFnvStd == 0xcbf29ce484222325ull);
    CHECK(t::kFnvPinned != t::kFnvStd);
}

TEST_CASE("support_headers_fnv1a_known_strings", "[support]") {
    // standard FNV-1a 64 vectors
    CHECK(t::fnv1a(std::string(), t::kFnvStd) == 0xcbf29ce484222325ull);
    CHECK(t::fnv1a(std::string("a"), t::kFnvStd) == 0xaf63dc4c8601ec8cull);
    CHECK(t::fnv1a(std::string("foobar"), t::kFnvStd) == 0x85944171f73967e8ull);
    // the same strings on the pinned base (values taken from the formula of test_spec_mix textHash)
    CHECK(t::fnv1a(std::string(), t::kFnvPinned) == 0x14650fb0739d0383ull);
    CHECK(t::fnv1a(std::string("a"), t::kFnvPinned) == 0x44bd8ad473cd9906ull);
    CHECK(t::fnv1a(std::string("foobar"), t::kFnvPinned) == 0x88fad7c0a8ff07f2ull);
    // the raw-bytes overload agrees with the string one
    const char raw[] = "foobar";
    CHECK(t::fnv1a(raw, 6, t::kFnvStd) == t::fnv1a(std::string("foobar"), t::kFnvStd));
}

TEST_CASE("support_headers_fnv1a_std_matches_hashPcm", "[support]") {
    // bd::hashPcm is FNV-1a over the float bytes on the standard base (test_perf_render copy hashes the same way)
    const std::vector<float> pcm = {0.f, 1.f, -0.5f, 0.25f};
    CHECK(bd::hashPcm(pcm) == t::fnv1a(pcm.data(), pcm.size() * sizeof(float), t::kFnvStd));
    CHECK(bd::hashPcm({}) == t::kFnvStd);
}

TEST_CASE("support_headers_hashesOf_json_is_optional", "[support]") {
    const bd::SoundSpec s = bd::factory808();
    const t::Hashes a = t::hashesOf(s);
    const t::Hashes b = t::hashesOf(s, true);
    CHECK(a.json == 0);
    CHECK(b.json == t::fnv1a(t::specText(s), t::kFnvPinned));
    CHECK(a.sound == b.sound);
    CHECK(a.o0 == b.o0);
    CHECK(a.h5 == b.h5);
    CHECK(a.sound == bd::hashPcm(bd::renderSound(s)));
}

TEST_CASE("support_headers_sameBits_policy", "[support]") {
    CHECK(t::sameBits(std::vector<float>{}, std::vector<float>{}));  // two empty vectors are the same
    CHECK_FALSE(t::sameBits(std::vector<float>{}, std::vector<float>{0.f}));
    CHECK(t::sameBits(std::vector<float>{1.f, 2.f}, std::vector<float>{1.f, 2.f}));
    CHECK_FALSE(t::sameBits(std::vector<float>{1.f, 2.f}, std::vector<float>{1.f, 2.0000002f}));
    CHECK_FALSE(t::sameBits(std::vector<float>{0.f}, std::vector<float>{-0.f}));  // bits, not values
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(t::sameBits(std::vector<float>{nan}, std::vector<float>{nan}));

    CHECK(t::sameBits(1.5f, 1.5f));
    CHECK_FALSE(t::sameBits(0.f, -0.f));
    CHECK(t::sameBits(nan, nan));
}

TEST_CASE("support_headers_sameBitsN_prefix", "[support]") {
    const std::vector<float> a = {1.f, 2.f, 3.f}, b = {1.f, 2.f, 9.f, 4.f};
    CHECK(t::sameBitsN(a, b, 2));
    CHECK_FALSE(t::sameBitsN(a, b, 3));
    CHECK(t::sameBitsN(a, b, 0));
    CHECK_FALSE(t::sameBitsN(a, b, 4));  // a is shorter than n: false, no read past the end
    CHECK(t::sameBitsN({}, {}, 0));
}

TEST_CASE("support_headers_wavBytes_riff_header", "[support]") {
    const std::string w = t::wavBytes();
    REQUIRE(w.size() == 44 + 4800 * 2);
    CHECK(w.compare(0, 4, "RIFF") == 0);
    CHECK(w.compare(8, 8, "WAVEfmt ") == 0);
    CHECK(w.compare(36, 4, "data") == 0);
    auto u32 = [&w](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, w.data() + at, 4);  // little-endian host (arm64 / x86_64)
        return v;
    };
    CHECK(u32(4) == 36u + 4800u * 2u);
    CHECK(u32(24) == 48000u);
    CHECK(u32(28) == 96000u);
    CHECK(u32(40) == 4800u * 2u);

    const std::string w2 = t::wavBytes(44100, 3000);
    CHECK(w2.size() == 44 + 3000 * 2);
    std::uint32_t sr = 0;
    std::memcpy(&sr, w2.data() + 24, 4);
    CHECK(sr == 44100u);
    CHECK(t::wavBytes() == w);  // deterministic
}

TEST_CASE("support_headers_tone_and_specFrom", "[support]") {
    const std::string a = t::tone(4800), b = t::tone(4800, 3);
    CHECK_FALSE(a.empty());
    CHECK(a == t::tone(4800, 7));  // default cycles = 7
    CHECK(a != b);

    const bd::SoundSpec s = t::specFrom(R"({"version":2,"sub":{"on":false}})");
    CHECK_FALSE(s.sub.on);
    // text round trip is stable: write(from(write(s))) == write(s)
    CHECK(t::specText(t::specFrom(t::specText(s))) == t::specText(s));
    CHECK(t::parseOk("{\"a\":1}").isObject());
}

TEST_CASE("support_headers_tempdir_removed_at_scope_end", "[support]") {
    std::filesystem::path p, p2;
    {
        t::TempDir d("zz_support_test_");
        t::TempDir d2("zz_support_test_");
        p = d.path();
        p2 = d2.path();
        CHECK(std::filesystem::is_directory(p));
        CHECK(p != p2);
        CHECK(p.filename().string().rfind("zz_support_test_", 0) == 0);
        std::ofstream(p / "x.bin") << "x";
        CHECK(std::filesystem::exists(p / "x.bin"));
    }
    CHECK_FALSE(std::filesystem::exists(p));
    CHECK_FALSE(std::filesystem::exists(p2));
    t::TempDir def;
    CHECK(def.path().filename().string().rfind("zz_test_", 0) == 0);
}

TEST_CASE("support_headers_timing", "[support]") {
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(t::msSince(t0) >= 0.0);
    int calls = 0;
    const double best = t::bestOf<3>([&] { ++calls; });
    CHECK(calls == 3);
    CHECK(best >= 0.0);
    CHECK(best < 1e29);
    const double c0 = t::cpuMsThread();
    volatile double sink = 0;
    for (int i = 0; i < 200000; ++i) sink = sink + i;
    CHECK(t::cpuMsThread() >= c0);
}
