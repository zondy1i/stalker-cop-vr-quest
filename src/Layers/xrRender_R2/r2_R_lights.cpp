#include "stdafx.h"
#include "copvr/renderer_shadow_mode.hpp"
#include "copvr/renderer_profile.hpp"
#include "copvr/perf_ab_experiment.hpp"
#include "copvr/vr_shadow_queue.hpp"
#include "Layers/xrRender/du_sphere_part.h"
#if defined(USE_DX11)
#include "copvr/vr_shadow_atlas_cache.hpp"
#elif defined(USE_OGL)
#include "Layers/xrRenderGL/glTextureUtils.h"
#endif
#if defined(USE_DX11) || defined(USE_OGL)
extern "C" int copvr_motion_view_index();
#else
static int copvr_motion_view_index(){return -1;}
#endif

namespace xray::render::RENDER_NAMESPACE
{
#if defined(USE_OGL)
struct VrLocalShadowCache
{
    static constexpr u32 kMaxAtlases = 8;
    static constexpr size_t kMaxTemporalTiles = 64;
    static constexpr u32 kMaxStaticRefreshesPerFrame = 2;
    struct Tile
    {
        light* ptr{};
        u32 atlasIdx{};
        u32 srcX{};
        u32 srcY{};
        u32 size{};
        Fmatrix combine{};
        bool contributed{};
    };
    struct TemporalTile
    {
        light* ptr{};
        GLuint tex{};
        u32 size{};
        Fmatrix combine{};
        u32 lastRenderFrame{};
        u32 lastUsedFrame{};
        bool contributed{};
    };
    ref_rt atlases[kMaxAtlases];
    std::vector<Tile> tiles;
    std::vector<TemporalTile> temporalTiles;
    u32 frame = u32(-1);
    u32 smapsize = 0;
    u32 usedAtlases = 0;
    u32 lsFlags = 0;
    u32 temporalLsFlags = 0;
    D3DFORMAT temporalFmt = D3DFMT_UNKNOWN;
    u32 staticRefreshFrame = u32(-1);
    u32 staticRefreshesThisFrame = 0;

    void clearTemporal()
    {
        for (auto& t : temporalTiles)
        {
            if (t.tex)
                glDeleteTextures(1, &t.tex);
        }
        temporalTiles.clear();
        temporalLsFlags = 0;
        temporalFmt = D3DFMT_UNKNOWN;
    }

