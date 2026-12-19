#pragma once
#include "alpha_reject_source.hpp"

namespace copvr::leaf {
// In stock non-parallax foliage, the alpha test and sload_i read the
// identical s_base texel. Keep the early clip and reuse the whole texel
// on the surviving fragments. Derivatives for the normal fade are already
// available before the clip. Do not move any detail or bump reads.
inline bool specialize(std::string& source)
{
    using namespace alphareject::detail;
    if (source.find("copvrAref")==source.npos || source.find("copvrLeafSample")!=source.npos)
        return false;
    const auto t=lex(source);
    using Sequence=std::vector<std::string_view>;
    const auto end=t.size();
    auto defined=[&](std::string_view name) {
        return find(t,{"#","define",name},0,end)!=end;
    };
    if (!defined("GBUFFER_OPTIMIZATION"))return false;
    for (auto name:{"ATOC","USE_MSAA","MSAA_ALPHATEST_DX10_1","MSAA_ALPHATEST_DX10_0_ATOC",
        "MSAA_ALPHATEST_DX10_1_ATOC","USE_PARALLAX","USE_STEEPPARALLAX"})
        if (defined(name))return false;
    const auto unique=[&](const Sequence& pattern) {
        const auto n=find(t,pattern,0,end);
        return n==end || find(t,pattern,n+1,end)!=end ? end : n;
    };
    const auto load=unique({"float4","tbase","(","float2","tc",")","{"});
    const auto tail=unique({"surface_bumped","sload","(","p_bumped","I",",","float2","pixeloffset",")"});
    // Token fingerprint of the original tbase, UpdateTC variants and
    // loaders through the single-sample sload. Ignore whitespace/comments.
    if (load>=tail || tail==end || tail-load!=1288 || hash(t,load,tail)!=0x82b47e208c73990eull)
        return false;
    const Sequence signature={"surface_bumped","sload_i","(","p_bumped","I",")","{"};
    const auto body=find(t,signature,load,tail);
    const auto texel=find(t,{"S",".","base","=","tbase","(","I",".","tcdh",")",";"},body,tail);
    const auto done=find(t,{"return","S",";","}"},texel,tail);
    const auto gradient=unique({"mediump","float2","copvrDuv","=","fwidth","(","I",".","tcdh",".","xy",")",";"});
    const Sequence call={"clip","(","tbase","(","I",".","tcdh",")",".","w","-","copvrAref",")",";",
        "#","endif","surface_bumped","S","=","sload","(","I",")",";"};
    const auto test=unique(call);
    if (!(body<texel && texel<done && done<tail && tail<gradient && gradient<test && test<end))
        return false;
    auto span=[&](std::size_t start,std::size_t stop) {
        return source.substr(t[start].begin,t[stop].begin-t[start].begin);
    };
    std::string helper=R"GLSL(
surface_bumped copvrLeafLoad(p_bumped I, float4 copvrLeafSample, mediump float2 duv)
{
    )GLSL";
    helper+=span(body+signature.size(),texel);
    helper+="S.base = copvrLeafSample;\n";
    helper+=span(texel+11,done);
    helper+=R"GLSL(
    mediump float mipFade = saturate(max(duv.x, duv.y) * 96.0);
    S.normal.z *= lerp(0.5, 1.0, mipFade);
    S.height = 0.0;
    return S;
}
)GLSL";
    source.replace(t[test].begin,t[test+call.size()-1].end-t[test].begin,R"GLSL(
    float4 copvrLeafSample = tbase(I.tcdh);
    clip(copvrLeafSample.w - copvrAref);
    surface_bumped S = copvrLeafLoad(I, copvrLeafSample, copvrDuv);
#else
    surface_bumped S = sload(I);
#endif
)GLSL");
    source.insert(t[tail].begin,helper);
    return true;
}
}
