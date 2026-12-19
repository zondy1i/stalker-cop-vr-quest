#include "stdafx.h"

#include "Render.h"

#include "xrCore/FS_impl.h"
#include "xrCore/Threading/TaskManager.hpp"

#include "XR_IOConsole.h"
#include "xr_input.h"

#include "IGame_Level.h"
#include "IGame_Persistent.h"

#include "xrScriptEngine/script_space.hpp"

#include <SDL.h>
#include "copvr/engine_vr_hook.hpp"
#include "copvr/gl_submit_api.hpp"
#include "copvr/dual_frame_api.hpp"
#include "copvr/r8.hpp"
#include "copvr/temporal_api.hpp"
#include "copvr/vr_profile.hpp"
#include "copvr/game_cpu_profile.hpp"
#include "copvr/spawn_profile.hpp"
static copvr::ProfileTrace vrProfile("engine");
copvr::ProfileTrace& copvr::cpuSubsystemTrace() { static copvr::ProfileTrace trace("game_cpu");return trace; }
copvr::SpawnProfileTrace& copvr::spawnProfileTrace() { static copvr::SpawnProfileTrace trace;return trace; }
copvr::SpawnProfileContext& copvr::spawnProfileContext() { static thread_local copvr::SpawnProfileContext context;return context; }

ENGINE_API CRenderDevice Device;
ENGINE_API CLoadScreenRenderer load_screen_renderer;

ENGINE_API bool g_bRendering = false;

ENGINE_API bool g_bBenchmark = false;
string512 g_sBenchmarkName;

int ps_fps_limit = 501;
int ps_fps_limit_in_menu = 60;

bool g_bLoaded = false;
ref_light precache_light = 0;

using namespace xray;

#if defined(XR_PLATFORM_ANDROID)
extern "C" int copvr_r8_mode()
{
    static const auto mode = [] {
        using namespace copvr::r8;
        if (!has(Core.Params, "-copvr_r8_ab")) return selectMode(Core.Params, false);
        FS_Path* app = nullptr;
        const auto result = selectMode(Core.Params, FS.get_path("$app_data_root$", &app) && app &&
            isolatedRoot(app->m_Path));
        Msg("* CoPVR XR_R8 comparison=%u", unsigned(result == Mode::trial));
        return result;
    }();
    return static_cast<int>(mode);
}
extern "C" void copvr_pacing_event(const char* line)
{
    Msg("* CoPVR %s",line);
}
// At most one sealed frame is allowed. Only its producer may reclaim the
// context and publish completion. All GL traffic meanwhile uses the FIFO.
extern "C" void copvr_dual_barrier()
{
    auto& vr=copvr_engine::hook();
    const int status=copvr_dual_retire();
    if(status<0)vr.failed("sealed stereo submission");
    else if(status>0)++vr.frames;
}
static SDL_threadID dualProducer{};
static int SDLCALL dualLifecycle(void*,SDL_Event* event)
{
    // Android may save EGL state on the pump following the pause notification.
    if(SDL_ThreadID()==dualProducer && (event->type==SDL_APP_WILLENTERBACKGROUND ||
        event->type==SDL_APP_DIDENTERBACKGROUND || event->type==SDL_APP_TERMINATING ||
        (event->type==SDL_WINDOWEVENT && event->window.event==SDL_WINDOWEVENT_MINIMIZED)))
        copvr_dual_barrier();
    return 1;
}
#endif

bool CRenderDevice::RenderBegin()
{
    copvr_dual_barrier();
    if (GEnv.isDedicatedServer)
        return true;

    ZoneScoped;

    switch (GEnv.Render->GetDeviceState())
    {
    case DeviceState::Normal: break;
    case DeviceState::Lost:
        // If the device was lost, do not render until we get it back
        Sleep(33);
        return false;

    case DeviceState::NeedReset:
        // Check if the device is ready to be reset
        Reset();
        return false;

    default: R_ASSERT(0);
    }
    GEnv.Render->Begin();
    g_bRendering = true;

    return true;
}

void CRenderDevice::Clear() { GEnv.Render->Clear(); }

void CRenderDevice::RenderEnd(void)
{
    if (GEnv.isDedicatedServer)
        return;

    ZoneScoped;
    if (dwPrecacheFrame)
    {
        GEnv.Sound->set_master_volume(0.f);
        dwPrecacheFrame--;
        if (!dwPrecacheFrame)
        {
            GEnv.Render->updateGamma();
            if (precache_light)
            {
                precache_light->set_active(false);
                precache_light.destroy();
            }
            GEnv.Sound->set_master_volume(1.f);
            GEnv.Render->ResourcesDestroyNecessaryTextures();
            Memory.mem_compact();
            Msg("* MEMORY USAGE: %d K", Memory.mem_usage() / 1024);
            Msg("* End of synchronization A[%d] R[%d]", b_is_Active, b_is_Ready);
            FIND_CHUNK_COUNTER_FLUSH();
            if (g_pGamePersistent->GameType() == 1 && !psDeviceFlags.test(rsAlwaysActive)) // haCk
            {
                const Uint32 flags = SDL_GetWindowFlags(m_sdlWnd);
                if ((flags & SDL_WINDOW_INPUT_FOCUS) == 0)
                    Pause(true, true, true, "application start");
            }
        }
    }
    // end scene
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    auto& vr=copvr_engine::hook();
    if(vr.loadingDraw && vr.requested() && !vr.renderingStereo && vr.load())
    {
        // Loading draws bypass DoRender; submit their already drawn image on
        // the same spatial panel as menus and intro videos.
        CopVrFrame panel{}; panel.abi=COPVR_ABI; panel.menu=1;
        const int status=vr.begin(&panel);
        if(status<0) vr.failed("loading begin");
        else if(status>0 && panel.render)
        {
            void* texture=vr.getBuffer();
            const int copied=texture?vr.copy(0,texture):-1;
            if(texture) vr.releaseBuffer(texture);
            const int ended=vr.end();
            if(copied<0||ended<0) vr.failed("loading copy");
        }
    }
#endif
    g_bRendering = false;
    GEnv.Render->End();

    vCameraPositionSaved = vCameraPosition;
    vCameraDirectionSaved = vCameraDirection;
    vCameraTopSaved = vCameraTop;
    vCameraRightSaved = vCameraRight;

    mFullTransformSaved = mFullTransform;
    mViewSaved = mView;
    mProjectSaved = mProject;
}

