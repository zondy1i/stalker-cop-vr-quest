#pragma once
// Included inside the renderer namespace, with renderer types available.
#if defined(USE_DX11)
static ID3D11Texture2D* copvrUITexture{};
static ID3D11RenderTargetView* copvrUIRT{};
static ID3D11RenderTargetView* copvrSavedRT[4]{};
static ID3D11DepthStencilView* copvrSavedZB{};
static ref_rt copvrWristRT[2], copvrOpticsRT[2];
static bool copvrOpticsPassActive = false, copvrOpticsBinocular = false; static int copvrOpticsEye = 0;
static u32 copvrOpticsFrame[2] = {u32(-1), u32(-1)};
extern "C" __declspec(dllexport) int copvr_binocular_pass() { return copvrOpticsPassActive && copvrOpticsBinocular ? 1 : 0; }
extern "C" __declspec(dllexport) int copvr_optics_pass() { return copvrOpticsPassActive ? 1 : 0; }
extern "C" __declspec(dllexport) int copvr_optics_ready(int eye) { return eye >= 0 && eye < 2 && copvrOpticsRT[eye] && copvrOpticsFrame[eye] == Device.dwFrame; }
extern "C" __declspec(dllexport) void copvr_set_optics_pass(int active) {
    for (int eye = 0; eye < 2; ++eye) if (!copvrOpticsRT[eye]) copvrOpticsRT[eye].create(eye ? "$user$copvr_optics_right" : "$user$copvr_optics_left", Device.dwWidth, Device.dwHeight, D3DFMT_A8R8G8B8);
    const int eye = (active & 0xff) - 1;
    copvrOpticsPassActive = eye >= 0 && eye < 2; copvrOpticsBinocular = copvrOpticsPassActive && (active & 0x100) != 0;
    if (copvrOpticsPassActive) { copvrOpticsEye = eye; copvrOpticsFrame[eye] = u32(-1); }
}
extern "C" __declspec(dllexport) int copvr_copy_optics(void* texture) {
    if (!texture || !copvrOpticsPassActive) return 0;
    auto& target = copvrOpticsRT[copvrOpticsEye];
    auto source = static_cast<ID3D11Texture2D*>(texture);
    D3D11_TEXTURE2D_DESC a{}, b{}; source->GetDesc(&a); target->pSurface->GetDesc(&b);
    if (a.Width != b.Width || a.Height != b.Height || a.Format != b.Format || a.SampleDesc.Count != b.SampleDesc.Count) return 0;
    HW.get_context(CHW::IMM_CTX_ID)->CopyResource(target->pSurface, source);
    copvrOpticsFrame[copvrOpticsEye] = Device.dwFrame; return 1;
}
static ID3D11RenderTargetView* copvrWristSavedRT[4]{};
static ID3D11DepthStencilView* copvrWristSavedZB{};
static bool copvrOverlay{}, copvrUICleared{}; static int copvrEye{};
extern "C" __declspec(dllexport) int copvr_current_eye() { return copvrEye; }
extern "C" int copvr_motion_view_index() { return copvrOpticsPassActive ? 2 + copvrOpticsEye : copvrEye; }
extern "C" __declspec(dllexport) void copvr_set_ui(int enabled, int eye) {
    copvrOverlay = enabled != 0; copvrEye = eye; if (eye == 0) copvrUICleared = false;
}
extern "C" __declspec(dllexport) void copvr_release_ui() {
    for (int eye = 0; eye < 2; ++eye) { copvrOpticsRT[eye].destroy(); copvrOpticsFrame[eye] = u32(-1); } copvrOpticsPassActive = false;
    for (auto& rt : copvrWristRT) rt.destroy();
    if (copvrUIRT) copvrUIRT->Release(); if (copvrUITexture) copvrUITexture->Release();
    copvrUIRT = nullptr; copvrUITexture = nullptr; copvrOverlay = false;
}
extern "C" __declspec(dllexport) void* copvr_get_ui_texture() { return copvrUITexture; }
extern "C" __declspec(dllexport) int copvr_ui_begin() {
    if (!copvrOverlay) return 0;
    if (copvrEye != 0) return 2;
    if (!copvrUITexture) {
        D3D11_TEXTURE2D_DESC d{}; d.Width = Device.dwWidth; d.Height = Device.dwHeight;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
        CHK_DX(HW.pDevice->CreateTexture2D(&d, nullptr, &copvrUITexture));
        CHK_DX(HW.pDevice->CreateRenderTargetView(copvrUITexture, nullptr, &copvrUIRT));
    }
    for (u32 i = 0; i < 4; ++i) { copvrSavedRT[i] = RCache.get_RT(i); RCache.set_RT(i == 0 ? copvrUIRT : nullptr, i); }
    copvrSavedZB = RCache.get_ZB(); RCache.set_ZB(nullptr);
    if (!copvrUICleared) { const float clear[4] = {}; HW.get_context(CHW::IMM_CTX_ID)->ClearRenderTargetView(copvrUIRT, clear); copvrUICleared = true; }
    return 1;
}
extern "C" __declspec(dllexport) void copvr_ui_end() {
    for (u32 i = 0; i < 4; ++i) RCache.set_RT(copvrSavedRT[i], i);
    RCache.set_ZB(copvrSavedZB);
}
extern "C" __declspec(dllexport) int copvr_wrist_begin(int side) {
    if (side < 0 || side > 1) return 0;
    auto& rt = copvrWristRT[side];
    if (!rt) rt.create(side ? "$user$copvr_wrist1" : "$user$copvr_wrist0", Device.dwWidth, Device.dwHeight, D3DFMT_A8R8G8B8);
    for (int i = 0; i < 4; ++i) { copvrWristSavedRT[i] = RCache.get_RT(i); RCache.set_RT(i == 0 ? rt->pRT : nullptr, i); }
    copvrWristSavedZB = RCache.get_ZB(); RCache.set_ZB(nullptr);
    const float clear[4] = {}; HW.get_context(CHW::IMM_CTX_ID)->ClearRenderTargetView(rt->pRT, clear);
    return 1;
}
extern "C" __declspec(dllexport) void copvr_wrist_end() {
    for (int i = 0; i < 4; ++i) RCache.set_RT(copvrWristSavedRT[i], i);
    RCache.set_ZB(copvrWristSavedZB);
}
extern "C" __declspec(dllexport) int copvr_watch_upload_rgba(const uint8_t*, uint32_t, uint32_t, int) { return 0; }
#elif defined(USE_OGL)
static ref_rt copvrUIRT, copvrWristRT[2], copvrOpticsRT[2];
static ref_texture copvrWatchTex;
static GLuint copvrWatchGlTex = 0;
static u32 copvrWatchW = 0, copvrWatchH = 0;
static GLuint copvrSavedRT[4]{}, copvrSavedZB{};
static GLuint copvrWristSavedRT[4]{}, copvrWristSavedZB{};
static GLuint copvrCopyReadFbo{}, copvrCopyDrawFbo{};
static bool copvrOpticsPassActive = false, copvrOpticsBinocular = false; static int copvrOpticsEye = 0;
static u32 copvrOpticsFrame[2] = {u32(-1), u32(-1)};
static bool copvrOverlay{}, copvrUICleared{}; static int copvrEye{};
#ifdef XR_RENDER_GLES
#include "renderer_lens_buffers.hpp"
#endif
static int copvrOpticsMode[2]{};

