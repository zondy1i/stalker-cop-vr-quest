#pragma once
#include <algorithm>
#include <cstddef>
#include <limits>
#include <vector>
namespace copvr {
struct MaterialStereoStep {static constexpr std::size_t missing=std::numeric_limits<std::size_t>::max();std::size_t left{missing},right{missing};};
// Linear bounded-lookahead merge of material runs. No leaf hashes/allocations.
// Both projections reproduce their exact original order, including duplicates.
template<class Runs,class Same>
void materialStereoPlan(const Runs& left,const Runs& right,std::vector<MaterialStereoStep>& output,Same same,std::size_t lookahead=8){
    constexpr auto none=MaterialStereoStep::missing;output.clear();output.reserve(left.size()+right.size());
    std::size_t l=0,r=0;
    while(l<left.size()&&r<right.size()){
        if(same(left[l],right[r])){output.push_back({l++,r++});continue;}
        // Search in increasing total skips. The first hit wins, with fewer
        // skipped left runs breaking ties exactly as in the row-major search.
        const auto dl=std::min(lookahead,left.size()-1-l);
        const auto dr=std::min(lookahead,right.size()-1-r);
        bool paired=false;
        for(std::size_t cost=1;!paired&&cost<=dl+dr;++cost){
            const auto upper=std::min(dl,cost);
            for(std::size_t x=cost>dr?cost-dr:0;x<=upper;++x){
                if(!same(left[l+x],right[r+(cost-x)]))continue;
                for(std::size_t i=0;i<x;++i)output.push_back({l++,none});
                for(std::size_t i=0;i<cost-x;++i)output.push_back({none,r++});
                output.push_back({l++,r++});paired=true;break;
            }
        }
        if(!paired)output.push_back({l++,none});
    }
    while(l<left.size())output.push_back({l++,none});
    while(r<right.size())output.push_back({none,r++});
}
}
