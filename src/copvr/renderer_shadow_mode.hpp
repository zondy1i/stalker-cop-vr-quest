#pragma once
#include "vr_shadow_policy.hpp"
#if defined(USE_DX11)
extern "C" int copvr_binocular_pass();
inline bool copvrBinocularPass(){return copvr_binocular_pass()!=0;}
#else
inline bool copvrBinocularPass(){return false;}
#endif
#if defined(XR_RENDER_GLES)
extern "C" int copvr_optics_pass();
#endif
inline bool copvrLightweightLens(const char* params) {
#if defined(XR_RENDER_GLES)
    return copvr_optics_pass() && !std::strstr(params,"-copvr_lens_shadows");
#else
    return false;
#endif
}
inline bool copvrNoLocalShadows(const char* params){return copvrLightweightLens(params)||copvr::localShadowsDisabled(params,copvrBinocularPass());}
inline bool copvrNoSunShadows(const char* params){return copvrLightweightLens(params)||copvr::sunShadowsDisabled(params,copvrBinocularPass());}
