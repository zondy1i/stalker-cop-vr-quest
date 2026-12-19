#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include "Layers/xrRenderPC_GL/rgl_essl_web.h"
#include "copvr/layered_texture_views.hpp"

void check(bool ok, const char *what)
{
    if (!ok)
    {
        fprintf(stderr, "%s failed (GL 0x%x, EGL 0x%x)\n", what, glGetError(), eglGetError());
        exit(2);
    }
}
GLuint program(const std::string &base)
{
    GLuint p = glCreateProgram();
    char log[4096];
    for (bool vs : {true, false})
    {
        std::ifstream in(base + (vs ? ".vs" : ".ps"));
        check(in.good(), "input");
        std::stringstream s;
        s << in.rdbuf();
        auto source = xray::render::essl::rewrite(s.str(), vs);
        const char *data = source.c_str();
        GLuint shader = glCreateShader(vs ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
        glShaderSource(shader, 1, &data, nullptr);
        glCompileShader(shader);
        GLint ok;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            check(false, log);
        }
        glAttachShader(p, shader);
        glDeleteShader(shader);
    }
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        check(false, log);
    }
    glUseProgram(p);
    return p;
}
void nearest(GLenum t)
{
    glTexParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}
int main()
{
    auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    check(eglInitialize(display, nullptr, nullptr), "EGL");
    EGLint configAttrs[] = {EGL_SURFACE_TYPE,
                            EGL_PBUFFER_BIT,
                            EGL_RENDERABLE_TYPE,
                            EGL_OPENGL_ES3_BIT,
                            EGL_RED_SIZE,
                            8,
                            EGL_GREEN_SIZE,
                            8,
                            EGL_BLUE_SIZE,
                            8,
                            EGL_ALPHA_SIZE,
                            8,
                            EGL_NONE};
    EGLConfig cfg;
    EGLint count;
    check(eglChooseConfig(display, configAttrs, &cfg, 1, &count) && count, "config");
    EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    auto ctx = eglCreateContext(display, cfg, EGL_NO_CONTEXT, attrs);
    constexpr int size = 1536;
    EGLint pb[] = {EGL_WIDTH, size, EGL_HEIGHT, size, EGL_NONE};
    auto surface = eglCreatePbufferSurface(display, cfg, pb);
    check(eglMakeCurrent(display, surface, surface, ctx), "pbuffer");
    printf("%s %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    copvr::layerview::Storage depth;
    auto view = (copvr::layerview::TextureViewFn)eglGetProcAddress("glTextureViewOES");
    check(depth.create(size, size, GL_RGBA16F, 2, view), "layered G-buffer");
    // Opaque background behind water at z=10, clear sky, shallow bank and intersection.
    const float z[2][4] = {{12, 0, 10.03125f, 10}, {0, 12, 10, 10.03125f}};
    std::vector<float> row(size * 4);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depth.storage());
    for (int eye = 0; eye < 2; ++eye)
    {
        for (int x = 0; x < size; x++)
            row[4 * x + 2] = z[eye][x * 4 / size];
        for (int y = size / 2 - 2; y <= size / 2 + 2; y++)
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, y, eye, size, 1, 1, GL_RGBA, GL_FLOAT, row.data());
    }
    // A single triangle fills both asymmetric eye frusta. Water movement only affects Y.
    const float verts[] = {-20, -20, 10, 50, -20, 10, -20, 50, 10};
    GLuint vbo;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    glEnableVertexAttribArray(3);
    glVertexAttrib4f(0, .5, .5, .5, 1);
    glVertexAttrib4f(4, .5, .5, 1, 0);
    glVertexAttrib4f(5, 1, .5, .5, 0);
    glVertexAttrib4f(6, .5, 1, .5, 0);
    // Transparent base, flat normal, maximal X distortion, no foam.
    GLubyte sample[][4] = {{80, 100, 120, 0}, {128, 128, 255, 255}, {255, 0, 0, 0}, {0, 0, 0, 0}};
    GLuint textures[5];
    glGenTextures(5, textures);
    for (int i = 0; i < 5; i++)
    {
        const GLenum type = i < 4 ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(type, textures[i]);
        nearest(type);
        for (int f = 0; f < (i < 4 ? 1 : 6); ++f)
            glTexImage2D(i < 4 ? type : GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA8, 1, 1, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, sample[i % 4]);
    }
    check(glGetError() == GL_NO_ERROR, "setup");
    // Check auxiliary materials (duckweed, anomaly) still link without depth.
    for (auto name : {"water", "waterd"})
        glDeleteProgram(program(name));
    int failures = 0;
    for (bool soft : {false, true})
        for (bool distort : {false, true})
        {
            std::string name = std::string(soft ? "on" : "off") + (distort ? "_waterd" : "_water");
            auto p = program(name);
            auto loc = [&](const char *n) { return glGetUniformLocation(p, n); };
            glUniform1i(loc("s_base"), 0);
            glUniform1i(loc("s_nmap"), 1);
            glUniform1i(loc("s_distort"), 2);
            glUniform1i(loc("s_leaves"), 3);
            glUniform1i(loc("s_env0"), 4);
            glUniform1i(loc("s_env1"), 4);
            glUniform1i(loc("s_position"), 5);
            glUniform4f(loc("fog_plane"), 0, 0, 0, 1);
            glUniform3f(loc("water_intensity"), 1, 1, 1);
            const float identity[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
            for (auto n : {"m_W", "m_V"})
                glUniformMatrix4x3fv(loc(n), 1, GL_FALSE, identity);
            if (distort)
                glVertexAttribI4i(8, 0, 0, 0, 0);
            else
                glVertexAttrib4f(8, 0, 0, 0, 0);
            for (int eye = 0; eye < 2; eye++)
            {
                const float dx = eye ? .11f : -.11f;
                float vp[] = {1, 0, 0, 0, 0, 1, 0, 0, dx, 0, 0, 1, 0, 0, 0, 0};
                float uv[] = {.5, 0, 0, 0, 0, .5, 0, 0, .5f * (1 + dx), .5, 0, 1, 0, 0, 0, 0};
                glUniformMatrix4fv(loc("m_VP"), 1, GL_FALSE, vp);
                glUniformMatrix4fv(loc("m_texgen"), 1, GL_FALSE, uv);
                depth.read(eye);
                glActiveTexture(GL_TEXTURE5);
                glBindTexture(GL_TEXTURE_2D, depth.readView());
                nearest(GL_TEXTURE_2D);
                glClearColor(0, 0, 0, 0);
                glClear(GL_COLOR_BUFFER_BIT);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                printf("%s eye%d %s", name.c_str(), eye, distort ? "red" : "alpha");
                for (int i = 0; i < 4; i++)
                {
                    unsigned char pixel[4];
                    glReadPixels(size * (2 * i + 1) / 8, size / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
                    check(glGetError() == GL_NO_ERROR, "draw");
                    int v = pixel[distort ? 0 : 3];
                    float d = z[eye][i];
                    printf(" z=%g:%d", d, v);
                    // Full distortion is 0.75 red, neutral is 0.5. Alpha near
                    // the bank is 1-exp(-4*0.03125), or 30 in RGBA8.
                    if (!soft || d == 0 || d > 11)
                        failures += v < (soft && !distort ? 250 : 180);
                    else if (d == 10)
                        failures += distort ? (v < 126 || v > 129) : v > 1;
                    else
                        failures += distort ? (v < 134 || v > 142) : (v < 25 || v > 35);
                }
                puts("");
            }
            glDeleteProgram(p);
        }
    printf("failures=%d\n", failures);
    return failures ? 1 : 0;
}
