# TODO: running osgVerse's deferred pipeline over WebGPU

The target is the pipeline `osgVerse::setupStandardPipeline()` builds for
`osgVerse_Viewer`, running end to end through this library:

| Stage | Buffers / resources | What it needs from the backend |
| --- | --- | --- |
| G-Buffer (MRT) | `NormalBuffer` RGBA16F, `DiffuseMetallicBuffer` RGBA8, `SpecularRoughnessBuffer` RGBA8, `EmissionBuffer` RGBA16F, `DepthBuffer` DEPTH24S8 / DEPTH32F | 4–5 color attachments + depth in one pass, half-float attachments |
| SSAO, SSGI, Lighting, Shadow combine | sample `DepthBuffer` **as a texture**, plus the color attachments | sampling a depth texture through a `sampler2D` |
| Shadow cast | depth-only FBOs, sampled by the shadow combine / lighting passes | depth-only render passes, depth sampling |
| Bloom / exposure / tone mapping / FXAA / display | color only | nothing beyond what already works |

Everything in the last row works today. The rows above it need the items below.

What this fork already fixed on the way here (keep as regression context, no
action needed): compressed-texture mip copies aligned to 4x4 blocks
(`wgpu_helpers.cpp`), `glDepthMask` reaching `depthWriteEnabled`
(`ContextWgpu.cpp` patch in `cmake/angle.cmake`), `setCompressedImage` /
`setCompressedSubImage`, compressed texels uploaded with `queueWriteTexture`
instead of one mapped-at-creation staging buffer per mip, `getMappedRange`
overlap handling in `BufferWgpu::setSubData`, `CopySrc` on the swapchain texture
so `glReadPixels` can read the default framebuffer, and the
`textureCompression*` extensions.

---

## P0 — blockers

### P0-1. Depth textures cannot be sampled (blocks Lighting, SSAO, SSGI, shadows)

`glsl` `uniform sampler2D DepthBuffer; ... texture2D(DepthBuffer, uv).r` is legal
ES 3 when the sampler is bound to a depth texture, and osgVerse relies on it to
reconstruct eye-space positions.

WebGPU cannot express that with one binding:

* A depth/depth-stencil texture may only be bound as `texture_depth_2d`
  (`sampleType: "depth"`), never as `texture_2d<f32>`.
* The bind group layout and the WGSL text are both fixed when the program is
  linked, while the texture format is only known when the texture is bound.
  Today the layout is derived from the *GLSL* sampler type:
  `ProgramExecutableWgpu::genBindingLayoutIfNecessary()`
  (`src/libANGLE/renderer/wgpu/ProgramExecutableWgpu.cpp`, the
  `GetTextureSampleType(samplerBinding.format)` call) and
  `gl_wgpu::GetTextureSampleType()`
  (`src/libANGLE/renderer/wgpu/wgpu_utils.cpp`), which returns
  `WGPUTextureSampleType_Depth` only for `gl::SamplerFormat::Shadow`.
* Sampled views are created with `WGPUTextureAspect_All`
  (`ImageHelper::createTextureView()` in
  `src/libANGLE/renderer/wgpu/wgpu_helpers.cpp`), which is itself invalid for a
  depth-stencil texture.

Three ways to close the gap, in increasing order of intrusiveness:

**A. Depth mirror (transparent to applications) — recommended as the general fix.**
When a texture with a depth format is used as a sampled texture, allocate a
companion `rgba16float` texture and keep it in sync: right after the render pass
that writes the depth attachment (in `flush`/`endRenderPass` time), run a small
backend-internal full-screen pass that samples the depth texture as
`texture_depth_2d` and writes the mirror. Bind the mirror for `sampler2D`.
* No shader variant is needed: `rgba16float` is filterable, so the existing
  "filtering sampler + float sample type" layout stays valid.
* Costs one extra texture and one extra pass per depth-sampled FBO per frame;
  store linear depth (or depth/far) so the 16-bit mantissa is spent where the
  reconstruction needs it.
* Worst case for precision-sensitive work (contact shadows, depth partition) is
  a few `1e-3` relative error in the far range — acceptable for a view-space
  position reconstruction, not for exact depth comparisons.

