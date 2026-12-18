# GLES over WebGPU — capability matrix

Which parts of OpenGL ES and EGL this project implements with WebGPU as the only
backend, how each part is implemented, and what is missing.

Nothing here is aspirational. Every statement is taken from the vendored backend
sources or from the tests and examples in this repository:

| Area | Where the answer comes from |
| --- | --- |
| Limits, advertised version, extensions | `GenerateCaps()` in [wgpu_utils.cpp](src/libANGLE/renderer/wgpu/wgpu_utils.cpp) |
| GL entry points with no implementation | the `UNIMPLEMENTED()` call sites in `src/libANGLE/renderer/wgpu/` |
| GL internal format ↔ WebGPU format mapping | [wgpu_format_map.json](src/libANGLE/renderer/wgpu/wgpu_format_map.json) (generates `wgpu_format_table_autogen.cpp`) |
| GLES/EGL entry point surface | `src/libGLESv2/`, `src/libEGL/`, see the lists in [cmake/angle.cmake](cmake/angle.cmake) |
| What is actually exercised end to end | [tests/](tests) and [examples/](examples) |

Status words used below:

* **supported** — implemented, and either exercised by this repository or
  clearly wired up in the backend.
* **partial** — implemented with the stated restriction.
* **not implemented** — the backend has no code path. `UNIMPLEMENTED()` is
  called; in most places that is a silent no-op and the GL/EGL call still
  reports success. See [Silent no-ops](#silent-no-ops-and-traps).
* **unverified** — code exists, but this project has never run it.

## Summary

| Area | Status |
| --- | --- |
| EGL display / config / context | supported |
| EGL pbuffer surfaces | supported (needs the pbuffer-limits patch, see below) |
| EGL window surfaces | partial — X11 only, and only if built with `GLES_ON_WEBGPU_ENABLE_X11=ON` |
| Buffers, vertex attributes, VAOs | supported — including default (disabled) vertex attribute values |
| Drawing: points / lines / triangle strips / instancing | supported |
| Drawing: `GL_TRIANGLE_FAN` | **not implemented** — the draw call is dropped |
| Drawing: indirect and multi-draw | **not implemented** |
| 2D / 3D / cube / array textures, samplers | supported, minus the format gaps below |
| Compressed textures | partial — mapped, availability follows the WebGPU implementation; host-side decompression is a stub |
| Framebuffers, MRT, depth/stencil | supported — MRT (up to 4 mixed-format color attachments plus depth) and depth-only passes are covered by the tests |
| `glBlitFramebuffer` | partial — color uses a direct copy when formats and sizes match, otherwise a shader pass; depth/stencil only matches-and-copies |
| `glReadPixels` | partial — color and depth readback; depth is copied whole-subresource (a WebGPU restriction) and only for textures created with `CopySrc` |
| Blend state | partial — no `CONSTANT_ALPHA`/`ONE_MINUS_CONSTANT_ALPHA` factors, no advanced blend equations |
| Multisampling | **not implemented** — `GL_MAX_SAMPLES` is 1; WebGPU cannot sample, copy or depth-resolve a multisampled texture |
| GLSL ES → WGSL shaders | supported (verified with `#version 300 es`); ES 1.00 output **unverified** |
| Uniform arrays of scalars / vectors / matrices | supported, including the default block |
| Arrays of samplers, shadow samplers | **not implemented** |
| Transform feedback | **not implemented** (no-op) |
| Compute shaders (ES 3.1) | **not implemented** (no-op) |
| SSBO / atomic counters / image load-store (ES 3.1) | **not implemented** (limits are 0) |
| Query objects (occlusion, timer) | **not implemented** — always report 0 |
| Fences and sync objects | **not implemented** — always report signalled |
| ES 1.1 fixed function | unverified |

The gaps that block a deferred renderer were tracked in
[TODO_DEFERRED_PIPELINE.md](TODO_DEFERRED_PIPELINE.md); sampling depth textures,
half-float render targets and MRT are now implemented (see section 5).

## 1. Version and entry points

* `GL_VERSION` / `EGL_VERSION` report **OpenGL ES 3.2**: `GenerateCaps()` ends
  with `*maxSupportedESVersion = gl::Version(3, 2)`.
* The GLES 1.1 / 2.0 / 3.0 / 3.1 / 3.2 entry-point tables are all compiled in
  (`src/libGLESv2/entry_points_gles_*_autogen.cpp`), as is ANGLE's GLES1
  fixed-function renderer (`src/libANGLE/GLES1Renderer.cpp`,
  `Context_gles_1_0.cpp`). **ES 1.1 is unverified here** — every test and the
  example use ES 2 / ES 3 contexts.
* The advertised version is not a statement about the backend: ES 3.1 compute
  and ES 3.2 features are advertised even though the corresponding backend
  entry points are no-ops (see sections 8 and 9).

## 2. EGL

Implemented in [DisplayWgpu.cpp](src/libANGLE/renderer/wgpu/DisplayWgpu.cpp) and
[SurfaceWgpu.cpp](src/libANGLE/renderer/wgpu/SurfaceWgpu.cpp).

* Display platform: `EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE`. The native platform
  type selects the windowing system (`EGL_PLATFORM_X11_EXT` in the example).
  When the backend is built without X11 **and** without Wayland, creating a
  window surface is not implemented.
* Surfaces:
  * pbuffer — supported. **Requires the pbuffer-limits patch** below, otherwise
    the backend advertises `maxPBufferWidth/Height = 0` and every
    `eglCreatePbufferSurface()` fails.
  * window — supported for X11. `setSwapInterval()` and `getSwapBehavior()` are
    **not implemented**, so vsync cannot be controlled and the swap behaviour
    cannot be queried; `postSubBuffer` is advertised as an EGL extension but
    `initializeContents()` is **not implemented**.
  * pixmap — **not implemented**.
  * `eglBindTexImage` / `eglReleaseTexImage` on window and offscreen surfaces —
    **not implemented**.
* `egl::DisplayExtensions` flags set by the backend (the extension string names
  are derived from these by ANGLE):

```
createContextRobustness, postSubBuffer, createContext,
image, imageBase, glTexture2DImage, glRenderbufferImage,
getAllProcAddresses, noConfigContext, createContextNoError,
createContextWebGLCompatibility, createContextBindGeneratesResource,
pixelFormatFloat, surfacelessContext, displayTextureShareGroup,
displaySemaphoreShareGroup, createContextClientArrays,
programCacheControlANGLE, robustResourceInitializationANGLE,
webgpuTextureClientBuffer
```

* EGLImage: creation from a 2D texture at mip level 0 is implemented; other
  mip levels and other texture targets are **not implemented**
  ([ImageWgpu.cpp](src/libANGLE/renderer/wgpu/ImageWgpu.cpp), which also logs
  "Creation of EGLImages from non-zero mip levels is unimplemented").

## 3. Buffers and vertex arrays

* Vertex buffers, vertex attributes, element-index buffers (including
  `GL_UNSIGNED_INT`) and VAOs are supported. `maxVertexAttributes` is the
  WebGPU vertex-buffer limit, because each attribute may bind its own buffer.
* Default (disabled) vertex attributes are supported: a location the shader reads
  but the vertex array does not enable becomes a WebGPU constant attribute
  (`arrayStride` 0) carrying GL's current generic value, uploaded per draw into a
  per-context arena (see `ContextWgpu::uploadDefaultVertexAttribute()`).
* Supported buffer binding targets: `GL_ARRAY_BUFFER`, `GL_ELEMENT_ARRAY_BUFFER`,
  `GL_UNIFORM_BUFFER`, `GL_PIXEL_PACK_BUFFER` and `GL_PIXEL_UNPACK_BUFFER`.
  **Not implemented:** `GL_SHADER_STORAGE_BUFFER`,
  `GL_TRANSFORM_FEEDBACK_BUFFER`, `GL_ATOMIC_COUNTER_BUFFER`,
  `GL_DRAW_INDIRECT_BUFFER`, `GL_DISPATCH_INDIRECT_BUFFER`, and the texture/copy
  targets ([BufferWgpu.cpp](src/libANGLE/renderer/wgpu/BufferWgpu.cpp)).

## 4. Drawing

Supported primitive modes: `GL_POINTS`, `GL_LINES`, `GL_LINE_STRIP`,
`GL_LINE_LOOP` (emulated as a strip with an extra index), `GL_TRIANGLES`,
`GL_TRIANGLE_STRIP`. Indexed draws, instanced draws and the
`baseVertex`/`baseInstance` variants are all implemented.

**Not implemented:**

* `GL_TRIANGLE_FAN` — every direct draw entry point returns early
  (`ContextWgpu::drawArrays`, `drawArraysInstanced`,
  `drawArraysInstancedBaseInstance`, `drawElements`, `drawElementsBaseVertex`,
  `drawElementsInstanced`, `drawElementsInstancedBaseVertex`,
  `drawElementsInstancedBaseVertexBaseInstance`). The WebGPU primitive type maps
  it to a triangle list, but the draw is dropped before that happens, and
  `GL_TRIANGLE_FAN` combined with primitive restart additionally hits
  `UNIMPLEMENTED()` in `VertexArrayWgpu::GetIndexCountForDrawCall()`. Express
  fans as `GL_TRIANGLES` (this is what the tests and the example do).
* `glDrawArraysIndirect` / `glDrawElementsIndirect`.
* All `glMultiDraw*` entry points.
* `glViewport` with `depthNear > depthFar` — WebGPU requires `0 <= min <= max <= 1`.

Point size is fixed at 1 and line width is fixed at 1
(`minAliasedPointSize = maxAliasedPointSize = 1`,
`minAliasedLineWidth = maxAliasedLineWidth = 1`).

## 5. Textures and samplers

* Texture targets: 2D, 2D array, cube map, cube map array, 3D and the
  multisample variants all map to WebGPU texture view dimensions.
* Formats: 251 internal formats are covered by
  [wgpu_format_map.json](src/libANGLE/renderer/wgpu/wgpu_format_map.json); 46 of
  them are explicitly marked "not implemented in WebGPU" — mainly desktop-only
  families (BC, PVRTC), a few ASTC 3D block sizes, sRGB variants that WebGPU
  does not have (`R8_UNORM_SRGB`, `R8G8_UNORM_SRGB`), `A1R5G5B5`, `L4A4`,
  `D32_FLOAT_S8X24_UINT`, YUV multi-plane formats and the "typeless" formats.
* Compressed formats (ASTC, ETC2/EAC, and BC on desktop) are mapped to the
  matching WebGPU texture formats, so whether they work depends on the WebGPU
  implementation (Dawn on Vulkan) exposing them. The host-side decompression
  path that the JSON also describes is **not implemented**: `initImageFallback()`
  is a stub in [wgpu_format_utils.cpp](src/libANGLE/renderer/wgpu/wgpu_format_utils.cpp).
* Sampler wrap modes: `GL_REPEAT`, `GL_MIRRORED_REPEAT`, `GL_CLAMP_TO_EDGE` and
  `GL_MIRROR_CLAMP_TO_EDGE_EXT` (approximated as clamp-to-edge).
  `GL_CLAMP_TO_BORDER` is **not implemented**.
* Filters: the four GL combinations map onto WebGPU mag/min/mipmap filters;
  `GL_NEAREST`/`GL_LINEAR` are emulated through the LOD clamp, as on Vulkan.
* **Depth textures are sampleable through a `sampler2D`.** WebGPU can only bind a
  depth texture as `texture_depth_2d`, so the backend keeps a companion
  `rgba16float` mirror per depth texture
  (`ImageHelper::getDepthMirrorView()`), refreshed by a backend-internal full
  screen pass when the render pass that wrote the depth attachment ends
  (`UtilsWgpu::mirrorDepth()`), and binds that mirror for `sampler2D`
  (`ProgramExecutableWgpu::getSamplerAndTextureBindGroup()`). The mirror costs
  one extra texture and one extra pass per render pass that writes a depth
  texture once that texture has been bound to a sampler (a depth texture only
  read back never gets a mirror pass), and 16-bit precision is only enough for
  position reconstruction, not exact depth comparisons.
* **Not implemented:** arrays of samplers, incomplete textures (a sampler bound
  to an incomplete texture aborts the draw), and shadow samplers
  (`sampler2DShadow` / `GL_COMPARE_REF_TO_TEXTURE`). See
  `ProgramExecutableWgpu::updateShaderProgramBindGroup()` and
  `wgpu_wgsl_util.cpp`.
* Anisotropic filtering: WebGPU exposes no maximum, so the backend cannot report
  `GL_EXT_texture_filter_anisotropic`; there is a `TODO` to that effect in
  `GetWgpuSamplerDesc()`.

## 6. Framebuffers and rendering

* FBOs, multiple color attachments (`maxDrawBuffers` / `maxColorAttachments`
  both come from the WebGPU `maxColorAttachments` limit), depth and stencil
  attachments, `packedDepthStencil`.
* **Requires the shader-output patch** below: with the upstream value
  (`MAX_COMBINED_SHADER_OUTPUT_RESOURCES = 0`) any fragment shader that writes an
  output fails to link, i.e. nothing renders at all.
* Depth-only passes (no color attachment, `glDrawBuffer(GL_NONE)`) produce a
  WebGPU render pass with `colorAttachmentCount = 0`; the shadow-cast stages of
  a deferred renderer rely on this.
* `glReadPixels` reads back from the color read render target, or from the
  depth-stencil render target for `GL_DEPTH_COMPONENT` / `GL_STENCIL_INDEX_OES`
  (`GL_NV_read_depth`). WebGPU requires a copy to cover the *entire* subresource
  for depth/stencil formats, so those reads copy the whole level and pick the
  requested rectangle on the CPU; color reads still copy only the requested
  area.
* `glBlitFramebuffer` uses a direct texture copy for color when the source and
  destination formats and sizes match exactly and falls back to a shader pass
  otherwise (`FramebufferWgpu::blitWithShader`); the scaled and cross-format
  paths are covered by [tests/blit_test.cpp](tests/blit_test.cpp).
  Depth/stencil blits are direct copy only: a depth/stencil blit with
  mismatched formats or sizes is **not implemented**, and there is no MSAA
  resolve to do (multisampling is not implemented at all).
* Self-copy (`glCopyTexImage*` with source == destination) is **not
  implemented**; copying a WebGPU-backed texture into a WebGPU-backed one at a
  different mip level is "not yet supported".
* `RenderbufferWgpu::initializeContents()` is **not implemented**.
* Multisampling is **not implemented**: `maxSamples` and `maxFramebufferSamples`
  are 1, so `glRenderbufferStorageMultisample()` with more than one sample
  returns `GL_INVALID_OPERATION`. WebGPU can allocate a multisampled texture,
  but it can neither be sampled nor copied, a multisampled depth attachment
  cannot be resolved at all, and every render pipeline is built with
  `sampleCount = 1`, so a 4x framebuffer used to fail deep inside the backend
  (an assert in `TextureWgpu::getAttachmentRenderTarget`) instead of here.
* Depth/stencil: all GL compare functions and stencil ops are mapped. Limitation
  `noSeparateStencilRefsAndMasks` is set, because WebGPU has one stencil
  reference/mask per draw, not separate front/back values.

## 7. State

* Blend: all standard factors and equations map onto WebGPU. Two factors are
  **not implemented** — `GL_CONSTANT_ALPHA` and `GL_ONE_MINUS_CONSTANT_ALPHA`
  (the constant-color equivalents are supported). The advanced blend equations
  of `EXT_blend_equation_advanced` (multiply, screen, overlay, ...) are
  **not implemented**.
* Culling: `GL_FRONT` and `GL_BACK` are supported; `GL_FRONT_AND_BACK` is
  **not implemented** — WebGPU has no such cull mode and the backend falls back
  to culling nothing.
* Color write masks, scissor, stencil reference and blend constant are handled.

## 8. Queries, fences and sync

* Query objects are a stub: `QueryWgpu::begin/end/queryCounter` do nothing,
  `getResult()` always writes 0 and `isResultAvailable()` always reports true.
  Occlusion queries and GPU timers therefore **silently return 0**.
* `GLsync` objects (`SyncWgpu`) always report `GL_ALREADY_SIGNALED` /
  `GL_SIGNALED`, and `GL_NV_fence` ([FenceNVWgpu.cpp](src/libANGLE/renderer/wgpu/FenceNVWgpu.cpp))
  always reports finished. Synchronisation is effectively a **no-op**.

## 9. Not implemented at all (no code path)

The following are advertised by `GL_VERSION` but have no backend implementation;
the corresponding entry points silently succeed without doing anything:

* **Compute shaders** (ES 3.1): `dispatchCompute`/`dispatchComputeIndirect` return
  immediately; all `maxCompute*` limits are 0.
* **Transform feedback** (ES 3.0): `TransformFeedbackWgpu` is a stub and all
  `maxTransformFeedback*` limits are 0.
* **Shader storage buffers, atomic counters, image load/store** (ES 3.1): the
  matching `max*` limits are 0.
* **Arrays of samplers** (e.g. `sampler2D ShadowMap[4]`) and shadow samplers
  are **not implemented** (`wgpu_wgsl_util.cpp`; there is an ANGLE `TODO` for
  it). Arrays of scalars, vectors and matrices are supported, both in the
  default block and in uniform blocks — verified for the default block by
  [tests/uniform_array_test.cpp](tests/uniform_array_test.cpp).

## 10. Extensions advertised by the backend

`gl::Extensions` flags the wgpu backend sets to `true`, with the extension they
correspond to:

| Flag | Extension |
| --- | --- |
| `vertexArrayObjectOES` | `GL_OES_vertex_array_object` |
| `elementIndexUintOES` | `GL_OES_element_index_uint` |
| `textureStorageEXT` | `GL_EXT_texture_storage` |
| `rgb8Rgba8OES` | `GL_OES_rgb8_rgba8` |
| `packedDepthStencilOES` | `GL_OES_packed_depth_stencil` |
| `framebufferBlitANGLE` | `GL_ANGLE_framebuffer_blit` |
| `framebufferBlitNV` | `GL_NV_framebuffer_blit` |
| `debugMarkerEXT` | `GL_EXT_debug_marker` |
| `textureUsageANGLE` | `GL_ANGLE_texture_usage` |
| `translatedShaderSourceANGLE` | `GL_ANGLE_translated_shader_source` |
| `copyTextureCHROMIUM` | `GL_CHROMIUM_copy_texture` |
| `explicitContextANGLE` | `GL_ANGLE_explicit_context` |
| `EGLImageOES` | `GL_OES_EGL_image` |
| `EGLImageExternalOES` | `GL_OES_EGL_image_external` |
| `EGLImageExternalEssl3OES` | `GL_OES_EGL_image_external_essl3` |
| `EGLImageExternalWrapModesEXT` | `GL_EXT_EGL_image_external_wrap_modes` |
| `requiredInternalformatOES` | `GL_OES_required_internalformat` |
| `colorBufferFloatEXT` | `GL_EXT_color_buffer_float` |
| `readDepthNV` | `GL_NV_read_depth` |

## 11. Shaders

* Vertex and fragment GLSL ES is translated to WGSL by ANGLE's translator, not by
  the backend: `CompilerWgpu::getTranslatorOutputType()` returns
  `SH_WGSL_OUTPUT`, and `TranslatorWGSL` is the writer. No Rust toolchain is
  involved.
* Verified input version: `#version 300 es` (see
  [tests/wgsl_translation_test.cpp](tests/wgsl_translation_test.cpp)). ESSL 1.00
  input is **unverified**.
* Fragment output: multiple render targets work up to
  `GL_MAX_DRAW_BUFFERS`; the G-Buffer layout (four mixed-format attachments plus
  depth) is verified in [tests/mrt_gbuffer_test.cpp](tests/mrt_gbuffer_test.cpp).
* Uniforms verified: `float`, `vec4`, `sampler2D`, and arrays of scalars,
  vectors and matrices in the default block
  ([tests/uniform_array_test.cpp](tests/uniform_array_test.cpp)). Arrays of
  *samplers* are not implemented by the WGSL writer (see section 9).

## 12. Patches this project needs

Three of the fixes in [cmake/angle.cmake](cmake/angle.cmake) are not toolchain
workarounds but backend gaps; without them the corresponding capability is
missing or broken:

| Patch | Without it |
| --- | --- |
| `Display.cpp` default platform type | the WebGPU-only build fails to compile (`#error No default ANGLE platform type`) |
| `DisplayWgpu.cpp` pbuffer limits | every `eglCreatePbufferSurface()` fails, so all offscreen rendering is impossible |
| `wgpu_utils.cpp` `maxCombinedShaderOutputResources` | any fragment shader with an output fails to link, so nothing renders |

The remaining two patches (`IntermNode.cpp`, `FramebufferWgpu.cpp`) are
GCC/libstdc++ workarounds and do not change capabilities.

## 13. Verified end to end in this repository

Exercised by `ctest` or by the examples:

* EGL display + context creation for `EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE`;
  `glGetString(GL_VERSION)` reports `OpenGL ES 3.2` and `GL_RENDERER` reports
  `ANGLE (WebGPU, WebGPU, )`.
* pbuffer surfaces and `glClear` + `glReadPixels` round trip
  ([offscreen_clear_test.cpp](tests/offscreen_clear_test.cpp)).
* Vertex buffers, vertex attributes, VAOs, `glDrawArrays(GL_TRIANGLES)`,
  `float`/`vec4`/`sampler2D` uniforms, a 2D texture upload and sampling with
  `GL_NEAREST`, verified against the four texel colours of a 2x2 texture
  ([textured_quad_test.cpp](tests/textured_quad_test.cpp)).
* GLSL ES 3.00 vertex + fragment shaders translated to WGSL
  ([wgsl_translation_test.cpp](tests/wgsl_translation_test.cpp)).
* An MRT G-Buffer: four colour attachments in two formats plus depth
  ([mrt_gbuffer_test.cpp](tests/mrt_gbuffer_test.cpp)).
* Sampling a depth texture through a `sampler2D`, via the depth mirror
  ([depth_sample_test.cpp](tests/depth_sample_test.cpp)).
* A depth-only render pass (no colour attachment) and depth readback
  ([shadow_depth_only_test.cpp](tests/shadow_depth_only_test.cpp)).
* Default-block uniform arrays ([uniform_array_test.cpp](tests/uniform_array_test.cpp))
  and `textureLod` over a three-level mip chain
  ([mipmap_sampler_test.cpp](tests/mipmap_sampler_test.cpp)).
* `glBlitFramebuffer` for a 1:1 direct copy, a scaled nearest blit and a
  cross-format (RGBA8 → RGBA16F) blit
  ([blit_test.cpp](tests/blit_test.cpp)).
* The whole deferred chain — depth-only shadow pass, MRT G-Buffer and a lighting
  pass that reconstructs positions from the depth texture — rendered offscreen
  and read back ([deferred_offscreen.cpp](examples/deferred_offscreen.cpp),
  the `deferred_offscreen` test).
* A window surface on X11, a rotating textured quad drawn with `glDrawArrays`
  and presented with `eglSwapBuffers`
  ([glfw_textured_quad.cpp](examples/glfw_textured_quad.cpp)).

Everything else in this document is derived from source, not from a run —
stencil operations, blending, multisampling (not implemented), indexed and
instanced draws, 3D/cube/array/compressed textures, ES 1.1, EGLImage and the
ES 3.1/3.2 features are all **unverified**.

## Silent no-ops and traps

The most surprising failure mode of this backend is that an unsupported call
usually returns no error. Known cases:

| Call | Observed behaviour |
| --- | --- |
| `glDrawArrays`/`glDrawElements` with `GL_TRIANGLE_FAN` | draw is dropped, no GL error |
| `glDrawArraysIndirect`, `glDrawElementsIndirect`, `glMultiDraw*` | draw is dropped, no GL error |
| `glDispatchCompute*` | nothing runs, no GL error |
| transform feedback `begin`/`end`/`bindBufferBase` | nothing happens, no GL error |
| `glBeginQuery`/`glGetQueryObjectuiv` | returns 0 |
| `glFenceSync`/`glClientWaitSync` | always signalled |
| `eglSwapInterval` | ignored |
| A draw using a sampler bound to an incomplete texture | draw aborted (logged) |
| A draw with a disabled vertex attribute array | draw aborted (logged) |

Two more backend behaviours worth knowing when comparing against the GLES spec:

* The origin of a rendered image was confirmed bottom-left (GL convention) by
  the quadrant check in `textured_quad_test`.
* `GL_RENDERER` reports `ANGLE (WebGPU, WebGPU, )` — the trailing empty field is
  ANGLE's device-id slot, which the backend does not fill in.
