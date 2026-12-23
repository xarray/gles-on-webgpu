# Copyright 2026 gles-on-webgpu authors
#
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# CMake port of the subset of ANGLE's GN build that is needed to produce a
# GLES/EGL library backed by WebGPU (Dawn).
#
# The source lists are transcribed from:
#   BUILD.gn, src/libGLESv2.gni, src/compiler.gni
#   src/libANGLE/renderer/wgpu/BUILD.gn + wgpu_sources.gni
# for the Linux-only, WebGPU-only configuration:
#   angle_enable_wgpu=true, everything else disabled, capture disabled,
#   Rust IR translator disabled.
#
# Targets produced (all static):
#   angle_common, angle_common_shader_state, angle_preprocessor,
#   angle_translator, angle_translator_headers, angle_image_util,
#   angle_gpu_info_util, angle_version_info, angle_gl_enum_utils,
#   angle_frame_capture_mock, angle_wgpu_backend, libANGLE,
#   libGLESv2, libEGL, gles-on-webgpu (aggregate)

# ---------------------------------------------------------------------------
# Generated headers
# ---------------------------------------------------------------------------
file(MAKE_DIRECTORY "${ANGLE_GEN_DIR}")

set(_program_version_inputs "${ANGLE_GEN_DIR}/program_version_inputs.txt")
file(WRITE "${_program_version_inputs}" "")

add_custom_command(
    OUTPUT "${ANGLE_GEN_DIR}/angle_commit.h"
    COMMAND ${CMAKE_COMMAND} -E env "ANGLE_UPSTREAM_HASH=gles-on-webgpu"
            "${Python3_EXECUTABLE}" "${ANGLE_DIR}/src/commit_id.py"
            gen "${ANGLE_GEN_DIR}/angle_commit.h"
    DEPENDS "${ANGLE_DIR}/src/commit_id.py"
    COMMENT "Generating angle_commit.h"
    VERBATIM)

add_custom_command(
    OUTPUT "${ANGLE_GEN_DIR}/ANGLEShaderProgramVersion.h"
    COMMAND "${Python3_EXECUTABLE}" "${ANGLE_DIR}/src/program_serialize_data_version.py"
            "${ANGLE_GEN_DIR}/ANGLEShaderProgramVersion.h" "${_program_version_inputs}"
    DEPENDS "${ANGLE_DIR}/src/program_serialize_data_version.py" "${_program_version_inputs}"
    COMMENT "Generating ANGLEShaderProgramVersion.h"
    VERBATIM)

add_custom_target(angle_generated_headers DEPENDS
    "${ANGLE_GEN_DIR}/angle_commit.h"
    "${ANGLE_GEN_DIR}/ANGLEShaderProgramVersion.h")

# ---------------------------------------------------------------------------
# Common compile settings for every ANGLE target
# ---------------------------------------------------------------------------
# Directory holding patched copies of the vendored sources. See
# angle_patched_source() below; it mirrors the ANGLE tree so that a patched
# header is picked up by the very same #include that finds the original.
set(GLES_ON_WEBGPU_PATCH_DIR "${CMAKE_BINARY_DIR}/patched_sources")
file(MAKE_DIRECTORY "${GLES_ON_WEBGPU_PATCH_DIR}")

set(ANGLE_INTERNAL_INCLUDE_DIRS
    # The patched tree comes first, so a patched header shadows the original.
    "${GLES_ON_WEBGPU_PATCH_DIR}/include"
    "${ANGLE_DIR}/include"
    "${GLES_ON_WEBGPU_PATCH_DIR}/src"
    "${ANGLE_DIR}/src"
    "${ANGLE_GEN_DIR}"
    "${ANGLE_DIR}/src/common/base"
    "${ANGLE_DIR}/src/common/third_party/xxhash")

# Mirrors ANGLE's internal_config + angle_static_config + angle_common_config.
set(ANGLE_INTERNAL_DEFINES
    ANGLE_STATIC=1
    ANGLE_EXPORT=
    ANGLE_UTIL_EXPORT=
    EGLAPI=
    GL_APICALL=
    GL_API=
    ANGLE_IS_LINUX
    EGL_NO_X11
    ANGLE_OUTSIDE_WEBKIT)

# X11 window surfaces (used by the GLFW example). Mirrors ANGLE's
# libANGLE_config / internal_config which define ANGLE_USE_X11.
if(GLES_ON_WEBGPU_ENABLE_X11)
    list(APPEND ANGLE_INTERNAL_DEFINES ANGLE_USE_X11)
    set(GLES_ON_WEBGPU_X11_LIBS "")
    if(TARGET X11::X11)
        set(GLES_ON_WEBGPU_X11_LIBS X11::X11)
    endif()
else()
    set(GLES_ON_WEBGPU_X11_LIBS "")
endif()

if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    # emcc defines __EMSCRIPTEN__ but not __linux__, and ANGLE's
    # src/common/platform.h looks for the older, non-underscored EMSCRIPTEN
    # spelling to classify the platform (as POSIX, which is what Emscripten is).
    list(APPEND ANGLE_INTERNAL_DEFINES EMSCRIPTEN)
endif()

# ---------------------------------------------------------------------------
# Patches against the vendored ANGLE sources
#
# The vendored files are kept byte-identical to upstream: when a fix is needed,
# a patched copy is generated into the build tree and compiled instead. Every
# patch matches on exact text and configure fails loudly if that text is gone,
# so refreshing the vendored sources cannot silently drop a fix.
#
# The patches fall into two groups:
#
#   * Backend patches - fix the wgpu backend in the WebGPU-only configuration,
#     which ANGLE's own build never exercises. They are needed with every
#     compiler and on every platform.
#   * Toolchain patches - workarounds for a specific compiler / standard library
#     or platform (GCC/libstdc++, Emscripten).
# ---------------------------------------------------------------------------
function(angle_patched_source rel_path search replace out_var)
    # An optional fourth argument is the file to patch, which lets a second patch
    # chain onto the result of a first one instead of the pristine source.
    if(ARGC GREATER 4)
        set(_src "${ARGV4}")
    else()
        set(_src "${ANGLE_DIR}/${rel_path}")
    endif()
    file(READ "${_src}" _contents)
    string(FIND "${_contents}" "${search}" _pos)
    if(_pos EQUAL -1)
        message(FATAL_ERROR
            "The patch for ${rel_path} no longer applies. "
            "The ANGLE source may have changed; please update cmake/angle.cmake.")
    endif()
    string(REPLACE "${search}" "${replace}" _patched "${_contents}")
    # Keep the tree layout: a patched header has to sit where the same #include
    # that finds the original will find it (see ANGLE_INTERNAL_INCLUDE_DIRS).
    set(_out "${GLES_ON_WEBGPU_PATCH_DIR}/${rel_path}")
    file(WRITE "${_out}" "${_patched}")
    set(${out_var} "${_out}" PARENT_SCOPE)
endfunction()

