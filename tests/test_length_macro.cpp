#include "Implementations.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace beat::leveler;

TEMPLATE_TEST_CASE("Length maps to Hold and Release within the parameter ranges", "[length]", BEAT_LEVELER_LENGTH_MACROS)
{
    CHECK(TestType::holdMs(0.0f) == Catch::Approx(30.0f));
    CHECK(TestType::holdMs(1.0f) == Catch::Approx(300.0f));
    CHECK(TestType::releaseMs(0.0f) == Catch::Approx(2.0f));
    CHECK(TestType::releaseMs(1.0f) == Catch::Approx(20.0f));

    // Hold 20-400 ms and Release 1-200 ms are the manual ranges; Length stays inside.
    for (int step = 0; step <= 100; ++step)
    {
        const auto length = static_cast<float>(step) / 100.0f;
        REQUIRE(TestType::holdMs(length) >= 20.0f);
        REQUIRE(TestType::holdMs(length) <= 400.0f);
        REQUIRE(TestType::releaseMs(length) >= 1.0f);
        REQUIRE(TestType::releaseMs(length) <= 200.0f);
        if (step > 0)
        {
            const auto previous = static_cast<float>(step - 1) / 100.0f;
            REQUIRE(TestType::holdMs(length) > TestType::holdMs(previous));
            REQUIRE(TestType::releaseMs(length) > TestType::releaseMs(previous));
        }
    }
}

TEMPLATE_TEST_CASE("Default Length reproduces the previous Hold and Release defaults", "[length]", BEAT_LEVELER_LENGTH_MACROS)
{
    CHECK(TestType::holdMs(TestType::defaultLength) == Catch::Approx(120.0f).margin(0.05f));
    CHECK(TestType::releaseMs(TestType::defaultLength) == Catch::Approx(8.0f).margin(0.01f));
}

TEMPLATE_TEST_CASE("Length outside the range is clamped and NaN falls back to the default", "[length]", BEAT_LEVELER_LENGTH_MACROS)
{
    CHECK(TestType::holdMs(-1.0f) == Catch::Approx(30.0f));
    CHECK(TestType::holdMs(2.0f) == Catch::Approx(300.0f));
    CHECK(TestType::holdMs(std::nanf("")) == Catch::Approx(120.0f).margin(0.05f));
}
