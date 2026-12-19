#pragma once
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace Spatial
{
// Call only for a non-empty mask. Iterating live bits from low to high
// preserves the octant order used by O_ONLYFIRST and nearest-hit ties.
inline unsigned firstBit(unsigned mask) noexcept
{
#if defined(__clang__) || defined(__GNUC__)
    return static_cast<unsigned>(__builtin_ctz(mask));
#elif defined(_MSC_VER)
    unsigned long index;
    _BitScanForward(&index, mask);
    return static_cast<unsigned>(index);
#else
    unsigned index = 0;
    while ((mask & 1u) == 0) { mask >>= 1; ++index; }
    return index;
#endif
}
}
