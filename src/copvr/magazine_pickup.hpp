#pragma once
#include <cmath>
#include <cstdint>

namespace copvr {
// Direct grabs take precedence. Distance pull is a narrow, aimed cone.
inline float magazinePickRank(float distance,float along,bool remote) {
    if(!std::isfinite(distance) || distance<0.f) return 3.f;
    if(distance<=.13f) return distance;
    if(!remote || distance>1.5f || !(along>=distance*.985f)) return 3.f;
    return distance + (distance-along)*12.f;
}
class MagazineRelease {
    bool pending=false, interrupted=false;
    uint64_t first=0;
public:
    void gap() { pending=false; interrupted=true; }
    bool released(float grip,uint64_t now) {
        if(!std::isfinite(grip)) { gap(); return false; }
        if(grip>=.25f) { pending=false; interrupted=false; return false; }
        if(!pending) { pending=true; first=now; return false; }
        // A stalled frame is not evidence that the player released their grip.
        if(now-first>180u) { first=now; interrupted=true; return false; }
        return now-first >= (interrupted ? 120u : 25u);
    }
};
}
