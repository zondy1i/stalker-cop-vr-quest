#include "stdafx.h"
#include "copvr/renderer_profile.hpp"
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "copvr/suite_clock.hpp"
#include "copvr/temporal_api.hpp"
#include "copvr/tile_post.hpp"
#include <vector>
#endif
extern "C" int copvr_motion_view_index();
#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/Environment.h"
#include "Layers/xrRender/dxEnvironmentRender.h"

#define STENCIL_CULL 0

namespace xray::render::RENDER_NAMESPACE
{
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
bool copvrSuiteBindPost(SPass* pass);
extern "C" int copvr_light_resolve_mode(unsigned);
extern thread_local bool copvrRebindForward;
thread_local bool copvrKeepLowSky{};
struct LowSkyScope {
    bool saved;
    explicit LowSkyScope(bool enable):saved(copvrKeepLowSky){copvrKeepLowSky=enable;}
    ~LowSkyScope(){copvrKeepLowSky=saved;}
};
// The lighting path samples matching full-resolution attachments in pixel
// coordinates. Keep the validation readback and the live path in sync.
static bool copvrLightExtentSupported(){
    const auto w=Device.dwWidth;
    return w==Device.dwHeight && w>=1344 && w<=1536 && (w%32)==0;
}
static bool suiteReadPost(std::vector<unsigned char>& bits){
    GLint read{},draw{},pbo{},row{},x{},y{},alignment{},channel{};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pbo);glGetIntegerv(GL_PACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_PACK_SKIP_ROWS,&y);glGetIntegerv(GL_PACK_SKIP_PIXELS,&x);
    glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);glGetIntegerv(GL_READ_BUFFER,&channel);
    if(!read||read!=draw||pbo||row||x||y||channel!=GL_COLOR_ATTACHMENT0||
       !copvrLightExtentSupported()||alignment>8||glGetError()!=GL_NO_ERROR)return false;
    bits.resize(size_t(Device.dwWidth)*Device.dwHeight*4);
    glReadPixels(0,0,Device.dwWidth,Device.dwHeight,GL_RGBA,GL_UNSIGNED_BYTE,bits.data());
    return glGetError()==GL_NO_ERROR;
}
#endif
float hclip(float v, float dim) { return 2.f * v / dim - 1.f; }

