// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// An offscreen deferred renderer, shaped like the pipeline osgVerse's
// setupStandardPipeline() builds, so the deferred-path features of this backend
// can be exercised without a window, a browser or a GPU compositor:
//
//   shadow cast  - depth-only render pass (no colour attachment), 512x512 shadow
//                  map.  Exercises P0-4.
//   G-Buffer     - one render pass writing four differently-formatted colour
//                  attachments (RGBA16F, RGBA8, RGBA8, RGBA16F) plus a depth
//                  *texture*.  Exercises P0-2 and P0-3.
//   lighting     - a second pass that samples the depth texture through a plain
//                  sampler2D (to rebuild view-space positions), the four G-Buffer
//                  textures and the shadow map.  Exercises P0-1.
//
// It renders into an EGL pbuffer, reads the result back with glReadPixels and
// writes a PPM, then prints a checksum and the centre pixel so a script can
// assert on it.  Run with --help for the options.
//
//   ./gles-on-webgpu-deferred --frames 30 --out frame.ppm

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

// ------------------------------------------------------------------ options ---

struct Options
{
    int width  = 640;
    int height = 360;
    int frames = 3;
    int shadowMapSize = 512;
    int debugView     = 0;
    std::string outPath = "deferred_frame.ppm";
    bool animate = true;
};

const char kUsage[] =
    "usage: gles-on-webgpu-deferred [options]\n"
    "  --width N         framebuffer width (default 640)\n"
    "  --height N        framebuffer height (default 360)\n"
    "  --frames N        frames to render before reading back (default 3)\n"
    "  --shadow-size N   shadow map edge length (default 512)\n"
    "  --view NAME       lit (default), albedo, normal, depth, shadow or visibility\n"
    "  --out PATH        PPM file to write (default deferred_frame.ppm)\n"
    "  --still           do not animate the scene between frames\n"
    "  --help            print this text\n";

bool ParseViewName(const char *name, int *viewOut)
{
    const char *kNames[] = {"lit", "albedo", "normal", "depth", "shadow", "visibility"};
    for (int i = 0; i < 6; ++i)
    {
        if (std::strcmp(name, kNames[i]) == 0)
        {
            *viewOut = i;
            return true;
        }
    }
    return false;
}

bool ParseArgs(int argc, char **argv, Options *options)
{
    for (int i = 1; i < argc; ++i)
    {
        const char *arg = argv[i];
        if (std::strcmp(arg, "--help") == 0)
        {
            std::printf("%s", kUsage);
            return false;
        }
        else if (std::strcmp(arg, "--still") == 0)
        {
            options->animate = false;
            continue;
        }

        if (i + 1 >= argc)
        {
            std::fprintf(stderr, "option %s needs a value\n%s", arg, kUsage);
            return false;
        }

        if (std::strcmp(arg, "--width") == 0)
        {
            options->width = std::atoi(argv[++i]);
        }
        else if (std::strcmp(arg, "--height") == 0)
        {
            options->height = std::atoi(argv[++i]);
        }
        else if (std::strcmp(arg, "--frames") == 0)
        {
            options->frames = std::atoi(argv[++i]);
        }
        else if (std::strcmp(arg, "--shadow-size") == 0)
        {
            options->shadowMapSize = std::atoi(argv[++i]);
        }
        else if (std::strcmp(arg, "--view") == 0)
        {
            if (!ParseViewName(argv[++i], &options->debugView))
            {
                std::fprintf(stderr, "unknown view: %s\n%s", argv[i], kUsage);
                return false;
            }
        }
        else if (std::strcmp(arg, "--out") == 0)
        {
            options->outPath = argv[++i];
        }
        else
        {
            std::fprintf(stderr, "unknown option: %s\n%s", arg, kUsage);
            return false;
        }
    }
    return true;
}

// --------------------------------------------------------------------- math ---
// Column-major 4x4 matrices, the layout glUniformMatrix4fv expects.

