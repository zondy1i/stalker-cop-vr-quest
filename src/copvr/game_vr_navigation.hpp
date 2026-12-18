#pragma once
#include "navigation_gate.hpp"
namespace copvr_game {
inline bool navigation(CopVrNavigation& value) {
    value={}; value.abi=COPVR_NAV_ABI;
#if defined(XR_PLATFORM_ANDROID)
    CopVrGetNavigation sample=copvr_get_navigation;
#elif defined(XR_PLATFORM_WINDOWS)
    auto library=GetModuleHandleA("copvr_bridge.dll");
    auto sample=library?reinterpret_cast<CopVrGetNavigation>(GetProcAddress(library,"copvr_get_navigation")):nullptr;
#else
    CopVrGetNavigation sample=nullptr;
#endif
    return sample&&sample(&value)>0;
}
}
