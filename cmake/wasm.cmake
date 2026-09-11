# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# Emscripten / WebAssembly platform support.
#
# This file stands in for cmake/dawn.cmake when GLES_ON_WEBGPU_PLATFORM=wasm.
# No Dawn is built: the WebGPU implementation is the browser's, reached through
# the webgpu.h entry points that Emscripten's emdawnwebgpu port provides. The
# interface target Dawn would have defined is defined here instead, so
# cmake/angle.cmake and everything above it are unaware of the difference.

set(GLES_ON_WEBGPU_WASM_DAWN_SHIM_DIR "${ANGLE_DIR}/wasm/dawn_shim")
foreach(_needed
        "dawn/dawn_proc_table.h"
        "dawn/dawn_proc.h"
        "dawn/native/DawnNative.h")
    if(NOT EXISTS "${GLES_ON_WEBGPU_WASM_DAWN_SHIM_DIR}/${_needed}")
        message(FATAL_ERROR
            "The Emscripten Dawn shim is missing ${_needed} "
            "(expected under ${GLES_ON_WEBGPU_WASM_DAWN_SHIM_DIR}).")
    endif()
endforeach()

if(NOT EXISTS "${ANGLE_DIR}/wasm/WindowSurfaceWgpuEmscripten.cpp")
    message(FATAL_ERROR
        "The Emscripten window surface is missing "
        "(${ANGLE_DIR}/wasm/WindowSurfaceWgpuEmscripten.cpp).")
endif()

add_library(gles-on-webgpu-dawn INTERFACE)
add_library(gles-on-webgpu::dawn ALIAS gles-on-webgpu-dawn)

# The shim supplies the <dawn/...> headers the vendored wgpu backend includes.
# There is no thirdparty/dawn include directory in this configuration.
target_include_directories(gles-on-webgpu-dawn INTERFACE
    "${GLES_ON_WEBGPU_WASM_DAWN_SHIM_DIR}")

# <webgpu/webgpu.h> plus the JavaScript half of the bindings, provided by
# Emscripten's emdawnwebgpu port. The port has to be named when compiling and
# when linking; the first use downloads a pinned release into the Emscripten
# cache (see $EM_CACHE/ports/emdawnwebgpu).
target_compile_options(gles-on-webgpu-dawn INTERFACE "--use-port=emdawnwebgpu")
target_link_options(gles-on-webgpu-dawn INTERFACE "--use-port=emdawnwebgpu")

# The backend is synchronous: every wait goes through instanceWaitAny with an
# infinite timeout (eglSwapBuffers' flush, buffer mapping, shader compilation
# info, ...). In the browser those futures only advance from the event loop, so
# Asyncify is what lets the wasm stack suspend and resume - and it is what makes
# WGPUInstanceFeatureName_TimedWaitAny available at all, which DisplayWgpu
# requests when it creates the instance.
#
# ALLOW_MEMORY_GROWTH because ANGLE allocates freely, and the larger stack
# because the GLSL ES -> WGSL translator recurses over the AST.
target_link_options(gles-on-webgpu-dawn INTERFACE
    "-sASYNCIFY"
    "-sALLOW_MEMORY_GROWTH"
    "-sSTACK_SIZE=4194304"
    "-sENVIRONMENT=web")
