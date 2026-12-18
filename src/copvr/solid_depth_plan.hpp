#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include "occlusion_shader_guard.hpp"
#include "alpha_reject_source.hpp"

namespace copvr::solid {
inline constexpr char vs[]=R"(#version 300 es
#extension GL_OVR_multiview2 : require
layout(num_views=2) in;
precision highp float;
layout(location=0) in vec3 position;
uniform mat4 worldClip[2];
void main() { gl_Position=worldClip[gl_ViewID_OVR]*vec4(position,1.0); }
)";
inline constexpr char fs[]=R"(#version 300 es
#extension GL_OVR_multiview2 : require
precision highp float;
void main() {}
)";

// The stock source contains several copies of the shared clip macro.
// No use of that macro, raw discard, depth override or side effects is eligible.
inline bool opaqueSource(const std::string& vertex,const std::string& fragment,const char* name){
    if(!name||std::strstr(name,"aref")||!occlusion::knownPositionBody(vertex,false))return false;
    const auto body=occlusion::positionBodyHash(fragment);
    const bool terrain=!std::strcmp(name,"deffer_impl_flat_d|deffer_impl_flat_d|null")||
        !std::strcmp(name,"deffer_base_flat|deffer_impl_flat|null");
    if(!terrain&&(std::strncmp(name,"deffer_base_",12)||!std::strstr(name,"|deffer_base_")||
        (body!=0x85c148865c0b3395ull&&body!=0x3d84ebf709955043ull)))return false;
    using namespace alphareject::detail;
    const auto tokens=lex(fragment);
    if(tokens.empty())return false;
    const std::vector<std::string_view> macro={"#","define","clip","(","x",")","if","(","x","<","0",".","0",")","discard"};
    const std::vector<std::string_view> disabledMask={"#","ifdef","EXTEND_F_DEFFER","gl_SampleMask","[","0","]","=","O",".","mask",";","#","endif"};
    bool output=false;
    for(size_t n=0;n<tokens.size();++n){
        const auto text=tokens[n].text;
        if(text=="#"&&n+macro.size()<=tokens.size()&&find(tokens,macro,n,n+macro.size())==n){
            n+=macro.size()-1;continue;
        }
        if(text=="#"&&n+2<tokens.size()&&tokens[n+1].text=="define"){
            auto option=tokens[n+2].text;
            if(option=="USE_MSAA"||option=="EXTEND_F_DEFFER"||option=="ATOC"||option.substr(0,15)=="MSAA_ALPHATEST_")return false;
        }
        if(text=="#"&&n+disabledMask.size()<=tokens.size()&&find(tokens,disabledMask,n,n+disabledMask.size())==n){
            n+=disabledMask.size()-1;continue;
        }
        if(text=="clip"||text=="discard"||text=="gl_FragDepth"||text=="gl_SampleMask"||
            text=="imageStore"||text=="atomicAdd"||text=="ATOC_ENABLED")return false;
        output|=text=="pack_gbuffer";
    }
    return output;
}

// Slots own private 32-bit EBOs. Vertex data never leaves its native VBO.
// No eye-specific, animated, transparent or approximate proxy geometry.
inline constexpr unsigned slots=12, maxIndices=15000, maxMeshes=768;
struct Layout{
    unsigned vb,stride,offset;
    bool operator==(const Layout& b)const{return vb==b.vb&&stride==b.stride&&offset==b.offset;}
};
struct Span {
    Layout layout;
    const uint16_t* data;
    unsigned base,vertices,count;
    bool operator==(const Span& b)const{
        return layout==b.layout&&data==b.data&&base==b.base&&vertices==b.vertices&&count==b.count;
    }
};
struct Upload {unsigned slot,count;uint32_t indices[maxIndices];};
static_assert(sizeof(Upload)<60*1024);
struct Group {Layout layout;unsigned count;};
struct Frame {float wvp[2][16];unsigned count;Group groups[slots];};
inline bool valid(Layout l,unsigned base,unsigned vertices,uint64_t bytes){
    return l.vb&&l.stride>=12&&l.stride<=2048&&l.offset<=l.stride-12&&!(l.offset%4)&&
        !(l.stride%4)&&vertices&&vertices<=65536&&uint64_t(base)+vertices<=0xffffffffu&&
        (uint64_t(base)+vertices)*l.stride<=bytes;
}
inline bool expand(const Span& span,uint32_t* dst){
    if(!span.data||!span.count||span.count>maxIndices||span.count%3||!span.vertices||
        span.vertices>65536||uint64_t(span.base)+span.vertices>0xffffffffu)return false;
    for(unsigned n=0;n<span.count;++n){
        const unsigned local=span.data[n];
        if(local>=span.vertices||local==65535)return false;
        dst[n]=span.base+local;
    }
    return true;
}
class Plan {
    struct Batch {std::vector<Span> next,previous;Group group{};};
    std::array<Batch,slots> batches;
    Upload scratch{};
    unsigned used{};
public:
    unsigned meshes{},skipped{},hits{},bytes{},triangles{};
    void begin(){
        for(unsigned i=0;i<used;++i){batches[i].next.clear();batches[i].group={};}
        meshes=skipped=hits=bytes=triangles=used=0;
    }
    void reset(){begin();for(auto& b:batches)b.previous.clear();}
    bool add(const Span& s){
        if(!s.data||!s.count||s.count>maxIndices||s.count%3||meshes>=maxMeshes){++skipped;return false;}
        unsigned i=0;
        for(;i<used;++i)if(batches[i].group.layout==s.layout&&batches[i].group.count<=maxIndices-s.count)break;
        if(i==slots){++skipped;return false;}
        if(i==used)++used;
        auto& b=batches[i];
        b.group.layout=s.layout;b.group.count+=s.count;b.next.push_back(s);++meshes;
        return true;
    }
    // A hit requires equality of every immutable source range, not just a
    // hash or draw count. A stale slot is never included after a failed build.
    template<class Send> bool finish(Frame& frame,Send send){
        frame.count=0;
        for(unsigned i=0;i<used;++i){
            auto& b=batches[i];
            if(b.next!=b.previous){
                scratch.slot=i;scratch.count=0;
                for(const auto& span:b.next){
                    if(!expand(span,scratch.indices+scratch.count))return false;
                    scratch.count+=span.count;
                }
                const auto size=unsigned(sizeof(unsigned)*2+scratch.count*sizeof(uint32_t));
                send(scratch,size);bytes+=size;
                b.previous=b.next;
            }else ++hits;
            frame.groups[i]=b.group;triangles+=b.group.count/3;
        }
        frame.count=used;
        return true;
    }
};
}
