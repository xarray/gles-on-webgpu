//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Builds the DawnProcTable the wgpu backend calls through, in the wasm build.
//
// The backend only ever reaches WebGPU through a DawnProcTable (see
// wgpu_utils.h), which the native build gets from Dawn. Here there is no Dawn:
// the WebGPU implementation is the browser's, reached through the wgpuXxx entry
// points that Emscripten's emdawnwebgpu port provides, so the table is built
// from those. The struct itself is declared by the shim in
// wasm/dawn_shim/dawn/dawn_proc_table.h.
//

// The backend compiles with WGPU_SKIP_DECLARATIONS so that webgpu.h does not
// declare the wgpuXxx entry points next to ANGLE's own EGL/GLES ones. This file
// has to undo that before the first inclusion of webgpu.h, to be able to take
// their addresses. (The WGPUProcXxx typedefs used by the shim are not affected
// by that macro, which is why the shim does not need the same treatment.)
#if defined(WGPU_SKIP_DECLARATIONS)
#    undef WGPU_SKIP_DECLARATIONS
#endif

#include <webgpu/webgpu.h>

#include <dawn/dawn_proc_table.h>
#include <dawn/native/DawnNative.h>

namespace
{

// Dawn-only objects: nothing in this build creates one, so their refcounting
// entry points are never called. They still have to exist because ANGLE
// instantiates its handle wrapper for every entry of ANGLE_WGPU_OBJECTS_X.
#define ANGLE_WGPU_DAWN_ONLY_STUB(OBJ, obj)                         \
    void AngleWgpu##OBJ##AddRef(WGPU##OBJ handle) { (void)handle; } \
    void AngleWgpu##OBJ##Release(WGPU##OBJ handle) { (void)handle; }
ANGLE_WGPU_DAWN_ONLY_OBJECTS(ANGLE_WGPU_DAWN_ONLY_STUB)
#undef ANGLE_WGPU_DAWN_ONLY_STUB

// Entry points Dawn provides natively but the browser does not. The backend
// reaches them only when the application hands EGL a pre-made WGPUDevice, which
// the wasm example does not do; returning null keeps that path inert.
WGPUInstance AngleWgpuAdapterGetInstance(WGPUAdapter adapter)
{
    (void)adapter;
    return nullptr;
}

WGPUAdapter AngleWgpuDeviceGetAdapter(WGPUDevice device)
{
    (void)device;
    return nullptr;
}

DawnProcTable BuildProcTable()
{
    DawnProcTable procs;

#define ANGLE_WGPU_PROC(member, proc) procs.member = wgpu##proc;
    ANGLE_WGPU_PROC_LIST(ANGLE_WGPU_PROC)
#undef ANGLE_WGPU_PROC

#define ANGLE_WGPU_STUB_PROC(member, proc) procs.member = AngleWgpu##proc;
    ANGLE_WGPU_STUB_PROC_LIST(ANGLE_WGPU_STUB_PROC)
#undef ANGLE_WGPU_STUB_PROC

#define ANGLE_WGPU_DAWN_ONLY_PROC(OBJ, obj)             \
    procs.obj##AddRef = AngleWgpu##OBJ##AddRef;         \
    procs.obj##Release = AngleWgpu##OBJ##Release;
    ANGLE_WGPU_DAWN_ONLY_OBJECTS(ANGLE_WGPU_DAWN_ONLY_PROC)
#undef ANGLE_WGPU_DAWN_ONLY_PROC

    return procs;
}

}  // namespace

namespace dawn
{
namespace native
{

const DawnProcTable &GetProcs()
{
    static const DawnProcTable kProcs = BuildProcTable();
    return kProcs;
}

}  // namespace native
}  // namespace dawn
