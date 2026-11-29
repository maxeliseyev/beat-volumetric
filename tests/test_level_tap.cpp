#include "TelemetryImplementations.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <vector>

TEMPLATE_TEST_CASE("Level tap reports peak and RMS per channel and resets on read", "[meter]", BEAT_LEVELER_LEVEL_TAPS)
{
    TestType tap;
    tap.reset();
    std::vector<float> left(480, 0.5f);
    std::vector<float> right(480, 0.0f);
    right[100] = -0.9f;
    const float* channels[] { left.data(), right.data() };

    // Two blocks of different size must read the same as one block.
    tap.note(channels, 2, 100);
    const float* rest[] { left.data() + 100, right.data() + 100 };
    tap.note(rest, 2, 380);

    const auto reading = tap.take();
    REQUIRE(reading.fresh);
    REQUIRE(reading.channels == 2);
    CHECK(reading.peak[0] == Catch::Approx(0.5f));
    CHECK(reading.peak[1] == Catch::Approx(0.9f));
    CHECK(reading.rms[0] == Catch::Approx(0.5f));
    CHECK(reading.rms[1] == Catch::Approx(std::sqrt(0.81f / 480.0f)));

    const auto empty = tap.take();
    CHECK_FALSE(empty.fresh);
    CHECK(empty.peak[0] == 0.0f);
    CHECK(empty.rms[1] == 0.0f);
}

TEMPLATE_TEST_CASE("Level tap keeps silence finite and mono on one channel", "[meter]", BEAT_LEVELER_LEVEL_TAPS)
{
    TestType tap;
    std::vector<float> silence(64, 0.0f);
    const float* channels[] { silence.data() };
    tap.note(channels, 1, silence.size());
    const auto reading = tap.take();
    REQUIRE(reading.fresh);
    CHECK(reading.channels == 1);
    CHECK(std::isfinite(reading.rms[0]));
    CHECK(reading.rms[0] == 0.0f);
    CHECK(reading.peak[0] == 0.0f);
}
