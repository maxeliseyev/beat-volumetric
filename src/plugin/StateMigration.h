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

// "detect_source" (Stereo / Mid / Peak, before 0.15.0) is retired and split into
// "channel_mode" (Stereo / Mono) and "detect_peak" (off / on). Mid becomes Mono.
struct ChannelSettings
{
    float channelMode = 0.0f;
    float detectPeak = 0.0f;
};

inline ChannelSettings fromDetectSource(float choice) noexcept
{
    if (!std::isfinite(choice))
        return {};
    if (choice > 1.5f)
        return { 0.0f, 1.0f };
    if (choice > 0.5f)
        return { 1.0f, 0.0f };
    return {};
}

} // namespace state_migration
