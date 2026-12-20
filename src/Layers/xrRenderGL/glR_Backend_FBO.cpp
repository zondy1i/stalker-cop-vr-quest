#include "stdafx.h"
#pragma hdrstop

#include "glR_Backend_Runtime.h"

#ifdef XR_RENDER_GLES

namespace xray::render::RENDER_NAMESPACE
{
namespace
{
// One pre-built framebuffer per distinct (rt0, rt1, rt2, zb) combination.
//
// OpenXRay keeps a single shared framebuffer (HW.pFB) and re-attaches textures
// on every target change: 25-40 times per eye, each one followed by
// glCheckFramebufferStatus and glDrawBuffers. On Adreno's TBDR driver a
// glFramebufferTexture2D on a bound FBO throws away that FBO's binning state,
// so the next draw has to rebuild it. A frame only uses ~12 combinations and
// they all recur, so each gets a permanent FBO and binding becomes a single
// glBindFramebuffer.
//
// The pool is keyed by GL texture names. A name is only reused after its
// texture is destroyed, so the pool MUST be flushed before any render target
// is destroyed: CRT::destroy() (the single place that deletes an RT texture)
// and CHW::DestroyDevice()/Reset() call CBackend::ResetFBOCache().
struct CachedFBO
{
    GLuint rt[3]{};
    GLuint zb{};
    GLuint fb{}; // 0 marks a combination known NOT to be framebuffer-complete
    bool used = false;
};

// 64 is far above the per-frame working set; the excess is headroom for
// configs (MSAA on/off, ssao, volumetric light) that add combinations.
constexpr size_t MaxCachedFBOs = 64;
CachedFBO g_pool[MaxCachedFBOs];
size_t g_poolUsed = 0; // entries [0, g_poolUsed) are live

// Telemetry for the "CoPVR PERF" line; deltas since the last read.
u32 g_statHits = 0;     // served by a pooled framebuffer
u32 g_statCreated = 0;  // pooled framebuffers built
u32 g_statRejected = 0; // combinations that were not framebuffer-complete
u32 g_statOverflow = 0; // combinations turned away because the pool was full

// Builds the framebuffer for one combination. Draw buffers are selected here,
// once, so the recurring path never calls glDrawBuffers. Returns 0 if the
// combination is not framebuffer-complete.
GLuint CreateCachedFBO(const GLuint (&rt)[3], GLuint zb)
{
    GLuint fb = 0;
    CHK_GL(glGenFramebuffers(1, &fb));
    if (!fb)
        return 0;

    // Preserve independent read/draw bindings used by the optics blit path.
    GLint prevRead = 0;
    GLint prevDraw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);

    CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, fb));
    for (size_t i = 0; i < 3; ++i)
        CHK_GL(glFramebufferTexture2D(GL_FRAMEBUFFER, GLenum(GL_COLOR_ATTACHMENT0 + i), GL_TEXTURE_2D, rt[i], 0));
    CHK_GL(glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, zb, 0));

    const GLenum buffers[3] = {
        rt[0] ? GLenum(GL_COLOR_ATTACHMENT0) : GLenum(GL_NONE),
        rt[1] ? GLenum(GL_COLOR_ATTACHMENT1) : GLenum(GL_NONE),
        rt[2] ? GLenum(GL_COLOR_ATTACHMENT2) : GLenum(GL_NONE),
    };
    CHK_GL(glDrawBuffers(3, buffers));

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    CHK_GL(glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevRead)));
    CHK_GL(glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw)));

    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        CHK_GL(glDeleteFramebuffers(1, &fb));
        return 0;
    }
    return fb;
}
} // namespace

void CBackend::ResetFBOCache()
{
    if (g_poolUsed == 0 && pCachedFBO == 0)
        return;

    // Reset has no CBackend instance to update its private shadow state. Bind
    // the shared framebuffer explicitly and clear the context-wide cached name;
    // the next set_FB(HW.pFB) will refresh each instance's pFB shadow value.
    CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, HW.pFB));
    pCachedFBO = 0;

    for (size_t i = 0; i < g_poolUsed; ++i)
    {
        if (g_pool[i].fb)
            CHK_GL(glDeleteFramebuffers(1, &g_pool[i].fb));
        g_pool[i] = CachedFBO{};
    }
    g_poolUsed = 0;
}

void CBackend::GetFBOCacheStats(u32& hits, u32& created, u32& rejected, u32& overflow)
{
    hits = g_statHits;
    created = g_statCreated;
    rejected = g_statRejected;
    overflow = g_statOverflow;
    g_statHits = g_statCreated = g_statRejected = g_statOverflow = 0;
}

