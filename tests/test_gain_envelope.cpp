#include "Harness.h"
#include "Implementations.h"
#include "HitScope.h"
#include "dsp/StreamingLeveler.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace beat::leveler;

TEMPLATE_TEST_CASE("Applied gain is exactly what each output sample received", "[leveler]", BEAT_LEVELER_LEVELERS)
{
    const auto fixture = harness::makeSynthetic(48000, 2);
    const auto& input = fixture.audio.channels;
    const auto frames = input.front().size();
    TestType leveler;
    leveler.prepare(fixture.audio.sampleRate, 2);
    const auto latency = leveler.latencySamples();
    const LevelerParameters parameters { 1.0f, false, -20.0f, 0.75f, 6.0f, 12.0f };

    std::vector<std::vector<float>> output(2, std::vector<float>(frames, 0.0f));
    std::vector<float> gains(frames, 0.0f);
    std::array<OnsetEvent, 32> events {};
    std::array<HitMeasurement, 32> measurements {};
    const std::array<std::size_t, 3> blocks { 127, 1, 511 };
    std::size_t offset = 0;
    std::size_t block = 0;
    while (offset < frames)
    {
        const auto count = std::min(blocks[block++ % blocks.size()], frames - offset);
        const float* source[] { input[0].data() + offset, input[1].data() + offset };
        float* destination[] { output[0].data() + offset, output[1].data() + offset };
        events.fill({});
        leveler.process(source, destination, count, parameters, events, measurements,
                        std::span<float>(gains.data() + offset, count));
        offset += count;
    }

    bool moved = false;
    for (std::size_t index = latency; index < frames; ++index)
    {
        const auto dry = input[0][index - latency];
        if (std::abs(dry) < 1.0e-3f)
            continue;
        REQUIRE(output[0][index] / dry == Catch::Approx(gains[index]).margin(1.0e-5));
        REQUIRE(output[1][index] == Catch::Approx(input[1][index - latency] * gains[index]).margin(1.0e-6));
        moved = moved || std::abs(gains[index] - 1.0f) > 0.01f;
    }
    CHECK(moved);
}

TEST_CASE("Scope keeps the deepest cut and largest lift of each column")
{
    HitScope scope;
    scope.prepare(48000.0, 0);
    const std::size_t count = 2000;
    std::vector<float> dry(count, 0.5f);
    std::vector<float> gains(count, 1.0f);
    std::fill(gains.begin() + 100, gains.begin() + 120, 0.5f);
    std::fill(gains.begin() + 1500, gains.begin() + 1510, 2.0f);
    scope.noteDry(dry.data(), nullptr, count, 0);
    scope.noteWet(dry.data(), nullptr, count, 0, {}, gains.data());

    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    float lowest = 0.0f;
    float highest = 0.0f;
    std::size_t touched = 0;
    for (const auto& column : frame.gain)
    {
        if (!column.touched)
            continue;
        ++touched;
        lowest = std::min(lowest, column.lowestDb);
        highest = std::max(highest, column.highestDb);
    }
    CHECK(touched > 0);
    CHECK(lowest == Catch::Approx(-6.0206f).margin(0.01f));
    CHECK(highest == Catch::Approx(6.0206f).margin(0.01f));
}

TEST_CASE("Scope without gains leaves the gain columns empty")
{
    HitScope scope;
    scope.prepare(48000.0, 0);
    std::vector<float> dry(1000, 0.25f);
    scope.noteDry(dry.data(), nullptr, dry.size(), 0);
    scope.noteWet(dry.data(), nullptr, dry.size(), 0, {});
    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    for (const auto& column : frame.gain)
        REQUIRE_FALSE(column.touched);
}
