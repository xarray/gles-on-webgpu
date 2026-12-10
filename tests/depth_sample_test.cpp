// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// End-to-end depth-sampling test: renders a scene into an FBO whose depth
// attachment is a depth *texture*, then binds that texture to a regular
// `sampler2D` and samples it in a second pass.
//
// WebGPU can only expose a depth texture to shaders as `texture_depth_2d`, so a
// GL sampler2D cannot sample it directly. The backend keeps a companion
// rgba16float mirror in sync with the depth attachment and binds that instead
// (P0-1 of TODO_DEFERRED_PIPELINE.md). This test pins that mechanism down.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>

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

const char *kVertexShader = R"(#version 300 es
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Writes a known window-space depth (0.25) and a colour.
const char *kWriteDepthFragmentShader = R"(#version 300 es
precision highp float;
layout(location = 0) out vec4 outColor;
void main()
{
    gl_FragDepth = 0.25;
    outColor = vec4(1.0, 0.0, 0.0, 1.0);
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
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragmentShaderSource);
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
    Check("eglMakeCurrent", eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    const GLsizei kSize = 16;

    GLuint colorTexture = 0;
    glGenTextures(1, &colorTexture);
    glBindTexture(GL_TEXTURE_2D, colorTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kSize, kSize);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    // The depth attachment is a texture (not a renderbuffer) so it can be sampled.
    GLuint depthTexture = 0;
    glGenTextures(1, &depthTexture);
    glBindTexture(GL_TEXTURE_2D, depthTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, kSize, kSize);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    Check("depth texture creation", glGetError() == GL_NO_ERROR);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthTexture,
                           0);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    std::printf("    framebuffer status 0x%04x\n", status);
    Check("depth-texture framebuffer is complete", status == GL_FRAMEBUFFER_COMPLETE);

    GLuint writeProgram = BuildProgram(kWriteDepthFragmentShader);
    Check("write-depth program links", writeProgram != 0);
    GLuint sampleProgram = BuildProgram(kSampleDepthFragmentShader);
    Check("sample-depth program links", sampleProgram != 0);
    if (gFailed)
    {
        return 1;
    }

    // --- Pass 1: render into the FBO, writing a known depth -----------------
    glViewport(0, 0, kSize, kSize);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    glUseProgram(writeProgram);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    Check("pass 1 draw (depth texture attachment)", glGetError() == GL_NO_ERROR);

    // Force the render pass to end, refreshing the depth mirror (P0-1).
    glFinish();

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
    Check("pass 2 draw (sampling the depth texture)", glGetError() == GL_NO_ERROR);

    unsigned char pixel[4] = {0, 0, 0, 0};
    glReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    Check("glReadPixels from the default framebuffer", glGetError() == GL_NO_ERROR);
    std::printf("    sampled depth (0..255) = %u\n", pixel[0]);

    // gl_FragDepth = 0.25 -> 0.25 * 255 = 63.75 ~= 64. A value near 0 would mean
    // the sample missed (the mirror was empty) and 255 the clear value leaked
    // through, so the tolerance stays tight.
    const bool depthOk = pixel[0] >= 60 && pixel[0] <= 68;
    Check("sampler2D read back the rendered depth (0.25)", depthOk);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteProgram(writeProgram);
    glDeleteProgram(sampleProgram);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &colorTexture);
    glDeleteTextures(1, &depthTexture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "depth_sample_test: FAILED\n");
        return 1;
    }
    std::printf("depth_sample_test: PASSED\n");
    return 0;
}
