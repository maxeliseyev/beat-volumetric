#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

// Peak and RMS of up to two channels for the editor meters. The audio thread
// accumulates into atomics without allocation or locks; the editor takes the
// values and resets them. A reading that races a block may split that block
// between two frames, which changes a picture and never the audio.
class LevelTap
{
public:
    static constexpr std::size_t maximumChannels = 2;

    struct Reading
    {
        std::array<float, maximumChannels> peak {};
        std::array<float, maximumChannels> rms {};
        std::size_t channels = 0;
        bool fresh = false;
    };

    void reset() noexcept
    {
        for (std::size_t channel = 0; channel < maximumChannels; ++channel)
        {
            peaks[channel].store(0.0f, std::memory_order_relaxed);
            energies[channel].store(0.0, std::memory_order_relaxed);
        }
        samples.store(0, std::memory_order_relaxed);
    }

    void note(const float* const* channelData, std::size_t channelCount, std::size_t sampleCount) noexcept
    {
        const auto used = std::min(channelCount, maximumChannels);
        if (used == 0 || sampleCount == 0)
            return;
        for (std::size_t channel = 0; channel < used; ++channel)
        {
            const auto* data = channelData[channel];
            float peak = 0.0f;
            double energy = 0.0;
            for (std::size_t index = 0; index < sampleCount; ++index)
            {
                const auto value = data[index];
                const auto magnitude = std::fabs(value);
                if (magnitude > peak)
                    peak = magnitude;
                energy += static_cast<double>(value) * static_cast<double>(value);
            }
            raiseTo(peaks[channel], peak);
            addTo(energies[channel], energy);
        }
        channelsSeen.store(used, std::memory_order_relaxed);
        samples.fetch_add(static_cast<std::uint64_t>(sampleCount), std::memory_order_relaxed);
    }

    Reading take() noexcept
    {
        Reading reading;
        const auto count = samples.exchange(0, std::memory_order_relaxed);
        reading.channels = channelsSeen.load(std::memory_order_relaxed);
        reading.fresh = count > 0;
        for (std::size_t channel = 0; channel < maximumChannels; ++channel)
        {
            reading.peak[channel] = peaks[channel].exchange(0.0f, std::memory_order_relaxed);
            const auto energy = energies[channel].exchange(0.0, std::memory_order_relaxed);
            reading.rms[channel] = count > 0
                                       ? static_cast<float>(std::sqrt(std::max(0.0, energy) / static_cast<double>(count)))
                                       : 0.0f;
        }
        return reading;
    }

private:
    static void raiseTo(std::atomic<float>& target, float value) noexcept
    {
        auto current = target.load(std::memory_order_relaxed);
        while (value > current && !target.compare_exchange_weak(current, value, std::memory_order_relaxed))
        {
        }
    }

    static void addTo(std::atomic<double>& target, double value) noexcept
    {
        auto current = target.load(std::memory_order_relaxed);
        while (!target.compare_exchange_weak(current, current + value, std::memory_order_relaxed))
        {
        }
    }

    std::array<std::atomic<float>, maximumChannels> peaks {};
    std::array<std::atomic<double>, maximumChannels> energies {};
    std::atomic<std::uint64_t> samples { 0 };
    std::atomic<std::size_t> channelsSeen { 0 };
};