void CRenderDevice::PreCache(u32 amount, bool wait_user_input)
{
    if (GEnv.isDedicatedServer)
        amount = 0;
    else if (GEnv.Render->GetForceGPU_REF())
        amount = 0;

    dwPrecacheFrame = dwPrecacheTotal = amount;
    if (amount && !precache_light && g_pGameLevel && g_loading_events.empty())
    {
        precache_light = GEnv.Render->light_create();
        precache_light->set_shadow(false);
        precache_light->set_position(vCameraPosition);
        precache_light->set_color(255, 255, 255);
        precache_light->set_range(5.0f);
        precache_light->set_active(true);
    }
    if (amount && !load_screen_renderer.IsActive())
    {
        load_screen_renderer.Start(wait_user_input);
    }
}

void CRenderDevice::CalcFrameStats()
{
    stats.RenderTotal.FrameEnd();
    do
    {
        // calc FPS & TPS
        if (fTimeDeltaReal <= EPS_S)
            break;
        const float fps = 1.f / fTimeDeltaReal;
        // if (Engine.External.tune_enabled) vtune.update (fps);
        constexpr float fOne = 0.3f;
        constexpr float fInv = 1.0f - fOne;
        stats.fFPS = fInv * stats.fFPS + fOne * fps;
        if (stats.RenderTotal.result > EPS_S)
        {
            const u32 renderedPolys = GEnv.Render->GetCacheStatPolys();
            stats.fTPS = fInv * stats.fTPS + fOne * float(renderedPolys) / (stats.RenderTotal.result * 1000.f);
            stats.fRFPS = fInv * stats.fRFPS + fOne * 1000.f / stats.RenderTotal.result;
        }
    } while (false);
    stats.RenderTotal.FrameStart();
}

int g_svDedicateServerUpdateReate = 100;

ENGINE_API xr_list<LOADING_EVENT> g_loading_events;

bool CRenderDevice::BeforeFrame()
{
    ZoneScoped;
    if(!b_is_Ready || !b_is_Active || !g_loading_events.empty() || dwPrecacheFrame ||
        load_screen_renderer.IsActive())copvr_dual_barrier();

    if (!b_is_Ready)
    {
        Sleep(100);
        return false;
    }

    if (psDeviceFlags.test(rsStatistic))
        g_bEnableStatGather = true; // XXX: why not use either rsStatistic or g_bEnableStatGather?
    else
        g_bEnableStatGather = false;

    if (!g_loading_events.empty())
    {
        if (g_loading_events.front()())
            g_loading_events.pop_front();
        g_pGamePersistent->LoadDraw();
        return false;
    }

    return true;
}

void CRenderDevice::OnCameraUpdated()
{
    static u32 frame{ u32(-1) };
    if (frame == dwFrame)
        return;

    ZoneScoped;

    // Precache
    if (dwPrecacheFrame && !strstr(Core.Params, "-copvr"))
    {
        const float factor = float(dwPrecacheFrame) / float(dwPrecacheTotal);
        const float angle = PI_MUL_2 * factor;
        vCameraDirection.set(_sin(angle), 0, _cos(angle));
        vCameraDirection.normalize();
        vCameraTop.set(0, 1, 0);
        vCameraRight.crossproduct(vCameraTop, vCameraDirection);
        mView.build_camera_dir(vCameraPosition, vCameraDirection, vCameraTop);
    }

    // Matrices
    mInvView.invert(mView);
    mFullTransform.mul(mProject, mView);
    mInvFullTransform.invert_44(mFullTransform);
    GEnv.Render->OnCameraUpdated();
    GEnv.Render->SetCacheXform(mView, mProject);

    frame = dwFrame;
}

static void UpdateViewports()
{
    // Update and Render additional Platform Windows
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
    }
}

#include "copvr/stereo_camera.hpp"
#include "copvr/multiview_timing.hpp"

