#include "dsp/LengthMacro.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace beat::leveler;

TEST_CASE("Length maps to Hold and Release within the parameter ranges")
{
    CHECK(LengthMacro::holdMs(0.0f) == Catch::Approx(30.0f));
    CHECK(LengthMacro::holdMs(1.0f) == Catch::Approx(300.0f));
    CHECK(LengthMacro::releaseMs(0.0f) == Catch::Approx(2.0f));
    CHECK(LengthMacro::releaseMs(1.0f) == Catch::Approx(20.0f));

    // Hold 20-400 ms and Release 1-200 ms are the manual ranges; Length stays inside.
    for (int step = 0; step <= 100; ++step)
    {
        const auto length = static_cast<float>(step) / 100.0f;
        REQUIRE(LengthMacro::holdMs(length) >= 20.0f);
        REQUIRE(LengthMacro::holdMs(length) <= 400.0f);
        REQUIRE(LengthMacro::releaseMs(length) >= 1.0f);
        REQUIRE(LengthMacro::releaseMs(length) <= 200.0f);
        if (step > 0)
        {
            const auto previous = static_cast<float>(step - 1) / 100.0f;
            REQUIRE(LengthMacro::holdMs(length) > LengthMacro::holdMs(previous));
            REQUIRE(LengthMacro::releaseMs(length) > LengthMacro::releaseMs(previous));
        }
    }
}

TEST_CASE("Default Length reproduces the previous Hold and Release defaults")
{
    CHECK(LengthMacro::holdMs(LengthMacro::defaultLength) == Catch::Approx(120.0f).margin(0.05f));
    CHECK(LengthMacro::releaseMs(LengthMacro::defaultLength) == Catch::Approx(8.0f).margin(0.01f));
}

TEST_CASE("Length outside the range is clamped and NaN falls back to the default")
{
    CHECK(LengthMacro::holdMs(-1.0f) == Catch::Approx(30.0f));
    CHECK(LengthMacro::holdMs(2.0f) == Catch::Approx(300.0f));
    CHECK(LengthMacro::holdMs(std::nanf("")) == Catch::Approx(120.0f).margin(0.05f));
}