struct Mat4
{
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

Mat4 Multiply(const Mat4 &a, const Mat4 &b)
{
    Mat4 result{};
    for (int column = 0; column < 4; ++column)
    {
        for (int row = 0; row < 4; ++row)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                sum += a.m[k * 4 + row] * b.m[column * 4 + k];
            }
            result.m[column * 4 + row] = sum;
        }
    }
    return result;
}

Mat4 Perspective(float fovYRadians, float aspect, float zNear, float zFar)
{
    Mat4 result{};
    const float f = 1.0f / std::tan(fovYRadians * 0.5f);
    result.m[0]   = f / aspect;
    result.m[5]   = f;
    result.m[10]  = (zFar + zNear) / (zNear - zFar);
    result.m[11]  = -1.0f;
    result.m[14]  = (2.0f * zFar * zNear) / (zNear - zFar);
    result.m[15]  = 0.0f;
    return result;
}

// Right-handed look-at, matching GL's clip space.
Mat4 LookAt(const float eye[3], const float center[3], const float up[3])
{
    float f[3] = {center[0] - eye[0], center[1] - eye[1], center[2] - eye[2]};
    float fLen = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (float &value : f)
    {
        value /= fLen;
    }
    float s[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2],
                  f[0] * up[1] - f[1] * up[0]};
    float sLen = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    for (float &value : s)
    {
        value /= sLen;
    }
    const float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2],
                        s[0] * f[1] - s[1] * f[0]};

    Mat4 result{};
    result.m[0]  = s[0];
    result.m[4]  = s[1];
    result.m[8]  = s[2];
    result.m[1]  = u[0];
    result.m[5]  = u[1];
    result.m[9]  = u[2];
    result.m[2]  = -f[0];
    result.m[6]  = -f[1];
    result.m[10] = -f[2];
    result.m[12] = -(s[0] * eye[0] + s[1] * eye[1] + s[2] * eye[2]);
    result.m[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]);
    result.m[14] = f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2];
    result.m[15] = 1.0f;
    return result;
}

// Model matrix: rotate around Y by angle, then translate.
Mat4 ModelMatrix(float angle, const float translation[3])
{
    Mat4 result{};
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    result.m[0]   = c;
    result.m[2]   = -s;
    result.m[8]   = s;
    result.m[10]  = c;
    result.m[12]  = translation[0];
    result.m[13]  = translation[1];
    result.m[14]  = translation[2];
    return result;
}

// Inverse of a general 4x4 matrix (used to unproject the depth buffer).
Mat4 Invert(const Mat4 &a)
{
    const float *m = a.m;
    float inv[16];

    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] +
             m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] -
             m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
             m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] -
              m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] -
             m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
             m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
             m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
              m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] +
             m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
             m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
              m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
              m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
             m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
             m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] -
              m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] +
              m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float determinant = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    Mat4 result{};
    if (std::fabs(determinant) < 1e-12f)
    {
        return result;
    }
    const float invDeterminant = 1.0f / determinant;
    for (int i = 0; i < 16; ++i)
    {
        result.m[i] = inv[i] * invDeterminant;
    }
    return result;
}

// ------------------------------------------------------------------ shaders ---

const char kGeometryVertexShader[] = R"(#version 300 es
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;

// Matches osgVerse's GBufferMatrices[] usage: a single array uniform, uploaded
// with one glUniformMatrix4fv(..., count = 2) call.
uniform mat4 uGBufferMatrices[2];   // [0] model, [1] view-projection
uniform mat4 uLightViewProj;

out vec3 vWorldPos;
out vec3 vNormal;

void main()
{
    vec4 world  = uGBufferMatrices[0] * vec4(aPosition, 1.0);
    vWorldPos   = world.xyz;
    vNormal     = mat3(uGBufferMatrices[0]) * aNormal;
    gl_Position = uGBufferMatrices[1] * world;
}
)";

const char kGeometryFragmentShader[] = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vNormal;

uniform vec3 uAlbedo;

layout(location = 0) out vec4 gNormal;
layout(location = 1) out vec4 gAlbedo;
layout(location = 2) out vec4 gSpecular;
layout(location = 3) out vec4 gEmission;

