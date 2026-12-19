#include "stdafx.h"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "copvr/r8.hpp"
#endif
#ifdef XR_RENDER_GLES
#include "copvr/sun_batch.hpp"
#endif
#include "copvr/renderer_shadow_mode.hpp"

#include "r2_R_sun_support.h"
#include "xrCore/Threading/ParallelFor.hpp"

#if defined(USE_OGL)
extern "C" int copvr_motion_view_index();
namespace xray::render::RENDER_NAMESPACE
{
struct VrSunCascadeCache
{
    ref_rt depth[R__NUM_SUN_CASCADES];
    Fmatrix xform[R__NUM_SUN_CASCADES];
    Fmatrix combine[R__NUM_SUN_CASCADES];
    BOOL transluent[R__NUM_SUN_CASCADES]{};
    bool valid[R__NUM_SUN_CASCADES]{};
    u32 frame = u32(-1);
    u32 smapsize = 0;
    bool reusing = false;
    bool reusingCascade[R__NUM_SUN_CASCADES]{};
    u32 cascadeFrame[R__NUM_SUN_CASCADES]{};
    Fvector cascadeCamPos[R__NUM_SUN_CASCADES]{};
    Fvector cascadeSunDir[R__NUM_SUN_CASCADES]{};
    Fvector cascadeCamDir[R__NUM_SUN_CASCADES]{};
    void release()
    {
        for (u32 i = 0; i < R__NUM_SUN_CASCADES; ++i)
        {
            depth[i].destroy();
            valid[i] = false;
            reusingCascade[i] = false;
            cascadeFrame[i] = 0;
        }
        frame = u32(-1);
        smapsize = 0;
        reusing = false;
    }
};
static VrSunCascadeCache s_vrSunCache;
extern "C" void copvr_release_sun_cache() { s_vrSunCache.release(); }
}
#endif
#ifdef XR_RENDER_GLES
#include "copvr/sun_batch_check.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
void render_sun::init()
{
    float fBias = -0.0000025f;

    m_sun_cascades[0].reset_chain = true;
    m_sun_cascades[0].size = 20;
    m_sun_cascades[0].bias = m_sun_cascades[0].size * fBias;

    m_sun_cascades[1].size = 40;
    m_sun_cascades[1].bias = m_sun_cascades[1].size * fBias;

    m_sun_cascades[2].size = 160;
    m_sun_cascades[2].bias = m_sun_cascades[2].size * fBias;

    // 	for( u32 i = 0; i < cascade_count; ++i )
    // 	{
    // 		m_sun_cascades[i].size = size;
    // 		size *= MAP_GROW_FACTOR;
    // 	}
    /// 	m_sun_cascades[m_sun_cascades.size()-1].size = 80;
    sun = (light*)RImplementation.Lights.sun._get();

    const Fcolor sun_color = sun->color;
    o.active = ps_r2_ls_flags.test(R2FLAG_SUN) && (u_diffuse2s(sun_color.r, sun_color.g, sun_color.b) > EPS);
    if (RImplementation.o.sunstatic)
        o.active = false;

    if (!o.active)
        return;

    // pre-allocate contexts
    for (u32 i = 0; i < R__NUM_SUN_CASCADES; ++i)
    {
        contexts_ids[i] = RImplementation.alloc_context();
        VERIFY(contexts_ids[i] != R_dsgraph_structure::INVALID_CONTEXT_ID);
    }

    o.mt_calc_enabled = RImplementation.o.mt_calculate;
    o.mt_draw_enabled = RImplementation.o.mt_render;
}

