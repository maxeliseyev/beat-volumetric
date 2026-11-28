#pragma once

#include <array>
#include <cstddef>

namespace beat::leveler
{

// Second-order Butterworth high-pass for the analysis path only: the detector
// and the level meter hear the filtered signal, the output audio never does.
// A cutoff below 1 Hz bypasses the filter. Changing the cutoff recomputes the
// coefficients without allocation; the state carries over.
class AnalysisFilter
{
public:
    static constexpr float maximumHz = 500.0f;
    static constexpr float defaultHz = 20.0f;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void setCutoff(float hz) noexcept;
    float cutoff() const noexcept { return cutoffHz; }
    bool bypassed() const noexcept { return bypass; }

    // input and output may be the same buffers.
    void process(const float* const* input, float* const* output, std::size_t channelCount,
                 std::size_t sampleCount) noexcept;

private:
    void update() noexcept;

    double rate = 48000.0;
    float cutoffHz = defaultHz;
    bool bypass = false;
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    std::array<double, 2> z1 {};
    std::array<double, 2> z2 {};
};

} // namespace beat::leveler
