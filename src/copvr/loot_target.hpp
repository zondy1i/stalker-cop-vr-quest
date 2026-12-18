#pragma once
#include <algorithm>
#include <cmath>
#include <limits>

namespace copvr::loot {
inline constexpr float range=4.f;
inline constexpr float miss=std::numeric_limits<float>::max();

// Lower is better. Measure pointing error as a slope, so the same gesture
// works near and far. Distance is a tie-breaker, not the primary signal.
inline float score(float distance,float along,float lateral,float radius,
                   bool direct,bool previous,bool closing) {
    if(!std::isfinite(distance) || !std::isfinite(along) || !std::isfinite(lateral) ||
        !std::isfinite(radius) || distance>range || distance<.12f || along<=0.f) return miss;
    const float error=lateral/along;
    const float size=std::min(.12f,std::clamp(radius,0.f,.18f)/along);
    // Keep an existing highlight through small tremors. Lock it only during
    // the squeeze, and only while it is still visible and close to the ray.
    if(previous && closing && error<.32f+size) return -2.f;
    if(direct) return -1.f;
    if(error>(previous?.34f:.245f)+size) return miss;
    return error-.35f*std::min(size,error)+.003f*distance-(previous?.025f:0.f);
}
}
