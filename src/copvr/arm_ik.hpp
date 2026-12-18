#pragma once
#include "beam_math.hpp"
#include <algorithm>
#include <cmath>
namespace copvr {
struct ArmSolution { bool valid{}; Vec3 shoulder,elbow,wrist; };
inline ArmSolution solveArm(Vec3 shoulder,Vec3 wrist,Vec3 hint,float upper,float lower,
                            float minFlexionRad=0.f,float maxFlexionRad=0.f) {
    if(!std::isfinite(upper)||!std::isfinite(lower)||upper<.01f||lower<.01f) return {};
    Vec3 delta=wrist-shoulder; float distance=delta.length();
    if(!std::isfinite(distance)) return {};
    Vec3 direction=distance>.0001f?delta*(1.f/distance):Vec3{0,0,1};
    // Optional FRIK-style elbow flexion limits (prevents straight-arm spin singularity & close-range spike collapse!)
    float minReach=std::abs(upper-lower)+.001f;
    float maxReach=upper+lower-.001f;
    if(minFlexionRad>0.001f) {
        const float dMax=std::sqrt(std::max(1e-6f,upper*upper+lower*lower+2.f*upper*lower*std::cos(minFlexionRad)));
        maxReach=std::min(maxReach,dMax);
    }
    if(maxFlexionRad>0.001f) {
        const float dMin=std::sqrt(std::max(1e-6f,upper*upper+lower*lower+2.f*upper*lower*std::cos(maxFlexionRad)));
        minReach=std::max(minReach,dMin);
    }
    if(minReach>maxReach) minReach=maxReach;
    float reach=std::clamp(distance,minReach,maxReach);
    // Keep the wrist strictly locked on the tracked controller; absorb over-reach or extreme close-in
    // smoothly at the shoulder joint so upper+lower form an exact closed triangle with zero gap!
    shoulder=wrist-direction*reach;
    Vec3 bend=hint-shoulder; bend=unit(bend-direction*dot(bend,direction));
    if(bend.length()<.5f) bend=unit(cross(direction,std::abs(direction.y)<.9f?Vec3{0,1,0}:Vec3{1,0,0}));
    float along=(upper*upper-lower*lower+reach*reach)/(2.f*reach);
    float height=std::sqrt(std::max(0.f,upper*upper-along*along));
    return {true,shoulder,shoulder+direction*along+bend*height,wrist};
}
// Rotate around the shoulder-wrist axis to keep both bone lengths and the controller pose.
inline Vec3 clearForearm(const ArmSolution& arm,Vec3 obstacle,Vec3 outward,float radius) {
    auto clearance=[&](Vec3 elbow){
        const auto v=elbow-arm.wrist;
        const float t=std::clamp(dot(obstacle-arm.wrist,v)/std::max(dot(v,v),1e-7f),0.f,1.f);
        return (arm.wrist+v*t-obstacle).length();
    };
    float best=clearance(arm.elbow);
    if(!arm.valid||best>=radius) return arm.elbow;
    const auto axis=unit(arm.wrist-arm.shoulder);
    const auto center=arm.shoulder+axis*dot(axis,arm.elbow-arm.shoulder);
    const auto radial=arm.elbow-center;
    auto tangent=cross(axis,radial);
    if(dot(tangent,outward)<0.f)tangent=tangent*(-1.f);
    auto result=arm.elbow;
    for(int i=1;i<=16;++i) {
        float angle=i*.05f;
        auto candidate=center+radial*std::cos(angle)+tangent*std::sin(angle);
        const float distance=clearance(candidate);
        if(distance>best) { best=distance; result=candidate; }
        if(best>=radius)break;
    }
    return result;
}
inline Quaternion rotationBetween(Vec3 from,Vec3 to) {
    from=unit(from); to=unit(to); float cosine=std::clamp(dot(from,to),-1.f,1.f);
    if(cosine<-.9999f) {
        auto axis=unit(cross(from,std::abs(from.y)<.9f?Vec3{0,1,0}:Vec3{1,0,0}));
        return {axis.x,axis.y,axis.z,0};
    }
    auto axis=cross(from,to); float scale=std::sqrt(2*(1+cosine));
    return {axis.x/scale,axis.y/scale,axis.z/scale,scale*.5f};
}
}
