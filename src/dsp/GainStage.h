#pragma once

#include <cstddef>

namespace beat::leveler
{

// A trim in dB for the whole signal, one scalar on every channel. A new target
// glides in linearly over a fixed ramp so a moved knob does not click. The ramp
// is counted in samples, so the result does not depend on the host block size.
class GainStage
{
public:
    static constexpr float defaultRampMs = 20.0f;

    void prepare(double sampleRate, float rampMs = defaultRampMs) noexcept;
    // Jump to a gain without a ramp, for prepare, reset and transport breaks.
    void reset(float gainDb) noexcept;
    void process(float* const* channels, std::size_t channelCount, std::size_t sampleCount,
                 float targetDb) noexcept;

    float currentGain() const noexcept { return current; }

private:
    static float toGain(float decibels) noexcept;

    std::size_t rampSamples = 1;
    float targetDb = 0.0f;
    float target = 1.0f;
    float current = 1.0f;
    float step = 0.0f;
    std::size_t remaining = 0;
};

} // namespace beat::leveler
