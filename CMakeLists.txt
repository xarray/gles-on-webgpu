# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# gles-on-webgpu: a self-contained GLES/EGL implementation on top of WebGPU.
#
# The GLES/EGL front-end, the WebGPU back-end ("wgpu") and the GLSL ES -> WGSL
# translator are derived from Google's ANGLE and vendored into include/ + src/,
# so this repository builds without an external ANGLE checkout. Only the WebGPU
# back-end is kept; the D3D/GL/Vulkan/Metal/CL back-ends are not included.
#
# Third-party dependencies (Dawn, zlib, ...) are managed as git submodules under
# thirdparty/.
#
# Usage:
#   git submodule update --init --recursive
#   cmake -S . -B out
#   cmake --build out -j
#   ctest --test-dir out

cmake_minimum_required(VERSION 3.22)

project(gles-on-webgpu
    DESCRIPTION "GLES/EGL over WebGPU (Dawn), built from ANGLE"
    LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ---------------------------------------------------------------------------
# Layout
#
# This project is self-contained:
#   include/, src/   ANGLE-derived sources (GLES/EGL front-end, wgpu backend,
#                    GLSL ES -> WGSL translator), vendored into this repository
#   thirdparty/      third-party dependencies, managed as git submodules
# ---------------------------------------------------------------------------
set(ANGLE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    CACHE INTERNAL "Root of the vendored ANGLE sources inside this project")
set(DAWN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/dawn" CACHE PATH
    "Path to the Dawn checkout")

set(GLES_ON_WEBGPU_DAWN_INCLUDE_DIRS "" CACHE STRING
    "Semicolon-separated Dawn include directories (only with GLES_ON_WEBGPU_BUILD_DAWN=OFF)")
set(GLES_ON_WEBGPU_DAWN_LIBRARIES "" CACHE STRING
    "Semicolon-separated prebuilt Dawn static libraries (only with GLES_ON_WEBGPU_BUILD_DAWN=OFF)")

option(GLES_ON_WEBGPU_BUILD_DAWN "Build Dawn from source as part of this project" ON)
option(GLES_ON_WEBGPU_BUILD_TESTS "Build the gles-on-webgpu tests" ON)
option(GLES_ON_WEBGPU_BUILD_GLFW_EXAMPLE "Build the GLFW window example" ON)
option(GLES_ON_WEBGPU_ENABLE_X11
       "Enable X11 window surfaces in the wgpu backend (needed by the GLFW example)" ON)
option(GLES_ON_WEBGPU_ENABLE_NULL_BACKEND
       "Keep Dawn's Null backend (useful for headless CI without a Vulkan driver)" ON)
set(GLES_ON_WEBGPU_VULKAN_ICD "" CACHE FILEPATH
    "Vulkan ICD json exported as VK_ICD_FILENAMES when running the tests. \
Leave empty to use the system default; set it (e.g. to the Mesa lavapipe ICD) \
on machines whose default Vulkan driver cannot create a device.")

set(GLES_ON_WEBGPU_PLATFORM "auto" CACHE STRING
    "Where the GLES/EGL stack runs: 'native' (local compiler, Dawn as the WebGPU \
implementation), 'wasm' (Emscripten, the browser's WebGPU through the \
emdawnwebgpu port) or 'auto' to pick from the toolchain.")
set_property(CACHE GLES_ON_WEBGPU_PLATFORM PROPERTY STRINGS auto native wasm)

option(GLES_ON_WEBGPU_WASM_PTHREAD
       "Compile and link the wasm build with -pthread (needed when the rest of a \
program, e.g. OpenSceneGraph, is built with it; the page then has to be served \
with COOP/COEP so SharedArrayBuffer is available)" OFF)

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "auto")
    if(EMSCRIPTEN)
        set(GLES_ON_WEBGPU_PLATFORM "wasm")
    else()
        set(GLES_ON_WEBGPU_PLATFORM "native")
    endif()
