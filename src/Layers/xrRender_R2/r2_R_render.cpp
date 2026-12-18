#include "stdafx.h"
#include "copvr/renderer_profile.hpp"
#ifdef XR_RENDER_GLES
#include "copvr/spot_light_preparation.hpp"
#include "copvr/perf_ab_experiment.hpp"
#endif
#if defined(USE_DX11) || defined(USE_OGL)
extern "C" int copvr_motion_view_index();
#else
static int copvr_motion_view_index(){return -1;}
#endif

#include "xrCore/Threading/TaskManager.hpp"

#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/CustomHUD.h"
#include "xrEngine/xr_object.h"

#include "Layers/xrRender/FBasicVisual.h"
#ifdef XR_RENDER_GLES
#include "copvr/renderer_multiview.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
#ifdef XR_RENDER_GLES
namespace
{
class UniformBulkProfile
{
    bool active{};
    bool previousBulkStatistics{}, previousSpotStatistics{};
    int view{};
    u32 frame{};
    UniformShadow::BulkStatistics before;
    UniformShadow::SamplerStatistics samplerBefore;
    copvr::SpotPreparationStatistics spotBefore;
public:
    UniformBulkProfile(int viewIndex, u32 frameIndex) : view(viewIndex), frame(frameIndex)
    {
        static const bool experiment = strstr(Core.Params, "-copvr_perf_ab") && std::getenv("COPVR_PROFILE_DIR");
        if (experiment && view == 0)
        {
            static copvr::PerfABBlocks blocks;
            if (blocks.update(copvr::profileClockMs()))
            {
                copvr::perfABControl = blocks.control();
                char detail[160];
                std::snprintf(detail, sizeof(detail), "frame=%u block=%llu control=%u block_ms=8000 schedule=ABBA",
                    frame, static_cast<unsigned long long>(blocks.block()), unsigned(blocks.control()));
                copvr::profileEvent("optimization", "perf_ab_block", detail);
            }
        }
        static const bool deduplicateBulk = !strstr(Core.Params, "-copvr_no_bulk_uniform_cache");
        g_uniformShadow.EnableBulkDedup(deduplicateBulk);
        static const bool bulkRows = !strstr(Core.Params, "-copvr_no_bulk_row_update");
        g_uniformShadow.EnableBulkRowUpdate(bulkRows && !copvr::perfExperimentControl());
        active = copvr::profileDetailedFrame(frame) && copvr::rendererTrace().enabled();
        previousBulkStatistics = g_uniformShadow.BulkStatisticsEnabled();
        previousSpotStatistics = copvr::spotPreparationStatistics.enabled;
        g_uniformShadow.EnableBulkStatistics(active);
        copvr::spotPreparationStatistics.enabled = active;
        if (active)
        {
            before = g_uniformShadow.GetBulkStatistics();
            samplerBefore = g_uniformShadow.GetSamplerStatistics();
            spotBefore = copvr::spotPreparationStatistics;
        }
    }
    ~UniformBulkProfile()
    {
        // Preserve any enclosing render scope (for example an optical view).
        g_uniformShadow.EnableBulkStatistics(previousBulkStatistics);
        copvr::spotPreparationStatistics.enabled = previousSpotStatistics;
        if (!active)
            return;
        const auto after = g_uniformShadow.GetBulkStatistics();
        char detail[256];
        std::snprintf(detail, sizeof(detail),
            "frame=%u view=%d attempts=%llu uploads=%llu skipped=%llu submitted_rows=%llu uploaded_rows=%llu",
            frame, view,
            static_cast<unsigned long long>(after.attempts - before.attempts),
            static_cast<unsigned long long>(after.uploads - before.uploads),
            static_cast<unsigned long long>(after.skipped - before.skipped),
            static_cast<unsigned long long>(after.submittedRows - before.submittedRows),
            static_cast<unsigned long long>(after.uploadedRows - before.uploadedRows));
        copvr::profileEvent("optimization", "bulk_uniform_cache", detail);
        const auto samplerAfter = g_uniformShadow.GetSamplerStatistics();
        std::snprintf(detail, sizeof(detail), "frame=%u view=%d attempts=%llu uploads=%llu skipped=%llu",
            frame, view,
            static_cast<unsigned long long>(samplerAfter.attempts - samplerBefore.attempts),
            static_cast<unsigned long long>(samplerAfter.uploads - samplerBefore.uploads),
            static_cast<unsigned long long>(samplerAfter.skipped - samplerBefore.skipped));
        copvr::profileEvent("optimization", "sampler_uniform_cache", detail);
        const auto spotAfter = copvr::spotPreparationStatistics;
        std::snprintf(detail, sizeof(detail), "frame=%u view=%d attempts=%llu hits=%llu misses=%llu",
            frame, view,
            static_cast<unsigned long long>(spotAfter.attempts - spotBefore.attempts),
            static_cast<unsigned long long>(spotAfter.hits - spotBefore.hits),
            static_cast<unsigned long long>((spotAfter.attempts - spotBefore.attempts) - (spotAfter.hits - spotBefore.hits)));
        copvr::profileEvent("optimization", "spot_light_preparation", detail);
    }
};
}
#endif