# Returns the source to compile for rel_path, applying whichever patches apply.
function(angle_portable_source rel_path out_var)
    # --- Backend patches: needed with every compiler ------------------------
    if(rel_path STREQUAL "src/libANGLE/Display.cpp")
        # A WebGPU-only build defines none of the backends that ANGLE uses to
        # pick a default platform type, so add one for the wgpu backend.
        angle_patched_source("${rel_path}"
            "#elif defined(ANGLE_ENABLE_NULL)\n    return EGL_PLATFORM_ANGLE_TYPE_NULL_ANGLE;\n#else\n#    error No default ANGLE platform type"
            "#elif defined(ANGLE_ENABLE_WGPU)\n    return EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE;\n#elif defined(ANGLE_ENABLE_NULL)\n    return EGL_PLATFORM_ANGLE_TYPE_NULL_ANGLE;\n#else\n#    error No default ANGLE platform type"
            _patched)
        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/DisplayWgpu.cpp")
        # The backend advertises maxPBufferWidth/Height = 0, which makes every
        # eglCreatePbufferSurface() fail (0 means "no pbuffer may be larger than
        # 0"). Advertise a usable limit instead.
        angle_patched_source("${rel_path}"
            "    config.maxPBufferWidth       = 0;\n    config.maxPBufferHeight      = 0;\n    config.maxPBufferPixels      = 0;"
            "    config.maxPBufferWidth       = 16384;\n    config.maxPBufferHeight      = 16384;\n    config.maxPBufferPixels      = 16384 * 16384;"
            _patched)

        if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
            # Emscripten is classified as ANGLE_PLATFORM_LINUX (see
            # src/common/platform.h), so without this the backend concludes there
            # is no window surface and replaces CreateWgpuWindowSurface with an
            # UNIMPLEMENTED() stub, which wasm/WindowSurfaceWgpuEmscripten.cpp
            # would then clash with. The canvas is a real window surface.
            angle_patched_source("${rel_path}"
                "#if defined(ANGLE_PLATFORM_LINUX) && !defined(ANGLE_USE_X11) && !defined(ANGLE_USE_WAYLAND)"
                "#if defined(ANGLE_PLATFORM_LINUX) && !defined(ANGLE_USE_X11) && !defined(ANGLE_USE_WAYLAND) && !defined(EMSCRIPTEN)"
                _patched "${_patched}")

            # The backend compiles with WGPU_SKIP_DECLARATIONS, so the webgpu.h
            # entry points are not declared here. Compressed textures can only be
            # created when the device was requested with the optional
            # texture-compression-bc feature, which needs this one entry point.
            angle_patched_source("${rel_path}"
                "#include <dawn/dawn_proc.h>"
                "#include <dawn/dawn_proc.h>\n\nextern \"C\" WGPUBool wgpuAdapterHasFeature(WGPUAdapter adapter,\n                                              WGPUFeatureName feature);"
                _patched "${_patched}")

            # Compressed textures (S3TC/DXT and friends) need the optional BC
            # feature; without it the browser refuses to create a bc*-unorm
            # texture, and the textures in Sponza.osgb are DXT5/DXT1.
            # RGBA32F textures are unfilterable unless the optional
            # float32-filterable feature is enabled, while GLES exposes them as
            # ordinary sampler2D textures (OES_texture_float, sampler2D + float
            # layout); request it as well so 32-bit float textures keep working.
            angle_patched_source("${rel_path}"
                "    std::vector<WGPUFeatureName> requiredFeatures;  // empty for now"
                "    std::vector<WGPUFeatureName> requiredFeatures;\n    if (wgpuAdapterHasFeature(mAdapter.get(), WGPUFeatureName_TextureCompressionBC))\n    {\n        requiredFeatures.push_back(WGPUFeatureName_TextureCompressionBC);\n    }\n    if (wgpuAdapterHasFeature(mAdapter.get(), WGPUFeatureName_Float32Filterable))\n    {\n        requiredFeatures.push_back(WGPUFeatureName_Float32Filterable);\n    }"
                _patched "${_patched}")

            # The backend blocks on every shader-module compilation and on every
            # error-scope pop (CreateWGPUShaderModuleTask / PopScope). Under
            # Emscripten each of those is an Asyncify suspension point, and a
            # suspension in the middle of a frame moves the rest of the frame into
            # the next JavaScript task, where the canvas texture the frame was
            # drawing into has already been destroyed ("Destroyed texture used in
            # a submit"). A lazily compiled shader variant is enough to make the
            # picture flicker. avoidWaitAny is the flag ANGLE keeps for embedders
            # that cannot block: with it the shader-compilation and error-scope
            # results are reported asynchronously instead of being waited on.
            angle_patched_source("${rel_path}"
                "    ANGLE_FEATURE_CONDITION((&mFeatures), avoidWaitAny, false);"
                "    ANGLE_FEATURE_CONDITION((&mFeatures), avoidWaitAny, true);"
                _patched "${_patched}")
        endif()

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/SurfaceWgpu.h" AND
       GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
        # The canvas texture has to be re-acquired once per frame, from inside the
        # frame's JavaScript task; see the swapImpl/FramebufferWgpu patches.
        angle_patched_source("${rel_path}"
            "  protected:\n    EGLNativeWindowType getNativeWindow() const { return mNativeWindow; }\n\n  private:\n    angle::Result initializeImpl(const egl::Display *display);"
            "  public:\n    // Emscripten only: the browser hands out a fresh canvas texture for every\n    // animation frame and invalidates it once the frame's JavaScript task ends,\n    // so a surface-backed attachment has to be re-acquired inside each frame.\n    // FramebufferWgpu calls this before it starts a frame's first render pass;\n    // on the other platforms the texture outlives the frame and it is a no-op.\n    angle::Result acquireTextureForFrame();\n\n  protected:\n    EGLNativeWindowType getNativeWindow() const { return mNativeWindow; }\n\n  private:\n    angle::Result initializeImpl(const egl::Display *display);"
            _patched)

        angle_patched_source("${rel_path}"
            "    EGLNativeWindowType mNativeWindow;\n    webgpu::SurfaceHandle mSurface;"
            "    EGLNativeWindowType mNativeWindow;\n    webgpu::SurfaceHandle mSurface;\n\n    // The display the surface was initialized with, so acquireTextureForFrame()\n    // needs no arguments. Only used by the Emscripten build.\n    const egl::Display *mDisplay = nullptr;\n    bool mFrameTextureAcquired   = false;"
            _patched "${_patched}")

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/SurfaceWgpu.cpp" AND
       GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
        # The browser presents the canvas when this frame's JavaScript task
        # returns, and its texture is only valid for that task: acquire it inside
        # the frame (see acquireTextureForFrame) instead of at the end of the swap
        # the way the native backends do. wgpuSurfacePresent is not implemented
        # there at all, so it has to go too.
        #
        # initializeImpl() deliberately does not take a texture: the one it could
        # take belongs to the task that initialized EGL, and that task can be
        # split by an Asyncify suspension, after which the browser has already
        # destroyed it. Commands recorded against it would then be submitted
        # against a dead texture ("Destroyed texture used in a submit"). The first
        # frame acquires its own, inside its own task.
        angle_patched_source("${rel_path}"
            "    ANGLE_TRY(configureSurface(display, size));\n    ANGLE_TRY(updateCurrentTexture(display));\n\n    return angle::Result::Continue;\n}"
            "    mDisplay = display;\n\n    ANGLE_TRY(configureSurface(display, size));\n\n    return angle::Result::Continue;\n}\n\nangle::Result WindowSurfaceWgpu::acquireTextureForFrame()\n{\n    if (mFrameTextureAcquired || mDisplay == nullptr)\n    {\n        return angle::Result::Continue;\n    }\n\n    // Reconfiguring the surface destroys the swap-chain textures, so a pending\n    // resize has to be applied *before* the frame's texture is taken.\n    gl::Extents size;\n    ANGLE_TRY(getCurrentWindowSize(mDisplay, &size));\n    if (size != mCurrentSurfaceSize)\n    {\n        ANGLE_TRY(configureSurface(mDisplay, size));\n    }\n\n    // Only mark the frame as acquired once the texture really is in hand: a\n    // failed attempt has to be retried by the next command instead of leaving\n    // the surface with a dead view for the rest of the frame.\n    ANGLE_TRY(updateCurrentTexture(mDisplay));\n    mFrameTextureAcquired = true;\n    return angle::Result::Continue;\n}"
            _patched)

        angle_patched_source("${rel_path}"
            "    ContextWgpu *contextWgpu    = webgpu::GetImpl(context);\n    const DawnProcTable *wgpu   = webgpu::GetProcs(contextWgpu);\n\n    ANGLE_TRY(contextWgpu->flush(webgpu::RenderPassClosureReason::EGLSwapBuffers));\n\n    wgpu->surfacePresent(mSurface.get());"
            "    ContextWgpu *contextWgpu    = webgpu::GetImpl(context);\n\n    ANGLE_TRY(contextWgpu->flush(webgpu::RenderPassClosureReason::EGLSwapBuffers));"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "    gl::Extents size;\n    ANGLE_TRY(getCurrentWindowSize(display, &size));\n    if (size != mCurrentSurfaceSize)\n    {\n        ANGLE_TRY(configureSurface(display, size));\n    }\n\n    ANGLE_TRY(updateCurrentTexture(display));"
            "    // The surface is reconfigured at the start of the next frame, before its\n    // texture is acquired (see acquireTextureForFrame): reconfiguring here would\n    // destroy the texture the submit above already references.\n\n    // This frame's canvas texture is invalid from here on; the next frame\n    // acquires a fresh one before its first render pass.\n    mFrameTextureAcquired = false;"
            _patched "${_patched}")

        # The backend asks for RenderAttachment | CopySrc | CopyDst |
        # TextureBinding and asserts the surface advertises all of them. The
        # browser-side implementation of wgpuSurfaceGetCapabilities reports the
        # formats, present modes and alpha modes but not the usages, so that
        # intersection would come out as 0 and wgpuSurfaceConfigure would then
        # create the swap-chain texture with no usage at all. RenderAttachment is
        # always supported and CopySrc keeps glReadPixels working on the default
        # framebuffer.
        angle_patched_source("${rel_path}"
            "    mSurfaceTextureUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |\n                           WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding;\n    ASSERT((surfaceCapabilities.usages & mSurfaceTextureUsage) == mSurfaceTextureUsage);"
            "    mSurfaceTextureUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;\n    if (surfaceCapabilities.usages != 0)\n    {\n        mSurfaceTextureUsage = static_cast<WGPUTextureUsage>(\n            surfaceCapabilities.usages &\n            (WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |\n             WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding));\n    }"
            _patched "${_patched}")

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/FramebufferWgpu.cpp" AND
       GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
        # See the SurfaceWgpu.cpp patch: whatever reads the attachment's texture
        # view first in a frame has to re-acquire it for the frame the browser is
        # composing, and both a clear and a draw can be that command.
        angle_patched_source("${rel_path}"
            "#include \"libANGLE/renderer/wgpu/RenderTargetWgpu.h\"\n#include \"libANGLE/renderer/wgpu/wgpu_utils.h\""
            "#include \"libANGLE/Surface.h\"\n#include \"libANGLE/renderer/wgpu/RenderTargetWgpu.h\"\n#include \"libANGLE/renderer/wgpu/SurfaceWgpu.h\"\n#include \"libANGLE/renderer/wgpu/wgpu_utils.h\""
            _patched)

        angle_patched_source("${rel_path}"
            "namespace rx\n{\n\nFramebufferWgpu::FramebufferWgpu(const gl::FramebufferState &state) : FramebufferImpl(state)"
            "namespace rx\n{\n\nnamespace\n{\n// A framebuffer attachment that comes from an EGL surface holds no texture of\n// its own: on Emscripten the canvas owns it and hands out a new one for every\n// animation frame, invalidating it as soon as the frame's JavaScript task ends.\n// Such an attachment therefore has to be refreshed once per frame, before\n// anything reads its texture view. Attachments backed by an FBO return no\n// surface, and on the other platforms the texture outlives the frame, so this is\n// a no-op there.\nangle::Result AcquireSurfaceTextureForFrame(const gl::FramebufferState &state)\n{\n    // Only the default framebuffer can be backed by an EGL surface. An FBO attachment's\n    // resource is a texture or a renderbuffer, and FramebufferAttachment::getSurface() is a\n    // static downcast (GetAs), so calling it there would reinterpret that object as an\n    // egl::Surface and the dynamic_cast below would read a garbage vtable.\n    if (!state.isDefault())\n    {\n        return angle::Result::Continue;\n    }\n    const gl::FramebufferAttachment *attachment = state.getColorAttachment(0);\n    if (attachment == nullptr)\n    {\n        return angle::Result::Continue;\n    }\n    const egl::Surface *eglSurface = attachment->getSurface();\n    if (eglSurface == nullptr)\n    {\n        return angle::Result::Continue;\n    }\n    if (WindowSurfaceWgpu *windowSurface =\n            dynamic_cast<WindowSurfaceWgpu *>(eglSurface->getImplementation()))\n    {\n        return windowSurface->acquireTextureForFrame();\n    }\n    return angle::Result::Continue;\n}\n}  // anonymous namespace\n\nFramebufferWgpu::FramebufferWgpu(const gl::FramebufferState &state) : FramebufferImpl(state)"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "    ASSERT(clearDepth || clearStencil || clearColor);\n\n    ContextWgpu *contextWgpu = GetImplAs<ContextWgpu>(context);"
            "    ASSERT(clearDepth || clearStencil || clearColor);\n\n    // A clear may be the first command of the frame, so refresh before the\n    // render pass below reads the attachment's texture view.\n    ANGLE_TRY(AcquireSurfaceTextureForFrame(mState));\n\n    ContextWgpu *contextWgpu = GetImplAs<ContextWgpu>(context);"
            _patched "${_patched}")

        # Syncing the framebuffer can build (and start) a render pass from the
        # attachment views - addNewColorAttachments() is fed by
        # flushAttachmentUpdates() - so the frame's surface texture has to be
        # refreshed before that happens, not only in the clear/draw paths.
        # Otherwise the pass still references the previous frame's canvas
        # texture and the submit fails with "Destroyed texture used in a submit".
        angle_patched_source("${rel_path}"
            "angle::Result FramebufferWgpu::syncState(const gl::Context *context,\n                                         GLenum binding,\n                                         const gl::Framebuffer::DirtyBits &dirtyBits,\n                                         gl::Command command)\n{\n    ContextWgpu *contextWgpu         = webgpu::GetImpl(context);"
            "angle::Result FramebufferWgpu::syncState(const gl::Context *context,\n                                         GLenum binding,\n                                         const gl::Framebuffer::DirtyBits &dirtyBits,\n                                         gl::Command command)\n{\n    ContextWgpu *contextWgpu         = webgpu::GetImpl(context);\n\n    ANGLE_TRY(AcquireSurfaceTextureForFrame(mState));"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "angle::Result FramebufferWgpu::flushDeferredClears(ContextWgpu *contextWgpu)\n{\n    if (mDeferredClears.empty())"
            "angle::Result FramebufferWgpu::flushDeferredClears(ContextWgpu *contextWgpu)\n{\n    ANGLE_TRY(AcquireSurfaceTextureForFrame(mState));\n    if (mDeferredClears.empty())"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "angle::Result FramebufferWgpu::startNewRenderPass(ContextWgpu *contextWgpu)\n{\n    ANGLE_TRY(contextWgpu->endRenderPass(webgpu::RenderPassClosureReason::NewRenderPass));"
            "angle::Result FramebufferWgpu::startNewRenderPass(ContextWgpu *contextWgpu)\n{\n    // A draw is the other command that can open a frame, so refresh before the\n    // descriptor below reads the attachment's texture view.\n    ANGLE_TRY(AcquireSurfaceTextureForFrame(mState));\n\n    ANGLE_TRY(contextWgpu->endRenderPass(webgpu::RenderPassClosureReason::NewRenderPass));"
            _patched "${_patched}")

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/ContextWgpu.cpp")
        # WebGPU vertex buffers are a flat array: RenderPipelineDesc::createPipeline
        # walks the GL attributes in ascending order and gives each declared one the
        # next free slot, so a slot is an attribute's rank among the declared
        # attributes, not its GL index. handleDirtyVertexBuffers bound by GL index,
        # which only agrees when the declared attributes are contiguous.
        # OpenSceneGraph enables locations 0 (osg_Vertex) and 2 (osg_Color), so
        # slot 1 was left unset and every draw failed with
        # "Vertex buffer slot 1 required by [RenderPipeline] was not set".
        #
        # The pipeline declares every enabled attribute and every disabled one the
        # shader reads; the latter is a constant attribute (arrayStride 0, see
        # RenderPipelineDesc::createPipeline and ContextWgpu::uploadDefaultVertexAttribute)
        # because osgVerse's shaders read osg_Color and osg_MultiTexCoord1 even when a
        # model has no such array, and GL supplies the current generic value there.
        # Walk both sets in the same order here so the slots stay in step.
        angle_patched_source("${rel_path}"
            "    VertexArrayWgpu *vertexArrayWgpu = GetImplAs<VertexArrayWgpu>(mState.getVertexArray());\n    for (size_t slot : slots)\n    {\n        const VertexBufferWithOffset &buffer = vertexArrayWgpu->getVertexBuffer(slot);\n        if (!buffer.buffer)\n        {\n            // Missing default attribute support\n            ASSERT(!mState.getVertexArray()->getVertexAttribute(slot).enabled);\n            UNIMPLEMENTED();\n            continue;\n        }\n        if (buffer.buffer->getMappedState())\n        {\n            ANGLE_TRY(buffer.buffer->unmap());\n        }\n        mCommandBuffer.setVertexBuffer(static_cast<uint32_t>(slot), buffer.buffer->getBuffer(),\n                                       buffer.offset, WGPU_WHOLE_SIZE);\n    }"
            "    VertexArrayWgpu *vertexArrayWgpu        = GetImplAs<VertexArrayWgpu>(mState.getVertexArray());\n    const gl::VertexArray *vertexArray = mState.getVertexArray();\n\n    // See this file's patch comment in cmake/angle.cmake: the WebGPU slot of an\n    // attribute is its rank among the attributes createPipeline declares.\n    uint32_t wgpuSlot = 0;\n    for (size_t attribIndex = 0; attribIndex < gl::MAX_VERTEX_ATTRIBS; ++attribIndex)\n    {\n        const bool enabled = vertexArray->getVertexAttribute(attribIndex).enabled;\n        if (!enabled && !mCurrentRenderPipelineAllAttributes.test(attribIndex))\n        {\n            continue;\n        }\n\n        if (enabled)\n        {\n            const VertexBufferWithOffset &buffer =\n                vertexArrayWgpu->getVertexBuffer(attribIndex);\n            if (buffer.buffer)\n            {\n                if (buffer.buffer->getMappedState())\n                {\n                    ANGLE_TRY(buffer.buffer->unmap());\n                }\n                mCommandBuffer.setVertexBuffer(wgpuSlot, buffer.buffer->getBuffer(), buffer.offset,\n                                               WGPU_WHOLE_SIZE);\n            }\n        }\n        else\n        {\n            // The shader reads an attribute the vertex array does not enable, so GL supplies\n            // the current generic value.  WebGPU has no constant vertex attributes, but an\n            // arrayStride of 0 reads the same element for every vertex.\n            uint32_t offset = 0;\n            ANGLE_TRY(uploadDefaultVertexAttribute(\n                mState.getVertexAttribCurrentValue(attribIndex), &offset));\n            mCommandBuffer.setVertexBuffer(wgpuSlot, getDefaultVertexAttributeArenaHandle(),\n                                           offset, WGPU_WHOLE_SIZE);\n        }\n        ++wgpuSlot;\n    }\n\n    (void)slots;"
            _patched)

        # glDepthMask() never reached the pipeline: DIRTY_BIT_DEPTH_MASK was
        # ignored, so every pipeline kept the zero-initialized
        # depthWriteEnabled=false and opaque geometry never wrote depth, which
        # looks like depth testing being off. Depth writes also depend on
        # GL_DEPTH_TEST, so both dirty bits feed the same value.
        angle_patched_source("${rel_path}"
            "            case gl::state::DIRTY_BIT_DEPTH_TEST_ENABLED:\n                // Enabled and func get combined into one state in WebGPU. Only sync it once.\n                iter.setLaterBit(gl::state::DIRTY_BIT_DEPTH_FUNC);\n                break;"
            "            case gl::state::DIRTY_BIT_DEPTH_TEST_ENABLED:\n                // Enabled and func get combined into one state in WebGPU. Only sync it once.\n                iter.setLaterBit(gl::state::DIRTY_BIT_DEPTH_FUNC);\n                // Depth writes only happen while depth testing is enabled.\n                iter.setLaterBit(gl::state::DIRTY_BIT_DEPTH_MASK);\n                break;"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "            case gl::state::DIRTY_BIT_DEPTH_MASK:\n                break;"
            "            case gl::state::DIRTY_BIT_DEPTH_MASK:\n                if (mRenderPipelineDesc.setDepthWriteEnabled(\n                        glState.getDepthStencilState().depthMask &&\n                        glState.getDepthStencilState().depthTest))\n                {\n                    invalidateCurrentRenderPipeline();\n                }\n                break;"
            _patched "${_patched}")

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()
    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/wgpu_utils.cpp")
        # MAX_COMBINED_SHADER_OUTPUT_RESOURCES is hard-coded to 0, so any
        # fragment shader that writes an output fails to link. The spec requires
        # it to be at least MAX_DRAW_BUFFERS.
        angle_patched_source("${rel_path}"
            "    glCaps->maxCombinedShaderOutputResources = 0;"
            "    glCaps->maxCombinedShaderOutputResources = glCaps->maxDrawBuffers;"
            _patched)

        # WebGPU guarantees 16 vertex attributes. maxVertexBuffers (8 by default)
        # only limits how many buffers those attributes may be spread over, which
        # is what maxVertexAttribBindings already covers. Reporting 8 here makes
        # GL_MAX_VERTEX_ATTRIBS 8, and a GL renderer that binds its attribute
        # aliases above that (OpenSceneGraph uses locations 0..12 for
        # osg_Vertex/osg_Normal/osg_Color/osg_MultiTexCoord0..7/
        # osg_SecondaryColor/osg_FogCoord) then gets GL_INVALID_VALUE from every
        # glBindAttribLocation, which breaks program linking.
        angle_patched_source("${rel_path}"
            "    glCaps->maxVertexAttributes = rx::LimitToInt(\n        limitsWgpu.maxVertexBuffers);  // WebGPU has maxVertexBuffers and maxVertexAttributes but\n                                       // since each vertex attribute can use a unique buffer, we\n                                       // are limited by the total number of vertex buffers"
            "    glCaps->maxVertexAttributes = rx::LimitToInt(limitsWgpu.maxVertexAttributes);"
            _patched "${_patched}")

        # Compressed textures. The proc table has no entry point to query the
        # adapter's optional WebGPU features, and every browser that ships WebGPU
        # on desktop reports texture-compression-bc, which the format table maps
        # onto the BC formats. The S3TC flags below are the ones ANGLE's format
        # table actually gates the DXT1/DXT3/DXT5 formats on. Without them the
        # front-end rejects compressed textures with GL_INVALID_ENUM before the
        # backend sees them, which is what happened to the DXT5/DXT1 textures
        # embedded in OpenSceneGraph's Sponza.osgb.
        angle_patched_source("${rel_path}"
            "    glExtensions->textureStorageEXT = true;\n    glExtensions->rgb8Rgba8OES      = true;"
            "    glExtensions->textureStorageEXT = true;\n    glExtensions->rgb8Rgba8OES      = true;\n\n    glExtensions->textureCompressionS3tcEXT     = true;\n    glExtensions->textureCompressionS3tcSrgbEXT = true;\n    glExtensions->textureCompressionDxt1EXT     = true;\n    glExtensions->textureCompressionDxt3ANGLE   = true;\n    glExtensions->textureCompressionDxt5ANGLE   = true;\n    glExtensions->textureCompressionRgtcEXT     = true;\n    glExtensions->textureCompressionBptcEXT     = true;"
            _patched "${_patched}")

        if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
            # A packed depth/stencil attachment with no recorded clear keeps the
            # NaN that PackedRenderPassDepthStencilAttachment defaults to. Dawn
            # accepts that while the load op is Load, but the browser validates
            # that depthClearValue is finite whatever the load op is, and rejects
            # the whole render pass otherwise.
            angle_patched_source("${rel_path}"
                "        depthStencilAttachment.depthClearValue   = packedDepthStencilAttachment.depthClearValue;"
                "        depthStencilAttachment.depthClearValue =\n            std::isfinite(packedDepthStencilAttachment.depthClearValue)\n                ? packedDepthStencilAttachment.depthClearValue\n                : 1.0f;"
                _patched "${_patched}")
        endif()

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()

    # --- Toolchain patches --------------------------------------------------
    if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
        # Emscripten has no <linux/futex.h>, and src/common/platform.h classifies
        # it as ANGLE_PLATFORM_LINUX, which would select the futex-based mutex.
        # Fall back to the std::mutex implementation instead.
        if(rel_path STREQUAL "src/common/SimpleMutex.h")
            angle_patched_source("${rel_path}"
                "#    if defined(ANGLE_PLATFORM_LINUX) || defined(ANGLE_PLATFORM_ANDROID)"
                "#    if (defined(ANGLE_PLATFORM_LINUX) || defined(ANGLE_PLATFORM_ANDROID)) && \\\n        !defined(__EMSCRIPTEN__)"
                _patched)
            set(${out_var} "${_patched}" PARENT_SCOPE)
            return()
        endif()
    endif()

    # TODO(portability): the two below are verified with GCC/libstdc++ only.
    # Clang against libstdc++ hits the same two errors and needs them as well,
    # while Clang against libc++ and MSVC do not. Widen this condition (or
    # detect the standard library, e.g. by testing whether <__config> exists)
    # once those toolchains are actually built.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        if(rel_path STREQUAL "src/compiler/translator/IntermNode.cpp")
            # GCC cannot deduce StrictNumeric's conversion operator in `new T[n]`.
            angle_patched_source("${rel_path}"
                "checkedArraySize.ValueOrDie()"
                "static_cast<size_t>(checkedArraySize.ValueOrDie())"
                _patched)
            set(${out_var} "${_patched}" PARENT_SCOPE)
            return()
        endif()
        if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/FramebufferWgpu.cpp")
            # <__config> is a libc++ internal header and does not exist in
            # libstdc++; the file does not actually need it.
            angle_patched_source("${rel_path}"
                "#include <__config>\n"
                "// <__config> (a libc++ internal header) was included here; it is unavailable with libstdc++ and unused.\n"
                _patched)
            set(${out_var} "${_patched}" PARENT_SCOPE)
            return()
        endif()
    endif()

    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/wgpu_pipeline_state.h")
        # WGPUVertexFormat values go up to 0x2A (Snorm10_10_10_2); 5 bits is not
        # enough, Uint32/0x20 and every other wider integer vertex format would
        # be truncated to WGPUVertexFormat_Undefined and fail pipeline creation.
        angle_patched_source("${rel_path}"
            "constexpr uint32_t kVertexFormatBitCount = 5;"
            "constexpr uint32_t kVertexFormatBitCount = 6;"
            _patched)
        angle_patched_source("${rel_path}"
            "    uint8_t format : kVertexFormatBitCount;\n    uint8_t pad1 : 3;"
            "    uint8_t format : kVertexFormatBitCount;\n    uint8_t pad1 : 2;"
            _patched "${_patched}")
        # The divisor of a vertex attribute is not tracked by the backend at all, so
        # RenderPipelineDesc always emitted WGPUVertexStepMode_Undefined (which WebGPU
        # interprets as per-vertex stepping).  Instanced attributes such as osgVerse's
        # Gaussian user index were then read per vertex instead of per instance, giving
        # every instance the same few attribute values.  Keep one bit for the step mode.
        angle_patched_source("${rel_path}"
            "    uint8_t format : kVertexFormatBitCount;\n    uint8_t pad1 : 2;"
            "    uint8_t format : kVertexFormatBitCount;\n    uint8_t instanceStep : 1;\n    uint8_t pad1 : 1;"
            _patched "${_patched}")
        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()

    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/wgpu_pipeline_state.cpp")
        # A non-zero glVertexAttribDivisor() means the attribute advances once per instance,
        # which WebGPU expresses with WGPUVertexStepMode_Instance.  The backend used to leave
        # stepMode undefined (per-vertex stepping), so per-instance attributes (e.g. the
        # Gaussian splat index array) were read as if they were per-vertex.
        angle_patched_source("${rel_path}"
            "        newBufferLayout.stepMode       = WGPUVertexStepMode_Undefined;"
            "        newBufferLayout.stepMode       = (packedAttrib.enabled && packedAttrib.instanceStep)\n                                             ? WGPUVertexStepMode_Instance\n                                             : WGPUVertexStepMode_Vertex;"
            _patched)
        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()

    if(rel_path STREQUAL "src/libANGLE/renderer/wgpu/VertexArrayWgpu.cpp")
        # Remember whether the attribute is instanced so the pipeline can select the right
        # vertex step mode (see the wgpu_pipeline_state.cpp patch).  WebGPU has no divisor
        # other than 1, so any non-zero divisor steps once per instance.
        angle_patched_source("${rel_path}"
            "            SetBitField(mCurrentAttribs[attribIndex].offset, 0);\n            SetBitField(mCurrentAttribs[attribIndex].stride, binding.getStride());"
            "            SetBitField(mCurrentAttribs[attribIndex].offset, 0);\n            SetBitField(mCurrentAttribs[attribIndex].stride, binding.getStride());\n            SetBitField(mCurrentAttribs[attribIndex].instanceStep, binding.getDivisor() != 0);"
            _patched)
        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()

    if(rel_path STREQUAL "src/compiler/translator/wgsl/TranslatorWGSL.cpp")
        # The WGSL translator flips gl_Position.y for window surfaces (see
        # AppendVertexShaderPositionYCorrectionToMain) but, unlike the MSL and
        # SPIR-V translators (InsertFragCoordCorrection), never corrects
        # gl_FragCoord.  WebGPU's rasterizer derives gl_FragCoord from the
        # flipped position, so on a window surface it grows downwards while
        # GLSL defines it as growing upwards.  Any shader that uses
        # gl_FragCoord (e.g. osgVerse's 3DGS fragment shader) then sees y
        # mirrored, which pushes its gaussian kernels far from the fragment
        # center and discards everything.  Rewrite gl_FragCoord in a private
        # global with the same expression the other backends use:
        #   fragCoord.xy = (builtin.xy - renderArea / 2) * flipXY + renderArea / 2
        angle_patched_source("${rel_path}"
            "#include \"compiler/translator/tree_util/RunAtTheEndOfShader.h\""
            "#include \"compiler/translator/tree_util/FindSymbolNode.h\"\n#include \"compiler/translator/tree_util/ReplaceVariable.h\"\n#include \"compiler/translator/tree_util/RunAtTheBeginningOfShader.h\"\n#include \"compiler/translator/tree_util/RunAtTheEndOfShader.h\""
            _patched)

        angle_patched_source("${rel_path}"
            "    // Append the assignment as a statement at the end of the shader.\n    return RunAtTheEndOfShader(compiler, root, ifCall, &compiler->getSymbolTable());\n}\n\n}  // namespace"
            "    // Append the assignment as a statement at the end of the shader.\n    return RunAtTheEndOfShader(compiler, root, ifCall, &compiler->getSymbolTable());\n}\n\n// WebGPU rasterizes with the origin at the top left, so @builtin(position) grows downwards.\n// GLSL defines gl_FragCoord with its origin at the bottom left.  Rewrite gl_FragCoord into a\n// private global with the same correction the MSL and SPIR-V backends apply:\n//\n//     fragCoord.xy = (builtin.xy - renderArea / 2) * flipXY + renderArea / 2\n//\n// On a window surface flipXY.y is -1, which turns the top-down coordinate into GLSL's bottom-up\n// one (y' = height - y); on a pbuffer (flipXY.y = +1) the coordinate is left untouched.\n[[nodiscard]] bool InsertFragCoordCorrection(TCompiler *compiler,\n                                             TIntermBlock *root,\n                                             TSymbolTable *symbolTable,\n                                             const DriverUniform *driverUniforms)\n{\n    // A fragment shader that never reads gl_FragCoord does not need the correction.\n    if (FindSymbolNode(root, ImmutableString(\"gl_FragCoord\")) == nullptr)\n    {\n        return true;\n    }\n\n    const TVariable *fragCoord = static_cast<const TVariable *>(\n        symbolTable->findBuiltIn(ImmutableString(\"gl_FragCoord\"), compiler->getShaderVersion()));\n    if (fragCoord == nullptr)\n    {\n        return true;\n    }\n\n    constexpr ImmutableString kFlippedFragCoordName = ImmutableString(\"ANGLE_flippedFragCoord\");\n\n    TIntermTyped *flipXY = driverUniforms->getFlipXY(symbolTable, DriverUniformFlip::Fragment);\n    TIntermTyped *pivot  = driverUniforms->getHalfRenderArea();\n\n    TType *type = new TType(fragCoord->getType());\n    type->setQualifier(EvqGlobal);\n    TVariable *replacementVar =\n        new TVariable(symbolTable, kFlippedFragCoordName, type, SymbolType::AngleInternal);\n    DeclareGlobalVariable(root, replacementVar);\n\n    // Create the expression \"(builtin.xy - pivot) * flipXY + pivot\".\n    TIntermSwizzle *builtinXY  = new TIntermSwizzle(new TIntermSymbol(fragCoord), {0, 1});\n    TIntermBinary *removePivot = new TIntermBinary(EOpSub, builtinXY, pivot);\n    TIntermBinary *inverseXY   = new TIntermBinary(EOpMul, removePivot, flipXY);\n    TIntermBinary *plusPivot   = new TIntermBinary(EOpAdd, inverseXY, pivot->deepCopy());\n\n    // Keep z and w as they are.  The whole vector is assigned at once because WGSL does not\n    // allow assignments to multi-element swizzles.\n    TIntermSwizzle *builtinZW     = new TIntermSwizzle(new TIntermSymbol(fragCoord), {2, 3});\n    TIntermSequence constructorArgs = {plusPivot, builtinZW};\n    TIntermAggregate *corrected =\n        TIntermAggregate::CreateConstructor(fragCoord->getType(), &constructorArgs);\n    TIntermBinary *assignment =\n        new TIntermBinary(EOpAssign, new TIntermSymbol(replacementVar), corrected);\n\n    // All reads of gl_FragCoord now go through the corrected global, which is initialized at\n    // the beginning of main().\n    if (!ReplaceVariable(compiler, root, fragCoord, replacementVar))\n    {\n        return false;\n    }\n    if (!RunAtTheBeginningOfShader(compiler, root, assignment))\n    {\n        return false;\n    }\n    return compiler->validateAST(root);\n}\n\n}  // namespace"
            _patched "${_patched}")

        angle_patched_source("${rel_path}"
            "        if (!AppendVertexShaderDepthCorrectionToMain(this, root, &driverUniforms))\n        {\n            return false;\n        }\n    }"
            "        if (!AppendVertexShaderDepthCorrectionToMain(this, root, &driverUniforms))\n        {\n            return false;\n        }\n    }\n    else if (getShaderType() == GL_FRAGMENT_SHADER)\n    {\n        if (!InsertFragCoordCorrection(this, root, &getSymbolTable(), &driverUniforms))\n        {\n            return false;\n        }\n    }"
            _patched "${_patched}")

        set(${out_var} "${_patched}" PARENT_SCOPE)
        return()
    endif()

    set(${out_var} "${ANGLE_DIR}/${rel_path}" PARENT_SCOPE)
