# AGENTS.md

Working notes for anyone (human or agent) changing this repository: the build
loop, the traps that cost time here, and where the deferred-pipeline work stands.
Read [README.md](README.md) for the project overview and
[CAPABILITIES.md](CAPABILITIES.md) for the feature matrix; this file is the
"what will bite you" companion.

## 1. Build and test loop

```sh
cmake -S . -B out                     # configure (also regenerates patched sources, see 2)
cmake --build out -j"$(nproc)"
ctest --test-dir out --output-on-failure
```

* Tests are natives-only, headless, and use an EGL **pbuffer**: no window, no
  X server, no browser compositor. They fail on any GL error and print one
  `[ ok ]` / `[FAIL]` line per assertion, so run one directly to see where a
  check goes wrong:
  `./out/tests/gles-on-webgpu-blit`.
* `GLES_ON_WEBGPU_VULKAN_ICD=...` (a Vulkan ICD json) is exported as
  `VK_ICD_FILENAMES` for the tests; `lvp_icd.json` (Mesa lavapipe) works when the
  machine's Vulkan driver cannot create a device.
* A single test run is ~0.1 s. When something looks like a WebGPU bug, run the
  test five times in a row before believing it — see 8.

Current tests (`ctest -N`): `wgsl_translation`, `offscreen_clear`,
`textured_quad`, `mrt_gbuffer`, `depth_sample`, `shadow_depth_only`,
`uniform_array`, `mipmap_sampler`, `blit`, `uniform_arena`, `default_attribute`,
`deferred_offscreen`.

## 2. `patched_sources`: the most common "my change did nothing"

The vendored ANGLE sources are edited in place (this is a fork, not a pristine
submodule), but some backend files are **compiled from a copy** that
`cmake/angle.cmake` writes into `<build>/patched_sources/` at **configure**
time (`angle_patched_source()` / `angle_portable_source()`).

Files that come from the patched copy on a native GCC build:

```
src/libANGLE/Display.cpp
src/libANGLE/renderer/wgpu/DisplayWgpu.cpp
src/libANGLE/renderer/wgpu/ContextWgpu.cpp
src/libANGLE/renderer/wgpu/wgpu_utils.cpp
src/libANGLE/renderer/wgpu/FramebufferWgpu.cpp   (GCC only, drops <__config>)
src/compiler/translator/IntermNode.cpp           (GCC only)
```

Consequence: after editing any of the files above, `cmake --build` alone keeps
compiling the **old** copy. Always re-run configure first:

```sh
cmake -S . -B out && cmake --build out -j"$(nproc)"
```

Symptom that you forgot: you add a `printf`/fix, the build succeeds instantly,
and the behaviour is unchanged. `grep` the build tree to confirm what is
actually compiled:

```sh
grep -n "your change" out/patched_sources/src/libANGLE/renderer/wgpu/ContextWgpu.cpp
```

Also: every patch matches on **exact text** and configure fails loudly if the
text is gone. So editing a region that a patch matches on (e.g. the
`DIRTY_BIT_DEPTH_MASK` case, the vertex-buffer binding loop in `ContextWgpu.cpp`)
means editing `cmake/angle.cmake` too, not just the source.

Files not listed above (`wgpu_helpers.cpp`, `wgpu_pipeline_state.cpp`,
`ProgramExecutableWgpu.cpp`, the translator, ...) are compiled straight from
`src/`, and a plain `cmake --build` is enough.

## 3. Debugging WebGPU: the error is in `stderr`, and it is fatal

The backend is a thin layer over Dawn. When WebGPU validation fails, Dawn calls
the uncaptured-error callback in
[DisplayWgpu.cpp](src/libANGLE/renderer/wgpu/DisplayWgpu.cpp) (search
`uncapturedErrorCallbackInfo`) and **invalidates the device**. Everything after
that point is silently dropped: GL calls return success, reads come back as
zeros, and the frame is black.

Practical rules:

* Never judge a failure from a truncated log. `... | head -n 20` or `| tail`
  regularly hides the one Dawn message that explains everything. Redirect to a
  file and read the whole thing:
  `./out/tests/gles-on-webgpu-xxx > /tmp/out.txt 2>&1; grep -n -i error /tmp/out.txt`
* "The command buffer is invalid" / "device lost" means look **earlier** in the
  log for the first validation error; that first one is the real cause.
* To tell "my draw didn't happen" from "my draw was rejected", add temporary
  `std::printf` markers in the backend and rebuild (remember 2). The GL error
  alone is not enough: ANGLE's validation can pass while Dawn rejects the
  command.

## 4. Test-helper trap: `Check(msg, glGetError() == GL_NO_ERROR)`