void CRenderTarget::phase_combine()
{
    PIX_EVENT(phase_combine);

    //	TODO: DX11: Remove half pixel offset
    bool _menu_pp = g_pGamePersistent ? g_pGamePersistent->OnRenderPPUI_query() : false;

    u32 Offset = 0;
    Fvector2 p0, p1;

    //*** exposure-pipeline
#if defined(XR_RENDER_GLES)
    static const bool copvrVr = strstr(Core.Params, "-copvr") != nullptr;
    static const bool copvrQuest2 = strstr(Core.Params, "-copvr_quest2") != nullptr;
    // Adreno is a single GPU (glHWCaps hardcodes iGPUNum=2 for desktop SLI): always use slot 0 in VR
    // so odd/even frames never alternate between an adapted buffer and an unadapted startup buffer!
    u32 gpu_id = copvrVr ? 0u : (Device.dwFrame % HW.Caps.iGPUNum);
#else
    u32 gpu_id = Device.dwFrame % HW.Caps.iGPUNum;
#endif
    {
        t_LUM_src->surface_set(GL_TEXTURE_2D, rt_LUM_pool[gpu_id * 2 + 0]->pRT);
        t_LUM_dest->surface_set(GL_TEXTURE_2D, rt_LUM_pool[gpu_id * 2 + 1]->pRT);
#if defined(XR_RENDER_GLES)
        t_LUM_src->curr_slice = static_cast<int>(rt_LUM_pool[gpu_id * 2 + 0]->pRT);
        t_LUM_dest->curr_slice = static_cast<int>(rt_LUM_pool[gpu_id * 2 + 1]->pRT);
#endif
    }

    if (RImplementation.o.ssao_hdao)
    {
        //phase_downsamp();
        //phase_ssao();
    }
    else
    {
        if (RImplementation.o.ssao_opt_data)
        {
            phase_downsamp();
            // phase_ssao();
        }
        else if (RImplementation.o.ssao_blur_on)
        {
            phase_ssao();
        }
    }

    // low/hi RTs
#if defined(XR_RENDER_GLES)
    const bool copvrBloomOff = copvrVr && (copvrQuest2 || ps_r2_ls_bloom_kernel_scale <= 0.05f);
    const bool copvrNeedHighRt = !copvrBloomOff || (!copvrQuest2 && copvr_motion_view_index() == 0 && (Device.dwFrame & 3u) == 0u);
#endif
    // calc m-blur matrices
    Fmatrix m_previous, m_current;
    Fvector2 m_blur_scale;
    {
        static Fmatrix saved[5]; static bool valid[5]{}; static u32 previousFrame[5]{};
        const bool vr = strstr(Core.Params, "-copvr") != nullptr;
        const int view = vr ? _max(0, _min(3, copvr_motion_view_index())) : 4;
        float scale = ps_r2_mblur / 2.f;
        if (valid[view] && (!vr || Device.dwFrame - previousFrame[view] == 1))
            m_previous.mul(saved[view], Device.mInvView);
        else
        {
            m_previous.set(Device.mProject);
            scale = 0.f;
        }
        m_current.set(Device.mProject);
        saved[view].set(Device.mFullTransform);
        previousFrame[view] = Device.dwFrame;
        valid[view] = true;
        m_blur_scale.set(scale, -scale).div(12.f);
    }

#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    const int mode=copvr_light_resolve_mode(Device.dwFrame);
    const int resolveEye=copvr_motion_view_index();
    static bool failed{}, shaderFailed{};
    static unsigned checked[2]{}, lastCheck[2]{};
    const bool eligible=mode && !failed && resolveEye>=0 && resolveEye<2 && copvrVr &&
        !copvrNeedHighRt && !_menu_pp && !m_bHasActiveVolumetric &&
        !RImplementation.o.msaa && RImplementation.o.gbuffer_opt &&
        !RImplementation.o.nvstencil && !ps_r_ssao && !ps_r_water_reflection &&
        copvrLightExtentSupported() &&
        rt_Position->dwWidth==Device.dwWidth && rt_Position->dwHeight==Device.dwHeight &&
        rt_Color->dwWidth==Device.dwWidth && rt_Color->dwHeight==Device.dwHeight &&
        rt_Accumulator->dwWidth==Device.dwWidth && rt_Accumulator->dwHeight==Device.dwHeight &&
        rt_Generic_0_r._get()==rt_Generic_0._get() && rt_MSAADepth._get()==rt_Base_Depth._get();
    const bool verify=eligible && mode==2 && (Device.dwFrame&3u)!=0 && checked[resolveEye]<3 &&
        Device.dwFrame-lastCheck[resolveEye]>=110;
    bool retained{},specialized{};
    // Only the rendering commands from sky through deferred lighting are
    // replayed. Temporal matrices, simulation, forward effects, UI and
    // luminance advance exactly once.
    auto resolveLighting=[&](bool lowOnly,bool preferShader){
#endif
    {
#if defined(XR_RENDER_GLES)
        // Bind once and clear active MRT attachments in a single TBDR pass.
        // When bloom is disabled and this eye doesn't sample luminance, omit rt_Generic_1_r to skip ~16MB/frame GMEM store.
        u_setrt(RCache, rt_Generic_0_r, copvrNeedHighRt ? rt_Generic_1_r : ref_rt(), nullptr, rt_MSAADepth);
        RCache.set_ColorWriteEnable();
        glClearColor(0.f, 0.f, 0.f, 0.f);
        glClear(GL_COLOR_BUFFER_BIT);
#else
        // Clear to zero
        RCache.ClearRT(rt_Generic_0_r, {});
        RCache.ClearRT(rt_Generic_1_r, {});
        u_setrt(RCache, rt_Generic_0_r, rt_Generic_1_r, nullptr, rt_MSAADepth);
#endif
    }
    RCache.set_CullMode(CULL_NONE);
    RCache.set_Stencil(FALSE);

    //bool split_the_scene_to_minimize_wait = ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE);

    // draw skybox
    if (1)
    {
        //	Moved to shader!
        // RCache.set_ColorWriteEnable					();
        //	Moved to shader!
        // RCache.set_Z(FALSE);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        const auto originalFbo=RCache.get_FB();
        {
            LowSkyScope scope(lowOnly);
            g_pGamePersistent->Environment().RenderSky();
        }
        retained=originalFbo && originalFbo==RCache.get_FB();
#else
        g_pGamePersistent->Environment().RenderSky();
#endif

        //	Igor: Render clouds before compine without Z-test
        //	to avoid siluets. HOwever, it's a bit slower process.
        g_pGamePersistent->Environment().RenderClouds();
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        retained=retained && originalFbo==RCache.get_FB();
#endif

        //	Moved to shader!
        // RCache.set_Z(TRUE);
    }

    // if (RImplementation.o.bug)	{
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00); // stencil should be >= 1
    if (RImplementation.o.nvstencil)
    {
        u_stencil_optimize(RCache, CRenderTarget::SO_Combine);
        RCache.set_ColorWriteEnable();
    }
    //}

    // Draw full-screen quad textured with our scene image
    if (!_menu_pp)
    {
        PIX_EVENT(combine_1);
        // Compute params
        const auto& envdesc = g_pGamePersistent->Environment().CurrentEnv;
        const float minamb = 0.001f;
        Fvector4 ambclr =
        {
            std::max(envdesc.ambient.x * 2.f, minamb),
            std::max(envdesc.ambient.y * 2.f, minamb),
            std::max(envdesc.ambient.z * 2.f, minamb),
            0
        };
        ambclr.mul(ps_r2_sun_lumscale_amb);

        Fvector4 envclr = envdesc.env_color;
        envclr.x *= 2 * ps_r2_sun_lumscale_hemi;
        envclr.y *= 2 * ps_r2_sun_lumscale_hemi;
        envclr.z *= 2 * ps_r2_sun_lumscale_hemi;

        Fvector4 fogclr = {envdesc.fog_color.x, envdesc.fog_color.y, envdesc.fog_color.z, 0};
        Fvector4 sunclr, sundir;

        float fSSAONoise = 2.0f;
        fSSAONoise *= tan(deg2rad(67.5f / 2.0f));
        fSSAONoise /= tan(deg2rad(Device.fFOV / 2.0f));

        float fSSAOKernelSize = 150.0f;
        fSSAOKernelSize *= tan(deg2rad(67.5f / 2.0f));
        fSSAOKernelSize /= tan(deg2rad(Device.fFOV / 2.0f));

        // sun-params
        {
            light* fuckingsun = (light*)RImplementation.Lights.sun._get();
            Fvector L_dir, L_clr;
            float L_spec;
            L_clr.set(fuckingsun->color.r, fuckingsun->color.g, fuckingsun->color.b);
            L_spec = u_diffuse2s(L_clr);
            Device.mView.transform_dir(L_dir, fuckingsun->direction);
            L_dir.normalize();

            sunclr.set(L_clr.x, L_clr.y, L_clr.z, L_spec);
            sundir.set(L_dir.x, L_dir.y, L_dir.z, 0);
        }

        /*
        // Fill VB
        //float	_w					= float(Device.dwWidth);
        //float	_h					= float(Device.dwHeight);
        //p0.set						(.5f/_w, .5f/_h);
        //p1.set						((_w+.5f)/_w, (_h+.5f)/_h );
        //p0.set						(.5f/_w, .5f/_h);
        //p1.set						((_w+.5f)/_w, (_h+.5f)/_h );

        // Fill vertex buffer
        Fvector4* pv				= (Fvector4*)	RImplementation.Vertex.Lock	(4,g_combine_VP->vb_stride,Offset);
        //pv->set						(hclip(EPS,		_w),	hclip(_h+EPS,	_h),	p0.x, p1.y);	pv++;
        //pv->set						(hclip(EPS,		_w),	hclip(EPS,		_h),	p0.x, p0.y);	pv++;
        //pv->set						(hclip(_w+EPS,	_w),	hclip(_h+EPS,	_h),	p1.x, p1.y);	pv++;
        //pv->set						(hclip(_w+EPS,	_w),	hclip(EPS,		_h),	p1.x, p0.y);	pv++;
        pv->set						(-1,	1,	0, 1);	pv++;
        pv->set						(-1,	-1,	0, 0);	pv++;
        pv->set						(1,		1,	1, 1);	pv++;
        pv->set						(1,		-1,	1, 0);	pv++;
        RImplementation.Vertex.Unlock		(4,g_combine_VP->vb_stride);
        */

        // Fill VB
        float scale_X = float(Device.dwWidth) / float(TEX_jitter);
        float scale_Y = float(Device.dwHeight) / float(TEX_jitter);

        // Fill vertex buffer
        FVF::TL* pv = (FVF::TL*)RImplementation.Vertex.Lock(4, g_combine->vb_stride, Offset);
        pv->set(-1, 1, 0, 1, 0, 0, scale_Y);
        pv++;
        pv->set(-1, -1, 0, 0, 0, 0, 0);
        pv++;
        pv->set(1, 1, 1, 1, 0, scale_X, scale_Y);
        pv++;
        pv->set(1, -1, 1, 0, 0, scale_X, 0);
        pv++;
        RImplementation.Vertex.Unlock(4, g_combine->vb_stride);

        // Draw
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        specialized=lowOnly && preferShader &&
            copvrSuiteBindPost(s_combine->E[0]->passes[0]._get());
        if (!specialized)
#endif
        if (!RImplementation.o.msaa)
            RCache.set_Element(s_combine->E[0]);
        else
            RCache.set_Element(s_combine_msaa[0]->E[0]);
        RCache.set_Geometry(g_combine);

        RCache.set_c("m_v2w", Device.mInvView);
        RCache.set_c("L_ambient", ambclr);

        RCache.set_c("Ldynamic_color", sunclr);
        RCache.set_c("Ldynamic_dir", sundir);

        RCache.set_c("env_color", envclr);
        RCache.set_c("fog_color", fogclr);

        RCache.set_c("ssao_noise_tile_factor", fSSAONoise);
        RCache.set_c("ssao_kernel_size", fSSAOKernelSize);

        if (!RImplementation.o.msaa)
            RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
        else
        {
            if (RImplementation.o.msaa_opt)
            {
                RCache.set_Stencil(TRUE, D3DCMP_EQUAL, 0x81, 0x81, 0);
                RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
            }
            else
            {
                VERIFY(!"Only optimized MSAA is supported in OpenGL");
            }
            RCache.set_Stencil(FALSE, D3DCMP_EQUAL, 0x01, 0xff, 0);
        }
    }

#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    };
    bool active=eligible;
    if(verify){
        lastCheck[resolveEye]=Device.dwFrame;
        std::vector<unsigned char> original,candidate;
        resolveLighting(false,false);
        const bool refOk=suiteReadPost(original);
        const auto compare=[&](bool useShader){
            RCache.set_Constants(static_cast<R_constant_table*>(nullptr));
            resolveLighting(true,useShader);
            const bool read=suiteReadPost(candidate);
            return refOk && read && retained && original==candidate;
        };
        bool ok=compare(!shaderFailed);
        if(!ok&&specialized){
            // Distinguish an arithmetic difference from a render-pass change.
            shaderFailed=true;
            copvr::profileEvent("validation","light_shader_disabled","comparison failed");
            ok=compare(false);
        }
        if(ok)++checked[resolveEye];
        else{
            failed=true;active=false;
            RCache.set_Constants(static_cast<R_constant_table*>(nullptr));
            resolveLighting(false,false);
            copvr::profileEvent("validation","light_disabled","low-only comparison failed");
        }
        char msg[196];
        std::snprintf(msg,sizeof msg,"frame=%u eye=%d passed=%u retained=%u shader=%u bytes=%zu",
            Device.dwFrame,resolveEye,unsigned(ok),unsigned(retained),unsigned(specialized),original.size());
        copvr::profileEvent("validation","light_check",msg);
    }else{
        if(mode==1 && eligible && checked[resolveEye]!=3){
            failed=true;active=false;
            copvr::profileEvent("validation","light_disabled","missing reference frames");
        }
        resolveLighting(active,!shaderFailed);
    }
    if(mode && copvr::profileDetailedFrame(Device.dwFrame)){
        char msg[196];
        std::snprintf(msg,sizeof msg,"frame=%u eye=%d active=%u retained=%u shader=%u high=%u failed=%u",
            Device.dwFrame,resolveEye,unsigned(active),unsigned(retained),unsigned(specialized),
            unsigned(copvrNeedHighRt),unsigned(failed));
        copvr::profileEvent("optimization","light_pass",msg);
    }
#endif

    // Forward rendering
    {
        PIX_EVENT(Forward_rendering);
#ifdef XR_RENDER_GLES
        auto& fwdGraph = RImplementation.get_imm_context();
        // Forward shaders only sample s_image ($user$generic0) when water SSR (r3_water_refl > 0) is enabled.
        const bool needForwardCopy = !copvrVr || (ps_r_water_reflection > 0 && !fwdGraph.mapSorted.empty());
        if (needForwardCopy)
            rt_Generic_0_r->copy_into(*rt_Forward);
        const auto& forwardColor = needForwardCopy ? rt_Forward : rt_Generic_0_r;
#ifdef XR_PLATFORM_ANDROID
        const bool resetEye = copvrVr && resolveEye >= 0 && resolveEye < 2 && !_menu_pp;
        copvrRebindForward = resetEye;
#endif
        u_setrt(RCache, forwardColor, nullptr, nullptr, rt_MSAADepth);
#ifdef XR_PLATFORM_ANDROID
        copvrRebindForward = false;
        if (resetEye)
        {
            // Recover from a stale eye binding without clearing opaque depth.
            const GLenum buffer = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &buffer);
            const D3D_VIEWPORT vp = {0, 0, forwardColor->dwWidth, forwardColor->dwHeight, 0.f, 1.f};
            RCache.SetViewport(vp);
            RCache.set_Scissor(nullptr);
        }
#endif
#else
        u_setrt(RCache, rt_Generic_0_r, nullptr, nullptr, rt_MSAADepth); // LDR RT
#endif
        RCache.set_CullMode(CULL_CCW);
        RCache.set_Stencil(FALSE);
        RCache.set_ColorWriteEnable();
        //	TODO: DX11: CHeck this!
        // g_pGamePersistent->Environment().RenderClouds	();
        RImplementation.render_forward();
        if (g_pGamePersistent)
            g_pGamePersistent->OnRenderPPUI_main(); // PP-UI
#ifdef XR_RENDER_GLES
        if (needForwardCopy)
            rt_Forward->copy_into(*rt_Generic_0_r);
#endif
    }

    //	Igor: for volumetric lights
    //	combine light volume here
    if (m_bHasActiveVolumetric)
        phase_combine_volumetric();

    // Perform blooming filter and distortion if needed
    RCache.set_Stencil(FALSE);

    if (RImplementation.o.msaa)
    {
        // we need to resolve rt_Generic_1_r into rt_Generic_1
        rt_Generic_0_r->resolve_into(*rt_Generic_0);
        rt_Generic_1_r->resolve_into(*rt_Generic_1);
    }

    // for msaa we need a resolved color buffer - Holger
    phase_bloom(); // HDR RT invalidated here

    // RImplementation.rmNormal();
    // u_setrt(rt_Generic_1,0,0,get_base_zb());

    // Choose the final target before drawing distortion. Complex PP and
    // menu paths must keep their separate distortion mask in Generic1.
    BOOL PP_Complex = u_need_PP();
    if (_menu_pp)
        PP_Complex = FALSE;
    if (!strstr(Core.Params, "-copvr"))
        PP_Complex = TRUE;
