#include "TelemetryImplementations.h"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>

TEMPLATE_TEST_CASE("Hit telemetry keeps the last sixteen decisions", "[telemetry]", BEAT_LEVELER_HIT_TELEMETRIES)
{
    TestType telemetry;
    telemetry.clear();
    std::array<HitTelemetrySample, 32> copied {};
    CHECK(telemetry.copy(copied.data(), copied.size()) == 0);

    for (std::int64_t hit = 0; hit < 20; ++hit)
        telemetry.push(hit * 100, -10.0f, static_cast<float>(hit), -12.0f);

    // A seventeenth overwrites the oldest slot: slots 0-3 hold hits 16-19, 4-15 hold 4-15.
    REQUIRE(telemetry.copy(copied.data(), copied.size()) == 16);
    CHECK(copied[0].onsetSample == 1600);
    CHECK(copied[3].gainDb == 19.0f);
    CHECK(copied[4].onsetSample == 400);
    CHECK(copied[15].onsetSample == 1500);
    CHECK(copied[15].measuredDb == -10.0f);
    CHECK(copied[15].targetDb == -12.0f);

    CHECK(telemetry.copy(copied.data(), 3) == 3);
    CHECK(telemetry.copy(nullptr, 3) == 0);
    CHECK(telemetry.copy(copied.data(), 0) == 0);

    telemetry.clear();
    CHECK(telemetry.copy(copied.data(), copied.size()) == 0);
}