    void release()
    {
        for (u32 i = 0; i < kMaxAtlases; ++i)
            atlases[i].destroy();
        tiles.clear();
        clearTemporal();
        frame = u32(-1);
        smapsize = 0;
        usedAtlases = 0;
        lsFlags = 0;
        staticRefreshFrame = u32(-1);
        staticRefreshesThisFrame = 0;
    }
};
static VrLocalShadowCache s_vrLocalShadowCache;
extern "C" void copvr_release_local_shadow_cache() { s_vrLocalShadowCache.release(); }

// Diagnostic counters only: preserve the existing cache policy and shadow
// rendering. In particular, distinguish a missing left-eye entry from a size
// or transform mismatch before considering any broader stereo reuse.
struct VrLocalShadowProfile
{
    bool active{};
    bool enabled{};
    int view{};
    const char* package{};
    u32 frame{}, requested{}, tilesBefore{}, resets{}, batches{}, lookedUp{};
    u32 hits{}, emptyHits{}, missing{}, sizeMismatch{}, transformMismatch{};
    u32 builds{}, restoredBatches{}, copies{}, stored{}, invalidAtlas{};
    u32 boundsRequests{}, boundsHits{};
    u32 skippedStoreBatches{}, skippedStoreTiles{};
    std::uint64_t copyPixels{};
    VrLocalShadowProfile(const char* packageName, u32 count)
        : view(copvr_motion_view_index()), package(packageName), frame(Device.dwFrame), requested(count)
    {
        active = copvr::profileDetailedFrame(frame) && copvr::rendererTrace().enabled();
    }
    ~VrLocalShadowProfile()
    {
        if (!active)
            return;
        char detail[768];
        std::snprintf(detail, sizeof(detail),
            "frame=%u view=%d package=%s enabled=%u requested=%u tiles_before=%u resets=%u batches=%u "
            "looked_up=%u hits=%u empty_hits=%u missing=%u size_mismatch=%u transform_mismatch=%u "
            "builds=%u restored_batches=%u copies=%u copy_pixels=%llu stored=%u invalid_atlas=%u "
            "bounds_requests=%u bounds_hits=%u skipped_store_batches=%u skipped_store_tiles=%u",
            frame, view, package, unsigned(enabled), requested, tilesBefore, resets, batches,
            lookedUp, hits, emptyHits, missing, sizeMismatch, transformMismatch, builds,
            restoredBatches, copies, static_cast<unsigned long long>(copyPixels), stored, invalidAtlas,
            boundsRequests, boundsHits, skippedStoreBatches, skippedStoreTiles);
        copvr::profileEvent("optimization", "local_shadow_cache", detail);
    }
};
#endif
extern float g_fSCREEN;
void CRender::render_lights(light_Package& LP, bool discardGlShadowStores)
{
    ZoneScoped;
#if defined(USE_OGL)
    VrLocalShadowProfile cacheProfile(&LP == &LP_normal ? "normal" : &LP == &LP_pending ? "pending" : "other",
        static_cast<u32>(LP.v_shadowed.size()));
#endif
    struct ShadowFlagRestore {
        std::vector<light*> changed;
        ~ShadowFlagRestore(){for(auto* light:changed)light->flags.bShadow=TRUE;}
    } shadowFlags;
    if(copvrNoLocalShadows(Core.Params)) {
        // Preserve local illumination using the existing unshadowed spot/omni shader.
        for(auto* light:LP.v_shadowed) {
            if(light->flags.bShadow){shadowFlags.changed.push_back(light);light->flags.bShadow=FALSE;}
            LP.v_spot.push_back(light);
        }
        LP.v_shadowed.clear();
    }

    //////////////////////////////////////////////////////////////////////////
    // Refactor order based on ability to pack shadow-maps
    // 1. visibility + frustum face culling FIRST (so hidden OMNIPART faces don't waste local shadow slots!)
    {
        xr_vector<light*>& source = LP.v_shadowed;
        for (u32 it = 0; it < source.size(); it++)
        {
            light* L = source[it];
            L->vis_update();
            if (!L->vis.visible)
            {
                source.erase(source.begin() + it);
                it--;
            }
            else
            {
                if(strstr(Core.Params,"-copvr_shadow_face_cull")&&L->flags.type==IRender_Light::OMNIPART&&
                   !L->flags.bVolumetric&&!ps_r2_ls_flags.test(R2FLAG_GI)&&!L->s_point&&!L->s_spot) {
                    // Bound the exact mesh used by draw_volume for this face.
                    static const Fbox localBounds=[](){
                        Fbox bounds;bounds.invalidate();
                        for(unsigned v=0;v<DU_SPHERE_PART_NUMVERTEX;++v)bounds.modify(du_sphere_part_vertices[v]);
                        return bounds;
                    }();
                    L->xform_calc();
                    Fbox bounds;
#ifdef XR_RENDER_GLES
                    static const bool cacheShadowBounds = !strstr(Core.Params, "-copvr_no_shadow_bounds_cache");
                    bool boundsHit = false;
                    if (cacheShadowBounds)
                    {
                        bounds = L->copvrShadowFaceBounds.get(L->m_xform, L->range, [&]
                        {
                            Fbox result;
                            result.xform(localBounds, L->m_xform);
                            result.grow(.05f + L->range * .01f);
                            return result;
                        }, boundsHit);
                    }
                    else
#endif
                    {
                        bounds.xform(localBounds,L->m_xform);bounds.grow(.05f+L->range*.01f);
                    }
#if defined(USE_OGL)
                    if (cacheProfile.active)
                    {
                        ++cacheProfile.boundsRequests;
#ifdef XR_RENDER_GLES
                        cacheProfile.boundsHits += boundsHit;
#endif
                    }
#endif
                    auto mask=ViewBase.getMask();
                    if(bounds.is_valid()&&ViewBase.testAABB(bounds.data(),mask)==fcvNone) {
                        copvr::RendererProfilePass culled("shadow_face_culled",copvr_motion_view_index(),Device.dwFrame,false);
                        source.erase(source.begin()+it);--it;continue;
                    }
                }
            }
        }
    }

    if(!copvrNoLocalShadows(Core.Params)&&strstr(Core.Params,"-copvr")&&!LP.v_shadowed.empty()) {
        // Stable, eye-locked, sector-aware local shadow budget with temporal hysteresis.
        // Prevents Skadovsk's 95 OMNIPART faces from flickering/swapping per-eye or frame-to-frame.
        size_t maxLocalShadows=6;
        if(const char* flag=strstr(Core.Params,"-copvr_max_local_shadows")) {
            const int parsed=atoi(flag+24);
            if(parsed>=0&&parsed<=64) maxLocalShadows=static_cast<size_t>(parsed);
        }

        static u32 s_lockFrame = u32(-1);
        static Fvector s_lockCamPos{};
        static IRender_Sector::sector_id_t s_lockSector = IRender_Sector::INVALID_SECTOR_ID;
        struct StickyLamp
        {
            int qx, qy, qz;
            u32 lastFrame;
        };
        static std::vector<StickyLamp> s_stickyLamps;
        static std::vector<light*> s_eye0FrameShadowed;
        static u32 s_eye0FrameId = u32(-1);
        const int vrView = copvr_motion_view_index();
        if (vrView <= 0 || s_lockFrame != Device.dwFrame)
        {
            s_lockFrame = Device.dwFrame;
            s_lockCamPos = Device.vCameraPosition;
            s_lockSector = get_imm_context().o.sector_id;
        }

        if (vrView == 1 && s_eye0FrameId == Device.dwFrame)
        {
            // Lock Eye 1 to the exact shadowed lights chosen on Eye 0 this frame:
            // eliminates left/right eye shadow mismatches and maximizes Eye 1 shadow cache hits!
            xr_vector<light*> kept;
            kept.reserve(LP.v_shadowed.size());
            for (light* l : LP.v_shadowed)
            {
                if (std::find(s_eye0FrameShadowed.begin(), s_eye0FrameShadowed.end(), l) != s_eye0FrameShadowed.end())
                {
                    kept.push_back(l);
                }
                else
                {
                    if (l->flags.bShadow) { shadowFlags.changed.push_back(l); l->flags.bShadow = FALSE; }
                    LP.v_spot.push_back(l);
                }
            }
            LP.v_shadowed.swap(kept);
        }
        else
        {
            // Group OMNIPART faces by quantized world position (~0.25m) so all 6 faces of a ceiling lamp
            // share the same priority and turning your head doesn't swap individual faces between lamps.
            auto lampKey = [](const light* l, int& qx, int& qy, int& qz) {
                qx = static_cast<int>(floorf(l->position.x * 4.f + 0.5f));
                qy = static_cast<int>(floorf(l->position.y * 4.f + 0.5f));
                qz = static_cast<int>(floorf(l->position.z * 4.f + 0.5f));
            };
            auto isStickyLamp = [&](const light* l) -> bool {
                int qx, qy, qz;
                lampKey(l, qx, qy, qz);
                for (const auto& s : s_stickyLamps)
                {
                    if (s.qx == qx && s.qy == qy && s.qz == qz && (Device.dwFrame - s.lastFrame) <= 45u)
                        return true;
                }
                return false;
            };

            if (LP.v_shadowed.size() > maxLocalShadows)
            {
                // Group all visible OMNIPART faces by whole lamp (quantized position) so no lamp is ever
                // split half-shadowed / half-unshadowed across the budget cutoff!
                struct LampGroup
                {
                    int qx, qy, qz;
                    float score;
                    xr_vector<light*> faces;
                };
                std::vector<LampGroup> groups;
                groups.reserve(24);
                for (light* l : LP.v_shadowed)
                {
                    int qx, qy, qz;
                    lampKey(l, qx, qy, qz);
                    LampGroup* grp = nullptr;
                    for (auto& g : groups)
                    {
                        if (g.qx == qx && g.qy == qy && g.qz == qz)
                        {
                            grp = &g;
                            break;
                        }
                    }
                    if (!grp)
                    {
                        float d2 = s_lockCamPos.distance_to_sqr(l->position);
                        if (s_lockSector != IRender_Sector::INVALID_SECTOR_ID && l->spatial.sector_id == s_lockSector)
                            d2 *= 0.65f;
                        if (isStickyLamp(l))
                            d2 *= 0.35f;
                        groups.push_back({qx, qy, qz, d2, {}});
                        grp = &groups.back();
                    }
                    grp->faces.push_back(l);
                }

                std::sort(groups.begin(), groups.end(), [](const LampGroup& a, const LampGroup& b) {
                    if (a.score != b.score) return a.score < b.score;
                    if (a.qx != b.qx) return a.qx < b.qx;
                    if (a.qy != b.qy) return a.qy < b.qy;
                    return a.qz < b.qz;
                });

                xr_vector<light*> kept;
                kept.reserve(maxLocalShadows);
                for (auto& g : groups)
                {
                    const bool fitsWhole = (kept.size() + g.faces.size()) <= maxLocalShadows;
                    if (fitsWhole || kept.empty())
                    {
                        for (light* l : g.faces)
                        {
                            if (kept.size() < maxLocalShadows)
                                kept.push_back(l);
                            else
                            {
                                if (l->flags.bShadow) { shadowFlags.changed.push_back(l); l->flags.bShadow = FALSE; }
                                LP.v_spot.push_back(l);
                            }
                        }
                    }
                    else
                    {
                        for (light* l : g.faces)
                        {
                            if (l->flags.bShadow) { shadowFlags.changed.push_back(l); l->flags.bShadow = FALSE; }
                            LP.v_spot.push_back(l);
                        }
                    }
                }
                LP.v_shadowed.swap(kept);
            }
            if (vrView <= 0)
            {
                s_eye0FrameShadowed.assign(LP.v_shadowed.begin(), LP.v_shadowed.end());
                s_eye0FrameId = Device.dwFrame;
                // Prune expired sticky lamps (>45 frames unseen) and refresh winners
                s_stickyLamps.erase(
                    std::remove_if(s_stickyLamps.begin(), s_stickyLamps.end(),
                        [&](const StickyLamp& s) { return (Device.dwFrame - s.lastFrame) > 45u; }),
                    s_stickyLamps.end());
                for (light* l : s_eye0FrameShadowed)
                {
                    int qx, qy, qz;
                    lampKey(l, qx, qy, qz);
                    bool found = false;
                    for (auto& s : s_stickyLamps)
                    {
                        if (s.qx == qx && s.qy == qy && s.qz == qz)
                        {
                            s.lastFrame = Device.dwFrame;
                            found = true;
                            break;
                        }
                    }
                    if (!found)
                        s_stickyLamps.push_back({qx, qy, qz, Device.dwFrame});
                }
            }
        }
    }

    if(strstr(Core.Params,"-copvr")) {
        // Cap unshadowed deferred light volumes to closest 24 so Skadovsk's 80+ behind-wall lights don't burn TBDR bandwidth
        constexpr size_t maxUnshadowed = 24;
        const Fvector camPos = Device.vCameraPosition;
        auto trimLightVec=[&](xr_vector<light*>& vec,size_t cap) {
            if(vec.empty()) return;
            vec.erase(std::remove_if(vec.begin(),vec.end(),[&](light* l){
                const float maxDist=l->range+38.f;
                return camPos.distance_to_sqr(l->position)>(maxDist*maxDist);
            }),vec.end());
            if(vec.size()>cap) {
                std::sort(vec.begin(),vec.end(),[&](light* a,light* b){
                    const float da = camPos.distance_to_sqr(a->position);
                    const float db = camPos.distance_to_sqr(b->position);
                    if (da != db) return da < db;
                    return reinterpret_cast<uintptr_t>(a) < reinterpret_cast<uintptr_t>(b);
                });
                vec.resize(cap);
            }
        };
        trimLightVec(LP.v_spot,maxUnshadowed);
        trimLightVec(LP.v_point,maxUnshadowed);
    }

    // Compute spot shadow transforms for surviving shadowed lights
    {
        for (light* L : LP.v_shadowed)
            LR.compute_xf_spot(L);
    }

    // 2. refactor - infact we could go from the backside and sort in ascending order
    {
        xr_vector<light*>& source = LP.v_shadowed;
        xr_vector<light*> refactored;
        refactored.reserve(source.size());
        const size_t total = source.size();

        for (u16 smap_ID = 0; refactored.size() != total; ++smap_ID)
        {
            LP_smap_pool.initialize(RImplementation.o.smapsize);
            std::sort(source.begin(), source.end(), [](light* l1, light* l2)
            {
                const u32 a0 = l1->X.S.size;
                const u32 a1 = l2->X.S.size;
                return a0 > a1; // reverse -> descending
            });
            for (size_t test = 0; test < source.size(); ++test)
            {
                light* L = source[test];
                SMAP_Rect R{};
                if (LP_smap_pool.push(R, L->X.S.size))
                {
                    // OK
                    L->X.S.posX = R.min.x;
                    L->X.S.posY = R.min.y;
                    L->vis.smap_ID = smap_ID;
                    refactored.push_back(L);
                    source.erase(source.begin() + test);
                    --test;
                }
            }
        }

        // save (lights are popped from back)
        std::reverse(refactored.begin(), refactored.end());
        LP.v_shadowed = std::move(refactored);
    }

    auto& cmd_list = get_imm_context().cmd_list;
    Target->rt_smap_depth->set_slice_read(0);

    PIX_EVENT(SHADOWED_LIGHTS);

    //////////////////////////////////////////////////////////////////////////
    // sort lights by importance???
    // while (has_any_lights_that_cast_shadows) {
    //		if (has_point_shadowed)		->	generate point shadowmap
    //		if (has_spot_shadowed)		->	generate spot shadowmap
    //		switch-to-accumulator
    //		if (has_point_unshadowed)	-> 	accum point unshadowed
    //		if (has_spot_unshadowed)	-> 	accum spot unshadowed
    //		if (was_point_shadowed)		->	accum point shadowed
    //		if (was_spot_shadowed)		->	accum spot shadowed
    //	}
    //	if (left_some_lights_that_doesn't cast shadows)
    //		accumulate them
    static xr_vector<light*> L_spot_s;

    struct task_data_t
    {
        light* L{};
        Task* task{};
        u32 batch_id{};
    };
    static xr_vector<task_data_t> lights_queue{};
    lights_queue.reserve(R__NUM_SUN_CASCADES);

    const bool pipelineShadows=strstr(Core.Params,"-copvr_shadow_pipeline")!=nullptr;
    const auto& flush_lights = [&](bool drainAll=true)
    {
        ZoneScopedN("flush lights");
        copvr::RendererProfilePass timing("local_shadow_draw_and_wait",copvr_motion_view_index(),Device.dwFrame);
        while(!lights_queue.empty())
        {
            const size_t selected=pipelineShadows?copvr::readyShadowTask(lights_queue,[](const task_data_t& work){
                return !work.task||work.task->IsFinished();
            }):0;
            const auto [L, task, batch_id]=lights_queue[selected];
            if (task)
            { copvr::RendererProfilePass waitTiming("local_shadow_task_wait",copvr_motion_view_index(),Device.dwFrame,false); TaskScheduler->Wait(*task); }

            auto& dsgraph = get_context(batch_id);

            const bool bNormal = !dsgraph.mapNormalPasses[0][0].empty() || !dsgraph.mapMatrixPasses[0][0].empty();
            const bool bSpecial = !dsgraph.mapNormalPasses[1][0].empty() || !dsgraph.mapMatrixPasses[1][0].empty() ||
                !dsgraph.mapSorted.empty();
            if (bNormal || bSpecial)
            {
                PIX_EVENT_CTX(dsgraph.cmd_list, SHADOWED_LIGHT);

                Stats.s_merged++;
                L_spot_s.push_back(L);
                Target->phase_smap_spot(dsgraph.cmd_list, L);
                dsgraph.cmd_list.set_xform_world(Fidentity);
                dsgraph.cmd_list.set_xform_view(L->X.S.view);
                dsgraph.cmd_list.set_xform_project(L->X.S.project);
                dsgraph.render_graph(0);
                if (ps_r2_ls_flags.test(R2FLAG_SUN_DETAILS))
                {
                    // Details beyond the light range cannot shadow anything it lights.
                    Fsphere lightBounds;
                    lightBounds.set(L->position, L->range);
                    Details->Render(dsgraph.cmd_list, &lightBounds);
                }
                L->X.S.transluent = FALSE;
                if (bSpecial)
                {
                    L->X.S.transluent = TRUE;
                    Target->phase_smap_spot_tsh(dsgraph.cmd_list, L);
                    PIX_EVENT_CTX(dsgraph.cmd_list, SHADOWED_LIGHTS_RENDER_GRAPH);
                    dsgraph.render_graph(1); // normal level, secondary priority
                    PIX_EVENT_CTX(dsgraph.cmd_list, SHADOWED_LIGHTS_RENDER_SORTED);
                    dsgraph.render_sorted(); // strict-sorted geoms
                }
            }
            else
            {
                Stats.s_finalclip++;
            }

            L->svis[batch_id].end(); // NOTE(DX11): occqs are fetched here, this should be done on the imm context only
            RImplementation.release_context(batch_id);
            lights_queue.erase(lights_queue.begin()+selected);
            if(!drainAll) {
                copvr::RendererProfilePass released("local_shadow_pipeline_release",copvr_motion_view_index(),Device.dwFrame,false);
                break;
            }
        }
    };

#if defined(USE_OGL)
    const int glVrView = strstr(Core.Params, "-copvr") ? copvr_motion_view_index() : -1;
    const bool useGlShadowCache = (glVrView == 0 || glVrView == 1) && !o.Tshadows &&
        Target->rt_smap_depth && Target->rt_smap_depth->pRT;
    // A stationary light is insufficient to validate shadows across frames:
    // NPCs, doors, particles and the player can move inside its frustum. Keep
    // this experiment opt-in until caster revisions participate in the key.
    static const bool useTemporalShadows = strstr(Core.Params, "-copvr_temporal_shadows") &&
        !strstr(Core.Params, "-copvr_no_temporal_shadows");
    if (cacheProfile.active)
    {
        cacheProfile.enabled = useGlShadowCache;
        cacheProfile.tilesBefore = static_cast<u32>(s_vrLocalShadowCache.tiles.size());
    }
    if (useGlShadowCache)
    {
        const u32 curSmap = RImplementation.o.smapsize;
        if (s_vrLocalShadowCache.frame != Device.dwFrame ||
            s_vrLocalShadowCache.smapsize != curSmap || s_vrLocalShadowCache.lsFlags != ps_r2_ls_flags.flags)
        {
            if (cacheProfile.active)
                ++cacheProfile.resets;
            if (s_vrLocalShadowCache.smapsize != curSmap)
            {
                for (u32 i = 0; i < VrLocalShadowCache::kMaxAtlases; ++i)
                    s_vrLocalShadowCache.atlases[i].destroy();
            }
            s_vrLocalShadowCache.tiles.clear();
            s_vrLocalShadowCache.usedAtlases = 0;
            s_vrLocalShadowCache.frame = Device.dwFrame;
            s_vrLocalShadowCache.smapsize = curSmap;
            s_vrLocalShadowCache.lsFlags = ps_r2_ls_flags.flags;
        }
    }

    struct ScopedLocalSmapOverride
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

        ~ScopedLocalSmapOverride() { restore(); }
    };
#endif

