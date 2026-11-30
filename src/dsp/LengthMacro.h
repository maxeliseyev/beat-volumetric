#pragma once

#include <algorithm>
#include <cmath>

namespace beat::leveler
{

// One Length control in place of separate Hold and Release. Length 0 keeps
// the corrected level on the attack only (30 ms), 1 on the whole hit and its
// early tail (300 ms). Hold is spread logarithmically so each step of the
// knob is heard about as much as the next; Release follows at half of Hold,
// so a tail still loud at the end of Hold glides back instead of jumping up.
// The default 0.602 gives 120 ms Hold and 60 ms Release.
struct LengthMacro
{
    static constexpr float shortestHoldMs = 30.0f;
    static constexpr float longestHoldMs = 300.0f;
    static constexpr float releaseRatio = 0.5f;
    static constexpr float defaultLength = 0.60206f;

    static float holdMs(float length) noexcept
    {
        const auto amount = std::isfinite(length) ? std::clamp(length, 0.0f, 1.0f) : defaultLength;
        return shortestHoldMs * std::pow(longestHoldMs / shortestHoldMs, amount);
    }

    static float releaseMs(float length) noexcept
    {
        return holdMs(length) * releaseRatio;
    }
};

} // namespace beat::leveler
