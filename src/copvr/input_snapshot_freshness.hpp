#pragma once
#include <cstdint>
namespace copvr {
// Rendering and the next simulation consume a coherent per-frame pose/action
// snapshot. A slow eye render is not a tracking-loss event. Keep the 100 ms
// idle deadline, with a bounded exception for the current/just completed frame.
inline bool inputSnapshotFresh(std::uint64_t now, std::uint64_t sample,
    bool currentFrame, std::uint64_t completedSample, std::uint64_t completedAt)
{
    if (!sample || now < sample || now - sample > 1000u) return false;
    if (now - sample <= 100u || currentFrame) return true;
    return completedSample == sample && completedAt >= sample && now >= completedAt && now - completedAt <= 100u;
}
}
