// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// End-to-end offscreen test: creates a WebGPU-backed EGL display via
// EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE, renders with plain GLES2 calls into a
// pbuffer, and reads the pixel back.
//
// This exercises the whole stack: EGL front-end -> libANGLE -> wgpu backend ->
// Dawn -> Vulkan (Mesa lvp or a hardware driver).

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES2/gl2.h>

#include <cstdio>
#include <cstdlib>

namespace
{

int gFailed = 0;

void Check(const char *what, bool ok)
{
    std::printf("[%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok)
    {
        std::printf("       EGL error 0x%04x\n", eglGetError());
        gFailed = 1;
    }
}

}  // namespace

int main()
{
    EGLint displayAttribs[] = {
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

    EGLint major = 0;
    EGLint minor = 0;
    Check("eglInitialize", eglInitialize(display, &major, &minor) == EGL_TRUE);
    if (gFailed)
    {
        return 1;
    }
    std::printf("    EGL version %d.%d\n", major, minor);
    std::printf("    EGL_VENDOR  : %s\n", eglQueryString(display, EGL_VENDOR));
    std::printf("    EGL_VERSION : %s\n", eglQueryString(display, EGL_VERSION));

    Check("eglBindAPI(OpenGL ES)",
          eglBindAPI(EGL_OPENGL_ES_API) == EGL_TRUE);

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_NONE,
    };

    EGLConfig config   = nullptr;
    EGLint numConfigs  = 0;
    Check("eglChooseConfig",
          eglChooseConfig(display, configAttribs, &config, 1, &numConfigs) == EGL_TRUE &&
              numConfigs >= 1);
    if (config == nullptr)
    {
        std::fprintf(stderr, "No EGL config available\n");
        return 1;
    }

    const EGLint pbufferAttribs[] = {
        EGL_WIDTH,  64,
        EGL_HEIGHT, 64,
        EGL_NONE,
    };
    EGLSurface surface = eglCreatePbufferSurface(display, config, pbufferAttribs);
    Check("eglCreatePbufferSurface", surface != EGL_NO_SURFACE);

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE,
    };
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    Check("eglCreateContext", context != EGL_NO_CONTEXT);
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

    std::printf("    GL_VERSION  : %s\n", glGetString(GL_VERSION));
    std::printf("    GL_RENDERER : %s\n", glGetString(GL_RENDERER));

    const GLfloat r = 0.25f;
    const GLfloat g = 0.50f;
    const GLfloat b = 0.75f;
    const GLfloat a = 1.00f;

    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();

    GLenum err = glGetError();
    Check("glGetError == GL_NO_ERROR", err == GL_NO_ERROR);
    if (err != GL_NO_ERROR)
    {
        std::fprintf(stderr, "glGetError: 0x%04x\n", err);
    }

    unsigned char pixel[4] = {0, 0, 0, 0};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    std::printf("    readback RGBA = %u %u %u %u\n", pixel[0], pixel[1], pixel[2], pixel[3]);

    // Allow a small tolerance for format conversion.
    const int expected[4] = {64, 128, 191, 255};
    bool colorOk          = true;
    for (int i = 0; i < 4; ++i)
    {
        if (pixel[i] < expected[i] - 3 || pixel[i] > expected[i] + 3)
        {
            colorOk = false;
        }
    }
    Check("glReadPixels returned the cleared color", colorOk);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (gFailed)
    {
        std::fprintf(stderr, "offscreen_clear_test: FAILED\n");
        return 1;
    }
    std::printf("offscreen_clear_test: PASSED\n");
    return 0;
}
