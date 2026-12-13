#version 430 core

// The level's sky (SkySettings, Headers/Objects/Sky.hpp), drawn behind everything.
//
// World directions: Front = +Z, Right = -X, Up = +Y. Azimuth is measured like
// camera yaw: atan(x, z), 0 at Front, +90 at Left (+X).

in vec2 vNdc;
out vec4 FragColor;

// Matches SkyMode. -1 = nothing usable to draw, show the fallback color.
const int SKY_NONE = -1;
const int SKY_CUBEMAP = 0;
const int SKY_EQUIRECTANGULAR = 1;
const int SKY_CYLINDER = 2;

uniform int skyMode = SKY_NONE;

// Camera basis and projection, so every pixel gets its exact view ray.
uniform vec3 cameraForward;
uniform vec3 cameraRight;
uniform vec3 cameraUp;
uniform float tanHalfFovY;
uniform float aspect;

uniform float rotation;      // radians, sky yaw (rotation + spin)
uniform float horizonOffset; // radians, positive raises the horizon

uniform vec3 tint;           // 0..1
uniform vec3 fallbackColor;  // 0..1

// Cylinder: the colour above the strip, the average of the image's top rows
// (RendererCore::GetSkyCapColor), like UZDoom's sky cap. a = their alpha.
uniform vec4 skyCapColor;

// Cubemap: quarter turns clockwise applied to the Up and Down images, for
// packs made with another orientation.
uniform int upFaceTurns;
uniform int downFaceTurns;

// Equirectangular and Cylinder.
uniform sampler2D skyTexture;
uniform vec2 skyTextureSize; // pixels

// Cubemap, one sampler per SkyFace.
uniform sampler2D faceRight;
uniform sampler2D faceLeft;
uniform sampler2D faceUp;
uniform sampler2D faceDown;
uniform sampler2D faceFront;
uniform sampler2D faceBack;

const float PI = 3.14159265358979323846;
const float TWO_PI = PI * 2.0;
const float HALF_PI = PI * 0.5;

// Cylinder: how far from the strip's top towards the zenith the fade into
// skyCapColor runs before it is solid.
const float CAP_FADE = 0.3;
const int CAP_BLUR_TAPS = 16;

float Azimuth(vec3 direction) {
    // atan(0, 0) is undefined; straight up or down any azimuth will do.
    if (abs(direction.x) + abs(direction.z) < 1e-12) return 0.0;
    return atan(direction.x, direction.z);
}

// The view direction rotated into sky space: spin about Y, then the horizon
// shifted by changing the elevation.
vec3 SkyDirection(vec3 direction) {
    float azimuth = Azimuth(direction) - rotation;
    float elevation = asin(clamp(direction.y, -1.0, 1.0)) - horizonOffset;
    elevation = clamp(elevation, -HALF_PI, HALF_PI);

    return vec3(cos(elevation) * sin(azimuth), sin(elevation), cos(elevation) * cos(azimuth));
}

vec4 SampleEquirectangular(vec3 direction) {
    vec3 sky = SkyDirection(direction);

    // Front in the middle of the image, reading left to right.
    vec2 uv = vec2(0.5 - Azimuth(sky) / TWO_PI, 0.5 - asin(clamp(sky.y, -1.0, 1.0)) / PI);

    // The u seam jumps from 1 to 0; keep the derivatives continuous across it.
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);
    duvdx.x -= floor(duvdx.x + 0.5);
    duvdy.x -= floor(duvdy.x + 0.5);

    // Towards the poles a row's pixels squeeze into ever less of the view, so
    // u races from pixel to pixel and the raw derivatives pick a tiny, blurred
    // mip. Measure u by the angle it really spans instead.
    float rowScale = sqrt(max(1.0 - sky.y * sky.y, 0.0));
    duvdx.x *= rowScale;
    duvdy.x *= rowScale;

    uv.x = fract(uv.x);
    uv.y = clamp(uv.y, 0.0, 1.0);

    return textureGrad(skyTexture, uv, duvdx, duvdy);
}

// Each face is seen from inside the cube, upright, reading left to right.
// Up has Front at its bottom edge, Down has Front at its top edge.
// Faces: 0 Right, 1 Left, 2 Up, 3 Down, 4 Front, 5 Back (SkyFace).
int CubeFace(vec3 d) {
    vec3 a = abs(d);
    if (a.x >= a.y && a.x >= a.z) return d.x < 0.0 ? 0 : 1;
    if (a.y >= a.z) return d.y > 0.0 ? 2 : 3;
    return d.z > 0.0 ? 4 : 5;
}

// Where `d` lands on `face`'s image. Also for directions just past the
// face's edge, so derivatives work out from neighbouring pixels' directions.
vec2 CubeFaceUV(vec3 d, int face) {
    if (face == 0) return vec2(0.5 - 0.5 * d.z / -d.x, 0.5 - 0.5 * d.y / -d.x); // Right (-X)
    if (face == 1) return vec2(0.5 + 0.5 * d.z / d.x, 0.5 - 0.5 * d.y / d.x);   // Left (+X)
    if (face == 2) return vec2(0.5 - 0.5 * d.x / d.y, 0.5 + 0.5 * d.z / d.y);   // Up
    if (face == 3) return vec2(0.5 - 0.5 * d.x / -d.y, 0.5 - 0.5 * d.z / -d.y); // Down
    if (face == 4) return vec2(0.5 - 0.5 * d.x / d.z, 0.5 - 0.5 * d.y / d.z);   // Front (+Z)
    return vec2(0.5 + 0.5 * d.x / -d.z, 0.5 - 0.5 * d.y / -d.z);                // Back (-Z)
}

