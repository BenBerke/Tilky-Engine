#version 430 core

in vec2 vUV;
in vec2 vScreen;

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
    // w = 0, or a material's entry in the same list + 1 (RendererGpu::GPUTextureRegion::mip).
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

// ── The light on a material ─────────────────────────────────────────────────
// A UI Sprite that shows a material is lit as a sprite in the level would be,
// hanging right in front of the camera (RendererCoreUILights.cpp).

uniform int uLit; // 0: drawn as it is
uniform vec3 uSectorLoss;
uniform vec2 uViewTan;
uniform int uLightCount;
uniform int uLightSteps;
// Three per light: xyz = where it is (right, up, ahead of the camera), w = range;
// rgb = colour * intensity, w = cosine of half the inner angle;
// xyz = the way a Spot faces, w = cosine of half the outer angle, -2 = Point.
uniform vec4 uLights[24];

const float UI_DISTANCE = 24.0; // RendererCore::UI_LIGHT_DISTANCE

vec4 ReadMap(int map, vec2 uv, vec2 duvdx, vec2 duvdy) {
    return SamplePicture(textureRegions[map], uRepeat != 0 ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0)), duvdx, duvdy);
}

// `picture` is the texture's colour. As ReadLook, AddLights and ReadGlow in
// Rendering.fs.glsl do for a sprite that turns to the camera.
vec3 LightMaterial(vec3 picture, vec2 uv, vec2 duvdx, vec2 duvdy) {
    TextureRegion material = textureRegions[uTextureCount + int(textureRegions[uTextureIndex].mip.w) - 1];
    vec3 tint = uColor.rgb;
    vec3 lit = max(picture * (tint - uSectorLoss), vec3(0.0));

    vec3 position = vec3(vScreen * uViewTan, 1.0) * UI_DISTANCE;
    vec3 face = vec3(0.0, 0.0, -1.0);
    vec3 normal = face;
    bool bumped = false;

    int map = int(material.data.x) - 1;
    if (map >= 0 && uLightCount > 0) {
        // The ways the picture's right and down go on the screen.
        vec2 dPdx = dFdx(position.xy), dPdy = dFdy(position.xy);
        float turn = dPdx.x * dPdy.y - dPdx.y * dPdy.x < 0.0 ? -1.0 : 1.0;
        vec2 right = (vec2(dPdy.y, -dPdy.x) * duvdx.x + vec2(-dPdx.y, dPdx.x) * duvdy.x) * turn;
        vec2 down = (vec2(dPdy.y, -dPdy.x) * duvdx.y + vec2(-dPdx.y, dPdx.x) * duvdy.y) * turn;
        float rightSize = dot(right, right), downSize = dot(down, down);
        if (rightSize > 0.0 && downSize > 0.0) {
            vec2 lean = clamp((ReadMap(map, uv, duvdx, duvdy).rg * 255.0 - 128.0) / 127.0, -1.0, 1.0);
            float outward = sqrt(max(1.0 - dot(lean, lean), 0.0025));
            lean *= material.data.yz;
            normal = normalize(vec3(right * inversesqrt(rightSize) * lean.x - down * inversesqrt(downSize) * lean.y, -outward));
            bumped = true;
        }
    }

    float specular = material.skyCap.y;
    vec3 toCamera = normalize(-position);
    vec3 total = vec3(0.0), highlights = vec3(0.0);

    for (int i = 0; i < uLightCount; ++i) {
        vec4 place = uLights[i * 3], color = uLights[i * 3 + 1], direction = uLights[i * 3 + 2];

        vec3 toLight = place.xyz - position;
        float distanceSquared = dot(toLight, toLight);
        float fade = 1.0 - distanceSquared / (place.w * place.w);
        if (fade <= 0.0) continue;
        toLight = distanceSquared > 0.0001 ? toLight * inversesqrt(distanceSquared) : face;

        float reached = fade * fade;
        if (direction.w > -1.5)
            reached *= smoothstep(direction.w, max(color.w, direction.w + 0.0001), dot(-toLight, direction.xyz));

        // Lit from behind as well: the light always comes from the front a little.
        float ahead = dot(face, toLight);
        vec3 from = normalize(toLight + face * (max(abs(ahead), 0.5) - ahead));
        float direct = bumped ? max(dot(normal, from), 0.0) / dot(face, from) : 1.0;

        float strength = reached * direct;
        float highlight = 0.0;
        if (specular > 0.0 && direct > 0.0) {
            vec3 halfway = from + toCamera;
            float aligned = max(dot(normal, halfway), 0.0) * inversesqrt(max(dot(halfway, halfway), 0.000001));
            highlight = reached * specular * pow(aligned, material.skyCap.x) * min(direct * 8.0, 1.0);
        }
        if (uLightSteps > 0) {
            strength = floor(strength * float(uLightSteps) + 0.5) / float(uLightSteps);
            highlight = floor(highlight * float(uLightSteps) + 0.5) / float(uLightSteps);
        }
        total += color.rgb * strength;
        highlights += color.rgb * highlight;
    }
    if (specular > 0.0 && material.mip.z > 0.5) {
        vec4 shine = ReadMap(int(material.mip.z) - 1, uv, duvdx, duvdy);
        highlights *= shine.rgb * shine.a;
    }
    lit += picture * tint * total + highlights;

    if (material.skyCap.z > 0.0) {
        vec3 glow = picture;
        if (material.skyCap.w > 0.5) {
            vec4 read = ReadMap(int(material.skyCap.w) - 1, uv, duvdx, duvdy);
            glow = read.rgb * read.a;
        }
        lit = max(lit, glow * material.skyCap.z * tint);
    }
    return lit;
}

void main() {
    vec4 baseColor = vec4(1.0);
    vec2 uv = vUV * uUVScale + uUVOffset;
    vec2 duvdx = dFdx(uv), duvdy = dFdy(uv);
    bool lit = uLit != 0 && uUseTexture == 1 && textureRegions[uTextureIndex].mip.w > 0.5;
    vec3 litColor = vec3(0.0);

    if (uUseTexture == 1) {
        baseColor = SampleAtlas(uTextureIndex, uv);
        if (lit) litColor = LightMaterial(baseColor.rgb, uv, duvdx, duvdy); // before the discard: it takes derivatives

        if (baseColor.a < 0.1) {
            discard;
        }
    }

    if (!InsideFill(vUV)) discard;

    FragColor = baseColor * uColor;
    if (lit) FragColor.rgb = litColor;
    MaskColor = vec4(float(uShaderMask & 255) / 255.0, 0.0, 0.0, 1.0);

    if ((uShaderMask & 256) != 0)
        FragColor = uMaskGhost != 0 ? vec4(mix(FragColor.rgb, vec3(0.6, 0.7, 1.0), 0.5), FragColor.a * 0.35) : vec4(0.0);
}