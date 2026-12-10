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

add_executable(gles-on-webgpu-mrt-gbuffer mrt_gbuffer_test.cpp)
target_link_libraries(gles-on-webgpu-mrt-gbuffer PRIVATE gles-on-webgpu)
add_test(NAME mrt_gbuffer COMMAND gles-on-webgpu-mrt-gbuffer)

add_executable(gles-on-webgpu-depth-sample depth_sample_test.cpp)
target_link_libraries(gles-on-webgpu-depth-sample PRIVATE gles-on-webgpu)
add_test(NAME depth_sample COMMAND gles-on-webgpu-depth-sample)

add_executable(gles-on-webgpu-shadow-depth-only shadow_depth_only_test.cpp)
target_link_libraries(gles-on-webgpu-shadow-depth-only PRIVATE gles-on-webgpu)
add_test(NAME shadow_depth_only COMMAND gles-on-webgpu-shadow-depth-only)

add_executable(gles-on-webgpu-uniform-array uniform_array_test.cpp)
target_link_libraries(gles-on-webgpu-uniform-array PRIVATE gles-on-webgpu)
add_test(NAME uniform_array COMMAND gles-on-webgpu-uniform-array)

add_executable(gles-on-webgpu-mipmap-sampler mipmap_sampler_test.cpp)
target_link_libraries(gles-on-webgpu-mipmap-sampler PRIVATE gles-on-webgpu)
add_test(NAME mipmap_sampler COMMAND gles-on-webgpu-mipmap-sampler)

add_executable(gles-on-webgpu-blit blit_test.cpp)
target_link_libraries(gles-on-webgpu-blit PRIVATE gles-on-webgpu)
add_test(NAME blit COMMAND gles-on-webgpu-blit)

add_executable(gles-on-webgpu-uniform-arena uniform_arena_test.cpp)
target_link_libraries(gles-on-webgpu-uniform-arena PRIVATE gles-on-webgpu)
add_test(NAME uniform_arena COMMAND gles-on-webgpu-uniform-arena)

add_executable(gles-on-webgpu-default-attribute default_attribute_test.cpp)
target_link_libraries(gles-on-webgpu-default-attribute PRIVATE gles-on-webgpu)
add_test(NAME default_attribute COMMAND gles-on-webgpu-default-attribute)

if(GLES_ON_WEBGPU_VULKAN_ICD)
    set_tests_properties(offscreen_clear textured_quad mrt_gbuffer depth_sample shadow_depth_only
        uniform_array mipmap_sampler blit uniform_arena default_attribute PROPERTIES
        ENVIRONMENT "VK_ICD_FILENAMES=${GLES_ON_WEBGPU_VULKAN_ICD}")
endif()
