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
        std::size_t bestL=none,bestR=none,bestCost=none;
        for(std::size_t dl=0;dl<=lookahead&&l+dl<left.size();++dl)
            for(std::size_t dr=0;dr<=lookahead&&r+dr<right.size();++dr)
                if(dl+dr<bestCost&&same(left[l+dl],right[r+dr])){bestL=l+dl;bestR=r+dr;bestCost=dl+dr;}
        if(bestL==none){output.push_back({l++,none});continue;}
        while(l<bestL)output.push_back({l++,none});while(r<bestR)output.push_back({none,r++});
    }
    while(l<left.size())output.push_back({l++,none});while(r<right.size())output.push_back({none,r++});
}
}
