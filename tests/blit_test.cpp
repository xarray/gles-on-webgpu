// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// glBlitFramebuffer coverage for the three paths FramebufferWgpu implements:
//
//   * the direct texture copy (source and destination geometry + format match),
//   * the shader pass when the sizes differ (scaled blit),
//   * the shader pass when the formats differ (RGBA8 -> RGBA16F).
//
// The test never hard-codes the framebuffer orientation: it reads the source
// texture back first and asserts that a 2x scaled blit maps source texel (x, y)
// to destination texels (2x, 2y), (2x+1, 2y) and so on.  That way it verifies the
// blit itself, not whatever y convention the backend picked.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{

int gFailed = 0;

void Check(const char *what, bool ok)
{
    // Read the error before printing: glGetError() evaluated as an argument to a second call would
    // otherwise be sampled after the printing and hide the error raised by the call under test.
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       GL error 0x%04x\n", error);
        gFailed = 1;
    }
}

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

GLuint BuildProgram(const char *vertexSource, const char *fragmentSource)
{
    GLuint vs      = CompileShader(GL_VERTEX_SHADER, vertexSource);
    GLuint fs      = CompileShader(GL_FRAGMENT_SHADER, fragmentSource);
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

const char kPatternVertexShader[] = R"(#version 300 es
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec4 aColor;
out vec4 vColor;
void main()
{
    vColor      = aColor;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

const char kPatternFragmentShader[] = R"(#version 300 es
precision highp float;
in vec4 vColor;
layout(location = 0) out vec4 outColor;
void main()
{
    outColor = vColor;
}
)";

// One quad per source texel, so the source image is a grid of 4x4 distinct colours.
constexpr GLsizei kSrcSize = 4;
constexpr GLsizei kDstSize = 8;

GLuint CreatePatternVertexArray()
{
    // 4x4 cells covering the whole NDC range, one flat colour per cell.
    struct Vertex
    {
        GLfloat x, y;
        GLfloat r, g, b, a;
    };

    Vertex vertices[4 * 4 * 6];
    int next = 0;
    const float cell = 2.0f / static_cast<float>(kSrcSize);
    for (int y = 0; y < kSrcSize; ++y)
    {
        for (int x = 0; x < kSrcSize; ++x)
        {
            const float x0 = -1.0f + cell * static_cast<float>(x);
            const float x1 = x0 + cell;
            const float y0 = -1.0f + cell * static_cast<float>(y);
            const float y1 = y0 + cell;
            const GLfloat r = static_cast<GLfloat>(x * 60) / 255.0f;
            const GLfloat g = static_cast<GLfloat>(y * 60) / 255.0f;
            const GLfloat b = 30.0f / 255.0f;

            const Vertex quad[6] = {
                {x0, y0, r, g, b, 1.0f}, {x1, y0, r, g, b, 1.0f}, {x1, y1, r, g, b, 1.0f},
                {x0, y0, r, g, b, 1.0f}, {x1, y1, r, g, b, 1.0f}, {x0, y1, r, g, b, 1.0f},
            };
            for (const Vertex &vertex : quad)
            {
                vertices[next++] = vertex;
            }
        }
    }

    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void *>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void *>(2 * sizeof(GLfloat)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vao;
}

GLuint CreateColorTexture(GLenum internalFormat, GLsizei size)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, internalFormat, size, size);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

GLuint CreateFramebuffer(GLuint colorTexture)
{
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0);
    const GLenum drawBuffer = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &drawBuffer);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        std::fprintf(stderr, "framebuffer 0x%04x is incomplete\n",
                     glCheckFramebufferStatus(GL_FRAMEBUFFER));
        std::exit(EXIT_FAILURE);
    }
    return fbo;
}

void ReadFramebufferPixels(GLuint fbo, GLsizei size, GLenum type, void *pixels)
{
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, size, size, GL_RGBA, type, pixels);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// Blits the whole source framebuffer into the destination framebuffer, scaling
// the source to `dstSize`.
void BlitFramebuffer(GLuint srcFbo, GLsizei srcSize, GLuint dstFbo, GLsizei dstSize, GLenum filter)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
    glViewport(0, 0, dstSize, dstSize);
    glBlitFramebuffer(0, 0, srcSize, srcSize, 0, 0, dstSize, dstSize, GL_COLOR_BUFFER_BIT, filter);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// A 2x nearest blit must copy source texel (x, y) into the 2x2 destination block