#ifdef XR_RENDER_GLES
    GLuint tilePostProgram{};
#if defined(XR_PLATFORM_ANDROID)
    SPass* tilePostPass{};
    ref_ctable tilePostConstants;
#endif
#endif

    // Distortion filter
    auto& dsgraph = RImplementation.get_imm_context();
    BOOL bDistort = RImplementation.o.distortion_enabled; // This can be modified
    {
        if ((0 == dsgraph.mapDistort.size()) && !_menu_pp)
            bDistort = FALSE;
        if (bDistort)
        {
            copvr::RendererProfilePass distortionTiming("distortion", copvr_motion_view_index(), Device.dwFrame);
            PIX_EVENT(render_distort_objects);
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
            extern GLuint copvrPrepareTilePost(SPass*, ref_ctable&);
            static const bool requestTilePost = strstr(Core.Params, "-copvr_tile_post") != nullptr;
            if (requestTilePost && copvrVr && !copvrQuest2 && copvrBloomOff && !_menu_pp && !PP_Complex &&
                !RImplementation.o.msaa && RImplementation.o.gbuffer_opt && !ps_r2_ls_flags.test(R2FLAG_AA) &&
                mode == 3 && copvrLightExtentSupported() &&
                rt_MSAADepth._get() == rt_Base_Depth._get() &&
                rt_Generic_0_r._get() == rt_Generic_0._get() && rt_Generic_1_r._get() == rt_Generic_1._get() &&
                copvr::tilepost::matchingViews(resolveEye, Device.dwWidth, Device.dwHeight,
                    rt_Base[HW.CurrentBackBuffer]._get(), rt_Generic_0._get(), rt_Generic_1._get(),
                    rt_Position._get(), rt_MSAADepth._get()) &&
                rt_Generic_1->fmt == D3DFMT_A8R8G8B8 && s_combine->E[4] && s_combine->E[4]->passes.size() == 1)
            {
                tilePostPass = s_combine->E[4]->passes[0]._get();
                tilePostProgram = copvrPrepareTilePost(tilePostPass, tilePostConstants);
            }
            if (tilePostProgram)
            {
                u_setrt(RCache, Device.dwWidth, Device.dwHeight, get_base_rt(), 0, 0, get_base_zb());
                RCache.ClearRT(get_base_rt(), color_rgba(127, 127, 0, 127));
            }
            else
#endif
            {
                u_setrt(RCache, rt_Generic_1_r, nullptr, nullptr, rt_MSAADepth);
                RCache.ClearRT(rt_Generic_1_r, color_rgba(127, 127, 0, 127));
            }
            RCache.set_CullMode(CULL_CCW);
            RCache.set_Stencil(FALSE);
            RCache.set_ColorWriteEnable();
            static const bool skipDistortion = strstr(Core.Params, "-copvr_diag_no_distortion") != nullptr;
            if (!skipDistortion)
                dsgraph.render_distort();
            else if (!dsgraph.preserve_for_stereo_eye1)
                dsgraph.mapDistort.clear();
        }
    }

    RCache.set_Stencil(FALSE);

    // Combine everything + perform AA
    if (RImplementation.o.msaa)
    {
        if (PP_Complex)
            u_setrt(RCache, rt_Generic, nullptr, nullptr, rt_Base_Depth); // LDR RT
        else
            u_setrt(RCache, Device.dwWidth, Device.dwHeight, get_base_rt(), 0, 0, get_base_zb());
    }
    else
    {
        if (PP_Complex)
            u_setrt(RCache, rt_Color, nullptr, nullptr, rt_Base_Depth); // LDR RT
        else
            u_setrt(RCache, Device.dwWidth, Device.dwHeight, get_base_rt(), 0, 0, get_base_zb());
    }
