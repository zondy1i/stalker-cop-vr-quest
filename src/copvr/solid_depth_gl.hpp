#pragma once
#include "solid_depth_plan.hpp"
#include "gl_submit_api.hpp"
#include <atomic>
#include <cstddef>

namespace copvr::solid {
// Render thread publishes POD commands only. Private VAO/EBOs are touched
// exclusively on the context owner. Reset drains the queue before deletion.
struct Worker {
    GLuint vao{},ibo[slots]{};
    unsigned counts[slots]{};
    std::atomic<bool> failed{false};
    static void enable(GLenum cap,GLboolean on){if(on)glEnable(cap);else glDisable(cap);}
    void upload(const void* ptr){
        if(failed.load())return;
        unsigned head[2];std::memcpy(head,ptr,sizeof head);
        const auto i=head[0],n=head[1];
        if(i>=slots||!n||n>maxIndices||n%3){failed=true;return;}
        GLint old{};glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&old);
        if(!ibo[i])glGenBuffers(1,&ibo[i]);
        if(!ibo[i]){failed=true;return;}
        glBindBuffer(GL_COPY_WRITE_BUFFER,ibo[i]);
        glBufferData(GL_COPY_WRITE_BUFFER,n*sizeof(uint32_t),static_cast<const unsigned char*>(ptr)+offsetof(Upload,indices),GL_DYNAMIC_DRAW);
        glBindBuffer(GL_COPY_WRITE_BUFFER,GLuint(old));
        if(glGetError()!=GL_NO_ERROR){failed=true;return;}
        counts[i]=n;
    }
    void render(const Frame& f,GLuint program,GLint location,GLuint target){
        if(failed.load())return;
        GLint fb{};glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);
        if(!f.count||f.count>slots||!program||location<0||!target||GLuint(fb)!=target||
            glIsEnabled(GL_RASTERIZER_DISCARD)||glIsEnabled(GL_POLYGON_OFFSET_FILL)){
            failed=true;return;
        }
        for(unsigned i=0;i<f.count;++i)if(!ibo[i]||!counts[i]||counts[i]!=f.groups[i].count){failed=true;return;}
        if(!vao)glGenVertexArrays(1,&vao);
        if(!vao){failed=true;return;}
        GLint oldProgram{},oldArray{},oldVao{},oldCull{},oldFunc{};
        GLboolean color[4]{},write{};
        GLfloat factor{},units{};
        const auto depth=glIsEnabled(GL_DEPTH_TEST),stencil=glIsEnabled(GL_STENCIL_TEST),cull=glIsEnabled(GL_CULL_FACE);
        glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&oldArray);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVao);glGetIntegerv(GL_CULL_FACE_MODE,&oldCull);
        glGetIntegerv(GL_DEPTH_FUNC,&oldFunc);glGetBooleanv(GL_DEPTH_WRITEMASK,&write);
        glGetBooleanv(GL_COLOR_WRITEMASK,color);glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&factor);
        glGetFloatv(GL_POLYGON_OFFSET_UNITS,&units);
        if(glGetError()!=GL_NO_ERROR){failed=true;return;}
        glUseProgram(program);glUniformMatrix4fv(location,2,GL_FALSE,&f.wvp[0][0]);
        glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);glDisable(GL_STENCIL_TEST);
        glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
        // CCW in glStateUtils maps to GL_FRONT. Bias only away from the
        // viewer, so equality and coplanar ties stay with the original pass.
        glEnable(GL_CULL_FACE);glCullFace(GL_FRONT);
        glPolygonOffset(1.f,4.f);glEnable(GL_POLYGON_OFFSET_FILL);
        glBindVertexArray(vao);glEnableVertexAttribArray(0);
        if(glGetError()!=GL_NO_ERROR)failed=true;
        for(unsigned i=0;i<f.count&&!failed.load();++i){
            const auto& g=f.groups[i];
            glBindBuffer(GL_ARRAY_BUFFER,g.layout.vb);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,GLsizei(g.layout.stride),
                reinterpret_cast<const void*>(uintptr_t(g.layout.offset)));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo[i]);
            if(glGetError()!=GL_NO_ERROR){failed=true;break;}
            glDrawElements(GL_TRIANGLES,GLsizei(g.count),GL_UNSIGNED_INT,nullptr);
        }
        glBindVertexArray(GLuint(oldVao));glBindBuffer(GL_ARRAY_BUFFER,GLuint(oldArray));
        glUseProgram(GLuint(oldProgram));glDisable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(factor,units);
        glCullFace(GLenum(oldCull));enable(GL_CULL_FACE,cull);
        glDepthFunc(GLenum(oldFunc));glDepthMask(write);enable(GL_DEPTH_TEST,depth);
        enable(GL_STENCIL_TEST,stencil);glColorMask(color[0],color[1],color[2],color[3]);
        if(glGetError()!=GL_NO_ERROR)failed=true;
    }
    void release(){
        if(vao)copvr_gl_submit_delete_private_vertex_arrays(1,&vao);
        vao=0;
        for(unsigned i=0;i<slots;++i){
            if(ibo[i])copvr_gl_submit_delete_private_buffers(1,&ibo[i]);
            ibo[i]=0;counts[i]=0;
        }
    }
};
static_assert(offsetof(Upload,indices)==2*sizeof(unsigned));
inline Worker worker;
struct Command {Frame frame;GLuint program;GLint location;GLuint target;};
inline void update(const void* data){worker.upload(data);}
inline void draw(const void* data){
    Command cmd;std::memcpy(&cmd,data,sizeof cmd);
    worker.render(cmd.frame,cmd.program,cmd.location,cmd.target);
}
}
