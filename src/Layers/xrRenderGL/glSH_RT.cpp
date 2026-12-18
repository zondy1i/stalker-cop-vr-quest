#include "stdafx.h"
#pragma hdrstop

#include "../xrRender/ResourceManager.h"
#include "glTextureUtils.h"
#ifdef XR_RENDER_GLES
#include "copvr/stereo_target_views.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
CRT::~CRT()
{
    destroy();

    // release external reference
    RImplementation.Resources->_DeleteRT(this);
}

void CRT::set_slice_read(int slice) {
#ifdef XR_RENDER_GLES
    if(!layered.storage())return;
    if(slice<0||!layered.read(unsigned(slice)))FATAL("Invalid layered render target read slice");
    pTexture->surface_set(GL_TEXTURE_2D,layered.readView());
    pTexture->curr_slice=slice;
#endif
}
void CRT::set_slice_write(u32 context_id, int slice) {
#ifdef XR_RENDER_GLES
    if(!layered.storage())return;
    if(slice<0||!layered.write(unsigned(slice)))FATAL("Invalid layered render target write slice");
    pRT=pZRT=layered.writeView();
#endif
}

void CRT::create(LPCSTR Name, u32 w, u32 h, D3DFORMAT f, u32 SampleCount /*= 1*/, u32 slices_num /*=1*/, Flags32 flags /*= {}*/)
{
    if (pRT) return;

    R_ASSERT(Name && Name[0] && w && h);
    _order = CPU::QPC(); //Device.GetTimerGlobal()->GetElapsed_clk();

    //HRESULT		_hr;

    dwWidth = w;
    dwHeight = h;
    fmt = f;
    sampleCount = SampleCount;
    n_slices=slices_num;
#ifdef XR_RENDER_GLES
    create_flags=flags.flags;
    const bool stereo=copvr::stereotarget::automatic(Name);
    if(stereo)n_slices=2;
    if(n_slices>1){
        if(SampleCount!=1)FATAL("Layered GL render targets require single-sample storage");
        const texture_upload_unit uploadUnit(GL_TEXTURE_2D_ARRAY);
        if(!layered.create(w,h,glTextureUtils::ConvertTextureFormat(fmt),n_slices,copvr::stereotarget::viewFunction()))
            FATAL("Cannot create layered render target and texture views");
        target=GL_TEXTURE_2D;pRT=pZRT=layered.writeView();
        pTexture=RImplementation.Resources->_CreateTexture(Name);pTexture->surface_set(target,layered.readView());pTexture->size_set(w,h);
        pTexture->curr_slice=0;pTexture->last_slice=-1;
        if(stereo)copvr::stereotarget::targets.push_back(this);
        Msg("* CoPVR layered target: %s %ux%u layers=%u storage=%u view0=%u view1=%u stereo=%u",Name,w,h,n_slices,layered.storage(),layered.view(0),layered.view(1),unsigned(stereo));
        return;
    }
#endif

    // Get caps
    GLint max_width, max_height;
#if defined(XR_PLATFORM_APPLE) || defined(XR_RENDER_GLES) // GLES 3.0 has no GL_MAX_FRAMEBUFFER_WIDTH either
    // https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/OpenGL-MacProgGuide/opengl_offscreen/opengl_offscreen.html
    CHK_GL(glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_width));
    max_height = max_width;
 #else
    CHK_GL(glGetIntegerv(GL_MAX_FRAMEBUFFER_WIDTH, &max_width));
    CHK_GL(glGetIntegerv(GL_MAX_FRAMEBUFFER_HEIGHT, &max_height));
 #endif

    // Check width-and-height of render target surface
    // XXX: While seemingly silly, assert w/h are positive?
    if (w > u32(max_width)) return;
    if (h > u32(max_height)) return;

    RImplementation.Resources->Evict();

    target = (SampleCount > 1) ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
    const texture_upload_unit uploadUnit(target);
    glGenTextures(1, &pRT);
    CHK_GL(glBindTexture(target, pRT));
    if (SampleCount > 1)
        CHK_GL(glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, SampleCount, glTextureUtils::ConvertTextureFormat(fmt), w,
        h, GL_FALSE));
    else
        CHK_GL(glTexStorage2D(GL_TEXTURE_2D, 1, glTextureUtils::ConvertTextureFormat(fmt), w, h));

    pTexture = RImplementation.Resources->_CreateTexture(Name);
    pTexture->surface_set(target, pRT);
    pTexture->size_set(w, h);

    // OpenGL doesn't differentiate between color and depth targets
    pZRT = pRT;
}

void CRT::destroy()
{
#ifdef XR_RENDER_GLES
    // Pooled framebuffers reference GL texture names. Flush them while this
    // texture still exists so no entry can outlive it and alias a recycled name.
    CBackend::ResetFBOCache();
    copvr::stereotarget::remove(this);
#endif
    if (pTexture._get())
    {
        pTexture->surface_set(target, 0);
        pTexture = nullptr;
    }
#ifdef XR_RENDER_GLES
    if(layered.storage())layered.reset();else
#endif
        CHK_GL(glDeleteTextures(1, &pRT));
    pRT=pZRT=0;
}

void CRT::reset_begin()
{
    destroy();
}

void CRT::reset_end()
{
#ifdef XR_RENDER_GLES
    create(cName.c_str(), dwWidth, dwHeight, fmt, sampleCount, n_slices, { create_flags });
#else
    create(cName.c_str(), dwWidth, dwHeight, fmt, sampleCount, n_slices, { dwFlags });
#endif
}

