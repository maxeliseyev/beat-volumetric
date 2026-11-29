// Oracle: every ported block gives the same bits in C++ and in Rust
// (docs/decisions/0002-rust-core.md, "Тест-оракул"). Built only with
// BEAT_LEVELER_RUST=ON. The same synthetic input goes through both at every
// rate from 44.1 to 192 kHz, cut into different host blocks on each side, so a
// pass also shows that neither depends on the block size.

#include "Implementations.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace cpp = beat::leveler;
namespace rs = beat::leveler::rust;

constexpr std::array rates { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
constexpr std::size_t total = 30000;
constexpr float quietNan = std::numeric_limits<float>::quiet_NaN();
constexpr float infinity = std::numeric_limits<float>::infinity();

// Host block patterns; C++ and Rust use different ones in each comparison.
const std::vector<std::vector<std::size_t>> patterns { { 1, 127, 511, 64 }, { 2048 }, { 7, 1000, 33 } };

// Noise in [-1, 1] with a few edge values: silence, a subnormal, a hot sample.
std::vector<float> signal(std::uint32_t seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    std::vector<float> samples(total);
    for (auto& sample : samples)
        sample = uniform(random);
    for (std::size_t index = 0; index < 200; ++index)
        samples[1000 + index] = 0.0f;
    samples[5000] = 1.0e-40f;
    samples[5001] = -4.0f;
    return samples;
}

// Calls `block(offset, count, segment)` over [0, total), cut by `pattern` and
// at every multiple of `segment`, so a parameter that changes per segment
// changes at the same sample whatever the pattern.
template <typename Block>
void forBlocks(const std::vector<std::size_t>& pattern, std::size_t segment, Block&& block)
{
    std::size_t offset = 0;
    std::size_t step = 0;
    while (offset < total)
    {
        auto count = std::min(pattern[step++ % pattern.size()], total - offset);
        count = std::min(count, segment - offset % segment);
        block(offset, count, offset / segment);
        offset += count;
    }
}

// Empty when every bit matches; otherwise where the first difference is.
std::string firstDifference(const std::vector<float>& expected, const std::vector<float>& actual)
{
    if (expected.size() != actual.size())
        return "sizes differ";
    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        if (std::bit_cast<std::uint32_t>(expected[index]) != std::bit_cast<std::uint32_t>(actual[index]))
        {
            std::ostringstream text;
            text.precision(9);
            text << "sample " << index << ": C++ " << expected[index] << ", Rust " << actual[index];
            return text.str();
        }
    }
    return {};
}

std::string describe(double rate, std::size_t channels, std::size_t cppPattern, std::size_t rustPattern)
{
    std::ostringstream text;
    text << rate << " Hz, " << channels << " channel(s), blocks " << cppPattern << " vs " << rustPattern;
    return text.str();
}

template <typename Block>
void forEachCase(Block&& block)
{
    for (const auto rate : rates)
        for (std::size_t channels = 1; channels <= 2; ++channels)
            for (std::size_t first = 0; first < patterns.size(); ++first)
                block(rate, channels, first, (first + 1) % patterns.size());
}

} // namespace

TEST_CASE("Oracle: the Length macro gives the same bits", "[oracle]")
{
    std::vector<float> lengths { 0.0f, -0.0f, 1.0f, -1.0f, 2.0f, quietNan, infinity, -infinity, 1.0e-40f,
                                 cpp::LengthMacro::defaultLength };
    for (int step = 0; step <= 200000; ++step)
        lengths.push_back(static_cast<float>(step) / 200000.0f);
    std::mt19937 random(5);
    for (int draw = 0; draw < 100000; ++draw)
        lengths.push_back(std::bit_cast<float>(static_cast<std::uint32_t>(random())));

    std::vector<float> cppHold, rustHold, cppRelease, rustRelease;
    for (const auto length : lengths)
    {
        cppHold.push_back(cpp::LengthMacro::holdMs(length));
        rustHold.push_back(rs::LengthMacro::holdMs(length));
        cppRelease.push_back(cpp::LengthMacro::releaseMs(length));
        rustRelease.push_back(rs::LengthMacro::releaseMs(length));
    }
    CHECK(firstDifference(cppHold, rustHold) == std::string {});
    CHECK(firstDifference(cppRelease, rustRelease) == std::string {});
}

