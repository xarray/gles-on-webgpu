# TODO: running osgVerse's deferred pipeline over WebGPU

The target is the pipeline `osgVerse::setupStandardPipeline()` builds for
`osgVerse_Viewer`, running end to end through this library:

| Stage | Buffers / resources | What it needs from the backend |
| --- | --- | --- |
| G-Buffer (MRT) | `NormalBuffer` RGBA16F, `DiffuseMetallicBuffer` RGBA8, `SpecularRoughnessBuffer` RGBA8, `EmissionBuffer` RGBA16F, `DepthBuffer` DEPTH24S8 / DEPTH32F | 4–5 color attachments + depth in one pass, half-float attachments |
| SSAO, SSGI, Lighting, Shadow combine | sample `DepthBuffer` **as a texture**, plus the color attachments | sampling a depth texture through a `sampler2D` |
| Shadow cast | depth-only FBOs, sampled by the shadow combine / lighting passes | depth-only render passes, depth sampling |
| Bloom / exposure / tone mapping / FXAA / display | color only | nothing beyond what already works |

Every backend requirement in the first three rows is now implemented and covered
by a test, so the deferred chain itself is unblocked. What remains is
performance (P2), a few optional features (P3, P4) and a set of WebGPU
limitations that cannot be fixed — those are declared for applications in
[README.md § Limits to plan for](README.md#limits-to-plan-for) and are no longer
tracked here.

## Open — found running the demo in a real browser

The offscreen pbuffer path (the only CI path) is clean, but the interactive
canvas build (`osgverse/wasm/wgpu_pbr_demo`, the `#canvas` window surface) shows
problems the offscreen run cannot. These need a real browser to reproduce —
headless Chrome cannot create a canvas swap chain (see
[AGENTS.md § 8](AGENTS.md#8-environment-quirks)).

Resolved since the first report:

* **Flicker / `Destroyed texture used in a submit`** — the shader-compilation
  and error-scope waits that suspended a frame mid-task are gone
  (`avoidWaitAny`), and `acquireTextureForFrame()` only marks the frame acquired
  after the texture was actually obtained. A real-Chrome run (Linux, real GPU,
  30 s / 1500 frames) shows no such error.
* **Canvas format warning** — `WindowSurfaceWgpu::initializeImpl` now uses the
  surface's first advertised (preferred) format when it is RGBA8/BGRA8 unorm, so
  the browser no longer inserts an extra canvas copy.
* **`Get screen size 0 x 0`** — under Emscripten `obtainScreenResolution()` reads
  the canvas size (falling back to the browser screen size) instead of the
  desktop display settings.
* **`.ibl.rseq` IBL load** — the demo loads the baked `barcelona.ibl.rseq`.
* **Empty file loader error** — not reproduced on the current build.

Still open (verify in a real browser):

### 1. Close-up shadow precision

The shadow depth lives in an `RGBA16F` **colour** channel (~10-bit mantissa)
rather than a depth texture, and the PCF bias / `ShadowPoissonRadius` / cascade
texel sizing come from the desktop GL path, so close-range acne or banding may
still need a WebGPU-specific bias. The demo now raises
`shadowPlaneFixedBias` to `5.0e-4` (one half-float quantization step around
z = 1); verify whether closer geometry needs more. Also confirm the monomorphized
`getShadowValue_PossionPCF` really received the caller's `sampler2D` and
`RandomTexture`, not a stale global (see the `MonomorphizeUnsupportedFunctions`
notes in [AGENTS.md § 6](AGENTS.md#6-wgsl-translator-notes)).

### 2. Main light — checked, it is present (no action)

An earlier look at `webgpu_pbr.cpp` alone suggested the demo configured no light;
that is wrong. `StandardPipelineViewer::realize()` (PipelineStandard.cpp) calls
`setMainLight(osg::Vec3(1.5, 1.5, 1.2), osg::Vec3(0.02, 0.1, -1.0))` right after
`initialize()`, which adds the `LightDrawable` to `_lightGeode` (a child of
`_root`) and calls `LightModule::setMainLight(light0, "Shadow")`. The demo uses
that same viewer, so it has the same directional light as `osgVerse_Viewer` and
the shadow direction is *not* the module default. The one thing still worth
confirming while debugging: `_lightGeode` is added to `_root` without a
`Pipeline::setPipelineMask()`, unlike the scene root — log `LightModule::
getLightNumber()` (or the first column of the parameter table) to be sure the
drawable is culled into `LightGlobalManager` and actually reaches the table.

### 3. Lighting / IBL — TBO fallback remains

The demo used to pass an empty sky name, so `StandardPipelineParameters` could
not find a `.ibl.rseq` and generated the IBL at run time from the stand-in sky
gradient (`Error reading file .ibl.rseq: file not handled`). It now passes
`SKYBOX_DIR + "barcelona.hdr"`, preloads `assets/skyboxes/barcelona.hdr` and its
`barcelona.ibl.rseq`, and links the `hdr` and `verse_image` readers, so the
desktop viewer's baked BRDF LUT, prefiltered environment and irradiance are used
and the run-once Prefilter / IrrConvolution stages are gone. The remaining
difference from the desktop viewer:

* `GL_MAX_TEXTURE_BUFFER_SIZE = 0` makes the light module fall back to the
  `Texture2D` light table and disables light clustering, so a scene with many
  lights will look and perform differently. The current demo only has one light,
  so this does not change its picture; enabling clustering would need a
  texture2D version of the two cluster buffers and their `texelFetch` reads.
* `[Utilities] Get screen size 0 x 0` is fixed for the canvas build (see above).
* `error: Error reading file : file not handled` (empty name) is not reproduced
  on the current build.

## Done — keep the tests passing

| Item | How it works now | Test |
| --- | --- | --- |
| P0-1 sample a depth texture through `sampler2D` | *depth mirror*: a companion `rgba16float` texture per depth texture, refreshed by `UtilsWgpu::mirrorDepth()` when a render pass that wrote the depth *texture* attachment ends; `sampler2D` binds the mirror | `depth_sample`, `shadow_depth_only`, `deferred_offscreen` |
| P0-2 half-float render targets | `EXT_color_buffer_float` (`colorBufferFloatEXT`) advertised, so RGBA16F/32F are accepted as attachments | `mrt_gbuffer` |
| P0-3 MRT | up to `maxDrawBuffers` colour attachments with independent formats (blend/write-mask state is carried per target), `GL_NONE` slots, `glClearBuffer*` per attachment | `mrt_gbuffer`, `deferred_offscreen` |
| P0-4 depth-only passes | a render pass with `colorAttachmentCount == 0` and a depth attachment | `shadow_depth_only` |
| P0-4 depth readback | routed to the depth-stencil target with the `DepthOnly` aspect; `GL_NV_read_depth` advertised; the copy covers the whole subresource (WebGPU requirement) | `shadow_depth_only` |
| P1 default-block uniform arrays | `uniform mat4 x[4]`, `vec4 x[4]`, ... including `glUniform*` with `count > 1` | `uniform_array` |
| P1 mipmap filters | the four GL filter combinations map onto WebGPU mag/min/mipmap filters; mip levels are sampled correctly (verified with `NEAREST_MIPMAP_NEAREST` + `textureLod()`) | `mipmap_sampler` |
| P1 `glReadPixels` from FBO attachments | colour and depth | `mrt_gbuffer`, `shadow_depth_only` |
| P1 `glBlitFramebuffer` with different sizes/formats | direct texture copy when formats, sizes and flips match, otherwise a shader pass | `blit` |
| P1 `glGetShaderInfoLog` | Tint/WGSL diagnostics forwarded through `CreateWGPUShaderModuleTask::getResult()` | — |
| P2 default uniform churn | per-stage uniform blocks are bump-allocated into one per-context arena buffer and bound with dynamic offsets; a program's bind group is created once instead of once per uniform change | `uniform_arena`, `uniform_array` |
| P2 `sampler2D` as a function parameter | WGSL has no combined sampler type, so `MonomorphizeUnsupportedFunctions` now also specializes functions with sampler parameters and substitutes the caller's global sampler; calls whose sampler argument is still a parameter of the calling function are deferred to the next pass, otherwise the original definition would be dropped while deep-copied bodies still referenced it | — (needed by osgVerse's shadow shaders) |
| P1 8-bit index buffers | WebGPU has no `uint8` index format, so `DrawElementsUByte` is widened to 16-bit even when an element array buffer supplies the indices (`osg::createTexturedQuadGeometry` uses it), and the index buffer binding follows the streaming buffer | — (needed by osgVerse's full-screen passes) |
| P4 default (disabled) vertex attributes | a location the shader reads but the vertex array does not enable becomes a WebGPU constant attribute (`arrayStride` 0) carrying GL's current generic value, uploaded per draw into a second arena; the pipeline slot format follows the value's component type | `default_attribute` |

Regression context from earlier work (no action needed): compressed-texture mip
copies aligned to 4x4 blocks, `glDepthMask` reaching `depthWriteEnabled`,
`setCompressedImage` / `setCompressedSubImage`, compressed texels uploaded with
`queueWriteTexture`, `getMappedRange` overlap handling in
`BufferWgpu::setSubData`, `CopySrc` on the swapchain texture so `glReadPixels`
can read the default framebuffer, the `textureCompression*` extensions, and the
WGSL translator fixes for fragment builtins (`gl_FragCoord`, `gl_FrontFacing`)
and versioned builtin symbols.

---

## P2 — performance: done

* **Uncompressed texture uploads no longer allocate a staging buffer per
  update.** `ImageHelper::stageTextureUpload` keeps the converted texels in CPU
  memory in the `SubresourceUpdate`, the same way compressed uploads do, and
  `flushSingleLevelUpdates` hands them to `queueWriteTexture`. No mapped or
  copy buffer is created for an upload.
* **The depth mirror pass is lazy.** A depth texture that has never been bound to
  a sampler skips the mirror pass (`ContextWgpu::endRenderPass` only marks it
  dirty). The first draw that samples it refreshes the mirror right before its
  render pass opens
  (`ProgramExecutableWgpu::refreshBoundDepthMirrors`), and from then on each
  depth-writing pass keeps it up to date as before. A depth texture used only
  for readback therefore never pays for a mirror pass, and there is no
  one-frame delay on first sampling.
* Pipeline cache keys are **fine** as they are: `RenderPipelineDesc::hash()`
  hashes the whole structure and `operator==` is a `memcmp`, so per-attachment
  formats, blend, depth mask and every new field automatically join the key.

---

## P3 — optional features, implementable, only needed if the application uses them

* **Shadow samplers (`sampler2DShadow` / `GL_COMPARE_REF_TO_TEXTURE`).** The
  layout side already maps `gl::SamplerFormat::Shadow` to
  `WGPUSamplerBindingType_Comparison` + `sampleType: Depth`; what is missing is
  the WGSL side (`texture_depth_2d` + `sampler_comparison`, and
  `texture(shadowSampler, vec3(uv, ref))` → `textureSampleCompare*`). Needed for
  classic PCF shadow techniques; the raw-depth mirror already covers
  VSM/ESM/EVSM and any shader that reads depth itself. osgVerse declares
  `ShadowMap0..3` as plain `sampler2D`, so this is not blocking.
* **Arrays of samplers** (`sampler2D ShadowMap[4]`). Rejected in
  `ProgramExecutableWgpu` (anglebug 389145696); would need an array-of-textures
  binding layout. osgVerse does not use it.

## P4 — general GLES gaps, not needed by the deferred chain, cheap to fix on demand

* `GL_TRIANGLE_FAN` draws are dropped (`ContextWgpu` rejects the primitive mode).
* `GL_FRONT_AND_BACK` culling falls back to culling nothing (`GetCullMode`).
* `GL_CONSTANT_ALPHA` / `GL_ONE_MINUS_CONSTANT_ALPHA` blend factors.
* `RenderbufferWgpu::initializeContents()`.
* `glCopyTexImage*` self-copy (source == destination).
* Indirect draws and `glMultiDraw*`.

## Not planned — declared in README / CAPABILITIES.md instead

MSAA (WebGPU cannot sample, copy or depth-resolve a multisampled texture);
depth/stencil blits with a different size or format; the depth mirror's 16-bit
precision; anisotropic filtering (the extension is not advertised); incomplete
textures aborting the draw; compute, transform feedback, queries, fences and
sync being no-ops; and the headless-Chrome swap-chain limitation that makes the
offscreen pbuffer the only CI path (see
[AGENTS.md § 8](AGENTS.md#8-environment-quirks)).
