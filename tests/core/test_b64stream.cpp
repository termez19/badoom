// b64Decode streaming (B1-D): the same bytes as the old implementation (a copy kept here as the reference), no index vector.
#include "core/sample.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {

int refIndex(unsigned char ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

// The implementation before B1-D, bit for bit (4 bytes of index per input character).
std::vector<std::uint8_t> refDecode(const std::string& in)
{
    std::vector<int> v;
    v.reserve(in.size());
    for (const char ch : in) {
        const int k = refIndex(static_cast<unsigned char>(ch));
        if (k >= 0) v.push_back(k);
    }
    const std::size_t len = v.size();
    std::vector<std::uint8_t> out(len * 3 / 4);
    std::size_t o = 0;
    for (std::size_t i = 0; i < len; i += 4) {
        const int a = v[i];
        const int b = i + 1 < len ? v[i + 1] : 0;
        const int c = i + 2 < len ? v[i + 2] : -1;
        const int d = i + 3 < len ? v[i + 3] : -1;
        const std::uint32_t n = (static_cast<std::uint32_t>(a) << 18) | (static_cast<std::uint32_t>(b) << 12)
                                | (static_cast<std::uint32_t>(c < 0 ? 0 : c) << 6) | static_cast<std::uint32_t>(d < 0 ? 0 : d);
        if (o < out.size()) out[o++] = static_cast<std::uint8_t>((n >> 16) & 255);
        if (c >= 0 && o < out.size()) out[o++] = static_cast<std::uint8_t>((n >> 8) & 255);
        if (d >= 0 && o < out.size()) out[o++] = static_cast<std::uint8_t>(n & 255);
    }
    out.resize(o);
    return out;
}

} // namespace

TEST_CASE("b64stream_matches_reference_on_random_strings")
{
    static const char kPool[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char kJunk[] = "=  \n\r\t-_.,!*#\x01\x7f";
    std::mt19937 rng(20261207);
    for (int round = 0; round < 2000; ++round) {
        const std::size_t len = rng() % 301;
        std::string s;
        for (std::size_t i = 0; i < len; ++i) {
            const unsigned r = rng() % 10;
            if (r < 7) s.push_back(kPool[rng() % 64]);
            else s.push_back(kJunk[rng() % (sizeof kJunk - 1)]);
        }
        INFO("round " << round << " len " << len);
        REQUIRE(bd::b64Decode(s) == refDecode(s));
    }
}

TEST_CASE("b64stream_keeps_the_existing_cases")
{
    const std::vector<std::uint8_t> seven = { 1, 38, 75, 112, 149, 186, 223 };
    CHECK(bd::b64Decode("AS ZL\ncJW6\r3w") == seven);
    CHECK(bd::b64Decode("ASZLcJW63w") == seven);
    CHECK(bd::b64Decode("ASZLcJW63w==") == seven);
    CHECK(bd::b64Decode("").empty());
    CHECK(bd::b64Decode("A").empty());
    CHECK(bd::b64Decode("AAAAA").size() == 3);   // 4 + a lone tail character
    CHECK(bd::b64Decode("AA").size() == 1);
    CHECK(bd::b64Decode("AAA").size() == 2);
    CHECK(bd::b64Decode("====  \n").empty());
}

TEST_CASE("b64stream_decodes_16_mib_input")
{
    const std::size_t chars = 16u << 20;
    std::vector<std::uint8_t> raw(chars / 4 * 3);
    std::mt19937 rng(7);
    for (auto& b : raw) b = static_cast<std::uint8_t>(rng());
    const std::string text = bd::b64Encode(raw.data(), raw.size());
    REQUIRE(text.size() == chars);

    const auto t0 = std::chrono::steady_clock::now();
    const auto out = bd::b64Decode(text);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("b64stream: 16 MiB decoded in %.1f ms\n", ms);
    CHECK(out == raw);
}
