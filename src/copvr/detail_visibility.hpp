#pragma once
#include <cstdint>

namespace copvr {
// CDetailManager stores one visible list, overwritten on each rebuild.
// Both eyes can share it until a different camera pair installs its view.
class DetailVisibility {
    const void* owner_ = nullptr;
    std::uint32_t frame_ = 0;
    bool optics_ = false;
public:
    bool needsUpdate(const void* owner, std::uint32_t frame, bool optics) {
        if (owner == owner_ && frame == frame_ && optics == optics_)
            return false;
        owner_ = owner;
        frame_ = frame;
        optics_ = optics;
        return true;
    }
};
}
