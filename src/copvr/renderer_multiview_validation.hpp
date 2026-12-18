#pragma once
#include "Layers/xrRenderGL/glTextureUtils.h"

namespace xray::render::RENDER_NAMESPACE
{
// Diagnostic-only: same-frame reference draws from the exact per-eye queues.
// Nothing is read back unless explicitly requested on an isolated test run.
class MultiviewValidation
{
    GLuint reference[2]{}, images[2][4]{}, comparison{}, comparisonImage{}, program{}, vao{}, sampler{};
    u32 width{}, height{}, count{};
    ref_rt sources[4];
    bool enabled{};
    u64 mismatches{}, errors{};
    unsigned comparedEyes{};
    static u32& captures(){static u32 value{};return value;}
    GLuint compile(GLenum type, const char* text)
    {
        GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &text, nullptr); glCompileShader(shader);
        GLint okay{}; glGetShaderiv(shader, GL_COMPILE_STATUS, &okay);
        if (!okay) ++errors;
        return shader;
    }
    GLuint image(GLenum format)
    {
        GLuint texture{}; glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, format, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        return texture;
    }
    void fullBuffers()
    {
        const GLenum buffers[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1,
            count == 3 ? GLenum(GL_COLOR_ATTACHMENT2) : GLenum(GL_NONE)};
        glDrawBuffers(3, buffers);
    }
public:
    bool passed() const { return enabled&&comparedEyes==3&&mismatches==0&&errors==0; }
    void restoreReference()
    {
        if(!enabled||comparedEyes!=3)return;
        for(unsigned eye=0;eye<2;++eye)for(unsigned i=0;i<4;++i)if(sources[i])
            glCopyImageSubData(images[eye][i],GL_TEXTURE_2D,0,0,0,0,
                sources[i]->layered.storage(),GL_TEXTURE_2D_ARRAY,0,0,0,eye,width,height,1);
        for(GLenum error=glGetError();error;error=glGetError())++errors;
        RCache.Invalidate();
    }
    explicit MultiviewValidation(bool allow = true,bool scheduled=false)
    {
        enabled = allow && std::strstr(Core.Params, "-copvr_joint_static_validate") && (scheduled||(captures() < 3 && Device.dwFrame % 120 == 0));
        copvr::multiview::validatingUniforms = enabled;
        if (!enabled) return;
        ++captures();
        auto* target = RImplementation.Target;
        width = Device.dwWidth; height = Device.dwHeight;
        count = RImplementation.o.gbuffer_opt ? 2 : 3;
        const auto color = RImplementation.o.albedo_wo ? target->rt_Accumulator : target->rt_Color;
        sources[0] = target->rt_Position;
        sources[1] = RImplementation.o.gbuffer_opt ? color : target->rt_Normal;
        if (count == 3) sources[2] = color;
        sources[3] = target->rt_MSAADepth;
        const GLuint saved = RCache.get_FB();
        const auto initialScissor = glIsEnabled(GL_SCISSOR_TEST); glDisable(GL_SCISSOR_TEST);
        const texture_upload_unit uploadUnit(GL_TEXTURE_2D);
        glGenFramebuffers(2, reference);
        for (u32 eye = 0; eye < 2; ++eye)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, reference[eye]);
            for (u32 i = 0; i < 4; ++i)
            {
                if (!sources[i]) continue;
                images[eye][i] = image(glTextureUtils::ConvertTextureFormat(sources[i]->fmt));
                glFramebufferTexture2D(GL_FRAMEBUFFER, i == 3 ? GL_DEPTH_STENCIL_ATTACHMENT : GL_COLOR_ATTACHMENT0 + i,
                    GL_TEXTURE_2D, images[eye][i], 0);
            }
            fullBuffers();
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ++errors;
            RCache.set_ColorWriteEnable(); RCache.set_DepthWrite(TRUE);
            RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0, 0xff, 0xff,
                D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP);
            glClearColor(0, 0, 0, 0); glClearDepthf(1.f); glClearStencil(0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        }
        glGenFramebuffers(1, &comparison); glBindFramebuffer(GL_FRAMEBUFFER, comparison);
        comparisonImage = image(GL_RGBA8);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, comparisonImage, 0);
        const GLenum output = GL_COLOR_ATTACHMENT0; glDrawBuffers(1, &output);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ++errors;
        const auto vs = compile(GL_VERTEX_SHADER,
            "#version 300 es\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
        const auto fs = compile(GL_FRAGMENT_SHADER,
            "#version 300 es\nprecision highp float;precision highp int;uniform highp sampler2D a;uniform highp sampler2D b;uniform int stencil_mode;uniform float weight;out vec4 color;"
            "void main(){if(stencil_mode!=0){color=vec4(weight);return;}ivec2 p=ivec2(gl_FragCoord.xy);bvec4 d=notEqual(floatBitsToUint(texelFetch(a,p,0)),floatBitsToUint(texelFetch(b,p,0)));color=vec4(d);}");
        program = glCreateProgram(); glAttachShader(program, vs); glAttachShader(program, fs); glLinkProgram(program);
        GLint okay{}; glGetProgramiv(program, GL_LINK_STATUS, &okay); if (!okay) ++errors;
        glDeleteShader(vs); glDeleteShader(fs); glGenVertexArrays(1, &vao);
        glGenSamplers(1, &sampler);
        glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, saved);
        if (initialScissor) glEnable(GL_SCISSOR_TEST);
    }
    bool active() const { return enabled; }
    void copyHud(int eye)
    {
        if (!enabled) return;
        const auto scissor = glIsEnabled(GL_SCISSOR_TEST); glDisable(GL_SCISSOR_TEST);
        const auto source = RCache.get_FB();
        RCache.set_ColorWriteEnable(); RCache.set_DepthWrite(TRUE);
        RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0, 0xff, 0xff,
            D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, source); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, reference[eye]);
        for (u32 i = 0; i < count; ++i)
        {
            GLenum buffers[3] = {GL_NONE, GL_NONE, GL_NONE}; buffers[i] = GL_COLOR_ATTACHMENT0 + i;
            glDrawBuffers(3, buffers); glReadBuffer(GL_COLOR_ATTACHMENT0 + i);
            glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }
        // Split primary starts before HUD, directly after phase_scene_prepare's
        // stencil clear. Reproduce that clear in the reference instead of
        // blitting fast-cleared stencil through a layer view (see the Quest
        // full-size fast-clear copy regression probe). Keep depth copied.
        const bool split = ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
            split ? GL_DEPTH_BUFFER_BIT : GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT, GL_NEAREST);
        if (split) { glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); }
        fullBuffers(); glReadBuffer(GL_COLOR_ATTACHMENT0); glBindFramebuffer(GL_FRAMEBUFFER, source);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        // The copy temporarily installed a full stencil write mask with KEEP
        // operations. Restore the scene's stencil replacement before geometry;
        // shared passes do not otherwise call phase_scene_begin again.
        RImplementation.Target->phase_scene_begin();
    }
    void bindReference(int eye) { RCache.set_FB(reference[eye]); }
    void compare(int eye)
    {
        if (!enabled) return;
        GLint previousVAO{}; glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVAO);
        const auto dither = glIsEnabled(GL_DITHER), scissor = glIsEnabled(GL_SCISSOR_TEST);
        GLint samplers[2]{};
        for (u32 i = 0; i < 2; ++i)
        {
            glActiveTexture(GL_TEXTURE0 + HW.TextureUploadUnit - 1 + i);
            glGetIntegerv(GL_SAMPLER_BINDING, &samplers[i]);
            glBindSampler(HW.TextureUploadUnit - 1 + i, sampler);
        }
        RCache.set_FB(comparison); RCache.set_multiview_program(program);
        RCache.set_CullMode(CULL_NONE); RCache.set_Z(FALSE); RCache.set_Stencil(FALSE); RCache.set_ColorWriteEnable();
        RCache.set_Blend(FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, D3DBLEND_ONE, D3DBLEND_ZERO,
            D3DBLENDOP_ADD, D3DBLENDOP_ADD);
        glDisable(GL_DITHER); glDisable(GL_SCISSOR_TEST); glViewport(0, 0, width, height);
        glBindVertexArray(vao);
        glUniform1i(glGetUniformLocation(program, "a"), HW.TextureUploadUnit - 1);
        glUniform1i(glGetUniformLocation(program, "b"), HW.TextureUploadUnit);
        glUniform1i(glGetUniformLocation(program, "stencil_mode"), 0);
        std::vector<unsigned char> data(size_t(width) * height * 4);
        for (u32 i = 0; i < 4; ++i)
        {
            if (!sources[i]) continue;
            glActiveTexture(GL_TEXTURE0 + HW.TextureUploadUnit - 1);
            glBindTexture(GL_TEXTURE_2D, sources[i]->layered.view(eye));
            glActiveTexture(GL_TEXTURE0 + HW.TextureUploadUnit); glBindTexture(GL_TEXTURE_2D, images[eye][i]);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
            u64 different{}; for (const auto value : data) different += value != 0;
            mismatches += different;
            char text[192]; std::snprintf(text, sizeof(text), "frame=%u eye=%d attachment=%u different_channels=%llu pixels=%u",
                Device.dwFrame, eye, i, static_cast<unsigned long long>(different), width * height);
            copvr::profileEvent("validation", "multiview_pixels", text);
        }
        // Encode all eight stencil bits through fixed-function stencil tests;
        // GLES ReadPixels does not provide portable direct stencil readback.
        for (u32 unit = HW.TextureUploadUnit - 1; unit <= HW.TextureUploadUnit; ++unit)
        {
            glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_2D, images[eye][0]);
        }
        glUniform1i(glGetUniformLocation(program, "stencil_mode"), 1);
        const auto weight = glGetUniformLocation(program, "weight");
        std::vector<unsigned char> stencil[2];
        for (u32 version = 0; version < 2; ++version)
        {
            const auto depth = version ? images[eye][3] : sources[3]->layered.view(eye);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
            RCache.set_Blend(FALSE, D3DBLEND_ONE, D3DBLEND_ZERO, D3DBLEND_ONE, D3DBLEND_ZERO,
                D3DBLENDOP_ADD, D3DBLENDOP_ADD);
            stencil[version].assign(data.size(), 0);
            for (u32 bit = 0; bit < 8; ++bit)
            {
                const u32 value = 1u << bit;
                glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
                RCache.set_Stencil(TRUE, D3DCMP_EQUAL, value, value, 0,
                    D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP);
                glUniform1f(weight, 1.f); glDrawArrays(GL_TRIANGLES, 0, 3);
                glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
                for (size_t i = 0; i < data.size(); ++i)
                    if (data[i]) stencil[version][i] |= value;
            }
            u32 histogram[256]{};
            for (size_t i = 0; i < data.size(); i += 4) ++histogram[stencil[version][i]];
            char distribution[256];
            std::snprintf(distribution, sizeof(distribution), "frame=%u eye=%d reference=%u zero=%u one=%u high128=%u high129=%u other=%u",
                Device.dwFrame, eye, version, histogram[0], histogram[1], histogram[128], histogram[129],
                width * height - histogram[0] - histogram[1] - histogram[128] - histogram[129]);
            copvr::profileEvent("validation", "multiview_stencil_distribution", distribution);
        }
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
        u64 different{};
        for (size_t i = 0; i < data.size(); ++i) different += stencil[0][i] != stencil[1][i];
        mismatches += different;
        char text[192]; std::snprintf(text, sizeof(text), "frame=%u eye=%d different_channels=%llu all_stencil_bits=8",
            Device.dwFrame, eye, static_cast<unsigned long long>(different));
        copvr::profileEvent("validation", "multiview_stencil", text);
        for (GLenum error = glGetError(); error; error = glGetError()) ++errors;
        glActiveTexture(GL_TEXTURE0 + HW.TextureUploadUnit - 1); glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0 + HW.TextureUploadUnit); glBindTexture(GL_TEXTURE_2D, 0);
        for (u32 i = 0; i < 2; ++i) glBindSampler(HW.TextureUploadUnit - 1 + i, samplers[i]);
        glBindVertexArray(previousVAO);
        if (dither) glEnable(GL_DITHER);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        RCache.Invalidate();
        comparedEyes |= 1u << eye;
    }
    ~MultiviewValidation()
    {
        copvr::multiview::validatingUniforms = false;
        if (!enabled) return;
        if(comparedEyes == 3)
            Msg("* CoPVR multiview validation: frame=%u mismatched_channels=%llu gl_errors=%llu; color+depth+stencil",
                Device.dwFrame, static_cast<unsigned long long>(mismatches), static_cast<unsigned long long>(errors));
        else
        {
            --captures();
            Msg("* CoPVR multiview validation skipped: frame=%u compared_eyes=%u gl_errors=%llu",
                Device.dwFrame, comparedEyes, static_cast<unsigned long long>(errors));
        }
        glDeleteFramebuffers(2, reference); glDeleteFramebuffers(1, &comparison);
        for (auto& eye : images) glDeleteTextures(4, eye);
        glDeleteTextures(1, &comparisonImage); glDeleteProgram(program); glDeleteVertexArrays(1, &vao);
        glDeleteSamplers(1, &sampler);
    }
};
}