#ifdef XR_RENDER_GLES
    // The fetch variant needs the mask just rendered into color0. Only
    // the separate-mask variant can discard previous attachment contents.
    if (!tilePostProgram && RCache.get_FB() != 0)
    {
        const GLenum invColor = GL_COLOR_ATTACHMENT0;
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &invColor);
    }
#endif
    //. u_setrt				( Device.dwWidth,Device.dwHeight, get_base_rt(), NULL, NULL, get_base_zb());
    RCache.set_CullMode(CULL_NONE);
    RCache.set_Stencil(FALSE);

    if (1)
    {
        PIX_EVENT(combine_2);

        struct v_aa
        {
            Fvector4 p;
            Fvector2 uv0;
            Fvector2 uv1;
            Fvector2 uv2;
            Fvector2 uv3;
            Fvector2 uv4;
            Fvector4 uv5;
            Fvector4 uv6;
        };

        float _w = float(Device.dwWidth);
        float _h = float(Device.dwHeight);
        float ddw = 1.f / _w;
        float ddh = 1.f / _h;
        p0.set(.5f / _w, .5f / _h);
        p1.set((_w + .5f) / _w, (_h + .5f) / _h);

        // Fill vertex buffer
        v_aa* pv = (v_aa*)RImplementation.Vertex.Lock(4, g_aa_AA->vb_stride, Offset);
        pv->p.set(EPS, EPS, EPS, 1.f);
        pv->uv0.set(p0.x, p0.y);
        pv->uv1.set(p0.x - ddw, p0.y - ddh);
        pv->uv2.set(p0.x + ddw, p0.y + ddh);
        pv->uv3.set(p0.x + ddw, p0.y - ddh);
        pv->uv4.set(p0.x - ddw, p0.y + ddh);
        pv->uv5.set(p0.x - ddw, p0.y, p0.y, p0.x + ddw);
        pv->uv6.set(p0.x, p0.y - ddh, p0.y + ddh, p0.x);
        pv++;
        pv->p.set(EPS, float(_h + EPS), EPS, 1.f);
        pv->uv0.set(p0.x, p1.y);
        pv->uv1.set(p0.x - ddw, p1.y - ddh);
        pv->uv2.set(p0.x + ddw, p1.y + ddh);
        pv->uv3.set(p0.x + ddw, p1.y - ddh);
        pv->uv4.set(p0.x - ddw, p1.y + ddh);
        pv->uv5.set(p0.x - ddw, p1.y, p1.y, p0.x + ddw);
        pv->uv6.set(p0.x, p1.y - ddh, p1.y + ddh, p0.x);
        pv++;
        pv->p.set(float(_w + EPS), EPS, EPS, 1.f);
        pv->uv0.set(p1.x, p0.y);
        pv->uv1.set(p1.x - ddw, p0.y - ddh);
        pv->uv2.set(p1.x + ddw, p0.y + ddh);
        pv->uv3.set(p1.x + ddw, p0.y - ddh);
        pv->uv4.set(p1.x - ddw, p0.y + ddh);
        pv->uv5.set(p1.x - ddw, p0.y, p0.y, p1.x + ddw);
        pv->uv6.set(p1.x, p0.y - ddh, p0.y + ddh, p1.x);
        pv++;
        pv->p.set(float(_w + EPS), float(_h + EPS), EPS, 1.f);
        pv->uv0.set(p1.x, p1.y);
        pv->uv1.set(p1.x - ddw, p1.y - ddh);
        pv->uv2.set(p1.x + ddw, p1.y + ddh);
        pv->uv3.set(p1.x + ddw, p1.y - ddh);
        pv->uv4.set(p1.x - ddw, p1.y + ddh);
        pv->uv5.set(p1.x - ddw, p1.y, p1.y, p1.x + ddw);
        pv->uv6.set(p1.x, p1.y - ddh, p1.y + ddh, p1.x);
        pv++;
        RImplementation.Vertex.Unlock(4, g_aa_AA->vb_stride);

        //	Set up variable
        Fvector2 vDofKernel;
        vDofKernel.set(0.5f / Device.dwWidth, 0.5f / Device.dwHeight);
        vDofKernel.mul(ps_r2_dof_kernel_size);

        // Draw COLOR
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        auto& series=copvr::suite::session;
        const int view=copvr_motion_view_index();
        const bool testPost=(series.mode&8)&&series.frame==Device.dwFrame&&view>=0&&view<2;
        const bool variant=testPost&&bDistort&&!RImplementation.o.msaa&&!ps_r2_ls_flags.test(R2FLAG_AA)&&
            copvrSuiteBindPost(s_combine->E[4]->passes[0]._get());
        if (tilePostProgram)
        {
            RCache.set_multiview_pass(tilePostPass, tilePostProgram, tilePostConstants._get());
            static bool reported = false;
            if (!reported)
            {
                Msg("* CoPVR tile post active: %ux%u eye=%d", Device.dwWidth, Device.dwHeight, view);
                reported = true;
            }
        }
        else if(!variant)
#endif
        if (!RImplementation.o.msaa)
        {
            if (ps_r2_ls_flags.test(R2FLAG_AA))
                RCache.set_Element(s_combine->E[bDistort ? 3 : 1]); // look at blender_combine.cpp
            else
                RCache.set_Element(s_combine->E[bDistort ? 4 : 2]); // look at blender_combine.cpp
        }
        else
        {
            if (ps_r2_ls_flags.test(R2FLAG_AA))
                RCache.set_Element(s_combine_msaa[0]->E[bDistort ? 3 : 1]); // look at blender_combine.cpp
            else
                RCache.set_Element(s_combine_msaa[0]->E[bDistort ? 4 : 2]); // look at blender_combine.cpp
        }
        const auto drawFinal=[&](){
        RCache.set_c("e_barrier", ps_r2_aa_barier.x, ps_r2_aa_barier.y, ps_r2_aa_barier.z, 0.f);
        RCache.set_c("e_weights", ps_r2_aa_weight.x, ps_r2_aa_weight.y, ps_r2_aa_weight.z, 0.f);
        RCache.set_c("e_kernel", ps_r2_aa_kernel, ps_r2_aa_kernel, ps_r2_aa_kernel, 0.f);
        // Spatial AA lives in the GLES final shader. Keep the legacy NAA
        // sampling available for matched performance captures.
        bool spatialAA=strstr(Core.Params,"-copvr")&&!strstr(Core.Params,"-copvr_no_post_aa");
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        if(copvr_temporal_source(copvr_motion_view_index(), Device.dwFrame, rt_Position->layered.storage(),
            rt_MSAADepth->layered.storage()))
            spatialAA=false;
#endif
        float skipBloom=0.f;
#ifdef XR_RENDER_GLES
        if(copvrBloomOff && !RImplementation.o.msaa)skipBloom=1.f;
#endif
        RCache.set_c("copvr_post_aa",spatialAA?1.f:0.f,skipBloom,0.f,0.f);
        static unsigned aaReported=0;
        const unsigned aaVariant=(ps_r2_ls_flags.test(R2FLAG_AA)?2u:0u)+(bDistort?1u:0u);
        if(std::getenv("COPVR_PROFILE_DIR")&&!(aaReported&(1u<<aaVariant)))
        {
            char aaDetail[160];
            std::snprintf(aaDetail,sizeof(aaDetail),"legacy_aa=%u;distort=%u;fxaa_requested=%u;fxaa_uniform_bound=%u",
                unsigned(ps_r2_ls_flags.test(R2FLAG_AA)),unsigned(bDistort),unsigned(spatialAA),
                unsigned(RCache.get_c("copvr_post_aa")!=nullptr));
            copvr::profileEvent("graphics","post_aa_pass",aaDetail);
            aaReported|=1u<<aaVariant;
        }
        RCache.set_c("m_current", m_current);
        RCache.set_c("m_previous", m_previous);
        RCache.set_c("m_blur", m_blur_scale.x, m_blur_scale.y, 0.f, 0.f);
        Fvector3 dof;
        g_pGamePersistent->GetCurrentDof(dof);
        RCache.set_c("dof_params", dof.x, dof.y, dof.z, ps_r2_dof_sky);
        //.		RCache.set_c				("dof_params",	ps_r2_dof.x, ps_r2_dof.y, ps_r2_dof.z, ps_r2_dof_sky);
        RCache.set_c("dof_kernel", vDofKernel.x, vDofKernel.y, ps_r2_dof_kernel_size, 0.f);

        RCache.set_Geometry(g_aa_AA);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
        };
        drawFinal();
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        if(testPost){
            bool ok=variant&&RCache.get_c("copvr_post_aa")!=nullptr;
            if(variant&&series.check){
                std::vector<unsigned char> candidate,reference;
                const bool first=suiteReadPost(candidate);
                // Original opaque fullscreen pass always replaces the diagnostic result.
                RCache.set_Constants(static_cast<R_constant_table*>(nullptr));
                RCache.set_Element(s_combine->E[4]);
                drawFinal();
                const bool second=suiteReadPost(reference);
                ok=ok&&first&&second&&candidate==reference;
            }
            if(series.check||copvr::profileDetailedFrame(Device.dwFrame)){
                char text[164];
                std::snprintf(text,sizeof text,"frame=%u block=%u eye=%d enabled=%u valid=%u readback=%u",
                    Device.dwFrame,series.block,view,unsigned(variant),unsigned(ok),unsigned(series.check&&variant));
                copvr::profileEvent("optimization","suite_post",text);
            }
            series.finalEye(unsigned(view),ok);
        }
#endif
    }
    RCache.set_Stencil(FALSE);

    //	if FP16-BLEND !not! supported - draw flares here, overwise they are already in the bloom target
    /* if (!RImplementation.o.fp16_blend)*/
    PIX_EVENT(LENS_FLARES);
    g_pGamePersistent->Environment().RenderFlares(); // lens-flares

    //	PP-if required
    if (PP_Complex)
    {
        PIX_EVENT(phase_pp);
        phase_pp();
    }

    //	Re-adapt luminance
    RCache.set_Stencil(FALSE);

    //*** exposure-pipeline-clear
    {
#if defined(XR_RENDER_GLES)
        // Only swap exposure ping-pong buffers when phase_luminance actually wrote rt_LUM_pool[1].
        const bool lumSwapped = !copvrVr || (!copvrQuest2 && copvr_motion_view_index() == 0 && copvrNeedHighRt);
        if (lumSwapped)
            std::swap(rt_LUM_pool[gpu_id * 2 + 0], rt_LUM_pool[gpu_id * 2 + 1]);
#else
        std::swap(rt_LUM_pool[gpu_id * 2 + 0], rt_LUM_pool[gpu_id * 2 + 1]);
#endif
        t_LUM_src->surface_set(GL_TEXTURE_2D, 0);
        t_LUM_dest->surface_set(GL_TEXTURE_2D, 0);
    }