`glGetError()` evaluated as an argument is fine, but the classic mistake is
calling it *again* inside the failure branch:

```cpp
// WRONG: the second glGetError() is always clean, the real error is gone.
void Check(const char *what, bool ok) {
    std::printf("[%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) std::printf("GL error 0x%04x\n", glGetError());
}

// RIGHT: sample the error before printing anything.
void Check(const char *what, bool ok) {
    const GLenum error = glGetError();
    std::printf("[%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) std::printf("GL error 0x%04x\n", error);
}
```

New tests use the second form. `mrt_gbuffer_test.cpp` still has the first one
(its checks never fail, so it has not been worth churning).

More GLES gotchas that cost time here:

* `glUniform*` before `glUseProgram` is `GL_INVALID_OPERATION` (0x0502).
* A depth-only FBO is `glDrawBuffers(1, (GLenum[]){GL_NONE})`. Do **not** call
  `glReadBuffer(GL_NONE)`: ANGLE validates it against `kReadBufferNone` and
  rejects it. Depth readback does not need a read buffer.
* `glReadPixels(GL_DEPTH_COMPONENT)` is only accepted when the implementation
  advertises `GL_NV_read_depth` (`glExtensions->readDepthNV` in
  `GenerateCaps()`); otherwise ANGLE's own `ValidReadPixelsFormatType()` rejects
  it before the backend sees it.

## 5. WebGPU constraints that shape the backend

These are hard limits of the API, not missing code. Do not "fix" them by
assuming GL semantics.

* **A depth texture cannot be sampled as `texture_2d<f32>`.** It can only be
  bound as `texture_depth_2d` (`sampleType: "depth"`), and the binding layout is
  fixed at link time while the bound texture format is only known at draw time.
  This fork uses the *depth mirror* (P0-1): a depth texture gets a companion
  `rgba16float` texture refreshed by a backend-internal full-screen pass after
  every render pass that wrote the depth attachment
  (`UtilsWgpu::mirrorDepth()`), and `sampler2D` binds the mirror. Shaders see
  the raw depth value in `.r`.
