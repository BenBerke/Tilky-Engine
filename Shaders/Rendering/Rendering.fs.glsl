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
#define SURFACE_META_SKY 4                 // the surface's Sky tick (SurfaceSky)
#define SURFACE_META_SKY_EQUIRECTANGULAR 8 // its projection: Equirectangular, else Cylinder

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
flat in vec2 vSurfaceSize; // a sprite: the x and z it stands at

in vec3 vModelNormal;
in vec2 vModelUV;

flat in vec2 vSpriteFace; // a Sprite that turns to the camera: the way to it on the map, else 0
flat in vec4 vLightNormal; // xyz = the way the surface faces (0: any side), w = its light list
in vec3 vLightTint;        // the surface's colour before the sector's light

uniform sampler2DArray uAtlas; // one layer per atlas page
uniform int uTextureCount;

// Models sample their own texture (unit 1) instead of the atlas.
uniform sampler2D uModelTexture;
uniform int uModelHasTexture;
uniform vec4 uModelBaseColor;

uniform int renderMode;
uniform vec3 uCameraWorldPos;
uniform float uTanHalfFovY; // the camera's; sizes a Cylinder sky surface's rows
uniform int uFullbright; // runtime editor: no distance light or wall AO

// World Settings > Rendering. Start and End are in world units, End is above Start.
uniform float uDistanceLightStart;
uniform float uDistanceLightEnd;
uniform float uDistanceLightDarkest;
uniform float uWallEdgeShading; // World Settings: how dark wall edges get, 0 = off

// Fixed directional shading so a model's shape reads in sector light, which
// has no direction. Lights shade by their own (AddLights).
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
    vec4 skyCap; // RendererGpu::GPUTextureRegion::skyCap
    // x = the first mip level's entry (textureRegions[uTextureCount + x]), y = level count.
    // w = 0, or a material's entry in the same list + 1 (uvRect.rgb = its colour, the rest: ReadLook, ReadGlow, ShiftByHeight).
    vec4 mip;
};

layout(std430, binding = 5) readonly buffer TextureRegionBuffer {
    TextureRegion textureRegions[];
};

// The atlas has one level: each texture keeps its own mip chain beside it
// (RendererCore::LayoutAtlasBlock), and this picks the level, as the
// hardware would, from the derivatives. Hardware mips of a shared page mix
// neighbouring textures, and a capped chain leaves far surfaces aliasing.
// uAtlasMip: x = mip mode (0 none, 1 nearest, 2 linear), y = LOD bias, z/w = LOD range.
uniform vec4 uAtlasMip;

vec4 SampleAtlasLevel(TextureRegion region, int level, vec2 uv, float filterLod) {
    TextureRegion levelRegion = textureRegions[uTextureCount + int(region.mip.x) + level];
    vec2 atlasUV = mix(levelRegion.uvRect.xy, levelRegion.uvRect.zw, uv);
    // LOD 0 or 1 on a one-level texture: only picks the mag or min filter.
    return textureLod(uAtlas, vec3(atlasUV, levelRegion.data.y), filterLod);
}

// `uv` 0..1 across the image (already wrapped or clamped), derivatives in the same units.
vec4 SamplePicture(TextureRegion region, vec2 uv, vec2 duvdx, vec2 duvdy) {
    vec2 dx = duvdx * region.data.zw;
    vec2 dy = duvdy * region.data.zw;
    float lod = 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-20)) + uAtlasMip.y;
    float filterLod = lod > 0.0 ? 1.0 : 0.0;

    int mode = int(uAtlasMip.x + 0.5);
    float lastLevel = region.mip.y - 1.0;
    if (mode == 0 || lastLevel < 1.0) return SampleAtlasLevel(region, 0, uv, filterLod);

    float level = clamp(lod, uAtlasMip.z, min(uAtlasMip.w, lastLevel));
    level = max(level, 0.0);
    if (mode == 1) return SampleAtlasLevel(region, int(floor(level + 0.5)), uv, filterLod);

    int lower = int(floor(level));
    float blend = level - float(lower);
    vec4 color = SampleAtlasLevel(region, lower, uv, filterLod);
    if (blend <= 0.002) return color;
    return mix(color, SampleAtlasLevel(region, min(lower + 1, int(lastLevel)), uv, filterLod), blend);
}

// The same with the material's colour, if it is one.
vec4 SampleAtlasGrad(TextureRegion region, vec2 uv, vec2 duvdx, vec2 duvdy) {
    vec4 color = SamplePicture(region, uv, duvdx, duvdy);
    if (region.mip.w > 0.5) color.rgb *= textureRegions[uTextureCount + int(region.mip.w) - 1].uvRect.rgb;
    return color;
}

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

