#pragma once
#include <cmath>
#include <functional>
#include <limits>

namespace copvr {
// std::sort requires a strict weak ordering. Shader equivalence is not an
// ordering relation, and >= returns true in both directions for equal SSA.
inline bool renderPassBefore(float leftSsa, const void* leftPass, float rightSsa, const void* rightPass)
{
    if (std::isnan(leftSsa)) leftSsa = -std::numeric_limits<float>::infinity();
    if (std::isnan(rightSsa)) rightSsa = -std::numeric_limits<float>::infinity();
    if (leftSsa != rightSsa) return leftSsa > rightSsa;
    return std::less<const void*>{}(leftPass, rightPass);
}
}