**B. Declared depth sampler type (`sampler2DShadow` / comparison sampling).**
Implement `sampler2DShadow` (the `SamplerFormat::Shadow` path already produces
`WGPUSamplerBindingType_Comparison` + `sampleType: Depth`): the WGSL translator
must emit `texture_depth_2d` + `sampler_comparison`, and
`texture(shadowSampler, vec3(uv, ref))` must map to `textureSampleCompare*`.
Smaller change, but comparison sampling returns only the compare result — it
gives correct PCF shadows and nothing else. The VSM/ESM/EVSM techniques osgVerse
also implements read raw depth and would still need A.

**C. Application-side encoding (no library change).**
osgVerse adds a depth color attachment to its G-Buffer and reads that instead of
the depth texture, compiled in under `VERSE_WEBGPU`. This works today and is the
fastest unblock, but it changes the pipeline for one backend and only for
attachments the pipeline owns — not for arbitrary application depth textures.

Suggested: A for the library, C only if the demo has to show something before A
lands.

### P0-2. Half-float render targets are rejected

`RGBA16F` counts as a texture attachment only when `EXT_color_buffer_float`
(`colorBufferFloatEXT`) is advertised — `SizedHalfFloatRGBATextureAttachmentSupport()`
in `src/libANGLE/formatutils.cpp`. `GenerateCaps()`
(`src/libANGLE/renderer/wgpu/wgpu_utils.cpp`) advertises neither
`EXT_color_buffer_float` nor `EXT_color_buffer_half_float`, so the G-Buffer's
`NormalBuffer`/`EmissionBuffer` fail framebuffer completeness inside ANGLE
before WebGPU ever sees them.

* Advertise `EXT_color_buffer_float`. WebGPU supports `rgba16float`,
  `rgba32float`, `r32float` and `rg11b10ufloat` as render attachments.
* `r32float`/`rgba32float` are **not filterable**: a texture of such a format
  bound to a `Filtering` sampler binding is a WebGPU validation error. The
  layout would have to say `non-filtering` for those formats (see P0-3) — for
  osgVerse's RGBA16F buffers this does not matter, but it should be handled.
* Add a test that renders into a 5-attachment FBO with this exact format list
  and reads it back.

### P0-3. MRT: more than one color attachment is not exercised

`FramebufferWgpu`, `RenderPipelineDesc` and `beginRenderPass` are written for
`gl::IMPLEMENTATION_MAX_DRAW_BUFFERS` attachments, but CAPABILITIES.md states that
only single-target rendering has ever been exercised. For the G-Buffer we need 4
(desktop: 5) color attachments with different formats plus a depth attachment:

* `glDrawBuffers` → `WGPURenderPassColorAttachment` order and `GL_NONE` slots.
* Per-attachment `loadOp`/`storeOp` and `glClearBufferfv(GL_COLOR, i, ...)`.
* Per-attachment blend state (`RenderPipelineDesc` already stores
  `mColorTargetStates[i]`; verify the write-mask/blend bits are applied per
  target).
* Pipeline hashing must include the whole attachment list, not only attachment 0.
* Depth-only passes (`glDrawBuffer(GL_NONE)`, used by the shadow cast stages)
  must produce a render pass with `colorAttachmentCount = 0`.

### P0-4. Depth-only passes and depth texture views (shadows)

Even with P0-1 solved for sampling, the shadow cast stages need:

* a render pass with no color attachments and a depth attachment
  (`FramebufferWgpu`, aspect `DepthOnly` — the code exists, verify it),
* `glReadPixels`/blit on depth attachments if shadow debug views are wanted
  (currently "partial — requires a color render target").

---

## P1 — correctness of the rest of the chain

* **Default-block uniform arrays.** osgVerse passes `uniform mat4
  GBufferMatrices[4]`, `vec2 InvLevelSizes[4]` via
  `glUniformMatrix4fv(..., count = 4)`. `OutputUniformBlocks.cpp` handles arrays
  (including the `matCx2` unwrapping), but CAPABILITIES.md claims otherwise —
  verify with a test and fix the documentation or the code.
