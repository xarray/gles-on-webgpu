// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// A windowed GLES example whose backend is WebGPU.
//
// GLFW only creates the window and hands over its native X11 handle. Everything
// else is plain OpenGL ES (vertex attributes, a texture, GLSL shaders, a draw
// call), which gles-on-webgpu implements on top of Dawn/WebGPU.
//
//   +----------+     +-----------------+     +---------+     +--------+
//   |  GLFW    |     |  GLES calls:    |     |  wgpu   |     |  Dawn  |
//   |  window  | --> |  glDrawArrays   | --> | backend | --> | WebGPU |
//   +----------+     +-----------------+     +---------+     +--------+
//        |                                          ^
//        +------------- X11 window handle ----------+
//                (EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE)

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{

constexpr int kWidth  = 800;
constexpr int kHeight = 600;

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

const char kFragmentShader[] = R"(#version 300 es
precision mediump float;

in vec2 vTexCoord;

uniform sampler2D uTexture;

out vec4 fragColor;

void main()
{
    fragColor = texture(uTexture, vTexCoord);
}
)";

void Fail(const char *message)
{
    std::fprintf(stderr, "error: %s\n", message);
    std::exit(EXIT_FAILURE);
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

GLuint BuildProgram()
{
    GLuint vertexShader   = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fragmentShader = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);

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

// A 64x64 checkerboard, generated on the CPU so the example is self-contained.
GLuint CreateCheckerTexture()
{
    constexpr int kSize          = 64;
    constexpr int kCell          = 8;
    std::vector<unsigned char> pixels(kSize * kSize * 4);

    for (int y = 0; y < kSize; ++y)
    {
        for (int x = 0; x < kSize; ++x)
        {
            const bool light = ((x / kCell) + (y / kCell)) % 2 == 0;
            unsigned char *p = &pixels[(y * kSize + x) * 4];
            p[0]             = light ? 235 : 40;
            p[1]             = light ? 120 : 90;
            p[2]             = light ? 60 : 200;
            p[3]             = 255;
        }
    }

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// Builds a quad from a single interleaved vertex buffer: position.xy, uv.
// GL_TRIANGLE_FAN is not implemented by the WebGPU backend, so the quad is two
// GL_TRIANGLES.
GLuint CreateQuadVertexArray()
{
    const GLfloat vertices[] = {
        // x      y      u     v
        -0.6f, -0.6f, 0.0f, 0.0f,
         0.6f, -0.6f, 1.0f, 0.0f,
         0.6f,  0.6f, 1.0f, 1.0f,

        -0.6f, -0.6f, 0.0f, 0.0f,
         0.6f,  0.6f, 1.0f, 1.0f,
        -0.6f,  0.6f, 0.0f, 1.0f,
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

}  // namespace

int main()
{
    // ---------------------------------------------------------------- GLFW ---
    // Force X11: the example uses the X11 window surface path of the backend.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    if (glfwInit() != GLFW_TRUE)
    {
        Fail("glfwInit() failed (is an X11 display available?)");
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // no GL context: we use EGL
    GLFWwindow *window = glfwCreateWindow(kWidth, kHeight, "gles-on-webgpu: GLES over WebGPU",
                                          nullptr, nullptr);
    if (window == nullptr)
    {
        Fail("glfwCreateWindow() failed");
    }

    Display *x11Display = glfwGetX11Display();
    Window x11Window    = glfwGetX11Window(window);
    if (x11Display == nullptr || x11Window == 0)
    {
        Fail("could not obtain the native X11 window (GLFW built without X11 support?)");
    }

    // ----------------------------------------------------------------- EGL ---
    const EGLint displayAttribs[] = {
        EGL_PLATFORM_ANGLE_TYPE_ANGLE,
        EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE,
        EGL_PLATFORM_ANGLE_NATIVE_PLATFORM_TYPE_ANGLE,
        EGL_PLATFORM_X11_EXT,
        EGL_NONE,
    };

    EGLDisplay display = eglGetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, x11Display,
                                                  displayAttribs);
    if (display == EGL_NO_DISPLAY)
    {
        Fail("eglGetPlatformDisplayEXT(WebGPU, X11) returned EGL_NO_DISPLAY");
    }

    EGLint major = 0;
    EGLint minor = 0;
    if (eglInitialize(display, &major, &minor) != EGL_TRUE)
    {
        Fail("eglInitialize() failed");
    }
    std::printf("EGL %d.%d - vendor: %s\n", major, minor, eglQueryString(display, EGL_VENDOR));
    std::printf("EGL_VERSION: %s\n", eglQueryString(display, EGL_VERSION));

    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE)
    {
        Fail("eglBindAPI(EGL_OPENGL_ES_API) failed");
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_DEPTH_SIZE,      24,
        EGL_NONE,
    };

    EGLConfig config      = nullptr;
    EGLint numConfigs     = 0;
    if (eglChooseConfig(display, configAttribs, &config, 1, &numConfigs) != EGL_TRUE ||
        numConfigs < 1)
    {
        Fail("eglChooseConfig() found no EGL_WINDOW_BIT configuration");
    }

    EGLSurface surface = eglCreateWindowSurface(display, config, x11Window, nullptr);
    if (surface == EGL_NO_SURFACE)
    {
        std::fprintf(stderr, "eglCreateWindowSurface() failed (EGL error 0x%04x)\n", eglGetError());
        std::exit(EXIT_FAILURE);
    }

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE,
    };
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT)
    {
        Fail("eglCreateContext() failed");
    }
    if (eglMakeCurrent(display, surface, surface, context) != EGL_TRUE)
    {
        Fail("eglMakeCurrent() failed");
    }

    std::printf("GL_VERSION : %s\n", glGetString(GL_VERSION));
    std::printf("GL_RENDERER: %s\n", glGetString(GL_RENDERER));

    // ------------------------------------------------------------- resources ---
    GLuint program = BuildProgram();
    GLuint texture = CreateCheckerTexture();
    GLuint vao     = CreateQuadVertexArray();

    GLint angleLocation  = glGetUniformLocation(program, "uAngle");
    GLint textureUniform = glGetUniformLocation(program, "uTexture");

    // ----------------------------------------------------------------- loop ---
    while (glfwWindowShouldClose(window) == GLFW_FALSE)
    {
        glfwPollEvents();

        int framebufferWidth  = 0;
        int framebufferHeight = 0;
        glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
        if (framebufferWidth == 0 || framebufferHeight == 0)
        {
            continue;  // minimised
        }

        glViewport(0, 0, framebufferWidth, framebufferHeight);
        glClearColor(0.16f, 0.20f, 0.32f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(program);

        glUniform1f(angleLocation, static_cast<GLfloat>(glfwGetTime()) * 0.6f);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(textureUniform, 0);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        const GLenum error = glGetError();
        if (error != GL_NO_ERROR)
        {
            std::fprintf(stderr, "glGetError() = 0x%04x\n", error);
            break;
        }

        // Present through the WebGPU swap chain.
        eglSwapBuffers(display, surface);
    }

    // --------------------------------------------------------------- clean up ---
    glDeleteVertexArrays(1, &vao);
    glDeleteTextures(1, &texture);
    glDeleteProgram(program);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    glfwDestroyWindow(window);
    glfwTerminate();
    return EXIT_SUCCESS;
}
