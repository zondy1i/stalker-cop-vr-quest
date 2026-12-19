#pragma once
#include "r8.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace copvr::r8 {
// Optional, isolated run only. Log EVERY submission interval, including
// transitions and hitches. A gap invalidates the corresponding group.
// No synchronous GPU queries or pose changes.
class Measure {
    static constexpr unsigned batch = length / 4;
    static_assert(batch * 4 == length);
    std::array<unsigned, batch> us{};
    unsigned previous{}, count{}, native{}, warped{};
    double end{};
    float motion{}, turn{};
    std::array<float, 3> origin{}, forward{};
public:
    void reset() { end = 0; count = 0; }
    template<class Snapshot, class Log>
    void submit(unsigned id, double now, double hz, const float* inv, bool direct, bool warp,
                Snapshot snapshot, Log log)
    {
        if (!std::isfinite(now) || now <= 0) { reset(); return; }
        const double dt = now - end;
        const bool valid = end > 0 && id == previous + 1 && dt > 0 && dt < 1.e6;
        previous = id;
        end = now;
        if (!measuring(id)) { count = 0; return; }
        const unsigned offset = (id - start) % batch;
        if (!offset) {
            count = native = warped = 0;
            motion = turn = 0;
            std::copy_n(inv + 12, 3, origin.begin());
            std::copy_n(inv + 8, 3, forward.begin());
        }
        if (!valid || offset != count) { count = 0; return; }
        float d2 = 0, t2 = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const float p = origin[i] - inv[12 + i], v = forward[i] - inv[8 + i];
            d2 += p * p;
            t2 += v * v;
        }
        motion = std::max(motion, d2);
        turn = std::max(turn, t2);
        us[count++] = unsigned(dt * 1000. + .5);
        native += direct;
        warped += warp;
        if (count != batch) return;
        const auto m = snapshot();
        char line[1024];
        int n = std::snprintf(line, sizeof line,
            "XR_R8 frame=%u block=%u arm=%c n=%u hz=%.2f direct=%u warp=%u cpu=%.3f gpu=%.3f load=%.2f "
            "sw=%.0f drop=%.0f pos=%.4f,%.4f,%.4f dir=%.5f,%.5f,%.5f move=%.5f turn=%.6f us=",
            id, block(id), use(Mode::trial,id) ? 'B' : 'A', count, hz, native, warped,
            m.cpuMs, m.gpuMs, m.gpuLoad, m.warpMode, m.dropped,
            origin[0],origin[1],origin[2],forward[0],forward[1],forward[2],
            std::sqrt(motion),std::sqrt(turn));
        for (unsigned i = 0; i < count; ++i) {
            if (n <= 0 || size_t(n) >= sizeof line) return;
            int extra = std::snprintf(line + n, sizeof line - n, "%s%u", i ? "," : "", us[i]);
            if (extra <= 0) return;
            n += extra;
        }
        if (n > 0 && size_t(n) < sizeof line) log(line);
    }
};
} // namespace copvr::r8
