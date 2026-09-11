// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Offscreen geometry + texture test.
//
// It renders into a pbuffer with plain OpenGL ES 3.0 and verifies the result by
// reading pixels back, so geometry submission (vertex buffers, vertex
// attributes, glDrawArrays) and texture sampling can be checked without a
// window or a human looking at the screen.
//
//   1. a solid-quad program  -> verifies vertex attributes + the draw call
//   2. a textured-quad program -> verifies sampler2D + texture upload
//
// Colors are checked at the four quadrant centres of a 64x64 target, which also
// pins down the orientation of the rendered geometry.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cstdio>
#include <cstdlib>

namespace
{

constexpr int kSize = 64;

int gFailed = 0;

void Check(const char *what, bool ok)
{
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       EGL error 0x%04x, GL error 0x%04x\n", eglGetError(), glGetError());
        gFailed = 1;
    }
}

GLuint CompileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE)
    {
        char log[4096] = {};
        glGetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "shader compile failed:\n%s\n", log);
        std::exit(EXIT_FAILURE);
    }
    return shader;
}

GLuint BuildProgram(const char *vertexSource, const char *fragmentSource)
{
    GLuint vertexShader   = CompileShader(GL_VERTEX_SHADER, vertexSource);
    GLuint fragmentShader = CompileShader(GL_FRAGMENT_SHADER, fragmentSource);

    GLuint program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        char log[4096] = {};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "program link failed:\n%s\n", log);
        std::exit(EXIT_FAILURE);
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    return program;
}

