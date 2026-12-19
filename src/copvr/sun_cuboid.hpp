#pragma once
#include <cstdint>

namespace copvr::sunvolume {
// Two triangles per face, indexed into accum_direct::corners.
inline constexpr std::uint16_t faces[][3]={
    {3,2,1}, {3,1,0}, {7,6,5}, {5,6,4},
    {3,5,2}, {4,2,5}, {1,6,7}, {7,0,1},
    {5,3,0}, {7,5,0}, {1,4,6}, {2,4,1}
};
inline constexpr unsigned triangles=sizeof(faces)/sizeof(faces[0]);
inline constexpr unsigned indices=triangles*3;
static_assert(triangles==12);
} // namespace copvr::sunvolume