void CRender::RenderMenu()
{
#if defined(USE_DX11)
    TracyD3D11Zone(HW.profiler_ctx, "render_menu");
#endif
    PIX_EVENT(render_menu);
    //	Globals
    RCache.set_CullMode(CULL_CCW);
    RCache.set_Stencil(FALSE);
    RCache.set_ColorWriteEnable();

    // Main Render
    {
        Target->u_setrt(RCache, Target->rt_Generic_0, nullptr, nullptr, Target->rt_Base_Depth); // LDR RT
        g_pGamePersistent->OnRenderPPUI_main(); // PP-UI
    }
    // Distort
    {
        Target->u_setrt(RCache, Target->rt_Generic_1, nullptr, nullptr, Target->rt_Base_Depth); // Now RT is a distortion mask
        RCache.ClearRT(Target->rt_Generic_1, color_rgba(127, 127, 0, 127));
        g_pGamePersistent->OnRenderPPUI_PP(); // PP-UI
    }

    // Actual Display
    Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, Target->get_base_rt(), 0, 0, Target->get_base_zb());
    RCache.set_Shader(Target->s_menu);
    RCache.set_Geometry(Target->g_menu);

    Fvector2 p0, p1;
    u32 Offset;
    u32 C = color_rgba(255, 255, 255, 255);
    float _w = float(Device.dwWidth);
    float _h = float(Device.dwHeight);
    float d_Z = EPS_S;
    float d_W = 1.f;
    p0.set(.5f / _w, .5f / _h);
    p1.set((_w + .5f) / _w, (_h + .5f) / _h);

    FVF::TL* pv = (FVF::TL*)RImplementation.Vertex.Lock(4, Target->g_menu->vb_stride, Offset);
#if defined(USE_DX11)
    pv->set(EPS, float(_h + EPS), d_Z, d_W, C, p0.x, p1.y);
    pv++;
    pv->set(EPS, EPS, d_Z, d_W, C, p0.x, p0.y);
    pv++;
    pv->set(float(_w + EPS), float(_h + EPS), d_Z, d_W, C, p1.x, p1.y);
    pv++;
    pv->set(float(_w + EPS), EPS, d_Z, d_W, C, p1.x, p0.y);
    pv++;
#elif defined(USE_OGL)
    pv->set(EPS, EPS, d_Z, d_W, C, p0.x, p0.y);
    pv++;
    pv->set(EPS, float(_h + EPS), d_Z, d_W, C, p0.x, p1.y);
    pv++;
    pv->set(float(_w + EPS), EPS, d_Z, d_W, C, p1.x, p0.y);
    pv++;
    pv->set(float(_w + EPS), float(_h + EPS), d_Z, d_W, C, p1.x, p1.y);
    pv++;
#else
#   error No graphics API selected or enabled!
#endif
    RImplementation.Vertex.Unlock(4, Target->g_menu->vb_stride);
    RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
}