// A quad covering the whole viewport, as interleaved position.xy + uv.
// Texture coordinate v grows upwards, matching GL's bottom-left origin.
//
// Note: the backend does not implement GL_TRIANGLE_FAN (ContextWgpu rejects it
// in every draw entry point), so the quad is expressed as two GL_TRIANGLES.
GLuint CreateQuadVertexArray()
{
    const GLfloat vertices[] = {
        // x      y      u     v
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,

        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };

    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
                          reinterpret_cast<const void *>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
                          reinterpret_cast<const void *>(2 * sizeof(GLfloat)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vao;
}

// A 2x2 texture with four distinct colors.
GLuint CreateIdentityTexture()
{
    // (u, v) -> color
    const unsigned char texels[2][2][4] = {
        // v = 0 row (bottom)
        {{255, 0, 0, 255}, {0, 255, 0, 255}},
        // v = 1 row (top)
        {{0, 0, 255, 255}, {255, 255, 0, 255}},
    };

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

void ReadPixel(int x, int y, unsigned char out[4])
{
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

bool CloseTo(const unsigned char pixel[4], int r, int g, int b, int tolerance = 4)
{
    return pixel[0] >= r - tolerance && pixel[0] <= r + tolerance &&
           pixel[1] >= g - tolerance && pixel[1] <= g + tolerance &&
           pixel[2] >= b - tolerance && pixel[2] <= b + tolerance;
}

void PrintPixel(const char *label, const unsigned char pixel[4])
{
    std::printf("    %-22s RGBA = %3u %3u %3u %3u\n", label, pixel[0], pixel[1], pixel[2],
                pixel[3]);
}

const char kVertexShader[] = R"(#version 300 es
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aTexCoord;

uniform float uAngle;

out vec2 vTexCoord;

void main()
{
    float c = cos(uAngle);
    float s = sin(uAngle);
    vec2 rotated = mat2(c, -s, s, c) * aPosition;

    vTexCoord   = aTexCoord;
    gl_Position = vec4(rotated, 0.0, 1.0);
}
)";

const char kTexturedFragmentShader[] = R"(#version 300 es
precision mediump float;

in vec2 vTexCoord;

uniform sampler2D uTexture;

out vec4 fragColor;

void main()
{
    fragColor = texture(uTexture, vTexCoord);
}
)";

const char kSolidFragmentShader[] = R"(#version 300 es
precision mediump float;

uniform vec4 uColor;

out vec4 fragColor;

void main()
{
    fragColor = uColor;
}
)";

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
    if (gFailed)
    {
        return 1;
    }

    EGLint major = 0;
    EGLint minor = 0;
    Check("eglInitialize", eglInitialize(display, &major, &minor) == EGL_TRUE);
    Check("eglBindAPI(OpenGL ES)", eglBindAPI(EGL_OPENGL_ES_API) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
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
        return 1;
    }

    const EGLint pbufferAttribs[] = {
        EGL_WIDTH,  kSize,
        EGL_HEIGHT, kSize,
        EGL_NONE,
    };
    EGLSurface surface = eglCreatePbufferSurface(display, config, pbufferAttribs);
    Check("eglCreatePbufferSurface", surface != EGL_NO_SURFACE);

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE,
    };
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    Check("eglCreateContext(GL ES 3)", context != EGL_NO_CONTEXT);
    if (gFailed)
    {
        return 1;
    }

    Check("eglMakeCurrent", eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }

    std::printf("    GL_VERSION  : %s\n", glGetString(GL_VERSION));
    std::printf("    GL_RENDERER : %s\n", glGetString(GL_RENDERER));

    glViewport(0, 0, kSize, kSize);
    GLuint vao = CreateQuadVertexArray();
    Check("vertex array setup", glGetError() == GL_NO_ERROR);

    // ---------------------------------------------------------------- step 1 --
    // Solid color quad: isolates vertex attributes, the draw call and the
    // uniform path from texturing.
    const unsigned char kSolid[4] = {25, 200, 120, 255};

    GLuint solidProgram = BuildProgram(kVertexShader, kSolidFragmentShader);
    GLint solidAngle    = glGetUniformLocation(solidProgram, "uAngle");
    GLint solidColor    = glGetUniformLocation(solidProgram, "uColor");
    Check("solid program uniforms located", solidAngle >= 0 && solidColor >= 0);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(solidProgram);
    glUniform1f(solidAngle, 0.0f);
    glUniform4f(solidColor, kSolid[0] / 255.0f, kSolid[1] / 255.0f, kSolid[2] / 255.0f, 1.0f);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glFinish();

    Check("glDrawArrays(GL_TRIANGLES) reported no error", glGetError() == GL_NO_ERROR);

    unsigned char center[4] = {};
    ReadPixel(kSize / 2, kSize / 2, center);
    PrintPixel("solid centre", center);
    Check("solid quad covered the centre", CloseTo(center, kSolid[0], kSolid[1], kSolid[2]));

    unsigned char corner[4] = {};
    ReadPixel(2, 2, corner);
    Check("quad covered the whole viewport", CloseTo(corner, kSolid[0], kSolid[1], kSolid[2]));

    // ---------------------------------------------------------------- step 2 --
    // Textured quad: samples a 2x2 texture with four distinct colors, so the
    // four quadrant centres also confirm the orientation of the geometry.
    GLuint texture         = CreateIdentityTexture();
    GLuint texturedProgram = BuildProgram(kVertexShader, kTexturedFragmentShader);
    GLint texturedAngle    = glGetUniformLocation(texturedProgram, "uAngle");
    GLint texturedSampler  = glGetUniformLocation(texturedProgram, "uTexture");
    Check("textured program uniforms located", texturedAngle >= 0 && texturedSampler >= 0);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(texturedProgram);
    glUniform1f(texturedAngle, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(texturedSampler, 0);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glFinish();

    Check("textured glDrawArrays reported no error", glGetError() == GL_NO_ERROR);

    struct Quadrant
    {
        const char *label;
        int x;
        int y;
        int r;
        int g;
        int b;
    };
    const Quadrant quadrants[] = {
        {"bottom-left  (texel 0,0)", 16, 16, 255, 0, 0},
        {"bottom-right (texel 1,0)", 48, 16, 0, 255, 0},
        {"top-left     (texel 0,1)", 16, 48, 0, 0, 255},
        {"top-right    (texel 1,1)", 48, 48, 255, 255, 0},
    };

    for (const Quadrant &quadrant : quadrants)
    {
        unsigned char pixel[4] = {};
        ReadPixel(quadrant.x, quadrant.y, pixel);
        PrintPixel(quadrant.label, pixel);
        Check(quadrant.label, CloseTo(pixel, quadrant.r, quadrant.g, quadrant.b));
    }

    // --------------------------------------------------------------- clean up --
    glDeleteTextures(1, &texture);
    glDeleteProgram(solidProgram);
    glDeleteProgram(texturedProgram);
    glBindVertexArray(0);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "textured_quad_test: FAILED\n");
        return 1;
    }
    std::printf("textured_quad_test: PASSED\n");
    return 0;
}
