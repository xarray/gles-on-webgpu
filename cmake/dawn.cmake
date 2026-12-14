# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# Dawn integration.
#
# Dawn ships its own CMake build. We drive it as a subdirectory with exactly the
# configuration the ANGLE wgpu backend needs (Vulkan + Null backends, no D3D /
# Metal / GL, no samples, no tests) and point every dependency at the copies
# that live in ANGLE's third_party directory, so no network access is required.
#
# The result is a single interface target, `gles-on-webgpu::dawn`, that carries the
# include directories and the Dawn libraries.

if(NOT GLES_ON_WEBGPU_BUILD_DAWN)
    # Use a Dawn that the caller built separately.
    if(NOT GLES_ON_WEBGPU_DAWN_INCLUDE_DIRS OR NOT GLES_ON_WEBGPU_DAWN_LIBRARIES)
        message(FATAL_ERROR
            "GLES_ON_WEBGPU_BUILD_DAWN=OFF requires the location of a prebuilt Dawn:\n"
            "  -DGLES_ON_WEBGPU_DAWN_INCLUDE_DIRS=\"<dir>;<dir>\" "
            "(Dawn include/, Dawn src/, and the generated gen/include)\n"
            "  -DGLES_ON_WEBGPU_DAWN_LIBRARIES=\"<libwebgpu_dawn.a>;<libdawn_proc.a>;...\" "
            "(include every static library Dawn needs, e.g. Tint, Abseil, SPIRV-Tools)")
    endif()

    add_library(gles-on-webgpu-dawn INTERFACE)
    add_library(gles-on-webgpu::dawn ALIAS gles-on-webgpu-dawn)
    target_include_directories(gles-on-webgpu-dawn INTERFACE
        ${GLES_ON_WEBGPU_DAWN_INCLUDE_DIRS})
    target_link_libraries(gles-on-webgpu-dawn INTERFACE
        ${GLES_ON_WEBGPU_DAWN_LIBRARIES})
    message(STATUS "gles-on-webgpu: using prebuilt Dawn libraries: "
                   "${GLES_ON_WEBGPU_DAWN_LIBRARIES}")
    return()
endif()

set(_dawn_tp "${ANGLE_DIR}/thirdparty")

# --- Dawn build configuration -------------------------------------------------
# Dawn requires a static monolithic library when BUILD_SHARED_LIBS is off.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static libraries" FORCE)
set(DAWN_BUILD_MONOLITHIC_LIBRARY "STATIC" CACHE STRING "Bundle Dawn into one static lib" FORCE)

set(DAWN_ENABLE_VULKAN ON  CACHE BOOL "" FORCE)
set(DAWN_ENABLE_NULL   ${GLES_ON_WEBGPU_ENABLE_NULL_BACKEND} CACHE BOOL "" FORCE)
set(DAWN_ENABLE_D3D11  OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_D3D12  OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_METAL  OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_DESKTOP_GL OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_OPENGLES   OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_WEBGPU_ON_WEBGPU OFF CACHE BOOL "" FORCE)
# X11 lets the wgpu backend create a WGPUSurfaceSourceXlibWindow surface, which
# is what the GLFW example needs to present to a window.
set(DAWN_USE_X11 ${GLES_ON_WEBGPU_ENABLE_X11} CACHE BOOL "" FORCE)

set(DAWN_BUILD_SAMPLES      OFF CACHE BOOL "" FORCE)
set(DAWN_BUILD_TESTS        OFF CACHE BOOL "" FORCE)
set(DAWN_BUILD_BENCHMARKS   OFF CACHE BOOL "" FORCE)
set(DAWN_BUILD_FUZZERS      OFF CACHE BOOL "" FORCE)
set(DAWN_BUILD_NODE_BINDINGS OFF CACHE BOOL "" FORCE)
set(DAWN_BUILD_PROTOBUF     OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_SWIFTSHADER OFF CACHE BOOL "" FORCE)
set(DAWN_USE_X11            ${GLES_ON_WEBGPU_ENABLE_X11} CACHE BOOL "" FORCE)
set(DAWN_USE_WAYLAND        OFF CACHE BOOL "" FORCE)
set(DAWN_USE_GLFW           OFF CACHE BOOL "" FORCE)
set(DAWN_USE_WINDOWS_UI     OFF CACHE BOOL "" FORCE)
set(DAWN_ENABLE_INSTALL     OFF CACHE BOOL "" FORCE)
# ANGLE relies on RTTI for some of its dynamic_cast usage.
set(DAWN_ENABLE_RTTI        ON  CACHE BOOL "" FORCE)

