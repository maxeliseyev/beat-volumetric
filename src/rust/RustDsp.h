#pragma once

// The Rust ports of the DSP leaf blocks (rust/beat-leveler-core) behind the
// interface of their C++ originals in src/dsp/, so the plugin and the tests
// use either one. Built only with BEAT_LEVELER_RUST
// (docs/decisions/0002-rust-core.md). Each object belongs to one thread at a
// time, like the C++ ones.

#include "dsp/AnalysisFilter.h"
#include "dsp/DetectionSource.h"
#include "dsp/Event.h"
#include "dsp/GainStage.h"
#include "dsp/HitLevelMeter.h"
#include "dsp/LengthMacro.h"
#include "dsp/StreamingDetector.h"

#include "beat_leveler_ffi.h"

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
static_assert(static_cast<float>(BEAT_LEVELER_LENGTH_DEFAULT) == ::beat::leveler::LengthMacro::defaultLength);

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
                                          reinterpret_cast<BeatLevelerHitMeasurement*>(measurements.data()),
                                          measurements.size(), static_cast<std::uint32_t>(source));
    }

    std::size_t windowSamples() const noexcept { return beat_leveler_meter_window_samples(handle.get()); }
    std::uint64_t droppedEvents() const noexcept { return beat_leveler_meter_dropped_events(handle.get()); }

private:
    detail::OwnedDsp<BeatLevelerMeter, beat_leveler_meter_free> handle { beat_leveler_meter_new() };
};

} // namespace beat::leveler::rust
