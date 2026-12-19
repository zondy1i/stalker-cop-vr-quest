#include "stdafx.h"
#include "Layers/xrRender/DetailManager.h"
#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/Environment.h"
#include "Layers/xrRender/BufferUtils.h"
#ifdef XR_RENDER_GLES
#include "copvr/grass_uniform_batch.hpp"
#if defined(XR_PLATFORM_ANDROID)
#include "copvr/temporal_api.hpp"
#endif
#include "copvr/renderer_profile.hpp"
extern "C" int copvr_motion_view_index();
#endif

namespace xray::render::RENDER_NAMESPACE
{
namespace detail_manager
{
extern const int quant;
//extern const int c_hdr;
#ifdef XR_RENDER_GLES
// Sampled only with the existing detailed-profile cadence. This separate CSV
// keeps workload counters out of duration-only traces and does not fflush per
// grass draw/instance. Non-profiled frames perform no timing or file writes.
class GrassUploadProfile {
    FILE* file_{};
    bool attempted_{};
    unsigned rows_{};
public:
    ~GrassUploadProfile() { if(file_)std::fclose(file_); }
    void record(u64 frame,int view,u32 variant,u32 lod,u64 instances,u64 batches,
        u64 uniformCalls,double prepareSetupMs,double uploadMs,double drawMs) {
        if(!attempted_) {
            attempted_=true;
            const char* dir=std::getenv("COPVR_PROFILE_DIR");
            if(dir&&dir[0])file_=std::fopen((std::string(dir)+"/grass_upload.csv").c_str(),"wb");
            if(file_) {
                std::setvbuf(file_,nullptr,_IOFBF,64*1024);
                std::fprintf(file_,"frame,view,variant,lod,instances,batches,uniform_calls,legacy_vector_setter_calls,prepare_setup_cpu_ms,upload_cpu_ms,draw_cpu_ms,bulk_setter_calls\n");
                std::fflush(file_);
            }
        }
        if(!file_)return;
        std::fprintf(file_,"%llu,%d,%u,%u,%llu,%llu,%llu,%llu,%.6f,%.6f,%.6f,%llu\n",
            static_cast<unsigned long long>(frame),view,variant,lod,
            static_cast<unsigned long long>(instances),static_cast<unsigned long long>(batches),
            static_cast<unsigned long long>(uniformCalls),static_cast<unsigned long long>(instances*4),
            prepareSetupMs,uploadMs,drawMs,static_cast<unsigned long long>(batches));
        if(++rows_%128==0)std::fflush(file_);
    }
};
#endif
}

void CDetailManager::hw_Load_Shaders()
{
    // Create shader to access constant storage
    ref_shader S;
    S.create("details" DELIMITER "set");
    R_constant_table& T0 = *S->E[0]->passes[0]->constants;
    R_constant_table& T1 = *S->E[1]->passes[0]->constants;
    hwc_consts = T0.get("consts");
    hwc_wave = T0.get("wave");
    hwc_wind = T0.get("dir2D");
    hwc_array = T0.get("array");
    hwc_s_consts = T1.get("consts");
    hwc_s_xform = T1.get("xform");
    hwc_s_array = T1.get("array");
}

void CDetailManager::hw_Render(CBackend& cmd_list, const Fsphere* bounds)
{
    using namespace detail_manager;

    // Render-prepare
    //	Update timer
    //	Can't use Device.fTimeDelta since it is smoothed! Don't know why, but smoothed value looks more choppy!
    float fDelta = Device.fTimeGlobal - m_global_time_old;
    if (fDelta < 0 || fDelta > 1)
        fDelta = 0.03f;
    m_global_time_old = Device.fTimeGlobal;

    m_time_rot_1 += PI_MUL_2 * fDelta / swing_current.rot1;
    m_time_rot_2 += PI_MUL_2 * fDelta / swing_current.rot2;
    m_time_pos += fDelta * swing_current.speed;

    //float		tm_rot1		= (PI_MUL_2*Device.fTimeGlobal/swing_current.rot1);
    //float		tm_rot2		= (PI_MUL_2*Device.fTimeGlobal/swing_current.rot2);
    float tm_rot1 = m_time_rot_1;
    float tm_rot2 = m_time_rot_2;

    Fvector4 dir1, dir2;
    dir1.set(_sin(tm_rot1), 0, _cos(tm_rot1), 0).normalize().mul(swing_current.amp1);
    dir2.set(_sin(tm_rot2), 0, _cos(tm_rot2), 0).normalize().mul(swing_current.amp2);

    // Setup geometry and DMA
    cmd_list.set_Geometry(hw_Geom);

    // Wave0
    float scale = 1.f / float(quant);
    // The CPU's wind LOD is independent of the distance fade.
    const float fadeStart = dm_fade * (strstr(Core.Params, "-copvr_masks") ? 0.62f : 0.55f);
    const float fadeEnd = dm_fade;
    Fvector4 wave;
    Fvector4 consts;
    // consts.zw are unused by GL detail shaders: pass smooth GPU per-tuft fade range [fadeStart, fadeEnd].
    consts.set(scale, scale, fadeStart, fadeEnd);
    wave.set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_time_pos);
    hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir1, 1, 0, bounds);

    // Wave1
    wave.set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_time_pos);
    hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir2, 2, 0, bounds);

    // Still
    consts.set(scale, scale, fadeStart, fadeEnd);
    hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir2, 0, 1, bounds);
}