// Derivatives of the unwrapped uv, so the repeat seams don't pick a tiny mip.
vec4 SampleTextureGrad(int textureIndex, vec2 uv, bool repeatUV, vec2 duvdx, vec2 duvdy) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) {
        return vec4(0.0, 0.0, 0.0, 1.0);
    }

    TextureRegion region = textureRegions[textureIndex];

    if (region.data.x < 0.5) {
        return vec4(1.0);
    }

    vec2 localUV = repeatUV ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
    return SampleAtlasGrad(region, localUV, duvdx, duvdy);
}

vec4 SampleTexture(int textureIndex, vec2 uv, bool repeatUV) {
    return SampleTextureGrad(textureIndex, uv, repeatUV, dFdx(uv), dFdy(uv));
}

// ── Height maps ─────────────────────────────────────────────────────────────

const int HEIGHT_STEPS_MIN = 8;
const int HEIGHT_STEPS_MAX = 32;
const int HEIGHT_REFINE_STEPS = 5;
const float HEIGHT_LEAST_COSINE = 0.2; // seen flatter than this, it looks less deep rather than smeared
const float HEIGHT_FADE_START = 128.0; // times its depth away from the camera
const float HEIGHT_FADE_END = 256.0;

// Where the line of sight meets a wall or flat whose material (.mat) has a
// height map (parallax occlusion mapping): the uv to read its pictures at.
// `duvdx`, `duvdy` are uv's own and stay right for those reads, as the
// result's jump wherever one part hides another.
vec2 ShiftByHeight(int textureIndex, vec2 uv, vec2 duvdx, vec2 duvdy, vec3 normal) {
    if (textureIndex < 0 || textureIndex >= uTextureCount || textureRegions[textureIndex].mip.w < 0.5) return uv;

    TextureRegion material = textureRegions[uTextureCount + int(textureRegions[textureIndex].mip.w) - 1];
    int map = int(material.mip.x) - 1;
    if (map < 0) return uv;

    vec3 ray = vWorldPos - uCameraWorldPos;
    vec3 dPdx = dFdx(ray), dPdy = dFdy(ray);

    float cameraDistance = length(ray);
    float depth = material.mip.y;
    depth *= 1.0 - smoothstep(depth * HEIGHT_FADE_START, depth * HEIGHT_FADE_END, cameraDistance);
    if (depth <= 0.0 || cameraDistance <= 0.0) return uv;

    // How far the picture moves along the line of sight, from the surface to
    // the deepest it goes, however it's flipped, scaled or sloped.
    vec3 acrossY = cross(dPdy, normal), acrossX = cross(normal, dPdx);
    float area = dot(dPdx, acrossY);
    if (area == 0.0) return uv;
    vec2 travel = (duvdx * dot(acrossY, ray) + duvdy * dot(acrossX, ray)) / area;
    travel *= depth / max(abs(dot(ray, normal)), cameraDistance * HEIGHT_LEAST_COSINE);

    // One mip level for the whole way: the nearest.
    TextureRegion region = textureRegions[map];
    vec2 dx = duvdx * region.data.zw, dy = duvdy * region.data.zw;
    float lod = 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-20)) + uAtlasMip.y;
    float level = uAtlasMip.x < 0.5 ? 0.0 : clamp(floor(clamp(lod, uAtlasMip.z, uAtlasMip.w) + 0.5), 0.0, max(region.mip.y - 1.0, 0.0));
    TextureRegion levelRegion = textureRegions[uTextureCount + int(region.mip.x) + int(level)];
    vec2 first = levelRegion.uvRect.xy, size = levelRegion.uvRect.zw - first;
    float page = levelRegion.data.y, filterLod = lod > 0.0 ? 1.0 : 0.0;

    // White is the surface, black the deepest.
#define DEPTH_AT(t) (1.0 - textureLod(uAtlas, vec3(first + fract(uv + travel * (t)) * size, page), filterLod).r)
    if (DEPTH_AT(0.0) <= 0.0) return uv;

    // A step per pixel of the map it passes.
    float pixels = length(travel * region.data.zw) * exp2(-level);
    int steps = int(clamp(ceil(pixels), float(HEIGHT_STEPS_MIN), float(HEIGHT_STEPS_MAX)));

    float above = 0.0, below = 1.0;
    for (int i = 1; i < steps; ++i) {
        float t = float(i) / float(steps);
        if (DEPTH_AT(t) <= t) {
            below = t;
            break;
        }
        above = t;
    }
    for (int i = 0; i < HEIGHT_REFINE_STEPS; ++i) {
        float t = (above + below) * 0.5;
        if (DEPTH_AT(t) <= t) below = t;
        else above = t;
    }
