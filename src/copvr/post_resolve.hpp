#pragma once
#include "suite_shader.hpp"

namespace copvr::post {
// Work on the include-expanded stock shader only. The cached variants
// must also work during an AA reset, when spatial AA runs in combine_2.
inline bool specialize(std::string& source){
    using namespace alphareject::detail;
    const auto t=lex(source);
    auto has=[&](std::initializer_list<std::string_view> seq){
        return find(t,seq,0,t.size())!=t.size();
    };
    if(!has({"#","define","GBUFFER_OPTIMIZATION"}) || has({"#","define","USE_MSAA"}) ||
       !has({"return","float4","(","low","+","high",".","rgb","*","high",".","a",",","1",".","0",")",";"}) ||
       !has({"res",".","Color","+","=","combine_bloom","(","img",",","bloom",")",";"}) ||
       !has({"uniform","float4","copvr_post_aa",";"}) ||
       source.find("copvr_post_aa.y")!=source.npos)return false;
    const bool distorted=has({"#","define","USE_DISTORT"});
    auto candidate=distorted ? suite::adapt(suite::post,source) : source;
    if(candidate.empty())return false;
    const auto parts=lex(candidate);
    const std::vector<std::string_view> bloom={"mediump","float4","bloom","=","tex2D","(","s_bloom",",","center",")",";"};
    auto index=find(parts,bloom,0,parts.size());
    if(index==parts.size() || find(parts,bloom,index+1,parts.size())!=parts.size())return false;
    // The disabled bloom texture is (0,0,0,0). Neither the distortion
    // blur nor combine_bloom contributes any colour in this case.
    candidate.insert(parts[index].begin,R"GLSL(
    if (copvr_post_aa.y > 0.5) {
        res.Color = float4(img, 1.0);
        return res;
    }
    )GLSL");
    source.swap(candidate);
    return true;
}
} // namespace copvr::post