void CRenderDevice::DoRender()
{
    // FrameMove and its parallel delegates can run before the previous XR
    // submission retires. No subsequent xrWaitFrame/begin may cross this join.
    copvr_dual_barrier();
    if (GEnv.isDedicatedServer)
        return;

    ZoneScoped;

    CStatTimer renderTotalReal;
    renderTotalReal.FrameStart();
    renderTotalReal.Begin();
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    auto& vr = copvr_engine::hook();
    if (b_is_Active && vr.load())
    {
        copvr::multiviewGpuTimersDisabled = std::strstr(Core.Params, "-copvr_joint_static") != nullptr;
        if(vr.updateUINavigation) vr.updateUINavigation();
        CopVrFrame frame{}; frame.abi = COPVR_ABI;
        // LoadDraw's direct path already uses a quad. The normal render loop
        // must keep that mode during loading/precache as well, even with an
        // existing level (reload/death/level transition).
        const bool loading=load_screen_renderer.IsActive()||dwPrecacheFrame>0||!g_loading_events.empty();
        const bool screen=g_pGamePersistent&&(g_pGamePersistent->MainMenuActiveOrLevelNotExist()||(vr.isIntro&&vr.isIntro()));
        const int uiState=!loading&&!screen&&vr.isUI?vr.isUI():0;
        frame.menu=copvr::frameMode(loading,screen,uiState);
#if defined(XR_PLATFORM_ANDROID)
        copvr_profile_set_frame(dwFrame);
#endif
        int status;
        { copvr::ProfileSpan timing(vrProfile,"bridge_begin_cpu",dwFrame); status=vr.begin(&frame); }
        copvr::profileSession().state(loading?"loading":(frame.menu?"menu":"gameplay"),frame.focused!=0,false);
        if(vr.updatePointer) vr.updatePointer();
        if(g_pGamePersistent) {
            const bool benchmarkLoading=load_screen_renderer.IsActive()||dwPrecacheFrame>0||!g_loading_events.empty();
            const bool benchmarkScreen=g_pGamePersistent->MainMenuActiveOrLevelNotExist()||(vr.isIntro&&vr.isIntro());
            const int benchmarkUI=!benchmarkLoading&&!benchmarkScreen&&vr.isUI?vr.isUI():0;
            const bool benchmarkGameplay=!benchmarkLoading&&!benchmarkScreen&&frame.menu==0&&
                frame.menu==copvr::frameMode(benchmarkLoading,benchmarkScreen,benchmarkUI);
            g_pGamePersistent->OnVrBenchmarkFrame(frame.focused!=0,status>0&&frame.render,benchmarkGameplay);
        }
        if (status < 0)
            vr.failed("begin frame");
        else if (status == 0 || !frame.render)
        {
            ImGui::Render();
            if(!frame.focused) vr.hadFocus=false;
            // The compositor owns pacing once a session is running.
            Sleep(1);
            renderTotalReal.End(); renderTotalReal.FrameEnd();
            stats.RenderTotal.accum = renderTotalReal.accum;
            return;
        }
        else
        {
            const bool nowLoading=load_screen_renderer.IsActive()||dwPrecacheFrame>0||!g_loading_events.empty();
            const bool nowScreen=g_pGamePersistent&&(g_pGamePersistent->MainMenuActiveOrLevelNotExist()||(vr.isIntro&&vr.isIntro()));
            const int nowUI=!nowLoading&&!nowScreen&&vr.isUI?vr.isUI():0;
            if(frame.menu!=copvr::frameMode(nowLoading,nowScreen,nowUI)) {
                // Do not present a frame rendered under a stale UI/world composition mode.
                if(vr.end()<0) vr.failed("UI transition");
                ImGui::Render();
                renderTotalReal.End(); renderTotalReal.FrameEnd();
                stats.RenderTotal.accum=renderTotalReal.accum;
                return;
            }
            if(frame.focused && !vr.hadFocus)
            {
                SDL_RaiseWindow(m_sdlWnd);
                const int focusResult=SDL_SetWindowInputFocus(m_sdlWnd);
                pInput->GrabInput(true);
                Msg("* CoPVR: input focus restore result=%d keyboard=%d",focusResult,SDL_GetKeyboardFocus()==m_sdlWnd);
                FlushLog();
            }
            vr.hadFocus=frame.focused!=0;
            const Fvector basePosition = vCameraPosition, baseDirection = vCameraDirection;
            const Fvector baseTop = vCameraTop, baseRight = vCameraRight;
            const Fmatrix baseView = mView, baseProject = mProject;
            const float farPlane = _abs(1.f-baseProject._33)>0.000001f ?
                _abs(baseProject._43/(1.f-baseProject._33)) : 1000.f;
            { copvr::ProfileSpan timing(vrProfile,"base_camera_readers_wait_cpu",dwFrame); vr.syncCamera(0); }
            ImGui::Render();
            // Launch non-camera ALife + Lua GC work concurrently with the ~18ms stereo eye0+eye1 render loop!
            // Safe here because vr.updateUINavigation/vr.updatePointer already completed and frame.menu == 0 has no Lua UI active.
            Task* vrRenderParallelTask = nullptr;
            auto launchParallelRender = [&]()
            {
                if(frame.menu!=0 || seqParallelRender.empty()) return;
                vrRenderParallelTask = &TaskScheduler->AddTask([this, profileFrame = dwFrame]
                {
                    ZoneScopedN("ProcessRenderParallelSequence");
                    copvr::GameCpuSpan cpuDelegates("parallel.render_delegates", profileFrame);
                    for (u32 pit = 0; pit < seqParallelRender.size(); ++pit)
                        seqParallelRender[pit]();
                    seqParallelRender.clear();
                });
            };
            bool okay = true;
#if defined(XR_PLATFORM_ANDROID)
            if(vrProfile.enabled())copvr_profile_stage("frame_gpu_total",1);
#endif
            vr.renderingStereo=true;
            copvr::stereo::active=false;
            if(vr.setOptics) vr.setOptics(0);
            CopVrOpticsView optic{}; optic.abi=1;
#if defined(XR_PLATFORM_ANDROID)
            optic.abi=2;
#endif
            const int opticsKind=frame.menu==0&&vr.getOptics&&vr.setOptics&&vr.copyOptics?vr.getOptics(&optic):0;
            if(opticsKind>0) {
                static copvr::LensResolution lensResolution;
                const int lensFlags=lensResolution.choose(optic.projectedRadius) |
                    (opticsKind==COPVR_OPTICS_BINOCULAR ? COPVR_OPTICS_BINOCULAR_PASS_BIT : 0);
                for(int opticalEye=0;opticalEye<2;++opticalEye) {
                vCameraPosition.set(optic.position[0],optic.position[1],optic.position[2]);
                // Parallel cameras with the runtime eye baseline; no toe-in vertical disparity.
                Fvector eyeDelta; eyeDelta.set(
                    frame.eyes[opticalEye].position[0]-(frame.eyes[0].position[0]+frame.eyes[1].position[0])*.5f,
                    frame.eyes[opticalEye].position[1]-(frame.eyes[0].position[1]+frame.eyes[1].position[1])*.5f,
                    frame.eyes[opticalEye].position[2]-(frame.eyes[0].position[2]+frame.eyes[1].position[2])*.5f);
                vCameraPosition.mad(baseRight,eyeDelta.x); vCameraPosition.mad(baseTop,eyeDelta.y); vCameraPosition.mad(baseDirection,eyeDelta.z);
                vCameraDirection.set(optic.direction[0],optic.direction[1],optic.direction[2]); vCameraDirection.normalize_safe();
                vCameraTop.set(optic.up[0],optic.up[1],optic.up[2]); vCameraTop.normalize_safe();
                vCameraRight.crossproduct(vCameraTop,vCameraDirection); vCameraRight.normalize_safe();
                mView.build_camera_dir(vCameraPosition,vCameraDirection,vCameraTop);
                mProject.build_projection(deg2rad(optic.fov),float(dwHeight)/float(dwWidth),.05f,farPlane);
                mInvView.invert(mView); mFullTransform.mul(mProject,mView); mInvFullTransform.invert_44(mFullTransform);
                if(vr.setUI) vr.setUI(0,0);
                vr.setOptics((opticalEye+1)|lensFlags);
                { copvr::ProfileSpan timing(vrProfile,"optic_camera_sync_cpu",dwFrame); vr.syncCamera(1); }
                GEnv.Render->SetCacheXform(mView,mProject);
                if(RenderBegin()) {
                    { copvr::ProfileSpan timing(vrProfile,"optics_render_cpu",dwFrame);
                      copvr::ProfileSpan kindTiming(vrProfile,opticsKind==COPVR_OPTICS_BINOCULAR?"binocular_render_cpu":"scope_render_cpu",dwFrame);
                      seqRender.Process(); }
                    void* opticalTexture=vr.getBuffer();
                    if(opticalTexture) { vr.copyOptics(opticalTexture); vr.releaseBuffer(opticalTexture); }
                    g_bRendering=false; GEnv.Render->End();
                }
                vr.setOptics(0);
                }
            }
            // Lens buffers and dimensions have been restored. Start background
            // game work only after the transient lens resolution has gone away.
            launchParallelRender();
            const int eyeCount=frame.menu==1?1:2;
            auto installEyeCamera = [&](int eye) {
                const auto& view = frame.eyes[eye];
                auto worldDirection = [&](const float* local)
                {
                    Fvector value; value.mul(baseRight,local[0]);
                    value.mad(baseTop,local[1]); value.mad(baseDirection,local[2]);
                    return value;
                };
                vCameraPosition.add(basePosition,worldDirection(view.position));
                vCameraDirection = worldDirection(view.direction); vCameraDirection.normalize();
                vCameraTop = worldDirection(view.up); vCameraTop.normalize();
                vCameraRight.crossproduct(vCameraTop,vCameraDirection); vCameraRight.normalize();
                mView.build_camera_dir(vCameraPosition,vCameraDirection,vCameraTop);
                const float l=tanf(view.left),r=tanf(view.right),u=tanf(view.upAngle),d=tanf(view.downAngle);
                constexpr float nearPlane=copvr::headsetNearPlane;
                mProject.identity(); mProject._44=0.f; mProject._11=2.f/(r-l); mProject._22=2.f/(u-d);
                mProject._31=-(r+l)/(r-l); mProject._32=-(u+d)/(u-d);
                mProject._33=farPlane/(farPlane-nearPlane); mProject._34=1.f;
                mProject._43=-nearPlane*farPlane/(farPlane-nearPlane);
                mInvView.invert(mView); mFullTransform.mul(mProject,mView); mInvFullTransform.invert_44(mFullTransform);
            };
            // Both gameplay views belong to the same xrLocateViews result.
            // A spatial-screen frame may provide only the single rendered view.
            for (int eye=0; eye<eyeCount; ++eye)
            {
                installEyeCamera(eye);
#if defined(XR_PLATFORM_ANDROID)
                float jitter[2]{};
                // Use the original eye origin before the floating-point
                // round trip through the world-to-view matrix.
                Fmatrix temporalEye = mInvView;
                temporalEye.c.set(vCameraPosition);
                copvr_temporal_camera(eye,dwFrame,frame.menu==0 && frame.focused && !loading && !Paused() && !opticsKind,
                    &temporalEye._11,&mView._11,&mProject._11,copvr::headsetNearPlane,farPlane,jitter);
                mProject._31+=jitter[0];
                mProject._32+=jitter[1];
#endif
                copvr::stereo::cameras[eye].capture();
            }
            copvr::stereo::frame = dwFrame;
            copvr::stereo::active = frame.menu == 0;
#if defined(XR_PLATFORM_ANDROID)
            void* pendingLeft=nullptr;
            const bool trialFrame=frame.menu==0&&frame.focused&&eyeCount==2;
            bool sealed=false;
            const auto* uiData=ImGui::GetDrawData();
            copvr_dual_plan(dwFrame,trialFrame && !loading && opticsKind==0 &&
                !vrRenderParallelTask && uiData && uiData->CmdListsCount==0 &&
                copvr::multiviewGpuTimersDisabled && b_is_Active && !Paused());
#endif
            for (int eye=0; eye<eyeCount; ++eye)
            {
                copvr::stereo::cameras[eye].install();
                if(vr.setUI) vr.setUI(frame.menu==2||frame.menu==3,eye);
                { copvr::ProfileSpan timing(vrProfile,eye==0?"eye0_camera_sync_cpu":"eye1_camera_sync_cpu",dwFrame); vr.syncCamera(1); }
                GEnv.Render->SetCacheXform(mView,mProject);
#if defined(XR_PLATFORM_ANDROID)
                // Keep frame/input acquisition here. The optional paired path
                // transfers only owned GL commands and the final XR packet.
                if(frame.menu==0&&frame.focused)copvr_gl_submit_begin(dwFrame,eye);
#endif
                if (!RenderBegin()) {
#if defined(XR_PLATFORM_ANDROID)
                    copvr_gl_submit_end();
                    if(pendingLeft)vr.releaseBuffer(pendingLeft);
#endif
                    okay=false; break;
                }
                { copvr::ProfileSpan timing(vrProfile,eye==0?"eye0_render_cpu":"eye1_render_cpu",dwFrame); seqRender.Process(); }
#if defined(XR_PLATFORM_ANDROID)
                if(trialFrame&&eye==0&&copvr_batch_wants_left()){
                    // getBuffer returns a borrowed GL name. Preserve the actual
                    // left view before Present rotates the base RT index.
                    auto* data=ImGui::GetDrawData();
                    const bool eligible=!loading&&opticsKind==0&&data&&data->CmdListsCount==0;
                    void* left=vr.getBuffer();
                    if(copvr_batch_between(left,eligible)){
                        pendingLeft=left;
                        g_bRendering=false;
                        GEnv.Render->End();
                        continue;
                    }
                    if(left)vr.releaseBuffer(left);
                }
                if(eye==1 && pendingLeft){
                    void* right=vr.getBuffer();
                    sealed=copvr_dual_submit(pendingLeft,right)!=0;
                    if(right)vr.releaseBuffer(right); // borrowed GL handle
                    if(sealed){
                        vr.releaseBuffer(pendingLeft);
                        pendingLeft=nullptr;
                        RenderEnd();
                        break;
                    }
                }
                copvr_gl_submit_end();
#endif
                if(eye==0&&(frame.menu==2||frame.menu==3)&&vr.copyUI&&vr.getUITexture) {
                    void* uiTexture=vr.getUITexture();
                    if(!uiTexture||vr.copyUI(uiTexture)<0) okay=false;
                }
                m_imgui_render->Render(ImGui::GetDrawData());
                void* texture=vr.getBuffer();
#if defined(XR_PLATFORM_ANDROID)
                if(eye==1&&trialFrame)copvr_batch_finish(texture);
                if(pendingLeft){
                    copvr::ProfileSpan timing(vrProfile,"eye0_copy_out_cpu",dwFrame);
                    if(vrProfile.enabled())copvr_profile_stage("eye0.copy_out",1);
                    const int leftResult=vr.copy(0,pendingLeft);
                    if(vrProfile.enabled())copvr_profile_stage("eye0.copy_out",0);
                    vr.releaseBuffer(pendingLeft);
                    pendingLeft=nullptr;
                    if(leftResult<0){
                        if(texture)vr.releaseBuffer(texture);
                        RenderEnd();okay=false;break;
                    }
                }
#endif
                int copied=-1;
                { copvr::ProfileSpan timing(vrProfile,eye==0?"eye0_copy_out_cpu":"eye1_copy_out_cpu",dwFrame);
#if defined(XR_PLATFORM_ANDROID)
                  if(vrProfile.enabled())copvr_profile_stage(eye==0?"eye0.copy_out":"eye1.copy_out",1);
#endif
                  copied=texture ? vr.copy(eye,texture) : -1;
#if defined(XR_PLATFORM_ANDROID)
                  if(vrProfile.enabled())copvr_profile_stage(eye==0?"eye0.copy_out":"eye1.copy_out",0);
#endif
                }
                if (texture) vr.releaseBuffer(texture);
                if (eye==eyeCount-1) RenderEnd();
                else { g_bRendering=false; GEnv.Render->End(); }
                if(copied<0) { okay=false; break; }
            }
#if defined(XR_PLATFORM_ANDROID)
            if(vrProfile.enabled())copvr_profile_stage("frame_gpu_total",0);
#endif
#if defined(XR_PLATFORM_ANDROID)
            if(!sealed)
#endif
            if(vr.end()<0) okay=false;
            if (vrRenderParallelTask)
            {
                copvr::ProfileSpan timing(vrProfile, "parallel_render_wait_cpu", dwFrame);
                TaskScheduler->Wait(*vrRenderParallelTask);
            }
            copvr::profileSession().state(loading?"loading":(frame.menu?"menu":"gameplay"),frame.focused!=0,okay);
            if(vr.setUI) vr.setUI(0,0);
            vr.renderingStereo=false;
            copvr::stereo::active=false;
            if(!okay) vr.failed("render/copy");
#if defined(XR_PLATFORM_ANDROID)
            else if(sealed) { /* Count success only at retirement. */ }
#endif
            else if (++vr.frames % 300 == 0) { Msg("* CoPVR: submitted VR frames %llu menu_quad=%u",vr.frames,frame.menu); FlushLog(); }
            vCameraPosition=basePosition; vCameraDirection=baseDirection; vCameraTop=baseTop; vCameraRight=baseRight;
            mView=baseView; mProject=baseProject; mInvView.invert(mView);
            mFullTransform.mul(mProject,mView); mInvFullTransform.invert_44(mFullTransform);
            vCameraPositionSaved=basePosition; vCameraDirectionSaved=baseDirection;
            vCameraTopSaved=baseTop; vCameraRightSaved=baseRight;
            mViewSaved=mView; mProjectSaved=mProject; mFullTransformSaved=mFullTransform;
            GEnv.Render->SetCacheXform(mView,mProject);
            renderTotalReal.End(); renderTotalReal.FrameEnd();
            stats.RenderTotal.accum=renderTotalReal.accum;
            return;
        }
    }
#endif
    if (b_is_Active && RenderBegin())
    {
        {
            ZoneScopedN("Render process");
            seqRender.Process(); // all rendering is done here
        }

        CalcFrameStats();
        Statistic->Show();

        ImGui::Render();
        m_imgui_render->Render(ImGui::GetDrawData());
        UpdateViewports();

        RenderEnd(); // Present goes here
    }
    else
    {
        UpdateViewports();
    }
    renderTotalReal.End();
    renderTotalReal.FrameEnd();
    stats.RenderTotal.accum = renderTotalReal.accum;
}

