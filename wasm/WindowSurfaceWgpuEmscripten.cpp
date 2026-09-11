//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// WindowSurfaceWgpuEmscripten.cpp:
//    Implements the browser window surface for the wgpu backend.
//
// Where the X11/Wayland/Win32 surfaces hand WebGPU a native window, the browser
// only accepts an HTML canvas. Emscripten's emdawnwebgpu port exposes that as
// WGPUEmscriptenSurfaceSourceCanvasHTMLSelector, whose `selector` is the CSS
// selector of the canvas element ("#canvas" by default).
//
// The canvas selector is passed through eglCreateWindowSurface()'s native window
// argument. EGL/eglplatform.h types EGLNativeWindowType as an int under
// __EMSCRIPTEN__, so the example hands over the pointer to a NUL-terminated
// selector string; on wasm32 a pointer fits in that int and round-trips exactly.
// An empty or unset value means the default "#canvas".
//

#include "WindowSurfaceWgpuEmscripten.h"

#include "libANGLE/Display.h"
#include "libANGLE/renderer/wgpu/DisplayWgpu.h"
#include "libANGLE/renderer/wgpu/wgpu_utils.h"

#include <emscripten/html5.h>

namespace rx
{

namespace
{

const char *GetCanvasSelector(EGLNativeWindowType window)
{
    const char *selector = reinterpret_cast<const char *>(static_cast<uintptr_t>(window));
    return (selector != nullptr && selector[0] != '\0') ? selector : "#canvas";
}

}  // namespace

WindowSurfaceWgpuEmscripten::WindowSurfaceWgpuEmscripten(const egl::SurfaceState &surfaceState,
                                                         EGLNativeWindowType window)
    : WindowSurfaceWgpu(surfaceState, window)
{}

WindowSurfaceWgpuEmscripten::~WindowSurfaceWgpuEmscripten() {}

angle::Result WindowSurfaceWgpuEmscripten::createWgpuSurface(const egl::Display *display,
                                                             webgpu::SurfaceHandle *outSurface)
{
    DisplayWgpu *displayWgpu = webgpu::GetImpl(display);
    const DawnProcTable *wgpu = displayWgpu->getProcs();

    webgpu::InstanceHandle instance = displayWgpu->getInstance();

    const char *selector = GetCanvasSelector(getNativeWindow());

    WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvasDesc =
        WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
    canvasDesc.selector = {selector, WGPU_STRLEN};

    WGPUSurfaceDescriptor surfaceDesc = WGPU_SURFACE_DESCRIPTOR_INIT;
    surfaceDesc.nextInChain           = &canvasDesc.chain;

    webgpu::SurfaceHandle surface = webgpu::SurfaceHandle::Acquire(
        wgpu, wgpu->instanceCreateSurface(instance.get(), &surfaceDesc));
    *outSurface = surface;

    return angle::Result::Continue;
}

angle::Result WindowSurfaceWgpuEmscripten::getCurrentWindowSize(const egl::Display *display,
                                                                gl::Extents *outSize)
{
    int width  = 0;
    int height = 0;
    if (emscripten_get_canvas_element_size(GetCanvasSelector(getNativeWindow()), &width,
                                           &height) != EMSCRIPTEN_RESULT_SUCCESS ||
        width <= 0 || height <= 0)
    {
        ERR() << "Failed to query the canvas element size.";
        return angle::Result::Stop;
    }

    *outSize = gl::Extents(width, height, 1);
    return angle::Result::Continue;
}

WindowSurfaceWgpu *CreateWgpuWindowSurface(const egl::SurfaceState &surfaceState,
                                           EGLNativeWindowType window)
{
    return new WindowSurfaceWgpuEmscripten(surfaceState, window);
}

}  // namespace rx
