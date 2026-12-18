#pragma once
#include <algorithm>
#include <cmath>
namespace copvr {
struct ZoneBox {
    float cx, cy, cz;
    float hx, hy, hz;
    bool contains(float x, float y, float z) const {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
            std::abs(x - cx) < hx && std::abs(y - cy) < hy && std::abs(z - cz) < hz;
    }
};
struct ZoneLayout {
    // Non-overlapping tactical defaults (meters relative to eye origin 0,0,0; +X right, +Y up, +Z forward)
    ZoneBox weapon{0.00f,  0.02f, -0.22f, 0.48f, 0.21f, 0.19f};
    ZoneBox chest {0.00f, -0.25f,  0.14f, 0.20f, 0.10f, 0.11f};
    ZoneBox quick {0.00f, -0.47f,  0.16f, 0.19f, 0.08f, 0.09f};
    ZoneBox ammo  {-0.24f,-0.68f,  0.10f, 0.14f, 0.11f, 0.13f};
    ZoneBox knife { 0.24f,-0.66f,  0.12f, 0.14f, 0.12f, 0.14f};
    ZoneBox back  {0.00f, -0.64f, -0.20f, 0.25f, 0.13f, 0.12f};
    float templeSide = 0.15f;
    ZoneBox temple{0.00f,  0.00f,  0.05f, 0.05f, 0.13f, 0.10f};
    bool loaded = false;
};
inline ZoneLayout& zones() { static ZoneLayout z; return z; }

inline constexpr float chestHeight=-.25f,chestForward=.14f,chestHalfX=.20f,chestHalfY=.10f,chestHalfZ=.11f;
inline constexpr float backToolsHeight=-.64f,backToolsDepth=-.20f;
inline constexpr float backToolsHalfX=.25f,backToolsHalfY=.13f,backToolsHalfZ=.12f;
inline constexpr float quickHeight=-.47f,reloadRadius=.075f;
inline constexpr float templeSide=.15f,templeForward=.05f,templeHalfX=.05f,templeHalfY=.13f,templeHalfZ=.10f;
inline constexpr float weaponZoneHeightOffset=-.20f,weaponZoneForwardOffset=-.04f;

inline bool chestVolume(float x,float y,float z) {
    return zones().chest.contains(x, y, z);
}
inline bool backToolsVolume(float x,float y,float z) {
    return zones().back.contains(x, y, z);
}
inline bool ammoPouchVolume(float x,float y,float z) {
    return zones().ammo.contains(x, y, z);
}
inline bool knifeSheathVolume(float x,float y,float z) {
    return zones().knife.contains(x, y, z);
}
inline int quickZone(float x,float y,float z,int hand) {
    if(hand<0||hand>1||!zones().quick.contains(x, y, z)) return -1;
    return hand*2+(x<zones().quick.cx?0:1);
}
inline bool templeVolume(float x,float y,float z) {
    const auto& zl = zones();
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)) return false;
    return std::abs(std::abs(x)-zl.templeSide)<zl.temple.hx &&
           std::abs(y-zl.temple.cy)<zl.temple.hy &&
           std::abs(z-zl.temple.cz)<zl.temple.hz;
}
inline bool headWeaponVolume(float x,float y,float z,bool returning) {
    const auto& w = zones().weapon;
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)) return false;
    const float maxZ = w.cz + w.hz + (returning ? 0.12f : 0.0f);
    return std::abs(x - w.cx) < w.hx &&
           std::abs(y - w.cy) < w.hy &&
           z > (w.cz - w.hz) && z < maxZ;
}
inline float postureScale(float eyeDelta,float nativeEyeHeight) {
    if(!std::isfinite(eyeDelta)||!std::isfinite(nativeEyeHeight)||nativeEyeHeight<.5f) return 1.f;
    return std::clamp((nativeEyeHeight+eyeDelta)/nativeEyeHeight,.30f,1.f);
}
// Store heading in tracking space so engine snap turns apply immediately once.
struct TorsoHeading {
    float yaw=0; bool valid=false;
    float align(float target,float dt) {
        if(!valid) { yaw=target; valid=true; return yaw; }
        const float pi=3.141592654f;
        yaw=std::remainder(yaw+std::remainder(target-yaw,2*pi)*(1-std::exp(-5*std::clamp(dt,0.f,.05f))),2*pi);
        return yaw;
    }
    float alignWithinView(float target,float headYaw,float dt) {
        const float pi=3.141592654f,sector=pi/6;
        float difference=std::remainder(target-headYaw,2*pi);
        if(difference>pi/2) difference-=pi;
        if(difference<-pi/2) difference+=pi;
        align(headYaw+std::clamp(difference,-sector,sector),dt);
        yaw=std::remainder(headYaw+std::clamp(std::remainder(yaw-headYaw,2*pi),-sector,sector),2*pi);
        return yaw;
    }
    float update(float headYaw,float dt,bool reset=false) {
        if(!valid||reset) { yaw=headYaw; valid=true; }
        const float pi=3.141592654f;
        float difference=std::remainder(headYaw-yaw,2*pi);
        const float deadzone=pi/6;
        if(std::abs(difference)>deadzone) {
            const float excess=difference-std::copysign(deadzone,difference);
            yaw+=excess*(1-std::exp(-6*std::clamp(dt,0.f,.05f)));
            yaw=std::remainder(yaw,2*pi);
        }
        return yaw;
    }
};
}