#undef DEPTH_AT
    return uv + travel * below;
}

// ── Sky surfaces ────────────────────────────────────────────────────────────
// A floor, ceiling or wall piece with its Sky tick on shows its texture
// wrapped around the camera at infinite distance, as Background.fs.glsl
// draws World Settings' sky (no rotation or horizon offset), unlit.

const float PI = 3.14159265358979323846;
const float TWO_PI = PI * 2.0;
const float HALF_PI = PI * 0.5;

// As Background.fs.glsl's Cylinder sky.
const float SKY_CAP_FADE = 0.3;
const int SKY_CAP_BLUR_TAPS = 16;

float SkyAzimuth(vec3 direction) {
    // atan(0, 0) is undefined; straight up or down any azimuth will do.
    if (abs(direction.x) + abs(direction.z) < 1e-12) return 0.0;
    return atan(direction.x, direction.z);
}

// The region at `uv` (0..1 across the image, already wrapped), with
// derivatives given in the same 0..1 units.
vec4 SampleRegionGrad(TextureRegion region, vec2 uv, vec2 duvdx, vec2 duvdy) {
    return SampleAtlasGrad(region, uv, duvdx, duvdy);
}

// DOOM's sky on a cylinder around the camera, as Background.fs.glsl's
// SampleCylinder: 1024 pixels around 360 degrees, 200 rows from the top of
// the screen to the bottom looking level with row 100 on the horizon. Above
// the strip it fades into the region's skyCap colour; below it repeats.
vec4 SampleSkyCylinder(TextureRegion region, vec3 direction) {
    float azimuth = SkyAzimuth(direction);
    float height = direction.y / max(length(direction.xz), 1e-4);
    float rowsPerUnit = 100.0 / max(uTanHalfFovY, 1e-4);

    vec2 texel = vec2(-degrees(azimuth) * (1024.0 / 360.0), 100.0 - rowsPerUnit * height);
    vec2 size = max(region.data.zw, vec2(1.0));
    texel.y = max(texel.y, 0.5); // stretch the top row's centre, no wrap bleed
    vec2 uv = texel / size;

    // Derivatives before wrapping, so the repeat seams don't pick a tiny mip.
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);
    duvdx.x -= floor(duvdx.x + 0.5);
    duvdy.x -= floor(duvdy.x + 0.5);

    float elevation = atan(direction.y, length(direction.xz));
    float topElevation = atan(100.0 / rowsPerUnit);
    float capElevation = mix(topElevation, HALF_PI, SKY_CAP_FADE);
    float cap = smoothstep(topElevation, max(capElevation, topElevation + 1e-4), elevation);

    // The top row blurred sideways as it fades, so it doesn't streak.
    float spread = cap * 0.25;
    vec4 color = vec4(0.0);
    int taps = cap > 0.0 ? SKY_CAP_BLUR_TAPS : 1;
    for (int tap = 0; tap < taps; ++tap) {
        float offset = (float(tap) + 0.5) / float(taps) - 0.5;
        color += SampleRegionGrad(region, fract(uv + vec2(offset * spread, 0.0)), duvdx, duvdy);
    }
    color /= float(taps);

    // A select, not mix: right at the zenith the sample may not be a number.
    return cap >= 1.0 ? region.skyCap : mix(color, region.skyCap, cap);
}

// One 360 x 180 degree image, as Background.fs.glsl's SampleEquirectangular.
vec4 SampleSkyEquirectangular(TextureRegion region, vec3 direction) {
    vec2 uv = vec2(0.5 - SkyAzimuth(direction) / TWO_PI, 0.5 - asin(clamp(direction.y, -1.0, 1.0)) / PI);

    // The u seam jumps from 1 to 0; keep the derivatives continuous across it,
    // and measure u by the angle it really spans towards the poles.
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);
    duvdx.x -= floor(duvdx.x + 0.5);
    duvdy.x -= floor(duvdy.x + 0.5);

    float rowScale = sqrt(max(1.0 - direction.y * direction.y, 0.0));
    duvdx.x *= rowScale;
    duvdy.x *= rowScale;

    return SampleRegionGrad(region, vec2(fract(uv.x), clamp(uv.y, 0.0, 1.0)), duvdx, duvdy);
}

