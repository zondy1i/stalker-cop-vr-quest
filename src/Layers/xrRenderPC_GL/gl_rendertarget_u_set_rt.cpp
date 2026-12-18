#include "stdafx.h"

namespace xray::render::RENDER_NAMESPACE
{
// On GLES every overload ends in CBackend::set_targets(): one glBindFramebuffer
// of a framebuffer pre-built for that exact attachment set. The old path
// (set_FB + 4x set_RT/set_ZB + glCheckFramebufferStatus + glDrawBuffers per
// call) is kept verbatim for desktop GL, where the pool is not compiled in.
//
// Size validation is unchanged: it is what catches mismatched render targets.

void CRenderTarget::u_setrt(CBackend& cmd_list, const ref_rt& _1, const ref_rt& _2, const ref_rt& _3, const ref_rt& _zb)
{
    dwWidth[cmd_list.context_id] = 0;
    dwHeight[cmd_list.context_id] = 0;

    GLenum buffers[3] = {GL_NONE, GL_NONE, GL_NONE};

    const GLuint rt0 = _1 ? _1->pRT : 0;
    const GLuint rt1 = _2 ? _2->pRT : 0;
    const GLuint rt2 = _3 ? _3->pRT : 0;
    const GLuint zb = _zb ? _zb->pZRT : 0;

    if (_1)
    {
        dwWidth[cmd_list.context_id]  = _1->dwWidth;
        dwHeight[cmd_list.context_id] = _1->dwHeight;
        buffers[0] = GL_COLOR_ATTACHMENT0;
    }

    if (_2)
    {
        if (dwWidth[cmd_list.context_id] && dwHeight[cmd_list.context_id])
        {
            VERIFY(_2->dwWidth  == dwWidth[cmd_list.context_id]);
            VERIFY(_2->dwHeight == dwHeight[cmd_list.context_id]);
        }
        else
        {
            dwWidth[cmd_list.context_id]  = _2->dwWidth;
            dwHeight[cmd_list.context_id] = _2->dwHeight;
        }
        buffers[1] = GL_COLOR_ATTACHMENT1;
    }

    if (_3)
    {
        if (dwWidth[cmd_list.context_id] && dwHeight[cmd_list.context_id])
        {
            VERIFY(_3->dwWidth  == dwWidth[cmd_list.context_id]);
            VERIFY(_3->dwHeight == dwHeight[cmd_list.context_id]);
        }
        else
        {
            dwWidth[cmd_list.context_id]  = _3->dwWidth;
            dwHeight[cmd_list.context_id] = _3->dwHeight;
        }
        buffers[2] = GL_COLOR_ATTACHMENT2;
    }

    if (_zb)
    {
        if (dwWidth[cmd_list.context_id] && dwHeight[cmd_list.context_id])
        {
            VERIFY(_zb->dwWidth  == dwWidth[cmd_list.context_id]);
            VERIFY(_zb->dwHeight == dwHeight[cmd_list.context_id]);
        }
        else
        {
            dwWidth[cmd_list.context_id]  = _zb->dwWidth;
            dwHeight[cmd_list.context_id] = _zb->dwHeight;
        }
    }

    VERIFY(dwWidth  != 0);
    VERIFY(dwHeight != 0);

#ifdef XR_RENDER_GLES
    cmd_list.set_targets(rt0, rt1, rt2, zb);
#else
    cmd_list.set_FB(HW.pFB);

    cmd_list.set_RT(rt0, 0);
    cmd_list.set_RT(rt1, 1);
    cmd_list.set_RT(rt2, 2);
    cmd_list.set_ZB(zb);

    [[maybe_unused]] GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    VERIFY(status == GL_FRAMEBUFFER_COMPLETE);
    CHK_GL(glDrawBuffers(3, buffers));
#endif
}

void CRenderTarget::u_setrt(CBackend& cmd_list, const ref_rt& _1, const ref_rt& _2, const ref_rt& _zb)
{
    u_setrt(cmd_list, _1, _2, ref_rt{}, _zb);
}

void CRenderTarget::u_setrt(CBackend& cmd_list, u32 W, u32 H, GLuint _1, GLuint _2, GLuint _3, GLuint zb)
{
    VERIFY(W != 0);
    VERIFY(H != 0);

    dwWidth[cmd_list.context_id]  = W;
    dwHeight[cmd_list.context_id] = H;

#ifndef XR_RENDER_GLES
    const GLenum buffers[3] = {
        (GLenum)(_1 ? GL_COLOR_ATTACHMENT0 : GL_NONE),
        (GLenum)(_2 ? GL_COLOR_ATTACHMENT1 : GL_NONE),
        (GLenum)(_3 ? GL_COLOR_ATTACHMENT2 : GL_NONE)
    };
#endif
#ifdef XR_RENDER_GLES
    cmd_list.set_targets(_1, _2, _3, zb);
#else
    cmd_list.set_FB(HW.pFB);

    cmd_list.set_RT(_1, 0);
    cmd_list.set_RT(_2, 1);
    cmd_list.set_RT(_3, 2);
    cmd_list.set_ZB(zb);

    [[maybe_unused]] GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    VERIFY(status == GL_FRAMEBUFFER_COMPLETE);
    CHK_GL(glDrawBuffers(3, buffers));
#endif
}
} // namespace xray::render::RENDER_NAMESPACE
