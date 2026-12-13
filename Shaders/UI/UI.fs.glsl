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
};

layout(std430, binding = 5) readonly buffer TextureRegionBuffer {
    TextureRegion textureRegions[];
};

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

    vec2 localUV = clamp(uv, vec2(0.0), vec2(1.0));

    vec2 atlasUV = mix(
    region.uvRect.xy,
    region.uvRect.zw,
    localUV
    );

    return texture(uAtlas, vec3(atlasUV, region.data.y));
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