# Tint (kept lean; only what the SPIR-V/Vulkan path needs).
set(TINT_BUILD_TESTS     OFF CACHE BOOL "" FORCE)
set(TINT_BUILD_CMD_TOOLS OFF CACHE BOOL "" FORCE)
set(TINT_BUILD_IR_BINARY OFF CACHE BOOL "" FORCE)
set(TINT_BUILD_FUZZERS   OFF CACHE BOOL "" FORCE)
set(TINT_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
# The GLSL *output* validator pulls in glslang; not needed for a Vulkan build.
set(TINT_BUILD_GLSL_VALIDATOR OFF CACHE BOOL "" FORCE)

# --- Dependency locations (this project's thirdparty/ submodules) ------------
# ANGLE normally overrides these via build_overrides/dawn.gni; here the same
# sources live under thirdparty/ as git submodules.
#
# Only the dependencies this Dawn configuration actually adds_subdirectory's are
# listed: Vulkan + Null backends, no Dawn/Tint tests, no OpenGL backend, and the
# GLSL validator and command line tools disabled, so Dawn never looks at
# googletest, OpenGL-Registry, vulkan-loader or glslang (its defaults point at
# the unused copies under thirdparty/dawn/third_party, which are never fetched).
set(_dawn_tp "${ANGLE_DIR}/thirdparty")

set(DAWN_ABSEIL_DIR              "${_dawn_tp}/abseil-cpp")
set(DAWN_JINJA2_DIR              "${_dawn_tp}/jinja2")
set(DAWN_MARKUPSAFE_DIR          "${_dawn_tp}/jinja2")
set(DAWN_SPIRV_TOOLS_DIR         "${_dawn_tp}/spirv-tools")
set(DAWN_SPIRV_HEADERS_DIR       "${_dawn_tp}/spirv-headers")
set(DAWN_VULKAN_HEADERS_DIR      "${_dawn_tp}/vulkan-headers")
set(DAWN_VULKAN_UTILITY_LIBRARIES_DIR "${_dawn_tp}/vulkan-utility-libraries")
set(DAWN_EGL_REGISTRY_DIR        "${_dawn_tp}/EGL-Registry")

foreach(_pair
        "DAWN_ABSEIL_DIR"
        "DAWN_JINJA2_DIR"
        "DAWN_MARKUPSAFE_DIR"
        "DAWN_SPIRV_TOOLS_DIR"
        "DAWN_SPIRV_HEADERS_DIR"
        "DAWN_VULKAN_HEADERS_DIR"
        "DAWN_VULKAN_UTILITY_LIBRARIES_DIR"
        "DAWN_EGL_REGISTRY_DIR")
    if(NOT EXISTS "${${_pair}}")
        message(FATAL_ERROR
            "Dawn dependency directory for ${_pair} is missing: ${${_pair}}\n"
            "Make sure this project's submodules are populated "
            "(git submodule update --init)")
    endif()
endforeach()

# --- Build Dawn ---------------------------------------------------------------
set(GLES_ON_WEBGPU_DAWN_BIN_DIR "${CMAKE_BINARY_DIR}/dawn")
add_subdirectory("${DAWN_DIR}" "${GLES_ON_WEBGPU_DAWN_BIN_DIR}" EXCLUDE_FROM_ALL)

# --- Figure out which targets to link ----------------------------------------
# Dawn's CMake target names have changed over time; resolve them defensively.
set(_gles_on_webgpu_dawn_libs "")
foreach(_cand
        dawn::webgpu_dawn
        webgpu_dawn
        dawn::native
        dawn_native)
    if(TARGET ${_cand})
        list(APPEND _gles_on_webgpu_dawn_libs ${_cand})
        break()
    endif()
endforeach()
if(NOT _gles_on_webgpu_dawn_libs)
    message(FATAL_ERROR "Could not find a Dawn native library target (tried dawn::webgpu_dawn, webgpu_dawn, dawn::native, dawn_native).")
endif()

# The proc table (dawnProcSetProcs / dawn_proc_table.cpp) is a separate target.
foreach(_cand dawn::proc webgpu_dawn_proc dawn_proc)
    if(TARGET ${_cand} AND NOT ${_cand} IN_LIST _gles_on_webgpu_dawn_libs)
        list(APPEND _gles_on_webgpu_dawn_libs ${_cand})
        break()
    endif()
endforeach()

add_library(gles-on-webgpu-dawn INTERFACE)
add_library(gles-on-webgpu::dawn ALIAS gles-on-webgpu-dawn)

# Public Dawn headers (webgpu/webgpu.h, dawn/dawn_proc.h, ...) plus generated
# headers plus Dawn's internal headers (dawn/native/DawnNative.h).
target_include_directories(gles-on-webgpu-dawn INTERFACE
    "${DAWN_DIR}/include"
    "${DAWN_DIR}/src"
    "${GLES_ON_WEBGPU_DAWN_BIN_DIR}/gen/include")
target_link_libraries(gles-on-webgpu-dawn INTERFACE ${_gles_on_webgpu_dawn_libs})

message(STATUS "gles-on-webgpu: linking Dawn libraries: ${_gles_on_webgpu_dawn_libs}")
