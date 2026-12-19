#include "copvr/world_leaf.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

int main()
{
    using namespace copvr::worldleaf;
    assert(cellKey(-1,-1)<cellKey(1,1));
    assert(cellKey(0,0)==cellKey(.1f,.2f) && cellKey(.25f,0)!=cellKey(0,0));
    assert(cellKey(-1.e9f,-1.e9f)==0 && cellKey(1.e9f,1.e9f)==0xffffffffu);
    Packed vertex{{1,2,-3},{255,128,0,85},0xdeadbeef,0xbaadf00d,{-3072,2410,512,37}};
    const float matrix[12]={0,0,-1, 0,1.5f,0, 1,0,0, 310,-8,174};
    const auto out=expand(vertex,matrix,0.75f,0.125f);
    assert(out.position[0]==307 && out.position[1]==-5 && out.position[2]==173);
    assert(out.position[3]==-8 && out.position[1]-out.position[3]==3);
    assert(out.normal[0]==1 && out.normal[2]==1);
    assert(std::abs(out.normal[1]-1.5f/255.f)<.000001f);
    assert(std::abs(out.normal[3]-.375f)<.000001f);
    assert(std::memcmp(out.uv,vertex.uv,sizeof vertex.uv)==0);
    for(unsigned channel=0;channel<256;++channel)
    {
        for(auto& c:vertex.normal)c=std::uint8_t(channel);
        const auto v=expand(vertex,matrix,1.f,0.f);
        const auto expected=float(channel)/255.f;
        assert(std::abs(v.normal[3]-expected)<.000001f);
        assert(std::abs(v.normal[2]-(1.f-2.f*expected))<.000001f);
        assert(std::abs(v.normal[1]-1.5f*(2.f*expected-1.f))<.000001f);
    }
    assert(sameLighting(.25f,.2f,.25f,.2f));
    assert(!sameLighting(.25f,.2f,.251f,.2f));
    assert(!sameLighting(.25f,.2f,.25f,.21f));
    assert(!commonMaterialShader("") && !commonMaterialShader("#define GBUFFER_OPTIMIZATION 1\n#ifndef COMMON_H\n#endif"));
    assert(adapt("").empty() && adapt("#define GBUFFER_OPTIMIZATION 1\n#ifndef COMMON_H\n#define COMMON_H\n#endif").empty());
    std::string vs="original vertex",fs="original fragment";
    assert(!compactVaryings("out vec4 xr_v2p_9;","in vec4 xr_v2p_9;",vs,fs));
    assert(!compactVaryings("#define GBUFFER_OPTIMIZATION 1\n#ifndef COMMON_H\n#define COMMON_H\n#endif","",vs,fs));
    assert(vs=="original vertex" && fs=="original fragment");
    std::cout<<"PASS packed foliage attributes, D3D colour order, height, normal transform, wind, unknown shaders\n";
}
