#pragma once
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <exception>
#include <stdexcept>

extern "C" void copvr_gl_submit_invoke(void (*fn)(void*), void* data);

namespace copvr {
// The OpenXR host uses GLES directly, outside the renderer's GL dispatch.
// Wait for earlier draws before copying their texture and release the XR
// image on the same thread that owns the session's graphics context.
template<class Transfer>
void submitWristTransfer(EGLContext expected, Transfer&& transfer)
{
    struct Request
    {
        EGLContext context;
        Transfer& run;
        std::exception_ptr failure;
    } request{expected, transfer, {}};

    copvr_gl_submit_invoke(+[](void* data) {
        auto& work = *static_cast<Request*>(data);
        try {
            if (work.context == EGL_NO_CONTEXT || eglGetCurrentContext() != work.context)
                throw std::runtime_error("wrist transfer without the session EGL context");
            work.run();
            if (glGetError() != GL_NO_ERROR)
                throw std::runtime_error("GL error during wrist transfer");
        } catch (...) {
            // Never unwind through the command consumer or strand its waiter.
            work.failure = std::current_exception();
        }
    }, &request);
    if (request.failure)
        std::rethrow_exception(request.failure);
}
}

