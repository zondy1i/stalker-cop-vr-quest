#pragma once
#include <cmath>

namespace copvr {
// CPHElement divides angular velocity by this scale once per physics step.
// Unlike the default absolute torque (-0.05 * omega), this cannot reverse
// spin or add energy to a light tin with a very small inertia tensor.
inline float discardedPropAngularScale(float stepSeconds) {
    if(!std::isfinite(stepSeconds)||stepSeconds<=0.f)return 1.f;
    return std::exp(4.f*stepSeconds);
}
}
