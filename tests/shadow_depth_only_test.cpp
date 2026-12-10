// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// End-to-end depth-only render pass test: renders a shadow-caster into an FBO
// that has *only* a depth texture attachment (no colour attachment, the draw
// buffer is GL_NONE), exactly what osgVerse's shadow-cast stages use. Then it
// samples that depth texture through a plain sampler2D in a second pass.
//
// This pins down P0-4 of TODO_DEFERRED_PIPELINE.md: a render pass with
// `colorAttachmentCount == 0` plus a depth attachment has to reach WebGPU as a
// valid depth-only pass, and the depth texture it produced must be readable
// through the P0-1 sampling mirror.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cstdio>

namespace
{

int gFailed = 0;

void Check(const char *what, bool ok)
{
    // Sample the error before printing so a failed check reports the error raised by the GL call
    // under test rather than a second, always-clean glGetError().
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       GL error 0x%04x\n", error);
        gFailed = 1;
    }
}

const char *kVertexShader = R"(#version 300 es
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// A depth-only fragment shader: no colour output at all, just a known
// window-space depth. This is the shape of the shadow-cast shaders.
const char *kDepthOnlyFragmentShader = R"(#version 300 es
precision highp float;
void main()
{
    gl_FragDepth = 0.5;
}
)";

// Samples the depth texture through a plain sampler2D.
const char *kSampleDepthFragmentShader = R"(#version 300 es
precision highp float;
uniform sampler2D uDepth;
layout(location = 0) out vec4 outColor;
void main()
{
    float d = texture(uDepth, vec2(0.5, 0.5)).r;
    outColor = vec4(d, d, d, 1.0);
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

GLuint BuildProgram(const char *fragmentShaderSource)
{
    GLuint vs      = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs      = CompileShader(GL_FRAGMENT_SHADER, fragmentShaderSource);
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
    glDeleteShader(vs);
    glDeleteShader(fs);
    return linked == GL_TRUE ? program : 0;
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

    const EGLint pbufferAttribs[]   = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface surface              = eglCreatePbufferSurface(display, config, pbufferAttribs);
    Check("eglCreatePbufferSurface", surface != EGL_NO_SURFACE);

    const EGLint contextAttribs[]   = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    Check("eglCreateContext(ES3)", context != EGL_NO_CONTEXT);
    if (gFailed)
    {
        return 1;
    }
    Check("eglMakeCurrent", eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    const GLsizei kSize = 16;

    // Pure depth texture (no stencil): what a shadow map normally is.
    GLuint depthTexture = 0;
    glGenTextures(1, &depthTexture);
    glBindTexture(GL_TEXTURE_2D, depthTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT32F, kSize, kSize);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    Check("depth texture creation", glGetError() == GL_NO_ERROR);

    // Depth-only FBO: no colour attachment at all.
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTexture, 0);
    glDrawBuffers(1, (const GLenum[]){GL_NONE});

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    std::printf("    framebuffer status 0x%04x\n", status);
    Check("depth-only framebuffer is complete", status == GL_FRAMEBUFFER_COMPLETE);

    GLuint depthProgram = BuildProgram(kDepthOnlyFragmentShader);
    Check("depth-only program links", depthProgram != 0);
    GLuint sampleProgram = BuildProgram(kSampleDepthFragmentShader);
    Check("sample-depth program links", sampleProgram != 0);
    if (gFailed)
    {
        return 1;
    }

    // --- Pass 1: depth-only render pass, writing a known depth --------------
    glViewport(0, 0, kSize, kSize);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    glUseProgram(depthProgram);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    Check("pass 1 draw (depth-only render pass)", glGetError() == GL_NO_ERROR);

    // Force the render pass to end, refreshing the depth mirror (P0-1).
    glFinish();

    // Shadow debug views read the depth attachment back directly. A depth-only FBO has no colour
    // attachment, so this goes through the depth-stencil render target with the DepthOnly aspect.
    float readDepthValue = -1.0f;
    glReadPixels(kSize / 2, kSize / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &readDepthValue);
    const GLenum readDepthError = glGetError();
    Check("glReadPixels(GL_DEPTH_COMPONENT) from the depth-only FBO",
          readDepthError == GL_NO_ERROR);
    std::printf("    read back depth = %f\n", readDepthValue);
    Check("glReadPixels returned the shadow-cast depth (0.5)",
          readDepthValue > 0.49f && readDepthValue < 0.51f);

    // --- Pass 2: sample the depth texture through a sampler2D --------------
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, kSize, kSize);
    glUseProgram(sampleProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, depthTexture);
    glUniform1i(glGetUniformLocation(sampleProgram, "uDepth"), 0);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    Check("pass 2 draw (sampling the shadow depth texture)", glGetError() == GL_NO_ERROR);

    unsigned char pixel[4] = {0, 0, 0, 0};
    glReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    Check("glReadPixels from the default framebuffer", glGetError() == GL_NO_ERROR);
    std::printf("    sampled shadow depth (0..255) = %u\n", pixel[0]);

    // gl_FragDepth = 0.5 -> 0.5 * 255 = 127.5 ~= 128.
    const bool depthOk = pixel[0] >= 124 && pixel[0] <= 132;
    Check("sampler2D read back the shadow-cast depth (0.5)", depthOk);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteProgram(depthProgram);
    glDeleteProgram(sampleProgram);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &depthTexture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "shadow_depth_only_test: FAILED\n");
        return 1;
    }
    std::printf("shadow_depth_only_test: PASSED\n");
    return 0;
}
