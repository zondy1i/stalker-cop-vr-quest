// Engine.cpp: implementation of the CEngine class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "Engine.h"

#include "XR_IOConsole.h"
#include "xr_ioc_cmd.h"
#include "copvr/vr_bridge_api.h"
#include "copvr/game_cpu_profile.hpp"

struct SoundProcessor final : public pureFrame
{
    void OnFrame() override
    {
        copvr::GameCpuSpan cpuSound("sound.update",Device.dwFrame);
        Fvector position=Device.vCameraPosition,direction=Device.vCameraDirection,up=Device.vCameraTop,right=Device.vCameraRight;
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
        if(strstr(Core.Params,"-copvr")) {
#if defined(XR_PLATFORM_ANDROID)
            CopVrGetHead get=copvr_get_head;
#else
            auto module=GetModuleHandleA("copvr_bridge.dll");
            auto get=module?reinterpret_cast<CopVrGetHead>(GetProcAddress(module,"copvr_get_head")):nullptr;
#endif
            CopVrHead head{}; head.abi=COPVR_HEAD_ABI;
            if(get&&get(&head)>0&&head.active) {
                auto transform=[&](const float* value) {
                    Fvector result; result.mul(Device.vCameraRight,value[0]);
                    result.mad(Device.vCameraTop,value[1]); result.mad(Device.vCameraDirection,value[2]); return result;
                };
                position.add(transform(head.position)); direction=transform(head.direction); up=transform(head.up);
                direction.normalize_safe(); up.normalize_safe(); right.crossproduct(up,direction); right.normalize_safe();
                up.crossproduct(direction,right); up.normalize_safe();
            }
        }
#endif
        GEnv.Sound->update(position,direction,up,right);
    }
} g_sound_processor;

struct SoundRenderer final : public pureFrame
{
    void OnFrame() override
    {
        copvr::GameCpuSpan cpuSound("sound.render_streams",Device.dwFrame);
        GEnv.Sound->render();
    }
} g_sound_renderer;

CEngine Engine;

CEngine::CEngine() {}
CEngine::~CEngine() {}

void CheckAndSetupRenderer()
{
    if (GEnv.isDedicatedServer)
    {
        Console->Execute("renderer renderer_r1");
        return;
    }

    if (strstr(Core.Params, "-rgl"))
        Console->Execute("renderer renderer_rgl");
    else if (strstr(Core.Params, "-r4"))
        Console->Execute("renderer renderer_r4");
    else if (strstr(Core.Params, "-r3"))
        Console->Execute("renderer renderer_r3");
    else if (strstr(Core.Params, "-r2.5"))
        Console->Execute("renderer renderer_r2.5");
    else if (strstr(Core.Params, "-r2a"))
        Console->Execute("renderer renderer_r2a");
    else if (strstr(Core.Params, "-r2"))
        Console->Execute("renderer renderer_r2");
    else if (strstr(Core.Params, "-r1"))
        Console->Execute("renderer renderer_r1");
    else
    {
        CCC_LoadCFG_custom cmd("renderer ");
        cmd.Execute(Console->ConfigFile);
        renderer_allow_override = true;
    }
}

extern void msCreate(pcstr name);

void CEngine::Initialize(GameModule* game, const std::array<RendererModule*, 2>& modules)
{
    ZoneScoped;
#ifdef DEBUG
    msCreate("game");
#endif

    eQuit = Event.Handler_Attach("KERNEL:quit", this);

    Device.seqFrame.Add(this, REG_PRIORITY_HIGH + 1000);

    Device.seqFrame.Add(&g_sound_processor, REG_PRIORITY_NORMAL - 1000); // Place it after Level update
    Device.seqFrameMT.Add(&g_sound_renderer);

    External.CreateRendererList(modules);
    CheckAndSetupRenderer();

    External.Initialize(game);
    Sheduler.Initialize();
}

void CEngine::Destroy()
{
    ZoneScoped;

    Sheduler.Destroy();
    External.Destroy();
    Event._destroy();

    Event.Handler_Detach(eQuit, this);

    Device.seqFrameMT.Remove(&g_sound_processor);
    Device.seqFrame.Remove(&g_sound_processor);
    Device.seqFrame.Remove(this);
}

void CEngine::OnEvent(EVENT E, u64 P1, u64 P2)
{
    if (E == eQuit)
    {
        if (pInput != nullptr)
            pInput->GrabInput(false);

        SDL_Event quit = { SDL_QUIT };
        SDL_PushEvent(&quit);
    }
}

void CEngine::OnFrame()
{
    copvr::GameCpuSpan cpuEvents("engine.events",Device.dwFrame);
    Event.OnFrame();
}
