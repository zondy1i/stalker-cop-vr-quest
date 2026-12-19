#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <algorithm>
#include <string>
#include "copvr/alpha_reject_source.hpp"

namespace copvr::worldleaf
{
// Exact X-Ray mu_model_decl and the immutable flat foliage buffer.
// The two orientations, UVs and wind weights stay in the original order.
struct Packed
{
    float position[3];
    std::uint8_t normal[4];
    std::uint32_t t, b;
    std::int16_t uv[4];
};
struct World
{
    float position[4];
    float normal[4];
    std::int16_t uv[4];
};
static_assert(sizeof(Packed)==32 && sizeof(World)==40 && offsetof(World,uv)==32);
// Only the object-to-world component is constant for the entire level.
// Keep the trunk height in W. Wind is evaluated by the stock shader.
inline World expand(const Packed& src,const float* m,float scale,float bias)
{
    World v{};
    const auto decode=[](std::uint8_t u){return 2.f*(float(u)*(1.f/255.f))-1.f;};
    const auto x=decode(src.normal[2]),y=decode(src.normal[1]),z=decode(src.normal[0]);
    for (unsigned j=0;j<3;++j)
    {
        const float ax=m[j],ay=m[3+j],az=m[6+j],base=m[9+j];
        v.position[j]=std::fma(az,src.position[2],std::fma(ax,src.position[0],ay*src.position[1]))+base;
        v.normal[j]=std::fma(az,z,std::fma(ay,y,ax*x));
    }
    v.position[3]=m[10];
    v.normal[3]=std::fma(float(src.normal[3])*(1.f/255.f),scale,bias);
    std::memcpy(v.uv,src.uv,sizeof v.uv);
    return v;
}

inline constexpr const char* flatPass="deffer_tree_flat|deffer_base_aref_flat|null";
inline unsigned linkedPrograms{};
// Morton order in the horizontal plane. Only used at level load to store
// nearby plants on the same vertex buffer page, without sorting any draws.
inline unsigned cellKey(float x,float z)
{
    const auto spread=[](float v){
        if (!std::isfinite(v)) return 0u;
        unsigned n=unsigned(std::clamp(v*4.f+32768.f,0.f,65535.f));
        n=(n|(n<<8))&0x00ff00ffu;
        n=(n|(n<<4))&0x0f0f0f0fu;
        n=(n|(n<<2))&0x33333333u;
        return (n|(n<<1))&0x55555555u;
    };
    return spread(x)|(spread(z)<<1);
}
// The standard flat pass only consumes L_material.w. In jointMaterial both
// eyes bind exactly the same static base texture. Avoid a dynamically indexed
// two-element fragment uniform on that pass. Reject unknown fragment bodies.
inline bool commonMaterialShader(const std::string& fragment)
{
    using namespace copvr::alphareject::detail;
    const auto p=lex(fragment);
    const auto start=find(p,{"#","ifndef","COMMON_H"},0,p.size());
    if (start==p.size() || hash(p,start,p.size())!=0xfdaad7d5b8e1f9e9ull ||
        find(p,{"#","define","GBUFFER_OPTIMIZATION"},0,start)==p.size()) return false;
    for (auto key:{"ATOC","USE_MSAA","USE_R2_STATIC_SUN","USE_LM_HEMI","USE_TDETAIL","USE_TREEWAVE",
            "MSAA_ALPHATEST_DX10_1","MSAA_ALPHATEST_DX10_0_ATOC","MSAA_ALPHATEST_DX10_1_ATOC"})
        if (find(p,{"#","define",key},0,start)!=p.size()) return false;
    return true;
}
inline bool sameLighting(const float& hemi0,const float& sun0,const float& hemi1,const float& sun1)
{
    return !std::memcmp(&hemi0,&hemi1,sizeof(float)) && !std::memcmp(&sun0,&sun1,sizeof(float));
}
// Opt in only on the captured flat tree shader. No fragment replacement.
inline std::string adapt(const std::string& vs)
{
    using namespace copvr::alphareject::detail;
    const auto v=lex(vs);
    const auto start=find(v,{"#","ifndef","COMMON_H"},0,v.size());
    if (start==v.size() || hash(v,start,v.size())!=0xda5a7dc08e737be5ull ||
        find(v,{"#","define","GBUFFER_OPTIMIZATION"},0,start)==v.size()) return {};
    for (auto key:{"ATOC","USE_MSAA","USE_R2_STATIC_SUN","USE_LM_HEMI","USE_TDETAIL","USE_TREEWAVE",
            "MSAA_ALPHATEST_DX10_1","MSAA_ALPHATEST_DX10_0_ATOC","MSAA_ALPHATEST_DX10_1_ATOC"})
        if (find(v,{"#","define",key},0,start)!=v.size()) return {};
    auto out=vs;
    std::size_t end=v.size();
    auto change=[&](const std::vector<std::string_view>& from,const char* to){
        const auto i=find(v,from,start,end);
        if (i>=end) return false;
        out.replace(v[i].begin,v[i+from.size()-1].end-v[i].begin,to);
        end=i;
        return true;
    };
    if (!change({"mul","(","float3x3","(","m_xform_v",")",",","unpack_bx2","(","I",".","Nh",")",")"},"mul(float3x3(m_V),I.Nh.xyz)") ||
        !change({"I",".","Nh",".","w","*","c_scale",".","w","+","c_bias",".","w"},"I.Nh.w") ||
        !change({"m_xform","[","3","]","[","1","]"},"I.P.w") ||
        !change({"mul","(","m_xform",",","I",".","P",")"},"I.P.xyz") ||
        !change({"I",".","Nh","=","unpack_D3DCOLOR","(","I",".","Nh",")",";"},"")) return {};
    return out;
}

// For this exact G-buffer layout position.xy and normal.w never reach
// either target. Keep the highp UV and position.zw in the same vector.
// If the generator changes, leave both original programs available.
inline bool compactVaryings(const std::string& vertex,const std::string& fragment,
    std::string& outVertex,std::string& outFragment)
{
    auto v=adapt(vertex);
    if (v.empty() || !commonMaterialShader(fragment)) return false;
    auto p=fragment;
    auto replace=[](std::string& s,const char* from,const char* to,unsigned expected){
        const auto n=std::strlen(from),m=std::strlen(to);
        std::size_t pos=0;
        unsigned count=0;
        while ((pos=s.find(from,pos))!=s.npos)
        {
            s.replace(pos,n,to);
            pos+=m;
            ++count;
        }
        return count==expected;
    };
    if (!replace(v,"out vec4 xr_v2p_9;","",1) ||
        !replace(v,"xr_v2p_9 = xr_widen(v2p_flat_position);","xr_v2p_8.zw=v2p_flat_position.zw;",1) ||
        !replace(v,"out vec4 xr_v2p_10;","out vec3 xr_v2p_10;",1) ||
        !replace(v,"xr_v2p_10 = xr_widen(v2p_flat_N);","xr_v2p_10=v2p_flat_N;",1) ||
        !replace(p,"in vec4 xr_v2p_9;","",2) ||
        !replace(p,"p_flat_position = float4(xr_v2p_9);","p_flat_position = vec4(0.,0.,xr_v2p_8.zw);",4) ||
        !replace(p,"in vec4 xr_v2p_10;","in vec3 xr_v2p_10;",2)) return false;
    outVertex.swap(v);
    outFragment.swap(p);
    return true;
}
}