// The sky colour for this pixel of a sky surface, opaque.
vec4 SampleSkySurface(int textureIndex) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) return vec4(0.0, 0.0, 0.0, 1.0);

    TextureRegion region = textureRegions[textureIndex];
    if (region.data.x < 0.5) return vec4(1.0);

    vec3 direction = vWorldPos - uCameraWorldPos;
    float lengthSquared = dot(direction, direction);
    direction = lengthSquared > 1e-12 ? direction * inversesqrt(lengthSquared) : vec3(0.0, 0.0, 1.0);

    vec4 color = (vSurfaceMetaData & SURFACE_META_SKY_EQUIRECTANGULAR) != 0
        ? SampleSkyEquirectangular(region, direction)
        : SampleSkyCylinder(region, direction);

    return vec4(color.rgb, 1.0);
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

// ── Lights ──────────────────────────────────────────────────────────────────
// Each floor layer of each sector has a list of the Lights that reach it, so
// a pixel only goes through its own (RendererCore::BuildGpuLights).

struct SceneLight { // RendererGpu::GpuLight
    vec4 positionRange;  // xyz, w = range
    vec4 colorInner;     // rgb = colour * intensity, w = cosine of half the inner angle
    vec4 directionOuter; // xyz = the way a Spot faces, w = cosine of half the outer angle, -2 = Point
    vec4 shadowTile;     // in uShadowAtlas: x, y = first pixel, z = a square's size (0 = no shadows), w = near plane
    vec4 shadowRight;    // one square: xyz = the light's right, w = projection scale. w = 0: six, one per direction
};

layout(std430, binding = 12) readonly buffer SceneLightBuffer {
    SceneLight sceneLights[];
};

// Two numbers per list (where it begins, how many), then the lists: indices in sceneLights.
layout(std430, binding = 14) readonly buffer SceneLightListBuffer {
    int sceneLightLists[];
};

uniform int uLightListCount; // 0 = the level has no lit Light
uniform int uLightSteps;     // World Settings: bands the fade is split into, 0 = smooth

// The shadow maps of the Lights that cast shadows (RendererCoreShadows.cpp):
// near plane / distance to the nearest thing in the way, 0 = nothing.
uniform sampler2D uShadowAtlas;
uniform int uShadowHard; // World Settings: Shadow Edges = Hard

const float SHADOW_BORDER = 3.0; // RendererCoreShadows.cpp's

// How much of the light gets here: 0 = in shadow, 1 = all of it.
// `toLight` is normalised; `normal` is 0 for a sprite that turns to the camera.
float LightShadow(SceneLight light, vec3 toLight, vec3 normal, bool facing) {
    float size = light.shadowTile.z;
    if (size < 1.0) return 1.0;

    vec3 position = vWorldPos;

    // In the light's view such a sprite faces the light. Lit as if it did
    // here too, or half of it would be behind its own picture.
    if (renderMode == RENDER_SPRITE && !facing) {
        vec2 away = light.positionRange.xz - vSurfaceSize;
        float apart = length(away);
        if (apart > 0.001) {
            away /= apart;
            position.xz += away * dot(vSurfaceSize - position.xz, away);
        }
    }

    vec3 ray = position - light.positionRange.xyz;
    bool sixWays = light.shadowRight.w == 0.0;
    float scale = sixWays ? 1.0 - 2.0 * SHADOW_BORDER / size : light.shadowRight.w;

    // Off the surface by a few of the map's pixels there, so that it isn't in
    // its own shadow. More when the light grazes it and when blurred.
    vec3 distances = abs(ray);
    float along = sixWays ? max(distances.x, max(distances.y, distances.z)) : dot(ray, light.directionOuter.xyz);
    float pixelSize = 2.0 * along / (scale * size);
    float reach = pixelSize * (uShadowHard != 0 ? 1.0 : 2.5);

    if (facing) {
        float cosine = clamp(dot(normal, toLight), 0.0, 1.0);
        ray += normal * (reach * (0.25 + 0.75 * sqrt(1.0 - cosine * cosine)));
    }
    ray += toLight * min(reach * (uShadowHard != 0 ? 1.25 : 0.5), length(ray) * 0.5);

    vec3 forward, right, up;
    vec2 tile = light.shadowTile.xy;

    if (sixWays) {
        // +x, -x, +y, -y, +z, -z, as RendererCore::BuildShadowViews.
        distances = abs(ray);
        int axis = distances.x >= distances.y && distances.x >= distances.z ? 0 : distances.y >= distances.z ? 1 : 2;
        int face = axis * 2 + (ray[axis] < 0.0 ? 1 : 0);
        forward = vec3(0.0);
        forward[axis] = ray[axis] < 0.0 ? -1.0 : 1.0;
        up = axis == 1 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
        right = cross(up, forward);
        tile += vec2(float(face % 3), float(face / 3)) * size;
    }
    else {
        forward = light.directionOuter.xyz;
        right = light.shadowRight.xyz;
        up = cross(forward, right);
    }

    along = dot(ray, forward);
    if (along <= light.shadowTile.w) return 1.0;
    float depth = light.shadowTile.w / along;

    vec2 pixel = tile + (vec2(dot(ray, right), dot(ray, up)) * scale / along * 0.5 + 0.5) * size;
    pixel = clamp(pixel, tile + 2.0, tile + size - 2.0);

    vec2 atlasSize = vec2(textureSize(uShadowAtlas, 0));
#ifdef TILKY_VULKAN
    pixel.y = atlasSize.y - pixel.y; // its rows go down
#endif

    if (uShadowHard != 0) return texelFetch(uShadowAtlas, ivec2(pixel), 0).r <= depth ? 1.0 : 0.0;

    // Three by three pixels, blended by where this is between them: a square
    // of 4 x 4, read as four squares of 2 x 2.
    vec2 first = floor(pixel - 0.5);
    vec2 blend = pixel - 0.5 - first;
    vec4 across = vec4(1.0 - blend.x, 1.0, 1.0, blend.x);
    vec4 down = vec4(1.0 - blend.y, 1.0, 1.0, blend.y);

    float lit = 0.0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            vec4 near = textureGather(uShadowAtlas, (first + vec2(float(x), float(y)) * 2.0) / atlasSize);
            vec4 open = step(near, vec4(depth));
            vec2 columns = x == 0 ? across.xy : across.zw;
            vec2 rows = y == 0 ? down.xy : down.zw;
            // Gathered as: left low, right low, right high, left high (high = the smaller y).
            lit += (open.w * columns.x + open.z * columns.y) * rows.x + (open.x * columns.x + open.y * columns.y) * rows.y;
        }
    return lit / 9.0;
}

