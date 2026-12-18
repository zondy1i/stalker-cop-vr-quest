#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace copvr {
// Values own their immutable data. Keys may contain identity tokens, but an
// evicted/dead owner's memory is never dereferenced through this cache.
template<class Key,class Value,std::size_t Capacity=4> class HandRigMetadataCache {
    static_assert(Capacity>0,"A rig cache needs at least one slot");
    struct Entry { bool active=false; Key key{}; Value value{}; std::uint64_t used=0; };
    std::array<Entry,Capacity> entries{};
    std::uint64_t clock=0;
public:
    template<class Build> const Value& get(const Key& key,Build build) {
        for(auto& entry:entries)if(entry.active&&entry.key==key) {
            entry.used=++clock;return entry.value;
        }
        auto* slot=&entries[0];
        for(auto& entry:entries) {
            if(!entry.active) { slot=&entry;break; }
            if(entry.used<slot->used)slot=&entry;
        }
        Value value=build();
        slot->value=std::move(value);slot->key=key;slot->active=true;slot->used=++clock;
        return slot->value;
    }
    void clear() { for(auto& entry:entries)entry=Entry{};clock=0; }
    std::size_t size() const { std::size_t result=0;for(const auto& entry:entries)if(entry.active)++result;return result; }
};
}