#include "copvr/compiler_profile.hpp"
#if defined(__ANDROID__)
#include "copvr/arch_series.hpp"
extern "C" void xr_lb_mode(bool,unsigned*);
static void archFrame(unsigned frame)
{
    static const bool cpu=std::strstr(Core.Params,"-copvr_arch_cpu")!=nullptr;
    static const bool render=std::strstr(Core.Params,"-copvr_arch_render")!=nullptr;
    static const bool active=(cpu!=render)&&std::getenv("COPVR_PROFILE_DIR")&&
        std::strstr(Core.Params,"-copvr_joint_static_validate")&&
        std::strstr(Core.Params,"-copvr_gc_prefetch")&&!std::strstr(Core.Params,"-copvr_gc_onepass_ab")&&
        !std::strstr(Core.Params,"-copvr_gc_prefetch_ab")&&!std::strstr(Core.Params,"-copvr_render_suite");
    auto& a=copvr::arch::session;
    if(!active||a.done||!a.ready)return;
    a.cpu=cpu;
    const bool change=a.tick(copvr::profileClockMs());
    copvr::arch::published.store(a.mode,std::memory_order_relaxed);
    unsigned prev[4];
    xr_lb_mode((a.mode&copvr::arch::bridge)!=0,prev);
    if(change){
        char text[224];
        std::snprintf(text,sizeof text,"frame=%u block=%u cpu=%u requested=%u mode=%u failed=%u verified=%u ms=%u",
            frame,a.block,unsigned(cpu),a.target(),a.mode,a.failed,a.verified,a.duration());
        copvr::profileEvent("optimization",a.done?"arch_end":"arch_block",text);
    }else if(copvr::profileDetailedFrame(frame)){
        char text[200];
        std::snprintf(text,sizeof text,"frame=%u block=%u mode=%u reads=%u writes=%u tags=%u skips=%u",
            frame-1,a.block,a.mode,prev[0],prev[1],prev[2],prev[3]);
        copvr::profileEvent("optimization","arch_bridge",text);
    }
}
#endif

