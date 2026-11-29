#include "Implementations.h"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using namespace beat::leveler;

namespace
{

constexpr double rate = 48000.0;
constexpr std::int64_t onset = 4800;

template <typename Meter>
HitMeasurement measure(const std::vector<float>& signal, double highPassHz)
{
    HitLevelMeterConfig config;
    config.sampleRate = rate;
    AnalysisFilter filter;
    filter.prepare(rate);
    filter.setCutoff(static_cast<float>(highPassHz));
    std::vector<float> analysis(signal.size());
    const float* source[] { signal.data() };
    float* destination[] { analysis.data() };
    filter.process(source, destination, 1, signal.size());
    Meter meter;
    meter.prepare(config);
    OnsetEvent event;
    event.id = 1;
    event.onsetSample = onset;
    const float* channels[] { signal.data() };
    const float* weighted[] { analysis.data() };
    std::array<HitMeasurement, 4> measurements {};
    const std::array<OnsetEvent, 1> events { event };
    const auto count = meter.process(channels, weighted, 1, signal.size(), events, measurements);
    REQUIRE(count == 1);
    return measurements[0];
}

// A kick-like burst: silence, then a decaying sine from the onset.
std::vector<float> kick(double frequency)
{
    std::vector<float> signal(static_cast<std::size_t>(onset + 4800), 0.0f);
    for (std::size_t index = static_cast<std::size_t>(onset); index < signal.size(); ++index)
    {
        const auto time = static_cast<double>(index - static_cast<std::size_t>(onset)) / rate;
        signal[index] = static_cast<float>(0.8 * std::exp(-time / 0.08) * std::sin(2.0 * std::numbers::pi * frequency * time));
    }
    return signal;
}

float weightingDb(const HitMeasurement& measurement)
{
    return 20.0f * std::log10(measurement.weightedRms / measurement.rms);
}

} // namespace

TEMPLATE_TEST_CASE("Weighted level keeps a kick's low fundamental", "[meter]", BEAT_LEVELER_HIT_LEVEL_METERS)
{
    for (const auto frequency : { 45.0, 60.0, 80.0 })
    {
        const auto measurement = measure<TestType>(kick(frequency), AnalysisFilter::defaultHz);
        INFO("kick at " << frequency << " Hz");
        CHECK(weightingDb(measurement) > -1.5f);
    }
    // A high cut-off hides the kick from the level, as on a snare track.
    CHECK(weightingDb(measure<TestType>(kick(50.0), 120.0)) < -5.0f);
    CHECK(weightingDb(measure<TestType>(kick(60.0), 500.0)) < -20.0f);
}

TEMPLATE_TEST_CASE("Weighted level still removes a DC offset", "[meter]", BEAT_LEVELER_HIT_LEVEL_METERS)
{
    std::vector<float> signal(static_cast<std::size_t>(onset + 4800), 0.5f);
    const auto measurement = measure<TestType>(signal, AnalysisFilter::defaultHz);
    CHECK(measurement.rms > 0.49f);
    CHECK(measurement.weightedRms < 0.01f);
}

TEMPLATE_TEST_CASE("Analysis filter at 0 Hz passes the signal unchanged", "[meter]", BEAT_LEVELER_HIT_LEVEL_METERS)
{
    const auto signal = kick(50.0);
    const auto measurement = measure<TestType>(signal, 0.0);
    CHECK(measurement.weightedRms == measurement.rms);
}

TEMPLATE_TEST_CASE("Analysis filter does not depend on block size", "[filter]", BEAT_LEVELER_ANALYSIS_FILTERS)
{
    const auto signal = kick(70.0);
    auto run = [&](std::size_t block)
    {
        TestType filter;
        filter.prepare(rate);
        filter.setCutoff(150.0f);
        std::vector<float> out(signal.size());
        for (std::size_t offset = 0; offset < signal.size(); offset += block)
        {
            const auto count = std::min(block, signal.size() - offset);
            const float* source[] { signal.data() + offset };
            float* destination[] { out.data() + offset };
            filter.process(source, destination, 1, count);
        }
        return out;
    };
    REQUIRE(run(1) == run(509));
}
