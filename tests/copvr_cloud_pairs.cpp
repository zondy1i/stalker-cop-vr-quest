#include "copvr/sky_visibility.hpp"
#include "copvr/terrain_pairs.hpp"
#include <cassert>
#include <vector>

struct SamplerRecord { unsigned type, v1, v2, v3; };
int main()
{
    using copvr::sky::sameSamplers;
    std::vector<SamplerRecord> s;
    assert(!sameSamplers(s,0,1));
    s={{0,0,7,3},{1,1,1,0},{2,3,1,2},{2,1,1,2},{2,3,2,16},{2,1,2,16},{2,2,2,4}};
    assert(sameSamplers(s,1,3));
    assert(sameSamplers(s,3,1));
    assert(!sameSamplers(s,1,1));
    assert(!sameSamplers(s,1,2));
    assert(!sameSamplers(s,1,0));
    assert(!sameSamplers(s,1,32));
    s[4].v3=8;
    assert(!sameSamplers(s,1,3));
    s[4].v3=16;
    std::swap(s[2],s[4]);
    assert(!sameSamplers(s,1,3));
    std::swap(s[2],s[4]);
    s.push_back({2,3,3,1});
    assert(!sameSamplers(s,1,3));
    s.push_back({2,1,3,1});
    assert(sameSamplers(s,1,3));
    // A mod having the same public sampler names must remain untouched.
    std::string source="#ifndef COMMON_H\n#define COMMON_H\n#endif\nTexture2D s_clouds0; Texture2D s_clouds1;";
    const auto original=source;
    assert(!copvr::sky::reuseClouds(source) && source==original);
    assert(!copvr::terrain::pairLayers(source) && source==original);
}