void CRenderDevice::ProcessFrame()
{
    ZoneScoped;

    if (!BeforeFrame())
        return;

    const u64 frameStartTime = TimerGlobal.GetElapsed_ms();

    const u64 profileFrameId=dwFrame+1; // FrameMove increments dwFrame.
    copvr::profileSession().begin(profileFrameId);
#if defined(__ANDROID__)
    archFrame(unsigned(profileFrameId));
#endif
    copvr::ProfileSpan frameTiming(vrProfile,"process_frame_cpu_wall",profileFrameId);
    { copvr::ProfileSpan timing(vrProfile,"simulation_cpu",profileFrameId); FrameMove(); }

    { copvr::ProfileSpan timing(vrProfile,"camera_cpu",dwFrame); OnCameraUpdated(); }

    const auto& processSeqParallel = TaskScheduler->AddTask([this,profileFrame=dwFrame]
    {
        ZoneScopedN("ProcessParallelSequence");
        copvr::GameCpuSpan cpuBatch("parallel.batch",profileFrame);
        {
            copvr::GameCpuSpan cpuDelegates("parallel.delegates",profileFrame);
            for (u32 pit = 0; pit < seqParallel.size(); pit++)
                seqParallel[pit]();
        }
        seqParallel.clear();
        { copvr::GameCpuSpan cpuFrameMT("parallel.seq_frame_mt",profileFrame);seqFrameMT.Process(); }
    });

    // VR installs per-eye cameras; finish CPU readers before changing them.
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    if (copvr_engine::hook().requested()) {
        copvr::ProfileSpan timing(vrProfile,"parallel_wait_cpu",dwFrame);
        TaskScheduler->Wait(processSeqParallel);
    }
#endif
    { copvr::ProfileSpan timing(vrProfile,"render_cpu_wall",dwFrame); DoRender(); }

    { copvr::ProfileSpan timing(vrProfile,"parallel_tail_wait_cpu",dwFrame); TaskScheduler->Wait(processSeqParallel); }
    if (!seqParallelRender.empty())
    {
        copvr::GameCpuSpan cpuDelegates("parallel.render_delegates_tail", dwFrame);
        for (u32 pit = 0; pit < seqParallelRender.size(); ++pit)
            seqParallelRender[pit]();
        seqParallelRender.clear();
    }
    copvr::profileSession().end();
    copvr::spawnProfileTrace().flushIfDue();
    copvr::dumpCompilerProfile(dwFrame);

    const u64 frameEndTime = TimerGlobal.GetElapsed_ms();
    const u64 frameTime = frameEndTime - frameStartTime;

    u32 updateDelta = 1000 / ps_fps_limit;

    if (GEnv.isDedicatedServer)
        updateDelta = 1000 / g_svDedicateServerUpdateReate;

    else if (Paused() || g_pGameLevel == nullptr)
        updateDelta = 1000 / ps_fps_limit_in_menu;

#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    if (copvr_engine::hook().enabled) updateDelta = 0; // xrWaitFrame paces VR
#endif

    if (frameTime < updateDelta)
        Sleep(updateDelta - frameTime);

    if (!b_is_Active)
        Sleep(1);
}