// What a material (.mat) says about how Lights fall on this pixel.
struct Look {
    vec3 normal;    // the way the pixel faces, bumps and all
    vec3 face;      // the way the surface does, also a sprite's that turns to the camera
    bool bumped;    // it has a normal map
    float specular; // how bright a highlight is, 0 = none
    float exponent; // how fast it falls off
    vec3 shine;     // its colour here, from the specular map, on top of the Light's
};

const Look PLAIN_LOOK = Look(vec3(0.0), vec3(0.0), false, 0.0, 1.0, vec3(1.0));

// Before any discard: it takes derivatives. `normal` is the surface's, 0 for
// a sprite that turns to the camera.
Look ReadLook(int textureIndex, vec2 uv, bool repeatUV, vec2 duvdx, vec2 duvdy, vec3 normal) {
    Look look = PLAIN_LOOK;

    int list = int(vLightNormal.w);
    if (uFullbright != 0 || list < 0 || list >= uLightListCount || sceneLightLists[list * 2 + 1] == 0) return look;
    if (textureIndex < 0 || textureIndex >= uTextureCount || textureRegions[textureIndex].mip.w < 0.5) return look;

    TextureRegion material = textureRegions[uTextureCount + int(textureRegions[textureIndex].mip.w) - 1];
    int map = int(material.data.x) - 1;
    if (map < 0 && material.skyCap.y <= 0.0) return look;

    vec3 dPdx = dFdx(vWorldPos), dPdy = dFdy(vWorldPos);

    vec3 face = normal;
    if (dot(face, face) < 0.000001) {
        face = cross(dPdx, dPdy);
        float size = dot(face, face);
        if (size <= 0.0) return look;
        face *= inversesqrt(size);
        if (dot(face, uCameraWorldPos - vWorldPos) < 0.0) face = -face;
    }

    look.normal = face;
    look.face = face;
    look.specular = material.skyCap.y;
    look.exponent = material.skyCap.x;

    vec2 localUV = repeatUV ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
    int specularMap = int(material.mip.z) - 1;
    if (specularMap >= 0 && look.specular > 0.0) {
        vec4 shine = SamplePicture(textureRegions[specularMap], localUV, duvdx, duvdy);
        look.shine = shine.rgb * shine.a;
    }
    if (map < 0) return look;

    // The ways the picture's right and down go on the surface, however it's
    // flipped, scaled or sloped.
    vec3 acrossY = cross(dPdy, face), acrossX = cross(face, dPdx);
    float turn = dot(dPdx, acrossY) < 0.0 ? -1.0 : 1.0;
    vec3 right = (acrossY * duvdx.x + acrossX * duvdy.x) * turn;
    vec3 down = (acrossY * duvdx.y + acrossX * duvdy.y) * turn;
    float rightSize = dot(right, right), downSize = dot(down, down);
    if (rightSize <= 0.0 || downSize <= 0.0) return look;

    // Red = right, green = up. 128 is exactly flat.
    vec2 lean = clamp((SamplePicture(textureRegions[map], localUV, duvdx, duvdy).rg * 255.0 - 128.0) / 127.0, -1.0, 1.0);
    float outward = sqrt(max(1.0 - dot(lean, lean), 0.0025));
    lean *= material.data.yz;

    look.normal = normalize(right * inversesqrt(rightSize) * lean.x - down * inversesqrt(downSize) * lean.y + face * outward);
    look.bumped = true;
    return look;
}

