//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Emscripten-only stand-in for Dawn's generated <dawn/dawn_proc_table.h>.
//
// In the native build the wgpu backend is handed a DawnProcTable by Dawn itself
// (rx::webgpu::GetDefaultProcTable() -> dawn::native::GetProcs()). In the wasm
// build the WebGPU implementation is the browser's, reached through the
// webgpu.h entry points that Emscripten's emdawnwebgpu port provides, and the
// port has no DawnProcTable. This header declares the same struct so the
// vendored ANGLE sources compile unmodified, and the table is filled in
// wasm/wgpu_proc_table_emscripten.cpp.
//
// Only the entry points the wgpu backend actually touches are listed. The
// member names and types mirror the ones Dawn generates: a member named
// `fooBar` holds the WGPUProcFooBar typedef of the `wgpuFooBar` entry point.
//

#ifndef GLES_ON_WEBGPU_WASM_DAWN_PROC_TABLE_H_
#define GLES_ON_WEBGPU_WASM_DAWN_PROC_TABLE_H_

#include <webgpu/webgpu.h>

// Dawn-only objects that the browser implementation of WebGPU does not expose.
// ANGLE instantiates its handle wrapper (and therefore the AddRef/Release calls
// below) for every entry of ANGLE_WGPU_OBJECTS_X, so the handle types and the
// refcounting entry points have to exist even though nothing in this build ever
// creates one of these objects. The no-op definitions live in
// wasm/wgpu_proc_table_emscripten.cpp.
#define ANGLE_WGPU_DAWN_ONLY_OBJECTS(X)        \
    X(ExternalTexture, externalTexture)        \
    X(SharedBufferMemory, sharedBufferMemory)  \
    X(SharedFence, sharedFence)                \
    X(SharedTextureMemory, sharedTextureMemory)

