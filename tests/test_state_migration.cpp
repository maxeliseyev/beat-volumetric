#include "StateMigration.h"

#include <catch2/catch_test_macros.hpp>

using state_migration::opensInCustomTiming;

TEST_CASE("Sessions without Timing keep moved Hold or Release in Custom")
{
    CHECK(opensInCustomTiming(false, true, 40.0f, true, 8.0f));
    CHECK(opensInCustomTiming(false, true, 120.0f, true, 60.0f));
    CHECK_FALSE(opensInCustomTiming(false, true, 120.0f, true, 8.0f));
    CHECK_FALSE(opensInCustomTiming(false, false, 0.0f, false, 0.0f));
}

TEST_CASE("Sessions that already store Timing are left alone")
{
    CHECK_FALSE(opensInCustomTiming(true, true, 40.0f, true, 60.0f));
}

TEST_CASE("Retired Detect from maps onto Stereo/Mono and Peak")
{
    using state_migration::fromDetectSource;
    CHECK(fromDetectSource(0.0f).channelMode == 0.0f);
    CHECK(fromDetectSource(0.0f).detectPeak == 0.0f);
    CHECK(fromDetectSource(1.0f).channelMode == 1.0f);
    CHECK(fromDetectSource(1.0f).detectPeak == 0.0f);
    CHECK(fromDetectSource(2.0f).channelMode == 0.0f);
    CHECK(fromDetectSource(2.0f).detectPeak == 1.0f);
}
