#pragma once
#include "sound_series.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <string_view>

namespace copvr::npc_audio
{
// Bounded memo of *complete* range scans, including empty ranges. Store
// copies, never iterators into the VFS tree or pointers to archive names.
// The full resolved path is compared even when a hash bucket collides.
class SoundCatalog
{
    static constexpr unsigned slots = 1024, buckets = 2048, poolSize = 128 * 1024;
    struct Entry
    {
        SoundSeries series;
        std::uint32_t offset;
        std::uint16_t size, next;
    };
    struct Table
    {
        std::uint16_t heads[buckets]{};
        Entry entries[slots];
        char pool[poolSize];
        unsigned count{}, used{};
    };
    std::unique_ptr<Table> table;
    std::recursive_mutex mutex;
public:
    using Guard = std::unique_lock<std::recursive_mutex>;
    static constexpr std::size_t capacityBytes = sizeof(Table);
    static_assert(capacityBytes < 176 * 1024);

    // Registration can itself recurse through a pending directory rescan.
    // The guard brackets lookups and all mutations of the name set, including
    // freeing file names before erase. There is no locking on the disabled path.
    static Guard guard(SoundCatalog* catalog, bool edit = false)
    {
        if (!catalog)
            return {};
        Guard held(catalog->mutex);
        if (edit)
            catalog->invalidateLocked();
        return held;
    }

    void invalidateLocked()
    {
        if (table && table->count)
        {
            std::memset(table->heads, 0, sizeof(table->heads));
            table->count = table->used = 0;
        }
    }

    template<class Scan>
    bool queryLocked(std::string_view path, SoundSeries& result, Scan scan)
    {
        if (!table)
            table.reset(new (std::nothrow) Table);
        if (!table || path.empty() || path.size() > 0xffffu)
            return scan(result);

        auto& t = *table;
        auto& head = t.heads[std::hash<std::string_view>{}(path) % buckets];
        for (auto cursor = head; cursor; )
        {
            const auto& item = t.entries[cursor - 1];
            if (item.size == path.size() && !std::memcmp(t.pool + item.offset, path.data(), path.size()))
            {
                result = item.series;
                return true;
            }
            cursor = item.next;
        }
        // Never publish partial scans. Saturation simply stops insertion.
        if (!scan(result))
            return false;
        if (t.count < slots && path.size() <= poolSize - t.used)
        {
            auto& item = t.entries[t.count];
            item = {result, t.used, std::uint16_t(path.size()), head};
            std::memcpy(t.pool + t.used, path.data(), path.size());
            t.used += unsigned(path.size());
            head = std::uint16_t(++t.count);
        }
        return true;
    }
};
}
