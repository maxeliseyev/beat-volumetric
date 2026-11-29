#include "TelemetryImplementations.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace
{

template <typename Scope>
void feed(Scope& scope,
          const std::vector<float>& dry,
          const std::vector<float>& wet,
          std::int64_t start,
          const HitScope::Clock& clock,
          std::size_t block)
{
    std::size_t offset = 0;
    while (offset < dry.size())
    {
        const auto count = std::min(block, dry.size() - offset);
        const auto position = start + static_cast<std::int64_t>(offset);
        auto blockClock = clock;
        if (clock.musical)
        {
            blockClock.ppq = clock.ppq
                             + static_cast<double>(position - start) * clock.bpm / (60.0 * 48000.0);
        }
        scope.noteDry(dry.data() + offset, nullptr, count, position);
        scope.noteWet(wet.data() + offset, nullptr, count, position, blockClock);
        offset += count;
    }
}

int columnAt(double phase)
{
    return std::clamp(static_cast<int>(phase * static_cast<double>(HitScope::columns)),
                      0,
                      static_cast<int>(HitScope::columns) - 1);
}

} // namespace

TEMPLATE_TEST_CASE("The scope keeps two seconds of input and output in place", "[scope]", BEAT_LEVELER_HIT_SCOPES)
{
    constexpr double rate = 48000.0;
    constexpr std::int64_t at = 24000;
    std::vector<float> dry(static_cast<std::size_t>(rate), 0.0f);
    std::vector<float> wet(dry.size(), 0.0f);
    dry[static_cast<std::size_t>(at)] = 0.5f;
    wet[static_cast<std::size_t>(at)] = -0.25f;

    TestType scope;
    scope.prepare(rate, 0);
    feed(scope, dry, wet, 0, {}, 256);

    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    const auto column = columnAt(static_cast<double>(at) / (2.0 * rate));
    CHECK(frame.input[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.5f));
    CHECK(frame.output[0][static_cast<std::size_t>(column)].minimum == Catch::Approx(-0.25f));
    CHECK_FALSE(frame.musical);

    dry[static_cast<std::size_t>(at)] = 0.1f;
    wet[static_cast<std::size_t>(at)] = 0.1f;
    feed(scope, dry, wet, static_cast<std::int64_t>(2.0 * rate), {}, 512);
    REQUIRE(scope.copyFrame(frame));
    CHECK(frame.input[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.1f));
}

TEMPLATE_TEST_CASE("A playing host locks the same picture to two bars", "[scope]", BEAT_LEVELER_HIT_SCOPES)
{
    constexpr double rate = 48000.0;
    HitScope::Clock clock;
    clock.musical = true;
    clock.playing = true;
    clock.bpm = 120.0;
    clock.quartersPerBar = 4.0;
    const auto samplesPerQuarter = static_cast<std::int64_t>(rate * 60.0 / clock.bpm);
    const auto at = samplesPerQuarter;

    std::vector<float> dry(static_cast<std::size_t>(samplesPerQuarter * 2), 0.0f);
    std::vector<float> wet(dry.size(), 0.0f);
    dry[static_cast<std::size_t>(at)] = 0.8f;
    wet[static_cast<std::size_t>(at)] = 0.4f;

    TestType scope;
    scope.prepare(rate, 0);
    feed(scope, dry, wet, 0, clock, 128);

    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    CHECK(frame.musical);
    CHECK(frame.spanSeconds == Catch::Approx(4.0f));
    const auto column = columnAt(1.0 / (static_cast<double>(HitScope::bars) * clock.quartersPerBar));
    CHECK(frame.input[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.8f));
    CHECK(frame.output[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.4f));

    clock.playing = false;
    std::vector<float> silence(256, 1.0f);
    feed(scope, silence, silence, samplesPerQuarter * 2, clock, silence.size());
    REQUIRE(scope.copyFrame(frame));
    CHECK(frame.input[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.8f));

    clock.playing = true;
    clock.ppq = 32.0;
    feed(scope, silence, silence, samplesPerQuarter * 2, clock, silence.size());
    REQUIRE(scope.copyFrame(frame));
    CHECK(frame.input[0][static_cast<std::size_t>(column)].maximum == Catch::Approx(0.0f).margin(0.001f));
}

