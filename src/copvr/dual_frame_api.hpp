#pragma once
#if defined(XR_PLATFORM_ANDROID)
extern "C" void copvr_dual_plan(unsigned frame,int eligible);
extern "C" int copvr_dual_submit(void* left,void* right);
extern "C" int copvr_dual_retire();
extern "C" void copvr_dual_barrier();
#else
inline void copvr_dual_barrier() {}
#endif