void main()
{
    vec3 n  = normalize(vNormal);
    gNormal = vec4(n, 1.0);
    gAlbedo = vec4(uAlbedo, 1.0);
    // r = specular level, g = shininess in [0, 1] (an RGBA8 attachment cannot store the raw
    // exponent, so the lighting pass maps it into a shininess range).
    gSpecular = vec4(0.6, 0.35, 0.0, 1.0);
    gEmission = vec4(0.02, 0.015, 0.03, 1.0);
}
)";

// Shadow cast: depth only, no colour output at all.
const char kShadowVertexShader[] = R"(#version 300 es
layout(location = 0) in vec3 aPosition;

uniform mat4 uModel;
uniform mat4 uLightViewProj;

void main()
{
    gl_Position = uLightViewProj * (uModel * vec4(aPosition, 1.0));
}
)";

const char kShadowFragmentShader[] = R"(#version 300 es
precision highp float;
void main()
{
}
)";

const char kLightingVertexShader[] = R"(#version 300 es
void main()
{
    // Full-screen triangle from gl_VertexID, no vertex buffer needed.
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char kLightingFragmentShader[] = R"(#version 300 es
precision highp float;

uniform sampler2D uDepth;      // depth *texture* sampled as a regular sampler2D
uniform sampler2D uNormal;
uniform sampler2D uAlbedo;
uniform sampler2D uSpecular;
uniform sampler2D uEmission;
uniform sampler2D uShadowMap;

uniform mat4 uInvViewProj;
uniform mat4 uLightViewProj;
uniform vec3 uCameraPos;
uniform vec3 uLightDir;   // direction the light travels
uniform vec2 uInvSize;
uniform int uDebugView;  // 0 = lit, 1 = albedo, 2 = normal, 3 = depth, 4 = shadow map

out vec4 fragColor;

void main()
{
    vec2 uv    = gl_FragCoord.xy * uInvSize;

    // Rebuild the world-space position from the depth texture.
    float depth = texture(uDepth, uv).r;
    vec4 clip   = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 world  = uInvViewProj * clip;
    world /= world.w;

    vec3 n = texture(uNormal, uv).xyz;
    if (dot(n, n) < 0.25)
    {
        // Nothing was written into the G-Buffer here: background.
        fragColor = vec4(0.05, 0.06, 0.09, 1.0);
        return;
    }
    n = normalize(n);

    // Debug views, handy when a pipeline stage misbehaves.
    if (uDebugView == 1)
    {
        fragColor = vec4(texture(uAlbedo, uv).rgb, 1.0);
        return;
    }
    if (uDebugView == 2)
    {
        fragColor = vec4(n * 0.5 + 0.5, 1.0);
        return;
    }
    if (uDebugView == 3)
    {
        fragColor = vec4(vec3(depth), 1.0);
        return;
    }

    // Shadow lookup with a depth bias.
    vec4 lightClip = uLightViewProj * vec4(world.xyz, 1.0);
    vec3 lightNdc  = lightClip.xyz / lightClip.w;
    vec2 shadowUv  = lightNdc.xy * 0.5 + 0.5;
    float visibility = 1.0;
    if (all(greaterThan(shadowUv, vec2(0.001))) && all(lessThan(shadowUv, vec2(0.999))))
    {
        float mapDepth = texture(uShadowMap, shadowUv).r;
        float current  = lightNdc.z * 0.5 + 0.5;
        visibility     = (current - 0.0025 > mapDepth) ? 0.3 : 1.0;
    }
    if (uDebugView == 4)
    {
        fragColor = vec4(vec3(texture(uShadowMap, shadowUv).r), 1.0);
        return;
    }
    if (uDebugView == 5)
    {
        fragColor = vec4(vec3(visibility), 1.0);
        return;
    }

    vec3 albedo   = texture(uAlbedo, uv).rgb;
    vec4 spec     = texture(uSpecular, uv);
    vec3 emission = texture(uEmission, uv).rgb;

    vec3 L = normalize(-uLightDir);
    vec3 V = normalize(uCameraPos - world.xyz);
    vec3 H = normalize(L + V);

    float ndl       = max(dot(n, L), 0.0);
    float shininess = mix(4.0, 128.0, spec.g);
    float specular  = pow(max(dot(n, H), 0.0), shininess) * spec.r;

    vec3 color = albedo * (0.12 + ndl * visibility) + vec3(specular * visibility) + emission;

    // A cheap depth-based edge term so depth reconstruction errors are visible.
    float depthStep = abs(texture(uDepth, uv + vec2(uInvSize.x, 0.0)).r - depth);
    color *= 1.0 - clamp(depthStep * 40.0, 0.0, 0.35);

    fragColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
)";

// ------------------------------------------------------------------- helpers ---

void Fail(const char *message)
{
    std::fprintf(stderr, "error: %s (GL error 0x%04x)\n", message, glGetError());
    std::exit(EXIT_FAILURE);
}

GLuint CompileShader(GLenum type, const char *source, const char *name)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE)
    {
        char log[4096] = {};
        glGetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "%s shader compile failed:\n%s\n", name, log);
        std::exit(EXIT_FAILURE);
    }
    return shader;
}