void CRenderDevice::ProcessEvent(const SDL_Event& event)
{
    ZoneScoped;

    switch (event.type)
    {
    case SDL_DISPLAYEVENT:
    {
        switch (event.display.type)
        {
        case SDL_DISPLAYEVENT_ORIENTATION:
        case SDL_DISPLAYEVENT_CONNECTED:
        case SDL_DISPLAYEVENT_DISCONNECTED:
            CleanupVideoModes();
            FillVideoModes();
            if (event.display.display == psDeviceMode.Monitor && event.display.type != SDL_DISPLAYEVENT_CONNECTED)
                Reset();
            else
                UpdateWindowProps();
            break;
        } // switch (event.display.type)
        break;
    }
    case SDL_WINDOWEVENT:
    {
        const auto window = SDL_GetWindowFromID(event.window.windowID);
        if (!window)
            break;
        ImGuiViewport* viewport = ImGui::FindViewportByPlatformHandle(window);
        if (!viewport)
            break;

        switch (event.window.event)
        {
        case SDL_WINDOWEVENT_MOVED:
        {
            if (window == m_sdlWnd)
            {
                UpdateWindowRects();
            }
            if (viewport)
                viewport->PlatformRequestMove = true;
            break;
        }

        case SDL_WINDOWEVENT_DISPLAY_CHANGED:
            psDeviceMode.Monitor = event.window.data1;
            break;

        case SDL_WINDOWEVENT_RESIZED:
            if (window == m_sdlWnd)
                UpdateWindowRects();
            break;

        case SDL_WINDOWEVENT_SIZE_CHANGED:
        {
            if (window == m_sdlWnd)
            {
                UpdateWindowRects();

                if (static_cast<int>(psDeviceMode.Width) == event.window.data1 &&
                    static_cast<int>(psDeviceMode.Height) == event.window.data2)
                    break; // we don't need to reset device if resolution wasn't really changed

                psDeviceMode.Width = event.window.data1;
                psDeviceMode.Height = event.window.data2;

#if defined(XR_PLATFORM_ANDROID)
                if (strstr(Core.Params, "-copvr") && copvr_engine::hook().enabled)
                    break; // VR swapchains own eye resolution; avoid resetting OpenXR on Android surface resize
#endif
                Reset();
            }
            if (viewport)
                viewport->PlatformRequestResize = true;

            break;
        }

        case SDL_WINDOWEVENT_CLOSE:
        {
            if (viewport)
                viewport->PlatformRequestClose = true;

            if (window == m_sdlWnd)
            {
                Engine.Event.Defer("KERNEL:disconnect");
                Engine.Event.Defer("KERNEL:quit");
            }
            break;
        }
        } // switch (event.window.event)
    }
    } // switch (event.type)

    editor().ProcessEvent(event);
}

