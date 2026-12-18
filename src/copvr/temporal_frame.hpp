#pragma once
#include "skin_motion.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <unordered_set>
#include <unordered_map>

namespace copvr::temporal {
struct V {
    float x,y,z;
    V operator+(V b)const{return {x+b.x,y+b.y,z+b.z};}
    V operator-(V b)const{return {x-b.x,y-b.y,z-b.z};}
    V operator*(float s)const{return {x*s,y*s,z*s};}
    V cross(V b)const{return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    float dot(V b)const{return x*b.x+y*b.y+z*b.z;}
};
struct Basis {
    V x,y,z,o;
    V dir(V p)const{return x*p.x+y*p.y+z*p.z;}
    V inv(V p)const{return {x.dot(p),y.dot(p),z.dot(p)};}
    Basis relative(const Basis& b)const{return {inv(b.x),inv(b.y),inv(b.z),inv(b.o-o)};}
    static Basis read(const float* m){
        return {{m[0],m[1],m[2]},{m[4],m[5],m[6]},{m[8],m[9],m[10]},{m[12],m[13],m[14]}};
    }
};
struct Camera {
    float view[16],inverse[16],lens[4];
    // Resolve in eye space. Adding a 20 cm ray to a kilometre-scale
    // level position and transforming it back on the GPU loses subpixels.
    std::array<float,16> toPrevious(const Camera& prev)const{
        auto r=Basis::read(prev.inverse).relative(Basis::read(inverse));
        return {r.x.x,r.x.y,r.x.z,0,r.y.x,r.y.y,r.y.z,0,
                r.z.x,r.z.y,r.z.z,0,r.o.x,r.o.y,r.o.z,1};
    }
    void set(const float* iv,const float* v,const float* p){
        std::memcpy(view,v,sizeof view);std::memcpy(inverse,iv,sizeof inverse);
        lens[0]=p[0];lens[1]=p[5];lens[2]=p[8];lens[3]=p[9];
    }
};
struct BoneKey {
    uintptr_t owner;
    unsigned index;
    bool operator==(const BoneKey& b)const{return owner==b.owner&&index==b.index;}
};
struct Hash { size_t operator()(BoneKey b)const{return (b.owner>>4)^(size_t(b.index)*2654435761u);} };
// Reserved indices cannot collide with the renderer's 16-bit bone IDs.
inline constexpr unsigned equipmentKey=0x7fffffffu;
struct Volume {Basis box; V half;};
struct RigidMesh {
    uintptr_t owner;
    unsigned vb,ib,stride,first,count;
    bool compact;
    std::array<float,16> pose;
};
struct StrapVertex { V now,old; };
// Immutable detail mesh handles, plus only the three model rows already
// used by the color draw. Plant positions in the level do not change.
struct Wind {
    float wave[4]{},direction[2]{},quant{};
};
using GrassTransform=std::array<float,12>;
struct GrassDraw {
    unsigned vb,ib,base,first,count,variant;
    size_t start,instances;
};
struct Frame {
    unsigned id{},sources{},cameras{},serial{},position{};
    int64_t time{};
    float n{},f{},jitter[2]{};
    bool hardwareDepth{},active{},continuous{},taa{},stable{},warp{},skipWarp{};
    Basis app{},delta{};
    Camera camera[2]{};
    std::unordered_set<uintptr_t> owners,localModels;
    std::unordered_map<BoneKey,Volume,Hash> volumes;
    std::unordered_map<uintptr_t,RigidMesh> meshes;
    std::unordered_set<uintptr_t> meshOwners;
    std::array<std::vector<float>,16> straps;
    Wind winds[2]{};
    std::vector<GrassTransform> grass;
    std::vector<GrassDraw> grassDraws;
    void addGrass(unsigned variant,const float* wave,const float* wind,const float* constants,
                  unsigned vb,unsigned ib,unsigned base,unsigned first,unsigned count,
                  const float* rows,unsigned instances){
        if(!active || !warp || sources || !variant || variant>2 || !vb || !ib || !count ||
           count%3 || !instances || instances>64 || !rows || !wave || !wind || !constants)return;
        auto& state=winds[variant-1];
        std::memcpy(state.wave,wave,sizeof state.wave);
        state.direction[0]=wind[0];state.direction[1]=wind[2];state.quant=constants[0];
        // Wave detail has full scale before the distance fade. Keep a margin
        // for IPD and motion. Far foliage retains depth-based reprojection.
        const float radius=std::min(8.f,constants[2]-.8f);
        if(!continuous || !(radius>0) || grass.size()>=512 || grassDraws.size()>=64)return;
        const auto eye=Basis::read(camera[0].inverse).o;
        const size_t start=grass.size();
        for(unsigned i=0;i<instances && grass.size()<512;++i,rows+=16){
            const auto v=V{rows[3],rows[7],rows[11]}-eye;
            if(!(v.dot(v)<radius*radius))continue;
            grass.emplace_back();
            std::memcpy(grass.back().data(),rows,sizeof(GrassTransform));
        }
        if(grass.size()==start)return;
        if(!grassDraws.empty()){
            auto& prev=grassDraws.back();
            if(prev.vb==vb && prev.ib==ib && prev.base==base && prev.first==first &&
               prev.count==count && prev.variant==variant){
                prev.instances+=grass.size()-start;
                return;
            }
        }
        grassDraws.push_back({vb,ib,base,first,count,variant,start,grass.size()-start});
    }
    // Keep CPU positions with the sealed frame. The GL consumer cannot use
    // mutable animation data and the next palette can already be in flight.
    struct SkinPart {uintptr_t key; Skin data;};
    std::vector<SkinPart> skins;
    unsigned skinCount{},skinVertices{},localCount{},localVertices{};
    const Skin* findSkin(uintptr_t key)const{
        for(unsigned i=0;i<skinCount;++i)if(skins[i].key==key)return &skins[i].data;
        return nullptr;
    }
    float* addSkin(uintptr_t owner,uintptr_t part,unsigned ib,unsigned first,unsigned count,unsigned vertices,bool local=false){
        // Leave at least half the stream for hands even if heavily modded
        // clothing and held items happen to draw before the tracked palette.
        if(local && (vertices>32768-localVertices || localCount>=16))return nullptr;
        if(!owner || !part || !ib || !count || count%3 || !vertices ||
           vertices>65536-skinVertices || skinCount>=32 || findSkin(part))return nullptr;
        if(skins.size()==skinCount)skins.emplace_back();
        auto& entry=skins[skinCount++];
        entry.key=part;
        auto& s=entry.data;
        s.owner=owner;s.ib=ib;s.first=first;s.count=count;
        s.xyz.resize(size_t(vertices)*3);
        skinVertices+=vertices;
        if(local){localVertices+=vertices;++localCount;}
        return s.xyz.data();
    }
    // Late UI is rendered per eye, but each 3D triangle has one world pose.
    // Allocate before emitting it, so a second eye cannot overwrite the first.
    float* latePoints(unsigned frame,unsigned slot,unsigned vertices){
        if(!active || id!=frame || !warp || !slot || slot>straps.size() ||
           !vertices || vertices%3 || vertices>3072)return nullptr;
        auto& points=straps[slot-1];
        if(!points.empty())return nullptr;
        points.resize(size_t(vertices)*3);
        return points.data();
    }
    void reset(){
        skinCount=skinVertices=localCount=localVertices=0;
        localModels.clear();
        grass.clear();grassDraws.clear();winds[0]=winds[1]=Wind{};
        sources=cameras=position=0;
        hardwareDepth=active=continuous=taa=stable=warp=skipWarp=false;
        jitter[0]=jitter[1]=0.f;
        owners.clear();volumes.clear();meshes.clear();meshOwners.clear();
        for(auto& strap:straps)strap.clear();
    }
    bool setSource(unsigned eye,unsigned positionArray,unsigned depthArray){
        // A sealed submission holds one layered texture for both eyes. A
        // changed handle or depth encoding cannot describe a stereo pair.
        const unsigned array=depthArray?depthArray:positionArray;
        if(!active || eye>1 || !array || (sources && (array!=position || hardwareDepth!=(depthArray!=0)))){
            active=false;
            return false;
        }
        position=array;hardwareDepth=depthArray!=0;sources|=1u<<eye;
        return true;
    }
    void checkProjection(const Frame& prev,unsigned eye){
        for(int i=0;i<4;++i){
            if(!(std::abs(prev.camera[eye].lens[i]-camera[eye].lens[i])<=.001f)){
                continuous=skipWarp=false;
                break;
            }
        }
    }
    void sequence(const Frame& prev,bool valid,unsigned phase,unsigned width,unsigned height,
                  float displayHz=72.f,unsigned warpRevision=1){
        delta=prev.app.relative(app);
        const bool pair=valid && id-prev.id==1 && serial==prev.serial && time>prev.time &&
            delta.o.dot(delta.o)<.75f*.75f && delta.x.x+delta.y.y+delta.z.z>2.93f;
        // AppSW expects two display periods per source frame. A gap of
        // three or more produces a displacement too long for extrapolation.
        // Leave headroom for fluctuations in predicted display times.
        const bool gap=pair && warp && double(time-prev.time)*displayHz>2.6e9;
        continuous=pair && !gap && time-prev.time<100000000;
        skipWarp=gap && warpRevision>=2;
        checkProjection(prev,0);
        jitter[0]=jitter[1]=0.f;
        if(taa && !stable && continuous && width && height) {
            static constexpr float pattern[4][2]={{-.375f,-.125f},{.125f,-.375f},{.375f,.125f},{-.125f,.375f}};
            jitter[0]=2.f*pattern[phase%4][0]/width;
            jitter[1]=2.f*pattern[phase%4][1]/height;
        }
    }
};
// Return the length of the opaque wrist prefix. Slots 5..7 are sleeve
// bands, 9..13 the watch case. Keep glass (8,14) on the strict late path.
inline unsigned strapVertices(const Frame& f,const Frame& prev,std::vector<StrapVertex>& output){
    output.clear();
    if(!f.continuous)return 0;
    auto append=[&](size_t slot){
        const auto& a=f.straps[slot];
        const auto& b=prev.straps[slot];
        if(a.empty() || a.size()!=b.size() || a.size()%9!=0)return;
        const size_t start=output.size();
        for(size_t i=0;i<a.size();i+=3){
            V now{a[i],a[i+1],a[i+2]},old{b[i],b[i+1],b[i+2]};
            auto d=now-old;
            if(!(d.dot(d)<1.44f)){ output.resize(start); break; }
            output.push_back({now,old});
        }
    };
    auto wrist=[](size_t id){return (id>=5 && id<=7) || (id>=9 && id<=13);};
    for(size_t i=0;i<f.straps.size();++i)if(wrist(i+1))append(i);
    const unsigned count=unsigned(output.size());
    for(size_t i=0;i<f.straps.size();++i)if(!wrist(i+1))append(i);
    return count;
}
struct SkinDraw {unsigned ib,first,count;size_t offset;uintptr_t owner;};
inline void appendSkins(const Frame& f,const Frame& prev,std::vector<StrapVertex>& output,
    std::vector<SkinDraw>& draws){
    draws.clear();
    if(!f.continuous)return;
    for(unsigned i=0;i<f.skinCount;++i){
        const auto& a=f.skins[i].data;
        const auto* b=prev.findSkin(f.skins[i].key);
        // Vertex correspondence is independent of the current LOD window.
        if(!b || a.owner!=b->owner || a.ib!=b->ib || a.xyz.size()!=b->xyz.size())continue;
        const size_t start=output.size();
        for(size_t j=0;j<a.xyz.size();j+=3){
            V now{a.xyz[j],a.xyz[j+1],a.xyz[j+2]},old{b->xyz[j],b->xyz[j+1],b->xyz[j+2]};
            auto d=now-old;
            // Do not extrapolate a newly tracked hand across the whole screen.
            if(!(d.dot(d)<1.44f)){ output.resize(start); break; }
            output.push_back({now,old});
        }
        if(output.size()>start)draws.push_back({a.ib,a.first,a.count,start*sizeof(StrapVertex),a.owner});
    }
}
struct Instance { float data[28]; };
struct MeshDraw {const RigidMesh* mesh; const RigidMesh* old;};
inline void matchMeshes(const Frame& frame,const Frame& prev,std::vector<MeshDraw>& draws){
    draws.clear();
    if(!frame.continuous)return;
    for(const auto& item:frame.meshes){
        auto it=prev.meshes.find(item.first);
        if(it==prev.meshes.end())continue;
        const auto& mesh=item.second;
        const auto& old=it->second;
        if(old.owner!=mesh.owner || old.vb!=mesh.vb || old.ib!=mesh.ib ||
           old.stride!=mesh.stride || old.compact!=mesh.compact)continue;
        auto d=Basis::read(mesh.pose.data()).o-Basis::read(old.pose.data()).o;
        if(d.dot(d)<1.44f)draws.push_back({&mesh,&old});
    }
}
inline void instances(const Frame& frame,const Frame& prev,std::vector<Instance>& out,
                      const std::vector<SkinDraw>& skins,const std::vector<MeshDraw>& meshes){
    out.clear();
    if(!frame.continuous)return;
    for(const auto& item:frame.volumes){
        auto it=prev.volumes.find(item.first);
        if(it==prev.volumes.end()) continue;
        auto& a=item.second.box;auto b=it->second.box;
        // Keep the measured bounds as a fallback at the silhouette. The
        // downsampled foreground may touch the footprint but miss its center.
        const auto owner=item.first.owner;
        const bool rigid=frame.meshOwners.count(owner)!=0;
        const bool replayed=std::any_of(skins.begin(),skins.end(),
            [&](const SkinDraw& draw){return draw.owner==owner;}) ||
            ((rigid || frame.localModels.count(owner)) && std::any_of(meshes.begin(),meshes.end(),
                [&](const MeshDraw& draw){return draw.mesh->owner==owner;}));
        if(item.first.index!=equipmentKey && rigid && replayed)continue;
        {
            // Recover the previous scale for both rig bones and rigid gear.
            auto ratio=[](float oldSize,float newSize){
                return newSize>.0001f ? std::clamp(oldSize/newSize,.5f,2.f) : 1.f;
            };
            auto h=item.second.half,old=it->second.half;
            b.x=b.x*ratio(old.x,h.x); b.y=b.y*ratio(old.y,h.y); b.z=b.z*ratio(old.z,h.z);
        }
        auto d=b.o-a.o;
        if(!(d.dot(d)<1.44f)) continue;
        // Owner zero is reserved for rigid wrist accessories. Their late UI
        // geometry needs depth even on frames with no measurable movement.
        const bool wrist=item.first.owner==0;
        auto unchanged=[](V u,V v){return (u-v).dot(u-v)<1.e-8f;};
        if(!wrist && item.first.index!=equipmentKey && d.dot(d)<1.e-10f &&
           unchanged(a.x,b.x) && unchanged(a.y,b.y) && unchanged(a.z,b.z))continue;
        auto h=item.second.half;
        // The last lane selects the shader's coverage rule. A replayed
        // surface only needs a fallback at an unconfirmed silhouette.
        const bool gear=item.first.index==equipmentKey;
        const float kind=wrist ? 1.f : replayed ? (gear?4.f:3.f) : (gear?2.f:0.f);
        // Current axes and half sizes, followed by last frame's axes.
        out.push_back({{a.x.x,a.x.y,a.x.z,h.x,a.y.x,a.y.y,a.y.z,h.y,a.z.x,a.z.y,a.z.z,h.z,
            b.x.x,b.x.y,b.x.z,b.o.x,b.y.x,b.y.y,b.y.z,b.o.y,b.z.x,b.z.y,b.z.z,b.o.z,a.o.x,a.o.y,a.o.z,kind}});
    }
}
}