void CDetailManager::hw_Render_dump(CBackend& cmd_list, const Fvector4& consts, const Fvector4& wave, const Fvector4& wind, u32 var_id,
                                    u32 lod_id, const Fsphere* bounds)
{
#ifdef XR_RENDER_GLES
    const bool profiled=copvr::profileDetailedFrame(Device.dwFrame)&&copvr::rendererTrace().enabled();
#if defined(XR_PLATFORM_ANDROID)
    // Only the main view's first, animated pass. The second eye shares
    // these world transforms. Shadow/point-light lists must not be replayed.
    const bool captureWind=!bounds && !lod_id && var_id && copvr_temporal_collecting_wind(Device.dwFrame) &&
        std::memcmp(&cmd_list.xforms.m_v,&Device.mView,sizeof(Fmatrix))==0;
#endif
    const double profileStart=profiled?copvr::profileClockMs():0.;
    double uploadMs=0.,drawMs=0.;
    u64 uploadedInstances=0,uploadedBatches=0,actualUniformCalls=0;
    R_ASSERT2(hw_BatchSize>0&&hw_BatchSize<=copvr::GrassPairs<Fvector4>::capacity,
        "Grass batch must match pre-expanded geometry capacity");
    const auto ordinaryLimit = std::min<size_t>(hw_BatchSize,61);
    static shared_str strGrassPairs("copvrGrassPairs");
    static shared_str strExpanded("copvrExpanded");
#endif
    static shared_str strConsts("consts");
    static shared_str strWave("wave");
    static shared_str strDir2D("dir2D");
    static shared_str strArray("array");
    static shared_str strXForm("xform");

    RImplementation.BasicStats.DetailCount = 0;

    // Matrices and offsets
    u32 vOffset = 0;
    u32 iOffset = 0;

    vis_list& list = m_visibles [var_id];

    const auto& desc = g_pGamePersistent->Environment().CurrentEnv;
    Fvector c_sun, c_ambient, c_hemi;
    c_sun.set(desc.sun_color.x, desc.sun_color.y, desc.sun_color.z);
    c_sun.mul(.5f);
    c_ambient.set(desc.ambient.x, desc.ambient.y, desc.ambient.z);
    c_hemi.set(desc.hemi_color.x, desc.hemi_color.y, desc.hemi_color.z);

    // Iterate
    for (u32 O = 0; O < objects.size(); O++)
    {
        CDetail& Object = *objects [O];
        xr_vector<VisibleItems>& vis = list [O];
        const bool hasVisible = std::any_of(vis.begin(), vis.end(), [bounds](const VisibleItems& visible)
        {
            return visible.intersects(bounds);
        });
        if (hasVisible)
        {
            for (u32 iPass = 0; iPass < Object.shader->E[lod_id]->passes.size(); ++iPass)
            {
                // Setup matrices + colors (and flush it as necessary)
                //RCache.set_Element				(Object.shader->E[lod_id]);
                cmd_list.set_Element(Object.shader->E[lod_id], iPass);
                cmd_list.apply_lmaterial();

                //	This could be cached in the corresponding consatant buffer
                //	as it is done for DX9
                cmd_list.set_c(strConsts, consts);
                cmd_list.set_c(strWave, wave);
                cmd_list.set_c(strDir2D, wind);
                cmd_list.set_c(strXForm, Device.mFullTransform);

                ref_constant constArray = cmd_list.get_c(strArray);
#ifdef XR_RENDER_GLES
                // Select by the linked shader, including after a compile
                // fallback. Bounded light passes may use the ordinary array.
                const bool pairs = !constArray;
                if (pairs)
                    constArray = cmd_list.get_c(strGrassPairs);
#endif
                VERIFY(constArray);

                //u32			c_base				= x_array->vs.index;
                //Fvector4*	c_storage			= RCache.get_ConstantCache_Vertex().get_array_f().access(c_base);
                // TODO: OGL: Implement a constants buffer.
                /*Fvector4*	c_storage=0;
                //	Map constants to memory directly
                {
                    void*	pVData;
                    RCache.get_ConstantDirect( strArray,
                        hw_BatchSize*sizeof(Fvector4)*4,
                        &pVData, 0, 0);
                    c_storage = (Fvector4*) pVData;
                }
                VERIFY(c_storage);*/

#ifdef XR_RENDER_GLES
                copvr::GrassUniformBatch<Fvector4> batch(ordinaryLimit);
                bool formatSet = false;
                const auto flushBatch=[&](const Fvector4* rows,std::size_t instances,const Fvector4* prepared=nullptr) {
                    const auto uploadsBefore=profiled?g_uniformShadow.BulkUploadCount():0;
                    const double uploadStart=profiled?copvr::profileClockMs():0.;
                    if (pairs && !formatSet) {
                        // The format is fixed throughout this object/pass.
                        cmd_list.set_c(strExpanded,prepared ? 0.f : 1.f,0.f,0.f,0.f);
                        formatSet=true;
                    }
                    cmd_list.set_ca(&*constArray,0,prepared ? prepared : rows,u32(instances*(prepared ? 2 : 4)));
#if defined(XR_PLATFORM_ANDROID)
                    if(captureWind && rows && iPass==0 && hw_Geom->vb_stride==20)
                        copvr_temporal_grass(Device.dwFrame,var_id,&wave.x,&wind.x,&consts.x,
                            hw_Geom->vb,hw_Geom->ib,vOffset,iOffset,Object.number_indices,&rows->x,u32(instances));
#endif
                    const double drawStart=profiled?copvr::profileClockMs():0.;
                    if(profiled)actualUniformCalls+=g_uniformShadow.BulkUploadCount()-uploadsBefore;
                    const u32 dwCNT_verts=u32(instances)*Object.number_vertices;
                    const u32 dwCNT_prims=u32(instances)*Object.number_indices/3;
                    RImplementation.BasicStats.DetailCount+=u32(instances);
                    cmd_list.Render(D3DPT_TRIANGLELIST,vOffset,0,dwCNT_verts,iOffset,dwCNT_prims);
                    cmd_list.stat.r.s_details.add(dwCNT_verts);
                    if(profiled) {
                        uploadMs+=drawStart-uploadStart;drawMs+=copvr::profileClockMs()-drawStart;
                        uploadedInstances+=instances;++uploadedBatches;
                    }
                };
#if defined(XR_PLATFORM_ANDROID)
                // Point/spot lights filter individual cells against their
                // own sphere. They still need the original bounded walk.
                // A custom AppSW launch can request both flags. Its motion
                // capture needs the original four rows and 61-instance limit.
                if (!bounds && pairs && !captureWind && m_grassRows[var_id].drawPairs(O,hw_BatchSize,
                    [&](const Fvector4* data,std::size_t n){flushBatch(nullptr,n,data);}))
                    continue;
                if (!bounds && m_grassRows[var_id].draw(O,ordinaryLimit,flushBatch))
                    continue;
#endif
#else
                u32 dwBatch = 0;
#endif

                for (const auto& visible : vis)
                {
                    if (!visible.intersects(bounds))
                        continue;

                    for (auto& instance : *visible.items)
                    {
#ifdef XR_RENDER_GLES
                        batch.append(instance->mRotY,instance->scale_calculated,instance->c_sun,instance->c_hemi,flushBatch);
#else
                        u32 base = dwBatch * 4;

                        // Build matrix ( 3x4 matrix, last row - color )
                        float scale = instance->scale_calculated;
                        Fmatrix& M = instance->mRotY;
                        cmd_list.set_ca(&*constArray, base + 0, M._11 * scale, M._21 * scale, M._31 * scale, M._41);
                        cmd_list.set_ca(&*constArray, base + 1, M._12 * scale, M._22 * scale, M._32 * scale, M._42);
                        cmd_list.set_ca(&*constArray, base + 2, M._13 * scale, M._23 * scale, M._33 * scale, M._43);

                        // Build color
                        // R2 only needs hemisphere
                        float h = instance->c_hemi;
                        float s = instance->c_sun;
                        cmd_list.set_ca(&*constArray, base + 3, s, s, s, h);
                        dwBatch ++;
                        if (dwBatch == hw_BatchSize)
                        {
                            // flush
                            RImplementation.BasicStats.DetailCount += dwBatch;
                            u32 dwCNT_verts = dwBatch * Object.number_vertices;
                            u32 dwCNT_prims = dwBatch * Object.number_indices / 3;
                            //RCache.get_ConstantCache_Vertex().b_dirty				=	TRUE;
                            //RCache.get_ConstantCache_Vertex().get_array_f().dirty	(c_base,c_base+dwBatch*4);
                            cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, dwCNT_verts, iOffset, dwCNT_prims);
                            cmd_list.stat.r.s_details.add(dwCNT_verts);

                            // restart
                            dwBatch = 0;

                            //	Remap constants to memory directly (just in case anything goes wrong)
                            /*{
                                void*	pVData;
                                RCache.get_ConstantDirect( strArray,
                                    hw_BatchSize*sizeof(Fvector4)*4,
                                    &pVData, 0, 0);
                                c_storage = (Fvector4*) pVData;
                            }
                            VERIFY(c_storage);*/
                        }
#endif
                    }
                }
                // flush if nessecary
#ifdef XR_RENDER_GLES
                batch.finish(flushBatch);
#else
                if (dwBatch)
                {
                    RImplementation.BasicStats.DetailCount += dwBatch;
                    u32 dwCNT_verts = dwBatch * Object.number_vertices;
                    u32 dwCNT_prims = dwBatch * Object.number_indices / 3;
                    //RCache.get_ConstantCache_Vertex().b_dirty				=	TRUE;
                    //RCache.get_ConstantCache_Vertex().get_array_f().dirty	(c_base,c_base+dwBatch*4);
                    cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, dwCNT_verts, iOffset, dwCNT_prims);
                    cmd_list.stat.r.s_details.add(dwCNT_verts);
                }
#endif
            }
        }
        vOffset += hw_BatchSize * Object.number_vertices;
        iOffset += hw_BatchSize * Object.number_indices;
    }
#ifdef XR_RENDER_GLES
    if(profiled) {
        static detail_manager::GrassUploadProfile trace;
        const double prepareSetupMs=std::max(0.,copvr::profileClockMs()-profileStart-uploadMs-drawMs);
        trace.record(Device.dwFrame,copvr_motion_view_index(),var_id,lod_id,
            uploadedInstances,uploadedBatches,actualUniformCalls,prepareSetupMs,uploadMs,drawMs);
    }
#endif
}
} // namespace xray::render::RENDER_NAMESPACE