TEMPLATE_TEST_CASE("Stereo lanes keep left and right apart, mono lanes hold their mix", "[scope]", BEAT_LEVELER_HIT_SCOPES)
{
    constexpr double rate = 48000.0;
    constexpr std::int64_t at = 24000;
    std::vector<float> left(static_cast<std::size_t>(rate), 0.0f);
    std::vector<float> right(left.size(), 0.0f);
    left[static_cast<std::size_t>(at)] = 0.6f;
    right[static_cast<std::size_t>(at)] = -0.2f;
    const auto column = static_cast<std::size_t>(columnAt(static_cast<double>(at) / (2.0 * rate)));

    auto run = [&](HitScope::Lanes lanes)
    {
        TestType scope;
        scope.prepare(rate, 0);
        for (std::size_t offset = 0; offset < left.size(); offset += 256)
        {
            const auto count = std::min<std::size_t>(256, left.size() - offset);
            const auto position = static_cast<std::int64_t>(offset);
            scope.noteDry(left.data() + offset, right.data() + offset, count, position);
            scope.noteWet(left.data() + offset, right.data() + offset, count, position, {}, nullptr, lanes);
        }
        HitScope::Frame frame;
        REQUIRE(scope.copyFrame(frame));
        return frame;
    };

    const auto stereo = run(HitScope::Lanes::stereo);
    CHECK(stereo.stereo);
    CHECK(stereo.input[0][column].maximum == Catch::Approx(0.6f));
    CHECK(stereo.input[1][column].minimum == Catch::Approx(-0.2f));
    CHECK(stereo.output[1][column].minimum == Catch::Approx(-0.2f));

    const auto mono = run(HitScope::Lanes::mix);
    CHECK_FALSE(mono.stereo);
    CHECK(mono.input[0][column].maximum == Catch::Approx(0.2f));
    CHECK_FALSE(mono.input[1][column].touched);

    // Mono on one channel shows only that channel.
    const auto leftOnly = run(HitScope::Lanes::left);
    CHECK_FALSE(leftOnly.stereo);
    CHECK(leftOnly.input[0][column].maximum == Catch::Approx(0.6f));
    const auto rightOnly = run(HitScope::Lanes::right);
    CHECK(rightOnly.input[0][column].minimum == Catch::Approx(-0.2f));
    CHECK(rightOnly.output[0][column].minimum == Catch::Approx(-0.2f));
}

TEMPLATE_TEST_CASE("A mono track never splits the lanes", "[scope]", BEAT_LEVELER_HIT_SCOPES)
{
    TestType scope;
    scope.prepare(48000.0, 0);
    std::vector<float> signal(512, 0.3f);
    scope.noteDry(signal.data(), nullptr, signal.size(), 0);
    scope.noteWet(signal.data(), nullptr, signal.size(), 0, {}, nullptr, HitScope::Lanes::stereo);
    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    CHECK_FALSE(frame.stereo);
}

TEMPLATE_TEST_CASE("Reset hands the editor an empty picture instead of the old one", "[scope]", BEAT_LEVELER_HIT_SCOPES)
{
    TestType scope;
    scope.prepare(48000.0, 0);
    std::vector<float> signal(512, 0.3f);
    scope.noteDry(signal.data(), nullptr, signal.size(), 0);
    scope.noteWet(signal.data(), nullptr, signal.size(), 0, {});
    HitScope::Frame frame;
    REQUIRE(scope.copyFrame(frame));
    REQUIRE(frame.hasSignal);

    scope.reset();
    REQUIRE(scope.copyFrame(frame));
    CHECK_FALSE(frame.hasSignal);
    CHECK_FALSE(frame.input[0][0].touched);
}

// The audio thread paints and publishes on every block while the editor copies
// at its own pace. At 256 Hz the two-second picture is 512 samples, one per
// column, so each block of one value repaints every column with it: a copy that
// holds two values is torn, a smaller value than last time went back.
TEMPLATE_TEST_CASE("A frame copied while the audio thread paints is never torn", "[scope]",
                   BEAT_LEVELER_HIT_SCOPES)
{
    constexpr auto block = HitScope::columns;
    auto scope = std::make_unique<TestType>();
    scope->prepare(256.0, 0);
    std::atomic<bool> stop { false };
    int torn = 0;
    int backwards = 0;

    std::thread reader([&] {
        auto frame = std::make_unique<HitScope::Frame>();
        float last = 0.0f;
        for (int copies = 0; copies < 20000;)
        {
            if (!scope->copyFrame(*frame) || !frame->hasSignal)
                continue;
            ++copies;
            const auto value = frame->output[0][0].maximum;
            const auto whole = [value](const HitScope::Column& column)
            { return column.touched && column.minimum == value && column.maximum == value; };
            if (!std::all_of(frame->input[0].begin(), frame->input[0].end(), whole)
                || !std::all_of(frame->output[0].begin(), frame->output[0].end(), whole))
                ++torn;
            if (value < last)
                ++backwards;
            last = value;
        }
        stop.store(true);
    });

    std::vector<float> signal(block);
    for (std::int64_t generation = 1; !stop.load(); ++generation)
    {
        std::fill(signal.begin(), signal.end(), static_cast<float>(generation));
        const auto start = (generation - 1) * static_cast<std::int64_t>(block);
        scope->noteDry(signal.data(), nullptr, block, start);
        scope->noteWet(signal.data(), nullptr, block, start, {});
    }
    reader.join();

    CHECK(torn == 0);
    CHECK(backwards == 0);
}
