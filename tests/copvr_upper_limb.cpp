#include "upper_limb.hpp"
#include <cassert>
#include <cstdio>

using namespace copvr;
using namespace copvr::limb;
constexpr Vec3 X{1,0,0}, Y{0,1,0}, Z{0,0,1};
void rollTest(int hz) {
    State state;
    auto roll=[&](float a) {
        const Vec3 dorsal{-sinf(radians(a)),cosf(radians(a)),0};
        return state.trackRoll(Z,Y,dorsal,cross(dorsal,Z),0,1.f/hz);
    };
    roll(96);
    for(int i=0;i<hz;i++) roll(-80);
    assert(std::abs(state.twist-radians(-80))<0.001f);
    state={};
    for(int i=0;i<hz;i++) assert(roll(i%2?-179.f:179.f)>radians(100));
    // The projected hand normal vanishes but the lateral axis is still usable.
    assert(dot(targetDorsal(Z,Z,X),Y)>.999f);
    const float prior=state.twist;
    assert(state.trackRoll(Z,Y,Y,X*(-1),0,1.f/hz)==prior);
    state={};
    assert(std::abs(roll(-51)-radians(-51))<.001f);
}
// Reproduce the existing clavicle reach from game_vr_fullbody_ik.hpp with the
// measured shoulder/clavicle positions of stalker_hero_stalker_1, relative to shoulder height.
Vec3 shoulderAt(float side, Vec3 wrist) {
    const Vec3 clavicle{side*.06465f,.0343f,0}, rest{side*.23385f,0,0};
    const float fraction=std::clamp(((rest-wrist).length()-(.283f+.249f)*.78f)/.28f,0.f,1.f);
    const float blend=.08f+.08f*fraction;
    return clavicle+unit(unit(rest-clavicle)*(1.f-blend)+unit(wrist-clavicle)*blend)*(rest-clavicle).length();
}
void sweep(int hz,float side,float drop,float depth) {
    State state;
    float peak=0.f;
    Vec3 last{};
    for(int i=0;i<=hz*4;++i) {
        const float u=0.5f-0.5f*cosf(radians(90.f*i/hz));
        const Vec3 wrist{side*(.21f-.28f*u),-.26f+(.48f-drop)*u,.42f+(depth-.42f)*u};
        const Vec3 shoulder=shoulderAt(side,wrist);
        const Vec3 fingers=unit(Vec3{-side*u,.35f*u,1.f-u});
        const Vec3 across=unit(cross(Vec3{side*(1.f-u),.15f+drop*2.f,-u},fingers));
        const Vec3 dorsal=cross(fingers,across);
        const auto result=solve(state,shoulder,wrist,fingers,dorsal,across*side,{-side,0,0},side,
            {0,.24f,.15f},X,Y,Z,0,0,.283f,.249f,1.f/hz);
        const auto a=result.arm;
        assert(a.valid && (a.wrist-wrist).length()<1e-5f);
        assert(std::abs((a.elbow-a.shoulder).length()-.283f*result.scale)<1e-4f);
        assert(std::abs((a.wrist-a.elbow).length()-.249f*result.scale)<1e-4f);
        const Vec3 axis=unit(a.wrist-a.elbow);
        const Vec3 normal=unit(cross(a.elbow-a.shoulder,axis))*(-side);
        const float twist=state.trackRoll(axis,normal,dorsal,across,result.straight,1.f/hz);
        assert(std::isfinite(twist));
        if(i>0) peak=std::max(peak,(last-a.elbow).length());
        last=a.elbow;
        if(i==2*hz) {
            const Vec3 face=normal*cosf(twist)+cross(axis,normal)*sinf(twist);
            const Vec3 viewer=unit(Vec3{0,.24f,.15f}-(wrist-axis*.08f));
            std::printf("%d Hz hand %.0f: drop %.2f depth %.2f elbow %.3f %.3f %.3f, face dot %.3f, roll %.1f / %.1f\n",
                hz,side,drop,depth,last.x,last.y,last.z,dot(face,viewer),twist/radians(1),state.requested/radians(1));
            assert(a.elbow.y<wrist.y-.06f);
            assert(dot(face,viewer)>.5f);
        }
    }
    std::printf("peak elbow displacement %.2f mm/frame\n",1000.f*peak);
    assert(peak<.05f);
}
void closeReach() {
    for(float side:{-1.f,1.f}) {
        State state;
        for(int i=0;i<800;++i) {
            const float distance=.76f*std::abs(cosf(radians(i*.45f)));
            const Vec3 shoulder{side*.23f,0,0};
            const Vec3 wrist=shoulder+Z*distance;
            const auto pose=solve(state,shoulder,wrist,Z,Y,X*side,{-side,0,0},side,
                {0,.24f,.15f},X,Y,Z,0,0,.283f,.249f,1.f/72.f);
            const auto& a=pose.arm;
            assert(a.valid && (a.wrist-wrist).length()<1e-5f);
            const float flex=std::acos(std::clamp(dot(unit(a.elbow-a.shoulder),unit(a.wrist-a.elbow)),-1.f,1.f));
            assert(flex>radians(9.9f) && flex<radians(142.1f));
            assert(std::abs(state.bend.length()-1.f)<.001f);
        }
    }
}
int main() {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    closeReach();
    assert(acrossChest(-.35f)==1 && acrossChest(.10f)==0);
    for(int i=-350;i<100;++i) assert(acrossChest(i*.001f)>=acrossChest((i+1)*.001f));
    for(int hz:{72,90,120}) {
        rollTest(hz);
        for(float side:{-1.f,1.f}) for(float drop:{0.f,.10f,.17f})
            for(float depth:{.30f,.38f,.46f}) sweep(hz,side,drop,depth);
    }
    std::puts("PASS: swivel, roll recovery, seam, hand-axis degeneracy, wrist closure, eye poses");
}
