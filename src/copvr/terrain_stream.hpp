#pragma once
#include "terrain_occlusion_level.hpp"
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace copvr::terrainstream {
namespace occ=terrainocclusion;
constexpr unsigned stride=32;
constexpr unsigned maxBytes=8u*1024u*1024u;

// A byte-for-byte copy of the original static vertex layout. Only keep
// offsets after the level upload. The range ordering never changes.
struct Staging {
    struct Slot {
        unsigned base{};
        bool copied{},bound{};
    };
    std::vector<Slot> slots;
    std::unique_ptr<unsigned char[]> bytes;
    unsigned size{};

    void begin(const occ::Level& level){
        *this=Staging{};
        if(level.ranges.empty() || level.ranges.size()>4096)return;
        unsigned n=0;
        for(const auto& r:level.ranges){
            if(!r.vertices || r.vertices>(maxBytes-n)/stride)return;
            n+=r.vertices*stride;
        }
        bytes.reset(new (std::nothrow) unsigned char[n]);
        if(!bytes)return;
        slots.reserve(level.ranges.size());
        for(const auto& r:level.ranges){
            slots.push_back({size/stride,false,false});
            size+=r.vertices*stride;
        }
    }
    void copy(const occ::Level& level,unsigned buffer,const unsigned char* input,unsigned count,unsigned pitch){
        if(!bytes || !input || pitch!=stride || level.ranges.size()!=slots.size())return;
        for(size_t i=0;i<slots.size();++i){
            const auto& row=level.ranges[i];
            if(row.vb!=buffer || row.base>count || row.vertices>count-row.base)continue;
            auto& out=slots[i];
            if(out.base>size/stride || row.vertices>size/stride-out.base)continue;
            std::memcpy(bytes.get()+size_t(out.base)*stride,input+size_t(row.base)*stride,size_t(row.vertices)*stride);
            out.copied=true;
        }
    }
    bool ready()const{
        if(!bytes || slots.empty())return false;
        bool any=false;
        for(const auto& slot:slots){
            if(!slot.copied)return false;
            any|=slot.bound;
        }
        return any;
    }
    const Slot* lookup(size_t n)const{
        return n<slots.size() && slots[n].bound && slots[n].copied ? &slots[n] : nullptr;
    }
};

inline bool acceptsWindow(const occ::Range& row,unsigned first,unsigned vertices,unsigned tris){
    if(!vertices || vertices>row.vertices || !tris || tris>row.count/3 ||
        first<row.first || first-row.first>row.count-tris*3)return false;
    return row.source.indices.size()==row.count;
}
} // namespace copvr::terrainstream