#define ANGLE_WGPU_DECLARE_DAWN_ONLY_OBJECT(OBJ, obj)               \
    struct WGPU##OBJ##Impl;                                         \
    typedef struct WGPU##OBJ##Impl *WGPU##OBJ;                      \
    typedef void (*AngleWgpuProc##OBJ##AddRef)(WGPU##OBJ handle);   \
    typedef void (*AngleWgpuProc##OBJ##Release)(WGPU##OBJ handle);

ANGLE_WGPU_DAWN_ONLY_OBJECTS(ANGLE_WGPU_DECLARE_DAWN_ONLY_OBJECT)

#undef ANGLE_WGPU_DECLARE_DAWN_ONLY_OBJECT

// Entry points Dawn provides natively but the browser does not. The backend only
// reaches them when the application hands EGL a pre-made WGPUDevice, which the
// wasm example does not do, so they are stubbed out with their natural types.
typedef WGPUInstance (*AngleWgpuProcAdapterGetInstance)(WGPUAdapter adapter);
typedef WGPUAdapter (*AngleWgpuProcDeviceGetAdapter)(WGPUDevice device);

#define ANGLE_WGPU_STUB_PROC_LIST(X)       \
    X(adapterGetInstance, AdapterGetInstance) \
    X(deviceGetAdapter, DeviceGetAdapter)

// Every entry the wgpu backend calls, as X(<struct member>, <WGPUProc suffix>).
#define ANGLE_WGPU_PROC_LIST(X)                                               \
    X(adapterAddRef, AdapterAddRef)                                           \
    X(adapterRelease, AdapterRelease)                                         \
    X(adapterRequestDevice, AdapterRequestDevice)                             \
    X(bindGroupAddRef, BindGroupAddRef)                                       \
    X(bindGroupLayoutAddRef, BindGroupLayoutAddRef)                           \
    X(bindGroupLayoutRelease, BindGroupLayoutRelease)                         \
    X(bindGroupRelease, BindGroupRelease)                                     \
    X(bufferAddRef, BufferAddRef)                                             \
    X(bufferGetConstMappedRange, BufferGetConstMappedRange)                   \
    X(bufferGetMappedRange, BufferGetMappedRange)                             \
    X(bufferGetMapState, BufferGetMapState)                                   \
    X(bufferGetSize, BufferGetSize)                                           \
    X(bufferGetUsage, BufferGetUsage)                                         \
    X(bufferMapAsync, BufferMapAsync)                                         \
    X(bufferRelease, BufferRelease)                                           \
    X(bufferUnmap, BufferUnmap)                                               \
    X(commandBufferAddRef, CommandBufferAddRef)                               \
    X(commandBufferRelease, CommandBufferRelease)                             \
    X(commandEncoderAddRef, CommandEncoderAddRef)                             \
    X(commandEncoderBeginRenderPass, CommandEncoderBeginRenderPass)           \
    X(commandEncoderCopyBufferToBuffer, CommandEncoderCopyBufferToBuffer)     \
    X(commandEncoderCopyBufferToTexture, CommandEncoderCopyBufferToTexture)   \
    X(commandEncoderCopyTextureToBuffer, CommandEncoderCopyTextureToBuffer)   \
    X(commandEncoderCopyTextureToTexture, CommandEncoderCopyTextureToTexture) \
    X(commandEncoderFinish, CommandEncoderFinish)                             \
    X(commandEncoderRelease, CommandEncoderRelease)                           \
    X(computePassEncoderAddRef, ComputePassEncoderAddRef)                     \
    X(computePassEncoderRelease, ComputePassEncoderRelease)                   \
    X(computePipelineAddRef, ComputePipelineAddRef)                           \
    X(computePipelineRelease, ComputePipelineRelease)                         \
    X(createInstance, CreateInstance)                                        \
    X(deviceAddRef, DeviceAddRef)                                             \
    X(deviceCreateBindGroup, DeviceCreateBindGroup)                           \
    X(deviceCreateBindGroupLayout, DeviceCreateBindGroupLayout)               \
    X(deviceCreateBuffer, DeviceCreateBuffer)                                 \
    X(deviceCreateCommandEncoder, DeviceCreateCommandEncoder)                 \
    X(deviceCreatePipelineLayout, DeviceCreatePipelineLayout)                 \
    X(deviceCreateRenderPipeline, DeviceCreateRenderPipeline)                 \
    X(deviceCreateSampler, DeviceCreateSampler)                               \
    X(deviceCreateShaderModule, DeviceCreateShaderModule)                     \
    X(deviceCreateTexture, DeviceCreateTexture)                               \
    X(deviceGetLimits, DeviceGetLimits)                                       \
    X(deviceGetQueue, DeviceGetQueue)                                         \
    X(devicePopErrorScope, DevicePopErrorScope)                               \
    X(devicePushErrorScope, DevicePushErrorScope)                             \
    X(deviceRelease, DeviceRelease)                                           \
    X(instanceAddRef, InstanceAddRef)                                         \
    X(instanceCreateSurface, InstanceCreateSurface)                           \
    X(instanceRelease, InstanceRelease)                                       \
    X(instanceRequestAdapter, InstanceRequestAdapter)                         \
    X(instanceWaitAny, InstanceWaitAny)                                       \
    X(pipelineLayoutAddRef, PipelineLayoutAddRef)                             \
    X(pipelineLayoutRelease, PipelineLayoutRelease)                           \
    X(querySetAddRef, QuerySetAddRef)                                         \
    X(querySetRelease, QuerySetRelease)                                       \
    X(queueAddRef, QueueAddRef)                                               \
    X(queueOnSubmittedWorkDone, QueueOnSubmittedWorkDone)                     \
    X(queueRelease, QueueRelease)                                             \
    X(queueSubmit, QueueSubmit)                                               \
    X(queueWriteBuffer, QueueWriteBuffer)                                     \
    X(queueWriteTexture, QueueWriteTexture)                                   \
    X(renderBundleAddRef, RenderBundleAddRef)                                 \
    X(renderBundleEncoderAddRef, RenderBundleEncoderAddRef)                   \
    X(renderBundleEncoderRelease, RenderBundleEncoderRelease)                 \
    X(renderBundleRelease, RenderBundleRelease)                               \
    X(renderPassEncoderAddRef, RenderPassEncoderAddRef)                       \
    X(renderPassEncoderDraw, RenderPassEncoderDraw)                           \
    X(renderPassEncoderDrawIndexed, RenderPassEncoderDrawIndexed)             \
    X(renderPassEncoderEnd, RenderPassEncoderEnd)                             \
    X(renderPassEncoderRelease, RenderPassEncoderRelease)                     \
    X(renderPassEncoderSetBindGroup, RenderPassEncoderSetBindGroup)           \
    X(renderPassEncoderSetBlendConstant, RenderPassEncoderSetBlendConstant)   \
    X(renderPassEncoderSetIndexBuffer, RenderPassEncoderSetIndexBuffer)       \
    X(renderPassEncoderSetPipeline, RenderPassEncoderSetPipeline)             \
    X(renderPassEncoderSetScissorRect, RenderPassEncoderSetScissorRect)       \
    X(renderPassEncoderSetStencilReference, RenderPassEncoderSetStencilReference) \
    X(renderPassEncoderSetVertexBuffer, RenderPassEncoderSetVertexBuffer)     \
    X(renderPassEncoderSetViewport, RenderPassEncoderSetViewport)             \
    X(renderPipelineAddRef, RenderPipelineAddRef)                             \
    X(renderPipelineRelease, RenderPipelineRelease)                           \
    X(samplerAddRef, SamplerAddRef)                                           \
    X(samplerRelease, SamplerRelease)                                         \
    X(shaderModuleAddRef, ShaderModuleAddRef)                                 \
    X(shaderModuleGetCompilationInfo, ShaderModuleGetCompilationInfo)         \
    X(shaderModuleRelease, ShaderModuleRelease)                               \
    X(surfaceAddRef, SurfaceAddRef)                                           \
    X(surfaceConfigure, SurfaceConfigure)                                     \
    X(surfaceGetCapabilities, SurfaceGetCapabilities)                         \
    X(surfaceGetCurrentTexture, SurfaceGetCurrentTexture)                     \
    X(surfacePresent, SurfacePresent)                                         \
    X(surfaceRelease, SurfaceRelease)                                         \
    X(textureAddRef, TextureAddRef)                                           \
    X(textureCreateView, TextureCreateView)                                   \
    X(textureGetDepthOrArrayLayers, TextureGetDepthOrArrayLayers)             \
    X(textureGetDimension, TextureGetDimension)                               \
    X(textureGetFormat, TextureGetFormat)                                     \
    X(textureGetHeight, TextureGetHeight)                                     \
    X(textureGetMipLevelCount, TextureGetMipLevelCount)                       \
    X(textureGetSampleCount, TextureGetSampleCount)                           \
    X(textureGetUsage, TextureGetUsage)                                       \
    X(textureGetWidth, TextureGetWidth)                                       \
    X(textureRelease, TextureRelease)                                         \
    X(textureViewAddRef, TextureViewAddRef)                                   \
    X(textureViewRelease, TextureViewRelease)

struct DawnProcTable
{
#define ANGLE_WGPU_PROC(member, proc) WGPUProc##proc member = nullptr;
    ANGLE_WGPU_PROC_LIST(ANGLE_WGPU_PROC)
#undef ANGLE_WGPU_PROC

#define ANGLE_WGPU_STUB_PROC(member, proc) AngleWgpuProc##proc member = nullptr;
    ANGLE_WGPU_STUB_PROC_LIST(ANGLE_WGPU_STUB_PROC)
#undef ANGLE_WGPU_STUB_PROC

#define ANGLE_WGPU_DAWN_ONLY_PROC(OBJ, obj)             \
    AngleWgpuProc##OBJ##AddRef obj##AddRef = nullptr;   \
    AngleWgpuProc##OBJ##Release obj##Release = nullptr;
    ANGLE_WGPU_DAWN_ONLY_OBJECTS(ANGLE_WGPU_DAWN_ONLY_PROC)
#undef ANGLE_WGPU_DAWN_ONLY_PROC
};

#endif  // GLES_ON_WEBGPU_WASM_DAWN_PROC_TABLE_H_
