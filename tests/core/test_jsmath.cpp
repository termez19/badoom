#include "core/jsmath.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

TEST_CASE ("jsmath_round_matches_js_math_round")
{
    CHECK (bd::jsRound (2.5) == 3.0);
    CHECK (bd::jsRound (-2.5) == -2.0);
    CHECK (bd::jsRound (2.4) == 2.0);
    CHECK (bd::jsRound (-2.6) == -3.0);

    const double negZero = bd::jsRound (-0.5);
    CHECK (negZero == 0.0);
    CHECK (std::signbit (negZero));

    const double posZero = bd::jsRound (0.49999999999999994);
    CHECK (posZero == 0.0);
    CHECK_FALSE (std::signbit (posZero));
}

TEST_CASE ("jsmath_imul_wraps_to_int32")
{
    CHECK (bd::imul (0xffffffffu, 5u) == -5);
    CHECK (bd::imul (0x10000u, 0x10000u) == 0);
    CHECK (bd::imul (3u, 4u) == 12);
}

TEST_CASE ("jsmath_u32_wraps_like_unsigned_shift")
{
    CHECK (bd::u32 (-1.0) == 0xffffffffu);
    CHECK (bd::u32 (4294967296.0) == 0u);
    CHECK (bd::u32 (4294967297.0) == 1u);
    CHECK (bd::u32 (12.0) == 12u);
}

TEST_CASE ("jsmath_wrappers_match_std")
{
    CHECK (bd::jsm::sin (1.0) == std::sin (1.0));
    CHECK (bd::jsm::pow (2.0, 10.0) == 1024.0);
    CHECK (bd::jsm::sqrt (9.0) == 3.0);
}
