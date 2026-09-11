//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Emscripten-only stand-in for <dawn/native/DawnNative.h>.
//
// The vendored wgpu backend reaches for exactly one thing from Dawn's native
// API: dawn::native::GetProcs(), the entry point that hands out Dawn's own
// DawnProcTable (see wgpu_proc_utils.cpp). In the wasm build there is no Dawn
// linked in, so wasm/wgpu_proc_table_emscripten.cpp defines GetProcs() to return
// a table built from the browser's webgpu.h entry points instead.
//

#ifndef GLES_ON_WEBGPU_WASM_DAWN_NATIVE_DAWN_NATIVE_H_
#define GLES_ON_WEBGPU_WASM_DAWN_NATIVE_DAWN_NATIVE_H_

struct DawnProcTable;

namespace dawn
{
namespace native
{

const DawnProcTable &GetProcs();

}  // namespace native
}  // namespace dawn

#endif  // GLES_ON_WEBGPU_WASM_DAWN_NATIVE_DAWN_NATIVE_H_
