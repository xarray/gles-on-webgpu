// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// End-to-end MRT test: builds the G-Buffer attachment layout osgVerse's deferred
// pipeline uses (4 colour attachments with two different formats plus a
// depth-stencil attachment), renders into all four at once with a GLES3 program
// that has four `out` variables, and reads two of them back.
//
// This pins down P0-2 (half-float render targets are accepted as attachments) and
// P0-3 (more than one colour attachment is wired through to WebGPU) of
// TODO_DEFERRED_PIPELINE.md.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{

int gFailed = 0;

void Check(const char *what, bool ok)
{
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       GL error 0x%04x\n", glGetError());
        gFailed = 1;
    }
}

bool HasExtension(const char *extensions, const char *name)
{
    if (extensions == nullptr)
    {
        return false;
    }
    const size_t nameLen = std::strlen(name);
    const char *pos      = extensions;
    while ((pos = std::strstr(pos, name)) != nullptr)
    {
        // Only accept a whole-token match so "GL_EXT_color_buffer_float" does not
        // match "..._half_float"'s prefix of a longer name.
        const bool startOk = (pos == extensions) || (pos[-1] == ' ');
        const bool endOk   = (pos[nameLen] == ' ') || (pos[nameLen] == '\0');
        if (startOk && endOk)
        {
            return true;
        }
        pos += nameLen;
    }
    return false;
}

const char *kVertexShader = R"(#version 300 es
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char *kFragmentShader = R"(#version 300 es
precision highp float;
layout(location = 0) out vec4 outNormal;
layout(location = 1) out vec4 outDiffuse;
layout(location = 2) out vec4 outSpecular;
layout(location = 3) out vec4 outEmission;
void main()
{
    outNormal   = vec4(0.10, 0.20, 0.30, 0.40);
    outDiffuse  = vec4(0.25, 0.50, 0.75, 1.00);
    outSpecular = vec4(1.00, 0.00, 0.00, 1.00);
    outEmission = vec4(0.00, 1.00, 0.00, 1.00);
}
)";

GLuint CompileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE)
    {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "shader compile failed:\n%s\n", log);
    }
    return shader;
}

}  // namespace

int main()
{
    const EGLint displayAttribs[] = {
        EGL_PLATFORM_ANGLE_TYPE_ANGLE,
        EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE,
        EGL_NONE,
    };

    EGLDisplay display = eglGetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, EGL_DEFAULT_DISPLAY,
                                                  displayAttribs);
    Check("eglGetPlatformDisplayEXT(WebGPU)", display != EGL_NO_DISPLAY);
    if (display == EGL_NO_DISPLAY)
    {
        return 1;
    }
    Check("eglInitialize", eglInitialize(display, nullptr, nullptr) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_NONE,
    };
    EGLConfig config  = nullptr;
    EGLint numConfigs = 0;
    Check("eglChooseConfig",
          eglChooseConfig(display, configAttribs, &config, 1, &numConfigs) == EGL_TRUE &&
              numConfigs >= 1);
    if (config == nullptr)
    {
        std::fprintf(stderr, "No EGL config available\n");
        return 1;
    }

    const EGLint pbufferAttribs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface surface = eglCreatePbufferSurface(display, config, pbufferAttribs);
    Check("eglCreatePbufferSurface", surface != EGL_NO_SURFACE);

    const EGLint contextAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    Check("eglCreateContext(ES3)", context != EGL_NO_CONTEXT);
    if (gFailed)
    {
        return 1;
    }
    Check("eglMakeCurrent",
          eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    Check("GL_EXT_color_buffer_float is advertised",
          HasExtension(reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS)),
                       "GL_EXT_color_buffer_float"));

    const GLsizei kSize = 16;

    // G-Buffer layout from TODO_DEFERRED_PIPELINE.md: RGBA16F, RGBA8, RGBA8, RGBA16F.
    const struct
    {
        GLenum internalFormat;
        bool halfFloat;
    } kAttachments[4] = {
        {GL_RGBA16F, true},
        {GL_RGBA8, false},
        {GL_RGBA8, false},
        {GL_RGBA16F, true},
    };

    GLuint colorTextures[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; ++i)
    {
        glGenTextures(1, &colorTextures[i]);
        glBindTexture(GL_TEXTURE_2D, colorTextures[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, kAttachments[i].internalFormat, kSize, kSize);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    Check("glTexStorage2D for the 4 G-Buffer colour formats", glGetError() == GL_NO_ERROR);

    GLuint depthRenderbuffer = 0;
    glGenRenderbuffers(1, &depthRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, depthRenderbuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, kSize, kSize);
    Check("glRenderbufferStorage(GL_DEPTH24_STENCIL8)", glGetError() == GL_NO_ERROR);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    for (int i = 0; i < 4; ++i)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D,
                               colorTextures[i], 0);
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                              depthRenderbuffer);

    const GLenum drawBuffers[4] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2,
        GL_COLOR_ATTACHMENT3,
    };
    glDrawBuffers(4, drawBuffers);
    Check("glDrawBuffers(4)", glGetError() == GL_NO_ERROR);

    const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    std::printf("    framebuffer status 0x%04x\n", status);
    Check("5-attachment framebuffer is complete", status == GL_FRAMEBUFFER_COMPLETE);

    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        char log[2048] = {0};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "program link failed:\n%s\n", log);
    }
    Check("MRT program links", linked == GL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    glViewport(0, 0, kSize, kSize);
    glUseProgram(program);
    glClearBufferfv(GL_COLOR, 0, (const GLfloat[]){0.0f, 0.0f, 0.0f, 0.0f});
    glClearBufferfi(GL_DEPTH_STENCIL, 0, 1.0f, 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();

    Check("glDrawArrays into 4 colour attachments", glGetError() == GL_NO_ERROR);

    // Attachment 1 is RGBA8 -> 0.25/0.50/0.75/1.0 maps exactly to 64/128/191/255.
    glReadBuffer(GL_COLOR_ATTACHMENT1);
    unsigned char rgba8[4] = {0, 0, 0, 0};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba8);
    std::printf("    attachment 1 (RGBA8)   = %u %u %u %u\n", rgba8[0], rgba8[1], rgba8[2],
                rgba8[3]);
    const int expected8[4] = {64, 128, 191, 255};
    bool rgba8Ok           = true;
    for (int i = 0; i < 4; ++i)
    {
        if (rgba8[i] < expected8[i] - 2 || rgba8[i] > expected8[i] + 2)
        {
            rgba8Ok = false;
        }
    }
    Check("RGBA8 attachment got the fragment shader's out1", rgba8Ok);

    // Attachment 0 is RGBA16F -> read the raw half-float values out as float.
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    GLfloat rgba16f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, rgba16f);
    std::printf("    attachment 0 (RGBA16F) = %g %g %g %g\n", rgba16f[0], rgba16f[1], rgba16f[2],
                rgba16f[3]);
    const float expected16f[4] = {0.10f, 0.20f, 0.30f, 0.40f};
    bool rgba16fOk             = true;
    for (int i = 0; i < 4; ++i)
    {
        if (std::fabs(rgba16f[i] - expected16f[i]) > 1e-3f)
        {
            rgba16fOk = false;
        }
    }
    Check("RGBA16F attachment got the fragment shader's out0", rgba16fOk);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &depthRenderbuffer);
    glDeleteTextures(4, colorTextures);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "mrt_gbuffer_test: FAILED\n");
        return 1;
    }
    std::printf("mrt_gbuffer_test: PASSED\n");
    return 0;
}
