#version 430 core

#define RENDER_WALL 0
#define RENDER_FLAT 1
#define RENDER_SPRITE 2
#define RENDER_COLLIDER 4
#define RENDER_MODEL 5
#define RENDER_ENTITY_MARKER 6
#define RENDER_EDITOR_GIZMO 7
#define RENDER_GATEWAY 8

#define ENTITY_MARKER_HALF_SIZE 8.0 // pixels, as in Rendering.vs.glsl
#define ENTITY_MARKER_RADIUS 6.0

// SurfaceMetaData bit flags (Headers/Runtime/Renderer/SurfaceMetaData.hpp).
#define SURFACE_META_HOVERED 1
#define SURFACE_META_SELECTED 2

in vec2 vSpriteUV;
flat in int vSpriteTextureIndex;

in vec2 vWallUV;
in vec2 vFlatUV;

flat in int vTextureIndex;
flat in int vFlatTextureIndex;
flat in vec4 vColor;
in vec4 vHookColor; // a vertex shader's colour, white without one
flat in int vSurfaceMetaData;
flat in int vShaderMask; // Shader Mask (bits 0-7), Draw Only To Mask (bit 8)

in vec3 vWorldPos;
in vec2 vSurfaceCoord;
flat in vec2 vSurfaceSize;

in vec3 vModelNormal;
in vec2 vModelUV;

uniform sampler2DArray uAtlas; // one layer per atlas page
uniform int uTextureCount;

// Models sample their own texture (unit 1) instead of the atlas.
uniform sampler2D uModelTexture;
uniform int uModelHasTexture;
uniform vec4 uModelBaseColor;

uniform int renderMode;
uniform vec3 uCameraWorldPos;
uniform int uFullbright; // runtime editor: no distance light or wall AO

// World Settings > Rendering. Start and End are in world units, End is above Start.
uniform float uDistanceLightStart;
uniform float uDistanceLightEnd;
uniform float uDistanceLightDarkest;
uniform float uWallEdgeShading; // World Settings: how dark wall edges get, 0 = off

// Fixed directional shading so a model's shape reads. The level has no light
// sources; sector light and distance light still apply on top of this.
const vec3 MODEL_LIGHT_DIRECTION = vec3(0.3713907, 0.7427814, 0.5570860);
const float MODEL_AMBIENT = 0.55;

// Approximate contact occlusion along wall boundaries; strength is uWallEdgeShading.
const float WALL_AO_DISTANCE = 12.0;

// Runtime editor highlights, mixed over the lit colour. Hover goes on top,
// so a selected surface under the cursor still reads as hovered.
const vec3 SELECTED_TINT_COLOR = vec3(0.15, 0.45, 1.0);
const float SELECTED_TINT_STRENGTH = 0.18;
const vec3 HOVER_TINT_COLOR = vec3(1.0, 0.1, 0.1);
const float HOVER_TINT_STRENGTH = 0.2;

struct TextureRegion {
    vec4 uvRect;
    vec4 data;
};

layout(std430, binding = 5) readonly buffer TextureRegionBuffer {
    TextureRegion textureRegions[];
};

layout(location = 0) out vec4 FragColor;
// The shader mask (post shaders' SurfaceMask): this pixel's Shader Mask / 255,
// alpha 1 so the scene's alpha blending never mixes two masks. Only written
// while a post shader reads the mask; otherwise there's no image for it.
layout(location = 1) out vec4 MaskColor;

#define SHADER_MASK_ONLY 256

// The Draw Only To Mask pass (Rendering.vs.glsl uMaskPass): 1 draws them
// faded (the editor's view when no post shader reads the mask), else not at
// all, alpha 0 leaving the picture as it was.
uniform int uMaskPass;
uniform int uMaskGhost;

vec4 FinishWorldColor(vec4 color) {
    if (uMaskPass == 0) return color;
    if (uMaskGhost != 0) return vec4(mix(color.rgb, vec3(0.6, 0.7, 1.0), 0.5), color.a * 0.35);
    return vec4(0.0);
}

