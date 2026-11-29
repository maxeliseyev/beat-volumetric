#pragma once

// The Rust ports of the DSP blocks (rust/beat-leveler-core) behind the
// interface of their C++ originals in src/dsp/, so the plugin, the tests and
// tools/ use either one. Built only with BEAT_LEVELER_RUST
// (docs/decisions/0002-rust-core.md). Each object belongs to one thread at a
// time, like the C++ ones.

#include "dsp/AnalysisFilter.h"
#include "dsp/DetectionSource.h"
#include "dsp/Event.h"
#include "dsp/GainStage.h"
#include "dsp/HitLevelMeter.h"
#include "dsp/LengthMacro.h"
#include "dsp/StreamingDetector.h"
#include "dsp/StreamingLeveler.h"

#include "beat_leveler_ffi.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace beat::leveler::rust
{

static_assert(BEAT_LEVELER_LENGTH_SHORTEST_HOLD_MS == ::beat::leveler::LengthMacro::shortestHoldMs);
static_assert(BEAT_LEVELER_LENGTH_LONGEST_HOLD_MS == ::beat::leveler::LengthMacro::longestHoldMs);
static_assert(std::bit_cast<std::uint32_t>(static_cast<float>(BEAT_LEVELER_LENGTH_DEFAULT))
              == std::bit_cast<std::uint32_t>(::beat::leveler::LengthMacro::defaultLength));

// Events and measurements cross the C ABI in place: the C++ and Rust types
// have one layout, checked here, so no buffer is copied on the audio thread.
static_assert(std::is_trivially_copyable_v<::beat::leveler::OnsetEvent>);
static_assert(std::is_standard_layout_v<::beat::leveler::OnsetEvent>);
static_assert(sizeof(BeatOnsetEvent) == sizeof(::beat::leveler::OnsetEvent));
static_assert(alignof(BeatOnsetEvent) == alignof(::beat::leveler::OnsetEvent));
static_assert(offsetof(BeatOnsetEvent, epoch) == offsetof(::beat::leveler::OnsetEvent, epoch));
static_assert(offsetof(BeatOnsetEvent, id) == offsetof(::beat::leveler::OnsetEvent, id));
static_assert(offsetof(BeatOnsetEvent, onsetSample) == offsetof(::beat::leveler::OnsetEvent, onsetSample));
static_assert(offsetof(BeatOnsetEvent, decisionReadySample)
              == offsetof(::beat::leveler::OnsetEvent, decisionReadySample));
static_assert(offsetof(BeatOnsetEvent, confidence) == offsetof(::beat::leveler::OnsetEvent, confidence));
static_assert(offsetof(BeatOnsetEvent, provenance) == offsetof(::beat::leveler::OnsetEvent, provenance));
static_assert(std::is_trivially_copyable_v<::beat::leveler::HitMeasurement>);
static_assert(std::is_standard_layout_v<::beat::leveler::HitMeasurement>);
static_assert(sizeof(BeatLevelerHitMeasurement) == sizeof(::beat::leveler::HitMeasurement));
static_assert(offsetof(BeatLevelerHitMeasurement, event) == offsetof(::beat::leveler::HitMeasurement, event));
static_assert(offsetof(BeatLevelerHitMeasurement, peak) == offsetof(::beat::leveler::HitMeasurement, peak));
static_assert(offsetof(BeatLevelerHitMeasurement, rms) == offsetof(::beat::leveler::HitMeasurement, rms));
static_assert(offsetof(BeatLevelerHitMeasurement, weightedRms)
              == offsetof(::beat::leveler::HitMeasurement, weightedRms));
static_assert(offsetof(BeatLevelerHitMeasurement, windowSamples)
              == offsetof(::beat::leveler::HitMeasurement, windowSamples));
static_assert(std::is_trivially_copyable_v<::beat::leveler::GainDecision>);
static_assert(std::is_standard_layout_v<::beat::leveler::GainDecision>);
static_assert(sizeof(BeatLevelerGainDecision) == sizeof(::beat::leveler::GainDecision));
static_assert(offsetof(BeatLevelerGainDecision, onsetSample) == offsetof(::beat::leveler::GainDecision, onsetSample));
static_assert(offsetof(BeatLevelerGainDecision, measuredDb) == offsetof(::beat::leveler::GainDecision, measuredDb));
static_assert(offsetof(BeatLevelerGainDecision, gainDb) == offsetof(::beat::leveler::GainDecision, gainDb));
static_assert(offsetof(BeatLevelerGainDecision, targetDb) == offsetof(::beat::leveler::GainDecision, targetDb));
static_assert(BEAT_LEVELER_RELEASE_CURVE_LINEAR == static_cast<unsigned>(::beat::leveler::ReleaseCurve::linear));
static_assert(BEAT_LEVELER_RELEASE_CURVE_CURVED == static_cast<unsigned>(::beat::leveler::ReleaseCurve::curved));
static_assert(BEAT_LEVELER_MODE_BOTH == static_cast<unsigned>(::beat::leveler::LevelingMode::both));
static_assert(BEAT_LEVELER_MODE_CUT_LOUD == static_cast<unsigned>(::beat::leveler::LevelingMode::cutLoud));
static_assert(BEAT_LEVELER_MODE_LIFT_QUIET == static_cast<unsigned>(::beat::leveler::LevelingMode::liftQuiet));
static_assert(BEAT_LEVELER_SOURCE_STEREO == static_cast<unsigned>(::beat::leveler::DetectionSource::stereo));
static_assert(BEAT_LEVELER_SOURCE_MID == static_cast<unsigned>(::beat::leveler::DetectionSource::mid));
static_assert(BEAT_LEVELER_SOURCE_PEAK == static_cast<unsigned>(::beat::leveler::DetectionSource::peak));
static_assert(BEAT_LEVELER_SOURCE_LEFT == static_cast<unsigned>(::beat::leveler::DetectionSource::left));
static_assert(BEAT_LEVELER_SOURCE_RIGHT == static_cast<unsigned>(::beat::leveler::DetectionSource::right));

namespace detail
{

// Only passed to Rust, which reads and writes it as BeatOnsetEvent; C++ never
// reads it through these pointers.
inline BeatOnsetEvent* events(std::span<::beat::leveler::OnsetEvent> events) noexcept
{
    return reinterpret_cast<BeatOnsetEvent*>(events.data());
}

inline const BeatOnsetEvent* events(std::span<const ::beat::leveler::OnsetEvent> events) noexcept
{
    return reinterpret_cast<const BeatOnsetEvent*>(events.data());
}

inline BeatLevelerHitMeasurement* measurements(std::span<::beat::leveler::HitMeasurement> measurements) noexcept
{
    return reinterpret_cast<BeatLevelerHitMeasurement*>(measurements.data());
}

inline BeatLevelerParameters parameters(const ::beat::leveler::LevelerParameters& parameters) noexcept
{
    return { parameters.strength,
             parameters.automaticTarget,
             parameters.targetDbfs,
             parameters.mix,
             parameters.maxBoostDb,
             parameters.maxCutDb,
             parameters.holdMs,
             parameters.releaseMs,
             static_cast<std::uint32_t>(parameters.releaseCurve),
             static_cast<std::uint32_t>(parameters.mode),
             static_cast<std::uint32_t>(parameters.source),
             parameters.analysisHighPassHz };
}

inline void throwFor(std::int32_t status, const char* what)
{
    if (status == BEAT_LEVELER_STATUS_INVALID_ARGUMENT)
        throw std::invalid_argument(what);
    if (status != BEAT_LEVELER_STATUS_OK)
        throw std::length_error(what);
}

template <typename Handle, void (*release)(Handle*)>
struct FreeDsp
{
    void operator()(Handle* handle) const noexcept { release(handle); }
};

template <typename Handle, void (*release)(Handle*)>
using OwnedDsp = std::unique_ptr<Handle, FreeDsp<Handle, release>>;

} // namespace detail

struct LengthMacro
{
    static constexpr float shortestHoldMs = ::beat::leveler::LengthMacro::shortestHoldMs;
    static constexpr float longestHoldMs = ::beat::leveler::LengthMacro::longestHoldMs;
    static constexpr float releaseRatio = ::beat::leveler::LengthMacro::releaseRatio;
    static constexpr float defaultLength = ::beat::leveler::LengthMacro::defaultLength;

    static float holdMs(float length) noexcept { return beat_leveler_length_hold_ms(length); }
    static float releaseMs(float length) noexcept { return beat_leveler_length_release_ms(length); }
};

// Up to two channels; the plugin is mono or stereo.
class GainStage
{
public:
    static constexpr float defaultRampMs = ::beat::leveler::GainStage::defaultRampMs;

    void prepare(double sampleRate, float rampMs = defaultRampMs) noexcept
    {
        beat_leveler_gain_stage_prepare(handle.get(), sampleRate, rampMs);
    }

    void reset(float gainDb) noexcept { beat_leveler_gain_stage_reset(handle.get(), gainDb); }

    void process(float* const* channels, std::size_t channelCount, std::size_t sampleCount, float targetDb) noexcept
    {
        beat_leveler_gain_stage_process(handle.get(), channels, channelCount, sampleCount, targetDb);
    }

    float currentGain() const noexcept { return beat_leveler_gain_stage_current_gain(handle.get()); }

private:
    detail::OwnedDsp<BeatLevelerGainStage, beat_leveler_gain_stage_free> handle { beat_leveler_gain_stage_new() };
};

class AnalysisFilter
{
public:
    static constexpr float maximumHz = ::beat::leveler::AnalysisFilter::maximumHz;
    static constexpr float defaultHz = ::beat::leveler::AnalysisFilter::defaultHz;

    void prepare(double sampleRate) noexcept { beat_leveler_analysis_filter_prepare(handle.get(), sampleRate); }
    void reset() noexcept { beat_leveler_analysis_filter_reset(handle.get()); }
    void setCutoff(float hz) noexcept { beat_leveler_analysis_filter_set_cutoff(handle.get(), hz); }
    float cutoff() const noexcept { return beat_leveler_analysis_filter_cutoff(handle.get()); }
    bool bypassed() const noexcept { return beat_leveler_analysis_filter_bypassed(handle.get()); }

    // input and output may be the same buffers.
    void process(const float* const* input, float* const* output, std::size_t channelCount,
                 std::size_t sampleCount) noexcept
    {
        beat_leveler_analysis_filter_process(handle.get(), input, output, channelCount, sampleCount);
    }

private:
    detail::OwnedDsp<BeatLevelerAnalysisFilter, beat_leveler_analysis_filter_free> handle {
        beat_leveler_analysis_filter_new()
    };
};

// Delays up to BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES (more than 0.17 s at 192 kHz).
class DelayLine
{
public:
    void prepare(std::size_t numChannels, std::size_t maxDelaySamples)
    {
        const auto status = beat_leveler_delay_line_prepare(handle.get(), numChannels, maxDelaySamples);
        if (status == BEAT_LEVELER_STATUS_INVALID_ARGUMENT)
            throw std::invalid_argument("DelayLine supports one or two channels");
        if (status != BEAT_LEVELER_STATUS_OK)
            throw std::length_error("Delay exceeds what the Rust delay line holds");
    }

    void setDelay(std::size_t delaySamples)
    {
        if (beat_leveler_delay_line_set_delay(handle.get(), delaySamples) != BEAT_LEVELER_STATUS_OK)
            throw std::out_of_range("Delay exceeds prepared capacity");
    }

    void reset() noexcept { beat_leveler_delay_line_reset(handle.get()); }
    std::size_t delaySamples() const noexcept { return beat_leveler_delay_line_delay_samples(handle.get()); }
    std::size_t numChannels() const noexcept { return beat_leveler_delay_line_channel_count(handle.get()); }

    void process(const float* const* input, float* const* output, std::size_t numSamples) noexcept
    {
        beat_leveler_delay_line_process(handle.get(), input, output, numSamples);
    }

private:
    detail::OwnedDsp<BeatLevelerDelayLine, beat_leveler_delay_line_free> handle { beat_leveler_delay_line_new() };
};

// Up to an FFT of 4096 (a 21 ms window at 192 kHz), 16 reference frames and
// 128 history frames; beyond that prepare throws std::length_error.
class StreamingDetector
{
public:
    void prepare(const ::beat::leveler::StreamingDetectorConfig& config)
    {
        const BeatLevelerDetectorConfig rustConfig { config.sampleRate,
                                                     config.windowMs,
                                                     config.hopMs,
                                                     config.lowBandHz,
                                                     config.highBandHz,
                                                     config.thresholdMultiplier,
                                                     config.thresholdMeanWeight,
                                                     config.minimumFlux,
                                                     config.refractoryMs,
                                                     config.referenceMs,
                                                     config.thresholdHistoryFrames,
                                                     config.maxEventsPerBlock };
        detail::throwFor(beat_leveler_detector_prepare(handle.get(), &rustConfig),
                         "Invalid streaming detector configuration");
    }

    void reset(std::uint64_t newEpoch = 0) noexcept { beat_leveler_detector_reset(handle.get(), newEpoch); }

    std::size_t process(const float* const* input,
                        std::size_t numChannels,
                        std::size_t numSamples,
                        std::span<::beat::leveler::OnsetEvent> events,
                        ::beat::leveler::DetectionSource source = ::beat::leveler::DetectionSource::stereo) noexcept
    {
        return beat_leveler_detector_process(handle.get(), input, numChannels, numSamples, detail::events(events),
                                             events.size(), static_cast<std::uint32_t>(source));
    }

    std::size_t windowSamples() const noexcept { return beat_leveler_detector_window_samples(handle.get()); }
    std::size_t hopSamples() const noexcept { return beat_leveler_detector_hop_samples(handle.get()); }
    std::uint64_t droppedEvents() const noexcept { return beat_leveler_detector_dropped_events(handle.get()); }
    float lastFlux() const noexcept { return beat_leveler_detector_last_flux(handle.get()); }

private:
    detail::OwnedDsp<BeatLevelerDetector, beat_leveler_detector_free> handle { beat_leveler_detector_new() };
};

// Up to 16 384 samples of history and 64 waiting events; beyond that prepare
// throws std::length_error.
class HitLevelMeter
{
public:
    void prepare(const ::beat::leveler::HitLevelMeterConfig& config)
    {
        const BeatLevelerMeterConfig rustConfig { config.sampleRate, config.windowMs, config.historySamples,
                                                  config.maxPendingEvents };
        detail::throwFor(beat_leveler_meter_prepare(handle.get(), &rustConfig), "Invalid hit level meter configuration");
    }

    void reset() noexcept { beat_leveler_meter_reset(handle.get()); }

    // weighted may be nullptr: then weightedRms equals rms.
    std::size_t process(const float* const* input,
                        const float* const* weighted,
                        std::size_t numChannels,
                        std::size_t numSamples,
                        std::span<const ::beat::leveler::OnsetEvent> newEvents,
                        std::span<::beat::leveler::HitMeasurement> measurements,
                        ::beat::leveler::DetectionSource source = ::beat::leveler::DetectionSource::stereo) noexcept
    {
        return beat_leveler_meter_process(handle.get(), input, weighted, numChannels, numSamples,
                                          detail::events(newEvents), newEvents.size(),
                                          detail::measurements(measurements),
                                          measurements.size(), static_cast<std::uint32_t>(source));
    }

    std::size_t windowSamples() const noexcept { return beat_leveler_meter_window_samples(handle.get()); }
    std::uint64_t droppedEvents() const noexcept { return beat_leveler_meter_dropped_events(handle.get()); }

private:
    detail::OwnedDsp<BeatLevelerMeter, beat_leveler_meter_free> handle { beat_leveler_meter_new() };
};

// The filter, detector and meter on the input timeline; the audio passes through.
class StreamingAnalyzer
{
public:
    void prepare(double sampleRate, std::size_t numChannels)
    {
        detail::throwFor(beat_leveler_analyzer_prepare(handle.get(), sampleRate, numChannels),
                         "Streaming analyzer supports mono or stereo");
    }

    void reset(std::uint64_t epoch = 0) noexcept { beat_leveler_analyzer_reset(handle.get(), epoch); }

    std::size_t process(const float* const* input, float* const* output, std::size_t numSamples,
                        std::span<::beat::leveler::OnsetEvent> events,
                        std::span<::beat::leveler::HitMeasurement> measurements,
                        ::beat::leveler::DetectionSource source = ::beat::leveler::DetectionSource::stereo,
                        float analysisHighPassHz = ::beat::leveler::AnalysisFilter::defaultHz) noexcept
    {
        return beat_leveler_analyzer_process(handle.get(), input, output, numSamples, detail::events(events),
                                             events.size(), detail::measurements(measurements),
                                             measurements.size(), static_cast<std::uint32_t>(source),
                                             analysisHighPassHz);
    }

private:
    detail::OwnedDsp<BeatLevelerAnalyzer, beat_leveler_analyzer_free> handle { beat_leveler_analyzer_new() };
};

// The whole leveler: analyzer, 56 ms lookahead and gain schedule.
class StreamingLeveler
{
public:
    void prepare(double sampleRate, std::size_t numChannels)
    {
        detail::throwFor(beat_leveler_streaming_leveler_prepare(handle.get(), sampleRate, numChannels),
                         "Streaming leveler supports 8-192 kHz mono or stereo");
    }

    void reset(std::uint64_t epoch = 0) noexcept { beat_leveler_streaming_leveler_reset(handle.get(), epoch); }

    std::size_t process(const float* const* input,
                        float* const* output,
                        std::size_t numSamples,
                        const ::beat::leveler::LevelerParameters& parameters,
                        std::span<::beat::leveler::OnsetEvent> events,
                        std::span<::beat::leveler::HitMeasurement> measurements,
                        std::span<float> appliedGain = {}) noexcept
    {
        const auto rustParameters = detail::parameters(parameters);
        return beat_leveler_streaming_leveler_process(handle.get(), input, output, numSamples, &rustParameters,
                                                      detail::events(events), events.size(),
                                                      detail::measurements(measurements), measurements.size(),
                                                      appliedGain.data(), appliedGain.size());
    }

    std::size_t latencySamples() const noexcept
    {
        return beat_leveler_streaming_leveler_latency_samples(handle.get());
    }
    float lastGainDb() const noexcept { return beat_leveler_streaming_leveler_last_gain_db(handle.get()); }
    std::uint64_t lateEvents() const noexcept { return beat_leveler_streaming_leveler_late_events(handle.get()); }
    std::uint64_t droppedSchedules() const noexcept
    {
        return beat_leveler_streaming_leveler_dropped_schedules(handle.get());
    }

    // Valid until the next process or reset.
    std::span<const ::beat::leveler::GainDecision> decisions() const noexcept
    {
        std::size_t count = 0;
        const auto* first = beat_leveler_streaming_leveler_decisions(handle.get(), &count);
        return { reinterpret_cast<const ::beat::leveler::GainDecision*>(first), count };
    }

private:
    detail::OwnedDsp<BeatLevelerStreamingLeveler, beat_leveler_streaming_leveler_free> handle {
        beat_leveler_streaming_leveler_new()
    };
};

} // namespace beat::leveler::rust
