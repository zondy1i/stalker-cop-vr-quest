#pragma once
#include "alpha_reject_source.hpp"

namespace copvr::grass {
// Match only the stock detail shader's array declaration and four reads.
// The input ID stays at 4*n, including the unmodified fallback shader.
// No changes to fade, wind, sunlight, root darkening or material UVs.
inline bool specialize(std::string& source) {
    using namespace alphareject::detail;
    if (source.find("copvrGrassPairs")!=source.npos || source.find("copvrExpanded")!=source.npos)
        return false;
    const auto t=lex(source);
    using Sequence=std::vector<std::string_view>;
    const auto end=t.size();
    const Sequence decl={"uniform","float4","array","[","61","*","4","]",";"};
    const Sequence loads={
        "int","i","=","int","(","v",".","misc",".","w",")",";",
        "float4","m0","=","array","[","i","+","0","]",";",
        "float4","m1","=","array","[","i","+","1","]",";",
        "float4","m2","=","array","[","i","+","2","]",";",
        "float4","c0","=","array","[","i","+","3","]",";"};
    const auto a=find(t,decl,0,end);
    const auto b=find(t,{"v2p_flat","_main","(","v_detail","v",")","{"},a,end);
    const auto c=find(t,loads,b,end);
    if(!(a<b && b<c && c<end))return false;
    for(std::size_t n=0;n<end;++n) {
        if(t[n].text=="array" && n!=a+2 && (n<c || n>=c+loads.size()))return false;
        if(t[n].text=="gl_VertexID" || t[n].text=="gl_InstanceID")return false;
    }
    if(find(t,{"v",".","misc",".","w"},c+loads.size(),end)!=end)return false;
    source.replace(t[c].begin,t[c+loads.size()-1].end-t[c].begin,R"GLSL(
    float4 m0,m1,m2,c0;
    if(copvrExpanded.x>0.0){
        // Bounded light passes still use their original four rows.
        int j = int(v.misc.w);
        m0 = copvrGrassPairs[j];
        m1 = copvrGrassPairs[j+1];
        m2 = copvrGrassPairs[j+2];
        c0 = copvrGrassPairs[j+3];
    }else{
        int i = int(v.misc.w) / 2;
        float4 copvrBasis = copvrGrassPairs[i];
        float4 copvrOffset = copvrGrassPairs[i+1];
        m0 = float4(copvrBasis.x, 0.0, copvrBasis.y, copvrOffset.x);
        m1 = float4(0.0, copvrBasis.z, 0.0, copvrOffset.y);
        m2 = float4(-copvrBasis.y, 0.0, copvrBasis.x, copvrOffset.z);
        c0 = float4(copvrBasis.www, copvrOffset.w);
    }
)GLSL");
    source.replace(t[a+2].begin,t[a+2].end-t[a+2].begin,"copvrGrassPairs");
    source.insert(t[a].begin,"uniform float4 copvrExpanded;\n");
    return true;
}
} // namespace copvr::grass
