#pragma once

// The Rust ports of the DSP leaf blocks (rust/beat-leveler-core) behind the
// interface of their C++ originals in src/dsp/, so the plugin and the tests
// use either one. Built only with BEAT_LEVELER_RUST
// (docs/decisions/0002-rust-core.md). Each object belongs to one thread at a
// time, like the C++ ones.

#include "dsp/AnalysisFilter.h"
#include "dsp/GainStage.h"
#include "dsp/LengthMacro.h"

#include "beat_leveler_ffi.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace beat::leveler::rust
{

static_assert(BEAT_LEVELER_LENGTH_SHORTEST_HOLD_MS == ::beat::leveler::LengthMacro::shortestHoldMs);
static_assert(BEAT_LEVELER_LENGTH_LONGEST_HOLD_MS == ::beat::leveler::LengthMacro::longestHoldMs);
static_assert(static_cast<float>(BEAT_LEVELER_LENGTH_DEFAULT) == ::beat::leveler::LengthMacro::defaultLength);

namespace detail
{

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

} // namespace beat::leveler::rust