void render_sun::calculate()
{
    ZoneScoped;

    need_to_render_sunshafts = RImplementation.Target->need_to_render_sunshafts();
    last_cascade_chain_mode = m_sun_cascades[R__NUM_SUN_CASCADES - 1].reset_chain;
    if (need_to_render_sunshafts)
        m_sun_cascades[R__NUM_SUN_CASCADES - 1].reset_chain = true;

#if defined(USE_OGL)
    s_vrSunCache.reusing = false;
    for (u32 i = 0; i < R__NUM_SUN_CASCADES; ++i) s_vrSunCache.reusingCascade[i] = false;
    if (strstr(Core.Params, "-copvr") && copvr_motion_view_index() == 1 &&
        !RImplementation.o.support_rt_arrays &&
        s_vrSunCache.frame == Device.dwFrame &&
        s_vrSunCache.smapsize == RImplementation.o.smapsize &&
        s_vrSunCache.valid[0] && s_vrSunCache.valid[1] && s_vrSunCache.valid[2])
    {
        const s32 limit = RImplementation.o.smapsize - 1;
        for (u32 i = 0; i < R__NUM_SUN_CASCADES; ++i)
        {
            m_sun_cascades[i].xform = s_vrSunCache.xform[i];
            sun->X.D[i].minX = 0;
            sun->X.D[i].maxX = limit;
            sun->X.D[i].minY = 0;
            sun->X.D[i].maxY = limit;
            sun->X.D[i].combine = s_vrSunCache.combine[i];
            sun->X.D[i].transluent = s_vrSunCache.transluent[i];
        }
        s_vrSunCache.reusing = true;
        return;
    }
    // Approximate cross-frame reuse is opt-in: camera thresholds alone cannot
    // validate moving casters, so it is unsuitable for the lossless default.
    // Temporal reuse on Eye 0: distant cascade 2 (40m..160m) refreshes every 4th frame; on Quest 2
    // (-copvr_quest2, Adreno 650) the middle cascade 1 also refreshes every 2nd frame.
    // The view-direction test forces an immediate refresh after snap turns / fast head turns so
    // stale cascades never cover a newly exposed frustum region.
    if (strstr(Core.Params, "-copvr") && copvr_motion_view_index() == 0 &&
        strstr(Core.Params, "-copvr_temporal_sun") &&
        !strstr(Core.Params, "-copvr_no_temporal_sun") &&
        !RImplementation.o.support_rt_arrays &&
        s_vrSunCache.smapsize == RImplementation.o.smapsize)
    {
        static const bool quest2 = strstr(Core.Params, "-copvr_quest2") != nullptr;
        struct ReuseRule { u32 cascade; u32 maxAge; float maxMove; float minViewDot; };
        const ReuseRule rules[] = {
            { 2, 4, 1.5f, 0.97f },
            { 1, quest2 ? 2u : 0u, 0.35f, 0.995f },
        };
        for (const auto& rule : rules)
        {
            const u32 c = rule.cascade;
            if (!rule.maxAge || c >= R__NUM_SUN_CASCADES)
                continue;
            if (!s_vrSunCache.valid[c] || !s_vrSunCache.depth[c] || !s_vrSunCache.depth[c]->pRT)
                continue;
            const u32 age = Device.dwFrame - s_vrSunCache.cascadeFrame[c];
            const float camMoveSq = Device.vCameraPosition.distance_to_sqr(s_vrSunCache.cascadeCamPos[c]);
            const float sunDot = sun->direction.dotproduct(s_vrSunCache.cascadeSunDir[c]);
            const float viewDot = Device.vCameraDirection.dotproduct(s_vrSunCache.cascadeCamDir[c]);
            if (age < rule.maxAge && camMoveSq < rule.maxMove * rule.maxMove && sunDot > 0.99999f &&
                viewDot > rule.minViewDot)
            {
                s_vrSunCache.reusingCascade[c] = true;
            }
        }
    }
#endif

    // Lets begin from base frustum
    Fmatrix fullxform_inv = Device.mInvFullTransform;

    // Create approximate ortho-xform
    // view: auto find 'up' and 'right' vectors
    Fmatrix mdir_View, mdir_Project;
    Fvector L_dir, L_up, L_right, L_pos;
    L_pos.set(sun->position);
    L_dir.set(sun->direction).normalize();
    L_right.set(1, 0, 0);
    if (_abs(L_right.dotproduct(L_dir)) > .99f)
        L_right.set(0, 0, 1);
    L_up.crossproduct(L_dir, L_right).normalize();
    L_right.crossproduct(L_up, L_dir).normalize();
    mdir_View.build_camera_dir(L_pos, L_dir, L_up);

    // THIS NEED TO BE A CONSTATNT
    Fplane light_top_plane;
    light_top_plane.build_unit_normal(L_pos, L_dir);
    float dist = light_top_plane.classify(Device.vCameraPosition);

    // build viewport xform
    float view_dim = float(RImplementation.o.smapsize);
    Fmatrix m_viewport =
    {
        view_dim / 2.f, 0.0f, 0.0f, 0.0f,
        0.0f, -view_dim / 2.f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        view_dim / 2.f, view_dim / 2.f, 0.0f, 1.0f
    };
    Fmatrix m_viewport_inv;
#if defined(USE_OGL)
    XRMatrixInverse(&m_viewport_inv, nullptr, m_viewport);
#else
    XMStoreFloat4x4((XMFLOAT4X4*)&m_viewport_inv,
        XMMatrixInverse(nullptr, XMLoadFloat4x4((XMFLOAT4X4*)&m_viewport)));
#endif

    // Compute volume(s) - something like a frustum for infinite directional light
    // Also compute virtual light position and sector it is inside
    xr_vector<Fplane> cull_planes;

    CFrustum cull_frustum[R__NUM_SUN_CASCADES];
    Fvector3 cull_COP[R__NUM_SUN_CASCADES];
    Fmatrix cull_xform[R__NUM_SUN_CASCADES];

    for (u32 cascade_ind = 0; cascade_ind < R__NUM_SUN_CASCADES; ++cascade_ind)
    {
        cull_planes.clear();

        //******************************* Need to be placed after cuboid built **************************
        // COP - 100 km away
        cull_COP[cascade_ind].mad(Device.vCameraPosition, sun->direction, -tweak_COP_initial_offs);

#ifdef _DEBUG
        typedef FixedConvexVolume<true> t_cuboid;
#else
        typedef FixedConvexVolume<false> t_cuboid;
#endif

        t_cuboid light_cuboid;
        {
            // Initialize the first cascade rays, then each cascade will initialize rays for next one.
            if (cascade_ind == 0 || m_sun_cascades[cascade_ind].reset_chain)
            {
                Fvector3 near_p, edge_vec;
                light_cuboid.view_frustum_rays.reserve(4);
                for (int p = 0; p < 4; p++)
                {
                    near_p = wform(fullxform_inv, sun::corners[sun::facetable[4][p]]);

                    edge_vec = wform(fullxform_inv, sun::corners[sun::facetable[5][p]]);
                    edge_vec.sub(near_p);
                    edge_vec.normalize();

                    light_cuboid.view_frustum_rays.emplace_back(near_p, edge_vec);
                }
            }
            else
                light_cuboid.view_frustum_rays = m_sun_cascades[cascade_ind].rays;

            light_cuboid.view_ray.P = Device.vCameraPosition;
            light_cuboid.view_ray.D = Device.vCameraDirection;
            light_cuboid.light_ray.P = L_pos;
            light_cuboid.light_ray.D = L_dir;
        }

        float map_size = m_sun_cascades[cascade_ind].size;
#if defined(USE_OGL)
        XRMatrixOrthoOffCenterLH(&mdir_Project, -map_size * 0.5f, map_size * 0.5f, -map_size * 0.5f,
                                   map_size * 0.5f, 0.1f, dist + /*sqrt(2)*/1.41421f * map_size);
#else
        XMStoreFloat4x4((XMFLOAT4X4*)&mdir_Project, XMMatrixOrthographicOffCenterLH(
            -map_size * 0.5f, map_size * 0.5f, -map_size * 0.5f,
            map_size * 0.5f, 0.1f, dist + /*sqrt(2)*/ 1.41421f * map_size)
        );
#endif
        //////////////////////////////////////////////////////////////////////////
        // snap view-position to pixel
        cull_xform[cascade_ind].mul(mdir_Project, mdir_View);
        Fmatrix cull_xform_inv;
        cull_xform_inv.invert(cull_xform[cascade_ind]);

        for (int p = 0; p < 8; p++)
        {
            Fvector3 xf = wform(cull_xform_inv, sun::corners[p]);
            light_cuboid.light_cuboid_points[p] = xf;
        }

        // only side planes
        for (int plane = 0; plane < 4; plane++)
        {
            for (int pt = 0; pt < 4; pt++)
            {
                int asd = sun::facetable[plane][pt];
                light_cuboid.light_cuboid_polys[plane].points[pt] = asd;
            }
        }

        Fvector lightXZshift;
        light_cuboid.compute_caster_model_fixed(
            cull_planes, lightXZshift,
            m_sun_cascades[cascade_ind].size,
            m_sun_cascades[cascade_ind].reset_chain
        );

        // Initialize rays for the next cascade
        if (cascade_ind < R__NUM_SUN_CASCADES - 1)
            m_sun_cascades[cascade_ind + 1].rays = light_cuboid.view_frustum_rays;

#ifdef DEBUG
        static bool draw_debug = false;
        if (draw_debug && cascade_ind == 0)
            for (u32 it = 0; it < cull_planes.size(); it++)
                RImplementation.Target->dbg_addplane(cull_planes[it], it * 0xFFF);
#endif

        Fvector cam_shifted = L_pos;
        cam_shifted.add(lightXZshift);

        // rebuild the view transform with the shift.
        mdir_View.identity();
        mdir_View.build_camera_dir(cam_shifted, L_dir, L_up);
        cull_xform[cascade_ind].identity();
        cull_xform[cascade_ind].mul(mdir_Project, mdir_View);
        cull_xform_inv.invert(cull_xform[cascade_ind]);

        // Create frustum for query
        cull_frustum[cascade_ind]._clear();
        for (auto& cull_plane : cull_planes)
            cull_frustum[cascade_ind]._add(cull_plane);

        {
            Fvector cam_proj = Device.vCameraPosition;
            const float align_aim_step_coef = 4.f;
            cam_proj.set(floorf(cam_proj.x / align_aim_step_coef) + align_aim_step_coef / 2,
                         floorf(cam_proj.y / align_aim_step_coef) + align_aim_step_coef / 2,
                         floorf(cam_proj.z / align_aim_step_coef) + align_aim_step_coef / 2);
            cam_proj.mul(align_aim_step_coef);
            Fvector cam_pixel = wform(cull_xform[cascade_ind], cam_proj);
            cam_pixel = wform(m_viewport, cam_pixel);
            Fvector shift_proj = lightXZshift;
            cull_xform[cascade_ind].transform_dir(shift_proj);
            m_viewport.transform_dir(shift_proj);

            const float align_granularity = 4.f;
            shift_proj.x = shift_proj.x > 0 ? align_granularity : -align_granularity;
            shift_proj.y = shift_proj.y > 0 ? align_granularity : -align_granularity;
            shift_proj.z = 0;

            cam_pixel.x = cam_pixel.x / align_granularity - floorf(cam_pixel.x / align_granularity);
            cam_pixel.y = cam_pixel.y / align_granularity - floorf(cam_pixel.y / align_granularity);
            cam_pixel.x *= align_granularity;
            cam_pixel.y *= align_granularity;
            cam_pixel.z = 0;

            cam_pixel.sub(shift_proj);

            m_viewport_inv.transform_dir(cam_pixel);
            cull_xform_inv.transform_dir(cam_pixel);
            Fvector diff = cam_pixel;
            static float sign_test = -1.f;
            diff.mul(sign_test);
            Fmatrix adjust;
            adjust.translate(diff);
            cull_xform[cascade_ind].mulB_44(adjust);
        }

        m_sun_cascades[cascade_ind].xform = cull_xform[cascade_ind];

        s32 limit = RImplementation.o.smapsize - 1;
        sun->X.D[cascade_ind].minX = 0;
        sun->X.D[cascade_ind].maxX = limit;
        sun->X.D[cascade_ind].minY = 0;
        sun->X.D[cascade_ind].maxY = limit;
        sun->X.D[cascade_ind].combine = cull_xform[cascade_ind];

        // full-xform
    }

    // Keep the projection, light accumulation and context cleanup. There are
    // no lens shadow casters to collect in this pass.
    if (copvrLightweightLens(Core.Params)) return;
    const auto process_cascade = [&, this](const TaskRange<u32>& range)
    {
        for (u32 cascade_ind = range.begin(); cascade_ind != range.end(); ++cascade_ind)
        {
#if defined(USE_OGL)
            if (s_vrSunCache.reusingCascade[cascade_ind])
            {
                m_sun_cascades[cascade_ind].xform = s_vrSunCache.xform[cascade_ind];
                sun->X.D[cascade_ind].combine = s_vrSunCache.combine[cascade_ind];
                sun->X.D[cascade_ind].transluent = s_vrSunCache.transluent[cascade_ind];
                continue;
            }
#endif
            // Begin SMAP-render
            auto& dsgraph = RImplementation.get_context(contexts_ids[cascade_ind]);
            {
                //		sun->svis.begin					();
                dsgraph.o.phase = CRender::PHASE_SMAP;
                dsgraph.r_pmask(true, RImplementation.o.Tshadows);
                dsgraph.o.sector_id = RImplementation.get_largest_sector();
                dsgraph.o.xform = cull_xform[cascade_ind];
                dsgraph.o.view_frustum = cull_frustum[cascade_ind];
                dsgraph.o.view_pos = cull_COP[cascade_ind];

                // Fill the database
                dsgraph.build_subspace();
            }
        }
    };

    if (o.mt_calc_enabled)
    {
        xr_parallel_for(TaskRange<u32>(0, R__NUM_SUN_CASCADES), process_cascade);
    }
    else
    {
        process_cascade(TaskRange<u32>(0, R__NUM_SUN_CASCADES));
    }
}