* **`GL_TEXTURE_MAX_ANISOTROPY`, compare mode and mipmap filters.** The pipeline
  sets `LINEAR_MIPMAP_LINEAR` on every sampled buffer and uses `textureLod()` in
  the IBL prefilter; make sure sampler creation covers every combination the
  pipeline can produce (including `NEAREST_MIPMAP_NEAREST`).
* **`glReadPixels` from FBO attachments.** Needed to validate a frame headlessly
  (see below) and by tools; color readback works only when the FBO has a color
  attachment and the format is renderable.
* **`glBlitFramebuffer`** when formats/sizes differ (MSAA resolve, Y-flip). The
  pipeline uses `coverageSamples` for MSAA (`COVERAGE_SAMPLES_4X`), which needs
  MRT + MSAA + resolve in one go; keep it optional but verify.
* **Sampler arrays / array-of-sampler indexing** (`sampler2D ShadowMap[4]` style
  shaders): not implemented today (`wgpu_wgsl_util.cpp`, anglebug 389145696).
  osgVerse declares `ShadowMap0..3` separately, so this is not blocking, but any
  shader written with arrays will silently misbehave.
* **`glGetShaderInfoLog` fidelity.** The pipeline's shader diagnostics
  (`ScriptableProgram`) rely on compile/link logs; the WGSL error text should be
  forwarded instead of just failing the program.

---

## P2 — performance

* **Uniform buffer / bind group churn.** `ProgramExecutableWgpu::updateUniformsAndGetBindGroup()`
  creates a new uniform buffer and a new bind group for every uniform change
  (anglebug 376553328, TODO in the source). A deferred frame issues hundreds of
  draw calls, each changing `osg_ModelViewProjectionMatrix`, so this is
  thousands of buffers per frame. Replace it with a per-frame ring buffer (one
  `Uniform|CopyDst` buffer per frame, `queueWriteBuffer` + dynamic offsets, one
  bind group with `hasDynamicOffset`).
* **One staging buffer per texture upload.** Compressed uploads now go through
  `queueWriteTexture`; uncompressed ones still create a staging buffer per
  update. Batch them into one linear staging buffer per frame.
* **Pipeline cache.** Verify that `GetRenderPipeline`/`PipelineCache` keys include
  every state bit the deferred chain varies (per-attachment formats, blend,
  depth mask), otherwise the cache returns wrong pipelines when two stages share
  a program.

---

## Verification, and why it has to come first

Headless Chrome (this machine: `--headless=new`, ozone headless) cannot create
the WebGPU canvas swap chain:

```
Could not find SharedImageBackingFactory with params: usage: ... WebgpuSwapChainTexture ..., format: RGBA_8888
CreateSharedImage: could not create backing.
```

The GPU process then destroys the device ~30–250 ms after creation, so any
WebGPU app that takes longer than that to draw cannot be tested headlessly. This
is a browser limitation, not a backend one, and it is also why screenshots of
the canvas are blank.

`DisplayWgpu::createPbufferSurface()` already returns an `OffscreenSurfaceWgpu`,
so the backend can render without a canvas. Adding an offscreen path makes the
pipeline testable without a browser compositor:

* an EGL pbuffer + `glReadPixels` test in `tests/` that renders the osgVerse
  G-Buffer layout (4–5 attachments, depth) and checks the readback, and
* an offscreen variant of the osgVerse demo (`GraphicsWindowWGPU` currently
  always creates a window surface from the canvas selector) that CI can run.

This is the cheapest way to iterate on P0-1/P0-2/P0-3 without a GPU compositor.

---

## Suggested order

1. P0-2 (half-float attachments) — small, unblocks correct G-Buffer setup.
2. Offscreen/pbuffer test harness — makes 3–5 verifiable.
3. P0-3 MRT verification/fixes — the G-Buffer itself.
4. P0-1 option A (depth mirror) — Lighting/SSAO/SSGI start producing pixels;
   option B afterwards for proper PCF shadows.
5. P0-4 depth-only passes and shadow debug.
6. P1 items as they surface while running the full chain.
7. P2 performance, once the image is correct.
