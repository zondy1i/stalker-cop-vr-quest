#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace copvr {
// These two draw lists are only iterated in insertion order. Do not use this
// for B2F, lights, HUD or any of the engine's key-ordered traversal maps.
template<class Pass, class Items>
class PassBuckets {
public:
    struct value_type {
        Pass* first{};
        Items second{};
    };
private:
    // Recycle constructed item vectors by insertion index, just like the
    // fixed map. The graph clears item vectors and SSA before recycling.
    std::vector<value_type> entries;
    std::vector<std::uint32_t> slots;
    static constexpr std::uint32_t unused=~std::uint32_t{};
    std::size_t active{};

    static std::size_t bucket(Pass* pass,std::size_t mask){
        const auto key=std::uint64_t(reinterpret_cast<std::uintptr_t>(pass));
        return std::size_t((key*0x9E3779B97F4A7C15ULL)>>32)&mask;
    }
    void grow(){
        const std::size_t n=slots.empty()?64:slots.size()*2;
        slots.assign(n,unused);
        entries.reserve(n/2);
        for(std::size_t i=0;i<active;++i){
            auto pos=bucket(entries[i].first,n-1);
            while(slots[pos]!=unused)pos=(pos+1)&(n-1);
            slots[pos]=std::uint32_t(i);
        }
    }
public:
    Items& operator[](Pass* key){
        if(slots.empty())grow();
        const auto mask=slots.size()-1;
        auto pos=bucket(key,mask);
        for(;;){
            const auto idx=slots[pos];
            if(idx==unused)break;
            if(entries[idx].first==key)return entries[idx].second;
            pos=(pos+1)&mask;
        }
        if(active*2>=slots.size()){
            grow();
            pos=bucket(key,slots.size()-1);
            while(slots[pos]!=unused)pos=(pos+1)&(slots.size()-1);
        }
        if(active==entries.size())entries.emplace_back();
        auto& dst=entries[active];
        dst.first=key;
        slots[pos]=std::uint32_t(active++);
        return dst.second;
    }
    std::size_t size() const {return active;}
    bool empty() const {return active==0;}
    auto begin(){return entries.begin();}
    auto end(){return entries.begin()+active;}
    value_type& at_index(std::size_t i){return entries[i];}
    template<class Pointers>
    void get_any_p(Pointers& out){
        if(!active)return;
        out.resize(active);
        for(std::size_t i=0;i<active;++i)out[i]=&entries[i];
    }
    void clear(){
        if(active)std::fill(slots.begin(),slots.end(),unused);
        active=0;
    }
    void swap_storage(PassBuckets& other) noexcept {
        slots.swap(other.slots);
        entries.swap(other.entries);
        std::swap(active,other.active);
    }
    void destroy(){
        PassBuckets emptyMap;
        swap_storage(emptyMap);
    }
};
}