// that starts at (2x, 2y).
bool ScaledBlitMatches(const unsigned char *src, GLsizei srcSize, const unsigned char *dst)
{
    bool ok = true;
    for (GLsizei y = 0; y < srcSize; ++y)
    {
        for (GLsizei x = 0; x < srcSize; ++x)
        {
            const unsigned char *expected = src + 4 * (y * srcSize + x);
            for (int dy = 0; dy < 2; ++dy)
            {
                for (int dx = 0; dx < 2; ++dx)
                {
                    const unsigned char *actual =
                        dst + 4 * ((2 * y + dy) * (2 * srcSize) + (2 * x + dx));
                    for (int c = 0; c < 4; ++c)
                    {
                        if (std::abs(static_cast<int>(actual[c]) - expected[c]) > 1)
                        {
                            std::printf("       mismatch at (%d,%d) channel %d: %u != %u\n",
                                        2 * x + dx, 2 * y + dy, c, actual[c], expected[c]);
                            ok = false;
                        }
                    }
                }
            }
        }
    }
    return ok;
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
    EGLContext context            = eglCreateContext(display, config, EGL_NO_CONTEXT,
                                                     contextAttribs);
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

    // --- Build the source image ------------------------------------------------
    GLuint srcTexture = CreateColorTexture(GL_RGBA8, kSrcSize);
    GLuint srcFbo     = CreateFramebuffer(srcTexture);
    Check("source framebuffer complete", glGetError() == GL_NO_ERROR);

    GLuint program = BuildProgram(kPatternVertexShader, kPatternFragmentShader);
    Check("pattern program links", program != 0);

    GLuint vao = CreatePatternVertexArray();
    glBindFramebuffer(GL_FRAMEBUFFER, srcFbo);
    glViewport(0, 0, kSrcSize, kSrcSize);
    glUseProgram(program);
    glBindVertexArray(vao);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 4 * 4 * 6);
    glFinish();
    Check("drawing the 4x4 source pattern", glGetError() == GL_NO_ERROR);
    if (gFailed)
    {
        return 1;
    }

    unsigned char srcPixels[kSrcSize * kSrcSize * 4] = {};
    ReadFramebufferPixels(srcFbo, kSrcSize, GL_UNSIGNED_BYTE, srcPixels);
    Check("glReadPixels of the source framebuffer", glGetError() == GL_NO_ERROR);

    // --- Case 1: same size and format -> direct copy ----------------------------
    {
        GLuint dstTexture = CreateColorTexture(GL_RGBA8, kSrcSize);
        GLuint dstFbo     = CreateFramebuffer(dstTexture);

        BlitFramebuffer(srcFbo, kSrcSize, dstFbo, kSrcSize, GL_NEAREST);
        Check("1:1 glBlitFramebuffer (direct copy path)", glGetError() == GL_NO_ERROR);

        unsigned char dstPixels[kSrcSize * kSrcSize * 4] = {};
        ReadFramebufferPixels(dstFbo, kSrcSize, GL_UNSIGNED_BYTE, dstPixels);
        Check("1:1 blit copied the source unchanged",
              std::memcmp(srcPixels, dstPixels, sizeof(srcPixels)) == 0);

        glDeleteFramebuffers(1, &dstFbo);
        glDeleteTextures(1, &dstTexture);
    }

    // --- Case 2: 2x nearest, identical format -> shader pass --------------------
    {
        GLuint dstTexture = CreateColorTexture(GL_RGBA8, kDstSize);
        GLuint dstFbo     = CreateFramebuffer(dstTexture);

        BlitFramebuffer(srcFbo, kSrcSize, dstFbo, kDstSize, GL_NEAREST);
        Check("2x glBlitFramebuffer (shader path, same format)", glGetError() == GL_NO_ERROR);

        unsigned char dstPixels[kDstSize * kDstSize * 4] = {};
        ReadFramebufferPixels(dstFbo, kDstSize, GL_UNSIGNED_BYTE, dstPixels);
        Check("2x nearest blit scaled every source texel", ScaledBlitMatches(srcPixels, kSrcSize,
                                                                            dstPixels));

        glDeleteFramebuffers(1, &dstFbo);
        glDeleteTextures(1, &dstTexture);
    }

    // --- Case 3: 2x nearest, RGBA8 -> RGBA16F -> shader pass with format conversion --
    {
        GLuint dstTexture = CreateColorTexture(GL_RGBA16F, kDstSize);
        GLuint dstFbo     = CreateFramebuffer(dstTexture);

        BlitFramebuffer(srcFbo, kSrcSize, dstFbo, kDstSize, GL_NEAREST);
        Check("2x glBlitFramebuffer RGBA8 -> RGBA16F (shader path, other format)",
              glGetError() == GL_NO_ERROR);

        GLfloat dstPixels[kDstSize * kDstSize * 4] = {};
        ReadFramebufferPixels(dstFbo, kDstSize, GL_FLOAT, dstPixels);
        Check("glReadPixels(GL_FLOAT) of the RGBA16F destination",
              glGetError() == GL_NO_ERROR);

        bool ok      = true;
        const float tolerance = 1.0f / 255.0f + 1e-4f;
        for (GLsizei y = 0; y < kSrcSize; ++y)
        {
            for (GLsizei x = 0; x < kSrcSize; ++x)
            {
                const unsigned char *expected = srcPixels + 4 * (y * kSrcSize + x);
                const GLfloat *actual =
                    dstPixels + 4 * ((2 * y) * kDstSize + (2 * x));
                for (int c = 0; c < 4; ++c)
                {
                    const float expectedValue = static_cast<float>(expected[c]) / 255.0f;
                    if (std::fabs(actual[c] - expectedValue) > tolerance)
                    {
                        std::printf("       mismatch at (%d,%d) channel %d: %g != %g\n", 2 * x,
                                    2 * y, c, actual[c], expectedValue);
                        ok = false;
                    }
                }
            }
        }
        Check("RGBA16F blit preserved the source colours", ok);

        glDeleteFramebuffers(1, &dstFbo);
        glDeleteTextures(1, &dstTexture);
    }

    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(program);
    glDeleteFramebuffers(1, &srcFbo);
    glDeleteTextures(1, &srcTexture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "blit_test: FAILED\n");
        return 1;
    }
    std::printf("blit_test: PASSED\n");
    return 0;
}