extern u32 g_r;
void CRender::Render()
{
#ifdef XR_RENDER_GLES
    UniformBulkProfile bulkProfile(copvr_motion_view_index(), Device.dwFrame);
#endif
    ZoneScoped;
#if defined(USE_DX11)
    TracyD3D11Zone(HW.profiler_ctx, "Render");
#endif
    PIX_EVENT(CRender_Render);

    g_r = 1;

    rmNormal(RCache);

    IMainMenu* pMainMenu = g_pGamePersistent ? g_pGamePersistent->m_pMainMenu : 0;
    bool bMenu = pMainMenu ? pMainMenu->CanSkipSceneRendering() : false;

    // XXX: do we need to handle case when there is level, but HUD isn't loaded yet?
    // if (!(g_pGameLevel && g_hud) || bMenu)
    if (!g_pGameLevel || bMenu)
    {
        auto& dsgraphEarly = get_imm_context();
        if (dsgraphEarly.preserve_for_stereo_eye1)
        {
            dsgraphEarly.clear_all_render_maps();
            dsgraphEarly.preserve_for_stereo_eye1 = false;
        }
        Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, Target->get_base_rt(), 0, 0, Target->get_base_zb());
        return;
    }

    if (m_bFirstFrameAfterReset)
    {
        m_bFirstFrameAfterReset = false;
        return;
    }

    //.	VERIFY					(g_pGameLevel && g_pGameLevel->pHUD);
    auto& dsgraph = get_imm_context();

    //******* Z-prefill calc - DEFERRER RENDERER
    if (ps_r2_ls_flags.test(R2FLAG_ZFILL))
    {
        PIX_EVENT(DEFER_Z_FILL);
        BasicStats.Culling.Begin();
        float z_distance = ps_r2_zfill;
        Fmatrix m_zfill, m_project;
        m_project.build_projection(deg2rad(Device.fFOV /* *Device.fASPECT*/), Device.fASPECT, VIEWPORT_NEAR,
            z_distance * g_pGamePersistent->Environment().CurrentEnv.far_plane);
        m_zfill.mul(m_project, Device.mView);

        if (last_sector_id != IRender_Sector::INVALID_SECTOR_ID)
        {
            dsgraph.o.phase = PHASE_SMAP;
            dsgraph.r_pmask(true, false); // enable priority "0"
            dsgraph.set_Recorder(nullptr);
            dsgraph.o.use_hom = true;
            dsgraph.o.is_main_pass = true;
            dsgraph.o.sector_id = last_sector_id;
            dsgraph.o.portal_traverse_flags = CPortalTraverser::VQ_HOM | CPortalTraverser::VQ_SSA | CPortalTraverser::VQ_FADE;
            dsgraph.o.spatial_traverse_flags = ISpatial_DB::O_ORDERED;
            dsgraph.o.spatial_types = STYPE_RENDERABLE | STYPE_LIGHTSOURCE;
            dsgraph.o.view_pos = Device.vCameraPosition;
            dsgraph.o.xform = m_zfill;
            dsgraph.o.view_frustum = ViewBase;
            dsgraph.o.query_box_side = VIEWPORT_NEAR + EPS_L;
            dsgraph.o.precise_portals = true;

            dsgraph.build_subspace();
        }
        BasicStats.Culling.End();
    }

    //*******
    { copvr::RendererProfilePass timing("gpu_sync_and_visibility_wait",copvr_motion_view_index(),Device.dwFrame,false);
    // Sync point
    BasicStats.WaitS.Begin();
    {
        q_sync_point.Wait(ps_r2_wait_sleep, ps_r2_wait_timeout);
    }
    BasicStats.WaitS.End();
    q_sync_point.End();

    r_main.sync();

    }

#ifdef XR_RENDER_GLES
    jointClearThisFrame=copvrMultiviewFBO&&!o.msaa&&useJointClear();
#endif
    { copvr::RendererProfilePass timing("scene_prepare",copvr_motion_view_index(),Device.dwFrame,true);
    if (ps_r2_ls_flags.test(R2FLAG_ZFILL))
    {
        // flush
        Target->phase_scene_prepare();
        dsgraph.cmd_list.set_ColorWriteEnable(FALSE);
        dsgraph.render_graph(0);
        dsgraph.cmd_list.set_ColorWriteEnable();
    }
    else
    {
#ifdef XR_RENDER_GLES
        prepareJointTarget(Target,jointClearThisFrame);
#else
        Target->phase_scene_prepare();
#endif
    }

    }

    BOOL split_the_scene_to_minimize_wait = FALSE;
    if (ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE))
        split_the_scene_to_minimize_wait = TRUE;

    //******* Main render :: PART-0	-- first
