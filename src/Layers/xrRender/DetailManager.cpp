// DetailManager.cpp: implementation of the CDetailManager class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#pragma hdrstop

#include "DetailManager.h"
#include "xrCDB/Intersect.hpp"

#ifdef _EDITOR
#include "ESceneClassList.h"
#include "Scene.h"
#include "SceneObject.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#else
#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/Environment.h"

#include "xrCore/Threading/TaskManager.hpp"

#if defined(XR_ARCHITECTURE_X86) || defined(XR_ARCHITECTURE_X64) || defined(XR_ARCHITECTURE_E2K) \
    || defined(XR_ARCHITECTURE_PPC64) || defined(XR_ARCHITECTURE_WASM64) || defined(XR_ARCHITECTURE_WASM32)
#include <xmmintrin.h>
#elif defined(XR_ARCHITECTURE_ARM) || defined(XR_ARCHITECTURE_ARM64)
#include "sse2neon/sse2neon.h"
#elif defined(XR_ARCHITECTURE_RISCV)
#include "sse2rvv/sse2rvv.h"
#else
#error Add your platform here
#endif
#endif

namespace xray::render::RENDER_NAMESPACE
{
const float dbgOffset = 0.f;
const int dbgItems = 128;

//--------------------------------------------------- Decompression
static int magic4x4[4][4] = {{0, 14, 3, 13}, {11, 5, 8, 6}, {12, 2, 15, 1}, {7, 9, 4, 10}};

void bwdithermap(int levels, int magic[16][16])
{
    /* Get size of each step */
    float N = 255.0f / (levels - 1);

    /*
     * Expand 4x4 dither pattern to 16x16.  4x4 leaves obvious patterning,
     * and doesn't give us full intensity range (only 17 sublevels).
     *
     * magicfact is (N - 1)/16 so that we get numbers in the matrix from 0 to
     * N - 1: mod N gives numbers in 0 to N - 1, don't ever want all
     * pixels incremented to the next level (this is reserved for the
     * pixel value with mod N == 0 at the next level).
     */

    float magicfact = (N - 1) / 16;
    for (int i = 0; i < 4; i++)
    {
        for (int j = 0; j < 4; j++)
        {
            for (int k = 0; k < 4; k++)
            {
                for (int l = 0; l < 4; l++)
                {
                    magic[4 * k + i][4 * l + j] =
                        (int)(0.5 + magic4x4[i][j] * magicfact + (magic4x4[k][l] / 16.) * magicfact);
                }
            }
        }
    }
}
//--------------------------------------------------- Decompression

void CDetailManager::SSwingValue::lerp(const SSwingValue& A, const SSwingValue& B, float f)
{
    float fi = 1.f - f;
    amp1 = fi * A.amp1 + f * B.amp1;
    amp2 = fi * A.amp2 + f * B.amp2;
    rot1 = fi * A.rot1 + f * B.rot1;
    rot2 = fi * A.rot2 + f * B.rot2;
    speed = fi * A.speed + f * B.speed;
}
//---------------------------------------------------

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
// XXX stats: add to statistics
CDetailManager::CDetailManager() : xrc("detail manager")
{
    ZoneScoped;

    dtFS = nullptr;
    dtSlots = nullptr;
    soft_Geom = nullptr;
    hw_Geom = nullptr;
    hw_BatchSize = 0;
    m_time_rot_1 = 0;
    m_time_rot_2 = 0;
    m_time_pos = 0;
    m_global_time_old = 0;

    // KD: variable detail radius
    dm_size = dm_current_size;
    dm_cache_line = dm_current_cache_line;
    dm_cache1_line = dm_current_cache1_line;
    dm_cache_size = dm_current_cache_size;
    dm_fade = dm_current_fade;
    ps_r__Detail_density = ps_current_detail_density;
    ps_current_detail_height = ps_r__Detail_height;
    cache_level1 = (CacheSlot1**)xr_malloc(dm_cache1_line * sizeof(CacheSlot1*));
    for (u32 i = 0; i < dm_cache1_line; ++i)
    {
        cache_level1[i] = (CacheSlot1*)xr_malloc(dm_cache1_line * sizeof(CacheSlot1));
        for (u32 j = 0; j < dm_cache1_line; ++j)
            new(&cache_level1[i][j]) CacheSlot1();
    }
    cache = (Slot***)xr_malloc(dm_cache_line * sizeof(Slot**));
    for (u32 i = 0; i < dm_cache_line; ++i)
        cache[i] = (Slot**)xr_malloc(dm_cache_line * sizeof(Slot*));

    cache_pool = (Slot *)xr_malloc(dm_cache_size * sizeof(Slot));

    for (u32 i = 0; i < dm_cache_size; ++i)
        new(&cache_pool[i]) Slot();
    /*
    CacheSlot1 cache_level1[dm_cache1_line][dm_cache1_line];
    Slot* cache [dm_cache_line][dm_cache_line]; // grid-cache itself
    Slot cache_pool [dm_cache_size]; // just memory for slots
    */
}

CDetailManager::~CDetailManager()
{
    ZoneScoped;

    for (u32 i = 0; i < dm_cache_size; ++i)
        cache_pool[i].~Slot();
    xr_free(cache_pool);

    for (u32 i = 0; i < dm_cache_line; ++i)
        xr_free(cache[i]);
    xr_free(cache);

    for (u32 i = 0; i < dm_cache1_line; ++i)
    {
        for (u32 j = 0; j < dm_cache1_line; ++j)
            cache_level1[i][j].~CacheSlot1();
        xr_free(cache_level1[i]);
    }
    xr_free(cache_level1);
}

#ifndef _EDITOR

/*
void dump(CDetailManager::vis_list& lst)
{
    for (int i = 0; i<lst.size(); i++)
    {
        Msg("%8x / %8x / %8x",  lst[i]._M_start, lst[i]._M_finish, lst[i]._M_end_of_storage._M_data);
    }
}
*/
void CDetailManager::Load()
{
    ZoneScoped;

    // Open file stream
    if (!FS.exist("$level$", "level.details"))
    {
        dtFS = nullptr;
        return;
    }

    string_path fn;
    FS.update_path(fn, "$level$", "level.details");
    dtFS = FS.r_open(fn);

    // Header
    dtFS->r_chunk_safe(0, &dtH, sizeof(dtH));
    R_ASSERT(dtH.version() == DETAIL_VERSION);
    u32 m_count = dtH.object_count();
    objects.reserve(m_count);

    // Models
    IReader* m_fs = dtFS->open_chunk(1);
    for (u32 m_id = 0; m_id < m_count; m_id++)
    {
        CDetail* dt = xr_new<CDetail>();
        IReader* S = m_fs->open_chunk(m_id);
        dt->Load(S);
        objects.push_back(dt);
        S->close();
    }
    m_fs->close();

    // Get pointer to database (slots)
    IReader* m_slots = dtFS->open_chunk(2);
    dtSlots = (DetailSlot*)m_slots->pointer();
    m_slots->close();

    // Initialize 'vis' and 'cache'
    for (u32 i = 0; i < 3; ++i)
        m_visibles[i].resize(objects.size());
    cache_Initialize();

    // Make dither matrix
    bwdithermap(2, dither);

    // Hardware specific optimizations
    if (UseVS())
        hw_Load();
    else
        soft_Load();

    // swing desc
    // normal
    swing_desc[0].amp1 = pSettings->r_float("details", "swing_normal_amp1");
    swing_desc[0].amp2 = pSettings->r_float("details", "swing_normal_amp2");
    swing_desc[0].rot1 = pSettings->r_float("details", "swing_normal_rot1");
    swing_desc[0].rot2 = pSettings->r_float("details", "swing_normal_rot2");
    swing_desc[0].speed = pSettings->r_float("details", "swing_normal_speed");
    // fast
    swing_desc[1].amp1 = pSettings->r_float("details", "swing_fast_amp1");
    swing_desc[1].amp2 = pSettings->r_float("details", "swing_fast_amp2");
    swing_desc[1].rot1 = pSettings->r_float("details", "swing_fast_rot1");
    swing_desc[1].rot2 = pSettings->r_float("details", "swing_fast_rot2");
    swing_desc[1].speed = pSettings->r_float("details", "swing_fast_speed");
}
#endif
void CDetailManager::Unload()
{
    ZoneScoped;
    if (UseVS())
        hw_Unload();
    else
        soft_Unload();

    for (CDetail* detailObject : objects)
    {
        detailObject->Unload();
        xr_delete(detailObject);
    }

    objects.clear();
    m_visibles[0].clear();
    m_visibles[1].clear();
    m_visibles[2].clear();
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    for (auto& prepared : m_grassRows)
        prepared = {};
#endif
    FS.r_close(dtFS);
}

extern ECORE_API float r_ssaDISCARD;

void CDetailManager::UpdateVisibleM()
{
    ZoneScoped;
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    for (auto& prepared : m_grassRows)
        prepared.reset();
#endif

    for (int i = 0; i != 3; ++i)
        for (auto& vis : m_visibles[i])
            vis.clear();

    const bool isCopvr = strstr(Core.Params, "-copvr") != nullptr;
    CFrustum View;
    if (isCopvr)
    {
        // Widen horizontal frustum symmetrically so Eye 0's grass list also covers Eye 1's wider outer FOV!
        Fmatrix stereoProj = Device.mProject;
        stereoProj._11 *= 0.82f;
        stereoProj._22 *= 0.94f; // include swaying tips and head pitch between samples
        stereoProj._31 = 0.f;
        Fmatrix stereoFull;
        stereoFull.mul(stereoProj, Device.mView);
        View.CreateFromMatrix(stereoFull, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
    }
    else
    {
        View.CreateFromMatrix(Device.mFullTransform, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
    }

    // In CoPVR, smooth per-tuft distance shrinking happens every frame in the vertex shader (deffer_detail_*.vs).
    // Give the slot-center cull radius a +2.5m margin (half-slot diagonal) so no tuft pops out before reaching 0 height!
    float fade_limit = isCopvr ? (dm_fade + 2.5f) : dm_fade;
    fade_limit = fade_limit * fade_limit;
    float fade_start = isCopvr ? (dm_fade * 0.55f) : 1.f;
    fade_start = fade_start * fade_start;
    float fade_range = _max(fade_limit - fade_start, 1.f);
    unsigned grassRing[4]{};
    const bool traceGrass = isCopvr && Device.dwFrame % 180 == 0 && std::getenv("COPVR_PROFILE_DIR");
    unsigned pendingNear = 0;
    float grass_discard = r_ssaDISCARD;
    float r_ssaCHEAP = 16 * grass_discard;

    // Initialize 'vis' and 'cache'
    // Collect objects for rendering
    RImplementation.BasicStats.DetailVisibility.Begin();
    for (u32 _mz = 0; _mz < dm_cache1_line; _mz++)
    {
        for (u32 _mx = 0; _mx < dm_cache1_line; _mx++)
        {
            CacheSlot1& MS = cache_level1[_mz][_mx];
            if (MS.empty)
            {
                continue;
            }
            u32 mask = 0xff;
            u32 res = View.testSAABB(MS.vis.sphere.P, MS.vis.sphere.R, MS.vis.box.data(), mask);
            if (fcvNone == res)
            {
                continue; // invisible-view frustum
            }
            // test slots

            u32 dwCC = dm_cache1_count * dm_cache1_count;

            for (u32 _i = 0; _i < dwCC; _i++)
            {
                Slot* PS = *MS.slots[_i];
                Slot& S = *PS;

                //if (_i+1<dwCC);
                //    _mm_prefetch((char*)*MS.slots[_i+1], _MM_HINT_T1);

                // if slot empty - continue
                if (S.empty || S.type != stReady)
                {
                    if (traceGrass && !S.empty && S.type != stReady)
                    {
                        Fvector center;
                        S.vis.box.getcenter(center);
                        if (center.distance_to_sqr(EYE) < 30.f * 30.f)
                            ++pendingNear;
                    }
                    continue;
                }

                // if upper test = fcvPartial - test inner slots
                if (fcvPartial == res)
                {
                    u32 _mask = mask;
                    u32 _res = View.testSAABB(S.vis.sphere.P, S.vis.sphere.R, S.vis.box.data(), _mask);
                    if (fcvNone == _res)
                    {
                        continue; // invisible-view frustum
                    }
                }
#ifndef _EDITOR
                // The shared stereo list cannot use a single eye's occlusion
                // map to drop whole 2 m cells. Depth testing remains per eye.
                if (!isCopvr && !RImplementation.HOM.visible(S.vis))
                {
                    continue; // invisible-occlusion
                }
#endif
                // Add to visibility structures
                if (Device.dwFrame > S.frame)
                {
                    // Calc fade factor (per slot)
                    // Match the horizontal distance used by the grass VS on slopes.
                    const float dx = EYE.x - S.vis.sphere.P.x;
                    const float dz = EYE.z - S.vis.sphere.P.z;
                    float dist_sq = isCopvr ? dx*dx + dz*dz : EYE.distance_to_sqr(S.vis.sphere.P);
                    if (dist_sq > fade_limit)
                        continue;
                    float alpha = (dist_sq < fade_start) ? 0.f : (dist_sq - fade_start) / fade_range;
                    float alpha_i = 1.f - alpha;
                    float dist_sq_rcp = 1.f / _max(dist_sq, EPS_S);

                    S.frame = Device.dwFrame + (isCopvr ? Random.randI(6, 12) : Random.randI(15, 30));
                    for (int sp_id = 0; sp_id < dm_obj_in_slot; sp_id++)
                    {
                        SlotPart& sp = S.G[sp_id];
                        if (sp.id == DetailSlot::ID_Empty)
                            continue;

                        sp.r_items[0].clear();
                        sp.r_items[1].clear();
                        sp.r_items[2].clear();

                        if (isCopvr)
                        {
                            // Full scale on CPU; GPU VS performs smooth per-tuft distance fade with zero staircase popping.
                            const bool allowWave = dist_sq < fade_start;
                            for (auto& siIT : sp.items)
                            {
                                SlotItem& Item = *siIT;
                                Item.scale_calculated = Item.scale;
                                const u32 vis_id = allowWave ? Item.vis_ID : 0;
                                sp.r_items[vis_id].push_back(siIT);
                            }
                        }
                        else
                        {
                            float R = objects[sp.id]->bv_sphere.R;
                            float Rq_drcp = R * R * dist_sq_rcp; // reordered expression for 'ssa' calc

                            for(auto& siIT : sp.items)
                            {
                                SlotItem& Item = *siIT;
                                float scale = Item.scale_calculated = Item.scale * alpha_i;
                                float ssa = scale * scale * Rq_drcp;
                                if (ssa < grass_discard)
                                {
                                    continue;
                                }
                                u32 vis_id = 0;
                                if (ssa > r_ssaCHEAP)
                                    vis_id = Item.vis_ID;

                                sp.r_items[vis_id].push_back(siIT);
                            }
                        }
                    }
                }
                for (int sp_id = 0; sp_id < dm_obj_in_slot; sp_id++)
                {
                    SlotPart& sp = S.G[sp_id];
                    if (sp.id == DetailSlot::ID_Empty)
                        continue;
                    if (traceGrass)
                    {
                        const float q = S.vis.sphere.P.distance_to_sqr(EYE);
                        grassRing[q<225.f ? 0 : q<625.f ? 1 : q<1225.f ? 2 : 3] +=
                            u32(sp.r_items[0].size()+sp.r_items[1].size()+sp.r_items[2].size());
                    }
                    if (!sp.r_items[0].empty())
                    {
                        m_visibles[0][sp.id].push_back({ &sp.r_items[0], &S.vis.sphere });
                    }
                    if (!sp.r_items[1].empty())
                    {
                        m_visibles[1][sp.id].push_back({ &sp.r_items[1], &S.vis.sphere });
                    }
                    if (!sp.r_items[2].empty())
                    {
                        m_visibles[2][sp.id].push_back({ &sp.r_items[2], &S.vis.sphere });
                    }
                }
            }
        }
    }
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    // Prepare per visibility job, including a second camera on the same
    // device frame. No render state or GL calls run on this worker.
    static const bool prepareRows = strstr(Core.Params, "-copvr_grass_rows") != nullptr;
    static const bool preparePairs = strstr(Core.Params, "-copvr_grass_pairs") != nullptr;
    if (isCopvr && prepareRows)
        for (u32 variant = 0; variant < 3; ++variant)
            m_grassRows[variant].build(m_visibles[variant],preparePairs);
#endif
    if(traceGrass)
        Msg("* CoPVR grass list: frame=%u fade=%.1f density=%.2f instances[0-15,15-25,25-35,35+]=%u,%u,%u,%u pendingUnder30=%u",
            Device.dwFrame,dm_fade,ps_r__Detail_density,grassRing[0],grassRing[1],grassRing[2],grassRing[3],pendingNear);
    RImplementation.BasicStats.DetailVisibility.End();
}

bool CDetailManager::UseVS() const
{
    return HW.Caps.geometry_major >= 1 && !RImplementation.o.ffp;
}

void CDetailManager::Render(CBackend& cmd_list, const Fsphere* bounds)
{
#ifndef _EDITOR
    if (nullptr == dtFS)
        return;
    if (!psDeviceFlags.is(rsDrawDetails))
        return;
#endif

    ZoneScoped;

#if defined(XR_PLATFORM_ANDROID) && defined(XR_RENDER_GLES)
    // A menu or transition frame may have no visibility pass for this view.
    // Never wait on a missing task or draw a previous camera's detail list.
    if (!m_calc_task)
        return;
#endif
    TaskScheduler->Wait(*m_calc_task);

    RImplementation.BasicStats.DetailRender.Begin();
    g_pGamePersistent->m_pGShaderConstants->m_blender_mode.w = 1.0f; //--#SM+#-- Флаг начала рендера травы [begin of grass render]

#ifndef _EDITOR
    float factor = g_pGamePersistent->Environment().wind_strength_factor;
#else
    float factor = 0.3f;
#endif
    swing_current.lerp(swing_desc[0], swing_desc[1], factor);

    cmd_list.set_CullMode(CULL_NONE);
    cmd_list.set_xform_world(Fidentity);
    if (UseVS())
        hw_Render(cmd_list, bounds);
    else
        soft_Render(bounds);
    cmd_list.set_CullMode(CULL_CCW);

    g_pGamePersistent->m_pGShaderConstants->m_blender_mode.w = 0.0f; //--#SM+#-- Флаг конца рендера травы [end of grass render]
    RImplementation.BasicStats.DetailRender.End();
}

void CDetailManager::DispatchMTCalc()
{
    m_calc_task = &TaskScheduler->AddTask([this]
    {
#ifndef _EDITOR
        if (nullptr == RImplementation.Details)
            return; // possibly deleted
        if (nullptr == dtFS)
            return;
        if (!psDeviceFlags.is(rsDrawDetails))
            return;
#endif

        ZoneScoped;

        // copvr_sync_camera owns stereo reuse. A dispatched task must always
        // build visibility for the installed camera, even within the same frame.
        EYE = Device.vCameraPosition;

        const int s_x = iFloor(EYE.x / dm_slot_size + .5f);
        const int s_z = iFloor(EYE.z / dm_slot_size + .5f);

        RImplementation.BasicStats.DetailCache.Begin();
        cache_Update(s_x, s_z, EYE);
        RImplementation.BasicStats.DetailCache.End();

        UpdateVisibleM();
    });
}
} // namespace xray::render::RENDER_NAMESPACE