endfunction()

# Rewrites an absolute source list, substituting patched copies where needed.
function(angle_make_portable list_var)
    set(_result "")
    foreach(_abs IN LISTS ${list_var})
        string(REPLACE "${ANGLE_DIR}/" "" _rel "${_abs}")
        angle_portable_source("${_rel}" _new)
        list(APPEND _result "${_new}")
    endforeach()
    set(${list_var} "${_result}" PARENT_SCOPE)
endfunction()

# Headers are never part of a source list, so a patched header has to be asked
# for explicitly. It is generated into the patched tree, which
# ANGLE_INTERNAL_INCLUDE_DIRS puts in front of the vendored sources.
angle_portable_source("src/libANGLE/renderer/wgpu/wgpu_pipeline_state.h" _unused)
if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    angle_portable_source("src/common/SimpleMutex.h" _unused)
    angle_portable_source("src/libANGLE/renderer/wgpu/SurfaceWgpu.h" _unused)
endif()

function(angle_apply_defaults target)
    target_include_directories(${target} PUBLIC ${ANGLE_INTERNAL_INCLUDE_DIRS})
    target_compile_definitions(${target} PUBLIC ${ANGLE_INTERNAL_DEFINES})
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
        # ANGLE relies on standard library headers being pulled in transitively,
        # which neither libstdc++ (GCC) nor Emscripten's libc++ does. See
        # cmake/angle_gcc_compat.h. Only C++ sources get this; the compat header
        # is not valid C.
        target_compile_options(${target} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-include>"
            "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_LIST_DIR}/angle_gcc_compat.h>")
    endif()
    add_dependencies(${target} angle_generated_headers)
