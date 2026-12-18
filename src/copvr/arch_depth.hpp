#pragma once
#include "material_stereo_plan.hpp"
#include <cmath>
#include <array>
namespace copvr::arch {
struct DepthRange {
    double low{1}, high{0};
    bool valid()const{return low>=0 && low<=high && high<=1;}
};
struct DepthProjector {
    double clip[2][4][4]{};
    // World-space boxes, no cross-frame bounds. Union BOTH eyes, including
    // the masked eye. A bad corner, near-plane crossing or far clip is a fence.
    DepthRange range(const double lo[3], const double hi[3])const{
        for(unsigned j=0;j<3;j++)
            if(!(lo[j]<=hi[j]&&lo[j]>=-1.e5&&hi[j]<=1.e5))return {};
        DepthRange out;
        for(auto& m:clip)for(unsigned i=0;i<8;i++){
            double z=m[3][2],w=m[3][3],az=std::abs(z),aw=std::abs(w);
            for(unsigned j=0;j<3;j++){
                double v=i&(1u<<j)?hi[j]+.05:lo[j]-.05;
                double a=m[j][2]*v,b=m[j][3]*v;
                z+=a;w+=b;az+=std::abs(a);aw+=std::abs(b);
            }
            const double ew=aw*2.e-6+1.e-9,ez=az*2.e-6+1.e-9;
            if(!(w>ew && z>ez && z+ez<w-ew))return {};
            // Include float projection error, clip conversion and depth quantization.
            const double low=(z-ez)/(w+ew)-1.e-5,high=(z+ez)/(w-ew)+1.e-5;
            if(!(low>0 && high<1 && low<=high))return {};
            out.low=std::min(out.low,low);out.high=std::max(out.high,high);
        }
        return out;
    }
};
struct OrderStats {unsigned candidates{}, swaps{}, paired{};};
struct Order {
    struct Entry {MaterialStereoStep step; const void* key; DepthRange z;};
    std::vector<Entry> scratch;
    // Insert only across strictly separated intervals. Overlap is deliberately
    // NOT a std::sort equivalence. Equal depth and stateful draws keep order.
    template<class Resolve> void apply(std::vector<MaterialStereoStep>& steps,Resolve resolve,OrderStats& stats){
        if(steps.size()<2)return;
        constexpr auto none=MaterialStereoStep::missing;
        scratch.clear();scratch.reserve(steps.size());
        for(auto step:steps){
            Entry e=resolve(step);
            if(!e.key||!e.z.valid()){scratch.push_back(e);continue;}
            ++stats.candidates;
            auto at=scratch.size();
            for(unsigned limit=24;at&&limit;--limit){
                auto& p=scratch[at-1];
                if(!p.key||!p.z.valid()||p.z.low<=e.z.high)break;
                --at;
            }
            // Two static single-eye draws of the same mesh can share a draw
            // once adjacent. Each eye still receives exactly one submission.
            if(at&&scratch[at-1].key==e.key&&scratch[at-1].z.valid()){
                auto& prev=scratch[at-1].step;
                if((prev.left==none)!=(step.left==none)&&(prev.right==none)!=(step.right==none)
                    &&(prev.left==none||prev.right==none)&&(step.left==none||step.right==none)){
                    if(prev.left==none)prev.left=step.left;else prev.right=step.right;
                    ++stats.paired;stats.swaps+=unsigned(scratch.size()-at);continue;
                }
            }
            stats.swaps+=unsigned(scratch.size()-at);
            scratch.insert(scratch.begin()+at,e);
        }
        steps.resize(scratch.size());
        for(std::size_t n=0;n<steps.size();n++)steps[n]=scratch[n].step;
    }
};
}
