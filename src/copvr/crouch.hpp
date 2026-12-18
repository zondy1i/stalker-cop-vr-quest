#pragma once
#include <algorithm>
#include <cmath>

namespace copvr {
// A fixed native eye height can be almost the user's standing height.
// Measure R3 travel from their own baseline, respecting lower native stances.
inline float crouchEyeTarget(float standing, float nativeCrouched) {
    const float travel = std::min(.50f, .32f * standing);
    return std::min(standing - travel, nativeCrouched);
}

inline float crouchBlend(float dt) {
    return 1.f - std::exp(-7.f * std::max(0.f, dt));
}

// OpenXR adds eyeDelta after the camera update. Estimate neck height with
// the same 10 cm up / 8 cm forward offset as BodyPoseEstimator. Only a
// lower neck overlaps the button crouch. Looking at the belt stays 1:1.
inline float crouchCameraBase(float standing, float interpolated, float eyeDelta,
                              float forwardY, float upY) {
    const float drop = std::max(0.f, standing - interpolated);
    const float nod = std::clamp(.10f * (1.f - upY) - .08f * forwardY, 0.f, .18f);
    return interpolated + std::clamp(-eyeDelta - nod, 0.f, drop);
}
}