// Returns the bound pooled framebuffer to the shared HW.pFB and gives HW.pFB
// the same attachments the pooled one had, taken from the pool's own record.
// Every helper that mutates attachments of the bound FBO in place (set_RT,
// set_ZB, ClearRT, ClearZB, Clear*RTRect) calls this first, so none of them can
// ever corrupt a pooled framebuffer. Runs only on a cached -> legacy
// transition, never on the steady-state path.
//
// pCachedFBO is static (one GL context shared by all CBackend instances), so
// the calling instance may be a different one than the one that bound the
// pooled FBO. Its shadow state is therefore resynced here from the pool record
// instead of being trusted.
void CBackend::LeaveCachedFBO()
{
    const GLuint fb = pCachedFBO;
    pCachedFBO = 0;
    if (!fb)
        return;

    CachedFBO entry{}; // zero-initialized: a vanished record rebinds nothing
    for (size_t i = 0; i < g_poolUsed; ++i)
    {
        if (g_pool[i].fb == fb)
        {
            entry = g_pool[i];
            break;
        }
    }

    pFB = HW.pFB;
    CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, HW.pFB));

    // The pooled FBO has exactly these four attachments (color 3 is never set).
    pRT[0] = entry.rt[0];
    pRT[1] = entry.rt[1];
    pRT[2] = entry.rt[2];
    pRT[3] = 0;
    pZB = entry.zb;
    CHK_GL(glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, pZB, 0));
    for (u32 i = 0; i < 4; ++i)
        CHK_GL(glFramebufferTexture2D(GL_FRAMEBUFFER, GLenum(GL_COLOR_ATTACHMENT0 + i), GL_TEXTURE_2D, pRT[i], 0));

    // Same draw-buffer selection the pooled FBO was built with, so HW.pFB is a
    // drop-in replacement for it.
    const GLenum buffers[3] = {
        entry.rt[0] ? GLenum(GL_COLOR_ATTACHMENT0) : GLenum(GL_NONE),
        entry.rt[1] ? GLenum(GL_COLOR_ATTACHMENT1) : GLenum(GL_NONE),
        entry.rt[2] ? GLenum(GL_COLOR_ATTACHMENT2) : GLenum(GL_NONE),
    };
    CHK_GL(glDrawBuffers(3, buffers));
}

// Only the producer's per-eye forward target selection requests a forced bind.
thread_local bool copvrRebindForward{};
void CBackend::set_targets(GLuint rt0, GLuint rt1, GLuint rt2, GLuint zb)
{
    const GLuint rt[3] = {rt0, rt1, rt2};
    const bool reset = copvrRebindForward;
    if (reset)
    {
        // Forget the GLES state shadow, without clearing the scene or changing
        // material-specific depth/blend rules. The next Apply reissues them.
        stencil_enable = stencil_func = stencil_ref = stencil_mask = stencil_writemask = u32(-1);
        stencil_fail = stencil_pass = stencil_zfail = u32(-1);
        colorwrite_mask = cull_mode = z_enable = z_func = depth_write_mask = u32(-1);
        blend_enable = blend_src = blend_dst = blend_src_alpha = blend_dst_alpha = u32(-1);
        blend_op = blend_op_alpha = u32(-1);
    }

    // Hot path: the combination is pooled (hit) or known-bad (negative entry).
    CachedFBO* cached = nullptr;
    for (size_t i = 0; i < g_poolUsed; ++i)
    {
        auto& e = g_pool[i];
        if (e.zb == zb && e.rt[0] == rt0 && e.rt[1] == rt1 && e.rt[2] == rt2)
        {
            cached = &e;
            break;
        }
    }

    if (cached && cached->fb)
    {
        if (reset || pFB != cached->fb || pCachedFBO != cached->fb)
        {
            ++g_statHits;
            CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, cached->fb));
            pFB = cached->fb;
            pCachedFBO = cached->fb;
        }
        pRT[0] = rt0;
        pRT[1] = rt1;
        pRT[2] = rt2;
        pRT[3] = 0;
        pZB = zb;
        return;
    }

    if (!cached && g_poolUsed < MaxCachedFBOs)
    {
        const GLuint fb = CreateCachedFBO(rt, zb);
        // Store successes and failures alike. An incomplete combination must
        // not repeat glGen/attach/check/delete on every call.
        cached = &g_pool[g_poolUsed++];
        *cached = CachedFBO{{rt0, rt1, rt2}, zb, fb, true};
        if (fb)
        {
            ++g_statCreated;
            CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, fb));
            pFB = fb;
            pCachedFBO = fb;
            pRT[0] = rt0;
            pRT[1] = rt1;
            pRT[2] = rt2;
            pRT[3] = 0;
            pZB = zb;
            return;
        }
        ++g_statRejected;
    }
    else if (!cached)
    {
        ++g_statOverflow;
    }

    // Known-incomplete or pool full: HW.pFB with explicit attachments, exactly
    // as before this cache existed.
    if (pCachedFBO)
        LeaveCachedFBO();
    if (reset)
    {
        // Shared fallback may also be out of sync. Reattach without clearing.
        CHK_GL(glBindFramebuffer(GL_FRAMEBUFFER, HW.pFB));
        pFB = HW.pFB;
        pRT[0] = pRT[1] = pRT[2] = pZB = GLuint(-1);
    }
    set_FB(HW.pFB);
    set_RT(rt0, 0);
    set_RT(rt1, 1);
    set_RT(rt2, 2);
    set_ZB(zb);
}
} // namespace xray::render::RENDER_NAMESPACE

#endif // XR_RENDER_GLES
