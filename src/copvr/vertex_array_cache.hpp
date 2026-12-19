#pragma once
#include <array>
#include <cstdint>
#include <unordered_map>

namespace copvr::vertexarrays {
// Non-owning front for immutable GL bindings. A collision is just a miss:
// the full key, including vertex stride and base, must match. Only the
// existing renderer map owns names and performs deletion.
template<class Key>
class RecentBindings
{
    struct Slot { Key key{}; unsigned name{}; };
    std::array<Slot,128> slots{};
    Slot& slot(const Key& key)
    {
        const auto group = unsigned(reinterpret_cast<std::uintptr_t>(key.decl) >> 5);
        const std::uint32_t mix = group + key.vb * 31u + key.ib * 17u + key.baseVertex;
        return slots[(mix * 0x9e3779b9u) >> 25];
    }
public:
    unsigned lookup(const Key& key)
    {
        const auto& hit = slot(key);
        return hit.name && hit.key == key ? hit.name : 0;
    }
    void remember(const Key& key, unsigned name) { slot(key) = {key, name}; }
    void clear() { slots.fill({}); }
};

// On the GL producer a single indexed draw checks the same description
// several times. Cache the address, never a copy of the EBO/client state.
// Rehash preserves references to unordered_map elements. All erasures
// go through this class. Access is serialized exactly as for the old map.
template<class Description>
class ValidatedArrays
{
    struct Hit { unsigned name{}; Description* value{}; };
    std::array<Hit,128> slots{};
    std::unordered_map<unsigned,Description> records;
    Hit& slot(unsigned name) { return slots[name & (slots.size() - 1)]; }
public:
    ValidatedArrays() = default;
    ValidatedArrays(const ValidatedArrays&) = delete;
    ValidatedArrays& operator=(const ValidatedArrays&) = delete;

    bool count(unsigned name)
    {
        auto& hit = slot(name);
        if (hit.name == name && hit.value)
            return true;
        const auto it = records.find(name);
        if (it == records.end())
            return false;
        hit = {name, &it->second};
        return true;
    }
    Description& operator[](unsigned name)
    {
        auto& hit = slot(name);
        if (hit.name != name || !hit.value)
            hit = {name, &records[name]};
        return *hit.value;
    }
    void emplace(unsigned name, const Description& value)
    {
        auto it = records.try_emplace(name, value).first;
        slot(name) = {name, &it->second};
    }
    void erase(unsigned name)
    {
        auto& hit = slot(name);
        if (hit.name == name)
            hit = {};
        records.erase(name);
    }
    void clear()
    {
        slots.fill({});
        records.clear();
    }
    const Description& at(unsigned name) const { return records.at(name); }
    bool empty() const { return records.empty(); }
};
} // namespace copvr::vertexarrays