extern "C" int copvr_binocular_pass() { return copvrOpticsPassActive && copvrOpticsBinocular ? 1 : 0; }
extern "C" int copvr_optics_pass() { return copvrOpticsPassActive ? 1 : 0; }
extern "C" int copvr_optics_ready(int eye) { return eye >= 0 && eye < 2 && copvrOpticsFrame[eye] == Device.dwFrame ? copvrOpticsMode[eye] : 0; }

extern "C" void copvr_set_optics_pass(int active) {
#ifdef XR_RENDER_GLES
    if(copvrBoundLens) {copvrBoundLens->restore();copvrBoundLens=nullptr;}
#endif
    for (int eye = 0; eye < 2; ++eye)
        if (!copvrOpticsRT[eye])
            copvrOpticsRT[eye].create(eye ? "$user$copvr_optics_right" : "$user$copvr_optics_left", Device.dwWidth, Device.dwHeight, D3DFMT_A8R8G8B8);
    const int eye = (active & 0xff) - 1;
    copvrOpticsPassActive = eye >= 0 && eye < 2;
    copvrOpticsBinocular = copvrOpticsPassActive && (active & 0x100) != 0;
    if (copvrOpticsPassActive) {
        copvrOpticsEye = eye; copvrOpticsFrame[eye] = u32(-1);
        copvrOpticsMode[eye]=1;
#ifdef XR_RENDER_GLES
        auto& pool=copvrLensPool[(active&COPVR_OPTICS_HIGH_BIT)?1:0];
        if(pool.prepare(active)) {
            pool.bind(eye);
            copvrBoundLens=&pool;
            copvrOpticsMode[eye]=pool.size==1024?3:2;
        }
#endif
    }
}