TEST_CASE("Oracle: the gain stage gives the same bits", "[oracle]")
{
    // A new target every 1500 samples, shorter than the ramp at high rates, so
    // ramps are interrupted; with clamped and infinite targets.
    constexpr std::array targets { 0.0f, 6.0f, -12.0f, 60.0f, -200.0f, -infinity, 3.3f, 0.0f, -0.0f, infinity,
                                   -96.0f, 48.0f, 0.1f, -6.0f, 12.0f, 0.0f, -24.0f, 1.0f, 0.0f, 9.0f };
    // A NaN target restarts the ramp on every block in both copies (NaN != NaN),
    // so the result depends on the blocks: compared only with the same blocks.
    auto withNan = targets;
    withNan[3] = quietNan;
    constexpr std::size_t segment = 1500;
    for (const auto rampMs : { cpp::GainStage::defaultRampMs, 0.0f, 5.3f, -1.0f })
    {
        forEachCase([&](double rate, std::size_t channels, std::size_t first, std::size_t second) {
            const auto left = signal(1);
            const auto right = signal(2);
            auto run = [&](auto& stage, std::size_t pattern, const auto& schedule) {
                stage.prepare(rate, rampMs);
                std::vector<float> outLeft = left, outRight = right;
                forBlocks(patterns[pattern], segment, [&](std::size_t offset, std::size_t count, std::size_t index) {
                    float* buffers[] { outLeft.data() + offset, outRight.data() + offset };
                    stage.process(buffers, channels, count, schedule[index % schedule.size()]);
                });
                outLeft.insert(outLeft.end(), outRight.begin(), outRight.end());
                return outLeft;
            };
            INFO(describe(rate, channels, first, second) << ", ramp " << rampMs << " ms");
            {
                cpp::GainStage original;
                rs::GainStage port;
                CHECK(firstDifference(run(original, first, targets), run(port, second, targets)) == std::string {});
                CHECK(std::bit_cast<std::uint32_t>(original.currentGain())
                      == std::bit_cast<std::uint32_t>(port.currentGain()));
            }
            {
                cpp::GainStage original;
                rs::GainStage port;
                CHECK(firstDifference(run(original, first, withNan), run(port, first, withNan)) == std::string {});
            }
        });
    }
}

TEST_CASE("Oracle: the analysis filter gives the same bits", "[oracle]")
{
    // A new cutoff every 2000 samples: on, bypassed below 1 Hz, clamped above
    // 500 Hz, NaN back to the default; the state carries over. Reset at segment 5.
    constexpr std::array cutoffs { 20.0f, 150.0f, 0.0f, 0.5f, 500.0f, 900.0f, quietNan, 1.0f, 80.7f, 20.0f,
                                   300.0f, 1.5f, 0.0f, 45.0f, 499.9f };
    constexpr std::size_t segment = 2000;
    forEachCase([&](double rate, std::size_t channels, std::size_t first, std::size_t second) {
        const auto left = signal(3);
        const auto right = signal(4);
        // C++ writes into separate buffers, Rust filters in place: both are allowed.
        auto run = [&](auto& filter, std::size_t pattern, bool inPlace) {
            filter.prepare(rate);
            std::vector<float> outLeft(total), outRight(total);
            if (inPlace)
            {
                outLeft = left;
                outRight = right;
            }
            std::size_t lastSegment = 0;
            forBlocks(patterns[pattern], segment, [&](std::size_t offset, std::size_t count, std::size_t index) {
                if (index == 5 && lastSegment != 5)
                    filter.reset();
                lastSegment = index;
                filter.setCutoff(cutoffs[index % cutoffs.size()]);
                const float* source[] { (inPlace ? outLeft : left).data() + offset,
                                        (inPlace ? outRight : right).data() + offset };
                float* destination[] { outLeft.data() + offset, outRight.data() + offset };
                filter.process(source, destination, channels, count);
            });
            if (channels == 1)
                outRight.assign(total, 0.0f);
            outLeft.insert(outLeft.end(), outRight.begin(), outRight.end());
            return outLeft;
        };
        cpp::AnalysisFilter original;
        rs::AnalysisFilter port;
        INFO(describe(rate, channels, first, second));
        CHECK(firstDifference(run(original, first, false), run(port, second, true)) == std::string {});
        CHECK(original.cutoff() == port.cutoff());
        CHECK(original.bypassed() == port.bypassed());
    });
}

