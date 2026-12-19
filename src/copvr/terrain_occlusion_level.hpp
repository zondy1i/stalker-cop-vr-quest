#pragma once
#include "copvr/terrain_occlusion.hpp"
#include <chrono>
#include <memory>
#include <unordered_map>
#include <string_view>
#include <cctype>

namespace copvr::terrainocclusion {
inline bool option(const char* args,const char* token){
    std::string_view text(args?args:""),word(token);
    for(size_t p=0;!word.empty()&&(p=text.find(word,p))!=text.npos;p+=word.size())
        if((!p||std::isspace(static_cast<unsigned char>(text[p-1])))&&
           (p+word.size()==text.size()||std::isspace(static_cast<unsigned char>(text[p+word.size()]))))
            return true;
    return false;
}
struct Range {
    Id visual{},vb{},base{},vertices{},ib{},first{},count{};
    const void* geometry{};
    Source source;
};
struct PointKey {
    Id x,y,z;
    bool operator==(const PointKey& b)const{return x==b.x&&y==b.y&&z==b.z;}
    struct Hash {
        size_t operator()(const PointKey& p)const{
            return (p.x*0x85ebca6bu)^(p.y*0xc2b2ae35u)^(p.z*0x9e3779b1u);
        }
    };
};
struct Level {
    std::unordered_map<PointKey,Id,PointKey::Hash> keys;
    std::vector<Range> ranges;
    std::unordered_map<const void*,size_t> bindings;
    std::unique_ptr<Screen[]> screens;
    unsigned reserved{},subpixelBits{};
    void clear(){*this=Level{};}
    void add(Id visual,const Id* meta){
        const auto n=meta[2],m=meta[5];
        if(!n||n>Limits::maxLocal||!m||m%3||m>300000||ranges.size()>=4096)return;
        unsigned bytes=n*sizeof(Position)+m*sizeof(Index);
        if(bytes>8u*1024u*1024u-reserved)return;
        reserved+=bytes;
        ranges.push_back({visual,meta[0],meta[1],n,meta[3],meta[4],m,nullptr,{}});
    }
    void copyVertices(Id buffer,const unsigned char* bytes,Id count,unsigned stride){
        static_assert(sizeof(Point)==12 && sizeof(PointKey)==12);
        if(!bytes||stride!=32)return;
        for(auto& row:ranges){
            if(row.vb!=buffer||row.base>count||row.vertices>count-row.base)continue;
            Box box;
            auto& out=row.source.vertices;
            out.reserve(row.vertices);
            for(unsigned k=0;k<row.vertices;k++){
                const auto* at=bytes+size_t(row.base+k)*stride;
                Point p;std::memcpy(&p,at,sizeof p);
                if(!bounded(p,1200.f)){out.clear();break;}
                PointKey key;std::memcpy(&key,at,sizeof key);
                const auto id=keys.try_emplace(key,Id(keys.size()+1)).first->second;
                out.push_back({p,id});box.add(p);
            }
            row.source.box=box.bounds();
        }
    }
    void copyIndices(Id buffer,const unsigned char* bytes,Id count){
        if(!bytes)return;
        for(auto& row:ranges){
            if(row.ib!=buffer||row.first>count||row.count>count-row.first)continue;
            auto& out=row.source.indices;
            out.resize(row.count);
            std::memcpy(out.data(),bytes+size_t(row.first)*sizeof(Index),row.count*sizeof(Index));
            if(*std::max_element(out.begin(),out.end())>=row.vertices)out.clear();
        }
    }
    void bind(size_t n,const void* visual,const void* geometry){
        auto& row=ranges[n];
        if(!visual||!geometry||row.source.vertices.size()!=row.vertices||row.source.indices.size()!=row.count)return;
        row.geometry=geometry;
        bindings.emplace(visual,n);
    }
    void finish(){
        decltype(keys){}.swap(keys);
        if(bindings.empty()){clear();return;}
        screens=std::make_unique<Screen[]>(2);
    }
};
inline Level level;

// One instance lives solely in the main stereo G-buffer invocation. Neither
// shadow maps nor HUD, grass, optics or subsequent views can contribute.
struct Run {
    Screen* screens{};
    unsigned stamp{},program{},attempts{},skipped{},triangles{};
    bool measure{},started{},closed{};
    double cpuMs{};
    static double clock(){
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void begin(Screen* storage,const Camera (&eyes)[2],bool stats,bool extended=false){
        screens=storage;measure=stats;
        const double t=measure?clock():0.;
        for(int i=0;i<2;++i)screens[i].reset(eyes[i],extended);
        if(measure)cpuMs+=clock()-t;
    }
    bool submitGroup(unsigned epoch,unsigned shader){
        if(!screens||closed||!shader)return false;
        if(!started){stamp=epoch;program=shader;started=true;}
        if(epoch!=stamp){screens=nullptr;return false;}
        return shader==program;
    }
    bool seal(unsigned epoch){
        if(!screens||!started)return false;
        if(stamp!=epoch){screens=nullptr;return false;}
        if(!closed){
            const double t=measure?clock():0.;
            screens[0].seal();screens[1].seal();closed=true;
            if(measure)cpuMs+=clock()-t;
        }
        return screens[0].ready||screens[1].ready;
    }
    bool hidden(const Bounds& box,unsigned mask,unsigned primitives){
        if(!screens||!closed||!mask||mask>3||!primitives)return false;
        const double t=measure?clock():0.;
        bool omit=(!(mask&1)||screens[0].hidden(box))&&(!(mask&2)||screens[1].hidden(box));
        if(measure){
            ++attempts;
            if(omit){++skipped;triangles+=primitives;}
            cpuMs+=clock()-t;
        }
        return omit;
    }
};
}