#ifdef USE_OGL
    if (psDeviceFlags.test(rsWireframe))
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
#endif
    { copvr::RendererProfilePass timing("geometry_primary",copvr_motion_view_index(),Device.dwFrame,true);
#ifdef XR_RENDER_GLES
    const bool pairedPrimary=(copvrPrimaryFrame == Device.dwFrame && copvr_motion_view_index() == 1) || copvrRenderPrimaryPair();
    // A portal/sector change or any failed eligibility test returns before
    // the joint clear. Restore the original left clear before the first draw.
    if(!pairedPrimary&&jointClearThisFrame){
        jointClearThisFrame=false;
        Target->phase_scene_prepare();
    }
    if (pairedPrimary)
    {
        // Only static geometry/HUD were prepared for eye1. Its dynamic work
        // remains here, after the complete eye0 frame, in the original order.
        if (copvr_motion_view_index() == 1) {
            copvrRestoreRightPrimary();Target->phase_scene_begin();dsgraph.render_graph(0);
            if(!split_the_scene_to_minimize_wait){dsgraph.render_lods(true,true);if(Details)Details->Render(dsgraph.cmd_list);Target->phase_scene_end();}
            else Target->disable_aniso();
        }
    }
    else
#endif
    if (!split_the_scene_to_minimize_wait)
    {
        PIX_EVENT(DEFER_PART0_NO_SPLIT);
        // level, DO NOT SPLIT
        Target->phase_scene_begin();
        dsgraph.render_hud();
        dsgraph.render_graph(0);
        dsgraph.render_lods(true, !dsgraph.preserve_for_stereo_eye1);
        if (Details)
            Details->Render(dsgraph.cmd_list);
        Target->phase_scene_end();
    }
    else
    {
        PIX_EVENT(DEFER_PART0_SPLIT);
        // level, SPLIT
        Target->phase_scene_begin();
        dsgraph.render_graph(0);
        Target->disable_aniso();
    }
#ifdef USE_OGL
    if (psDeviceFlags.test(rsWireframe))
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
#endif

    }

    { copvr::RendererProfilePass timing("light_visibility",copvr_motion_view_index(),Device.dwFrame,true);
    //******* Occlusion testing of volume-limited light-sources
    if (!strstr(Core.Params, "-copvr"))
        Target->phase_occq();
    LP_normal.clear();
    LP_pending.clear();
    if (o.msaa)
    {
#if defined(USE_DX11)
        dsgraph.cmd_list.set_ZB(Target->rt_MSAADepth->pZRT[dsgraph.cmd_list.context_id]);
#elif defined(USE_OGL)
        dsgraph.cmd_list.set_ZB(Target->rt_MSAADepth->pZRT);
#endif
    }
    {
        PIX_EVENT(DEFER_TEST_LIGHT_VIS);
        light_Package& LP = Lights.package;
        if(strstr(Core.Params,"-copvr")&&Device.dwFrame%300==0)
            Msg("* CoPVR: view lights point=%u spot=%u shadow=%u",u32(LP.v_point.size()),u32(LP.v_spot.size()),u32(LP.v_shadowed.size()));

        // stats
        Stats.l_shadowed = LP.v_shadowed.size();
        Stats.l_unshadowed = LP.v_point.size() + LP.v_spot.size();
        Stats.l_total = Stats.l_shadowed + Stats.l_unshadowed;

        // perform tests
        size_t count = 0;
        count = _max(count, LP.v_point.size());
        count = _max(count, LP.v_spot.size());
        count = _max(count, LP.v_shadowed.size());
        for (size_t it = 0; it < count; it++)
        {
            if (it < LP.v_point.size())
            {
                light* L = LP.v_point[it];
                L->vis_prepare(dsgraph.cmd_list);
                if (L->vis.pending)
                    LP_pending.v_point.push_back(L);
                else
                    LP_normal.v_point.push_back(L);
            }
            if (it < LP.v_spot.size())
            {
                light* L = LP.v_spot[it];
                L->vis_prepare(dsgraph.cmd_list);
                if (L->vis.pending)
                    LP_pending.v_spot.push_back(L);
                else
                    LP_normal.v_spot.push_back(L);
            }
            if (it < LP.v_shadowed.size())
            {
                light* L = LP.v_shadowed[it];
                L->vis_prepare(dsgraph.cmd_list);
                if (L->vis.pending)
                    LP_pending.v_shadowed.push_back(L);
                else
                    LP_normal.v_shadowed.push_back(L);
            }
        }
    }
    LP_normal.sort();
    LP_pending.sort();

    }

    { copvr::RendererProfilePass timing("geometry_secondary_decals",copvr_motion_view_index(),Device.dwFrame,true);
    //******* Main render :: PART-1 (second)
    if (split_the_scene_to_minimize_wait)
    {
        PIX_EVENT(DEFER_PART1_SPLIT);
        // skybox can be drawn here
        if (false)
        {
            Target->u_setrt(dsgraph.cmd_list, Target->rt_Generic_0_r, Target->rt_Generic_1_r, nullptr, Target->rt_MSAADepth);
            dsgraph.cmd_list.set_CullMode(CULL_NONE);
            dsgraph.cmd_list.set_Stencil(FALSE);

            // draw skybox
            dsgraph.cmd_list.set_ColorWriteEnable();
            dsgraph.cmd_list.set_Z(false);
            g_pGamePersistent->Environment().RenderSky();
            dsgraph.cmd_list.set_Z(true);
        }

        // level
        Target->phase_scene_begin();
        dsgraph.render_hud();
        dsgraph.render_lods(true, true);
        if (Details)
            Details->Render(dsgraph.cmd_list);
        Target->phase_scene_end();
    }

    if (g_pGameLevel->pHUD && g_pGameLevel->pHUD->RenderActiveItemUIQuery())
    {
        Target->phase_wallmarks();
        dsgraph.render_hud_ui();
    }

    // Wall marks
    if (Wallmarks)
    {
        PIX_EVENT(DEFER_WALLMARKS);
        Target->phase_wallmarks();
        g_r = 0;
        Wallmarks->Render(); // wallmarks has priority as normal geometry
    }

    }

    // Update incremental shadowmap-visibility solver
    {
        PIX_EVENT(DEFER_FLUSH_OCCLUSION);
        u32 it = 0;
        for (it = 0; it < Lights_LastFrame.size(); it++)
        {
            if (0 == Lights_LastFrame[it])
                continue;
            try
            {
                for (int id = 0; id < 3; ++id)
                    Lights_LastFrame[it]->svis[id].flushoccq();
            }
            catch (...)
            {
                Msg("! Failed to flush-OCCq on light [%d] %X", it, *(u32*)(&Lights_LastFrame[it]));
            }
        }
        Lights_LastFrame.clear();
    }

    // full screen pass to mark msaa-edge pixels in highest stencil bit
    if (o.msaa)
    {
        PIX_EVENT(MARK_MSAA_EDGES);
        copvr::RendererProfilePass timing("msaa_edges",copvr_motion_view_index(),Device.dwFrame);
        Target->mark_msaa_edges();
    }

    { copvr::RendererProfilePass timing("rain_sync",copvr_motion_view_index(),Device.dwFrame); r_rain.sync(); }

    // Directional light - fucking sun
    {
        PIX_EVENT(DEFER_SUN);
        copvr::RendererProfilePass timing("sun",copvr_motion_view_index(),Device.dwFrame);
        Stats.l_visible++;
        if (!RImplementation.o.oldshadowcascades)
            r_sun.sync();
        else
            r_sun_old.sync();
        Target->accum_direct_blend(dsgraph.cmd_list);
    }

    {
        PIX_EVENT(DEFER_SELF_ILLUM);
        copvr::RendererProfilePass timing("emissive",copvr_motion_view_index(),Device.dwFrame);
        Target->phase_accumulator(dsgraph.cmd_list);
        // Render emissive geometry, stencil - write 0x0 at pixel pos
        dsgraph.cmd_list.set_xform_project(Device.mProject);
        dsgraph.cmd_list.set_xform_view(Device.mView);
        // Stencil - write 0x1 at pixel pos -
        if (!o.msaa)
        {
            dsgraph.cmd_list.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0xff,
                D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP);
        }
        else
        {
            dsgraph.cmd_list.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f,
                D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP);
        }
        dsgraph.cmd_list.set_CullMode(CULL_CCW);
        dsgraph.cmd_list.set_ColorWriteEnable();
        dsgraph.render_emissive();
    }

    // Lighting, non dependant on OCCQ
    {
        PIX_EVENT(DEFER_LIGHT_NO_OCCQ);
        copvr::RendererProfilePass timing("local_lights_normal",copvr_motion_view_index(),Device.dwFrame);
        // Keep Eye 0 local shadow stores live so Eye 1 reuses them with zero shadow re-rendering!
        render_lights(LP_normal, false);
    }

    // Lighting, dependant on OCCQ
    if (!LP_pending.v_point.empty() || !LP_pending.v_spot.empty() || !LP_pending.v_shadowed.empty())
    {
        PIX_EVENT(DEFER_LIGHT_OCCQ);
        copvr::RendererProfilePass timing("local_lights_pending",copvr_motion_view_index(),Device.dwFrame);
        render_lights(LP_pending);
    }

    // Postprocess
    {
        PIX_EVENT(DEFER_LIGHT_COMBINE);
        copvr::RendererProfilePass timing("combine",copvr_motion_view_index(),Device.dwFrame);
        Target->phase_combine();
    }

    copvr::profileSession().counters(RCache.stat.render.calls,RCache.stat.render.polys,RCache.stat.states);
    if (strstr(Core.Params, "-copvr") && copvr_motion_view_index() == 1)
    {
        static u32 s_perfFrames = 0;
        static u32 s_perfLastMs = 0;
        const u32 nowMs = Device.dwTimeGlobal;
        ++s_perfFrames;
        if (s_perfLastMs == 0)
            s_perfLastMs = nowMs;
        else if (s_perfFrames >= 90)
        {
            const u32 elapsedMs = nowMs - s_perfLastMs;
            const float avgMs = elapsedMs > 0 ? float(elapsedMs) / float(s_perfFrames) : 0.f;
            const float avgFps = elapsedMs > 0 ? (float(s_perfFrames) * 1000.f) / float(elapsedMs) : 0.f;
            Msg("* CoPVR PERF: avg_fps=%.1f avg_dt=%.1fms DIP=%u polys=%u states=%u",
                avgFps, avgMs, RCache.stat.render.calls, RCache.stat.render.polys, RCache.stat.states);
#ifdef XR_RENDER_GLES
            // Render-target switch cost: a pooled-FBO "hit" is one glBindFramebuffer.
            // "created" settles to 0 after warm-up; "rejected"/"overflow" should
            // stay 0 (combinations that fell back to re-attaching HW.pFB).
            // rt_sw/zb_sw count the remaining glFramebufferTexture2D calls.
            u32 fboHits, fboCreated, fboRejected, fboOverflow;
            CBackend::GetFBOCacheStats(fboHits, fboCreated, fboRejected, fboOverflow);
            Msg("* CoPVR PERF: fbo_cache hits=%u created=%u rejected=%u overflow=%u rt_sw=%u zb_sw=%u",
                fboHits, fboCreated, fboRejected, fboOverflow, RCache.stat.target_rt, RCache.stat.target_zb);
#endif
            s_perfFrames = 0;
            s_perfLastMs = nowMs;
        }
    }

    VERIFY(dsgraph.preserve_for_stereo_eye1 || dsgraph.mapDistort.empty());
}

void CRender::render_forward()
{
    copvr::RendererProfilePass timing("forward_transparency",copvr_motion_view_index(),Device.dwFrame);
    ZoneScoped;
    auto& dsgraph = get_imm_context();

    //******* Main render - second order geometry (the one, that doesn't support deffering)
    //.todo: should be done inside "combine" with estimation of of luminance, tone-mapping, etc.
    {
        //	Igor: we don't want to render old lods on next frame.
        if (!dsgraph.preserve_for_stereo_eye1)
            dsgraph.mapLOD.clear();
        dsgraph.render_graph(1); // normal level, secondary priority
        dsgraph.PortalTraverser.fade_render(!dsgraph.preserve_for_stereo_eye1); // faded-portals
        dsgraph.render_sorted(); // strict-sorted geoms
        g_pGamePersistent->Environment().RenderLast(); // rain/thunder-bolts
    }
}

// Перед началом рендера мира --#SM+#--
void CRender::BeforeWorldRender() {}

// После рендера мира и пост-эффектов --#SM+#--
void CRender::AfterWorldRender() {}
} // namespace xray::render::RENDER_NAMESPACE