void render_sun::render()
{
    if (!o.active)
        return;

    if (need_to_render_sunshafts)
        m_sun_cascades[R__NUM_SUN_CASCADES - 1].reset_chain = last_cascade_chain_mode;

#if defined(USE_OGL)
    // Temporarily point rt_smap_depth (both FBO attachment and sampled CTexture) directly at a cached
    // cascade texture so Eye 0 renders in-place and Eye 1 / temporal reuse sample with ZERO glCopyImageSubData.
    struct ScopedSunSmapOverride
    {
        CRT* smap = nullptr;
        GLuint origRT = 0;
        GLuint origZRT = 0;

        void bind(CRT* targetSmap, GLuint texId)
        {
            restore();
            if (!targetSmap || !texId || !targetSmap->pTexture)
                return;
            smap = targetSmap;
            origRT = targetSmap->pRT;
            origZRT = targetSmap->pZRT;
            targetSmap->pRT = texId;
            targetSmap->pZRT = texId;
            targetSmap->pTexture->surface_set(GL_TEXTURE_2D, texId);
            targetSmap->pTexture->curr_slice = static_cast<int>(texId);
        }

        void restore()
        {
            if (!smap)
                return;
            smap->pRT = origRT;
            smap->pZRT = origZRT;
            if (smap->pTexture)
            {
                smap->pTexture->surface_set(GL_TEXTURE_2D, origRT);
                smap->pTexture->curr_slice = static_cast<int>(origRT);
            }
            smap = nullptr;
        }

        ~ScopedSunSmapOverride() { restore(); }
    };

#ifdef XR_RENDER_GLES
    static_assert(R__NUM_SUN_CASCADES==3);
    static const bool batchRequested=std::strstr(Core.Params,"-copvr_sun_batch")!=nullptr;
    static const bool batchAB=std::strstr(Core.Params,"-copvr_sun_batch_ab")!=nullptr;
    static const bool validateBatch=std::strstr(Core.Params,"-copvr_sun_batch_validate")!=nullptr;
#if defined(XR_PLATFORM_ANDROID)
    static const bool nativeLight = std::strstr(Core.Params, "-copvr_native_light") != nullptr;
    const auto& cfg = RImplementation.o;
    const bool nativeOrder = nativeLight && !batchRequested && copvr::r8::enabled(Device.dwFrame) &&
        !o.mt_calc_enabled && !o.mt_draw_enabled && !cfg.oldshadowcascades && !cfg.sunstatic &&
        cfg.HW_smap && cfg.gbuffer_opt && !cfg.nvstencil && !ps_r_sun_shafts &&
        !ps_r2_ls_flags.test(R3FLAG_DYN_WET_SURF) && !s_vrSunCache.reusing &&
        copvr::sunbatch::replay.phase == copvr::sunbatch::Check::off;
#else
    constexpr bool nativeOrder = false;
#endif
    const int view = (batchRequested || nativeOrder) ? copvr_motion_view_index() : -1;
    auto* batchTarget=RImplementation.Target;
    bool grouped=false;
    std::unique_ptr<SunBatchCheck> check;
    if ((batchRequested || nativeOrder) && !o.mt_draw_enabled && view==0)
    {
        const auto eligible=[&]() -> unsigned
        {
            const auto& opts=RImplementation.o;
            if (copvr::sunbatch::faulted || opts.support_rt_arrays || opts.msaa || opts.Tshadows ||
                opts.sunfilter || !opts.fp16_blend || copvrNoSunShadows(Core.Params)) return 1;
            if (!batchTarget || !batchTarget->rt_smap_depth || !batchTarget->rt_smap_depth->pRT ||
                !batchTarget->rt_smap_depth->pTexture || batchTarget->rt_smap_depth->layered.storage() ||
                batchTarget->use_minmax_sm_this_frame()) return 2;
            if (nativeOrder && (batchTarget->rt_smap_depth->fmt != D3DFMT_D24X8 ||
                batchTarget->rt_smap_depth->sampleCount != 1)) return 2;
            if (s_vrSunCache.smapsize!=opts.smapsize) return 3;
            for (unsigned i=0;i<3;++i)
            {
                const auto& m=s_vrSunCache.depth[i];
                if (!m || !m->pRT || !s_vrSunCache.valid[i] || s_vrSunCache.reusingCascade[i] ||
                    m->dwWidth!=opts.smapsize || m->dwHeight!=opts.smapsize ||
                    m->fmt!=batchTarget->rt_smap_depth->fmt || m->pRT==batchTarget->rt_smap_depth->pRT) return 4;
                if (nativeOrder && (m->sampleCount != 1 || m->layered.storage())) return 4;
                for (unsigned j=0;j<i;++j) if (s_vrSunCache.depth[j]->pRT==m->pRT) return 5;
                auto& ds=RImplementation.get_context(contexts_ids[i]);
                if (!ds.mapNormalPasses[1][0].empty() || !ds.mapMatrixPasses[1][0].empty() ||
                    !ds.mapSorted.empty() || ds.preserve_for_stereo_eye1) return 6;
            }
            return 0;
        };
        const auto reason=eligible();
        grouped=(nativeOrder || copvr::sunbatch::select(Device.dwFrame,batchAB)) && reason==0;
        if (batchRequested)
            copvr::sunbatch::report(Device.dwFrame,grouped,grouped?3u:0u,reason);
        if (grouped && validateBatch && copvr::sunbatch::checkCount<3 && Device.dwFrame>=360 && Device.dwFrame%240==0)
        {
            ++copvr::sunbatch::checkCount;
            copvr::sunbatch::checkFrame=Device.dwFrame;
        }
    }
    const auto prepareReplay=[&](bool keep)
    {
        for (auto id:contexts_ids)
        {
            auto& ds=RImplementation.get_context(id);
            ds.preserve_for_stereo_eye1=keep;
            if (!keep) ds.cmd_list.Invalidate();
        }
    };
    if (validateBatch && !copvr::sunbatch::faulted && copvr::sunbatch::checkFrame==Device.dwFrame &&
        ((view==0 && grouped) || (view==1 && s_vrSunCache.reusing)))
    {
        check=std::make_unique<SunBatchCheck>();
        if (check->begin(unsigned(view))) prepareReplay(true);
        else
        {
            copvr::sunbatch::faulted=true;
            copvr::profileEvent("validation","sun_batch_disabled","snapshot failed");
            check.reset(); grouped=false;
        }
    }
#endif
    if (s_vrSunCache.reusing)
    {
        const auto cachedLighting=[&]()
        {
        auto* target = RImplementation.Target;
        for (u32 cascade_ind = 0; cascade_ind < R__NUM_SUN_CASCADES; ++cascade_ind)
        {
            ScopedSunSmapOverride smapGuard;
            if (target && target->rt_smap_depth && target->rt_smap_depth->pRT &&
                s_vrSunCache.depth[cascade_ind] && s_vrSunCache.depth[cascade_ind]->pRT)
            {
                smapGuard.bind(target->rt_smap_depth._get(), s_vrSunCache.depth[cascade_ind]->pRT);
            }
            accumulate_cascade(cascade_ind);
        }
        };
        cachedLighting();
#ifdef XR_RENDER_GLES
        if (check)
        {
            check->rewind();
            prepareReplay(false);
            cachedLighting();
            check->finish();
        }
#endif
        s_vrSunCache.reusing = false;
        return;
    }
#endif

    // Render shadow-map
    const auto render_cascade = [&, this](const TaskRange<u32>& range)
    {
        for (u32 cascade_ind = range.begin(); cascade_ind != range.end(); ++cascade_ind)
        {
#if defined(USE_OGL)
            if (s_vrSunCache.reusingCascade[cascade_ind])
            {
                auto* target = RImplementation.Target;
                ScopedSunSmapOverride smapGuard;
                if (target && target->rt_smap_depth && target->rt_smap_depth->pRT &&
                    s_vrSunCache.depth[cascade_ind] && s_vrSunCache.depth[cascade_ind]->pRT)
                {
                    smapGuard.bind(target->rt_smap_depth._get(), s_vrSunCache.depth[cascade_ind]->pRT);
                }
                s_vrSunCache.frame = Device.dwFrame;
                accumulate_cascade(cascade_ind);
                continue;
            }

            ScopedSunSmapOverride directCacheGuard;
            const bool useDirectCache = !RImplementation.o.support_rt_arrays &&
                strstr(Core.Params, "-copvr") && copvr_motion_view_index() == 0;
            if (useDirectCache)
            {
                auto* target = RImplementation.Target;
                const u32 smapsize = RImplementation.o.smapsize;
                if (target && target->rt_smap_depth && target->rt_smap_depth->pRT)
                {
                    if (s_vrSunCache.smapsize != smapsize)
                        s_vrSunCache.release();
                    auto& cached = s_vrSunCache.depth[cascade_ind];
                    if (!cached)
                    {
                        string64 rtName;
                        xr_sprintf(rtName, "$user$copvr_sun_smap_%u", cascade_ind);
                        cached.create(rtName, smapsize, smapsize, target->rt_smap_depth->fmt);
                    }
                    if (cached && cached->pRT)
                        directCacheGuard.bind(target->rt_smap_depth._get(), cached->pRT);
                }
            }
#endif
#if defined(USE_DX11)
            //TracyD3D11Zone(HW.profiler_ctx, "render_sun::render_cascade");
#endif

            auto& dsgraph = RImplementation.get_context(contexts_ids[cascade_ind]);

            bool bNormal = !dsgraph.mapNormalPasses[0][0].empty() || !dsgraph.mapMatrixPasses[0][0].empty();
            bool bSpecial = !dsgraph.mapNormalPasses[1][0].empty() || !dsgraph.mapMatrixPasses[1][0].empty() ||
                !dsgraph.mapSorted.empty();
            if (copvrNoSunShadows(Core.Params) || bNormal || bSpecial
#if defined(USE_OGL)
                || directCacheGuard.smap != nullptr
#endif
            )
            {
                RImplementation.Target->phase_smap_direct(dsgraph.cmd_list, sun, cascade_ind);
                dsgraph.cmd_list.set_xform_world(Fidentity);
                dsgraph.cmd_list.set_xform_view(Fidentity);
                dsgraph.cmd_list.set_xform_project(sun->X.D[cascade_ind].combine);
                if (!copvrNoSunShadows(Core.Params) && (bNormal || bSpecial))
                    dsgraph.render_graph(0);
                if (!copvrNoSunShadows(Core.Params) && ps_r2_ls_flags.test(R2FLAG_SUN_DETAILS))
                    RImplementation.Details->Render(dsgraph.cmd_list);
                sun->X.D[cascade_ind].transluent = FALSE;
                if (!copvrNoSunShadows(Core.Params) && bSpecial)
                {
                    VERIFY(RImplementation.o.Tshadows);
                    sun->X.D[cascade_ind].transluent = TRUE;
                    RImplementation.Target->phase_smap_direct_tsh(dsgraph.cmd_list, sun, cascade_ind);
                    if(!copvrNoSunShadows(Core.Params))dsgraph.render_graph(1); // normal level, secondary priority
                    if(!copvrNoSunShadows(Core.Params))dsgraph.render_sorted(); // strict-sorted geoms
                }
            }

            if (!RImplementation.o.support_rt_arrays)
            {
#if defined(USE_OGL)
                if (directCacheGuard.smap != nullptr)
                {
                    s_vrSunCache.xform[cascade_ind] = m_sun_cascades[cascade_ind].xform;
                    s_vrSunCache.combine[cascade_ind] = sun->X.D[cascade_ind].combine;
                    s_vrSunCache.transluent[cascade_ind] = sun->X.D[cascade_ind].transluent;
                    s_vrSunCache.valid[cascade_ind] = true;
                    s_vrSunCache.smapsize = RImplementation.o.smapsize;
                    s_vrSunCache.frame = Device.dwFrame;
                    s_vrSunCache.cascadeFrame[cascade_ind] = Device.dwFrame;
                    s_vrSunCache.cascadeCamPos[cascade_ind] = Device.vCameraPosition;
                    s_vrSunCache.cascadeSunDir[cascade_ind] = sun->direction;
                    s_vrSunCache.cascadeCamDir[cascade_ind] = Device.vCameraDirection;
                }
#endif
#ifdef XR_RENDER_GLES
                if (grouped) continue;
#endif
                accumulate_cascade(cascade_ind);
            }
        }
    };

    if (o.mt_draw_enabled)
    {
        xr_parallel_for(TaskRange<u32>(0, R__NUM_SUN_CASCADES), render_cascade);
    }
    else
    {
        render_cascade(TaskRange<u32>(0, R__NUM_SUN_CASCADES));
#ifdef XR_RENDER_GLES
        if (grouped)
        {
#if defined(XR_PLATFORM_ANDROID)
            if (nativeOrder)
            {
                static_assert(SE_SUN_NEAR == 0 && SE_SUN_MIDDLE == 1 && SE_SUN_FAR == 2);
                // The three maps now live in distinct stereo-cache textures.
                // Track the whole accumulator pass on one backend. The old
                // per-graph bindings are stale after the final shadow draw.
                auto& cmd = RImplementation.get_imm_context().cmd_list;
                cmd.Invalidate();
                for (u32 i = 0; i < R__NUM_SUN_CASCADES; ++i)
                {
                    ScopedSunSmapOverride guard;
                    guard.bind(batchTarget->rt_smap_depth._get(), s_vrSunCache.depth[i]->pRT);
                    batchTarget->rt_smap_depth->set_slice_read(i);
                    batchTarget->accum_direct_cascade(cmd, i, m_sun_cascades[i].xform,
                        m_sun_cascades[i ? i - 1 : 0].xform, m_sun_cascades[i].bias);
                    auto& graph = RImplementation.get_context(contexts_ids[i]);
                    graph.cmd_list.submit();
                    RImplementation.release_context(graph.context_id);
                }
                return;
            }
#endif
            // All three distinct depth textures have been rendered this frame.
            // Each graph has a local backend cache but GLES state is global.
            // Drop local bindings before switching back from the far map.
            for (unsigned i=0;i<3;++i)
            {
                auto& cmd=RImplementation.get_context(contexts_ids[i]).cmd_list;
                cmd.Invalidate();
                ScopedSunSmapOverride guard;
                guard.bind(batchTarget->rt_smap_depth._get(),s_vrSunCache.depth[i]->pRT);
                accumulate_cascade(i);
            }
            if (check)
            {
                check->rewind();
                prepareReplay(false);
                grouped=false;
                render_cascade(TaskRange<u32>(0, R__NUM_SUN_CASCADES));
                check->finish();
            }
        }
#endif
    }
}

