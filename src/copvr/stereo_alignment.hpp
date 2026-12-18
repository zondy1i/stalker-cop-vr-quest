#pragma once
#include "material_stereo_plan.hpp"
#include <cstdint>

namespace copvr {
// Identity is only a lookup key. The caller still checks pass state, type
// and selected LOD before assigning nonzero benefit to a candidate.
struct StereoKey {
    std::uintptr_t object;
    unsigned pass;
    bool operator==(StereoKey b) const { return object==b.object && pass==b.pass; }
};

// Each right-side identity occurs at most once (otherwise use the legacy
// planner). Weighted common subsequence then reduces to a maximum-weight
// increasing subsequence of right indices. The two projections never reorder
// anything, even for equal SSA, missing runs and repeated left identities.
class StereoAlignment {
    using Step=MaterialStereoStep;
    static constexpr auto none=Step::missing;
    struct Slot { StereoKey key{}; std::size_t index{}; unsigned generation{}; };
    struct Link { Step pair; std::size_t previous,score,count; };
    std::vector<Slot> slots;
    std::vector<Link> chain;
    std::vector<std::size_t> maxima;
    unsigned generation{};
    Slot& lookup(StereoKey key) {
        const auto mask=slots.size()-1;
        auto h=std::uint64_t(key.object) ^ (std::uint64_t(key.pass)*0x9e3779b97f4a7c15ull);
        h=(h^(h>>30))*0xbf58476d1ce4e5b9ull;
        std::size_t pos=(h^(h>>27))&mask;
        while(slots[pos].generation==generation && !(slots[pos].key==key)) pos=(pos+1)&mask;
        return slots[pos];
    }
    bool better(std::size_t a,std::size_t b) const {
        return chain[a].score>chain[b].score ||
            (chain[a].score==chain[b].score && chain[a].count>chain[b].count);
    }
    std::size_t best(std::size_t end) const {
        std::size_t found=0;
        for(;end;end&=end-1) if(better(maxima[end],found))found=maxima[end];
        return found;
    }
public:
    // weight(i,j) is bounded by the number of submitted leaves in a run.
    // Zero rejects an identity. For unique material maps the sum is bounded
    // by the number of visible leaves. No allocation after reaching high water.
    template<class LeftKey,class RightKey,class Weight>
    bool plan(std::size_t nl,std::size_t nr,std::vector<Step>& out,
        LeftKey left,RightKey right,Weight weight) {
        out.clear();
        if(nl>65536 || nr>65536)return false;
        std::size_t cap=8;
        while(cap<nr*2)cap*=2;
        if(slots.size()<cap)slots.resize(cap);
        if(!++generation){for(auto& s:slots)s.generation=0; ++generation;}
        for(std::size_t j=0;j<nr;++j){
            auto key=right(j);
            auto& s=lookup(key);
            if(s.generation==generation)return false;
            s={key,j,generation};
        }
        maxima.assign(nr+1,0);
        chain.clear();chain.reserve(nl+1);
        chain.push_back({{},0,0,0});
        for(std::size_t i=0;i<nl;++i){
            const auto& s=lookup(left(i));
            if(s.generation!=generation)continue;
            const auto j=s.index;
            const std::size_t benefit=weight(i,j);
            if(!benefit)continue;
            const auto prev=best(j);
            const auto id=chain.size();
            chain.push_back({{i,j},prev,chain[prev].score+benefit,chain[prev].count+1});
            for(auto p=j+1;p<=nr;p+=p&-p)
                if(better(id,maxima[p]))maxima[p]=id;
        }
        auto end=best(nr);
        out.resize(nl+nr-chain[end].count);
        auto k=out.size();
        for(;;){
            const auto& node=chain[end];
            const auto l=end?node.pair.left+1:0, r=end?node.pair.right+1:0;
            while(nr>r)out[--k]={none,--nr};
            while(nl>l)out[--k]={--nl,none};
            if(!end)break;
            out[--k]=node.pair;
            --nl;--nr;
            end=node.previous;
        }
        return true;
    }
};
}