* **`CopyTextureToBuffer` must cover the whole subresource** when the format is
  a depth/stencil format or the texture is multisampled. A 1x1
  `glReadPixels(GL_DEPTH_COMPONENT)` therefore has to copy the entire level and
  pick the rectangle on the CPU (`ImageHelper::readPixels`'s `copyWholeLevel`).
  Violating this gives
  `"The entire subresource must be copied when the format is a depth/stencil format"`
  and invalidates the *whole* command buffer — which usually shows up as a
  silent read of zeros.
* **`WGPUTextureAspect_All` is invalid on a combined depth-stencil format** when
  you want depth; name `DepthOnly` (or `StencilOnly`).
* **MSAA is not available.** A multisampled WebGPU texture cannot be sampled or
  copied, a multisampled depth attachment cannot be resolved at all, and the
  render pipelines are built with `sampleCount = 1`
  (`RenderPipelineDesc::createPipeline`). `GenerateCaps()` therefore reports
  `maxSamples = maxFramebufferSamples = 1` so applications fall back to their
  non-MSAA path instead of creating a framebuffer that asserts in
  `TextureWgpu::getAttachmentRenderTarget`. The
  `pipelineDesc.multisample.count = 1` lines in `UtilsWgpu.cpp` belong to the
  internal blit/clear/depth-mirror pipelines and are correct as they are.
* **`glBlitFramebuffer`**: color goes through a direct texture copy when formats,
  sizes and flips all match, otherwise through a shader pass
  (`FramebufferWgpu::blitWithShader` → `UtilsWgpu::blit`). Depth/stencil is
  direct copy only; a depth blit with a different size or format hits
  `UNIMPLEMENTED()`.
* Textures need `WGPUTextureUsage_TextureBinding` to be sampled and
  `CopySrc` to be read back. Texture objects get both plus `RenderAttachment`
  (`TextureWgpu::initializeImageImpl`); renderbuffers get the same set
  (`RenderbufferWgpu::setStorageMultisample`), so they are readable too. Only a
  depth *texture* attachment ever gets a sampling mirror; a depth renderbuffer
  never does.
* **There is no 8-bit index format**, so a `GL_UNSIGNED_BYTE` element array is
  widened to 16-bit even when an element array buffer supplies it
  (`VertexArrayWgpu::determineIndexDataNeedsStreaming` returns
  `NonEmulatedStreaming`). `osg::createTexturedQuadGeometry` draws with
  `DrawElementsUByte`, so every full-screen pass depends on this. The element
  array buffer must also not be mapped for reading on this path: an EBO has no
  `BufferUsage::MapRead`.
* **`rgba32float` is not filterable**, and a sampler2D binding declares
  `sampleType: "float"` (filterable). Binding an RGBA32F texture with a
  `TextureSampleType::Float` layout entry fails with
  `"None of the supported sample types (UnfilterableFloat) ... match the expected
  sample types (Float)"`. Generated data textures (noise, Poisson, light table)
  therefore use RGBA16F where the values allow it.
* There are **no buffer textures** (`samplerBuffer`); WGSL cannot express them.
  Applications must upload such tables through a `sampler2D` instead
  (`osgVerse::g_disableTextureBuffer`).

## 6. WGSL translator notes

* Builtins are rewritten into struct members with a `_` suffix
  (`gl_FragCoord` → `gl_FragCoord_`) by
  `RewritePipelineVariables.cpp`. Fragment builtin *inputs* (`gl_FragCoord`,
  `gl_FrontFacing`) never appear in `getInputVaryings()`, so they are declared
  unconditionally in `GenerateMainFunctionAndIOStructs`; the vertex stage gets
  the same treatment for `gl_Position`. Without that the emitted WGSL references
  an undeclared name and Tint rejects it.
* Builtins exist **once per GLSL version** (`gl_FragCoord` vs
  `gl_FragCoord300`) with different unique ids. Resolve the one the AST uses:
  `compiler.getSymbolTable().findBuiltIn(name, compiler.getShaderVersion())`,
  as `GenerateForBuiltinVar` now does. A mismatched id produces a struct field
  with no member.
* `glGetShaderInfoLog` / `glGetProgramInfoLog` are filled from the Tint/Dawn
  message by `CreateWGPUShaderModuleTask::getResult()`; a WGSL error message is
  the fastest way to see what the translator emitted wrongly.
* **WGSL has no combined sampler type**, so a `sampler2D` function parameter has
  to be specialized away: `MonomorphizeUnsupportedFunctions` treats sampler
  parameters as unsupported arguments and replaces them with the caller's global
  sampler. Two rules keep that sound:
  - A call is only specialized when *every* sampler parameter of the callee is
    replaced by a global. If one argument is still a sampler parameter of the
    calling function, the call is deferred to the next pass; specializing it
    early would drop the original definition while the deep-copied bodies made
    in the same pass still call it, and the next pass then dereferences a
    function definition that is no longer in the tree (wasm `memory access out
    of bounds` inside `MonomorphizeTraverser::visitAggregate`).
  - The generated function name is derived from the function's unique id, which
    is why the WGSL contains names such as `scfd`.
* GLSL's scalar-bound forms (`clamp(vec3, 0.0, 1.0)`, `step(0.5, vec3)`,
  `smoothstep(0.0, 1.0, vec3)`, `min`/`max` with a float) must broadcast the
  scalar to the result's shape; `visitAggregate` wraps those arguments in the
  result type constructor, e.g.
  `clamp(v, vec3<f32>(0.0), vec3<f32>(1.0))`.
* `wgsl_translation` runs without a GPU, so put translator-only regressions
  there; anything that needs a device belongs in an EGL-pbuffer test.

## 7. Pipeline cache and VAO state

* `RenderPipelineDesc` is hashed with `angle::ComputeGenericHash(byte_span_from_ref(*this))`
  and compared with `memcmp`, so **any new field automatically joins the cache
  key**. There is no separate list to update.
* `mRenderPipelineDesc` is **one per context**, while every VAO tracks its own
  dirty bits. A VAO that was never modified has no dirty bits, so nothing pushes
  its (all-disabled) attributes and the previous VAO's enabled slots linger.
  WebGPU then rejects the draw with
  `"Vertex buffer slot N required by [RenderPipeline] was not set"`. The fix
  lives in the `DIRTY_BIT_VERTEX_ARRAY_BINDING` case in `ContextWgpu.cpp`: clear
  every slot the newly bound VAO does not enable.
* A GL attribute's WebGPU slot is its **rank among the enabled attributes**, not
  its GL index (`RenderPipelineDesc::createPipeline` walks them in ascending
  order). `handleDirtyVertexBuffers` has to bind them in the same order.

### Default-uniform arena

`ProgramExecutableWgpu::updateUniformsAndGetBindGroup()` no longer allocates a
buffer per uniform change. The per-stage blocks are bump-allocated into one
buffer per context (`ContextWgpu::uploadDefaultUniforms`) and bound with dynamic
offsets; the bind group only refers to the buffer at offset 0. Three invariants
keep this correct, and breaking any of them shows up as draws reading another
program's uniforms:

* the arena offset is reset **only after a submit** (`ContextWgpu::flush`), never
  while commands are still pending — the `upload`/`buffer` epochs exist for this;
