#include "StreamingAnalyzer.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace beat::leveler
{

void StreamingAnalyzer::prepare(double sampleRate, std::size_t numChannels)
{
    if (numChannels == 0 || numChannels > 2)
        throw std::invalid_argument("Streaming analyzer supports mono or stereo");
    channels = numChannels;
    StreamingDetectorConfig detectorConfig;
    detectorConfig.sampleRate = sampleRate;
    detector.prepare(detectorConfig);
    HitLevelMeterConfig meterConfig;
    meterConfig.sampleRate = sampleRate;
    meterConfig.historySamples = std::max<std::size_t>(8192, detector.windowSamples() * 4);
    meter.prepare(meterConfig);
    filter.prepare(sampleRate);
}

void StreamingAnalyzer::reset(std::uint64_t epoch) noexcept
{
    detector.reset(epoch);
    meter.reset();
    filter.reset();
}

std::size_t StreamingAnalyzer::process(const float* const* input, float* const* output, std::size_t numSamples,
                                       std::span<OnsetEvent> events,
                                       std::span<HitMeasurement> measurements,
                                       DetectionSource source,
                                       float analysisHighPassHz) noexcept
{
    assert(channels > 0);
    passthrough.process(input, output, channels, numSamples);
    filter.setCutoff(analysisHighPassHz);

    std::size_t eventCount = 0;
    std::size_t measurementCount = 0;
    for (std::size_t offset = 0; offset < numSamples; offset += chunk)
    {
        const auto count = std::min(chunk, numSamples - offset);
        std::array<const float*, 2> raw { input[0] + offset, channels > 1 ? input[1] + offset : nullptr };
        std::array<float*, 2> analysis { filtered[0].data(), filtered[1].data() };
        filter.process(raw.data(), analysis.data(), channels, count);
        std::array<const float*, 2> analysed { filtered[0].data(), filtered[1].data() };
        const auto found = detector.process(analysed.data(), channels, count, events.subspan(eventCount), source);
        measurementCount += meter.process(raw.data(), analysed.data(), channels, count,
                                          events.subspan(eventCount, found), measurements.subspan(measurementCount),
                                          source);
        eventCount += found;
    }
    return measurementCount;
}

} // namespace beat::leveler
