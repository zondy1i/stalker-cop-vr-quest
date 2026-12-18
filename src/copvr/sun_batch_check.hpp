#pragma once
#include "sun_batch.hpp"
#include "layered_texture_views.hpp"
#include "Layers/xrRenderGL/glTextureUtils.h"

namespace xray::render::RENDER_NAMESPACE
{
// Diagnostic pass only. The original, interleaved path always runs last and
// owns the textures used for the remainder of this eye and the next eye.
class SunBatchCheck
{
    struct Copy
    {
        GLuint image{};
        unsigned width{},height{};
        void create(CRT* rt)
        {
            width=rt->dwWidth; height=rt->dwHeight;
            const texture_upload_unit unit(GL_TEXTURE_2D);
            glGenTextures(1,&image);
            glBindTexture(GL_TEXTURE_2D,image);
            glTexStorage2D(GL_TEXTURE_2D,1,glTextureUtils::ConvertTextureFormat(rt->fmt),width,height);
        }
        void save(CRT* rt)
        {
            if (!image) create(rt);
            const auto view=copvr::layerview::copySource(rt->pRT);
            glCopyImageSubData(view.name,view.target,0,0,0,view.layer,image,GL_TEXTURE_2D,0,0,0,0,width,height,1);
        }
        void restore(CRT* rt) const
        {
            const auto view=copvr::layerview::copySource(rt->pRT);
            glCopyImageSubData(image,GL_TEXTURE_2D,0,0,0,0,view.name,view.target,0,0,0,view.layer,width,height,1);
        }
        ~Copy(){ if (image) glDeleteTextures(1,&image); }
    };
    Copy initial[3], output[3], shadow[3];
    CRT* targets[3]{};
    unsigned eye{},errors{},diff{},lit{},checked{},stencilPixels{},covered[3]{};
    bool hasVolume{};
    std::vector<unsigned char> originalMask, candidateMask;
    enum class Probe { initial, candidate, restore, reference };
    void drain()
    {
        for (GLenum e=glGetError(); e; e=glGetError())
        {
            if (!errors) Msg("! CoPVR sun comparison GL error %u",unsigned(e));
            ++errors;
        }
    }
    GLuint shader(GLenum kind,const char* code)
    {
        GLuint s=glCreateShader(kind);
        glShaderSource(s,1,&code,nullptr);
        glCompileShader(s);
        GLint ok{}; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if (!ok) ++errors;
        return s;
    }
public:
    bool begin(unsigned view)
    {
        eye=view;
        auto* t=RImplementation.Target;
        targets[0]=t->rt_Accumulator._get();
        targets[1]=t->rt_MSAADepth._get();
        targets[2]=t->rt_Generic_2._get();
        if (!targets[0] || !targets[1]) return false;
        for (unsigned i=0;i<3;++i) if (targets[i]) initial[i].save(targets[i]);
        drain();
        probe(Probe::initial);
        if (errors) return false;
        copvr::sunbatch::replay={};
        copvr::sunbatch::replay.phase=copvr::sunbatch::Check::candidate;
        return true;
    }
    void rewind()
    {
        auto& replay=copvr::sunbatch::replay;
        hasVolume=replay.volumeSaved;
        if (!replay.markSaved || !replay.cloudSaved) ++errors;
        probe(Probe::candidate);
        for (unsigned i=0;i<3;++i) if (targets[i])
        {
            if (i<2 || hasVolume) output[i].save(targets[i]);
            initial[i].restore(targets[i]);
        }
        if (!eye) for (unsigned i=0;i<3;++i) shadow[i].save(s_vrSunCache.depth[i]._get());
        drain();
        probe(Probe::restore);
        replay.phase=copvr::sunbatch::Check::reference;
    }
    void finish()
    {
        const auto& replay=copvr::sunbatch::replay;
        if (replay.markSaved || replay.cloudSaved || replay.volumeSaved) ++errors;
        copvr::sunbatch::replay={};
        probe(Probe::reference);
        char line[320];
        std::snprintf(line,sizeof line,"frame=%u eye=%u maps=%u near=%u middle=%u far=%u targets=%u lit=%u stencil_pixels=%u stencil_bits=8 volume=%u pixels=%u diff=%u errors=%u",
            Device.dwFrame,eye,eye?0u:3u,covered[0],covered[1],covered[2],checked,lit,stencilPixels,unsigned(hasVolume),initial[0].width*initial[0].height,diff,errors);
        copvr::profileEvent("validation","sun_batch_active",line);
        if (diff || errors || !lit || !stencilPixels)
        {
            copvr::sunbatch::faulted=true;
            copvr::profileEvent("validation","sun_batch_disabled",line);
        }
    }
    void probe(Probe pass)
    {
        GLint oldFbo{},oldRead{},oldProgram{},oldVao{},oldUnit{},oldSampler[2]{},oldTexture[2]{},viewport[4]{};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&oldFbo);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&oldRead);
        glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVao);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&oldUnit);
        glGetIntegerv(GL_VIEWPORT,viewport);
        const bool scissor=glIsEnabled(GL_SCISSOR_TEST), dither=glIsEnabled(GL_DITHER);
        glDisable(GL_SCISSOR_TEST); glDisable(GL_DITHER);
        GLuint fbo{},vao{},sampler{},rt{};
        glGenSamplers(1,&sampler);
        glSamplerParameteri(sampler,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glSamplerParameteri(sampler,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        for (unsigned i=0;i<2;++i)
        {
            glActiveTexture(GL_TEXTURE0+i);
            glGetIntegerv(GL_SAMPLER_BINDING,&oldSampler[i]);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&oldTexture[i]);
            glBindSampler(i,sampler);
        }
        const auto vs=shader(GL_VERTEX_SHADER,
            "#version 300 es\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
        const auto fs=shader(GL_FRAGMENT_SHADER,
            "#version 300 es\nprecision highp float;precision highp int;uniform highp sampler2D a,b;uniform int mode;out vec4 color;"
            "uniform int maskbit;void main(){ivec2 p=ivec2(gl_FragCoord.xy);"
            "if(mode==2){color=vec4(1);return;}if(mode==3){color=vec4(0,0,0,1);return;}"
            "if(mode==4){if((int(texelFetch(a,p,0).r*255.+.5)&maskbit)==0)discard;color=vec4(0);return;}"
            "vec4 x=texelFetch(a,p,0),y=texelFetch(b,p,0);bool d=any(notEqual(floatBitsToUint(x),floatBitsToUint(y)));"
            "color=vec4(float(d),float(mode==1?y.r<1.:any(notEqual(y,vec4(0)))),0.,1.);}");
        GLuint prog=glCreateProgram();
        glAttachShader(prog,vs); glAttachShader(prog,fs); glLinkProgram(prog);
        GLint linked{}; glGetProgramiv(prog,GL_LINK_STATUS,&linked);
        if (!linked) ++errors;
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog,"a"),0);
        glUniform1i(glGetUniformLocation(prog,"b"),1);
        const GLint mode=glGetUniformLocation(prog,"mode");
        glGenFramebuffers(1,&fbo); glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glGenVertexArrays(1,&vao); glBindVertexArray(vao);
        RCache.set_CullMode(CULL_NONE); RCache.set_Z(FALSE); RCache.set_Stencil(FALSE);
        RCache.set_ColorWriteEnable();
        RCache.set_Blend(FALSE,D3DBLEND_ONE,D3DBLEND_ZERO,D3DBLEND_ONE,D3DBLEND_ZERO,D3DBLENDOP_ADD,D3DBLENDOP_ADD);
        std::vector<unsigned char> data;
        const auto resize=[&](unsigned w,unsigned h)
        {
            if (rt) glDeleteTextures(1,&rt);
            glGenTextures(1,&rt);
            glBindTexture(GL_TEXTURE_2D,rt);
            glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,w,h);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,rt,0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) ++errors;
            glViewport(0,0,w,h);
            data.resize(size_t(w)*h*4);
        };
        const auto pair=[&](const Copy& copy,CRT* source,bool depth)
        {
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,copy.image);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,source->pRT);
            glUniform1i(mode,depth?1:0);
            glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(0,0,copy.width,copy.height,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
            unsigned count{},different{};
            for (size_t j=0;j<data.size();j+=4)
            {
                different+=data[j]!=0;
                count+=data[j+1]!=0;
                if (data[j+3]!=255) ++errors;
            }
            char detail[192];
            std::snprintf(detail,sizeof detail,"frame=%u eye=%u attachment=%u ref_nonempty=%u diff=%u",Device.dwFrame,eye,checked,count,different);
            copvr::profileEvent("validation","sun_batch_plane",detail);
            diff+=different;
            ++checked;
            if (different) Msg("! CoPVR sun comparison eye=%u attachment=%u mismatch=%u",eye,checked,different);
            return count;
        };
        if (pass==Probe::reference && !eye)
        {
            resize(shadow[0].width,shadow[0].height);
            for (unsigned i=0;i<3;++i) covered[i]=pair(shadow[i],s_vrSunCache.depth[i]._get(),true);
        }
        const auto w=initial[0].width,h=initial[0].height;
        resize(w,h);
        if (pass==Probe::reference)
        {
            lit=pair(output[0],targets[0],false);
            if (hasVolume && targets[2]) pair(output[2],targets[2],false);
            pair(output[1],targets[1],true);
        }
        // Never use a copy of the stencil plane as the measurement. Read it
        // through the actual eye view and reconstruct its original bits for the
        // second pass. Verify the reconstruction independently before replay.
        for (int i=0;i<2;++i) {glActiveTexture(GL_TEXTURE0+i); glBindTexture(GL_TEXTURE_2D,initial[0].image);}
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,targets[1]->pZRT,0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) ++errors;
        if (pass==Probe::restore)
        {
            GLuint packed{};
            glActiveTexture(GL_TEXTURE0);
            glGenTextures(1,&packed);
            glBindTexture(GL_TEXTURE_2D,packed);
            glTexStorage2D(GL_TEXTURE_2D,1,GL_R8,w,h);
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RED,GL_UNSIGNED_BYTE,originalMask.data());
            RCache.set_Stencil(TRUE,D3DCMP_ALWAYS,0,0xff,0xff,D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
            glUniform1i(mode,3);
            glDrawArrays(GL_TRIANGLES,0,3);
            glUniform1i(mode,4);
            const auto maskbit=glGetUniformLocation(prog,"maskbit");
            unsigned used{};
            for (auto mask:originalMask) used|=mask;
            for (unsigned bit=1;bit<=128;bit<<=1) if (used&bit)
            {
                RCache.set_Stencil(TRUE,D3DCMP_ALWAYS,bit,0xff,bit,D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
                glUniform1i(maskbit,bit);
                glDrawArrays(GL_TRIANGLES,0,3);
            }
            glBindTexture(GL_TEXTURE_2D,initial[0].image);
            glDeleteTextures(1,&packed);
        }
        std::vector<unsigned char> current(size_t(w)*h);
        for (unsigned bit=1;bit<=128;bit<<=1)
        {
            RCache.set_Stencil(FALSE);
            glUniform1i(mode,3);
            glDrawArrays(GL_TRIANGLES,0,3);
            RCache.set_Stencil(TRUE,D3DCMP_EQUAL,bit,bit,0,D3DSTENCILOP_KEEP,D3DSTENCILOP_KEEP,D3DSTENCILOP_KEEP);
            glUniform1i(mode,2);
            glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
            unsigned present{},before=diff;
            for (size_t j=0;j<current.size();++j)
            {
                if (data[4*j]) {current[j]|=bit; ++present;}
                if (data[4*j+3]!=255) ++errors;
                if (pass==Probe::reference) diff+=((candidateMask[j]^current[j])&bit)!=0;
                if (pass==Probe::restore) diff+=((originalMask[j]^current[j])&bit)!=0;
            }
            char detail[192];
            std::snprintf(detail,sizeof detail,"frame=%u eye=%u ref=%u bit=%u count=%u diff=%u",Device.dwFrame,eye,
                unsigned(pass==Probe::reference || pass==Probe::restore),bit,present,diff-before);
            copvr::profileEvent("validation",pass==Probe::candidate || pass==Probe::reference?"sun_batch_bit":"sun_initial_bit",detail);
        }
        if (pass==Probe::initial) originalMask.swap(current);
        if (pass==Probe::candidate) candidateMask.swap(current);
        if (pass==Probe::reference) for (auto mask:current) stencilPixels+=mask!=0;
        RCache.set_Stencil(FALSE);
        for (int i=0;i<2;++i)
        {
            glActiveTexture(GL_TEXTURE0+i); glBindTexture(GL_TEXTURE_2D,oldTexture[i]); glBindSampler(i,oldSampler[i]);
        }
        glActiveTexture(oldUnit);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,oldFbo); glBindFramebuffer(GL_READ_FRAMEBUFFER,oldRead);
        glBindVertexArray(oldVao); glUseProgram(oldProgram);
        glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        if (dither) glEnable(GL_DITHER);
        glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&rt); glDeleteSamplers(1,&sampler);
        glDeleteVertexArrays(1,&vao); glDeleteProgram(prog); glDeleteShader(vs); glDeleteShader(fs);
        RCache.Invalidate();
        drain();
    }
};
}
