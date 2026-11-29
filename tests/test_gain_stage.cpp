#include "Implementations.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <vector>

using namespace beat::leveler;

namespace
{

constexpr std::size_t changeAt = 2109;

template <typename Stage>
std::vector<float> run(const std::vector<std::size_t>& blocks, std::size_t total, float firstDb, float secondDb)
{
    Stage stage;
    stage.prepare(48000.0);
    std::vector<float> left(total, 0.5f);
    std::vector<float> right(total, -0.25f);
    std::size_t offset = 0;
    std::size_t pattern = 0;
    while (offset < total)
    {
        const auto count = std::min(blocks[pattern++ % blocks.size()], total - offset);
        float* channels[] { left.data() + offset, right.data() + offset };
        // Parameters are read per block, so the change must fall on a block
        // boundary in every pattern: 2109 = 127 + 1 + 511 + 64 repeated three times.
        const auto target = offset < changeAt ? firstDb : secondDb;
        stage.process(channels, 2, count, target);
        offset += count;
    }
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

} // namespace

TEMPLATE_TEST_CASE("Gain stage at 0 dB leaves the signal bit-exact", "[gain]", BEAT_LEVELER_GAIN_STAGES)
{
    TestType stage;
    stage.prepare(48000.0);
    std::vector<float> data { 0.1f, -0.7f, 0.0f, 1.0f };
    const auto copy = data;
    float* channels[] { data.data() };
    stage.process(channels, 1, data.size(), 0.0f);
    CHECK(data == copy);
}

TEMPLATE_TEST_CASE("Gain stage reaches its target after the ramp with one gain on both channels", "[gain]", BEAT_LEVELER_GAIN_STAGES)
{
    TestType stage;
    stage.prepare(48000.0, 20.0f);
    const std::size_t ramp = 960;
    std::vector<float> left(2000, 1.0f);
    std::vector<float> right(2000, -1.0f);
    float* channels[] { left.data(), right.data() };
    stage.process(channels, 2, left.size(), -6.0f);

    const auto expected = std::pow(10.0f, -6.0f / 20.0f);
    CHECK(left[ramp - 1] == Catch::Approx(expected));
    CHECK(left.back() == Catch::Approx(expected));
    for (std::size_t index = 0; index < left.size(); ++index)
        REQUIRE(right[index] == -left[index]);
    // The ramp is monotonic: no step larger than one ramp increment.
    for (std::size_t index = 1; index < ramp; ++index)
        REQUIRE(left[index] <= left[index - 1]);
    CHECK(left[0] < 1.0f);
    CHECK(left[0] > 0.99f);
}

TEMPLATE_TEST_CASE("Gain stage does not depend on host block size", "[gain]", BEAT_LEVELER_GAIN_STAGES)
{
    const auto whole = run<TestType>({ 1 }, 4096, 6.0f, -12.0f);
    const auto mixed = run<TestType>({ 127, 1, 511, 64 }, 4096, 6.0f, -12.0f);
    REQUIRE(whole.size() == mixed.size());
    for (std::size_t index = 0; index < whole.size(); ++index)
        REQUIRE(whole[index] == mixed[index]);
}

TEMPLATE_TEST_CASE("Gain stage reset jumps without a ramp and stays finite", "[gain]", BEAT_LEVELER_GAIN_STAGES)
{
    TestType stage;
    stage.prepare(44100.0);
    stage.reset(12.0f);
    std::vector<float> data(16, 0.25f);
    float* channels[] { data.data() };
    stage.process(channels, 1, data.size(), 12.0f);
    CHECK(data.front() == Catch::Approx(0.25f * std::pow(10.0f, 0.6f)));
    stage.process(channels, 1, data.size(), std::nanf(""));
    for (const auto value : data)
        REQUIRE(std::isfinite(value));
}