GLuint BuildProgram(const char *vertexSource,
                    const char *fragmentSource,
                    const char *name)
{
    GLuint vertexShader   = CompileShader(GL_VERTEX_SHADER, vertexSource, name);
    GLuint fragmentShader = CompileShader(GL_FRAGMENT_SHADER, fragmentSource, name);

    GLuint program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        char log[4096] = {};
        glGetProgramInfoLog(program, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "%s program link failed:\n%s\n", name, log);
        std::exit(EXIT_FAILURE);
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    return program;
}

GLint Uniform(GLuint program, const char *name)
{
    const GLint location = glGetUniformLocation(program, name);
    if (location < 0)
    {
        std::fprintf(stderr, "warning: uniform '%s' is not active\n", name);
    }
    return location;
}

// One unit cube, positions and normals, 36 indices.
void CreateCube(GLuint *vertexArrayOut, GLuint *vertexBufferOut, GLuint *indexBufferOut)
{
    const GLfloat faceVertices[6][4][6] = {
        // +X
        {{1, -1, -1, 1, 0, 0}, {1, -1, 1, 1, 0, 0}, {1, 1, 1, 1, 0, 0}, {1, 1, -1, 1, 0, 0}},
        // -X
        {{-1, -1, 1, -1, 0, 0}, {-1, -1, -1, -1, 0, 0}, {-1, 1, -1, -1, 0, 0}, {-1, 1, 1, -1, 0, 0}},
        // +Y
        {{-1, 1, -1, 0, 1, 0}, {1, 1, -1, 0, 1, 0}, {1, 1, 1, 0, 1, 0}, {-1, 1, 1, 0, 1, 0}},
        // -Y
        {{-1, -1, 1, 0, -1, 0}, {1, -1, 1, 0, -1, 0}, {1, -1, -1, 0, -1, 0}, {-1, -1, -1, 0, -1, 0}},
        // +Z
        {{-1, -1, 1, 0, 0, 1}, {1, -1, 1, 0, 0, 1}, {1, 1, 1, 0, 0, 1}, {-1, 1, 1, 0, 0, 1}},
        // -Z
        {{1, -1, -1, 0, 0, -1}, {-1, -1, -1, 0, 0, -1}, {-1, 1, -1, 0, 0, -1}, {1, 1, -1, 0, 0, -1}},
    };

    GLfloat vertices[6 * 4 * 6];
    GLushort indices[6 * 6];
    std::memcpy(vertices, faceVertices, sizeof(vertices));
    for (int face = 0; face < 6; ++face)
    {
        const GLushort base = static_cast<GLushort>(face * 4);
        GLushort *out       = &indices[face * 6];
        out[0]              = base;
        out[1]              = base + 1;
        out[2]              = base + 2;
        out[3]              = base;
        out[4]              = base + 2;
        out[5]              = base + 3;
    }

    glGenBuffers(1, vertexBufferOut);
    glBindBuffer(GL_ARRAY_BUFFER, *vertexBufferOut);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    glGenBuffers(1, indexBufferOut);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, *indexBufferOut);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

    glGenVertexArrays(1, vertexArrayOut);
    glBindVertexArray(*vertexArrayOut);
    glBindBuffer(GL_ARRAY_BUFFER, *vertexBufferOut);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, *indexBufferOut);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                          reinterpret_cast<const void *>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                          reinterpret_cast<const void *>(3 * sizeof(GLfloat)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// Render targets of the deferred pipeline.
struct Target
{
    GLuint framebuffer   = 0;
    GLuint depthTexture  = 0;
    GLuint colors[4]     = {0, 0, 0, 0};
    GLsizei width        = 0;
    GLsizei height       = 0;
};

const GLenum kGBufferFormats[4] = {GL_RGBA16F, GL_RGBA8, GL_RGBA8, GL_RGBA16F};

Target CreateGBuffer(int width, int height)
{
    Target target;
    target.width  = width;
    target.height = height;

    for (int i = 0; i < 4; ++i)
    {
        glGenTextures(1, &target.colors[i]);
        glBindTexture(GL_TEXTURE_2D, target.colors[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, kGBufferFormats[i], width, height);
        // Single level: a mipmapped min filter would make the texture incomplete.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    glGenTextures(1, &target.depthTexture);
    glBindTexture(GL_TEXTURE_2D, target.depthTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &target.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    for (int i = 0; i < 4; ++i)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D,
                               target.colors[i], 0);
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D,
                           target.depthTexture, 0);

    const GLenum drawBuffers[4] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2,
        GL_COLOR_ATTACHMENT3,
    };
    glDrawBuffers(4, drawBuffers);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        std::fprintf(stderr, "G-Buffer framebuffer incomplete: 0x%04x\n", status);
        std::exit(EXIT_FAILURE);
    }
    return target;
}

