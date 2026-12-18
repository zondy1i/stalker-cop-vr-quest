#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace copvr::npc_audio {
// The append-only owner holds both interned strings. Never retain a reference
// to the vector element itself; vector growth relocates it.
struct Key {
    const void* clip;
    const void* voice;
    unsigned count,type;
    bool operator==(const Key& o)const noexcept{
        return clip==o.clip && voice==o.voice && count==o.count && type==o.type;
    }
};
struct Hash {
    size_t operator()(const Key& k)const noexcept{
        std::uint64_t h=std::uint64_t(reinterpret_cast<std::uintptr_t>(k.clip));
        h=h*0x9e3779b97f4a7c15ull+reinterpret_cast<std::uintptr_t>(k.voice);
        h=(h^(h>>27))*0xbf58476d1ce4e5b9ull+((std::uint64_t(k.type)<<32)|k.count);
        return size_t(h^(h>>31));
    }
};
template<class Params> Key key(const Params& p){
    return {p.m_sound_prefix._get(),p.m_sound_player_prefix._get(),p.m_max_count,unsigned(p.m_type)};
}
class Index {
    std::unordered_map<Key,size_t,Hash> entries;
    size_t covered{};
public:
    template<class Pairs,class Params>
    size_t find(const Pairs& rows,const Params& params){
        // Catch up after ordinary inserts, including the final add on a miss.
        if(covered>rows.size()){entries.clear();covered=0;}
        while(covered<rows.size()){
            entries.emplace(key(rows[covered].first),covered);
            ++covered;
        }
        const auto it=entries.find(key(params));
        if(it==entries.end())return rows.size();
        return it->second;
    }
};
}
