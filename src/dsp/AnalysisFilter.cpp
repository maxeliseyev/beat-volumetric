#include "dsp/AnalysisFilter.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace beat::leveler
{

void AnalysisFilter::prepare(double sampleRate) noexcept
{
    rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    update();
    reset();
}

void AnalysisFilter::reset() noexcept
{
    z1.fill(0.0);
    z2.fill(0.0);
}

void AnalysisFilter::setCutoff(float hz) noexcept
{
    const auto next = std::isfinite(hz) ? std::clamp(hz, 0.0f, maximumHz) : defaultHz;
    if (next == cutoffHz)
        return;
    cutoffHz = next;
    update();
}

void AnalysisFilter::update() noexcept
{
    bypass = cutoffHz < 1.0f;
    if (bypass)
        return;
    // RBJ high-pass with Q = 1/sqrt(2): maximally flat Butterworth.
    const auto omega = 2.0 * std::numbers::pi * static_cast<double>(cutoffHz) / rate;
    const auto cosine = std::cos(omega);
    const auto alpha = std::sin(omega) / std::numbers::sqrt2;
    const auto a0 = 1.0 + alpha;
    b0 = (1.0 + cosine) * 0.5 / a0;
    b1 = -(1.0 + cosine) / a0;
    b2 = b0;
    a1 = -2.0 * cosine / a0;
    a2 = (1.0 - alpha) / a0;
}

void AnalysisFilter::process(const float* const* input, float* const* output, std::size_t channelCount,
                             std::size_t sampleCount) noexcept
{
    const auto used = std::min<std::size_t>(channelCount, 2);
    for (std::size_t channel = 0; channel < used; ++channel)
    {
        const auto* source = input[channel];
        auto* destination = output[channel];
        if (bypass)
        {
            if (source != destination)
                std::copy_n(source, sampleCount, destination);
            continue;
        }
        auto s1 = z1[channel];
        auto s2 = z2[channel];
        for (std::size_t index = 0; index < sampleCount; ++index)
        {
            const auto x = static_cast<double>(source[index]);
            const auto y = b0 * x + s1;
            s1 = b1 * x - a1 * y + s2;
            s2 = b2 * x - a2 * y;
            destination[index] = static_cast<float>(y);
        }
        z1[channel] = s1;
        z2[channel] = s2;
    }
}

} // namespace beat::leveler