elseif(NOT GLES_ON_WEBGPU_PLATFORM STREQUAL "native"
       AND NOT GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    message(FATAL_ERROR
        "GLES_ON_WEBGPU_PLATFORM must be one of auto, native, wasm "
        "(got '${GLES_ON_WEBGPU_PLATFORM}').")
endif()

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    # The toolchain has to be chosen at configure time, so a wasm build has to go
    # through emcmake; there is nothing this option can do about it.
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR
            "GLES_ON_WEBGPU_PLATFORM=wasm found no Emscripten toolchain in this "
            "configure. Re-run it through emcmake:\n"
            "  source <emsdk>/emsdk_env.sh\n"
            "  emcmake cmake -S . -B out-wasm -DGLES_ON_WEBGPU_PLATFORM=wasm")
    endif()

    # The browser is the WebGPU implementation, so there is no Dawn to build.
    if(GLES_ON_WEBGPU_BUILD_DAWN)
        message(STATUS
            "gles-on-webgpu: WebGPU comes from Emscripten's emdawnwebgpu port; "
            "not building Dawn.")
        set(GLES_ON_WEBGPU_BUILD_DAWN OFF CACHE BOOL "" FORCE)
    endif()

    # The wgpu backend gets its window surface from an HTML canvas, not from X11.
    if(GLES_ON_WEBGPU_ENABLE_X11)
        set(GLES_ON_WEBGPU_ENABLE_X11 OFF CACHE BOOL "" FORCE)
    endif()

    # The tests drive an offscreen pbuffer through a native display; they need a
    # browser harness to run against, so they are not part of this build.
    if(GLES_ON_WEBGPU_BUILD_TESTS)
        message(STATUS
            "gles-on-webgpu: the tests are native-only; disabling them for the "
            "wasm build.")
        set(GLES_ON_WEBGPU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    endif()
endif()

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm" AND GLES_ON_WEBGPU_WASM_PTHREAD)
    # Emscripten's linker rejects a -pthread link as soon as a single object was
    # not compiled with atomics/bulk-memory, so the flag has to reach every
    # compile command as well, not just the link.
    add_compile_options(-pthread)
    add_link_options(-pthread)
    message(STATUS
        "gles-on-webgpu: wasm build uses -pthread; serve the page with COOP/COEP")
endif()

if(NOT EXISTS "${ANGLE_DIR}/src/libANGLE/Display.cpp")
    message(FATAL_ERROR
        "The vendored ANGLE sources are missing (${ANGLE_DIR}/src/libANGLE). "
        "This project expects include/ and src/ to be present.")
endif()
if(GLES_ON_WEBGPU_BUILD_DAWN AND NOT EXISTS "${DAWN_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "Dawn was not found at ${DAWN_DIR}. Run:\n"
        "  git submodule update --init --recursive\n"
        "or pass -DDAWN_DIR=/path/to/dawn / -DGLES_ON_WEBGPU_BUILD_DAWN=OFF.")
endif()

# ---------------------------------------------------------------------------
# Toolchain-independent settings
# ---------------------------------------------------------------------------
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Directory holding headers generated at build time (angle_commit.h, ...).
set(ANGLE_GEN_DIR "${CMAKE_BINARY_DIR}/angle_gen" CACHE PATH
    "Directory for ANGLE generated headers")

find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# TODO(portability): the build is Linux-only today - ANGLE_IS_LINUX is defined,
# X11 is the only window surface that is wired up, and zlib is taken from
# thirdparty/zlib. The wgpu backend already ships the code for the other
# platforms (X11, Wayland, Win32 and Metal layer surfaces), so supporting them
# means: a platform-conditional source list in cmake/angle.cmake, the matching
# EGL native platform type in the display attribs, and a Dawn built for that
# platform (DAWN_USE_X11 -> the platform's own windowing option).
if(GLES_ON_WEBGPU_ENABLE_X11 AND UNIX AND NOT APPLE)
    find_package(X11)
    if(NOT X11_FOUND)
        message(WARNING "X11 development files were not found; "
                        "disabling X11 window surfaces.")
        set(GLES_ON_WEBGPU_ENABLE_X11 OFF)
    endif()
endif()

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    include(wasm)
else()
    include(dawn)
endif()
include(angle)

if(GLES_ON_WEBGPU_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(GLES_ON_WEBGPU_BUILD_GLFW_EXAMPLE)
    add_subdirectory(examples)
endif()

message(STATUS "")
message(STATUS "gles-on-webgpu configuration:")
message(STATUS "  sources            : ${ANGLE_DIR}")
message(STATUS "  platform           : ${GLES_ON_WEBGPU_PLATFORM}")
if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    message(STATUS "  WebGPU             : Emscripten emdawnwebgpu port (browser)")
else()
    message(STATUS "  DAWN_DIR           : ${DAWN_DIR}")
    message(STATUS "  build Dawn         : ${GLES_ON_WEBGPU_BUILD_DAWN}")
endif()
message(STATUS "  build tests        : ${GLES_ON_WEBGPU_BUILD_TESTS}")
message(STATUS "  build example      : ${GLES_ON_WEBGPU_BUILD_GLFW_EXAMPLE}")
message(STATUS "")
