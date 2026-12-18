#include "copvr/binocular_optics.hpp"
#include <cassert>
#include <cstdio>

int main() {
    constexpr float tangent=.577350269f;
    float worst=0;
    unsigned tests=0;
    // Sample the mesh in each eye and check both render target orientations.
    for (float r:{.008f,.014f,.018f,.026f,.035f})
    for (float relief:{.055f,.085f,.115f,.16f,.21f,.295f})
    for (float ex:{-.025f,-.015f,-.005f,0.f,.005f,.015f,.025f})
    for (float ey:{-.011f,0.f,.011f}) {
        const float k=copvr::scopeMaskDepth/(relief+copvr::scopeMaskDepth);
        const float scale=copvr::scopeImageScale(relief,r,tangent);
        const auto mask=[&](float x,float y){
            return copvr::scopeTubeCoordinates(x,y,ex,ey,relief,r);
        };
        auto centre=mask(k*ex,k*ey);
        auto uv=copvr::scopeImageUV(centre,scale);
        assert(centre.length()<1.e-5f);
        for(int size:{768,1024,1344})for(bool flip:{false,true}) {
            const float dy=(flip?1.f-uv.y:uv.y)-.5f;
            worst=std::max(worst,size*std::hypot(uv.x-.5f,dy));
            const auto pack=[](float v) {return std::round((v+8.f)*65535.f/16.f)*16.f/65535.f-8.f;};
            const auto quant=copvr::scopeImageUV({pack(centre.x),pack(centre.y),0},scale);
            worst=std::max(worst,size*std::hypot(quant.x-.5f,quant.y-.5f));
            ++tests;
        }
        // Recentring must not change magnification or mirror either axis.
        const auto a=copvr::scopeImageUV(mask(-r,0),scale);
        const auto b=copvr::scopeImageUV(mask(r,0),scale);
        const auto c=copvr::scopeImageUV(mask(0,r),scale);
        const auto d=copvr::scopeImageUV(mask(0,-r),scale);
        assert(std::abs(b.x-a.x-r/(tangent*relief))<1.e-5f);
        assert(std::abs(d.y-c.y-r/(tangent*relief))<1.e-5f);
        if(ex==0 && ey==0) assert(uv.x==.5f && uv.y==.5f);
    }
    assert(worst<.1f);
    std::printf("PASS: %u view cases, worst overlay UV error including packing %.4f px\n",tests,worst);
}
