#pragma once
#include <array>
#include <cstddef>

namespace copvr {
// Render owner only. A retired name never retains geometry or CPU vertices.
// The next user must replace its entire store with glBufferData in the same
// command stream. The allocator and deletion callback own all GL operations.
class ParticleBufferPool {
public:
    using Size = std::size_t;
    static constexpr Size budget = 16u * 1024u * 1024u;
    static constexpr Size idleLimit = 1024u * 1024u;
    static constexpr Size maxNames = 96;

    ParticleBufferPool() = default;
    ParticleBufferPool(const ParticleBufferPool&) = delete;
    ParticleBufferPool& operator=(const ParticleBufferPool&) = delete;

    template<class Delete>
    void enable(bool allow, Delete remove) {
        enabled = allow;
        if (!enabled)
            while (count)
                remove(pop());
    }

    // Call only for changed vertices. The old active charge includes the
    // effect's largest CPU copy until that effect releases its storage.
    template<class Generate, class Delete>
    bool reserve(unsigned& name, Size& charge, Size bytes, Generate generate, Delete remove) {
        if (!bytes || bytes > budget)
            return false;
        const Size next = bytes > charge ? bytes : charge;
        const Size others = active - charge;
        if (next > budget - others)
            return false;
        if (!name) {
            name = count ? pop() : generate();
            if (!name)
                return false;
        }
        active = others + next;
        charge = next;
        while (idle > budget - active)
            remove(pop());
        return true;
    }

    template<class Delete>
    void retire(unsigned& name, Size& charge, Delete remove) {
        if (!name)
            return;
        active -= charge;
        if (enabled && count < maxNames && charge && charge <= idleLimit - idle) {
            slots[count++] = {name, charge};
            idle += charge;
        } else {
            remove(name);
        }
        name = 0;
        charge = 0;
    }

    Size liveBytes() const { return active; }
    Size idleBytes() const { return idle; }
    Size idleNames() const { return count; }
private:
    struct Slot { unsigned name; Size charge; };
    std::array<Slot, maxNames> slots{};
    Size count{}, idle{}, active{};
    bool enabled{};
    unsigned pop() {
        const Slot item = slots[--count];
        idle -= item.charge;
        return item.name;
    }
};
} // namespace copvr
