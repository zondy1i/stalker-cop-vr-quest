#include "stdafx.h"
#include "copvr/dual_frame_api.hpp"

#include "Render.h"
#include "xr_input.h"
#include "copvr/engine_vr_hook.hpp"

void CRenderDevice::Destroy()
{
    copvr_dual_barrier();
    if (!b_is_Ready)
        return;

    ZoneScoped;
    Log("Destroying Render...");
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    copvr_engine::hook().close();
#endif
    b_is_Ready = false;
    Statistic->OnDeviceDestroy();
    GEnv.Render->OnDeviceDestroy(false);
    Memory.mem_compact();
    GEnv.Render->Destroy();
    seqRender.Clear();
    seqAppActivate.Clear();
    seqAppDeactivate.Clear();
    seqAppEnd.Clear();
    seqFrame.Clear();
    seqFrameMT.Clear();
    seqDeviceReset.Clear();
    seqParallel.clear();
    xr_delete(Statistic);

    SDL_DestroyWindow(m_sdlWnd);
}

void CRenderDevice::Reset(bool precache /*= true*/)
{
    copvr_dual_barrier();
    ZoneScoped;

    const auto dwWidth_before = dwWidth;
    const auto dwHeight_before = dwHeight;
    pInput->GrabInput(false);

    const auto tm_start = TimerAsync();
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    // Backbuffer dimensions and D3D resources are fixed for a VR session.
    copvr_engine::hook().close();
#endif

    m_imgui_render->OnDeviceResetBegin();

    UpdateWindowProps();
    GEnv.Render->Reset(m_sdlWnd, dwWidth, dwHeight, fWidth_2, fHeight_2);

    m_imgui_render->OnDeviceResetEnd();

    UpdateWindowProps(); // hack

    SetupStates();

    if (precache)
        PreCache(20, false);

    const auto tm_end = TimerAsync();
    Msg("*** RESET [%d ms]", tm_end - tm_start);

    // TODO: Remove this! It may hide crash
    Memory.mem_compact();

    seqDeviceReset.Process();
    if (dwWidth_before != dwWidth || dwHeight_before != dwHeight)
        seqUIReset.Process();

    if (!GEnv.isDedicatedServer)
        pInput->GrabInput(true);
}
