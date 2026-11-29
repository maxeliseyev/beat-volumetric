#include "HitScope.h"
#include "SnapshotBuffer.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

namespace
{

// As large as HitScope::Frame, so one copy takes long enough to overlap a publish.
struct Generation
{
    std::array<std::int64_t, sizeof(HitScope::Frame) / sizeof(std::int64_t)> values {};
};

} // namespace

TEST_CASE("A snapshot is never read before anything is published", "[snapshot]")
{
    SnapshotBuffer<int> buffer;
    int value = 7;
    CHECK_FALSE(buffer.copyLatest(value));
    CHECK(value == 7);
}

TEST_CASE("The reader gets the latest snapshot and keeps it until the next one", "[snapshot]")
{
    SnapshotBuffer<int> buffer;
    int value = 0;
    buffer.publish(1);
    buffer.publish(2);
    REQUIRE(buffer.copyLatest(value));
    CHECK(value == 2);
    REQUIRE(buffer.copyLatest(value));
    CHECK(value == 2);
    buffer.publish(3);
    REQUIRE(buffer.copyLatest(value));
    CHECK(value == 3);
}

// The audio thread publishes on every block while the editor copies at its own
// pace. A copy must hold one whole published snapshot, never parts of two, and
// never go back to an older one.
TEST_CASE("A copy racing the writer is never torn and never goes back", "[snapshot]")
{
    auto buffer = std::make_unique<SnapshotBuffer<Generation>>();
    std::atomic<bool> stop { false };
    std::int64_t torn = 0;
    std::int64_t backwards = 0;
    std::int64_t copies = 0;

    std::thread reader([&] {
        auto frame = std::make_unique<Generation>();
        std::int64_t last = 0;
        while (copies < 100000)
        {
            if (!buffer->copyLatest(*frame))
                continue;
            ++copies;
            const auto first = frame->values.front();
            if (!std::all_of(frame->values.begin(), frame->values.end(),
                             [first](std::int64_t value) { return value == first; }))
                ++torn;
            if (first < last)
                ++backwards;
            last = first;
        }
        stop.store(true);
    });

    auto building = std::make_unique<Generation>();
    for (std::int64_t generation = 1; !stop.load(); ++generation)
    {
        building->values.fill(generation);
        buffer->publish(*building);
    }
    reader.join();

    CHECK(torn == 0);
    CHECK(backwards == 0);
}
