#include "dsp/GainStage.h"

#include <algorithm>
#include <cmath>

namespace beat::leveler
{

void GainStage::prepare(double sampleRate, float rampMs) noexcept
{
    const auto rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    rampSamples = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(rate * std::max(0.0f, rampMs) / 1000.0)));
    reset(targetDb);
}

void GainStage::reset(float gainDb) noexcept
{
    targetDb = gainDb;
    target = toGain(gainDb);
    current = target;
    step = 0.0f;
    remaining = 0;
}

float GainStage::toGain(float decibels) noexcept
{
    if (!std::isfinite(decibels))
        return 1.0f;
    return std::pow(10.0f, std::clamp(decibels, -96.0f, 48.0f) / 20.0f);
}

void GainStage::process(float* const* channels, std::size_t channelCount, std::size_t sampleCount,
                        float nextDb) noexcept
{
    if (nextDb != targetDb)
    {
        targetDb = nextDb;
        target = toGain(nextDb);
        remaining = rampSamples;
        step = (target - current) / static_cast<float>(rampSamples);
    }

    if (remaining == 0 && current == 1.0f)
        return;

    for (std::size_t index = 0; index < sampleCount; ++index)
    {
        if (remaining > 0)
        {
            --remaining;
            current = remaining == 0 ? target : current + step;
        }
        for (std::size_t channel = 0; channel < channelCount; ++channel)
            channels[channel][index] *= current;
    }
}

} // namespace beat::leveler