// How much of the side of a camera-facing Sprite that shows is lit, from 1 with
// the light on the camera's side to 0 with it behind. As if it were a round
// body, so from beside it's about a third.
float SpriteSideLight(vec3 light) {
    if (dot(vSpriteFace, vSpriteFace) < 0.5) return 1.0;

    // A light above it, or in it such as a torch's own, reaches every side.
    const float INSIDE = 12.0;
    vec2 away = light.xz - vSurfaceSize;
    float height = light.y - vWorldPos.y;
    float apart = length(away);
    float sideways = apart / sqrt(apart * apart + height * height + INSIDE * INSIDE);
    if (sideways < 0.0001) return 1.0;

    float ahead = clamp(dot(away / apart, vSpriteFace), -1.0, 1.0);
    float body = (sqrt(1.0 - ahead * ahead) + (3.14159265 - acos(ahead)) * ahead) / 3.14159265;
    return mix(1.0, max(body, 0.0), sideways);
}

// `lit` plus the Lights shining on this pixel of a surface whose texture is
// `surface`. They add to the sector's light and don't fade with the
// distance to the camera, so a lamp shows in the dark from afar.
vec4 AddLights(vec4 lit, vec3 surface, vec3 normal, bool applyWallAO, Look look) {
    int list = int(vLightNormal.w);
    if (uFullbright != 0 || list < 0 || list >= uLightListCount) return lit;

    int first = sceneLightLists[list * 2];
    int count = sceneLightLists[list * 2 + 1];
    if (count == 0) return lit;

    bool facing = dot(normal, normal) > 0.000001;
    vec3 total = vec3(0.0);
    vec3 highlights = vec3(0.0);
    vec3 toCamera = look.specular > 0.0 ? normalize(uCameraWorldPos - vWorldPos) : vec3(0.0);

    for (int i = 0; i < count; ++i) {
        SceneLight light = sceneLights[sceneLightLists[first + i]];

        vec3 toLight = light.positionRange.xyz - vWorldPos;
        float distanceSquared = dot(toLight, toLight);
        float rangeSquared = light.positionRange.w * light.positionRange.w;
        if (distanceSquared >= rangeSquared) continue;

        toLight = distanceSquared > 0.0001 ? toLight * inversesqrt(distanceSquared) : normal;

        // Reaches exactly zero at the range.
        float fade = 1.0 - distanceSquared / rangeSquared;
        float strength = fade * fade;

        float reached = strength; // whichever way the surface faces
        vec3 from = toLight;

        float direct = facing ? max(dot(normal, toLight), 0.0) : 1.0;
        if (look.bumped || look.specular > 0.0) {
            // A sprite that turns to the camera is lit from behind as well:
            // its light always comes from the front a little.
            if (!facing) {
                float ahead = dot(look.face, toLight);
                from = normalize(toLight + look.face * (max(abs(ahead), 0.5) - ahead));
            }

            // A bump never catches a light that is behind its surface, and
            // where it's flat this is just `direct`.
            if (look.bumped) {
                float bump = max(dot(look.normal, from), 0.0);
                direct = facing ? min(bump, direct * 8.0) : bump / dot(look.face, from);
            }
        }
        if (!facing) direct *= SpriteSideLight(light.positionRange.xyz);
        strength *= direct;

        float outer = light.directionOuter.w;
        if (outer > -1.5) {
            float inner = max(light.colorInner.w, outer + 0.0001);
            float cone = smoothstep(outer, inner, dot(-toLight, light.directionOuter.xyz));
            strength *= cone;
            reached *= cone;
        }

        float highlight = 0.0;
        if (look.specular > 0.0 && direct > 0.0) {
            vec3 halfway = from + toCamera;
            float aligned = max(dot(look.normal, halfway), 0.0) * inversesqrt(max(dot(halfway, halfway), 0.000001));
            highlight = reached * look.specular * pow(aligned, look.exponent) * min(direct * 8.0, 1.0);
        }

        if (uLightSteps > 0) {
            strength = floor(strength * float(uLightSteps) + 0.5) / float(uLightSteps);
            highlight = floor(highlight * float(uLightSteps) + 0.5) / float(uLightSteps);
        }

        if (strength > 0.0 || highlight > 0.0) {
            float shadow = LightShadow(light, toLight, normal, facing);
            strength *= shadow;
            highlight *= shadow;
        }

        total += light.colorInner.rgb * strength;
        highlights += light.colorInner.rgb * highlight;
    }

    if (applyWallAO) {
        float edges = GetWallAmbientOcclusion();
        total *= edges;
        highlights *= edges;
    }

    // A dark sector's own light can be below zero.
    return vec4(max(lit.rgb, vec3(0.0)) + surface * max(vLightTint, vec3(0.0)) * total + highlights * look.shine, lit.a);
}

