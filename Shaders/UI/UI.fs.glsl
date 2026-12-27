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
    // w = 0, or a material's entry in the same list + 1 (uvRect.rgb = its colour).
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
// The shader mask (see Rendering.fs.glsl): only reached for UI drawn under the
// post shaders while one reads it.
layout(location = 1) out vec4 MaskColor;

// The sprite's owner's Shader Mask (bits 0-7) and Draw Only To Mask (bit 8),
// 0 for UI not drawn under the post shaders. uMaskGhost: Draw Only To Mask
// sprites drawn faded (the editor, no post shader reading the mask).
uniform int uShaderMask;
uniform int uMaskGhost;

// UISystem::ImageDraw. vUV is 0..1 across the rectangle, from its top left.
uniform vec2 uUVScale;
uniform vec2 uUVOffset;
uniform int uRepeat;
uniform int uFillMode;      // UIFillMode: 0 none, 1 horizontal, 2 vertical, 3 radial
uniform int uFillOrigin;    // UIFillOrigin: 0 left, 1 right, 2 bottom, 3 top
uniform int uFillClockwise;
uniform float uFillAmount;

bool InsideFill(vec2 at) {
    if (uFillMode == 1) return uFillOrigin == 1 ? at.x >= 1.0 - uFillAmount : at.x <= uFillAmount;
    if (uFillMode == 2) return uFillOrigin == 3 ? at.y <= uFillAmount : at.y >= 1.0 - uFillAmount;
    if (uFillMode != 3) return true;

    // Turns clockwise from the top (y goes down), then from the origin.
    vec2 ray = at - vec2(0.5);
    float turns = (ray.x == 0.0 && ray.y == 0.0) ? 0.0 : atan(ray.x, -ray.y) / 6.28318530718;
    float start = uFillOrigin == 3 ? 0.0 : (uFillOrigin == 1 ? 0.25 : (uFillOrigin == 2 ? 0.5 : 0.75));
    turns -= start;
    if (uFillClockwise == 0) turns = -turns;
    return fract(turns) < uFillAmount;
}

vec4 SampleAtlas(int textureIndex, vec2 uv) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) {
        return vec4(1.0, 0.0, 1.0, 1.0); // magenta = invalid texture
    }

    TextureRegion region = textureRegions[textureIndex];

    if (region.data.x < 0.5) {
        return vec4(1.0, 0.0, 1.0, 1.0); // magenta = unloaded texture
    }

    // Derivatives of the coordinates before they wrap: the jump between two
    // repeats would pick the smallest mip level along the seam.
    vec2 wrapped = uRepeat != 0 ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
    return SampleAtlasGrad(region, wrapped, dFdx(uv), dFdy(uv));
}

void main() {
    vec4 baseColor = vec4(1.0);

    if (uUseTexture == 1) {
        baseColor = SampleAtlas(uTextureIndex, vUV * uUVScale + uUVOffset);

        if (baseColor.a < 0.1) {
            discard;
        }
    }

    if (!InsideFill(vUV)) discard;

    FragColor = baseColor * uColor;
    MaskColor = vec4(float(uShaderMask & 255) / 255.0, 0.0, 0.0, 1.0);

    if ((uShaderMask & 256) != 0)
        FragColor = uMaskGhost != 0 ? vec4(mix(FragColor.rgb, vec3(0.6, 0.7, 1.0), 0.5), FragColor.a * 0.35) : vec4(0.0);
}