// Depth-only shadow map: no colour attachment at all.
Target CreateShadowMap(int size)
{
    Target target;
    target.width  = size;
    target.height = size;

    glGenTextures(1, &target.depthTexture);
    glBindTexture(GL_TEXTURE_2D, target.depthTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT32F, size, size);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &target.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, target.depthTexture, 0);
    // No colour attachment: the draw buffers must be GL_NONE for completeness.
    glDrawBuffers(1, (const GLenum[]){GL_NONE});

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        std::fprintf(stderr, "shadow map framebuffer incomplete: 0x%04x\n", status);
        std::exit(EXIT_FAILURE);
    }
    return target;
}

// Writes an 8-bit RGB PPM; the framebuffer is read bottom-up, so rows are flipped.
bool WritePpm(const std::string &path, int width, int height, const std::vector<unsigned char> &rgba)
{
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr)
    {
        std::perror("fopen");
        return false;
    }
    std::fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int y = height - 1; y >= 0; --y)
    {
        for (int x = 0; x < width; ++x)
        {
            const unsigned char *pixel = &rgba[(y * width + x) * 4];
            std::fwrite(pixel, 1, 3, file);
        }
    }
    std::fclose(file);
    return true;
}

}  // namespace

int main(int argc, char **argv)
{
    Options options;
    if (!ParseArgs(argc, argv, &options))
    {
        return EXIT_SUCCESS;
    }

    // ------------------------------------------------------------------ EGL ---
    const EGLint displayAttribs[] = {
        EGL_PLATFORM_ANGLE_TYPE_ANGLE,
        EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE,
        EGL_NONE,
    };
    EGLDisplay display = eglGetPlatformDisplayEXT(EGL_PLATFORM_ANGLE_ANGLE, EGL_DEFAULT_DISPLAY,
                                                  displayAttribs);
    if (display == EGL_NO_DISPLAY)
    {
        std::fprintf(stderr, "eglGetPlatformDisplayEXT(WebGPU) failed\n");
        return EXIT_FAILURE;
    }
    if (eglInitialize(display, nullptr, nullptr) != EGL_TRUE)
    {
        std::fprintf(stderr, "eglInitialize failed (EGL error 0x%04x)\n", eglGetError());
        return EXIT_FAILURE;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_NONE,
    };
    EGLConfig config  = nullptr;
    EGLint numConfigs = 0;
    if (eglChooseConfig(display, configAttribs, &config, 1, &numConfigs) != EGL_TRUE ||
        numConfigs < 1)
    {
        std::fprintf(stderr, "eglChooseConfig failed\n");
        return EXIT_FAILURE;
    }

    const EGLint pbufferAttribs[] = {EGL_WIDTH, options.width, EGL_HEIGHT, options.height, EGL_NONE};
    EGLSurface surface = eglCreatePbufferSurface(display, config, pbufferAttribs);
    if (surface == EGL_NO_SURFACE)
    {
        std::fprintf(stderr, "eglCreatePbufferSurface failed (EGL error 0x%04x)\n", eglGetError());
        return EXIT_FAILURE;
    }

    const EGLint contextAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT)
    {
        std::fprintf(stderr, "eglCreateContext failed\n");
        return EXIT_FAILURE;
    }
    if (eglMakeCurrent(display, surface, surface, context) != EGL_TRUE)
    {
        std::fprintf(stderr, "eglMakeCurrent failed\n");
        return EXIT_FAILURE;
    }

    std::printf("GL_VERSION : %s\n", glGetString(GL_VERSION));
    std::printf("GL_RENDERER: %s\n", glGetString(GL_RENDERER));

    const char *extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    if (extensions != nullptr && std::strstr(extensions, "GL_EXT_color_buffer_float") == nullptr)
    {
        std::fprintf(stderr, "GL_EXT_color_buffer_float is missing; RGBA16F G-Buffer "
                             "attachments will not be renderable\n");
        return EXIT_FAILURE;
    }

    // -------------------------------------------------------------- resources ---
    GLuint geometryProgram = BuildProgram(kGeometryVertexShader, kGeometryFragmentShader, "geometry");
    GLuint shadowProgram   = BuildProgram(kShadowVertexShader, kShadowFragmentShader, "shadow");
    GLuint lightingProgram = BuildProgram(kLightingVertexShader, kLightingFragmentShader, "lighting");

    GLuint cubeVao = 0;
    GLuint cubeVbo = 0;
    GLuint cubeIbo = 0;
    CreateCube(&cubeVao, &cubeVbo, &cubeIbo);

    Target gbuffer   = CreateGBuffer(options.width, options.height);
    Target shadowMap = CreateShadowMap(options.shadowMapSize);

    // Full-screen triangle for the lighting pass; the shader derives it from gl_VertexID.
    GLuint fullscreenVao = 0;
    glGenVertexArrays(1, &fullscreenVao);

    // ------------------------------------------------------------------- scene ---
    const float cameraEye[3]    = {0.0f, 0.6f, 4.4f};
    const float cameraCenter[3] = {0.0f, 0.0f, 0.0f};
    const float cameraUp[3]     = {0.0f, 1.0f, 0.0f};
    const float lightEye[3]     = {-2.5f, 4.0f, 2.0f};
    const float lightCenter[3]  = {0.0f, 0.0f, 0.0f};
    const float lightUp[3]      = {0.0f, 1.0f, 0.0f};

    const Mat4 view      = LookAt(cameraEye, cameraCenter, cameraUp);
    const Mat4 projection = Perspective(50.0f * 3.14159265f / 180.0f,
                                        static_cast<float>(options.width) /
                                            static_cast<float>(options.height),
                                        0.1f, 40.0f);
    const Mat4 viewProjection = Multiply(projection, view);
    const Mat4 invViewProjection = Invert(viewProjection);
    const Mat4 lightViewProjection =
        Multiply(Perspective(60.0f * 3.14159265f / 180.0f, 1.0f, 0.5f, 30.0f),
                 LookAt(lightEye, lightCenter, lightUp));

    // Direction the light travels: down and to the right, matching the light camera below.
    const float kLightDir[3] = {-0.45f, -0.75f, -0.5f};

    // Three cubes at different depths and with different albedo, plus a flat ground
    // slab made of a squashed cube.
    struct Object
    {
        float translation[3];
        float scale[3];
        float albedo[3];
    };
    const Object kObjects[] = {
        {{0.0f, 0.0f, 0.0f}, {0.75f, 0.75f, 0.75f}, {0.85f, 0.35f, 0.25f}},
        {{1.35f, -0.2f, -0.9f}, {0.55f, 0.55f, 0.55f}, {0.30f, 0.65f, 0.85f}},
        {{-1.30f, 0.15f, -0.4f}, {0.45f, 0.45f, 0.45f}, {0.75f, 0.75f, 0.30f}},
        {{0.0f, -0.95f, 0.0f}, {3.2f, 0.02f, 3.2f}, {0.45f, 0.45f, 0.48f}},  // ground
    };
    const int kObjectCount = static_cast<int>(sizeof(kObjects) / sizeof(kObjects[0]));

    // Translation * rotation * scale, which is what the shader expects.
    auto modelMatrixFor = [](const Object &object, float angle) {
        Mat4 model = ModelMatrix(angle, object.translation);
        for (int column = 0; column < 3; ++column)
        {
            model.m[column * 4 + 0] *= object.scale[0];
            model.m[column * 4 + 1] *= object.scale[1];
            model.m[column * 4 + 2] *= object.scale[2];
        }
        return model;
    };

    std::vector<unsigned char> pixels(static_cast<size_t>(options.width) * options.height * 4);

    // ------------------------------------------------------------------ frame ---
    for (int frame = 0; frame < options.frames; ++frame)
    {
        const float time = options.animate ? static_cast<float>(frame) * 0.05f : 0.0f;

        // ---- shadow cast: depth-only pass ------------------------------------
        glBindFramebuffer(GL_FRAMEBUFFER, shadowMap.framebuffer);
        glViewport(0, 0, options.shadowMapSize, options.shadowMapSize);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glClearDepthf(1.0f);
        glClear(GL_DEPTH_BUFFER_BIT);

        glUseProgram(shadowProgram);
        glUniformMatrix4fv(Uniform(shadowProgram, "uLightViewProj"), 1, GL_FALSE,
                           lightViewProjection.m);
        glBindVertexArray(cubeVao);
        for (int i = 0; i < kObjectCount; ++i)
        {
            const Mat4 model = modelMatrixFor(kObjects[i], time * (i % 2 == 0 ? 1.0f : -1.2f));
            glUniformMatrix4fv(Uniform(shadowProgram, "uModel"), 1, GL_FALSE, model.m);
            glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr);
        }

        // ---- G-Buffer: four colour attachments + a depth texture -------------
        glBindFramebuffer(GL_FRAMEBUFFER, gbuffer.framebuffer);
        glViewport(0, 0, options.width, options.height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(geometryProgram);
        glBindVertexArray(cubeVao);
        for (int i = 0; i < kObjectCount; ++i)
        {
            const Mat4 model = modelMatrixFor(kObjects[i], time * (i % 2 == 0 ? 1.0f : -1.2f));

            // One call for the whole array, like osgVerse does with GBufferMatrices[].
            const Mat4 matrices[2] = {model, viewProjection};
            glUniformMatrix4fv(Uniform(geometryProgram, "uGBufferMatrices"), 2, GL_FALSE,
                               matrices[0].m);
            glUniform3fv(Uniform(geometryProgram, "uAlbedo"), 1, kObjects[i].albedo);

            glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr);
        }

        // ---- lighting: sample the depth texture and the G-Buffer -------------
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, options.width, options.height);
        glDisable(GL_DEPTH_TEST);
        glClearColor(0.05f, 0.06f, 0.09f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        glUseProgram(lightingProgram);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, gbuffer.depthTexture);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, gbuffer.colors[0]);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, gbuffer.colors[1]);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, gbuffer.colors[2]);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, gbuffer.colors[3]);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, shadowMap.depthTexture);

        glUniform1i(Uniform(lightingProgram, "uDepth"), 0);
        glUniform1i(Uniform(lightingProgram, "uNormal"), 1);
        glUniform1i(Uniform(lightingProgram, "uAlbedo"), 2);
        glUniform1i(Uniform(lightingProgram, "uSpecular"), 3);
        glUniform1i(Uniform(lightingProgram, "uEmission"), 4);
        glUniform1i(Uniform(lightingProgram, "uShadowMap"), 5);
        glUniformMatrix4fv(Uniform(lightingProgram, "uInvViewProj"), 1, GL_FALSE,
                           invViewProjection.m);
        glUniformMatrix4fv(Uniform(lightingProgram, "uLightViewProj"), 1, GL_FALSE,
                           lightViewProjection.m);
        glUniform3fv(Uniform(lightingProgram, "uCameraPos"), 1, cameraEye);
        glUniform3fv(Uniform(lightingProgram, "uLightDir"), 1, kLightDir);
        glUniform2f(Uniform(lightingProgram, "uInvSize"), 1.0f / options.width,
                    1.0f / options.height);
        glUniform1i(Uniform(lightingProgram, "uDebugView"), options.debugView);

        glBindVertexArray(fullscreenVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glFinish();

        const GLenum error = glGetError();
        if (error != GL_NO_ERROR)
        {
            std::fprintf(stderr, "frame %d: GL error 0x%04x\n", frame, error);
            return EXIT_FAILURE;
        }
    }

    // --------------------------------------------------------------- readback ---
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadPixels(0, 0, options.width, options.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    const GLenum readError = glGetError();
    if (readError != GL_NO_ERROR)
    {
        std::fprintf(stderr, "glReadPixels failed with 0x%04x\n", readError);
        return EXIT_FAILURE;
    }

    // A cheap checksum plus the centre pixel, so a script can detect a blank or
    // NaN-ish frame without comparing images.
    unsigned long long checksum = 0;
    double luminanceSum         = 0.0;
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        checksum = checksum * 1099511628211ull + pixels[i + 0];
        checksum = checksum * 1099511628211ull + pixels[i + 1];
        checksum = checksum * 1099511628211ull + pixels[i + 2];
        luminanceSum += 0.2126 * pixels[i + 0] + 0.7152 * pixels[i + 1] + 0.0722 * pixels[i + 2];
    }
    const size_t pixelCount  = pixels.size() / 4;
    const unsigned char *center = &pixels[(static_cast<size_t>(options.height / 2) * options.width +
                                          static_cast<size_t>(options.width / 2)) * 4];
    std::printf("frames        : %d\n", options.frames);
    std::printf("size          : %dx%d\n", options.width, options.height);
    std::printf("mean luminance: %.2f\n", luminanceSum / static_cast<double>(pixelCount));
    std::printf("centre pixel  : %u %u %u %u\n", center[0], center[1], center[2], center[3]);
    std::printf("checksum      : %llu\n", checksum);

    if (!WritePpm(options.outPath, options.width, options.height, pixels))
    {
        return EXIT_FAILURE;
    }
    std::printf("wrote %s\n", options.outPath.c_str());

    // --------------------------------------------------------------- clean up ---
    glDeleteVertexArrays(1, &fullscreenVao);
    glDeleteVertexArrays(1, &cubeVao);
    glDeleteBuffers(1, &cubeVbo);
    glDeleteBuffers(1, &cubeIbo);
    glDeleteTextures(4, gbuffer.colors);
    glDeleteTextures(1, &gbuffer.depthTexture);
    glDeleteFramebuffers(1, &gbuffer.framebuffer);
    glDeleteTextures(1, &shadowMap.depthTexture);
    glDeleteFramebuffers(1, &shadowMap.framebuffer);
    glDeleteProgram(geometryProgram);
    glDeleteProgram(shadowProgram);
    glDeleteProgram(lightingProgram);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    return EXIT_SUCCESS;
}
