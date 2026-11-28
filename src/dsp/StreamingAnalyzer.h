#pragma once

#include "AnalysisFilter.h"
#include "DetectionSource.h"
#include "HitLevelMeter.h"
#include "PassthroughProcessor.h"
#include "StreamingDetector.h"

#include <array>
#include <span>

namespace beat::leveler
{

class StreamingAnalyzer
{
public:
    void prepare(double sampleRate, std::size_t numChannels);
    void reset(std::uint64_t epoch = 0) noexcept;
    std::size_t process(const float* const* input, float* const* output, std::size_t numSamples,
                        std::span<OnsetEvent> events, std::span<HitMeasurement> measurements,
                        DetectionSource source = DetectionSource::stereo,
                        float analysisHighPassHz = AnalysisFilter::defaultHz) noexcept;

private:
    std::size_t channels = 0;
    PassthroughProcessor passthrough;
    StreamingDetector detector;
    HitLevelMeter meter;
    AnalysisFilter filter;
    // The analysis signal is built in fixed chunks so any host block size works
    // without allocation in process().
    static constexpr std::size_t chunk = 256;
    std::array<std::array<float, chunk>, 2> filtered {};
};

} // namespace beat::leveler