TEST_CASE("Oracle: the delay line gives the same bits", "[oracle]")
{
    constexpr std::size_t segment = 3000;
    forEachCase([&](double rate, std::size_t channels, std::size_t first, std::size_t second) {
        // The plugin's 56 ms lookahead, and short delays around it.
        const auto latency = static_cast<std::size_t>(std::lround(0.056 * rate));
        const std::array delays { latency, std::size_t { 0 }, std::size_t { 1 }, std::size_t { 13 }, latency - 1 };
        const auto left = signal(5);
        const auto right = signal(6);
        auto run = [&](auto& line, std::size_t pattern, bool inPlace) {
            line.prepare(channels, latency);
            std::vector<float> outLeft(total), outRight(total);
            if (inPlace)
            {
                outLeft = left;
                outRight = right;
            }
            std::size_t lastSegment = static_cast<std::size_t>(-1);
            forBlocks(patterns[pattern], segment, [&](std::size_t offset, std::size_t count, std::size_t index) {
                if (index != lastSegment)
                {
                    line.setDelay(delays[index % delays.size()]);
                    if (index == 6)
                        line.reset();
                    lastSegment = index;
                }
                const float* source[] { (inPlace ? outLeft : left).data() + offset,
                                        (inPlace ? outRight : right).data() + offset };
                float* destination[] { outLeft.data() + offset, outRight.data() + offset };
                line.process(source, destination, count);
            });
            if (channels == 1)
                outRight.assign(total, 0.0f);
            outLeft.insert(outLeft.end(), outRight.begin(), outRight.end());
            return outLeft;
        };
        cpp::DelayLine original;
        rs::DelayLine port;
        INFO(describe(rate, channels, first, second));
        CHECK(firstDifference(run(original, first, false), run(port, second, true)) == std::string {});
        CHECK(original.delaySamples() == port.delaySamples());
        CHECK(original.numChannels() == port.numChannels());
    });
}

namespace
{

// A drum loop: kick (60 Hz with a click) on beats, snare on backbeats, hats on
// eighths, at the given rate. Right differs from left, with an out-of-phase hat.
std::array<std::vector<float>, 2> drums(double rate, double seconds)
{
    const auto length = static_cast<std::size_t>(rate * seconds);
    std::array<std::vector<float>, 2> channels { std::vector<float>(length), std::vector<float>(length) };
    std::mt19937 random(23);
    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    for (double at = 0.1; at < seconds - 0.05; at += 0.125)
    {
        const auto step = static_cast<int>(std::lround((at - 0.1) / 0.125));
        const auto start = static_cast<std::size_t>(at * rate);
        for (auto index = start; index < length && index < start + static_cast<std::size_t>(0.6 * rate); ++index)
        {
            const auto time = static_cast<double>(index - start) / rate;
            float left = 0.0f;
            float right = 0.0f;
            if (step % 4 == 0)
            {
                const auto kick = static_cast<float>(0.8 * std::sin(2.0 * 3.141592653589793 * 60.0 * time)
                                                     * std::exp(-time / 0.12));
                const auto click = 0.3f * uniform(random) * static_cast<float>(std::exp(-time / 0.003));
                left += kick + click;
                right += 0.9f * kick + click;
            }
            if (step % 4 == 2)
            {
                const auto snare = (0.5f * uniform(random)
                                    + 0.3f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 190.0 * time)))
                                   * static_cast<float>(std::exp(-time / 0.05));
                left += snare;
                right += 0.8f * snare;
            }
            const auto hat = (step % 2 == 0 ? 0.2f : 0.07f) * uniform(random) * static_cast<float>(std::exp(-time / 0.012));
            left += hat;
            right -= hat;
            channels[0][index] += left;
            channels[1][index] += right;
        }
    }
    return channels;
}

bool sameEvent(const cpp::OnsetEvent& first, const cpp::OnsetEvent& second)
{
    return first.epoch == second.epoch && first.id == second.id && first.onsetSample == second.onsetSample
           && first.decisionReadySample == second.decisionReadySample
           && std::bit_cast<std::uint32_t>(first.confidence) == std::bit_cast<std::uint32_t>(second.confidence)
           && first.provenance == second.provenance;
}

constexpr std::array sources { cpp::DetectionSource::stereo, cpp::DetectionSource::mid, cpp::DetectionSource::peak,
                               cpp::DetectionSource::left, cpp::DetectionSource::right };

} // namespace

