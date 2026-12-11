#version 430 core

// Put in front of every user post shader (a project's .glsl) before it is
// compiled, so the file itself holds only the user's own code. Keep the names
// in step with PostShaders::BuiltInNames() and the new-shader template.

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uScene;
uniform sampler2D uDepth;
// The shader mask: each pixel's Shader Mask / 255 (read it with SurfaceMask).
// Only drawn while one of the frame's post shaders calls SurfaceMask.
uniform sampler2D uMask;

uniform vec2 uResolution;
uniform float uTime;
uniform float uDeltaTime;

uniform vec3 uCameraPosition;
uniform vec3 uCameraForward;
uniform float uFov;

uniform mat4 uView;
uniform mat4 uProjection;
uniform mat4 uInverseView;
uniform mat4 uInverseProjection;

#ifdef TILKY_VULKAN
// Vulkan stores a rendered picture top row first, OpenGL bottom row first.
// Every lookup is flipped here, so vUV, gl_FragCoord and texture() mean the
// same on both renderers and the user's file needn't care. The user's own
// sampler2D textures are uploaded top row first on Vulkan and bottom row
// first on OpenGL, so the flip gives them (0, 0) at the bottom left on both.
vec2 TilkyFlipUV(vec2 uv) { return vec2(uv.x, 1.0 - uv.y); }
#define texture(s, uv) texture(s, TilkyFlipUV(uv))
#define textureLod(s, uv, lod) textureLod(s, TilkyFlipUV(uv), lod)
#define textureGrad(s, uv, dx, dy) textureGrad(s, TilkyFlipUV(uv), (dx) * vec2(1.0, -1.0), (dy) * vec2(1.0, -1.0))
#define textureOffset(s, uv, offset) textureOffset(s, TilkyFlipUV(uv), (offset) * ivec2(1, -1))
#define textureLodOffset(s, uv, lod, offset) textureLodOffset(s, TilkyFlipUV(uv), lod, (offset) * ivec2(1, -1))
#define texelFetch(s, p, lod) texelFetch(s, ivec2((p).x, textureSize(s, lod).y - 1 - (p).y), lod)
#endif

// The Shader Mask (0-255) of what's drawn at uv: walls, floors, sprites,
// models and UI under the post shaders give theirs (set in the inspector or
// with .shaderMask in Lua), the sky and everything else 0.
int SurfaceMask(vec2 uv) {
    ivec2 size = textureSize(uMask, 0);
    ivec2 pixel = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    return int(texelFetch(uMask, pixel, 0).r * 255.0 + 0.5);
}

float SceneDepth(vec2 uv) {
    return texture(uDepth, uv).r;
}

vec3 ViewPosition(vec2 uv) {
    // Reverse Z with a 0..1 depth range: the stored depth is NDC z as is.
    vec4 view = uInverseProjection * vec4(uv * 2.0 - 1.0, SceneDepth(uv), 1.0);
    return view.xyz / view.w;
}

float LinearDepth(vec2 uv) {
    return -ViewPosition(uv).z;
}

vec3 WorldPosition(vec2 uv) {
    return (uInverseView * vec4(ViewPosition(uv), 1.0)).xyz;
}
