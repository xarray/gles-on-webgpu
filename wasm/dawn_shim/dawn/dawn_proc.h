//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Emscripten-only stand-in for Dawn's <dawn/dawn_proc.h>.
//
// DisplayWgpu.cpp includes it for the Dawn process-wide proc table installer
// (dawnProcSetProcs). The wasm build never installs a table - it passes the
// table it builds in wasm/wgpu_proc_table_emscripten.cpp to rx::DisplayWgpu
// directly - so this header only needs to exist for the include to resolve.
//

#ifndef GLES_ON_WEBGPU_WASM_DAWN_PROC_H_
#define GLES_ON_WEBGPU_WASM_DAWN_PROC_H_

struct DawnProcTable;

#endif  // GLES_ON_WEBGPU_WASM_DAWN_PROC_H_