// The image turned `turns` quarter turns clockwise: a point and a derivative.
vec2 TurnUV(vec2 uv, int turns) {
    for (int i = 0; i < (turns & 3); ++i) uv = vec2(uv.y, 1.0 - uv.x);
    return uv;
}

vec2 TurnGradient(vec2 g, int turns) {
    for (int i = 0; i < (turns & 3); ++i) g = vec2(g.y, -g.x);
    return g;
}

vec4 SampleCubemap(vec3 direction) {
    vec3 d = SkyDirection(direction);

    // The face images are separate textures, so the hardware's derivatives
    // jump at every face edge. Take them from the view directions instead,
    // which run smoothly across the edges, projected onto this pixel's face.
    vec3 ddx = dFdx(d);
    vec3 ddy = dFdy(d);

    int face = CubeFace(d);
    vec2 uv = CubeFaceUV(d, face);
    vec2 duvdx = CubeFaceUV(d + ddx, face) - uv;
    vec2 duvdy = CubeFaceUV(d + ddy, face) - uv;

    int turns = face == 2 ? upFaceTurns : (face == 3 ? downFaceTurns : 0);
    uv = TurnUV(uv, turns);
    duvdx = TurnGradient(duvdx, turns);
    duvdy = TurnGradient(duvdy, turns);
    uv = clamp(uv, 0.0, 1.0);

    if (face == 0) return textureGrad(faceRight, uv, duvdx, duvdy);
    if (face == 1) return textureGrad(faceLeft, uv, duvdx, duvdy);
    if (face == 2) return textureGrad(faceUp, uv, duvdx, duvdy);
    if (face == 3) return textureGrad(faceDown, uv, duvdx, duvdy);
    if (face == 4) return textureGrad(faceFront, uv, duvdx, duvdy);
    return textureGrad(faceBack, uv, duvdx, duvdy);
}

// DOOM's sky on a real cylinder around the camera: 1024 texture pixels around
// 360 degrees (a 256 wide sky repeats 4 times), and rows sized like DOOM's
// screen-tied sky: looking level, 200 rows fill the screen from top to bottom
// with row 100 on the horizon, whatever the FOV. Each pixel's own view ray
// picks its row, so the sky stays put in the world when the camera pitches.
// Above the strip it fades into skyCapColor, the average of the image's top
// rows, solid from 30% of the way from the strip's top to the zenith, as
// UZDoom caps its sky dome; below the horizon it repeats, like DOOM.
vec4 SampleCylinder(vec3 direction) {
    float azimuth = Azimuth(direction) - rotation;

    // Height on a cylinder of radius 1, i.e. tan(elevation). Near the poles
    // it grows huge, which only ever lands in the clamped or repeated rows.
    float height = direction.y / max(length(direction.xz), 1e-4);

    // The offset is an angle at the horizon, turned into rows.
    float rowsPerUnit = 100.0 / tanHalfFovY;
    float offsetRows = rowsPerUnit * tan(clamp(horizonOffset, -HALF_PI + 0.01, HALF_PI - 0.01));

    vec2 texel = vec2(-degrees(azimuth) * (1024.0 / 360.0), 100.0 - rowsPerUnit * height + offsetRows);
    vec2 size = max(skyTextureSize, vec2(1.0));
    texel.y = max(texel.y, 0.5); // stretch the top row's centre, no wrap bleed
    vec2 uv = texel / size;

    // Derivatives before wrapping, so the repeat seams don't pick a tiny mip.
    vec2 duvdx = dFdx(uv);
    vec2 duvdy = dFdy(uv);
    duvdx.x -= floor(duvdx.x + 0.5);
    duvdy.x -= floor(duvdy.x + 0.5);

    // The strip's top (row 0) as an elevation, then the fade above it.
    float elevation = atan(direction.y, length(direction.xz));
    float topElevation = atan((100.0 + offsetRows) / rowsPerUnit);
    float capElevation = mix(topElevation, HALF_PI, CAP_FADE);
    float cap = smoothstep(topElevation, max(capElevation, topElevation + 1e-4), elevation);

    // Above the strip only the top row is left, and it would streak into a
    // starburst; blur it sideways (only along the row, so the rows below
    // don't bleed in) as it fades. Inside the strip cap is 0: one sample.
    float spread = cap * 0.25; // of the image's width
    vec4 color = vec4(0.0);
    int taps = cap > 0.0 ? CAP_BLUR_TAPS : 1;
    for (int tap = 0; tap < taps; ++tap) {
        float offset = (float(tap) + 0.5) / float(taps) - 0.5;
        color += textureGrad(skyTexture, fract(uv + vec2(offset * spread, 0.0)), duvdx, duvdy);
    }
    color /= float(taps);

    // A select, not mix: right at the zenith the sample may not be a number.
    return cap >= 1.0 ? skyCapColor : mix(color, skyCapColor, cap);
}

void main() {
    if (skyMode == SKY_NONE) {
        FragColor = vec4(fallbackColor, 1.0);
        return;
    }

    float tanHalfFovX = tanHalfFovY * aspect;
    vec3 direction = normalize(
        cameraForward +
        vNdc.x * tanHalfFovX * cameraRight +
        vNdc.y * tanHalfFovY * cameraUp
    );

    vec4 color;
    if (skyMode == SKY_CUBEMAP) color = SampleCubemap(direction);
    else if (skyMode == SKY_CYLINDER) color = SampleCylinder(direction);
    else color = SampleEquirectangular(direction);

    // Transparent parts of the image show the fallback color.
    FragColor = vec4(mix(fallbackColor, color.rgb * tint, color.a), 1.0);
}
