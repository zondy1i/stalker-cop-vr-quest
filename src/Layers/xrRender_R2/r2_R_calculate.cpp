#include "stdafx.h"
#include "copvr/renderer_profile.hpp"
#include "copvr/perf_ab_experiment.hpp"
#ifdef XR_RENDER_GLES
#include "copvr/stereo_camera.hpp"
#endif
#if defined(USE_DX11) || defined(USE_OGL)
extern "C" int copvr_motion_view_index();
#else
static int copvr_motion_view_index(){return -1;}
#endif

#include "xrEngine/CustomHUD.h"
#include "xrCore/Threading/TaskManager.hpp"

namespace xray::render::RENDER_NAMESPACE
{
float g_fSCREEN;

extern float r_dtex_range;
extern float r_ssaDISCARD;
extern float r_ssaDONTSORT;
extern float r_ssaLOD_A;
extern float r_ssaLOD_B;
extern float r_ssaHZBvsTEX;
extern float r_ssaGLOD_start, r_ssaGLOD_end;

extern int ps_r2_mt_calculate;
extern int ps_r2_mt_render;


//-----
void render_main::init()
{
    o.mt_calc_enabled = RImplementation.o.mt_calculate && !RImplementation.o.oldshadowcascades && !ps_r2_ls_flags.test(R2FLAG_ZFILL);
    o.mt_draw_enabled = false; // always on imm context
    o.active = true; // always active
}

void render_main::calculate()
{
    copvr::RendererProfilePass timing("visibility_build",copvr_motion_view_index(),Device.dwFrame,false);
    ZoneScoped;

    auto& dsgraph_main = RImplementation.get_imm_context();

    dsgraph_main.o.phase = CRender::PHASE_NORMAL;
    dsgraph_main.r_pmask(true, true, true); // enable priority "0,1",+ capture wmarks
    if (RImplementation.r_sun.o.active && RImplementation.o.oldshadowcascades)
        dsgraph_main.set_Recorder(&RImplementation.main_coarse_structure); // this is a show-stopper. Can't be paralleled with sun
    else
        dsgraph_main.set_Recorder(nullptr);
    dsgraph_main.o.use_hom = true;
    dsgraph_main.o.is_main_pass = true;
    dsgraph_main.o.sector_id = RImplementation.last_sector_id;
    dsgraph_main.o.portal_traverse_flags =
        CPortalTraverser::VQ_HOM | CPortalTraverser::VQ_SSA | CPortalTraverser::VQ_FADE;
    dsgraph_main.o.spatial_traverse_flags = ISpatial_DB::O_ORDERED;
    dsgraph_main.o.spatial_types = STYPE_RENDERABLE | STYPE_LIGHTSOURCE;
    dsgraph_main.o.view_pos = Device.vCameraPosition;
    dsgraph_main.o.xform = Device.mFullTransform;
    if (dsgraph_main.preserve_for_stereo_eye1)
    {
        // Widen horizontal FOV symmetrically on Eye 0 (~11%) to cover Eye 1's outer asymmetric edge cleanly
        Fmatrix stereoProj = Device.mProject;
        stereoProj._11 *= 0.90f;
        stereoProj._31 = 0.f;
        Fmatrix stereoFull;
        stereoFull.mul(stereoProj, Device.mView);
        dsgraph_main.o.view_frustum.CreateFromMatrix(stereoFull, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
    }
    else
    {
        dsgraph_main.o.view_frustum = RImplementation.ViewBase;
    }
    dsgraph_main.o.query_box_side = VIEWPORT_NEAR + EPS_L;
    dsgraph_main.o.precise_portals = true;
    dsgraph_main.o.mt_calculate = o.mt_calc_enabled;

    dsgraph_main.build_subspace();
}

void render_main::render()
{
    // TODO
}

//-----

void CRender::Calculate()
{
    copvr::RendererProfilePass timing("calculate_total",copvr_motion_view_index(),Device.dwFrame,false);
    ZoneScopedN("r2_calculate");

    // Transfer to global space to avoid deep pointer access
    float fov_factor = _sqr(90.f / Device.fFOV);
    g_fSCREEN = float(Target->get_width(RCache) * Target->get_height(RCache)) * fov_factor * (EPS_S + ps_r__LOD);
    // In VR, wide ~104 deg FOV + square eye RT makes g_fSCREEN ~3x smaller than a 1080p 67-deg monitor,
    // causing trees/buildings to pop into flat 2D FLOD sprites and stripping detail textures way too close.
    // Compensate geometry/LOD/detail thresholds while keeping grass discard lean for FPS.
    float vrLodScreen = g_fSCREEN;
    if (strstr(Core.Params, "-copvr"))
        vrLodScreen = _max(g_fSCREEN * 2.4f, 3.6e6f * (EPS_S + ps_r__LOD));
    r_ssaDISCARD = _sqr(ps_r__ssaDISCARD) / _max(g_fSCREEN, vrLodScreen * 0.65f);
    r_ssaDONTSORT = _sqr(ps_r__ssaDONTSORT / 3) / g_fSCREEN;
    r_ssaLOD_A = _sqr(ps_r2_ssaLOD_A / 3) / vrLodScreen;
    r_ssaLOD_B = _sqr(ps_r2_ssaLOD_B / 3) / vrLodScreen;
    r_ssaGLOD_start = _sqr(ps_r__GLOD_ssa_start / 3) / vrLodScreen;
    r_ssaGLOD_end = _sqr(ps_r__GLOD_ssa_end / 3) / vrLodScreen;
    r_ssaHZBvsTEX = _sqr(ps_r__ssaHZBvsTEX / 3) / vrLodScreen;
    r_dtex_range = ps_r2_df_parallax_range * vrLodScreen / (1024.f * 768.f);

    // Configure
    o.distortion    = o.distortion_enabled;
#ifdef USE_DX11
    o.mt_calculate  = ps_r2_mt_calculate > 0;
    o.mt_render     = ps_r2_mt_render > 0;
#else
    o.mt_calculate  = 0; // GLES requires main-thread EGL context for lazy visual/magazine model_Create
    o.mt_render     = 0; // OpenGL does not support parallel draw calls
#endif

    if (m_bFirstFrameAfterReset)
        return;

    auto& dsgraph_main = get_imm_context();

    // Sharing final eye0 queues is experimental: widening only _11 does not
    // bound two translated asymmetric eyes, and HOM/portals/SSA remain eye0's.
    // Keep the accepted static traversal plans, but build per-eye draw queues
    // by default so an eye0 occlusion cannot remove geometry from eye1.
    static const bool isCopvr = strstr(Core.Params, "-copvr") != nullptr;
    const int vrView = isCopvr ? copvr_motion_view_index() : -1;
#ifdef XR_RENDER_GLES
    const bool pairedRight = copvr::stereo::active && vrView == 1 && copvrPrimaryFrame == Device.dwFrame;
    if (!pairedRight && copvrRightGeometry)
    {
        copvrRightGeometry->clear_all_render_maps();
        copvrRightLights.clear();
        copvrRightViewSelection.clear();
        copvrPrimaryFrame = u32(-1);
    }
#endif
    static const bool noStereoReuse = strstr(Core.Params, "-copvr_no_stereo_vis_reuse") != nullptr;
    static const bool stereoReuseRequested = strstr(Core.Params, "-copvr_stereo_vis_reuse") != nullptr;
    static const bool stereoQueueAB = strstr(Core.Params, "-copvr_stereo_queue_ab") != nullptr;
    static copvr::PerfABBlocks stereoBlocks;
    if (stereoQueueAB && vrView == 0 && stereoBlocks.update(copvr::profileClockMs()))
    {
        char text[160];
        std::snprintf(text, sizeof(text), "frame=%u block=%llu reuse=%u block_ms=8000",
            Device.dwFrame, (unsigned long long)stereoBlocks.block(), unsigned(!stereoBlocks.control()));
        copvr::profileEvent("stability", "stereo_queue_ab_block", text);
    }
    const bool allowStereoVisReuse = isCopvr && !noStereoReuse &&
        (stereoQueueAB ? !stereoBlocks.control() : stereoReuseRequested);
    static u32 s_stereoVisFrame = u32(-1);
    const bool reuseEye0Visibility = allowStereoVisReuse && vrView == 1 &&
        s_stereoVisFrame == Device.dwFrame && dsgraph_main.preserve_for_stereo_eye1;

    if (reuseEye0Visibility)
    {
        // Eye 1 will consume and clear the preserved queues from Eye 0
        dsgraph_main.preserve_for_stereo_eye1 = false;
    }
    else
    {
        // Safety guard: if an earlier Eye 0 preserved maps but Eye 1 was skipped (menu/abort/optics), clear them now.
        if (dsgraph_main.preserve_for_stereo_eye1)
        {
            dsgraph_main.clear_all_render_maps();
            dsgraph_main.preserve_for_stereo_eye1 = false;
        }
        if (allowStereoVisReuse && vrView == 0 && !ps_r2_ls_flags.test(R2FLAG_ZFILL))
        {
            dsgraph_main.preserve_for_stereo_eye1 = true;
            s_stereoVisFrame = Device.dwFrame;
        }
    }

    // Detect camera-sector
    static Fvector s_lastSectorPos{ flt_max, flt_max, flt_max };
    if (!reuseEye0Visibility && !s_lastSectorPos.similar(Device.vCameraPosition, EPS_L))
    {
        s_lastSectorPos = Device.vCameraPosition;
        const auto sector_id = dsgraph_main.detect_sector(Device.vCameraPosition);
        if (sector_id != IRender_Sector::INVALID_SECTOR_ID)
        {
            if (sector_id != last_sector_id)
                g_pGamePersistent->OnSectorChanged(sector_id);

            last_sector_id = sector_id;
        }
    }

    if (!reuseEye0Visibility)
    {
        Lights.Update();

        // Check if we touch some light even trough portal
        static xr_vector<ISpatial*> spatial_lights;
        g_pGamePersistent->SpatialSpace.q_sphere(spatial_lights, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, EPS_L);
        for (auto spatial : spatial_lights)
        {
            if (spatial->GetSpatialData().type & STYPEFLAG_INVALIDSECTOR)
            {
                const auto& entity_pos = spatial->spatial_sector_point();
                spatial->spatial_updatesector(dsgraph_main.detect_sector(entity_pos));
            }

            const auto sector_id = spatial->GetSpatialData().sector_id;
            if (sector_id == IRender_Sector::INVALID_SECTOR_ID)
                continue; // disassociated from S/P structure

            VERIFY(spatial->GetSpatialData().type & STYPE_LIGHTSOURCE);
            // lightsource
            light* L = (light*)spatial->dcast_Light();
            VERIFY(L);
            Lights.add_light(L);
        }
    }

    if(ProcessHOMTask)TaskScheduler->Wait(*ProcessHOMTask);

    r_main.init();
    if (o.oldshadowcascades)
        r_sun_old.init();
    else
        r_sun.init();
#if RENDER != R_R2
    r_rain.init();
#endif

    // Main calc (skipped on Eye 1 when reusing Eye 0's widened stereo queues!)
    if (!reuseEye0Visibility)
    {
        BasicStats.Culling.Begin();
        {
#ifdef XR_RENDER_GLES
            if (pairedRight)
            {
                dsgraph_main.swap_render_maps(*copvrRightGeometry);
                dsgraph_main.o = copvrRightOptions;
                Lights.package = copvrRightLights;
                Lights.restore_view_selection(copvrRightViewSelection);
            }
            else
#endif
                r_main.run();
        }
        BasicStats.Culling.End();
    }

    // Rain calc
#if RENDER != R_R2
    r_rain.run();
#endif

    // Sun calc
    if (o.oldshadowcascades)
        r_sun_old.run();
    else
        r_sun.run();
}
} // namespace xray::render::RENDER_NAMESPACE
