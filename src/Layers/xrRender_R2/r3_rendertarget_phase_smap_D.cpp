#include "stdafx.h"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "copvr/r8.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
void CRenderTarget::phase_smap_direct(CBackend& cmd_list, light *L, u32 sub_phase)
{
    if (sub_phase == SE_SUN_RAIN_SMAP)
    {
        u_setrt(cmd_list, nullptr, nullptr, nullptr, rt_smap_rain);
        cmd_list.ClearZB(rt_smap_rain, 1.0f);
        cmd_list.SetViewport({0, 0, rt_smap_rain->dwWidth, rt_smap_rain->dwHeight, 0.0, 1.0});
    }
    else
    {
        rt_smap_depth->set_slice_write(cmd_list.context_id, sub_phase);
        const ref_rt smapColor = RImplementation.o.Tshadows ? rt_smap_surf : ref_rt();
        cmd_list.set_pass_targets(
            smapColor,
            nullptr,
            nullptr,
            rt_smap_depth
        );
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        // D24X8 uses packed GL_DEPTH24_STENCIL8. Each new sun map is a
        // depth-only target. Avoid loading the old stencil into tile memory.
        if (copvr::r8::enabled(Device.dwFrame) && RImplementation.o.HW_smap &&
            !RImplementation.o.Tshadows && !RImplementation.o.support_rt_arrays &&
            rt_smap_depth->fmt == D3DFMT_D24X8 && rt_smap_depth->sampleCount == 1 &&
            rt_smap_depth->pRT && rt_smap_depth->pRT == cmd_list.get_ZB())
            cmd_list.ClearZB(rt_smap_depth, 1.0f, 0);
        else
#endif
            cmd_list.ClearZB(rt_smap_depth, 1.0f);
    }

    // Stencil	- disable
    cmd_list.set_Stencil(FALSE);
}

void CRenderTarget::phase_smap_direct_tsh(CBackend& cmd_list, light *L, u32 sub_phase)
{
    VERIFY(RImplementation.o.Tshadows);
    cmd_list.set_ColorWriteEnable();
    //	Prepare viewport for shadow map rendering
    RImplementation.rmNormal(cmd_list);
    cmd_list.ClearRT(cmd_list.get_RT(), { 1.0f, 1.0f, 1.0f, 1.0f }); // color_rgba(127, 127, 12, 12);
}
} // namespace xray::render::RENDER_NAMESPACE
