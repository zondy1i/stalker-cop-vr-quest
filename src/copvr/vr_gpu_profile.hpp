#pragma once
#if defined(_WIN32) && defined(USE_DX11)
#include <d3d11.h>
#endif
#include "vr_profile.hpp"

namespace copvr {
class GpuProfile {
public:
    void begin(void*, void*, ProfileTrace&, uint64_t) {}
    void marker(void*, void*, const char*, bool) {}
    void end(void*) {}
};
}