extern "C" int copvr_copy_optics(void* texture) {
    if (!texture || !copvrOpticsPassActive) return 0;
#ifdef XR_RENDER_GLES
    if(copvrBoundLens) {
        if(static_cast<GLuint>(reinterpret_cast<uintptr_t>(texture))!=copvrBoundLens->output[copvrOpticsEye]->pRT)
            return 0;
        copvrOpticsFrame[copvrOpticsEye]=Device.dwFrame;
        return 1;
    }
#endif
    auto& target = copvrOpticsRT[copvrOpticsEye];
    if (!target || !target->pRT) return 0;
    const GLuint srcTex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(texture));
    if (!copvrCopyReadFbo) glGenFramebuffers(1, &copvrCopyReadFbo);
    if (!copvrCopyDrawFbo) glGenFramebuffers(1, &copvrCopyDrawFbo);
    GLint prevRead = 0, prevDraw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, copvrCopyReadFbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, copvrCopyDrawFbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->pRT, 0);
    // Flip Y during blit: OpenGL ES rt_Base is bottom-up, while binocular/scope UV shaders sample top-down!
    glBlitFramebuffer(0, Device.dwHeight, Device.dwWidth, 0, 0, 0, Device.dwWidth, Device.dwHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevRead));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
    copvrOpticsFrame[copvrOpticsEye] = Device.dwFrame;
    return 1;
}

extern "C" int copvr_current_eye() { return copvrEye; }
extern "C" int copvr_motion_view_index() { return copvrOpticsPassActive ? 2 + copvrOpticsEye : copvrEye; }

extern "C" void copvr_set_ui(int enabled, int eye) {
    copvrOverlay = enabled != 0;
    copvrEye = eye;
    if (eye == 0) copvrUICleared = false;
}

extern "C" void copvr_release_sun_cache();
extern "C" void copvr_release_local_shadow_cache();
extern "C" void copvr_release_rain_cache();
extern "C" void copvr_release_ui() {
#ifdef XR_RENDER_GLES
    for(auto& pool:copvrLensPool) pool.release();
    copvrBoundLens=nullptr;
#endif
    copvr_release_sun_cache();
    copvr_release_local_shadow_cache();
    copvr_release_rain_cache();
    for (int eye = 0; eye < 2; ++eye) { copvrOpticsRT[eye].destroy(); copvrOpticsFrame[eye] = u32(-1); }
    copvrOpticsPassActive = false;
    for (auto& rt : copvrWristRT) rt.destroy();
    if (copvrWatchTex) {
        copvrWatchTex->surface_set(GL_TEXTURE_2D, 0);
        copvrWatchTex = nullptr;
    }
    if (copvrWatchGlTex) {
        glDeleteTextures(1, &copvrWatchGlTex);
        copvrWatchGlTex = 0;
    }
    copvrWatchW = copvrWatchH = 0;
    copvrUIRT.destroy();
    if (copvrCopyReadFbo) { glDeleteFramebuffers(1, &copvrCopyReadFbo); copvrCopyReadFbo = 0; }
    if (copvrCopyDrawFbo) { glDeleteFramebuffers(1, &copvrCopyDrawFbo); copvrCopyDrawFbo = 0; }
    copvrOverlay = false;
}

extern "C" void* copvr_get_ui_texture() {
    return copvrUIRT ? reinterpret_cast<void*>(static_cast<uintptr_t>(copvrUIRT->pRT)) : nullptr;
}

extern "C" int copvr_ui_begin() {
    if (!copvrOverlay) return 0;
    if (copvrEye != 0) return 2;
    if (!copvrUIRT) copvrUIRT.create("$user$copvr_ui_overlay", Device.dwWidth, Device.dwHeight, D3DFMT_A8R8G8B8);
    for (u32 i = 0; i < 4; ++i) { copvrSavedRT[i] = RCache.get_RT(i); RCache.set_RT(i == 0 ? copvrUIRT->pRT : 0, i); }
    copvrSavedZB = RCache.get_ZB(); RCache.set_ZB(0);
    if (!copvrUICleared) {
        RCache.ClearRT(copvrUIRT, {});
        copvrUICleared = true;
    }
    return 1;
}

extern "C" void copvr_ui_end() {
    for (u32 i = 0; i < 4; ++i) RCache.set_RT(copvrSavedRT[i], i);
    RCache.set_ZB(copvrSavedZB);
}

