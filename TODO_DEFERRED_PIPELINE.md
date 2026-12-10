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

## P2 — performance: what is left

* **One staging buffer per uncompressed texture upload.** Compressed uploads
  already go through `queueWriteTexture`; uncompressed ones still create a
  staging buffer and map it per update. Batch them into one linear staging
  buffer per frame, the way default uniforms now use an arena.
* **The depth mirror pass is unconditional.** Every render pass that writes a
  depth *texture* attachment runs the mirror pass, even when that texture is
  never bound to a sampler (a depth texture used only for readback pays for it).
  Skipping it needs dirty tracking at sampler-bind time *and* must not delay the
  mirror by a frame: the first frame that samples the texture would then read an
  empty mirror.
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
