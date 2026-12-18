#pragma once
#include <cstdint>
namespace copvr {
inline const char* gpuTimestampError(std::uint64_t begin,std::uint64_t end,bool disjoint,
    bool frameTotal,std::uint64_t frameBegin=0,std::uint64_t frameEnd=0,bool frameValid=false) {
    if(disjoint)return "disjoint";
    if(!begin||!end)return "zero_timestamp";
    if(end<=begin)return "nonincreasing_timestamp";
    if(!frameTotal) {
        if(!frameValid)return "missing_valid_frame_bounds";
        if(begin<frameBegin||end>frameEnd)return "outside_enclosing_frame";
    }
    return "";
}
}
