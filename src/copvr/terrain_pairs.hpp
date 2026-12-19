#pragma once
#include "copvr/alpha_reject_source.hpp"

namespace copvr::terrain
{
// The stock HQ terrain pass reads the color and normal/gloss of the
// very same material with the same explicit gradients. Group each pair
// under one weight check. Preserve all masks, FP widths and RGBA order.
inline bool pairLayers(std::string& source)
{
    using namespace alphareject::detail;
    const auto t=lex(source);
    const auto end=t.size();
    const auto start=find(t,{"#","ifndef","COMMON_H"},0,end);
    if (start==end || hash(t,start,end)!=0xbbd8a8cce28ae7f9ull ||
        find(t,{"#","define","USE_TDETAIL"},0,start)==end ||
        find(t,{"#","define","GBUFFER_OPTIMIZATION"},0,start)==end)
        return false;
    const auto first=find(t,{"if","(","mask_t",".","r",">"},start,end);
    const auto last=find(t,{"mediump","float","mipFade","="},first,end);
    if (first>=last || last==end) return false;
    std::string paired="mediump float3 mixN = float3(0.0);\nmediump float mixG = 0.0;\n";
    for (const char layer : std::string_view("rgba"))
    {
        const std::string key(1,layer);
        const auto weight="mask_t."+key;
        paired+="if ("+weight+" > 0.004) {\n"
            "    dt += textureGrad(s_dt_"+key+", I.tcdbump, ddxBump, ddyBump) * "+weight+";\n"
            "    mediump float4 n = textureGrad(s_dn_"+key+", I.tcdbump, ddxBump, ddyBump).wzyx;\n"
            "    mixN += (n.xyz - 0.5) * "+weight+"; mixG += n.w * "+weight+";\n}\n";
    }
    paired+="D.rgb = 2.0 * D.rgb * dt.rgb;\n#ifdef USE_4_BUMP\n";
    source.replace(t[first].begin,t[last].begin-t[first].begin,paired);
    return true;
}
}