    while (!LP.v_shadowed.empty())
    {
        // if (has_spot_shadowed)
        Stats.s_used++;

        // generate spot shadowmap
#if !defined(USE_OGL)
        Target->phase_smap_spot_clear(cmd_list);
#endif
        xr_vector<light*>& source = LP.v_shadowed;
        light* L = source.back();
        const u16 sid = L->vis.smap_ID;
#if defined(USE_DX11)
        static copvr::ShadowAtlasCache vrShadowCache;
        const bool useCache=strstr(Core.Params,"-copvr_shadow_cache")&&!o.Tshadows&&
            vrShadowCache.prepare(Device.dwFrame,Target->rt_smap_depth->pSurface);
        std::string cacheKey;
        copvr::ShadowCacheKeyParts keyParts;
        std::vector<copvr::ShadowCacheTile> cacheTiles;
        if(useCache) {
            auto append=[&](const auto& value){cacheKey.append(reinterpret_cast<const char*>(&value),sizeof(value));};
            // SSA/LOD thresholds depend on the current projection; keep unlike
            // optical/main views separate even when their light lists match.
            append(g_fSCREEN);append(Device.fFOV);append(ps_r2_ls_flags.flags);
            const bool diagnose=copvr::rendererTrace().enabled();
            keyParts.context=cacheKey;
            std::vector<light*> batchMembers;
            for(auto it=source.rbegin();it!=source.rend()&&(*it)->vis.smap_ID==sid;++it) {
                const auto begin=cacheKey.size();
                auto* light=*it;append(light);append(light->X.S.posX);append(light->X.S.posY);
                append(light->X.S.size);append(light->X.S.combine);
                cacheTiles.push_back({reinterpret_cast<uintptr_t>(light),cacheKey.substr(begin),light->X.S.posX,light->X.S.posY,light->X.S.size});
                auto& tile=cacheTiles.back();
                auto addContent=[&](const auto& value){tile.contentKey.append(reinterpret_cast<const char*>(&value),sizeof(value));};
                addContent(light);addContent(light->X.S.size);addContent(light->X.S.combine);
                if(diagnose)batchMembers.push_back(light);
            }
            if(diagnose) {
                keyParts.layout=cacheKey.substr(keyParts.context.size());
                std::sort(batchMembers.begin(),batchMembers.end(),[](light* a,light* b){return uintptr_t(a)<uintptr_t(b);});
                auto add=[](std::string& target,const auto& value){target.append(reinterpret_cast<const char*>(&value),sizeof(value));};
                for(auto* light:batchMembers) {
                    add(keyParts.members,light);
                    add(keyParts.sizes,light);add(keyParts.sizes,light->X.S.size);
                    add(keyParts.transforms,light);add(keyParts.transforms,light->X.S.combine);
                }
            }
        }
        std::vector<uintptr_t> cachedContributors;
        std::vector<uintptr_t> restoredTiles;
        bool restored=false;
        if(useCache) {
            copvr::RendererProfilePass timing("shadow_cache_lookup_restore",copvr_motion_view_index(),Device.dwFrame);
            // ClearState also unbinds the atlas from output/SRV slots before copy.
            HW.get_context(CHW::IMM_CTX_ID)->ClearState();cmd_list.Invalidate();
            restored=vrShadowCache.restore(HW.get_context(CHW::IMM_CTX_ID),cacheKey,cachedContributors);
            if(!restored) {
                restored=vrShadowCache.restoreSubset(HW.get_context(CHW::IMM_CTX_ID),keyParts.context,cacheTiles,cachedContributors);
                if(restored) {copvr::RendererProfilePass hit("shadow_cache_subset_hit",copvr_motion_view_index(),Device.dwFrame,false);}
            }
            if(!restored&&strstr(Core.Params,"-copvr_shadow_tiles")) {
                copvr::RendererProfilePass tileTiming("shadow_tile_restore",copvr_motion_view_index(),Device.dwFrame);
                if(vrShadowCache.restoreTiles(HW.pDevice,HW.get_context(CHW::IMM_CTX_ID),keyParts.context,cacheTiles,restoredTiles,cachedContributors)) {
                    restored=restoredTiles.size()==cacheTiles.size();
                    for(auto value:restoredTiles) {copvr::RendererProfilePass hit("shadow_tile_hit",copvr_motion_view_index(),Device.dwFrame,false);}
                    cmd_list.Invalidate();
                }
            }
            if(!restored&&copvr::rendererTrace().enabled()) {
                copvr::RendererProfilePass reason(vrShadowCache.missReason(keyParts),copvr_motion_view_index(),Device.dwFrame,false);
            }
        }
        if(restored) {
            copvr::RendererProfilePass timing("shadow_cache_hit",copvr_motion_view_index(),Device.dwFrame,false);
            while(!source.empty()&&source.back()->vis.smap_ID==sid)source.pop_back();
            for(auto value:cachedContributors)L_spot_s.push_back(reinterpret_cast<light*>(value));
        } else
#endif
#if defined(USE_OGL)
        ScopedLocalSmapOverride glSmapGuard;
        u32 glDirectAtlasIdx = u32(-1);
        std::vector<light*> glBatchLights;
        std::vector<light*> glRestoredTiles;
        bool glBatchFullyRestored = false;
        bool glSmapCleared = false;
        if (useGlShadowCache)
        {
            copvr::RendererProfilePass cacheTiming("shadow_cache_lookup_restore", glVrView, Device.dwFrame, false);
            for (auto it = source.rbegin(); it != source.rend() && (*it)->vis.smap_ID == sid; ++it)
                glBatchLights.push_back(*it);

            if (cacheProfile.active)
            {
                ++cacheProfile.batches;
                if (glVrView == 1)
                {
                    cacheProfile.lookedUp += static_cast<u32>(glBatchLights.size());
                    if (s_vrLocalShadowCache.tiles.empty())
                        cacheProfile.missing += static_cast<u32>(glBatchLights.size());
                }
            }

            if (glVrView == 1 && !s_vrLocalShadowCache.tiles.empty() && !glBatchLights.empty())
            {
                struct MatchedTile { light* l; const VrLocalShadowCache::Tile* tile; };
                std::vector<MatchedTile> hits;
                hits.reserve(glBatchLights.size());
                bool allHit = true;
                bool sameFullAtlas = true;
                u32 commonAtlas = u32(-1);
                bool anyContributed = false;

                for (light* bl : glBatchLights)
                {
                    const VrLocalShadowCache::Tile* found = nullptr;
                    bool seenLight = false, seenSize = false;
                    for (const auto& t : s_vrLocalShadowCache.tiles)
                    {
                        if (cacheProfile.active && t.ptr == bl)
                        {
                            seenLight = true;
                            if (t.size == bl->X.S.size)
                                seenSize = true;
                        }
                        if (t.ptr == bl && t.size == bl->X.S.size &&
                            std::memcmp(&t.combine, &bl->X.S.combine, sizeof(Fmatrix)) == 0)
                        {
                            found = &t;
                            break;
                        }
                    }
                    if (!found)
                    {
                        if (cacheProfile.active)
                        {
                            if (!seenLight) ++cacheProfile.missing;
                            else if (!seenSize) ++cacheProfile.sizeMismatch;
                            else ++cacheProfile.transformMismatch;
                        }
                        allHit = false;
                        sameFullAtlas = false;
                        continue;
                    }
                    hits.push_back({bl, found});
                    if (cacheProfile.active)
                    {
                        ++cacheProfile.hits;
                        if (!found->contributed) ++cacheProfile.emptyHits;
                    }
                    if (found->contributed)
                    {
                        anyContributed = true;
                        if (commonAtlas == u32(-1))
                            commonAtlas = found->atlasIdx;
                        else if (commonAtlas != found->atlasIdx)
                            sameFullAtlas = false;
                        if (found->srcX != bl->X.S.posX || found->srcY != bl->X.S.posY)
                            sameFullAtlas = false;
                    }
                }

                if (allHit && sameFullAtlas && anyContributed &&
                    commonAtlas < VrLocalShadowCache::kMaxAtlases &&
                    s_vrLocalShadowCache.atlases[commonAtlas] &&
                    s_vrLocalShadowCache.atlases[commonAtlas]->pRT)
                {
                    // Zero-copy Eye 1 hit: bind the Eye 0 shadow atlas directly without clear or glCopyImageSubData!
                    glSmapGuard.bind(Target->rt_smap_depth._get(), s_vrLocalShadowCache.atlases[commonAtlas]->pRT);
                    while (!source.empty() && source.back()->vis.smap_ID == sid)
                        source.pop_back();
                    for (const auto& h : hits)
                    {
                        if (h.tile->contributed)
                        {
                            h.l->X.S.transluent = FALSE;
                            L_spot_s.push_back(h.l);
                        }
                    }
                    glBatchFullyRestored = true;
                    if (cacheProfile.active) ++cacheProfile.restoredBatches;
                }
                else if (!hits.empty())
                {
                    if (!allHit || anyContributed)
                    {
                        Target->phase_smap_spot_clear(cmd_list);
                        glSmapCleared = true;
                    }
                    for (const auto& h : hits)
                    {
                        glRestoredTiles.push_back(h.l);
                        if (h.tile->contributed &&
                            h.tile->atlasIdx < VrLocalShadowCache::kMaxAtlases &&
                            s_vrLocalShadowCache.atlases[h.tile->atlasIdx] &&
                            s_vrLocalShadowCache.atlases[h.tile->atlasIdx]->pRT)
                        {
                            glCopyImageSubData(
                                s_vrLocalShadowCache.atlases[h.tile->atlasIdx]->pRT, GL_TEXTURE_2D, 0,
                                static_cast<GLint>(h.tile->srcX), static_cast<GLint>(h.tile->srcY), 0,
                                Target->rt_smap_depth->pRT, GL_TEXTURE_2D, 0,
                                static_cast<GLint>(h.l->X.S.posX), static_cast<GLint>(h.l->X.S.posY), 0,
                                static_cast<GLsizei>(h.l->X.S.size), static_cast<GLsizei>(h.l->X.S.size), 1);
                            if (cacheProfile.active)
                            {
                                ++cacheProfile.copies;
                                cacheProfile.copyPixels += std::uint64_t(h.l->X.S.size) * h.l->X.S.size;
                            }
                            h.l->X.S.transluent = FALSE;
                            L_spot_s.push_back(h.l);
                        }
                        else if (cacheProfile.active && h.tile->contributed)
                            ++cacheProfile.invalidAtlas;
                    }
                    if (allHit)
                    {
                        while (!source.empty() && source.back()->vis.smap_ID == sid)
                            source.pop_back();
                        glBatchFullyRestored = true;
                        if (cacheProfile.active) ++cacheProfile.restoredBatches;
                    }
                }
            }
        }
        if (!glBatchFullyRestored)
        {
            static const bool enablePruning = !strstr(Core.Params, "-copvr_no_shadow_store_pruning");
            const bool pruneDeadStores = enablePruning && !copvr::perfExperimentControl();
            if (useGlShadowCache && glVrView == 0 && !glBatchLights.empty() &&
                !(discardGlShadowStores && pruneDeadStores) &&
                s_vrLocalShadowCache.usedAtlases < VrLocalShadowCache::kMaxAtlases)
            {
                const u32 atlasIdx = s_vrLocalShadowCache.usedAtlases;
                auto& dst = s_vrLocalShadowCache.atlases[atlasIdx];
                const u32 smapsize = RImplementation.o.smapsize;
                if (!dst)
                {
                    string64 rtName;
                    xr_sprintf(rtName, "$user$copvr_local_smap_%u", atlasIdx);
                    dst.create(rtName, smapsize, smapsize, Target->rt_smap_depth->fmt);
                }
                if (dst && dst->pRT)
                {
                    // Zero-copy Eye 0 render: render directly into cached atlas texture!
                    glSmapGuard.bind(Target->rt_smap_depth._get(), dst->pRT);
                    glDirectAtlasIdx = atlasIdx;
                }
            }
            if (!glSmapCleared)
            {
                Target->phase_smap_spot_clear(cmd_list);
                glSmapCleared = true;
            }

            // Time-sliced temporal local shadow cache on Eye 0:
            // Stationary lamps (like Skadovsk's 36+ ceiling/wall lamp faces) reuse cached per-face depth tiles
            // across frames and refresh round-robin (max 4 static faces/frame), while moving lights (flashlight)
            // miss on combine-matrix change and render every frame at full rate!
            if (useGlShadowCache && useTemporalShadows && glVrView == 0 && !glBatchLights.empty())
            {
                if (s_vrLocalShadowCache.temporalLsFlags != ps_r2_ls_flags.flags ||
                    s_vrLocalShadowCache.temporalFmt != Target->rt_smap_depth->fmt)
                {
                    s_vrLocalShadowCache.clearTemporal();
                    s_vrLocalShadowCache.temporalLsFlags = ps_r2_ls_flags.flags;
                    s_vrLocalShadowCache.temporalFmt = Target->rt_smap_depth->fmt;
                }
                if (s_vrLocalShadowCache.staticRefreshFrame != Device.dwFrame)
                {
                    s_vrLocalShadowCache.staticRefreshFrame = Device.dwFrame;
                    s_vrLocalShadowCache.staticRefreshesThisFrame = 0;
                    // Evict temporal tiles unused for >120 frames
                    for (size_t i = 0; i < s_vrLocalShadowCache.temporalTiles.size();)
                    {
                        auto& tt = s_vrLocalShadowCache.temporalTiles[i];
                        if ((Device.dwFrame - tt.lastUsedFrame) > 120u)
                        {
                            if (tt.tex)
                                glDeleteTextures(1, &tt.tex);
                            s_vrLocalShadowCache.temporalTiles.erase(s_vrLocalShadowCache.temporalTiles.begin() + i);
                        }
                        else
                        {
                            ++i;
                        }
                    }
                }

                struct Candidate
                {
                    light* l;
                    VrLocalShadowCache::TemporalTile* entry;
                    u32 age;
                };
                std::vector<Candidate> cachedCandidates;
                cachedCandidates.reserve(glBatchLights.size());
                for (light* bl : glBatchLights)
                {
                    for (auto& tt : s_vrLocalShadowCache.temporalTiles)
                    {
                        if (tt.ptr == bl && tt.size == bl->X.S.size &&
                            std::memcmp(&tt.combine, &bl->X.S.combine, sizeof(Fmatrix)) == 0)
                        {
                            tt.lastUsedFrame = Device.dwFrame;
                            const u32 age = Device.dwFrame - tt.lastRenderFrame;
                            cachedCandidates.push_back({bl, &tt, age});
                            break;
                        }
                    }
                }

                // Refresh the oldest static faces round-robin up to kMaxStaticRefreshesPerFrame
                std::sort(cachedCandidates.begin(), cachedCandidates.end(),
                    [](const Candidate& a, const Candidate& b) { return a.age > b.age; });

                for (auto& c : cachedCandidates)
                {
                    if (c.age >= 2u &&
                        s_vrLocalShadowCache.staticRefreshesThisFrame < VrLocalShadowCache::kMaxStaticRefreshesPerFrame)
                    {
                        ++s_vrLocalShadowCache.staticRefreshesThisFrame;
                        continue; // let this oldest face re-render cleanly this frame
                    }
                    // Temporal cache hit: restore tile directly without build_subspace/render_graph!
                    glRestoredTiles.push_back(c.l);
                    if (c.entry->contributed && c.entry->tex)
                    {
                        glCopyImageSubData(
                            c.entry->tex, GL_TEXTURE_2D, 0, 0, 0, 0,
                            Target->rt_smap_depth->pRT, GL_TEXTURE_2D, 0,
                            static_cast<GLint>(c.l->X.S.posX), static_cast<GLint>(c.l->X.S.posY), 0,
                            static_cast<GLsizei>(c.l->X.S.size), static_cast<GLsizei>(c.l->X.S.size), 1);
                        c.l->X.S.transluent = FALSE;
                        L_spot_s.push_back(c.l);
                    }
                }
            }
        }
        if (!glBatchFullyRestored)
#endif
        {
#if defined(USE_DX11)
        for(auto value:cachedContributors)L_spot_s.push_back(reinterpret_cast<light*>(value));
#endif
        while (true)
        {
            if (source.empty())
                break;
            L = source.back();
            if (L->vis.smap_ID != sid)
                break;
#if defined(USE_DX11)
            if(std::find(restoredTiles.begin(),restoredTiles.end(),reinterpret_cast<uintptr_t>(L))!=restoredTiles.end()) {
                source.pop_back();continue;
            }
#elif defined(USE_OGL)
            if (std::find(glRestoredTiles.begin(), glRestoredTiles.end(), L) != glRestoredTiles.end())
            {
                source.pop_back();
                continue;
            }
#endif

            const auto batch_id = alloc_context(false);
            if (batch_id == R_dsgraph_structure::INVALID_CONTEXT_ID)
            {
                VERIFY(!lights_queue.empty());
                // Refill one released context while the remaining jobs continue.
                flush_lights(!pipelineShadows);
                continue;
            }

            source.pop_back();
            Lights_LastFrame.push_back(L);
#if defined(USE_OGL)
            if (cacheProfile.active) ++cacheProfile.builds;
#endif

            task_data_t data{};
            data.batch_id = batch_id;
            data.L = L;

            const auto& calc_lights = [data]
            {
                ZoneScopedN("calc lights");
                auto& dsgraph = RImplementation.get_context(data.batch_id);
                {
                    auto* L = data.L;

                    L->svis[data.batch_id].begin();

                    dsgraph.o.phase = PHASE_SMAP;
                    if(strstr(Core.Params,"-copvr"))dsgraph.o.use_hom=false;
                    dsgraph.r_pmask(true, RImplementation.o.Tshadows);
                    dsgraph.o.sector_id = L->spatial.sector_id;
                    dsgraph.o.view_pos = L->position;
                    dsgraph.o.xform = L->X.S.combine;
                    dsgraph.o.view_frustum.CreateFromMatrix(L->X.S.combine, FRUSTUM_P_ALL & (~FRUSTUM_P_NEAR));

                    dsgraph.build_subspace();
                }
            };

            // calculate
            if (o.mt_calculate)
            {
                data.task = &TaskScheduler->AddTask(calc_lights);
            }
            else
            {
                calc_lights();
            }
            lights_queue.emplace_back(data);
        }
        flush_lights(); // in case if something left
#if defined(USE_DX11)
        if(useCache) {
            copvr::RendererProfilePass timing("shadow_cache_store",copvr_motion_view_index(),Device.dwFrame);
            cachedContributors.clear();
            for(auto* contributor:L_spot_s)cachedContributors.push_back(reinterpret_cast<uintptr_t>(contributor));
            HW.get_context(CHW::IMM_CTX_ID)->ClearState();cmd_list.Invalidate();
            const bool stored=vrShadowCache.store(HW.pDevice,HW.get_context(CHW::IMM_CTX_ID),cacheKey,cachedContributors,keyParts,cacheTiles);
            if(!stored) {copvr::RendererProfilePass failure("shadow_cache_store_failed",copvr_motion_view_index(),Device.dwFrame,false);}
        }
#elif defined(USE_OGL)
        static const bool enablePruning = !strstr(Core.Params, "-copvr_no_shadow_store_pruning");
        const bool pruneDeadStores = enablePruning && !copvr::perfExperimentControl();
        if (useGlShadowCache && glVrView == 0 && !glBatchLights.empty() &&
            !(discardGlShadowStores && pruneDeadStores))
        {
            copvr::RendererProfilePass cacheTiming("shadow_cache_store", glVrView, Device.dwFrame, false);
            const bool anyContrib = !L_spot_s.empty();
            u32 atlasIdx = 0;
            bool storedAtlas = false;
            if (anyContrib)
            {
                if (glDirectAtlasIdx != u32(-1))
                {
                    // Already rendered directly into s_vrLocalShadowCache.atlases[glDirectAtlasIdx] — zero copies!
                    atlasIdx = glDirectAtlasIdx;
                    s_vrLocalShadowCache.usedAtlases++;
                    storedAtlas = true;
                }
                else if (s_vrLocalShadowCache.usedAtlases < VrLocalShadowCache::kMaxAtlases)
                {
                    atlasIdx = s_vrLocalShadowCache.usedAtlases;
                    auto& dst = s_vrLocalShadowCache.atlases[atlasIdx];
                    const u32 smapsize = RImplementation.o.smapsize;
                    if (!dst)
                    {
                        string64 rtName;
                        xr_sprintf(rtName, "$user$copvr_local_smap_%u", atlasIdx);
                        dst.create(rtName, smapsize, smapsize, Target->rt_smap_depth->fmt);
                    }
                    if (dst && dst->pRT)
                    {
                        glCopyImageSubData(
                            Target->rt_smap_depth->pRT, GL_TEXTURE_2D, 0, 0, 0, 0,
                            dst->pRT, GL_TEXTURE_2D, 0, 0, 0, 0,
                            static_cast<GLsizei>(smapsize), static_cast<GLsizei>(smapsize), 1);
                        if (cacheProfile.active)
                        {
                            ++cacheProfile.copies;
                            cacheProfile.copyPixels += std::uint64_t(smapsize) * smapsize;
                        }
                        s_vrLocalShadowCache.usedAtlases++;
                        storedAtlas = true;
                    }
                }
            }
            if (!anyContrib || storedAtlas)
            {
                for (light* bl : glBatchLights)
                {
                    const bool contrib = std::find(L_spot_s.begin(), L_spot_s.end(), bl) != L_spot_s.end();
                    s_vrLocalShadowCache.tiles.push_back(VrLocalShadowCache::Tile{
                        bl, atlasIdx, bl->X.S.posX, bl->X.S.posY, bl->X.S.size, bl->X.S.combine, contrib
                    });
                    if (cacheProfile.active) ++cacheProfile.stored;

                    // Update persistent temporal cache for freshly rendered Eye 0 tiles
                    if (useTemporalShadows &&
                        std::find(glRestoredTiles.begin(), glRestoredTiles.end(), bl) == glRestoredTiles.end())
                    {
                        VrLocalShadowCache::TemporalTile* slot = nullptr;
                        for (auto& tt : s_vrLocalShadowCache.temporalTiles)
                        {
                            if (tt.ptr == bl)
                            {
                                slot = &tt;
                                break;
                            }
                        }
                        if (!slot)
                        {
                            if (s_vrLocalShadowCache.temporalTiles.size() >= VrLocalShadowCache::kMaxTemporalTiles)
                            {
                                // Evict least-recently-used temporal tile
                                auto oldestIt = std::min_element(
                                    s_vrLocalShadowCache.temporalTiles.begin(),
                                    s_vrLocalShadowCache.temporalTiles.end(),
                                    [](const VrLocalShadowCache::TemporalTile& a, const VrLocalShadowCache::TemporalTile& b) {
                                        return a.lastUsedFrame < b.lastUsedFrame;
                                    });
                                if (oldestIt != s_vrLocalShadowCache.temporalTiles.end())
                                {
                                    if (oldestIt->tex)
                                        glDeleteTextures(1, &oldestIt->tex);
                                    *oldestIt = VrLocalShadowCache::TemporalTile{};
                                    slot = &(*oldestIt);
                                }
                            }
                            else
                            {
                                s_vrLocalShadowCache.temporalTiles.emplace_back();
                                slot = &s_vrLocalShadowCache.temporalTiles.back();
                            }
                        }
                        if (slot)
                        {
                            if (contrib)
                            {
                                if (slot->tex && slot->size != bl->X.S.size)
                                {
                                    glDeleteTextures(1, &slot->tex);
                                    slot->tex = 0;
                                }
                                if (!slot->tex)
                                {
                                    const texture_upload_unit uploadUnit(GL_TEXTURE_2D);
                                    glGenTextures(1, &slot->tex);
                                    glBindTexture(GL_TEXTURE_2D, slot->tex);
                                    glTexStorage2D(GL_TEXTURE_2D, 1,
                                        glTextureUtils::ConvertTextureFormat(Target->rt_smap_depth->fmt),
                                        static_cast<GLsizei>(bl->X.S.size), static_cast<GLsizei>(bl->X.S.size));
                                }
                                if (slot->tex)
                                {
                                    glCopyImageSubData(
                                        Target->rt_smap_depth->pRT, GL_TEXTURE_2D, 0,
                                        static_cast<GLint>(bl->X.S.posX), static_cast<GLint>(bl->X.S.posY), 0,
                                        slot->tex, GL_TEXTURE_2D, 0, 0, 0, 0,
                                        static_cast<GLsizei>(bl->X.S.size), static_cast<GLsizei>(bl->X.S.size), 1);
                                }
                            }
                            slot->ptr = bl;
                            slot->size = bl->X.S.size;
                            slot->combine = bl->X.S.combine;
                            slot->lastRenderFrame = Device.dwFrame;
                            slot->lastUsedFrame = Device.dwFrame;
                            slot->contributed = contrib;
                        }
                    }
                }
            }
        }
        else if (useGlShadowCache && glVrView == 0 && !glBatchLights.empty() && cacheProfile.active)
        {
            ++cacheProfile.skippedStoreBatches;
            cacheProfile.skippedStoreTiles += static_cast<u32>(glBatchLights.size());
        }
#endif
        }

        cmd_list.Invalidate();

        PIX_EVENT(UNSHADOWED_LIGHTS);

        //		switch-to-accumulator
        Target->phase_accumulator(cmd_list);

        PIX_EVENT(POINT_LIGHTS);

        //		if (has_point_unshadowed)	-> 	accum point unshadowed
        if (!LP.v_point.empty())
        {
            light* L2 = LP.v_point.back();
            LP.v_point.pop_back();
            L2->vis_update();
            if (L2->vis.visible)
            {
                Target->accum_point(cmd_list, L2);
                render_indirect(L2);
            }
        }

        PIX_EVENT(SPOT_LIGHTS);

        //		if (has_spot_unshadowed)	-> 	accum spot unshadowed
        if (!LP.v_spot.empty())
        {
            light* L2 = LP.v_spot.back();
            LP.v_spot.pop_back();
            L2->vis_update();
            if (L2->vis.visible)
            {
                LR.compute_xf_spot(L2);
                Target->accum_spot(cmd_list, L2);
                render_indirect(L2);
            }
        }

        PIX_EVENT(SPOT_LIGHTS_ACCUM_VOLUMETRIC);

        //		if (was_spot_shadowed)		->	accum spot shadowed
        if (!L_spot_s.empty())
        {
            PIX_EVENT(ACCUM_SPOT);
            for (light* p_light : L_spot_s)
            {
                Target->accum_spot(cmd_list, p_light);
                render_indirect(p_light);
            }

            PIX_EVENT(ACCUM_VOLUMETRIC);
            if (RImplementation.o.advancedpp && ps_r2_ls_flags.is(R2FLAG_VOLUMETRIC_LIGHTS))
                for (light* p_light : L_spot_s)
                    Target->accum_volumetric(cmd_list, p_light);

            L_spot_s.clear();
        }
    }

