#pragma once

#include "DelayLine.h"
#include "DetectionSource.h"
#include "StreamingAnalyzer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace beat::leveler
{

enum class ReleaseCurve
{
    linear,
    // Raised-cosine knee: eases out of the plateau and into unity.
    curved
};

enum class LevelingMode
{
    both,
    // Only hits above the target are turned down.
    cutLoud,
    // Only hits below the target are turned up.
    liftQuiet
};

struct LevelerParameters
{
    float strength = 0.5f;
    bool automaticTarget = true;
    float targetDbfs = -12.0f;
    float mix = 1.0f;
    float maxBoostDb = 6.0f;
    float maxCutDb = 12.0f;
    // How long the hit keeps its coefficient after the onset. This is the
    // hold plateau, not the meter's 30 ms measurement horizon.
    float holdMs = 120.0f;
    // Length of the return to unity after the hold, and its shape.
    float releaseMs = 60.0f;
    ReleaseCurve releaseCurve = ReleaseCurve::curved;
    LevelingMode mode = LevelingMode::both;
    DetectionSource source = DetectionSource::stereo;
    // High-pass on what the detector and meter hear, 0-500 Hz (below 1 Hz: off).
    float analysisHighPassHz = 20.0f;
};

struct GainDecision
{
    std::int64_t onsetSample = -1;
    float measuredDb = -240.0f;
    float gainDb = 0.0f;
    float targetDb = -240.0f;
};

// Causal beat leveler with a fixed lookahead. Detection and measurement happen
// on the input timeline; the delay line keeps the corresponding attack in the
// future long enough for its gain decision to be scheduled.
class StreamingLeveler
{
public:
    void prepare(double sampleRate, std::size_t numChannels);
    void reset(std::uint64_t epoch = 0) noexcept;

    std::size_t process(const float* const* input,
                        float* const* output,
                        std::size_t numSamples,
                        const LevelerParameters& parameters,
                        std::span<OnsetEvent> events,
                        std::span<HitMeasurement> measurements,
                        std::span<float> appliedGain = {}) noexcept;

    std::size_t latencySamples() const noexcept { return latency; }
    float lastGainDb() const noexcept { return lastGainDbValue; }
    std::uint64_t lateEvents() const noexcept { return late; }
    std::uint64_t droppedSchedules() const noexcept { return dropped; }
    std::span<const GainDecision> decisions() const noexcept
    {
        return { gainDecisions.data(), gainDecisionCount };
    }

private:
    struct ScheduledGain
    {
        std::int64_t start = 0;
        std::int64_t onset = 0;
        std::int64_t holdEnd = 0;
        std::int64_t end = 0;
        float gain = 1.0f;
        ReleaseCurve curve = ReleaseCurve::linear;
        bool active = false;
    };

    static float toDb(float amplitude) noexcept;
    static float toLinear(float decibels) noexcept;

    void schedule(const HitMeasurement& measurement, const LevelerParameters& parameters) noexcept;
    float automaticTarget() noexcept;
    // The gain of `item` at `sourceSample` when, without it, the gain would be
    // `beneath`: the attack ramps from there and the release returns to it.
    static float envelope(const ScheduledGain& item, std::int64_t sourceSample, float beneath) noexcept;
    float gainAt(std::int64_t sourceSample) noexcept;
    std::size_t findScheduleSlot() noexcept;

    std::size_t channels = 0;
    double rate = 48000.0;
    std::size_t latency = 0;
    std::size_t attackSamples = 0;
    std::int64_t processedSamples = 0;
    StreamingAnalyzer analyzer;
    DelayLine delayLine;
    std::array<ScheduledGain, 64> scheduled {};
    std::array<float, 31> targetHistory {};
    std::array<float, 31> targetScratch {};
    std::size_t targetCount = 0;
    std::size_t targetWrite = 0;
    float lastGainDbValue = 0.0f;
    std::array<GainDecision, 32> gainDecisions {};
    std::size_t gainDecisionCount = 0;
    std::uint64_t late = 0;
    std::uint64_t dropped = 0;
};

} // namespace beat::leveler