void CRenderDevice::Run()
{
#if defined(XR_PLATFORM_ANDROID)
    if(std::strstr(Core.Params,"-copvr_dual_frame")){
        dualProducer=SDL_ThreadID();
        SDL_AddEventWatch(dualLifecycle,nullptr);
    }
#endif
    ZoneScoped;

    g_bLoaded = false;
    Log("Starting engine...");

    // Startup timers and calculate timer delta
    dwTimeGlobal = 0;
    Timer_MM_Delta = 0;
    {
        const u32 time_mm = CPU::GetTicks();
        while (CPU::GetTicks() == time_mm)
            ; // wait for next tick
        const u32 time_system = CPU::GetTicks();
        const u32 time_local = TimerAsync();
        Timer_MM_Delta = time_system - time_local;
    }

    SDL_HideWindow(m_sdlWnd); // workaround for SDL bug
    UpdateWindowProps();
    SDL_ShowWindow(m_sdlWnd);
    SDL_RaiseWindow(m_sdlWnd);
}

void CRenderDevice::Shutdown()
{
    copvr_dual_barrier();
#if defined(XR_PLATFORM_ANDROID)
    if(dualProducer)SDL_DelEventWatch(dualLifecycle,nullptr);
#endif
    ZoneScoped;
    seqAppEnd.Process();
}

u32 app_inactive_time = 0;
u32 app_inactive_time_start = 0;

void CRenderDevice::FrameMove()
{
    ZoneScoped;

    dwFrame++;
    Core.dwFrame = dwFrame;
    copvr::GameCpuSpan cpuFrameMove("frame_move.total",dwFrame);
    {
    copvr::GameCpuSpan cpuClockUi("detail.frame_move.clock_imgui_begin",dwFrame,true);
    dwTimeContinual = TimerMM.GetElapsed_ms() - app_inactive_time;

    fTimeDeltaReal = Timer.GetElapsed_sec();
    if (!_valid(fTimeDeltaReal))
        fTimeDeltaReal = EPS_S + EPS_S;
    Timer.Start(); // previous frame

    if (psDeviceFlags.test(rsConstantFPS))
    {
        // 20ms = 50fps
        // fTimeDelta = 0.020f;
        // fTimeGlobal += 0.020f;
        // dwTimeDelta = 20;
        // dwTimeGlobal += 20;
        // 33ms = 30fps
        fTimeDelta = 0.033f;
        fTimeGlobal += 0.033f;
        dwTimeDelta = 33;
        dwTimeGlobal += 33;
    }
    else
    {
        if (Paused())
            fTimeDelta = 0.0f;
        else
        {
            fTimeDelta = 0.1f * fTimeDelta + 0.9f * fTimeDeltaReal; // smooth random system activity - worst case ~7% error
            clamp(fTimeDelta, EPS_S + EPS_S, .1f); // limit to 10fps minimum
        }
        fTimeGlobal = TimerGlobal.GetElapsed_sec();
        const u32 _old_global = dwTimeGlobal;
        dwTimeGlobal = TimerGlobal.GetElapsed_ms();
        dwTimeDelta = dwTimeGlobal - _old_global;
    }
    ImGui::GetIO().DeltaTime = fTimeDeltaReal;

    m_imgui_render->Frame();
    ImGui::NewFrame();
    }

    // Frame move
    stats.EngineTotal.FrameStart();
    stats.EngineTotal.Begin();
    // TODO: HACK to test loading screen.
    // if(!g_bLoaded)

    { copvr::GameCpuSpan cpuFrameSequence("frame_move.seq_frame",dwFrame);seqFrame.Process(); }

    g_bLoaded = true;
    // else
    // seqFrame.Process(rp_Frame);
    stats.EngineTotal.End();
    stats.EngineTotal.FrameEnd();

    { copvr::GameCpuSpan cpuUiEnd("detail.frame_move.imgui_end",dwFrame,true);ImGui::EndFrame(); }
}

ENGINE_API bool bShowPauseString = true;