endfunction()

# Prefix relative source paths (as written in ANGLE's .gni files) with the
# ANGLE checkout root and store the result back into the given variable.
function(angle_abs_sources var)
    set(_result "")
    foreach(_file IN LISTS ${var})
        list(APPEND _result "${ANGLE_DIR}/${_file}")
    endforeach()
    set(${var} "${_result}" PARENT_SCOPE)
endfunction()

# Same, for a list passed by value (used for the small inline targets).
function(angle_abs_list out_var)
    set(_result "")
    foreach(_file ${ARGN})
        list(APPEND _result "${ANGLE_DIR}/${_file}")
    endforeach()
    set(${out_var} "${_result}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# angle_common
# ---------------------------------------------------------------------------
set(ANGLE_COMMON_SOURCES
    src/common/Float16ToFloat32.cpp
    src/common/MemoryBuffer.cpp
    src/common/PackedEGLEnums_autogen.cpp
    src/common/PackedEnums.cpp
    src/common/PackedGLEnums_autogen.cpp
    src/common/PoolAlloc.cpp
    src/common/SimpleMutex.cpp
    src/common/WorkerThread.cpp
    src/common/aligned_memory.cpp
    src/common/android_util.cpp
    src/common/angleutils.cpp
    src/common/base/anglebase/sha1.cc
    src/common/base/anglebase/trace_event/trace_categories.cc
    src/common/debug.cpp
    src/common/entry_points_enum_autogen.cpp
    src/common/event_tracer.cpp
    src/common/mathutil.cpp
    src/common/matrix_utils.cpp
    src/common/platform_helpers.cpp
    src/common/string_utils.cpp
    src/common/system_utils.cpp
    src/common/tls.cpp
    src/common/uniform_type_info_autogen.cpp
    src/common/utilities.cpp
    # Linux / POSIX
    src/common/backtrace_utils_noop.cpp
    src/common/system_utils_linux.cpp
    src/common/system_utils_posix.cpp
    src/common/linux/window_system.cpp
    # third party
    src/common/third_party/xxhash/xxhash.c)
if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    # Without -pthread Emscripten does not provide pthread_setname_np, which
    # ANGLE's Linux thread-naming code calls. See wasm/emscripten_stubs.cpp.
    list(APPEND ANGLE_COMMON_SOURCES
        "${ANGLE_DIR}/wasm/emscripten_stubs.cpp")
endif()
angle_abs_sources(ANGLE_COMMON_SOURCES)
angle_make_portable(ANGLE_COMMON_SOURCES)

add_library(angle_common STATIC ${ANGLE_COMMON_SOURCES})
angle_apply_defaults(angle_common)
target_include_directories(angle_common PUBLIC
    "${ANGLE_DIR}/src/common/third_party/xxhash")
target_link_libraries(angle_common PUBLIC ${CMAKE_DL_LIBS})
if(NOT GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    target_link_libraries(angle_common PUBLIC Threads::Threads)
else()
    # Emscripten's -pthread pulls in SharedArrayBuffer-backed threading, which
    # makes the module refuse to start unless the page is cross-origin isolated
    # (COOP/COEP). The wgpu backend's path through this code does not spawn
    # threads, so leave pthreads out of the wasm link.
endif()

add_library(angle_common_shader_state STATIC
    "${ANGLE_DIR}/src/common/CompiledShaderState.cpp")
angle_apply_defaults(angle_common_shader_state)
target_link_libraries(angle_common_shader_state PUBLIC angle_common)

# ---------------------------------------------------------------------------
# angle_preprocessor
# ---------------------------------------------------------------------------
angle_abs_list(_preprocessor_srcs
    src/compiler/preprocessor/DiagnosticsBase.cpp
    src/compiler/preprocessor/DirectiveHandlerBase.cpp
    src/compiler/preprocessor/DirectiveParser.cpp
    src/compiler/preprocessor/Input.cpp
    src/compiler/preprocessor/Lexer.cpp
    src/compiler/preprocessor/Macro.cpp
    src/compiler/preprocessor/MacroExpander.cpp
    src/compiler/preprocessor/Preprocessor.cpp
    src/compiler/preprocessor/Token.cpp
    src/compiler/preprocessor/preprocessor_lex_autogen.cpp
    src/compiler/preprocessor/preprocessor_tab_autogen.cpp)
add_library(angle_preprocessor STATIC ${_preprocessor_srcs})
angle_apply_defaults(angle_preprocessor)
target_link_libraries(angle_preprocessor PUBLIC angle_common)

# ---------------------------------------------------------------------------
# translator  (GLSL ES front-end + WGSL back-end)
# ---------------------------------------------------------------------------
set(ANGLE_TRANSLATOR_SOURCES
    src/compiler/translator/BaseTypes.cpp
    src/compiler/translator/BuiltInFunctionEmulator.cpp
    src/compiler/translator/CallDAG.cpp
    src/compiler/translator/CodeGen.cpp
    src/compiler/translator/CollectVariables.cpp
    src/compiler/translator/Compiler.cpp
    src/compiler/translator/ConstantUnion.cpp
    src/compiler/translator/Declarator.cpp
    src/compiler/translator/Diagnostics.cpp
    src/compiler/translator/DirectiveHandler.cpp
    src/compiler/translator/ExtensionBehavior.cpp
    src/compiler/translator/FlagStd140Structs.cpp
    src/compiler/translator/FunctionLookup.cpp
    src/compiler/translator/HashNames.cpp
    src/compiler/translator/ImmutableStringBuilder.cpp
    src/compiler/translator/InfoSink.cpp
    src/compiler/translator/Initialize.cpp
    src/compiler/translator/IntermNode.cpp
    src/compiler/translator/IntermRebuild.cpp
    src/compiler/translator/IsASTDepthBelowLimit.cpp
    src/compiler/translator/Name.cpp
    src/compiler/translator/Operator.cpp
    src/compiler/translator/OutputTree.cpp
    src/compiler/translator/ParseContext.cpp
    src/compiler/translator/PoolAlloc.cpp
    src/compiler/translator/QualifierTypes.cpp
    src/compiler/translator/ShaderLang.cpp
    src/compiler/translator/ShaderVars.cpp
    src/compiler/translator/SizeClipCullDistance.cpp
    src/compiler/translator/Symbol.cpp
    src/compiler/translator/SymbolTable.cpp
    src/compiler/translator/SymbolUniqueId.cpp
    src/compiler/translator/Types.cpp
    src/compiler/translator/ValidateAST.cpp
    src/compiler/translator/ValidateGlobalInitializer.cpp
    src/compiler/translator/ValidateVaryingLocations.cpp
    src/compiler/translator/VariablePacker.cpp
    src/compiler/translator/blocklayout.cpp
    src/compiler/translator/glslang_lex_autogen.cpp
    src/compiler/translator/glslang_tab_autogen.cpp
    src/compiler/translator/util.cpp
    # Built-in symbol tables (always compiled).
    src/compiler/translator/ImmutableString_autogen.cpp
    src/compiler/translator/SymbolTable_autogen.cpp
    # tree_ops (backend independent)
    src/compiler/translator/tree_ops/AddDefaultReturnStatements.cpp
    src/compiler/translator/tree_ops/ClampFragDepth.cpp
    src/compiler/translator/tree_ops/ClampIndirectIndices.cpp
    src/compiler/translator/tree_ops/ClampPointSize.cpp
    src/compiler/translator/tree_ops/DeclareAndInitBuiltinsForInstancedMultiview.cpp
    src/compiler/translator/tree_ops/DeclarePerVertexBlocks.cpp
    src/compiler/translator/tree_ops/DeferGlobalInitializers.cpp
    src/compiler/translator/tree_ops/EmulateGLFragColorBroadcast.cpp
    src/compiler/translator/tree_ops/EmulateMultiDrawShaderBuiltins.cpp
    src/compiler/translator/tree_ops/FoldExpressions.cpp
    src/compiler/translator/tree_ops/GatherDefaultUniforms.cpp
    src/compiler/translator/tree_ops/InitializeVariables.cpp
    src/compiler/translator/tree_ops/MonomorphizeUnsupportedFunctions.cpp
    src/compiler/translator/tree_ops/PreTransformTextureCubeGradDerivatives.cpp
    src/compiler/translator/tree_ops/PruneEmptyCases.cpp
    src/compiler/translator/tree_ops/PruneNoOps.cpp
    src/compiler/translator/tree_ops/RecordConstantPrecision.cpp
    src/compiler/translator/tree_ops/ReduceInterfaceBlocks.cpp
    src/compiler/translator/tree_ops/RemoveArrayLengthMethod.cpp
    src/compiler/translator/tree_ops/RemoveAtomicCounterBuiltins.cpp
    src/compiler/translator/tree_ops/RemoveDynamicIndexing.cpp
    src/compiler/translator/tree_ops/RemoveInactiveInterfaceVariables.cpp
    src/compiler/translator/tree_ops/RemoveInvariantDeclaration.cpp
    src/compiler/translator/tree_ops/RemoveUnreferencedVariables.cpp
    src/compiler/translator/tree_ops/RemoveUnusedFramebufferFetch.cpp
    src/compiler/translator/tree_ops/RewriteArrayOfArrayOfOpaqueUniforms.cpp
    src/compiler/translator/tree_ops/RewriteAtomicCounters.cpp
    src/compiler/translator/tree_ops/RewriteDfdy.cpp
    src/compiler/translator/tree_ops/RewritePixelLocalStorage.cpp
    src/compiler/translator/tree_ops/RewriteStructSamplers.cpp
    src/compiler/translator/tree_ops/RewriteTexelFetchOffset.cpp
    src/compiler/translator/tree_ops/ScalarizeVecAndMatConstructorArgs.cpp
    src/compiler/translator/tree_ops/SeparateDeclarations.cpp
    src/compiler/translator/tree_ops/SimplifyLoopConditions.cpp
    src/compiler/translator/tree_ops/SplitSequenceOperator.cpp
    src/compiler/translator/tree_ops/UseGeneratedNamesForAnonymousStructs.cpp
    # tree_util
    src/compiler/translator/tree_util/DriverUniform.cpp
    src/compiler/translator/tree_util/FindFunction.cpp
    src/compiler/translator/tree_util/FindMain.cpp
    src/compiler/translator/tree_util/FindPreciseNodes.cpp
    src/compiler/translator/tree_util/FindSymbolNode.cpp
    src/compiler/translator/tree_util/IntermNodePatternMatcher.cpp
    src/compiler/translator/tree_util/IntermNode_util.cpp
    src/compiler/translator/tree_util/IntermTraverse.cpp
    src/compiler/translator/tree_util/ReplaceArrayOfMatrixVarying.cpp
    src/compiler/translator/tree_util/ReplaceClipCullDistanceVariable.cpp
    src/compiler/translator/tree_util/ReplaceShadowingVariables.cpp
    src/compiler/translator/tree_util/ReplaceVariable.cpp
    src/compiler/translator/tree_util/RewriteSampleMaskVariable.cpp
    src/compiler/translator/tree_util/RunAtTheBeginningOfShader.cpp
    src/compiler/translator/tree_util/RunAtTheEndOfShader.cpp
    # WGSL back-end (angle_translator_lib_wgsl_sources)
    src/compiler/translator/tree_ops/wgsl/EmulateMutableFunctionParams.cpp
    src/compiler/translator/tree_ops/wgsl/PullExpressionsIntoFunctions.cpp
    src/compiler/translator/tree_ops/wgsl/RewriteMixedTypeMathExprs.cpp
    src/compiler/translator/tree_ops/wgsl/RewriteMultielementSwizzleAssignment.cpp
    src/compiler/translator/wgsl/OutputUniformBlocks.cpp
    src/compiler/translator/wgsl/RewritePipelineVariables.cpp
    src/compiler/translator/wgsl/TranslatorWGSL.cpp
    src/compiler/translator/wgsl/Utils.cpp
    src/compiler/translator/wgsl/WGSLProgramPrelude.cpp)
angle_abs_sources(ANGLE_TRANSLATOR_SOURCES)
angle_make_portable(ANGLE_TRANSLATOR_SOURCES)

add_library(angle_translator STATIC ${ANGLE_TRANSLATOR_SOURCES})
angle_apply_defaults(angle_translator)
target_compile_definitions(angle_translator PUBLIC ANGLE_ENABLE_WGPU)
target_link_libraries(angle_translator PUBLIC
    angle_common
    angle_common_shader_state
    angle_preprocessor
    angle_version_info)

add_library(angle_translator_headers INTERFACE)
target_include_directories(angle_translator_headers INTERFACE
    "${ANGLE_DIR}/include" "${ANGLE_DIR}/src" "${ANGLE_GEN_DIR}")

# ---------------------------------------------------------------------------
# angle_image_util
# ---------------------------------------------------------------------------
angle_abs_list(_image_util_srcs
    src/image_util/copyimage.cpp
    src/image_util/imageformats.cpp
    src/image_util/loadimage.cpp
    src/image_util/loadimage_astc.cpp
    src/image_util/loadimage_etc.cpp
    src/image_util/loadimage_paletted.cpp
    src/image_util/storeimage_paletted.cpp
    src/image_util/AstcDecompressorNoOp.cpp)
add_library(angle_image_util STATIC ${_image_util_srcs})
angle_apply_defaults(angle_image_util)
target_link_libraries(angle_image_util PUBLIC angle_common)

# ---------------------------------------------------------------------------
# angle_gpu_info_util
# ---------------------------------------------------------------------------
angle_abs_list(_gpu_info_util_srcs
    src/gpu_info_util/SystemInfo.cpp
    src/gpu_info_util/SystemInfo_linux.cpp)
add_library(angle_gpu_info_util STATIC ${_gpu_info_util_srcs})
angle_apply_defaults(angle_gpu_info_util)
target_link_libraries(angle_gpu_info_util PUBLIC angle_common)

# ---------------------------------------------------------------------------
# angle_version_info
# ---------------------------------------------------------------------------
angle_abs_list(_version_info_srcs src/common/angle_version_info.cpp)
add_library(angle_version_info STATIC ${_version_info_srcs})
angle_apply_defaults(angle_version_info)
target_link_libraries(angle_version_info PUBLIC angle_translator_headers)

# ---------------------------------------------------------------------------
# angle_gl_enum_utils
# ---------------------------------------------------------------------------
angle_abs_list(_gl_enum_utils_srcs
    src/common/gl_enum_utils.cpp
    src/common/gl_enum_utils_autogen.cpp)
add_library(angle_gl_enum_utils STATIC ${_gl_enum_utils_srcs})
angle_apply_defaults(angle_gl_enum_utils)
target_link_libraries(angle_gl_enum_utils PUBLIC angle_common)

# ---------------------------------------------------------------------------
# Frame capture (disabled -> mock implementations)
# ---------------------------------------------------------------------------
angle_abs_list(_capture_mock_srcs
    src/libANGLE/capture/FrameCapture_mock.cpp
    src/libANGLE/capture/serialize_mock.cpp)
add_library(angle_frame_capture_mock STATIC ${_capture_mock_srcs})
angle_apply_defaults(angle_frame_capture_mock)
target_compile_definitions(angle_frame_capture_mock PUBLIC ANGLE_CAPTURE_ENABLED=0)
target_link_libraries(angle_frame_capture_mock PUBLIC angle_common)

# ---------------------------------------------------------------------------
# zlib + Chromium's portable compression helpers.
# libANGLE always needs these for its shader-program blob cache (see
# MemoryProgramCache.cpp / BlobCache.cpp), independently of frame capture.
# ---------------------------------------------------------------------------
angle_abs_list(_zlib_srcs
    thirdparty/zlib/adler32.c
    thirdparty/zlib/compress.c
    thirdparty/zlib/crc32.c
    thirdparty/zlib/deflate.c
    thirdparty/zlib/infback.c
    thirdparty/zlib/inffast.c
    thirdparty/zlib/inflate.c
    thirdparty/zlib/inftrees.c
    thirdparty/zlib/trees.c
    thirdparty/zlib/uncompr.c
    thirdparty/zlib/zutil.c)
add_library(angle_zlib STATIC ${_zlib_srcs})
target_include_directories(angle_zlib PUBLIC "${ANGLE_DIR}/thirdparty/zlib")

angle_abs_list(_compression_utils_srcs
    thirdparty/zlib/google/compression_utils_portable.cc)
add_library(angle_compression_utils STATIC ${_compression_utils_srcs})
target_include_directories(angle_compression_utils PUBLIC
    "${ANGLE_DIR}/thirdparty/zlib/google")
target_link_libraries(angle_compression_utils PUBLIC angle_zlib)

# ---------------------------------------------------------------------------
# angle_wgpu_backend
# ---------------------------------------------------------------------------
set(ANGLE_WGPU_BACKEND_SOURCES
    src/libANGLE/renderer/wgpu/BufferWgpu.cpp
    src/libANGLE/renderer/wgpu/CompilerWgpu.cpp
    src/libANGLE/renderer/wgpu/ContextWgpu.cpp
    src/libANGLE/renderer/wgpu/DeviceWgpu.cpp
    src/libANGLE/renderer/wgpu/DisplayWgpu.cpp
    src/libANGLE/renderer/wgpu/FenceNVWgpu.cpp
    src/libANGLE/renderer/wgpu/FramebufferWgpu.cpp
    src/libANGLE/renderer/wgpu/ImageWgpu.cpp
    src/libANGLE/renderer/wgpu/ProgramExecutableWgpu.cpp
    src/libANGLE/renderer/wgpu/ProgramPipelineWgpu.cpp
    src/libANGLE/renderer/wgpu/ProgramWgpu.cpp
    src/libANGLE/renderer/wgpu/QueryWgpu.cpp
    src/libANGLE/renderer/wgpu/RenderTargetWgpu.cpp
    src/libANGLE/renderer/wgpu/RenderbufferWgpu.cpp
    src/libANGLE/renderer/wgpu/SamplerWgpu.cpp
    src/libANGLE/renderer/wgpu/ShaderWgpu.cpp
    src/libANGLE/renderer/wgpu/SurfaceWgpu.cpp
    src/libANGLE/renderer/wgpu/SyncWgpu.cpp
    src/libANGLE/renderer/wgpu/TextureWgpu.cpp
    src/libANGLE/renderer/wgpu/TransformFeedbackWgpu.cpp
    src/libANGLE/renderer/wgpu/UtilsWgpu.cpp
    src/libANGLE/renderer/wgpu/VertexArrayWgpu.cpp
    src/libANGLE/renderer/wgpu/wgpu_command_buffer.cpp
    src/libANGLE/renderer/wgpu/wgpu_format_table_autogen.cpp
    src/libANGLE/renderer/wgpu/wgpu_format_utils.cpp
    src/libANGLE/renderer/wgpu/wgpu_helpers.cpp
    src/libANGLE/renderer/wgpu/wgpu_pipeline_state.cpp
    src/libANGLE/renderer/wgpu/wgpu_proc_utils.cpp
    src/libANGLE/renderer/wgpu/wgpu_utils.cpp
    src/libANGLE/renderer/wgpu/wgpu_wgsl_util.cpp)
angle_abs_sources(ANGLE_WGPU_BACKEND_SOURCES)
if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    # The browser build takes its window surface from an HTML canvas, and the
    # DawnProcTable from wasm/wgpu_proc_table_emscripten.cpp (there is no Dawn).
    list(APPEND ANGLE_WGPU_BACKEND_SOURCES
        "${ANGLE_DIR}/wasm/WindowSurfaceWgpuEmscripten.cpp"
        "${ANGLE_DIR}/wasm/wgpu_proc_table_emscripten.cpp")
elseif(GLES_ON_WEBGPU_ENABLE_X11)
    list(APPEND ANGLE_WGPU_BACKEND_SOURCES
        "${ANGLE_DIR}/src/libANGLE/renderer/wgpu/linux/x11/WindowSurfaceWgpuX11.cpp")
endif()
angle_make_portable(ANGLE_WGPU_BACKEND_SOURCES)

add_library(angle_wgpu_backend STATIC ${ANGLE_WGPU_BACKEND_SOURCES})
angle_apply_defaults(angle_wgpu_backend)
target_compile_definitions(angle_wgpu_backend PUBLIC
    ANGLE_ENABLE_WGPU
    WGPU_SKIP_DECLARATIONS)
target_link_libraries(angle_wgpu_backend PUBLIC
    angle_common
    angle_image_util
    angle_translator
    gles-on-webgpu::dawn
    ${GLES_ON_WEBGPU_X11_LIBS})

# ---------------------------------------------------------------------------
# libANGLE (GLES/EGL front-end, WebGPU back-end only)
# ---------------------------------------------------------------------------
set(LIBANGLE_SOURCES
    src/libANGLE/AttributeMap.cpp
    src/libANGLE/BlobCache.cpp
    src/libANGLE/Buffer.cpp
    src/libANGLE/Caps.cpp
    src/libANGLE/Compiler.cpp
    src/libANGLE/Config.cpp
    src/libANGLE/Context.cpp
    src/libANGLE/ContextMutex.cpp
    src/libANGLE/Context_gles_1_0.cpp
    src/libANGLE/Debug.cpp
    src/libANGLE/Device.cpp
    src/libANGLE/Display.cpp
    src/libANGLE/EGLSync.cpp
    src/libANGLE/Error.cpp
    src/libANGLE/Fence.cpp
    src/libANGLE/Framebuffer.cpp
    src/libANGLE/FramebufferAttachment.cpp
    src/libANGLE/GLES1Renderer.cpp
    src/libANGLE/GLES1State.cpp
    src/libANGLE/GlobalMutex.cpp
    src/libANGLE/HandleAllocator.cpp
    src/libANGLE/Image.cpp
    src/libANGLE/ImageIndex.cpp
    src/libANGLE/IndexRangeCache.cpp
    src/libANGLE/LoggingAnnotator.cpp
    src/libANGLE/MemoryObject.cpp
    src/libANGLE/MemoryProgramCache.cpp
    src/libANGLE/MemoryShaderCache.cpp
    src/libANGLE/Observer.cpp
    src/libANGLE/PixelLocalStorage.cpp
    src/libANGLE/Platform.cpp
    src/libANGLE/Program.cpp
    src/libANGLE/ProgramExecutable.cpp
    src/libANGLE/ProgramLinkedResources.cpp
    src/libANGLE/ProgramPipeline.cpp
    src/libANGLE/Query.cpp
    src/libANGLE/Renderbuffer.cpp
    src/libANGLE/ResourceManager.cpp
    src/libANGLE/Sampler.cpp
    src/libANGLE/Semaphore.cpp
    src/libANGLE/Shader.cpp
    src/libANGLE/ShareGroup.cpp
    src/libANGLE/State.cpp
    src/libANGLE/Stream.cpp
    src/libANGLE/Surface.cpp
    src/libANGLE/Texture.cpp
    src/libANGLE/Thread.cpp
    src/libANGLE/TransformFeedback.cpp
    src/libANGLE/Uniform.cpp
    src/libANGLE/VaryingPacking.cpp
    src/libANGLE/VertexArray.cpp
    src/libANGLE/VertexAttribute.cpp
    src/libANGLE/angletypes.cpp
    src/libANGLE/es3_copy_conversion_table_autogen.cpp
    src/libANGLE/format_map_autogen.cpp
    src/libANGLE/formatutils.cpp
    src/libANGLE/gles_extensions_autogen.cpp
    src/libANGLE/queryconversions.cpp
    src/libANGLE/queryutils.cpp
    src/libANGLE/validationEGL.cpp
    src/libANGLE/validationES.cpp
    src/libANGLE/validationES1.cpp
    src/libANGLE/validationES2.cpp
    src/libANGLE/validationES3.cpp
    src/libANGLE/validationES31.cpp
    src/libANGLE/validationES32.cpp
    src/libANGLE/validationESEXT.cpp
    # renderer/ (backend independent)
    src/libANGLE/renderer/BufferImpl.cpp
    src/libANGLE/renderer/ContextImpl.cpp
    src/libANGLE/renderer/DeviceImpl.cpp
    src/libANGLE/renderer/DisplayImpl.cpp
    src/libANGLE/renderer/EGLReusableSync.cpp
    src/libANGLE/renderer/EGLSyncImpl.cpp
    src/libANGLE/renderer/Format_table_autogen.cpp
    src/libANGLE/renderer/FramebufferImpl.cpp
    src/libANGLE/renderer/ImageImpl.cpp
    src/libANGLE/renderer/ProgramImpl.cpp
    src/libANGLE/renderer/ProgramPipelineImpl.cpp
    src/libANGLE/renderer/QueryImpl.cpp
    src/libANGLE/renderer/RenderbufferImpl.cpp
    src/libANGLE/renderer/ShaderImpl.cpp
    src/libANGLE/renderer/SurfaceImpl.cpp
    src/libANGLE/renderer/TextureImpl.cpp
    src/libANGLE/renderer/TransformFeedbackImpl.cpp
    src/libANGLE/renderer/VertexArrayImpl.cpp
    src/libANGLE/renderer/driver_utils.cpp
    src/libANGLE/renderer/load_functions_table_autogen.cpp
    src/libANGLE/renderer/renderer_utils.cpp)
angle_abs_sources(LIBANGLE_SOURCES)
angle_make_portable(LIBANGLE_SOURCES)

add_library(libANGLE STATIC ${LIBANGLE_SOURCES})
angle_apply_defaults(libANGLE)
target_compile_definitions(libANGLE PUBLIC
    LIBANGLE_IMPLEMENTATION
    ANGLE_ENABLE_WGPU
    ANGLE_ENABLE_EXPLICIT_CONTEXT)
target_link_libraries(libANGLE PUBLIC
    angle_common
    angle_common_shader_state
    angle_gpu_info_util
    angle_image_util
    angle_version_info
    angle_gl_enum_utils
    angle_translator
    angle_translator_headers
    angle_frame_capture_mock
    angle_compression_utils
    angle_wgpu_backend)

# ---------------------------------------------------------------------------
# GLESv2 / EGL entry points
# ---------------------------------------------------------------------------
set(LIBGLESV2_ENTRY_POINT_SOURCES
    src/libGLESv2/egl_ext_stubs.cpp
    src/libGLESv2/egl_stubs.cpp
    src/libGLESv2/egl_stubs_getprocaddress_autogen.cpp
    src/libGLESv2/entry_points_egl_autogen.cpp
    src/libGLESv2/entry_points_egl_ext_autogen.cpp
    src/libGLESv2/entry_points_gles_1_0_autogen.cpp
    src/libGLESv2/entry_points_gles_2_0_autogen.cpp
    src/libGLESv2/entry_points_gles_3_0_autogen.cpp
    src/libGLESv2/entry_points_gles_3_1_autogen.cpp
    src/libGLESv2/entry_points_gles_3_2_autogen.cpp
    src/libGLESv2/entry_points_gles_ext_autogen.cpp
    src/libGLESv2/entry_points_gles_ext_explicit_context_autogen.cpp
    src/libGLESv2/global_state.cpp
    src/libGLESv2/libGLESv2_autogen.cpp
    src/libEGL/libEGL_autogen.cpp)
angle_abs_sources(LIBGLESV2_ENTRY_POINT_SOURCES)
angle_make_portable(LIBGLESV2_ENTRY_POINT_SOURCES)

add_library(GLESv2_EGL STATIC ${LIBGLESV2_ENTRY_POINT_SOURCES})
angle_apply_defaults(GLESv2_EGL)
target_compile_definitions(GLESv2_EGL PUBLIC
    LIBGLESV2_IMPLEMENTATION
    ANGLE_ENABLE_WGPU
    ANGLE_ENABLE_EXPLICIT_CONTEXT
    GL_GLES_PROTOTYPES=1
    EGL_EGL_PROTOTYPES=1
    GL_GLEXT_PROTOTYPES
    EGL_EGLEXT_PROTOTYPES)
target_link_libraries(GLESv2_EGL PUBLIC libANGLE)

# Convenience aliases matching the ANGLE library names.
add_library(libGLESv2 ALIAS GLESv2_EGL)
add_library(libEGL ALIAS GLESv2_EGL)

# Aggregate target: link this to get the whole GLES-on-WebGPU stack.
#
# ANGLE's static libraries reference each other in both directions (the wgpu
# backend implements interfaces declared in libANGLE, while libANGLE calls into
# the backend), which a plain ordered link line cannot resolve. Using
# LINK_GROUP/RESCAN makes the linker re-scan the archives until all symbols are
# resolved.
set(GLES_ON_WEBGPU_STATIC_LIBS
    GLESv2_EGL
    libANGLE
    angle_wgpu_backend
    angle_translator
    angle_preprocessor
    angle_common
    angle_common_shader_state
    angle_image_util
    angle_gpu_info_util
    angle_version_info
    angle_gl_enum_utils
    angle_frame_capture_mock
    angle_compression_utils
    angle_zlib)

add_library(gles-on-webgpu INTERFACE)
if(GLES_ON_WEBGPU_PLATFORM STREQUAL "wasm")
    # wasm-ld does not implement $<LINK_GROUP:RESCAN,...>; listing the archives
    # twice resolves the same circular dependencies between them.
    set(GLES_ON_WEBGPU_AGGREGATE_LIBS
        ${GLES_ON_WEBGPU_STATIC_LIBS}
        ${GLES_ON_WEBGPU_STATIC_LIBS})
    set(GLES_ON_WEBGPU_AGGREGATE_THREADS "")
else()
    set(GLES_ON_WEBGPU_AGGREGATE_LIBS
        "$<LINK_GROUP:RESCAN,${GLES_ON_WEBGPU_STATIC_LIBS}>")
    set(GLES_ON_WEBGPU_AGGREGATE_THREADS Threads::Threads)
endif()

target_link_libraries(gles-on-webgpu INTERFACE
    ${GLES_ON_WEBGPU_AGGREGATE_LIBS}
    gles-on-webgpu::dawn
    ${GLES_ON_WEBGPU_X11_LIBS}
    ${GLES_ON_WEBGPU_AGGREGATE_THREADS}
    ${CMAKE_DL_LIBS})
