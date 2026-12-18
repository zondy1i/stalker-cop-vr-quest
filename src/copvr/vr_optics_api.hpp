#pragma once
#include <stdint.h>
struct CopVrOpticsView { uint32_t abi; float position[3],direction[3],up[3],fov; float projectedRadius; };
using CopVrGetOptics=int(*)(CopVrOpticsView*);
// Positive view-query return values; structure ABI remains unchanged.
inline constexpr int COPVR_OPTICS_SCOPE=1;
inline constexpr int COPVR_OPTICS_BINOCULAR=2;
inline constexpr int COPVR_OPTICS_BINOCULAR_PASS_BIT=0x100;
inline constexpr int COPVR_OPTICS_HIGH_BIT=0x200;
namespace copvr {
// Radius projected on a unit-distance plane. Hysteresis prevents switching
// the backing image twice a frame or on small tracking fluctuations.
struct LensResolution {
    bool high=false;
    int choose(float projectedRadius) {
        high=projectedRadius>=(high?.21f:.26f);
        return high?COPVR_OPTICS_HIGH_BIT:0;
    }
};
inline constexpr unsigned lensSize(int flags) { return flags&COPVR_OPTICS_HIGH_BIT ? 1024u : 768u; }
inline constexpr const char* lensTexture(int mode,int eye) {
    if(mode==3) return eye?"$user$copvr_lens_hi_r":"$user$copvr_lens_hi_l";
    if(mode==2) return eye?"$user$copvr_lens_lo_r":"$user$copvr_lens_lo_l";
    return eye?"$user$copvr_optics_right":"$user$copvr_optics_left";
}
}
