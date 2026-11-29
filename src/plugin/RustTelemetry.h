#pragma once

// The Rust telemetry (rust/beat-leveler-core) behind the interface of the C++
// classes in LevelTap.h, HitTelemetry.h and HitScope.h, so the processor, the
// editor and the tests use either one. The types the editor sees (Reading,
// HitTelemetrySample, HitScope::Frame) stay the C++ ones; this adapter
// converts at the boundary. Built only with BEAT_LEVELER_RUST
// (docs/decisions/0002-rust-core.md).

#include "HitScope.h"
#include "HitTelemetry.h"
#include "LevelTap.h"

#include "beat_leveler_ffi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace beat::leveler::rust
{

static_assert(BEAT_LEVELER_LEVEL_TAP_CHANNELS == ::LevelTap::maximumChannels);
static_assert(BEAT_LEVELER_SCOPE_COLUMNS == ::HitScope::columns);
static_assert(BEAT_LEVELER_SCOPE_BARS == ::HitScope::bars);

namespace detail
{

template <typename Handle, void (*release)(Handle*)>
struct Free
{
    void operator()(Handle* handle) const noexcept { release(handle); }
};

template <typename Handle, void (*release)(Handle*)>
using Owned = std::unique_ptr<Handle, Free<Handle, release>>;

} // namespace detail

// Any thread may call any method.
class LevelTap
{
public:
    static constexpr std::size_t maximumChannels = ::LevelTap::maximumChannels;
    using Reading = ::LevelTap::Reading;

    void reset() noexcept { beat_leveler_level_tap_reset(handle.get()); }

    void note(const float* const* channelData, std::size_t channelCount, std::size_t sampleCount) noexcept
    {
        beat_leveler_level_tap_note(handle.get(), channelData, channelCount, sampleCount);
    }

    Reading take() noexcept
    {
        const auto taken = beat_leveler_level_tap_take(handle.get());
        Reading reading;
        for (std::size_t channel = 0; channel < maximumChannels; ++channel)
        {
            reading.peak[channel] = taken.peak[channel];
            reading.rms[channel] = taken.rms[channel];
        }
        reading.channels = taken.channels;
        reading.fresh = taken.fresh;
        return reading;
    }

private:
    detail::Owned<BeatLevelerLevelTap, beat_leveler_level_tap_free> handle { beat_leveler_level_tap_new() };
};

// Any thread may call any method.
class HitTelemetry
{
public:
    void clear() noexcept { beat_leveler_hit_telemetry_clear(handle.get()); }

    void push(std::int64_t onsetSample, float measuredDb, float gainDb, float targetDb) noexcept
    {
        beat_leveler_hit_telemetry_push(handle.get(), onsetSample, measuredDb, gainDb, targetDb);
    }

    std::size_t copy(HitTelemetrySample* destination, std::size_t capacity) const noexcept
    {
        if (destination == nullptr)
            return 0;
        std::array<BeatLevelerHitSample, BEAT_LEVELER_HIT_TELEMETRY_SLOTS> copied {};
        const auto count = beat_leveler_hit_telemetry_copy(handle.get(), copied.data(),
                                                           capacity < copied.size() ? capacity : copied.size());
        for (std::size_t index = 0; index < count; ++index)
            destination[index] = { copied[index].onsetSample, copied[index].measuredDb, copied[index].gainDb,
                                   copied[index].targetDb };
        return count;
    }

private:
    detail::Owned<BeatLevelerHitTelemetry, beat_leveler_hit_telemetry_free> handle {
        beat_leveler_hit_telemetry_new()
    };
};

// prepare, reset, noteDry and noteWet are the writer side, copyFrame the
// reader side; each side on one thread at a time, both sides at once.
class HitScope
{
public:
    static constexpr std::size_t columns = ::HitScope::columns;
    static constexpr int bars = ::HitScope::bars;
    using Column = ::HitScope::Column;
    using GainColumn = ::HitScope::GainColumn;
    using Lanes = ::HitScope::Lanes;
    using Clock = ::HitScope::Clock;
    using Frame = ::HitScope::Frame;

    // The latency is at most BEAT_LEVELER_SCOPE_MAX_LATENCY samples (more
    // than a second at 192 kHz); beyond that the scope stays empty.
    void prepare(double sampleRate, std::size_t latencySamples) noexcept
    {
        beat_leveler_scope_prepare(handle.get(), sampleRate, latencySamples);
    }

    void reset() noexcept { beat_leveler_scope_reset(handle.get()); }

    void noteDry(const float* left, const float* right, std::size_t numSamples, std::int64_t inputSampleStart) noexcept
    {
        beat_leveler_scope_note_dry(handle.get(), left, right, numSamples, inputSampleStart);
    }

    void noteWet(const float* left,
                 const float* right,
                 std::size_t numSamples,
                 std::int64_t outputSampleStart,
                 const Clock& clock,
                 const float* gains = nullptr,
                 Lanes lanes = Lanes::mix) noexcept
    {
        const BeatLevelerScopeClock rustClock { clock.musical, clock.playing, clock.ppq, clock.bpm,
                                                clock.quartersPerBar };
        beat_leveler_scope_note_wet(handle.get(), left, right, numSamples, outputSampleStart, &rustClock, gains,
                                    lanesFor(lanes));
    }

    // Editor side; one reader at a time.
    bool copyFrame(Frame& destination) noexcept
    {
        if (!beat_leveler_scope_copy_frame(handle.get(), copied.get()))
            return false;
        for (std::size_t channel = 0; channel < 2; ++channel)
        {
            for (std::size_t column = 0; column < columns; ++column)
            {
                const auto& input = copied->input[channel][column];
                const auto& output = copied->output[channel][column];
                destination.input[channel][column] = { input.minimum, input.maximum, input.touched };
                destination.output[channel][column] = { output.minimum, output.maximum, output.touched };
            }
        }
        for (std::size_t column = 0; column < columns; ++column)
        {
            const auto& gain = copied->gain[column];
            destination.gain[column] = { gain.lowestDb, gain.highestDb, gain.touched };
        }
        destination.writeColumn = copied->writeColumn;
        destination.musical = copied->musical;
        destination.hasSignal = copied->hasSignal;
        destination.stereo = copied->stereo;
        destination.spanSeconds = copied->spanSeconds;
        return true;
    }

private:
    static std::uint32_t lanesFor(Lanes lanes) noexcept
    {
        switch (lanes)
        {
            case Lanes::left:
                return BEAT_LEVELER_SCOPE_LANES_LEFT;
            case Lanes::right:
                return BEAT_LEVELER_SCOPE_LANES_RIGHT;
            case Lanes::stereo:
                return BEAT_LEVELER_SCOPE_LANES_STEREO;
            case Lanes::mix:
                break;
        }
        return BEAT_LEVELER_SCOPE_LANES_MIX;
    }

    detail::Owned<BeatLevelerScope, beat_leveler_scope_free> handle { beat_leveler_scope_new() };
    // Reader side: where Rust copies the frame before it is converted.
    std::unique_ptr<BeatLevelerScopeFrame> copied = std::make_unique<BeatLevelerScopeFrame>();
};

} // namespace beat::leveler::rust
