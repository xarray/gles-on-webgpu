//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// WindowSurfaceWgpuEmscripten.h:
//    The Emscripten (browser) window surface for the wgpu backend: creates the
//    WGPU surface from an HTML canvas instead of a native window.
//

#ifndef GLES_ON_WEBGPU_WASM_WINDOWSURFACEWGPUEMSCRIPTEN_H_
#define GLES_ON_WEBGPU_WASM_WINDOWSURFACEWGPUEMSCRIPTEN_H_

#include "libANGLE/renderer/wgpu/SurfaceWgpu.h"

namespace rx
{

class WindowSurfaceWgpuEmscripten : public WindowSurfaceWgpu
{
  public:
    WindowSurfaceWgpuEmscripten(const egl::SurfaceState &surfaceState,
                                EGLNativeWindowType window);
    ~WindowSurfaceWgpuEmscripten() override;

  private:
    angle::Result createWgpuSurface(const egl::Display *display,
                                    webgpu::SurfaceHandle *outSurface) override;
    angle::Result getCurrentWindowSize(const egl::Display *display,
                                       gl::Extents *outSize) override;
};

}  // namespace rx

#endif  // GLES_ON_WEBGPU_WASM_WINDOWSURFACEWGPUEMSCRIPTEN_H_
