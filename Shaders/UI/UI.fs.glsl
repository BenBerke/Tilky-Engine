#version 430 core

in vec2 vUV;

uniform vec4 uColor;
uniform int uUseTexture;

uniform sampler2DArray uAtlas; // one layer per atlas page
uniform int uTextureIndex;
uniform int uTextureCount;

struct TextureRegion {
    vec4 uvRect;
    vec4 data;
    vec4 skyCap; // RendererGpu::GPUTextureRegion::skyCap
    // x = the first mip level's entry (textureRegions[uTextureCount + x]), y = level count.
    vec4 mip;
};

layout(std430, binding = 5) readonly buffer TextureRegionBuffer {
    TextureRegion textureRegions[];
};

// As Rendering.fs.glsl's. The atlas has one level: each texture keeps its own mip chain beside it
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
vec4 SampleAtlasGrad(TextureRegion region, vec2 uv, vec2 duvdx, vec2 duvdy) {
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

layout(location = 0) out vec4 FragColor;
// The shader mask (see Rendering.fs.glsl): only reached for UI drawn under the
// post shaders while one reads it.
layout(location = 1) out vec4 MaskColor;

// The sprite's owner's Shader Mask (bits 0-7) and Draw Only To Mask (bit 8),
// 0 for UI not drawn under the post shaders. uMaskGhost: Draw Only To Mask
// sprites drawn faded (the editor, no post shader reading the mask).
uniform int uShaderMask;
uniform int uMaskGhost;

vec4 SampleAtlas(int textureIndex, vec2 uv) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) {
        return vec4(1.0, 0.0, 1.0, 1.0); // magenta = invalid texture
    }

    TextureRegion region = textureRegions[textureIndex];

    if (region.data.x < 0.5) {
        return vec4(1.0, 0.0, 1.0, 1.0); // magenta = unloaded texture
    }

    return SampleAtlasGrad(region, clamp(uv, vec2(0.0), vec2(1.0)), dFdx(uv), dFdy(uv));
}

void main() {
    vec4 baseColor = vec4(1.0);

    if (uUseTexture == 1) {
        baseColor = SampleAtlas(uTextureIndex, vUV);

        if (baseColor.a < 0.1) {
            discard;
        }
    }

    FragColor = baseColor * uColor;
    MaskColor = vec4(float(uShaderMask & 255) / 255.0, 0.0, 0.0, 1.0);

    if ((uShaderMask & 256) != 0)
        FragColor = uMaskGhost != 0 ? vec4(mix(FragColor.rgb, vec3(0.6, 0.7, 1.0), 0.5), FragColor.a * 0.35) : vec4(0.0);
}