void CRT::resolve_into(CRT& destination) const
{
    glReadBuffer(GL_COLOR_ATTACHMENT0);
#ifndef XR_RENDER_GLES // glDrawBuffers below covers it; glDrawBuffer does not exist in GLES
    glDrawBuffer(GL_COLOR_ATTACHMENT1);
#endif

    constexpr GLenum buffers[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    RCache.set_RT(pRT, 0);
    RCache.set_RT(destination.pRT, 1);

#ifdef XR_RENDER_GLES
    VERIFY(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
#else
    [[maybe_unused]] GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    VERIFY(status == GL_FRAMEBUFFER_COMPLETE);
#endif
    CHK_GL(glDrawBuffers(std::size(buffers), buffers));

    CHK_GL(glBlitFramebuffer(0, 0, dwWidth, dwHeight, 0, 0, destination.dwWidth, destination.dwHeight,
        GL_COLOR_BUFFER_BIT, GL_NEAREST));
}

#ifdef XR_RENDER_GLES
void CRT::copy_into(CRT& destination) const
{
    RCache.set_RT(pRT, 0);
    RCache.set_RT(0, 1);
    RCache.set_RT(0, 2);
    CHK_GL(glReadBuffer(GL_COLOR_ATTACHMENT0));

    const texture_upload_unit uploadUnit(GL_TEXTURE_2D);
    CHK_GL(glBindTexture(GL_TEXTURE_2D, destination.pRT));
    CHK_GL(glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, dwWidth, dwHeight));
}
#endif

void resptrcode_crt::create(LPCSTR Name, u32 w, u32 h, D3DFORMAT f, u32 SampleCount /*= 1*/, u32 slices_num /*=1*/, Flags32 flags /*= {}*/)
{
    _set(RImplementation.Resources->_CreateRT(Name, w, h, f, SampleCount, slices_num, flags));
}
} // namespace xray::render::RENDER_NAMESPACE

#ifdef XR_RENDER_GLES
extern "C" void copvr_texture_copy_source(unsigned view,unsigned* name,unsigned* target,unsigned* layer)
{
    const auto source=copvr::layerview::copySource(view);*name=source.name;*target=source.target;*layer=source.layer;
    if(source.target==GL_TEXTURE_2D_ARRAY&&Device.dwFrame%120==0&&std::strstr(Core.Params,"-copvr_stereo_views_validate"))
        Msg("* CoPVR stereo output source: frame=%u view=%u storage=%u layer=%u",Device.dwFrame,view,source.name,source.layer);
}

void copvr::stereotarget::validateEngineTargets()
{
    using namespace engine;
    const auto require=[](bool pass){if(!pass)FATAL("Layered render target engine self-test failed");};
    require(viewFunction()!=nullptr);require(glGetError()==GL_NO_ERROR);
    unsigned tests=0;
    GLint savedViewport[4]{};glGetIntegerv(GL_VIEWPORT,savedViewport);const auto scissor=glIsEnabled(GL_SCISSOR_TEST);glDisable(GL_SCISSOR_TEST);
    {
        ref_rt color,depth;
        color.create("$user$copvr_layer_test_color",8,8,D3DFMT_A8R8G8B8,1,2,{CRT::CreateSurface});
        depth.create("$user$copvr_layer_test_depth",8,8,D3DFMT_D24S8,1,2,{});
        require(color->n_slices==2&&depth->n_slices==2&&color->create_flags==CRT::CreateSurface);
        ref_texture alias;alias=RImplementation.Resources->_CreateTexture("$user$copvr_layer_test_alias");
        alias->surface_set(GL_TEXTURE_2D,color->pRT);
        const auto borrowed=color->pRT;alias->Unload();require(glIsTexture(borrowed));alias->surface_set(GL_TEXTURE_2D,color->pRT);
        for(unsigned cycle=0;cycle<2;++cycle){
            for(unsigned eye=0;eye<2;++eye){
                color->set_slice_write(0,eye);depth->set_slice_write(0,eye);
                RCache.set_targets(color->pRT,0,0,depth->pZRT);glViewport(0,0,8,8);
                RCache.ClearRT(color->pRT,Fcolor{}.set(float(eye),float(!eye),0,1));
                RCache.ClearZB(depth->pZRT,eye?.75f:.25f,eye?23:9);require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
            }
            for(unsigned eye=0;eye<2;++eye){
                color->set_slice_write(0,eye);depth->set_slice_write(0,eye);color->set_slice_read(eye);
                RCache.set_targets(color->pRT,0,0,depth->pZRT);
                unsigned char pixels[8*8*4]{};glReadPixels(0,0,8,8,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
                for(unsigned i=0;i<64;++i)require(pixels[i*4]==(eye?255:0)&&pixels[i*4+1]==(eye?0:255)&&pixels[i*4+2]==0&&pixels[i*4+3]==255);
                require(alias->surface_get()==color->layered.readView());
                GLint attached{};glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&attached);require(GLuint(attached)==depth->pZRT);++tests;
            }
            color->reset_begin();depth->reset_begin();require(color->pRT==0&&depth->pZRT==0&&alias->surface_get()==0);
            color->reset_end();depth->reset_end();require(color->n_slices==2&&depth->n_slices==2&&color->create_flags==CRT::CreateSurface);
            color->set_slice_read(1);require(alias->surface_get()==color->layered.readView());++tests;
        }
        alias->surface_set(GL_TEXTURE_2D,0);
        require(glGetError()==GL_NO_ERROR);
    }
    glViewport(savedViewport[0],savedViewport[1],savedViewport[2],savedViewport[3]);if(scissor)glEnable(GL_SCISSOR_TEST);
    RCache.Invalidate();RCache.set_FB(HW.pFB);
    Msg("* CoPVR stereo target engine self-test PASS: tests=%u color_layers=2 depth_layers=2 reset_cycles=2 flags_preserved=1 aliases_preserved=1 errors=0",tests);
}
#endif
