// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Tests ANGLE's GLSL ES -> WGSL translation path (the same path used by the
// WebGPU backend at runtime, CompilerWgpu::getTranslatorOutputType() returns
// SH_WGSL_OUTPUT).
//
// It compiles a small vertex + fragment shader pair and checks that plausible
// WGSL was produced.

#include "GLSLANG/ShaderLang.h"
#include "angle_gl.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace
{

bool gFailed = false;

void Expect(bool condition, const char *message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        gFailed = true;
    }
}

bool Translate(sh::GLenum type,
               ShShaderSpec spec,
               const char *source,
               std::string *wgslOut,
               std::string *logOut)
{
    ShBuiltInResources resources;
    sh::InitBuiltInResources(&resources);

    ShHandle compiler = sh::ConstructCompiler(type, spec, SH_WGSL_OUTPUT, &resources);
    if (compiler == 0)
    {
        std::fprintf(stderr, "FAIL: ConstructCompiler returned null\n");
        return false;
    }

    ShCompileOptions options = {};
    options.objectCode       = true;

    const char *strings[1] = {source};
    bool compiled          = sh::Compile(compiler, strings, 1, options);

    if (logOut != nullptr)
    {
        *logOut = sh::GetInfoLog(compiler);
    }
    if (compiled && wgslOut != nullptr)
    {
        *wgslOut = sh::GetObjectCode(compiler);
    }

    sh::Destruct(compiler);
    return compiled;
}

}  // namespace

int main()
{
    const char kVertexShader[] = R"(#version 300 es
in vec2 aPosition;
out vec2 vPosition;
void main()
{
    vPosition = aPosition;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

    const char kFragmentShader[] = R"(#version 300 es
precision mediump float;
in vec2 vPosition;
out vec4 fragColor;
void main()
{
    fragColor = vec4(vPosition, 0.5, 1.0);
}
)";

    sh::Initialize();

    std::string vertexWgsl;
    std::string vertexLog;
    bool vertexOk = Translate(GL_VERTEX_SHADER, SH_GLES3_SPEC, kVertexShader, &vertexWgsl,
                              &vertexLog);
    if (!vertexOk)
    {
        std::fprintf(stderr, "Vertex shader failed to translate:\n%s\n", vertexLog.c_str());
    }
    Expect(vertexOk, "GLES3 vertex shader translates to WGSL");

    std::string fragmentWgsl;
    std::string fragmentLog;
    bool fragmentOk = Translate(GL_FRAGMENT_SHADER, SH_GLES3_SPEC, kFragmentShader, &fragmentWgsl,
                                &fragmentLog);
    if (!fragmentOk)
    {
        std::fprintf(stderr, "Fragment shader failed to translate:\n%s\n", fragmentLog.c_str());
    }
    Expect(fragmentOk, "GLES3 fragment shader translates to WGSL");

    if (vertexOk)
    {
        std::printf("---- vertex WGSL ----\n%s\n", vertexWgsl.c_str());
        // The WGSL writer emits an entry point annotated with the stage.
        Expect(vertexWgsl.find("@vertex") != std::string::npos, "WGSL marks the vertex stage");
        Expect(vertexWgsl.find("fn ") != std::string::npos, "WGSL contains a function");
    }
    if (fragmentOk)
    {
        std::printf("---- fragment WGSL ----\n%s\n", fragmentWgsl.c_str());
        Expect(fragmentWgsl.find("@fragment") != std::string::npos,
               "WGSL marks the fragment stage");
        Expect(fragmentWgsl.find("fn ") != std::string::npos, "WGSL contains a function");
    }

    sh::Finalize();

    if (gFailed)
    {
        std::fprintf(stderr, "wgsl_translation_test: FAILED\n");
        return 1;
    }
    std::printf("wgsl_translation_test: PASSED\n");
    return 0;
}
