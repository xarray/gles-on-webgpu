// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Verifies that array uniforms in the default block survive the trip to a WGSL
// uniform buffer: osgVerse's deferred pipeline passes `uniform mat4
// GBufferMatrices[4]` and `vec2 InvLevelSizes[4]` with a single
// glUniformMatrix4fv(..., count = 4) / glUniform2fv(..., count = 4) call.
//
// Each array element is given a distinct value so that a wrong element stride or
// offset shows up as a wrong colour, not just as a compile error.  This pins
// down the "default-block uniform arrays" item of P1 in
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

// For calls where the only expectation is "no GL error"; sampling glGetError() here (instead of in
// an argument) keeps the real error visible in the report.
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

// Reads a non-zero element of a vec4 array and the last element of a mat4 array (element 15, i.e.
// column 3 component 3).  A wrong array element stride in the uniform buffer would fetch a
// different element and produce a different colour.
const char *kFragmentShader = R"(#version 300 es
precision highp float;
uniform mat4 uMatrices[4];
uniform vec4 uColors[4];
layout(location = 0) out vec4 outColor;
void main()
{
    // uColors[2] is (1, 0, 0, 1) and uMatrices[i][3][3] is 0.1 * (i + 1).
    outColor = vec4(uColors[2].rgb, uMatrices[3][3][3]);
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

    GLuint vs      = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs      = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    Check("program with uniform arrays links", linked == GL_TRUE);
    if (gFailed)
    {
        char log[2048] = {0};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "link log:\n%s\n", log);
        return 1;
    }

    GLint matrixLocation = glGetUniformLocation(program, "uMatrices");
    GLint colorLocation  = glGetUniformLocation(program, "uColors");
    Check("uMatrices location", matrixLocation >= 0);
    Check("uColors location", colorLocation >= 0);

    // glUniform* needs the program to be current.
    glUseProgram(program);
    CheckNoError("glUseProgram");

    // Element i of the mat4 array carries a distinct column-3 component-3 value, 0.1 * (i + 1), so
    // that reading the wrong array element is visible: element 3 is 0.4 while element 0 is 0.1.
    // The data is column-major, so [3][3] (element 15) is the last float of each 16-float matrix.
    GLfloat matrices[16 * 4] = {};
    for (int element = 0; element < 4; ++element)
    {
        GLfloat *matrix = matrices + 16 * element;
        matrix[0]       = 1.0f;
        matrix[5]       = 1.0f;
        matrix[10]      = 1.0f;
        matrix[15]      = 0.1f * static_cast<GLfloat>(element) + 0.1f;
    }
    glUniformMatrix4fv(matrixLocation, 4, GL_FALSE, matrices);

    GLfloat colors[4 * 4] = {
        0.0f, 0.0f, 1.0f, 1.0f,  // [0]
        0.0f, 1.0f, 0.0f, 1.0f,  // [1]
        1.0f, 0.0f, 0.0f, 1.0f,  // [2] -- the one the shader reads
        1.0f, 1.0f, 0.0f, 1.0f,  // [3]
    };
    glUniform4fv(colorLocation, 4, colors);
    CheckNoError("glUniformMatrix4fv / glUniform4fv with count = 4");

    glViewport(0, 0, 16, 16);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    CheckNoError("draw with array uniforms");

    unsigned char pixel[4] = {0, 0, 0, 0};
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    CheckNoError("glReadPixels");
    std::printf("    pixel = %u %u %u %u\n", pixel[0], pixel[1], pixel[2], pixel[3]);

    // uColors[2] = (1, 0, 0) and uMatrices[3][3][3] = 0.4 -> alpha 0.4 * 255 = 102.
    Check("vec4 array element 2 read back", pixel[0] >= 250 && pixel[1] <= 5 && pixel[2] <= 5);
    Check("mat4 array element 3 read back", pixel[3] >= 97 && pixel[3] <= 107);

    glDeleteProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "uniform_array_test: FAILED\n");
        return 1;
    }
    std::printf("uniform_array_test: PASSED\n");
    return 0;
}
