#pragma once
#include <algorithm>
#include <vector>

namespace copvr
{
// Owned by one render graph. Object positions and the view are sampled
// afresh for each sort, including the other eye and shadow frusta.
template<class Spatial>
class RenderableOrder
{
    struct Key
    {
        Spatial* object;
        float distance;
    };
    std::vector<Key> keys;

public:
    template<class List, class Distance>
    void sort(List& objects, Distance distance)
    {
        const auto count = objects.size();
        if (count < 2)
            return;

        keys.clear();
        keys.reserve(count);
        for (auto* object : objects)
            keys.push_back({object, distance(object)});

        // Same input permutation and strict comparison as the pointer sort.
        // Ties affect the rotating light-tracking index, so don't re-key them.
        std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b)
        {
            return a.distance < b.distance;
        });
        auto out = objects.begin();
        for (const auto& key : keys)
            *out++ = key.object;
    }
};
}
