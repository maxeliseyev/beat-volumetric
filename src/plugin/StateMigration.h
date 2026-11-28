#pragma once

#include <cmath>

// State written before 0.12.0 has no "timing" parameter: Hold and Release were
// the only timing controls. If such a session moved them off their defaults,
// it opens in Custom so it sounds as it did; otherwise it opens on Length.
namespace state_migration
{

inline constexpr float legacyHoldDefaultMs = 120.0f;
inline constexpr float legacyReleaseDefaultMs = 8.0f;

inline bool opensInCustomTiming(bool hasTiming, bool hasHold, float holdMs, bool hasRelease, float releaseMs) noexcept
{
    if (hasTiming)
        return false;
    const auto moved = [](bool present, float value, float fallback)
    {
        return present && std::isfinite(value) && std::fabs(value - fallback) > 0.5f;
    };
    return moved(hasHold, holdMs, legacyHoldDefaultMs) || moved(hasRelease, releaseMs, legacyReleaseDefaultMs);
}

} // namespace state_migration