#ifdef DEBUG
    RCache.set_CullMode(CULL_CCW);
    static xr_vector<Fplane> saved_dbg_planes;
    if (bDebug)
        saved_dbg_planes = dbg_planes;
    else
        dbg_planes = saved_dbg_planes;
    if (1) for (u32 it=0; it<dbg_planes.size(); it++)
	{
		Fplane&		P	=	dbg_planes[it];
		Fvector		zero	;
		zero.mul	(P.n,P.d);

		Fvector             L_dir,L_up=P.n,L_right;
		L_dir.set           (0,0,1);                if (_abs(L_up.dotproduct(L_dir))>.99f)  L_dir.set(1,0,0);
		L_right.crossproduct(L_up,L_dir);           L_right.normalize       ();
		L_dir.crossproduct  (L_right,L_up);         L_dir.normalize         ();

		Fvector				p0,p1,p2,p3;
		float				sz	= 100.f;
		p0.mad				(zero,L_right,sz).mad	(L_dir,sz);
		p1.mad				(zero,L_right,sz).mad	(L_dir,-sz);
		p2.mad				(zero,L_right,-sz).mad	(L_dir,-sz);
		p3.mad				(zero,L_right,-sz).mad	(L_dir,+sz);
		RCache.dbg_DrawTRI	(Fidentity,p0,p1,p2,0xffffffff);
		RCache.dbg_DrawTRI	(Fidentity,p2,p3,p0,0xffffffff);
	}

	static	xr_vector<dbg_line_t>	saved_dbg_lines;
	if (bDebug)		saved_dbg_lines	= dbg_lines;
	else			dbg_lines		= saved_dbg_lines;
	if (1) for (u32 it=0; it<dbg_lines.size(); it++)
	{
		RCache.dbg_DrawLINE		(Fidentity,dbg_lines[it].P0,dbg_lines[it].P1,dbg_lines[it].color);
	}