TEST_CASE("Oracle: channel combination and the flux formula give the same bits", "[oracle]")
{
    std::mt19937 random(7);
    std::uniform_real_distribution<double> uniform(-2.0, 2.0);
    std::vector<double> values { 0.0, -0.0, 1.0e-310, -1.0e-310, 1.0, -1.0, 1.0e300, 0.5, -0.5 };
    for (int draw = 0; draw < 2000; ++draw)
        values.push_back(uniform(random));
    std::size_t differences = 0;
    for (const auto source : sources)
        for (std::size_t channels = 1; channels <= 2; ++channels)
            for (std::size_t first = 0; first < values.size(); first += 7)
                for (std::size_t second = 0; second < values.size(); second += 11)
                {
                    const auto expected = cpp::combineChannels(source, channels, values[first], values[second]);
                    const auto actual = beat_leveler_combine_channels(static_cast<std::uint32_t>(source), channels,
                                                                      values[first], values[second]);
                    differences += std::bit_cast<std::uint64_t>(expected) != std::bit_cast<std::uint64_t>(actual);
                }
    CHECK(differences == 0);

    std::uniform_real_distribution<float> magnitude(0.0f, 50.0f);
    std::vector<float> magnitudes { 0.0f, 1.0e-6f, 1.0e-3f, 1.0f, 1.0e4f };
    for (int draw = 0; draw < 5000; ++draw)
        magnitudes.push_back(draw % 2 == 0 ? magnitude(random) : magnitude(random) * 1.0e-4f);
    std::size_t fluxDifferences = 0;
    for (std::size_t now = 0; now < magnitudes.size(); now += 3)
        for (std::size_t before = 0; before < magnitudes.size(); before += 37)
        {
            // The expression of StreamingDetector.cpp.
            const auto expected = std::max(0.0f, std::log1p(1000.0f * magnitudes[now])
                                                     - std::log1p(1000.0f * magnitudes[before]));
            const auto actual = beat_event_flux_increase(magnitudes[now], magnitudes[before]);
            fluxDifferences += std::bit_cast<std::uint32_t>(expected) != std::bit_cast<std::uint32_t>(actual);
        }
    CHECK(fluxDifferences == 0);
}

TEST_CASE("Oracle: the detector finds the same events", "[oracle]")
{
    for (const auto rate : rates)
    {
        const auto loop = drums(rate, 3.0);
        for (std::size_t channels = 1; channels <= 2; ++channels)
        {
            for (const auto source : sources)
            {
                if (channels == 1 && source != cpp::DetectionSource::stereo)
                    continue;
                // Every pair of block patterns for one source; one pair for the others.
                const auto pairs = source == cpp::DetectionSource::stereo ? patterns.size() : 1;
                for (std::size_t first = 0; first < pairs; ++first)
                {
                    const auto second = (first + 1) % patterns.size();
                    // Room for one event per block, so dense blocks drop and count events.
                    const std::size_t capacity = first == 1 ? 1 : 8;
                    auto run = [&](auto& detector, std::size_t pattern, std::uint64_t& dropped) {
                        cpp::StreamingDetectorConfig config;
                        config.sampleRate = rate;
                        detector.prepare(config);
                        std::vector<cpp::OnsetEvent> found;
                        std::vector<cpp::OnsetEvent> events(capacity);
                        std::size_t offset = 0;
                        std::size_t step = 0;
                        const auto halfway = loop[0].size() / 2;
                        while (offset < loop[0].size())
                        {
                            auto count = std::min(patterns[pattern][step++ % patterns[pattern].size()],
                                                  loop[0].size() - offset);
                            // A transport break at the same sample on both sides.
                            if (offset < halfway)
                                count = std::min(count, halfway - offset);
                            else if (offset == halfway)
                                detector.reset(7);
                            const float* input[] { loop[0].data() + offset, loop[1].data() + offset };
                            std::fill(events.begin(), events.end(), cpp::OnsetEvent {});
                            const auto written = detector.process(input, channels, count, events, source);
                            found.insert(found.end(), events.begin(), events.begin() + static_cast<std::ptrdiff_t>(written));
                            offset += count;
                        }
                        dropped = detector.droppedEvents();
                        return found;
                    };
                    cpp::StreamingDetector original;
                    rs::StreamingDetector port;
                    std::uint64_t originalDropped = 0;
                    std::uint64_t portDropped = 0;
                    const auto expected = run(original, first, originalDropped);
                    const auto actual = run(port, capacity == 1 ? first : second, portDropped);
                    INFO(describe(rate, channels, first, capacity == 1 ? first : second) << ", source "
                                                                                         << static_cast<int>(source));
                    REQUIRE(expected.size() == actual.size());
                    CHECK(expected.size() > 10);
                    for (std::size_t index = 0; index < expected.size(); ++index)
                    {
                        INFO("event " << index << " at " << expected[index].onsetSample);
                        CHECK(sameEvent(expected[index], actual[index]));
                    }
                    CHECK(originalDropped == portDropped);
                    CHECK(original.windowSamples() == port.windowSamples());
                    CHECK(original.hopSamples() == port.hopSamples());
                }
            }
        }
    }
}