// What of this pixel a material (.mat) keeps bright, `surface` being its
// texture's colour.
vec3 ReadGlow(int textureIndex, vec2 uv, bool repeatUV, vec2 duvdx, vec2 duvdy, vec3 surface) {
    if (textureIndex < 0 || textureIndex >= uTextureCount || textureRegions[textureIndex].mip.w < 0.5) return vec3(0.0);

    TextureRegion material = textureRegions[uTextureCount + int(textureRegions[textureIndex].mip.w) - 1];
    if (material.skyCap.z <= 0.0) return vec3(0.0);

    int map = int(material.skyCap.w) - 1;
    if (map >= 0) {
        vec2 localUV = repeatUV ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
        vec4 glow = SamplePicture(textureRegions[map], localUV, duvdx, duvdy);
        surface = glow.rgb * glow.a;
    }
    return surface * material.skyCap.z * max(vLightTint, vec3(0.0));
}

// Never darker than its glow: not by the sector, the distance or an edge. In
// the light a glow of 1 changes nothing.
vec4 ApplyGlow(vec4 lit, vec3 glow) {
    return vec4(max(lit.rgb, glow), lit.a);
}

vec3 LitModelNormal() {
    float lengthSquared = dot(vModelNormal, vModelNormal);
    if (lengthSquared < 0.000001) return vec3(0.0);

    // Two sided, as GetModelShade.
    vec3 normal = vModelNormal * inversesqrt(lengthSquared);
    return dot(normal, uCameraWorldPos - vWorldPos) < 0.0 ? -normal : normal;
}

vec4 ApplySurfaceMetaData(vec4 color) {
    if ((vSurfaceMetaData & SURFACE_META_SELECTED) != 0)
        color.rgb = mix(color.rgb, SELECTED_TINT_COLOR, SELECTED_TINT_STRENGTH);

    if ((vSurfaceMetaData & SURFACE_META_HOVERED) != 0)
        color.rgb = mix(color.rgb, HOVER_TINT_COLOR, HOVER_TINT_STRENGTH);

    return color;
}

// A sky surface's finished colour: no light, distance fade or edge shading.
// The piece/surface colour's alpha still hides it (alpha 0 = not drawn).
void DrawSkySurface(int textureIndex) {
    if (vColor.a < 0.1) discard;

    vec4 sky = SampleSkySurface(textureIndex) * vHookColor;
    FragColor = FinishWorldColor(ApplySurfaceMetaData(vec4(sky.rgb, vColor.a * sky.a)));
}

// ── Drawing shadows ─────────────────────────────────────────────────────────

uniform int uShadowPass; // 1: only depth is written, into uShadowAtlas

const float SHADOW_OPAQUE = 0.99; // RendererCoreShadows.cpp's OPAQUE_ALPHA

// Light goes through see-through colours, and through the holes in a picture.
bool BlocksLight() {
    int region = -1;
    vec2 uv = vec2(0.0);

    if (renderMode == RENDER_FLAT) { region = vFlatTextureIndex; uv = vFlatUV; }
    else if (renderMode == RENDER_WALL) { region = vTextureIndex; uv = vWallUV; }
    else if (renderMode == RENDER_SPRITE) { region = vSpriteTextureIndex; uv = vSpriteUV; }
    else if (renderMode == RENDER_MODEL) {
        if (uModelBaseColor.a < 0.5) return false;
        return uModelHasTexture == 0 || texture(uModelTexture, vModelUV).a * uModelBaseColor.a >= 0.5;
    }

    if (vColor.a < SHADOW_OPAQUE) return false;
    if (region < 0 || region >= uTextureCount || textureRegions[region].mip.z < 0.5) return true;
    if (renderMode != RENDER_SPRITE && (vSurfaceMetaData & SURFACE_META_SKY) != 0) return true;
    return SampleTexture(region, uv, renderMode != RENDER_SPRITE).a >= 0.5;
}