    PIX_EVENT(POINT_LIGHTS_ACCUM);
    // Point lighting (unshadowed, if left)
    if (!LP.v_point.empty())
    {
        xr_vector<light*>& Lvec = LP.v_point;
        for (light* p_light : Lvec)
        {
            p_light->vis_update();
            if (p_light->vis.visible)
            {
                render_indirect(p_light);
                Target->accum_point(cmd_list, p_light);
            }
        }
        Lvec.clear();
    }

    PIX_EVENT(SPOT_LIGHTS_ACCUM);
    // Spot lighting (unshadowed, if left)
    if (!LP.v_spot.empty())
    {
        xr_vector<light*>& Lvec = LP.v_spot;
        for (light* p_light : Lvec)
        {
            p_light->vis_update();
            if (p_light->vis.visible)
            {
                LR.compute_xf_spot(p_light);
                render_indirect(p_light);
                Target->accum_spot(cmd_list, p_light);
            }
        }
        Lvec.clear();
    }
}

void CRender::render_indirect(light* L) const
{
    if (!ps_r2_ls_flags.test(R2FLAG_GI))
        return;

    auto& cmd_list = RImplementation.get_imm_context().cmd_list;

    light LIGEN;
    LIGEN.set_type(IRender_Light::REFLECTED);
    LIGEN.set_shadow(false);
    LIGEN.set_cone(PI_DIV_2 * 2.f);

    const xr_vector<light_indirect>& Lvec = L->indirect;
    if (Lvec.empty())
        return;
    const float LE = L->color.intensity();
    for (auto& LI : Lvec)
    {
        // energy and color
        const float LIE = LE * LI.E;
        if (LIE < ps_r2_GI_clip)
            continue;

        Fvector T{ L->color.r, L->color.g, L->color.b };
        T.mul(LI.E);
        LIGEN.set_color(T.x, T.y, T.z);

        // geometric
        Fvector L_up{ 0, 1, 0 }, L_right;
        if (_abs(L_up.dotproduct(LI.D)) > .99f)
            L_up = { 0, 0, 1 };

        L_right.crossproduct(L_up, LI.D).normalize();
        LIGEN.spatial.sector_id = LI.S;
        LIGEN.set_position(LI.P);
        LIGEN.set_rotation(LI.D, L_right);

        // range
        // dist^2 / range^2 = A - has infinity number of solutions
        // approximate energy by linear fallof Emax / (1 + x) = Emin
        const float Emax = LIE;
        const float Emin = 1.f / 255.f;
        const float x = (Emax - Emin) / Emin;
        if (x < 0.1f)
            continue;
        LIGEN.set_range(x);

        Target->accum_reflected(cmd_list, &LIGEN);
    }
}
} // namespace xray::render::RENDER_NAMESPACE
