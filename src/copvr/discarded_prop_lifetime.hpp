#pragma once
#include <cstdint>

namespace copvr {
constexpr std::uint32_t discardedPropLifetimeMs=20000;
constexpr std::uint32_t discardedCapLifetimeMs=12000;
// Device time is a wrapping 32-bit millisecond clock. All prop lifetimes are
// much shorter than half its range, so expiry remains valid across wraparound.
inline bool discardedPropExpired(std::uint32_t now,std::uint32_t until) {
    return static_cast<std::int32_t>(now-until)>=0;
}
}
