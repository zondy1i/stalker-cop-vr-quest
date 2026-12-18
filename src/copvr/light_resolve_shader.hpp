#pragma once
#include "alpha_reject_source.hpp"

namespace copvr::lightresolve {
// Only specialize the original fullscreen mapping. A displaced, scaled or
// cropped UV in a modded vertex program must use its normal sampler path.
inline bool pixelAligned(const std::string& vertex)
{
    using namespace copvr::alphareject::detail;
    const auto t=lex(vertex);
    const auto match=[&](const std::string& body){
        std::vector<std::string_view> needle;
        for(const auto& token:lex(body))needle.push_back(token.text);
        return find(t,needle,0,t.size())!=t.size();
    };
    return match(R"(void main(){
        _in I; I.P=v_combine_P; I.tcJ=v_combine_tcJ;
        v2p O=_main(I); v2p_combine_tc0=O.tc0; v2p_combine_tcJ=O.tcJ;
        gl_Position=O.hpos;
        #ifdef USE_VTF
        xr_v2p_8 = xr_widen(v2p_combine_tc0);
        #endif
        #ifdef USE_VTF
        #else
        xr_v2p_8 = xr_widen(v2p_combine_tc0);
        #endif
        xr_v2p_9 = xr_widen(v2p_combine_tcJ);
    })") && match(R"(v2p _main(_in I){
        v2p O;
        O.hpos=float4(I.P.x,-I.P.y,0.0,1.0);
        float2 uv=abs(I.P.zw-float2(0,1));
        #ifdef USE_VTF
        float scale=texelFetch(s_tonemap,int2(0,0),0).x;
        O.tc0=float4(uv,scale,scale);
        #else
        O.tc0=uv;
        #endif
        O.tcJ=I.tcJ; return O;
    })");
}
// Only combine_1_nomsaa with the original full-size quad, zero viewport
// origin, point sampled inputs, packed G-buffer and no high MRT consumer.
// The caller checks those render-state constraints before selecting this PS.
inline std::string adapt(const std::string& input)
{
    using namespace copvr::alphareject::detail;
    const auto t = lex(input);
    const auto end = t.size();
    using Seq = std::vector<std::string_view>;
    const auto has = [&](const Seq& s){ return find(t,s,0,end)!=end; };
    const auto unique = [&](const Seq& s){
        const auto n=find(t,s,0,end);
        return n==end || find(t,s,n+1,end)!=end ? end : n;
    };
    if (!has({"#","define","GBUFFER_OPTIMIZATION"}) ||
        has({"#","define","USE_MSAA"}) || has({"#","define","ATOC"}) ||
        !has({"#","define","tex2D","texture"}) ||
        !has({"I",".","tc0","=","p_combine_tc0",";"}) ||
        !has({"I",".","pos2d","=","gl_FragCoord",";"}) ||
        !has({"SV_Target0","=","O",".","low",";"}) ||
        !has({"tonemap","(","o",".","low",",","o",".","high",",","color",",","tm_scale",")",";"}))
        return {};

    // Include expansion may repeat the guarded function. Copy the native
    // packed loader's body, specializing just the two primary pixel reads.
    // Other calls (AO, offset reads) retain their original texture coordinates.
    const Seq signature={"gbuffer_data","gbuffer_load_data","(","float2","tc",",","float4","pos2d",",","uint","iSample",")","{","gbuffer_data","gbd",";"};
    const Seq tail={"return","gbd",";","}"};
    const Seq pos={"tex2D","(","s_position",",","tc",")"};
    const Seq diffuse={"tex2D","(","s_diffuse",",","tc",")"};
    const Seq call={"gbuffer_data","gbd","=","gbuffer_load_data","(","GLD_P","(","I",".","tc0",".","xy",",","I",".","pos2d",",","ISAMPLE",")",")",";"};
    const Seq accum={"tex2D","(","s_accumulator",",","I",".","tc0",".","xy",")"};
    const Seq high={"out","vec4","SV_Target1",";"};
    const Seq store={"SV_Target1","=","O",".","high",";"};
    const auto fn=find(t,signature,0,end), load=unique(call), light=unique(accum);
    auto decl=unique(high);
    const auto write=unique(store);
    if(fn==end || decl==end || write==end || load==end || light==end ||
        !(fn<decl && decl<write && write<load && load<light))return {};
    const auto first=fn+signature.size();
    const auto last=find(t,tail,first,decl);
    if(last==end)return {};
    const auto p=find(t,pos,first,last), c=find(t,diffuse,first,last);
    if(!(p<c && c<last) || find(t,pos,p+1,last)!=end || find(t,diffuse,c+1,last)!=end)return {};
    // ESSL backends may have already assigned explicit output locations.
    const Seq layout={"layout","(","location","=","1",")"};
    const auto declEnd=t[decl+high.size()-1].end;
    if(decl && t[decl-1].text==")"){
        if(decl<layout.size() || find(t,layout,decl-layout.size(),decl)==end)return {};
        decl-=layout.size();
    }
    const auto start=t[first-1].end;
    std::string body=input.substr(start,t[last].begin-start);
    body.replace(t[c].begin-start,t[c+diffuse.size()-1].end-t[c].begin,
        "texelFetch(s_diffuse, copvrResolvePixel, 0)");
    body.replace(t[p].begin-start,t[p+pos.size()-1].end-t[p].begin,
        "texelFetch(s_position, copvrResolvePixel, 0)");
    // Leave tonemap's original arithmetic and alpha intact. Once the second
    // output disappears its unused high result is dead code.
    std::string result=input;
    result.replace(t[light].begin,t[light+accum.size()-1].end-t[light].begin,
        "texelFetch(s_accumulator, copvrResolvePixel, 0)");
    result.replace(t[load].begin,t[load+call.size()-1].end-t[load].begin,
        "\n highp ivec2 copvrResolvePixel = ivec2(gl_FragCoord.xy);\n"
        " gbuffer_data gbd;\n { float4 pos2d = I.pos2d;\n"+body+"\n }\n");
    result.erase(t[write].begin,t[write+store.size()-1].end-t[write].begin);
    result.erase(t[decl].begin,declEnd-t[decl].begin);
    return result;
}
}
