#pragma once
#include "alpha_reject_source.hpp"
#include <atomic>

namespace copvr::opaque {
// Only a known mask and three compatible programs may replace the stencil
// prepass. Missing source or modded shaders retain the original path.
inline std::atomic<unsigned> maskShader{}, maskProgram{};
enum class Pass { other, mask, inner, outer, environment };

inline Pass identify(std::string_view name)
{
    if (name=="accum_sun_mask_nomsaa") return Pass::mask;
    if (name=="accum_sun_near_nomsaa_nominmax") return Pass::inner;
    if (name=="accum_sun_far_nomsaa") return Pass::outer;
    if (name=="combine_1_nomsaa") return Pass::environment;
    return Pass::other;
}

// Fingerprint the entire stock include expansion after shader-specific
// options. Keep conditional blocks, but ignore whitespace and comments.
// The environment pass includes the port's existing contact shading.
inline bool compatible(const std::vector<alphareject::detail::Token>& t, Pass pass)
{
    using namespace alphareject::detail;
    const auto at=find(t,{"#","undef","MSAA_OPTIMIZATION"},0,t.size());
    if (at==t.size()) return false;
    bool gbuffer=false, pcf=false, medium=false;
    for (std::size_t i=0;i+2<at;++i)
    {
        if (t[i].text!="#" || t[i+1].text!="define") continue;
        const auto key=t[i+2].text;
        if (key=="GBUFFER_OPTIMIZATION") gbuffer=true;
        if (key=="USE_HWSMAP_PCF") pcf=true;
        if (key=="SUN_QUALITY") medium=i+3<at && t[i+3].text=="1";
        if (key=="USE_MSAA" || key=="ATOC" || key=="USE_SHOC_RESOURCES" ||
            key=="USE_SJITTER" || key=="USE_SUNFILTER" || key=="USE_MINMAX_SM" ||
            key=="USE_SUNMASK" || key=="USE_R2_STATIC_SUN" || key=="USE_ULTRA_SHADOWS")
            return false;
    }
    if (!gbuffer) return false;
    const auto id=hash(t,at,t.size());
    if (pass==Pass::environment) return id==0x9cd4534c6eda135aull;
    if (pass==Pass::mask) return id==0x078e1854785f4e47ull;
    if (!pcf || !medium) return false;
    if (pass==Pass::inner) return id==0xc31cf48b6b2e52c7ull;
    if (pass==Pass::outer) return id==0x52dde254bf8777d7ull;
    return false;
}

inline bool specialize(std::string& source, std::string_view name)
{
    using namespace alphareject::detail;
    const auto pass=identify(name);
    if (pass==Pass::mask || pass==Pass::other || source.find("copvrSunGate")!=source.npos)
        return false;
    const auto tokens=lex(source);
    if (!compatible(tokens,pass)) return false;
    std::string result=source;
    // Edits are applied from right to left. All token views refer to source.
    std::size_t limit=tokens.size();
    const auto edit=[&](const std::string& original,const char* replacement,bool insert=false){
        std::vector<std::string_view> needle;
        for (const auto& tok:lex(original)) needle.push_back(tok.text);
        const auto i=find(tokens,needle,0,limit);
        if (i==tokens.size() || find(tokens,needle,i+1,limit)!=tokens.size()) return false;
        result.replace(tokens[i].begin,insert ? 0 : tokens[i+needle.size()-1].end-tokens[i].begin,replacement);
        limit=i;
        return true;
    };
    if (pass==Pass::environment)
    {
        // Both cubemap reads have explicit LOD. Neither contributes when
        // either multiplier is exactly zero. Do not threshold faint glints.
        if (!edit("vreflect.y = vreflect.y*2.0-1.0;",R"GLSL(
            if (light.w == 0.0 || s == 0.0) {
                hspecular = float3(0.0);
                return;
            }
        )GLSL",true)) return false;
    }
    else
    {
        // Test the same normal and hemisphere texel used by the cascade.
        // Return black into a freshly cleared, unblended accumulator. No
        // discard means the normal depth and stencil tests can run early.
        if (!edit("float4 light=plight_infinity(m,_P.xyz,_N.xyz,Ldynamic_dir.xyz);",R"GLSL(
            if (copvrSunGate.w > 0.0) {
                float gate = _N.w * dot(copvrSunGate.xyz, _N.xyz) + (0.9/255.0);
                if (gate < (1.0/255.0)) return float4(0.0);
            }
        )GLSL",true)) return false;
        // These are single-level targets. Use explicit LOD for every read
        // downstream of the nonuniform branch, keeping the same PCF taps.
        if (!edit("return tex2Dproj(s_smap,tc+tc.w*shift*ts);",
            "return textureProjLod(s_smap,tc+tc.w*shift*ts,0.0);")) return false;
        if (!edit("return tex3D(s_material,float3(dot(L,N),dot(H,N),m)).xxxy;",
            "return textureLod(s_material,float3(dot(L,N),dot(H,N),m),0.0).xxxy;")) return false;
        if (!edit("float4 plight_infinity(","uniform highp vec4 copvrSunGate;\n",true)) return false;
    }
    source.swap(result);
    return true;
}

// The original geometry classification occupies bit 0. Before the sun, bit 2
// is clear. Toggle it once on a depth-passing near or middle sample, so a
// second overlapping volume cannot shade it again. The next local ID is 7.
inline constexpr unsigned geometry=1, visited=4, stencilMask=geometry|visited;
} // namespace copvr::opaque
