#pragma once
#include <cstdint>
#include <vector>

namespace copvr::temporal {
// One world-space position per rendered vertex. The original index buffer
// and slide window preserve the silhouettes and gaps between the fingers.
struct Skin {
    uintptr_t owner;
    unsigned ib,first,count;
    std::vector<float> xyz;
};
}
