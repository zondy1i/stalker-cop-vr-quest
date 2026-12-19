#pragma once
#include "copvr/alpha_reject_source.hpp"

namespace copvr::sky
{
// Treat identical sampler stages as a single input only if every state
// is present and in the same order. Compare final states, not shader names.
template<class Sequence>
inline bool sameSamplers(const Sequence& states,unsigned left,unsigned right)
{
    if (left==right || left>=32 || right>=32) return false;
    auto a=states.begin(),b=a;
    bool seen=false;
    for (;;)
    {
        while(a!=states.end() && (a->type!=2 || a->v1!=left)) ++a;
        while(b!=states.end() && (b->type!=2 || b->v1!=right)) ++b;
        if(a==states.end() || b==states.end()) return seen && a==b;
        if(a->v2!=b->v2 || a->v3!=b->v3) return false;
        ++a; ++b;
        seen=true;
    }
}

// CoP weather descriptors often bind the same cloud texture twice.
// The condition is draw-uniform so implicit gradients and anisotropic
// sampling stay defined. Preserve both layers of scrolling and the lerp.
inline bool reuseClouds(std::string& source)
{
    using namespace alphareject::detail;
    const auto t=lex(source);
    const auto start=find(t,{"#","ifndef","COMMON_H"},0,t.size());
    if (start==t.size() || hash(t,start,t.size())!=0xf435a0c952aa9ffeull) return false;
    const auto declaration=find(t,{"Texture2D","s_clouds0",";"},start,t.size());
    if (declaration==t.size()) return false;
    const auto first=find(t,{"float4","s0_0","="},declaration,t.size());
    const auto end=find(t,{"float4","s_0","="},first,t.size());
    if (first>=end || end==t.size()) return false;
    source.replace(t[first].begin,t[end].begin-t[first].begin,R"GLSL(
        float4 s0_0 = tex2D(s_clouds0, I.tc0);
        float4 s1_0 = tex2D(s_clouds0, I.tc1);
        float4 s0_1 = s0_0;
        float4 s1_1 = s1_0;
        if (copvrCloudPair.x < 0.5) {
            s0_1 = tex2D(s_clouds1, I.tc0);
            s1_1 = tex2D(s_clouds1, I.tc1);
        }
    )GLSL");
    source.insert(t[declaration].begin,"uniform highp vec4 copvrCloudPair;\n");
    return true;
}
}
