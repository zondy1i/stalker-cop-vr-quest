#include "copvr/vertex_array_cache.hpp"
#include <cassert>
#include <random>
#include <cstdio>

using namespace copvr::vertexarrays;
struct Description
{
    unsigned elements{};
    bool clientArrays{};
};
struct Key
{
    const void* decl;
    unsigned vb, ib, stride, baseVertex;
    bool operator==(const Key&) const = default;
};

int main()
{
    unsigned layout[256]{};
    RecentBindings<Key> recent;
    Key first{layout, 1, 2, 12, 0};
    recent.remember(first, 77);
    assert(recent.lookup(first) == 77);
    for (Key key : {Key{layout+1, 1, 2, 12, 0}, Key{layout, 2, 2, 12, 0},
        Key{layout, 1, 3, 12, 0}, Key{layout, 1, 2, 16, 0}, Key{layout, 1, 2, 12, 9}})
        assert(recent.lookup(key) == 0);
    recent.clear();
    assert(recent.lookup(first) == 0);

    // Check default VAO, slot collisions, rehash, recycled names and changes
    // to existing bindings. A cold draw must still ask the GL owner once.
    ValidatedArrays<Description> cache;
    std::unordered_map<unsigned, Description> reference;
    for (unsigned i = 0; i < 8192; ++i)
    {
        const Description record{i+1, bool(i%3)};
        cache.emplace(i, record);
        reference.emplace(i, record);
    }
    for (auto& pair : reference)
        assert(cache[pair.first].elements == pair.second.elements);
    std::mt19937 rng{0x362a};
    unsigned validations{};
    for (unsigned i = 0; i < 500000; ++i)
    {
        const unsigned id = i%17 == 0 ? 0 : (rng() % 600) * (i%2 ? 128u : 1u);
        if (i%13853 == 0)
        {
            cache.clear();
            reference.clear();
        }
        if (i%7 == 0)
        {
            cache.erase(id);
            reference.erase(id);
        }
        assert(cache.count(id) == bool(reference.count(id)));
        if (!cache.count(id))
        {
            ++validations;
            const Description data{unsigned(rng()), bool(i%13)};
            cache.emplace(id, data);
            reference.emplace(id, data);
        }
        if (i%11 == 0)
        {
            cache[id].elements = i;
            reference[id].elements = i;
        }
        if (i%16 == 0)
        {
            cache[id].clientArrays = true;
            reference[id].clientArrays = true;
        }
        assert(cache.at(id).elements == reference.at(id).elements);
        assert(cache[id].clientArrays == reference[id].clientArrays);
        assert(cache[id].elements == reference[id].elements);

        Key key{layout+(id%256), id, id+1, 16, i%131};
        const auto name = id+7;
        const auto hit = recent.lookup(key);
        assert(!hit || hit == name);
        recent.remember(key, name);
        assert(recent.lookup(key) == name);
        if (i%71 == 0)
        {
            recent.clear();
            assert(!recent.lookup(key));
        }
    }
    cache.clear();
    assert(cache.empty() && !cache.count(0));
    std::printf("PASS 500000 VAO operations, %u validations\n", validations);
}
