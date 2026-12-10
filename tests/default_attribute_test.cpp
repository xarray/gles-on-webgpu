// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Default (disabled) vertex attribute test.  osgVerse's shaders read attributes such as
// osg_Color and osg_MultiTexCoord1 unconditionally, while a model may not supply those arrays; GL
// then feeds the current generic value (glVertexAttrib4f and friends) to the shader.  WebGPU has
// no constant vertex attributes, so the backend binds a 16-byte element with arrayStride 0.
//
// The test draws a full-screen triangle whose vertex shader reads location 1 while only location 0
// is enabled, twice with different current values in the same frame, and then once through an
// integer attribute, which has to produce an Sint32x4 slot instead of Float32x4.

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

const char *kPositionOnlyVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPosition;
void main()
{
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

// Reads a location the vertex array never enables, as a float attribute.
const char *kFloatAttributeVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec4 aColor;
out vec4 vColor;
void main()
{
    vColor      = aColor;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

// Same, but as an integer attribute: its current value goes through glVertexAttribI4i and the
// WebGPU slot has to be Sint32x4.
const char *kIntAttributeVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPosition;
layout(location = 1) in ivec4 aColor;
out vec4 vColor;
void main()
{
    vColor      = vec4(aColor) / 255.0;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

const char *kFragmentShader = R"(#version 300 es
precision highp float;
in vec4 vColor;
layout(location = 0) out vec4 outColor;
void main()
{
    outColor = vColor;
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

constexpr GLsizei kSize = 16;

void ReadCentre(unsigned char out[4])
{
    glReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

bool CloseTo(const unsigned char pixel[4], int r, int g, int b, int tolerance = 2)
{
    return std::abs(static_cast<int>(pixel[0]) - r) <= tolerance &&
           std::abs(static_cast<int>(pixel[1]) - g) <= tolerance &&
           std::abs(static_cast<int>(pixel[2]) - b) <= tolerance;
}

void DrawFullScreenTriangle()
{
    glDrawArrays(GL_TRIANGLES, 0, 3);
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

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kSize, kSize);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    Check("framebuffer complete",
          glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    // Only location 0 is enabled; location 1 stays disabled and therefore reads the current value.
    const GLfloat vertices[] = {-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    GLuint vbo               = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(GLfloat), 0);
    Check("vertex array with only location 0 enabled", glGetError() == GL_NO_ERROR);

    GLuint floatProgram = BuildProgram(kFloatAttributeVertexShader, kFragmentShader);
    GLuint intProgram   = BuildProgram(kIntAttributeVertexShader, kFragmentShader);
    Check("both programs link", floatProgram != 0 && intProgram != 0);
    if (gFailed)
    {
        return 1;
    }

    glViewport(0, 0, kSize, kSize);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // --- float current value, changed between two draws -------------------------
    glUseProgram(floatProgram);
    glVertexAttrib4f(1, 1.0f, 0.0f, 0.0f, 1.0f);
    DrawFullScreenTriangle();
    Check("draw with a red default attribute", glGetError() == GL_NO_ERROR);

    unsigned char pixel[4] = {0, 0, 0, 0};
    ReadCentre(pixel);
    Check("default attribute supplied red", CloseTo(pixel, 255, 0, 0));

    glVertexAttrib4f(1, 0.0f, 1.0f, 0.0f, 1.0f);
    DrawFullScreenTriangle();
    Check("draw after changing the default attribute", glGetError() == GL_NO_ERROR);
    ReadCentre(pixel);
    Check("changed default attribute supplied green", CloseTo(pixel, 0, 255, 0));

    // --- integer current value (Sint32x4 slot) ---------------------------------
    glUseProgram(intProgram);
    glVertexAttribI4i(1, 0, 0, 255, 255);
    DrawFullScreenTriangle();
    Check("draw with an integer default attribute", glGetError() == GL_NO_ERROR);
    ReadCentre(pixel);
    Check("integer default attribute supplied blue", CloseTo(pixel, 0, 0, 255));

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteProgram(floatProgram);
    glDeleteProgram(intProgram);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &texture);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "default_attribute_test: FAILED\n");
        return 1;
    }
    std::printf("default_attribute_test: PASSED\n");
    return 0;
}
