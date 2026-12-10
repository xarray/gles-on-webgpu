// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Regression test for the default-uniform arena (P2).  The backend no longer creates a uniform
// buffer and a bind group per uniform change: programs bump-allocate their per-stage uniform blocks
// into one buffer owned by the context and bind them with dynamic offsets.  What can go wrong there
// is (a) two programs interleaved inside one render pass reading each other's blocks and (b) blocks
// not being re-uploaded after a submit resets the arena.
//
// So: alternate two programs, eight draws, each into its own scissor band with different uniforms,
// for three frames (each frame ends in glReadPixels, i.e. a submit), and check every band.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{

int gFailed = 0;

void Check(const char *what, bool ok)
{
    // Sample the error before printing so a failure reports the error raised by the tested call.
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       GL error 0x%04x\n", error);
        gFailed = 1;
    }
}

const char *kVertexShader = R"(#version 300 es
uniform float uScaleY;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    gl_Position.y *= uScaleY;
}
)";

// Program A: one vec4 plus one float in the default block.
const char *kFragmentShaderA = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
layout(location = 0) out vec4 outColor;
void main()
{
    outColor = uColor;
}
)";

// Program B: a different block size, so its minBindingSize and dynamic offset differ from A's.
const char *kFragmentShaderB = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
uniform float uExtra;
layout(location = 0) out vec4 outColor;
void main()
{
    outColor = uColor + vec4(uExtra);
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

GLuint BuildProgram(const char *fragmentSource)
{
    GLuint vs      = CompileShader(GL_VERTEX_SHADER, kVertexShader);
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

constexpr int kSize       = 16;
constexpr int kDraws      = 8;
constexpr int kBandHeight = kSize / kDraws;

void ExpectedColor(int draw, unsigned char out[4])
{
    out[0] = static_cast<unsigned char>(draw * 30);
    out[1] = static_cast<unsigned char>(255 - draw * 25);
    out[2] = static_cast<unsigned char>(draw * 15);
    out[3] = 255;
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

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kSize, kSize);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    Check("framebuffer complete",
          glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    GLuint programA = BuildProgram(kFragmentShaderA);
    GLuint programB = BuildProgram(kFragmentShaderB);
    Check("two programs link", programA != 0 && programB != 0);
    if (gFailed)
    {
        return 1;
    }

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);

    glViewport(0, 0, kSize, kSize);
    glEnable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    // Three frames: each one ends with a glReadPixels, which submits the command buffer and resets
    // the arena, so the second and third frame only pass because the blocks are uploaded again.
    for (int frame = 0; frame < 3; ++frame)
    {
        glClear(GL_COLOR_BUFFER_BIT);
        for (int draw = 0; draw < kDraws; ++draw)
        {
            // Alternate the two programs so their uniform blocks interleave in the arena.
            GLuint program = (draw % 2 == 0) ? programA : programB;
            glUseProgram(program);

            unsigned char color[4];
            ExpectedColor(draw, color);
            const GLfloat rgba[4] = {color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f,
                                     color[3] / 255.0f};
            glUniform4fv(glGetUniformLocation(program, "uColor"), 1, rgba);
            glUniform1f(glGetUniformLocation(program, "uScaleY"), 1.0f);
            if (program == programB)
            {
                glUniform1f(glGetUniformLocation(program, "uExtra"), 0.0f);
            }

            glScissor(0, draw * kBandHeight, kSize, kBandHeight);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        Check("drawing eight uniform-changing draws", glGetError() == GL_NO_ERROR);

        unsigned char pixels[kSize * kSize * 4] = {};
        glReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        const GLenum readError = glGetError();
        Check("glReadPixels from the FBO", readError == GL_NO_ERROR);
        if (gFailed)
        {
            return 1;
        }

        bool ok = true;
        for (int draw = 0; draw < kDraws; ++draw)
        {
            unsigned char expected[4];
            ExpectedColor(draw, expected);
            const int y                     = draw * kBandHeight + kBandHeight / 2;
            const unsigned char *pixel      = pixels + 4 * (y * kSize + kSize / 2);
            for (int channel = 0; channel < 4; ++channel)
            {
                if (std::abs(static_cast<int>(pixel[channel]) - expected[channel]) > 2)
                {
                    std::printf("       frame %d band %d channel %d: %u != %u\n", frame, draw,
                                channel, pixel[channel], expected[channel]);
                    ok = false;
                }
            }
        }
        Check("every band got its own draw's uniforms", ok);
    }

    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteProgram(programA);
    glDeleteProgram(programB);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &texture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "uniform_arena_test: FAILED\n");
        return 1;
    }
    std::printf("uniform_arena_test: PASSED\n");
    return 0;
}