#define BLOB_TEXTURE -2 // vSpriteTextureIndex: the round shadow under a Blob sprite or model

void main() {
    if (uShadowPass != 0) {
        if (!BlocksLight()) discard;
        FragColor = vec4(0.0);
        MaskColor = vec4(0.0);
        return;
    }

    MaskColor = vec4(float(vShaderMask & 255) / 255.0, 0.0, 0.0, 1.0);

    if (renderMode == RENDER_FLAT) {
        if ((vSurfaceMetaData & SURFACE_META_SKY) != 0) {
            DrawSkySurface(vFlatTextureIndex);
            return;
        }

        vec2 dx = dFdx(vFlatUV), dy = dFdy(vFlatUV);
        vec2 uv = ShiftByHeight(vFlatTextureIndex, vFlatUV, dx, dy, vLightNormal.xyz);
        vec4 texColor = SampleTextureGrad(vFlatTextureIndex, uv, true, dx, dy);
        Look look = ReadLook(vFlatTextureIndex, uv, true, dx, dy, vLightNormal.xyz);
        vec3 glow = ReadGlow(vFlatTextureIndex, uv, true, dx, dy, texColor.rgb);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyGlow(AddLights(ApplyLighting(texColor * vColor * vHookColor, false), texColor.rgb, vLightNormal.xyz, false, look), glow)));
        return;
    }
    else if (renderMode == RENDER_WALL) {
        if ((vSurfaceMetaData & SURFACE_META_SKY) != 0) {
            DrawSkySurface(vTextureIndex);
            return;
        }

        vec2 dx = dFdx(vWallUV), dy = dFdy(vWallUV);
        vec2 uv = ShiftByHeight(vTextureIndex, vWallUV, dx, dy, vLightNormal.xyz);
        vec4 texColor = SampleTextureGrad(vTextureIndex, uv, true, dx, dy);
        Look look = ReadLook(vTextureIndex, uv, true, dx, dy, vLightNormal.xyz);
        vec3 glow = ReadGlow(vTextureIndex, uv, true, dx, dy, texColor.rgb);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyGlow(AddLights(ApplyLighting(texColor * vColor * vHookColor, true), texColor.rgb, vLightNormal.xyz, true, look), glow)));
        return;
    }
    else if (renderMode == RENDER_SPRITE) {
        if (vSpriteTextureIndex == BLOB_TEXTURE) {
            float edge = length(vSpriteUV * 2.0 - 1.0);
            float alpha = vColor.a * (1.0 - smoothstep(0.35, 1.0, edge));
            if (alpha < 0.004) discard;
            FragColor = vec4(vec3(0.0), alpha);
            return;
        }

        vec2 dx = dFdx(vSpriteUV), dy = dFdy(vSpriteUV);
        vec4 texColor = SampleTextureGrad(vSpriteTextureIndex, vSpriteUV, false, dx, dy);
        Look look = ReadLook(vSpriteTextureIndex, vSpriteUV, false, dx, dy, vLightNormal.xyz);
        vec3 glow = ReadGlow(vSpriteTextureIndex, vSpriteUV, false, dx, dy, texColor.rgb);

        if (texColor.a < 0.1) discard;

        FragColor = FinishWorldColor(ApplySurfaceMetaData(ApplyGlow(AddLights(ApplyLighting(texColor * vColor * vHookColor, false), texColor.rgb, vLightNormal.xyz, false, look), glow)));
        return;
    }
    else if (renderMode == RENDER_MODEL) {
        vec4 texColor = uModelHasTexture != 0 ? texture(uModelTexture, vModelUV) : vec4(1.0);
        vec4 color = texColor * uModelBaseColor;

        if (color.a < 0.1) discard;

        vec4 lit = ApplyLighting(vec4(color.rgb * vColor.rgb * vHookColor.rgb * GetModelShade(), color.a * vHookColor.a), false);
        FragColor = FinishWorldColor(ApplySurfaceMetaData(AddLights(lit, color.rgb, LitModelNormal(), false, PLAIN_LOOK)));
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