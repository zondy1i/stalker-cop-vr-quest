#pragma once
#include <cstdint>

namespace copvr {
// Render-thread-only diagnostic switch. Ordinary launches keep this false.
inline bool perfABControl = false;
inline bool perfExperimentControl() { return perfABControl; }

class PerfABBlocks
{
    bool started_{};
    double epoch_{};
    std::uint64_t block_{};
public:
    bool update(double nowMs)
    {
        if (!started_)
        {
            started_ = true;
            epoch_ = nowMs;
            block_ = 0;
            return true;
        }
        const auto next = nowMs >= epoch_ ? std::uint64_t((nowMs - epoch_) / 8000.0) : 0;
        if (next == block_) return false;
        block_ = next;
        return true;
    }
    std::uint64_t block() const { return block_; }
    bool control() const { return block_ % 4 == 0 || block_ % 4 == 3; }
};
}