void render_sun::flush()
{
    if (!o.active)
        return;

    if (RImplementation.o.support_rt_arrays)
    {
        for (u32 cascade_ind = 0; cascade_ind < R__NUM_SUN_CASCADES; ++cascade_ind)
        {
            accumulate_cascade(cascade_ind);
        }
    }

    auto &cmd_list_imm = RImplementation.get_imm_context().cmd_list;
    cmd_list_imm.Invalidate();

    // Restore XForms
    cmd_list_imm.set_xform_world(Fidentity);
    cmd_list_imm.set_xform_view(Device.mView);
    cmd_list_imm.set_xform_project(Device.mProject);
}

void render_sun::accumulate_cascade(u32 cascade_ind)
{
#if defined(USE_DX11)
    //TracyD3D11Zone(HW.profiler_ctx, "render_sun::accumulate_cascade");
#endif

    auto* target  = RImplementation.Target;
    auto& dsgraph = RImplementation.get_context(contexts_ids[cascade_ind]);

    if ((cascade_ind == SE_SUN_NEAR) && target->use_minmax_sm_this_frame())
    {
        PIX_EVENT_CTX(dsgraph.cmd_list, SE_SUN_NEAR_MINMAX_GENERATE);
        target->create_minmax_SM(dsgraph.cmd_list);
    }

    // Accumulate
    target->rt_smap_depth->set_slice_read(cascade_ind);
    if (cascade_ind == 0)
    {
        PIX_EVENT_CTX(dsgraph.cmd_list, SE_SUN_NEAR);
        target->accum_direct_cascade(dsgraph.cmd_list, SE_SUN_NEAR, m_sun_cascades[cascade_ind].xform,
                                                     m_sun_cascades[cascade_ind].xform, m_sun_cascades[cascade_ind].bias);
    }
    else if (cascade_ind < R__NUM_SUN_CASCADES - 1)
    {
        PIX_EVENT_CTX(dsgraph.cmd_list, SE_SUN_MIDDLE);
        target->accum_direct_cascade(dsgraph.cmd_list, SE_SUN_MIDDLE, m_sun_cascades[cascade_ind].xform,
                                                     m_sun_cascades[cascade_ind - 1].xform, m_sun_cascades[cascade_ind].bias);
    }
    else
    {
        PIX_EVENT_CTX(dsgraph.cmd_list, SE_SUN_FAR);
        target->accum_direct_cascade(dsgraph.cmd_list, SE_SUN_FAR, m_sun_cascades[cascade_ind].xform,
                                                     m_sun_cascades[cascade_ind - 1].xform, m_sun_cascades[cascade_ind].bias);
    }

    dsgraph.cmd_list.submit(); // TODO: move into release (rename to submit?)
#ifdef XR_RENDER_GLES
    if (copvr::sunbatch::replay.phase==copvr::sunbatch::Check::candidate) return;
#endif
    RImplementation.release_context(dsgraph.context_id);
}
} // namespace xray::render::RENDER_NAMESPACE