vec4 SampleTexture(int textureIndex, vec2 uv, bool repeatUV) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) {
        return vec4(0.0, 0.0, 0.0, 1.0);
    }

    TextureRegion region = textureRegions[textureIndex];

    if (region.data.x < 0.5) {
        return vec4(1.0);
    }

    vec2 regionMin = region.uvRect.xy;
    vec2 regionMax = region.uvRect.zw;
    vec2 regionSize = regionMax - regionMin;

    vec2 localUV = repeatUV ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));

    vec2 atlasUV = regionMin + localUV * regionSize;

    if (repeatUV) {
        vec2 dx = dFdx(uv) * regionSize;
        vec2 dy = dFdy(uv) * regionSize;

        return textureGrad(uAtlas, vec3(atlasUV, region.data.y), dx, dy);
    }

    return texture(uAtlas, vec3(atlasUV, region.data.y));
}

float GetDistanceLight() {
    float cameraDistance = length(vWorldPos - uCameraWorldPos);
    float fade = smoothstep(uDistanceLightStart, uDistanceLightEnd, cameraDistance);

    return mix(1.0, uDistanceLightDarkest, fade);
}

float GetModelShade() {
    float lengthSquared = dot(vModelNormal, vModelNormal);

    if (lengthSquared < 0.000001) return 1.0;

    vec3 normal = vModelNormal * inversesqrt(lengthSquared);

    // Two sided: face the normal toward the viewer, whatever the winding.
    if (dot(normal, uCameraWorldPos - vWorldPos) < 0.0) normal = -normal;

    return mix(MODEL_AMBIENT, 1.0, max(dot(normal, MODEL_LIGHT_DIRECTION), 0.0));
}

float GetWallAmbientOcclusion() {
    vec2 edgeDistance = min(vSurfaceCoord, vSurfaceSize - vSurfaceCoord);
    float nearestEdge = min(edgeDistance.x, edgeDistance.y);
    float visibility = smoothstep(0.0, WALL_AO_DISTANCE, nearestEdge);

    return mix(1.0 - uWallEdgeShading, 1.0, visibility);
}

vec4 ApplyLighting(vec4 color, bool applyWallAO) {
    if (uFullbright != 0) return color;

    float light = GetDistanceLight();

    if (applyWallAO) light *= GetWallAmbientOcclusion();

    return vec4(color.rgb * light, color.a);
}

vec4 ApplySurfaceMetaData(vec4 color) {
    if ((vSurfaceMetaData & SURFACE_META_SELECTED) != 0)
        color.rgb = mix(color.rgb, SELECTED_TINT_COLOR, SELECTED_TINT_STRENGTH);

    if ((vSurfaceMetaData & SURFACE_META_HOVERED) != 0)
        color.rgb = mix(color.rgb, HOVER_TINT_COLOR, HOVER_TINT_STRENGTH);

    return color;
}

void main() {
    MaskColor = vec4(float(vShaderMask & 255) / 255.0, 0.0, 0.0, 1.0);

    if (renderMode == RENDER_FLAT) {
        vec4 texColor = SampleTexture(vFlatTextureIndex, vFlatUV, true);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyLighting(texColor * vColor * vHookColor, false)));
        return;
    }
    else if (renderMode == RENDER_WALL) {
        vec4 texColor = SampleTexture(vTextureIndex, vWallUV, true);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyLighting(texColor * vColor * vHookColor, true)));
        return;
    }
    else if (renderMode == RENDER_SPRITE) {
        vec4 texColor = SampleTexture(vSpriteTextureIndex, vSpriteUV, false);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyLighting(texColor * vColor * vHookColor, false)));
        return;
    }
    else if (renderMode == RENDER_MODEL) {
        vec4 texColor = uModelHasTexture != 0 ? texture(uModelTexture, vModelUV) : vec4(1.0);
        vec4 color = texColor * uModelBaseColor;

        if (color.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyLighting(vec4(color.rgb * vColor.rgb * vHookColor.rgb * GetModelShade(), color.a * vHookColor.a), false)));
        return;
    }
    else if (renderMode == RENDER_COLLIDER || renderMode == RENDER_EDITOR_GIZMO || renderMode == RENDER_GATEWAY) {
        FragColor = vColor;

        return;
    }
    else if (renderMode == RENDER_ENTITY_MARKER) {
        // Solid within a pixel of the radius, fading out over the next.
        float pixelsFromCentre = length(vSpriteUV) * ENTITY_MARKER_HALF_SIZE;
        float coverage = clamp(2.0 - abs(pixelsFromCentre - ENTITY_MARKER_RADIUS), 0.0, 1.0);

        if (coverage <= 0.0) discard;

        FragColor = vec4(vColor.rgb, vColor.a * coverage);
        return;
    }

    discard;
}