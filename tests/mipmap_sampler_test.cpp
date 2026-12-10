// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Mipmapped sampling: builds a 3-level texture with a distinct colour per level,
// samples it with textureLod() through a LINEAR/NEAREST_MIPMAP_* sampler, and
// checks that the requested level is what comes back.
//
// osgVerse's deferred pipeline sets LINEAR_MIPMAP_LINEAR on every sampled buffer
// and uses textureLod() in its IBL prefilter, so the sampler descriptors have to
// cover the mipmap filter modes as well as the LOD clamp emulation of plain
// NEAREST/LINEAR.  This pins down the "sampler combinations" item of P1 in
// TODO_DEFERRED_PIPELINE.md.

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
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       GL error 0x%04x\n", error);
        gFailed = 1;
    }
}

void CheckNoError(const char *what)
{
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", error == GL_NO_ERROR ? " ok " : "FAIL", what);
    if (error != GL_NO_ERROR)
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

// Explicit LOD so the result does not depend on derivatives.
const char *kFragmentShader = R"(#version 300 es
precision highp float;
uniform sampler2D uTexture;
uniform float uLod;
layout(location = 0) out vec4 outColor;
void main()
{
    outColor = textureLod(uTexture, vec2(0.5, 0.5), uLod);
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
    EGLSurface surface            = eglCreatePbufferSurface(display, config, pbufferAttribs);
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

    // Three mip levels with a distinct solid colour each: red, green, blue.
    const int kLevelSize[3]   = {4, 2, 1};
    const int kLevelChannel[3] = {0, 1, 2};  // R, G, B

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexStorage2D(GL_TEXTURE_2D, 3, GL_RGBA8, 4, 4);
    CheckNoError("glTexStorage2D with 3 mip levels");

    for (int level = 0; level < 3; ++level)
    {
        unsigned char image[4 * 4 * 4];
        for (int i = 0; i < kLevelSize[level] * kLevelSize[level]; ++i)
        {
            image[i * 4 + 0] = 0;
            image[i * 4 + 1] = 0;
            image[i * 4 + 2] = 0;
            image[i * 4 + 3] = 255;
            image[i * 4 + kLevelChannel[level]] = 255;
        }
        glTexSubImage2D(GL_TEXTURE_2D, level, 0, 0, kLevelSize[level], kLevelSize[level], GL_RGBA,
                        GL_UNSIGNED_BYTE, image);
        CheckNoError("glTexSubImage2D for a mip level");
    }

    // NEAREST_MIPMAP_NEAREST turns textureLod(lod) into "pick level round(lod)", which makes the
    // expected colour exact instead of a blend.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 2);

    GLuint vs      = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs      = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    Check("textureLod program links", linked == GL_TRUE);
    if (gFailed)
    {
        char log[2048] = {0};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "link log:\n%s\n", log);
        return 1;
    }

    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "uTexture"), 0);
    GLint lodLocation = glGetUniformLocation(program, "uLod");
    Check("uLod location", lodLocation >= 0);

    glViewport(0, 0, 16, 16);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);

    // textureLod(lod) must return exactly the requested mip level's colour.
    const char *kExpected[3] = {"level 0 (red)", "level 1 (green)", "level 2 (blue)"};
    for (int level = 0; level < 3; ++level)
    {
        glUniform1f(lodLocation, static_cast<GLfloat>(level));
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        CheckNoError("draw with textureLod");

        unsigned char pixel[4] = {0, 0, 0, 0};
        glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        CheckNoError("glReadPixels");
        std::printf("    lod %d -> %u %u %u %u\n", level, pixel[0], pixel[1], pixel[2],
                    pixel[3]);

        const unsigned char expectedChannel[3][3] = {
            {255, 0, 0},
            {0, 255, 0},
            {0, 0, 255},
        };
        bool ok = true;
        for (int channel = 0; channel < 3; ++channel)
        {
            const int expected = expectedChannel[level][channel];
            if (pixel[channel] < expected - 2 || pixel[channel] > expected + 2)
            {
                ok = false;
            }
        }
        Check(kExpected[level], ok);
    }

    glDeleteProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glDeleteTextures(1, &texture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "mipmap_sampler_test: FAILED\n");
        return 1;
    }
    std::printf("mipmap_sampler_test: PASSED\n");
    return 0;
}