extern "C" int copvr_wrist_begin(int side) {
    if (side < 0 || side > 1) return 0;
    auto& rt = copvrWristRT[side];
    if (!rt) rt.create(side ? "$user$copvr_wrist1" : "$user$copvr_wrist0", Device.dwWidth, Device.dwHeight, D3DFMT_A8R8G8B8);
    for (int i = 0; i < 4; ++i) { copvrWristSavedRT[i] = RCache.get_RT(i); RCache.set_RT(i == 0 ? rt->pRT : 0, i); }
    copvrWristSavedZB = RCache.get_ZB(); RCache.set_ZB(0);
    RCache.ClearRT(rt, {});
    return 1;
}

extern "C" void copvr_wrist_end() {
    for (int i = 0; i < 4; ++i) RCache.set_RT(copvrWristSavedRT[i], i);
    RCache.set_ZB(copvrWristSavedZB);
}
extern "C" void* copvr_get_wrist_texture(int side) {
    return (side >= 0 && side < 2 && copvrWristRT[side])
        ? reinterpret_cast<void*>(static_cast<uintptr_t>(copvrWristRT[side]->pRT))
        : nullptr;
}

// Upload 512x512 Casio watch OLED RGBA8 canvas into a mipmapped GL_TEXTURE_2D bound as "$user$copvr_watch_oled"
// so the watch display renders directly inside the 3D scene with full per-pixel hardware Z-buffer depth testing!
#if defined(XR_PLATFORM_ANDROID)
extern "C" unsigned copvr_gl_submit_watch_sync(unsigned, unsigned, unsigned, const void*);
#endif
extern "C" int copvr_watch_upload_rgba(const uint8_t* rgba, uint32_t w, uint32_t h, int dirty) {
    if (!rgba || !w || !h) return 0;
    const bool needCreate = (!copvrWatchGlTex || !copvrWatchTex || copvrWatchW != w || copvrWatchH != h);
    if (!needCreate && !dirty) return 1;

#if defined(XR_PLATFORM_ANDROID)
    // Keep resource management on the producer. The GL owner preserves
    // unpack/PBO state in one synchronous packet, even on first creation.
    if (needCreate) {
        if (copvrWatchTex) copvrWatchTex->surface_set(GL_TEXTURE_2D, 0);
        if (copvrWatchGlTex) glDeleteTextures(1, &copvrWatchGlTex);
        copvrWatchGlTex = 0;
    }
    const auto texture = copvr_gl_submit_watch_sync(copvrWatchGlTex, w, h, rgba);
    if (!texture) return 0;
    if (needCreate) {
        copvrWatchGlTex = texture;
        copvrWatchW = w;
        copvrWatchH = h;
        copvrWatchTex = RImplementation.Resources->_CreateTexture("$user$copvr_watch_oled");
        copvrWatchTex->surface_set(GL_TEXTURE_2D, copvrWatchGlTex);
        copvrWatchTex->size_set(w, h);
    }
    return 1;
#else
    GLint prevActive = GL_TEXTURE0, prevBind = 0, prevUnpack = 4;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBind);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);

    if (needCreate) {
        if (copvrWatchTex) {
            copvrWatchTex->surface_set(GL_TEXTURE_2D, 0);
        }
        if (copvrWatchGlTex) {
            glDeleteTextures(1, &copvrWatchGlTex);
            copvrWatchGlTex = 0;
        }
        glGenTextures(1, &copvrWatchGlTex);
        glBindTexture(GL_TEXTURE_2D, copvrWatchGlTex);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, GLsizei(w), GLsizei(h));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        copvrWatchW = w;
        copvrWatchH = h;
        copvrWatchTex = RImplementation.Resources->_CreateTexture("$user$copvr_watch_oled");
        copvrWatchTex->surface_set(GL_TEXTURE_2D, copvrWatchGlTex);
        copvrWatchTex->size_set(w, h);
    } else {
        glBindTexture(GL_TEXTURE_2D, copvrWatchGlTex);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);
    glBindTexture(GL_TEXTURE_2D, GLuint(prevBind));
    glActiveTexture(GLenum(prevActive));
    return 1;
#endif
}
#if defined(XR_PLATFORM_ANDROID)
// Generic callers above can free or change their source immediately.
// Only the game's persistent canvas is protected by copvr_watch_begin_write.
extern "C" int copvr_gl_submit_watch_rgba(unsigned, unsigned, unsigned, const void*);
extern "C" int copvr_watch_upload_static_rgba(const uint8_t* rgba, uint32_t w, uint32_t h, int dirty) {
    if (dirty && copvrWatchGlTex && copvrWatchTex && copvrWatchW == w && copvrWatchH == h &&
        copvr_gl_submit_watch_rgba(copvrWatchGlTex, w, h, rgba))
        return 1;
    return copvr_watch_upload_rgba(rgba, w, h, dirty);
}
#endif
#endif
