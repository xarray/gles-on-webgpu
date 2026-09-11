# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

add_executable(gles-on-webgpu-wgsl-translation wgsl_translation_test.cpp)
target_link_libraries(gles-on-webgpu-wgsl-translation PRIVATE angle_translator)
add_test(NAME wgsl_translation COMMAND gles-on-webgpu-wgsl-translation)

add_executable(gles-on-webgpu-offscreen offscreen_clear_test.cpp)
target_link_libraries(gles-on-webgpu-offscreen PRIVATE gles-on-webgpu)
add_test(NAME offscreen_clear COMMAND gles-on-webgpu-offscreen)

add_executable(gles-on-webgpu-textured-quad textured_quad_test.cpp)
target_link_libraries(gles-on-webgpu-textured-quad PRIVATE gles-on-webgpu)
add_test(NAME textured_quad COMMAND gles-on-webgpu-textured-quad)

if(GLES_ON_WEBGPU_VULKAN_ICD)
    set_tests_properties(offscreen_clear textured_quad PROPERTIES
        ENVIRONMENT "VK_ICD_FILENAMES=${GLES_ON_WEBGPU_VULKAN_ICD}")
endif()