TEST_CASE("Oracle: the level meter measures the same", "[oracle]")
{
    for (const auto rate : rates)
    {
        const auto loop = drums(rate, 3.0);
        // The analysis signal, as the analyzer makes it.
        auto weighted = loop;
        {
            cpp::AnalysisFilter filter;
            filter.prepare(rate);
            filter.setCutoff(150.0f);
            float* channels[] { weighted[0].data(), weighted[1].data() };
            filter.process(channels, channels, 2, weighted[0].size());
        }
        for (std::size_t channels = 1; channels <= 2; ++channels)
        {
            for (const auto source : sources)
            {
                if (channels == 1 && source != cpp::DetectionSource::stereo)
                    continue;
                // Events from the C++ detector, given to both meters in the same blocks.
                cpp::HitLevelMeterConfig config;
                config.sampleRate = rate;
                config.historySamples = std::max<std::size_t>(8192, static_cast<std::size_t>(0.08 * rate));
                cpp::StreamingDetectorConfig detectorConfig;
                detectorConfig.sampleRate = rate;
                cpp::StreamingDetector detector;
                detector.prepare(detectorConfig);
                cpp::HitLevelMeter original;
                rs::HitLevelMeter port;
                original.prepare(config);
                port.prepare(config);
                std::vector<cpp::HitMeasurement> expected, actual;
                std::array<cpp::OnsetEvent, 8> events {};
                std::size_t offset = 0;
                std::size_t step = 0;
                while (offset < loop[0].size())
                {
                    const auto count = std::min(patterns[0][step++ % patterns[0].size()], loop[0].size() - offset);
                    const float* input[] { loop[0].data() + offset, loop[1].data() + offset };
                    const float* analysis[] { weighted[0].data() + offset, weighted[1].data() + offset };
                    events.fill({});
                    const auto found = detector.process(analysis, channels, count, events, source);
                    const std::span<const cpp::OnsetEvent> fresh(events.data(), found);
                    // Room for two measurements: a crowded block drops one on both sides.
                    std::array<cpp::HitMeasurement, 2> first {}, second {};
                    const auto withWeights = step % 3 != 0;
                    const auto written = original.process(input, withWeights ? analysis : nullptr, channels, count,
                                                          fresh, first, source);
                    const auto ported = port.process(input, withWeights ? analysis : nullptr, channels, count, fresh,
                                                     second, source);
                    REQUIRE(written == ported);
                    expected.insert(expected.end(), first.begin(), first.begin() + static_cast<std::ptrdiff_t>(written));
                    actual.insert(actual.end(), second.begin(), second.begin() + static_cast<std::ptrdiff_t>(ported));
                    offset += count;
                }
                INFO(rate << " Hz, " << channels << " channel(s), source " << static_cast<int>(source));
                REQUIRE(expected.size() == actual.size());
                CHECK(expected.size() > 10);
                for (std::size_t index = 0; index < expected.size(); ++index)
                {
                    const auto& a = expected[index];
                    const auto& b = actual[index];
                    INFO("measurement " << index);
                    CHECK(sameEvent(a.event, b.event));
                    CHECK(std::bit_cast<std::uint32_t>(a.peak) == std::bit_cast<std::uint32_t>(b.peak));
                    CHECK(std::bit_cast<std::uint32_t>(a.rms) == std::bit_cast<std::uint32_t>(b.rms));
                    CHECK(std::bit_cast<std::uint32_t>(a.weightedRms) == std::bit_cast<std::uint32_t>(b.weightedRms));
                    CHECK(a.windowSamples == b.windowSamples);
                }
                CHECK(original.droppedEvents() == port.droppedEvents());
                CHECK(original.windowSamples() == port.windowSamples());
            }
        }
    }
}