* a program re-uploads its blocks whenever `getDefaultUniformUploadEpoch()`
  changes, even if the GL uniforms did not (`mDefaultUniformBlocksDirty` alone is
  not enough);
* a program rebuilds its bind group whenever `getDefaultUniformBufferEpoch()`
  changes, i.e. when the arena buffer was recreated because it grew. Old bind
  groups stay valid because the command buffer keeps them (and their buffer)
  alive until the recorded commands are submitted.

`uniform_arena` is the regression test: two programs of different block sizes,
eight interleaved draws into scissor bands, three frames, each frame read back.

## 8. Environment quirks

* **NVIDIA ICD flake.** On this machine the Vulkan loader occasionally fails
  `vkCreateDevice` in `libGLX_nvidia.so` and the process dies with a segfault at
  start:
  `Error: Loader Message: terminator_CreateDevice: Failed in ICD ... vkCreateDevice`.
  It is not a code bug: re-run, or point `GLES_ON_WEBGPU_VULKAN_ICD` at
  `lvp_icd.json`.
* **Headless Chrome cannot create the WebGPU canvas swap chain**, so the wasm
  build cannot be screenshot-tested headlessly. That is why the deferred
  pipeline is exercised through the EGL pbuffer instead. On Linux, a real Chrome
  run with `--ozone-platform=x11 --no-sandbox --disable-gpu-sandbox
  --enable-unsafe-webgpu --enable-features=Vulkan --use-angle=vulkan` can verify
  the canvas path.
* **Canvas format preference.** `WindowSurfaceWgpu::initializeImpl()` picks the
  surface's first advertised format (the browser/Dawn preferred one) when it is
  `RGBA8Unorm` or `BGRA8Unorm`. Using the EGL config format instead triggers an
  extra canvas copy and the Dawn warning `configured with a different format
  than is preferred`.
* Configure warnings such as
  `maxDynamicUniformBuffersPerPipelineLayout artificially reduced from 500000 to 16`
  come from Dawn's limits and are expected.

## 9. Example: the offscreen deferred renderer

`examples/deferred_offscreen.cpp` is the integration test for the deferred path:
shadow cast (depth-only, 512x512) → G-Buffer (RGBA16F, RGBA8, RGBA8, RGBA16F +
depth texture) → lighting (samples the depth texture through `sampler2D`,
rebuilds world positions). It renders into an EGL pbuffer and writes a PPM.

```sh
./out/examples/gles-on-webgpu-deferred --still --frames 2 --width 320 --height 180 \
    --out /tmp/frame.ppm
```

* `--view lit|albedo|normal|depth|shadow|visibility` dumps one G-Buffer channel —
  use it first when the lit image looks wrong. `depth` in particular shows the
  depth mirror, `shadow` the depth-only pass.
* It prints a checksum, mean luminance and the centre pixel. A black frame with
  a non-zero GL error is usually a Dawn validation error: see 3.
* It is registered as the `deferred_offscreen` ctest case.

## 10. Where the deferred-pipeline work stands

Done and covered by tests: half-float/MRT G-Buffers (P0-2, P0-3), depth sampling
through the mirror (P0-1), depth-only passes and depth readback (P0-4), default
block uniform arrays, mipmap `textureLod`, shader info logs, scaled /
cross-format `glBlitFramebuffer` (P1), 8-bit index widening, sampler parameters
in shader functions, and default (disabled) vertex attributes. The per-item
table is in [TODO_DEFERRED_PIPELINE.md](TODO_DEFERRED_PIPELINE.md).

Still open, and where it is tracked:

* **P2 performance** — done: default uniforms use the arena (section 7),
  uncompressed texture uploads go through `queueWriteTexture` with CPU-side
  texels instead of a staging buffer, and the depth mirror pass only runs for
  depth textures that have been bound to a sampler (lazily refreshed before the
  first sampling draw, then after every depth-writing pass).
* **P3 optional features** — comparison ("shadow") samplers and arrays of
  samplers; see the TODO.
* **P4 small GLES gaps** — `GL_TRIANGLE_FAN`, `GL_FRONT_AND_BACK` culling,
  `GL_CONSTANT_ALPHA`, `RenderbufferWgpu::initializeContents`, `glCopyTexImage`
  self-copy, indirect/multi-draw; see the TODO.
* **Not planned at all** — MSAA, depth/stencil blits with a different size or
  format, the mirror's 16-bit precision, anisotropy, incomplete textures. These
  are WebGPU limits and are declared for applications in
  [README.md § Limits to plan for](README.md#limits-to-plan-for); do not "fix"
  them without checking section 5 first.

Keep [CAPABILITIES.md](CAPABILITIES.md) in sync with behaviour: it is the
document the rest of the project trusts.
