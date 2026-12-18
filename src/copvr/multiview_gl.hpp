#pragma once

// Experimental path. The ordinary renderer does not allocate layered targets.
namespace copvr::multiview
{
using TextureView = void (GLAD_API_PTR *)(GLuint, GLenum, GLuint, GLenum, GLuint, GLuint, GLuint, GLuint);
using AttachViews = void (GLAD_API_PTR *)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);
inline TextureView textureView{};
inline AttachViews attachViews{};

inline bool extension(const char* wanted)
{
    GLint count{};
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; ++i)
        if (std::strcmp(reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i)), wanted) == 0)
            return true;
    return false;
}

inline bool requested()
{
    return std::strstr(Core.Params, "-copvr_joint_static") != nullptr;
}

inline bool available()
{
    if (!requested()) return false;
    if (!extension("GL_OVR_multiview2") || !extension("GL_OES_texture_view")) return false;
    // Keep calls on the renderer's dispatch table: an EGL submission worker
    // must not be bypassed by cached driver entry points.
    textureView = [](GLuint a,GLenum b,GLuint c,GLenum d,GLuint e,GLuint f,GLuint g,GLuint h){glTextureViewOES(a,b,c,d,e,f,g,h);};
    attachViews = [](GLenum a,GLenum b,GLuint c,GLint d,GLint e,GLsizei f){glFramebufferTextureMultiviewOVR(a,b,c,d,e,f);};
    if(!glTextureViewOES||!glFramebufferTextureMultiviewOVR){textureView=nullptr;attachViews=nullptr;}
    return textureView && attachViews;
}
}
