# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# The textured quad example. One source, two build flavours:
#
#   native - GLFW creates a window and hands over its native X11 handle; the
#            rendering itself goes through EGL + OpenGL ES, which this project
#            implements on top of WebGPU.
#   wasm   - the page provides the canvas (see wasm/shell.html) and the browser's
#            WebGPU is the implementation; the output is an .html to serve.
#
# GLFW is only needed by the native flavour, and only to create a window and to
# obtain its native X11 handle. The system GLFW is used when available
# (pkg-config module `glfw3`); to vendor it instead, drop a checkout in
# thirdparty/glfw and point GLFW_ROOT at it.

set(_example_sources glfw_textured_quad.cpp)

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    set(_shell_file "${CMAKE_CURRENT_LIST_DIR}/../wasm/shell.html")
    if(NOT EXISTS "${_shell_file}")
        message(FATAL_ERROR "The wasm HTML shell is missing: ${_shell_file}")
    endif()

    # Emscripten produces <name>.html + <name>.js + <name>.wasm from one link.
    add_executable(gles-on-webgpu-textured-quad ${_example_sources})
    set_target_properties(gles-on-webgpu-textured-quad PROPERTIES SUFFIX ".html")
    target_link_libraries(gles-on-webgpu-textured-quad PRIVATE gles-on-webgpu)
    # The shell provides the canvas the EGL window surface attaches to. It is a
    # link input, so editing it has to re-link.
    target_link_options(gles-on-webgpu-textured-quad PRIVATE
        "--shell-file=${_shell_file}")
    set_property(TARGET gles-on-webgpu-textured-quad APPEND PROPERTY
        LINK_DEPENDS "${_shell_file}")
    return()
endif()

find_package(PkgConfig QUIET)

# The deferred-pipeline example renders into an EGL pbuffer and reads the result
# back, so it needs neither a window nor GLFW: it can run in CI and on machines
# without an X server.  It exercises the MRT / depth-sampling / depth-only paths
# that a deferred renderer depends on.
add_executable(gles-on-webgpu-deferred deferred_offscreen.cpp)
target_link_libraries(gles-on-webgpu-deferred PRIVATE gles-on-webgpu)

# Doubles as a regression test: it renders the deferred pipeline offscreen and
# fails on any GL error, so it catches broken MRT / depth sampling / depth-only
# passes without needing a window.
if(GLES_ON_WEBGPU_BUILD_TESTS)
    add_test(NAME deferred_offscreen
             COMMAND gles-on-webgpu-deferred --still --frames 2
                     --width 320 --height 180
                     --out ${CMAKE_CURRENT_BINARY_DIR}/deferred_test_frame.ppm)
    if(GLES_ON_WEBGPU_VULKAN_ICD)
        set_tests_properties(deferred_offscreen PROPERTIES
            ENVIRONMENT "VK_ICD_FILENAMES=${GLES_ON_WEBGPU_VULKAN_ICD}")
    endif()
endif()

set(_glfw_target "")
if(PkgConfig_FOUND)
    pkg_check_modules(GLFW3 QUIET IMPORTED_TARGET glfw3)
    if(TARGET PkgConfig::GLFW3)
        set(_glfw_target PkgConfig::GLFW3)
    endif()
endif()

if(NOT _glfw_target AND GLFW_ROOT)
    find_path(GLFW_INCLUDE_DIR GLFW/glfw3.h HINTS "${GLFW_ROOT}/include" REQUIRED)
    find_library(GLFW_LIBRARY NAMES glfw glfw3 HINTS "${GLFW_ROOT}/lib" REQUIRED)
    add_library(gles-on-webgpu-glfw-deps INTERFACE)
    target_include_directories(gles-on-webgpu-glfw-deps INTERFACE "${GLFW_INCLUDE_DIR}")
    target_link_libraries(gles-on-webgpu-glfw-deps INTERFACE "${GLFW_LIBRARY}")
    set(_glfw_target gles-on-webgpu-glfw-deps)
endif()

if(NOT _glfw_target)
    message(WARNING
        "GLFW was not found (pkg-config module 'glfw3' missing and GLFW_ROOT unset); "
        "skipping the GLFW example. Install libglfw3-dev or pass -DGLFW_ROOT=/path/to/glfw.")
    return()
endif()

if(NOT GLES_ON_WEBGPU_ENABLE_X11)
    message(WARNING
        "The GLFW example needs the X11 window surface, but GLES_ON_WEBGPU_ENABLE_X11=OFF. "
        "Skipping the GLFW example.")
    return()
endif()

add_executable(gles-on-webgpu-glfw ${_example_sources})
target_link_libraries(gles-on-webgpu-glfw PRIVATE
    gles-on-webgpu
    ${_glfw_target}
    ${GLES_ON_WEBGPU_X11_LIBS})