void CRenderDevice::Pause(bool bOn, bool bTimer, bool bSound, [[maybe_unused]] pcstr reason)
{
    static int snd_emitters_ = -1;
    if (g_bBenchmark || GEnv.isDedicatedServer)
        return;

    if (bOn)
    {
        if (!Paused())
        {
            if (editor_mode())
                bShowPauseString = false;
#ifdef DEBUG
            else if (xr_strcmp(reason, "li_pause_key_no_clip") == 0)
                bShowPauseString = false;
#endif
            else
                bShowPauseString = true;
        }
        if (bTimer && (!g_pGamePersistent || g_pGamePersistent->CanBePaused()))
        {
            g_pauseMngr().Pause(true);
#ifdef DEBUG
            if (xr_strcmp(reason, "li_pause_key_no_clip") == 0)
                TimerGlobal.Pause(false);
#endif
        }
        if (bSound && GEnv.Sound)
            snd_emitters_ = GEnv.Sound->pause_emitters(true);
    }
    else
    {
        if (bTimer && g_pauseMngr().Paused())
        {
            fTimeDelta = EPS_S + EPS_S;
            g_pauseMngr().Pause(false);
        }
        if (bSound)
        {
            if (snd_emitters_ > 0) // avoid crash
                snd_emitters_ = GEnv.Sound->pause_emitters(false);
            else
            {
#ifdef DEBUG
                Log("GEnv.Sound->pause_emitters underflow");
#endif
            }
        }
    }
}

bool CRenderDevice::Paused() { return g_pauseMngr().Paused(); }

void CRenderDevice::OnWindowActivate(SDL_Window* window, bool activated)
{
    copvr_dual_barrier();
    ZoneScoped;

    if (editor().GetState() == editor::ide::visible_state::full)
    {
        if (window != m_sdlWnd)
        {
            if (activated)
                editor().OnAppActivate();
            else
                editor().OnAppDeactivate();
        }
        return;
    }

    if (!GEnv.isDedicatedServer && activated)
        pInput->GrabInput(true);
    else
        pInput->GrabInput(false);

    b_is_Active = activated || psDeviceFlags.test(rsAlwaysActive);

    if (activated != b_is_InFocus)
    {
        b_is_InFocus = activated;
        if (b_is_InFocus)
        {
            TaskScheduler->Pause(false);
            seqAppActivate.Process();
            app_inactive_time += TimerMM.GetElapsed_ms() - app_inactive_time_start;
        }
        else
        {
            app_inactive_time_start = TimerMM.GetElapsed_ms();
            seqAppDeactivate.Process();
            TaskScheduler->Pause(true);
        }
    }
}

void CRenderDevice::time_factor(const float time_factor)
{
    Timer.time_factor(time_factor);
    TimerGlobal.time_factor(time_factor);
    if (!strstr(Core.Params, "-sound_constant_speed"))
        psSoundTimeFactor = time_factor; //--#SM+#--
}

void CRenderDevice::AddSeqFrame(pureFrame* f, bool mt)
{
    if (mt)
        seqFrameMT.Add(f, REG_PRIORITY_HIGH);
    else
        seqFrame.Add(f, REG_PRIORITY_LOW);
}

void CRenderDevice::RemoveSeqFrame(pureFrame* f)
{
    seqFrameMT.Remove(f);
    seqFrame.Remove(f);
}

void CRenderDevice::script_register(lua_State* luaState)
{
    using namespace luabind;
    module(luaState)
    [
        class_<CRenderDevice>("render_device")
            .def_readonly("width", &CRenderDevice::dwWidth)
            .def_readonly("height", &CRenderDevice::dwHeight)
            .def_readonly("time_delta", &CRenderDevice::dwTimeDelta)
            .def_readonly("f_time_delta", &CRenderDevice::fTimeDelta)
            .def_readonly("cam_pos", &CRenderDevice::vCameraPosition)
            .def_readonly("cam_dir", &CRenderDevice::vCameraDirection)
            .def_readonly("cam_top", &CRenderDevice::vCameraTop)
            .def_readonly("cam_right", &CRenderDevice::vCameraRight)
            //			.def_readonly("view",					&CRenderDevice::mView)
            //			.def_readonly("projection",				&CRenderDevice::mProject)
            //			.def_readonly("full_transform",			&CRenderDevice::mFullTransform)
            .def_readonly("fov", &CRenderDevice::fFOV)
            .def_readonly("aspect_ratio", &CRenderDevice::fASPECT)
            .def_readonly("precache_frame", &CRenderDevice::dwPrecacheFrame)
            .def_readonly("frame", &CRenderDevice::dwFrame)
            .def("time_global", +[](const CRenderDevice* self)
            {
                return (self->dwTimeGlobal);
            })
            .def("is_paused", +[](CRenderDevice* device)
            {
                return device->Paused();
            })
            .def("pause", +[](CRenderDevice* device, bool b)
            {
                device->Pause(b, TRUE, FALSE, "set_device_paused_script");
            }),

        def("app_ready", +[]()
        {
            return g_pGamePersistent->IsLoaded();
        }),
        def("device", +[]()
        {
            return &Device;
        }),
        def("time_global", +[]()
        {
            return Device.dwTimeGlobal;
        }),
        def("time_global_async", +[]()
        {
            return Device.TimerAsync_MMT();
        })
    ];
};

void CLoadScreenRenderer::Start(bool b_user_input)
{
    Device.seqFrame.Add(this, 0);
    Device.seqRender.Add(this, 0);
    m_registered = true;
    m_need_user_input = b_user_input;

    g_pGamePersistent->ShowLoadingScreen(true);
    g_pGamePersistent->LoadBegin();
}

void CLoadScreenRenderer::Stop()
{
    if (!m_registered)
        return;
    Device.seqFrame.Remove(this);
    Device.seqRender.Remove(this);

    m_registered = false;
    m_need_user_input = false;

    g_pGamePersistent->ShowLoadingScreen(false);
    g_pGamePersistent->LoadEnd();
}

void CLoadScreenRenderer::OnFrame()
{
    g_pGamePersistent->LoadStage(false);
}

void CLoadScreenRenderer::OnRender()
{
    g_pGamePersistent->load_draw_internal();
}
