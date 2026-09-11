# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# GLFW window example.
#
# GLFW is used only to create a window and to obtain its native X11 handle; the
# rendering itself goes through EGL + OpenGL ES, which this project implements
# on top of WebGPU.
#
# The system GLFW is used when available (pkg-config module `glfw3`). If you
# prefer to vendor GLFW, drop it in thirdparty/glfw and point GLFW_ROOT at it.

find_package(PkgConfig QUIET)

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

add_executable(gles-on-webgpu-glfw glfw_textured_quad.cpp)
target_link_libraries(gles-on-webgpu-glfw PRIVATE
    gles-on-webgpu
    ${_glfw_target}
    ${GLES_ON_WEBGPU_X11_LIBS})