#endif

    // ********************* Debug
    /*
    if (0)		{
        u32		C					= color_rgba	(255,255,255,255);
        float	_w					= float(Device.dwWidth)/3;
        float	_h					= float(Device.dwHeight)/3;

        // draw light-spheres
#ifdef DEBUG
        if (0) for (u32 it=0; it<dbg_spheres.size(); it++)
        {
            Fsphere				S	= dbg_spheres[it].first;
            Fmatrix				M;
            u32				ccc		= dbg_spheres[it].second.get();
            M.scale					(S.R,S.R,S.R);
            M.translate_over		(S.P);
            RCache.dbg_DrawEllipse	(M,ccc);
            RCache.dbg_DrawAABB		(S.P,.05f,.05f,.05f,ccc);
        }
#endif
        // Draw quater-screen quad textured with our direct-shadow-map-image
        if (1)
        {
            u32							IX=0,IY=1;
            p0.set						(.5f/_w, .5f/_h);
            p1.set						((_w+.5f)/_w, (_h+.5f)/_h );

            // Fill vertex buffer
            FVF::TL* pv					= (FVF::TL*) RImplementation.Vertex.Lock	(4,g_combine->vb_stride,Offset);
            pv->set						((IX+0)*_w+EPS,	(IY+1)*_h+EPS,	EPS,	1.f, C, p0.x, p0.y);	pv++;
            pv->set						((IX+0)*_w+EPS,	(IY+0)*_h+EPS,	EPS,	1.f, C, p0.x, p1.y);	pv++;
            pv->set						((IX+1)*_w+EPS,	(IY+1)*_h+EPS,	EPS,	1.f, C, p1.x, p0.y);	pv++;
            pv->set						((IX+1)*_w+EPS,	(IY+0)*_h+EPS,	EPS,	1.f, C, p1.x, p1.y);	pv++;
            RImplementation.Vertex.Unlock		(4,g_combine->vb_stride);

            // Draw COLOR
            RCache.set_Shader			(s_combine_dbg_0);
            RCache.set_Geometry			(g_combine);
            RCache.Render				(D3DPT_TRIANGLELIST,Offset,0,4,0,2);
        }

        // Draw quater-screen quad textured with our accumulator
        if (0)
        {
            u32							IX=1,IY=1;
            p0.set						(.5f/_w, .5f/_h);
            p1.set						((_w+.5f)/_w, (_h+.5f)/_h );

            // Fill vertex buffer
            FVF::TL* pv					= (FVF::TL*) RImplementation.Vertex.Lock	(4,g_combine->vb_stride,Offset);
            pv->set						((IX+0)*_w+EPS,	(IY+1)*_h+EPS,	EPS,	1.f, C, p0.x, p0.y);	pv++;
            pv->set						((IX+0)*_w+EPS,	(IY+0)*_h+EPS,	EPS,	1.f, C, p0.x, p1.y);	pv++;
            pv->set						((IX+1)*_w+EPS,	(IY+1)*_h+EPS,	EPS,	1.f, C, p1.x, p0.y);	pv++;
            pv->set						((IX+1)*_w+EPS,	(IY+0)*_h+EPS,	EPS,	1.f, C, p1.x, p1.y);	pv++;
            RImplementation.Vertex.Unlock		(4,g_combine->vb_stride);

            // Draw COLOR
            RCache.set_Shader			(s_combine_dbg_1);
            RCache.set_Geometry			(g_combine);
            RCache.Render				(D3DPT_TRIANGLELIST,Offset,0,4,0,2);
        }
    }
    */
#ifdef DEBUG
    dbg_spheres.clear();
    dbg_lines.clear();
    dbg_planes.clear();
#endif
}

void CRenderTarget::phase_wallmarks()
{
    // Targets
    RCache.set_RT(0, 2);
    RCache.set_RT(0, 1);
    u_setrt(RCache, rt_Color, nullptr, nullptr, rt_MSAADepth);
    // Stencil	- draw only where stencil >= 0x1
    RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);
    RCache.set_CullMode(CULL_CCW);
    RCache.set_ColorWriteEnable(D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
}

void CRenderTarget::phase_combine_volumetric()
{
    PIX_EVENT(phase_combine_volumetric);
    u32 Offset = 0;

    //	TODO: DX11: Remove half pixel offset here
    u_setrt(RCache, rt_Generic_0_r, rt_Generic_1_r, nullptr, rt_MSAADepth);

    //	Sets limits to both render targets
    RCache.set_ColorWriteEnable(D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
    {
        // Fill VB
        float scale_X = float(Device.dwWidth) / float(TEX_jitter);
        float scale_Y = float(Device.dwHeight) / float(TEX_jitter);

        // Fill vertex buffer
        FVF::TL* pv = (FVF::TL*)RImplementation.Vertex.Lock(4, g_combine->vb_stride, Offset);
        pv->set(-1, 1, 0, 1, 0, 0, scale_Y);
        pv++;
        pv->set(-1, -1, 0, 0, 0, 0, 0);
        pv++;
        pv->set(1, 1, 1, 1, 0, scale_X, scale_Y);
        pv++;
        pv->set(1, -1, 1, 0, 0, scale_X, 0);
        pv++;
        RImplementation.Vertex.Unlock(4, g_combine->vb_stride);

        // Draw
        RCache.set_Element(s_combine_volumetric->E[0]);
        RCache.set_Geometry(g_combine);
        RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
    }
    RCache.set_ColorWriteEnable();
}
} // namespace xray::render::RENDER_NAMESPACE
