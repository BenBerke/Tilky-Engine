#version 430 core

#define RENDER_WALL 0
#define RENDER_FLAT 1
#define RENDER_SPRITE 2
#define RENDER_COLLIDER 4
#define RENDER_MODEL 5
#define RENDER_ENTITY_MARKER 6
#define RENDER_EDITOR_GIZMO 7
#define RENDER_GATEWAY 8

// Entity marker quad, in pixels from its centre to an edge: a ring of radius
// 6 and 2 wide, plus a pixel to fade out. Same value in Rendering.fs.glsl.
#define ENTITY_MARKER_HALF_SIZE 8.0

// Collision Sphere debug view stuff
#define SIDECOUNT_SINGLE 0
#define SIDECOUNT_45 1
#define SIDECOUNT_90 2

#define COLLIDER_BOX_VERTEX_COUNT 24
#define COLLIDER_SPHERE_SEGMENTS 24
#define COLLIDER_SPHERE_VERTEX_COUNT (COLLIDER_SPHERE_SEGMENTS * 6)
#define COLLIDER_VERTICES_PER_COLLIDER COLLIDER_SPHERE_VERTEX_COUNT

#define SLOPE_PLUS_X 0
#define SLOPE_MINUS_X 1
#define SLOPE_PLUS_Z 2
#define SLOPE_MINUS_Z 3

// Sprite.flags.x bits (RendererCoreScene.cpp).
#define SPRITE_STATIC 1
#define SPRITE_SIZE_FROM_TEXTURE 2
#define SPRITE_BLOB 4
#define BLOB_TEXTURE -2 // vSpriteTextureIndex, as in Rendering.fs.glsl

struct Sprite {
    vec4 positionSize;
    vec4 color;

    ivec4 textureIndices0; // N, NE, E, SE
    ivec4 textureIndices1; // S, SW, W, NW

    vec4 data;
// data.x = sprite width (a multiplier of the picture's width with SPRITE_SIZE_FROM_TEXTURE)
// data.y = sideCount
// data.z = facing.x (rotation's local +Z on the map)
// data.w = facing.z

    vec4 rotation;
// Quaternion layout: x, y, z, w

    ivec4 flags;
// flags.x = SPRITE_STATIC | SPRITE_SIZE_FROM_TEXTURE bits
// positionSize.w = sprite height (a multiplier of the picture's height with SPRITE_SIZE_FROM_TEXTURE)
// flags.y = SurfaceMetaData flags of the owning entity
// flags.z = the owning entity's Object State (0 for particles and stains)

    vec4 light; // as Wall.light
};

struct Wall {
    vec4 startEnd;
    vec4 color;
    vec4 heights;
    vec4 data;
//data.x = texture region/index;
//data.y = 0.0 seen from the front sector, 1.0 from the back, 2.0 from both
//         (middle textures in openings, walls outside every sector);
//data.z = texture anchor height (world height of V = 0);
//data.w = SurfaceMetaData flags of this piece;
    vec4 data2;
// data2.xy = texture offset in map units
// data2.zw = independent X/Y UV scale (1.0 = normal)

    vec4 data3;
// data3.x = flip texture X (0.0 or 1.0)
// data3.y = flip texture Y (0.0 or 1.0)
// data3.z = distance from the wall's start to this piece's start
// data3.w = length of the whole wall (a piece can cover only part of it)

    ivec4 info;
// info.x = the wall's Object State
// info.y = Shader Mask (bits 0-7) and Draw Only To Mask (bit 8)
// info.z = the level wall's index (the automap's seen pass)
// info.w = culling key (IsWallPieceCulled)

    vec4 light;
// light.rgb = the colour before the sector's light, which Lights shine on
// light.w = the light list (Rendering.fs.glsl), -1 for none
};

struct FlatTriangle {
    vec4 a;
    vec4 b;
    vec4 c;
    vec4 color;
    vec4 data;
};

struct Sector {
    vec4 floorData;
// floorData.x = offset into sectorFloors
// floorData.y = floor count

    vec4 bounds;
// bounds = minX, minY, maxX, maxY of the sector's flat triangles in map XY.
// Slopes are measured from its edges (GetSlopeOffset).
};

struct SectorFloor {
    vec4 heights;
// heights.x = floor base height
// heights.y = ceiling base height

    vec4 slopeData;
// slopeData.x = floor slope direction
// slopeData.y = floor slope gradient (height gained per unit)
// slopeData.z = ceiling slope direction
// slopeData.w = ceiling slope gradient

    vec4 floorColor;
    vec4 ceilingColor;

    vec4 textureData;
// textureData.x = floor texture region index
// textureData.y = ceiling texture region index
// textureData.z = floor SurfaceMetaData flags
// textureData.w = ceiling SurfaceMetaData flags

    vec4 textureOffsets;
// textureOffsets.xy = floor texture offset in map units
// textureOffsets.zw = ceiling texture offset in map units

    vec4 textureFlip;
// textureFlip.xy = floor flip X/Y (0.0 or 1.0)
// textureFlip.zw = ceiling flip X/Y (0.0 or 1.0)

    vec4 textureScales;
// textureScales.xy = floor X/Y UV scale (1.0 = normal)
// textureScales.zw = ceiling X/Y UV scale (1.0 = normal)

    ivec4 info;
// info.x = the floor layer's Object State

    vec4 floorTint;
    vec4 ceilingTint;
// The colours before the sector's light, as Wall.light.rgb. The layer's light
// list has the layer's own index.
};

struct Collider {
    vec4 positionType;
    vec4 scale;
};

// Must match OpenGLRendererInternal::GpuModelInstance (OpenGL.hpp).
struct ModelInstance {
    mat4 model;
    mat3 normalMatrix;
    vec4 color;
// color.rgb = sector light
// color.a = SurfaceMetaData flags of the owning entity
    ivec4 info;
// info.x = the owning entity's Object State
    vec4 light; // as Wall.light
};

layout(std430, binding = 0) readonly buffer WallBuffer {
    Wall walls[];
};

layout(std430, binding = 1) readonly buffer FlatTriangleBuffer {
    FlatTriangle flatTriangles[];
};

layout(std430, binding = 2) readonly buffer SpriteBuffer {
    Sprite sprites[];
};

layout(std430, binding = 3) readonly buffer ModelInstanceBuffer {
    ModelInstance modelInstances[];
};

layout(std430, binding = 4) readonly buffer SectorBuffer {
    Sector sectors[];
};

// Same layout as the fragment shader's; data.zw = image size in pixels.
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

layout(std430, binding = 6) readonly buffer ColliderBuffer {
    Collider colliders[];
};

layout(std430, binding = 7) readonly buffer SectorFloorBuffer {
    SectorFloor sectorFloors[];
};

layout(std430, binding = 8) readonly buffer EntityMarkerBuffer {
    vec4 entityMarkers[]; // xyz = position
};

// One runtime editor gizmo (RendererGpu::GpuEditorGizmo). Facing arrow:
// a = origin, b = unit direction. Frustum edge (a beam): a = one end, b = the
// other. Their triangles are made here (RenderEditorGizmoVertex).
struct EditorGizmo {
    vec4 a;
    vec4 b;
};

layout(std430, binding = 9) readonly buffer EditorGizmoBuffer {
    EditorGizmo editorGizmos[];
};

// RENDER_EDITOR_GIZMO: 0 draws arrows (90 vertices each), 1 beams (36 each),
// from editorGizmos[uGizmoFirst]. Widths are in screen pixels: a radius is
// depth along uGizmoForward from uGizmoEye * uGizmoWorldPerPixel * pixels / 2.
uniform int uGizmoKind;
uniform int uGizmoFirst;
uniform vec3 uGizmoEye;
uniform vec3 uGizmoForward;
uniform float uGizmoWorldPerPixel;

// Visibility culling for walls, by sector index: non-zero = the sector is
// visible from this view (RendererCore::sectorVisible). Walls are built on
// the GPU for the whole level once a frame (WallBuild.cs.glsl), so each
// view drops its hidden ones here. Read only while uCullWalls is 1.
layout(std430, binding = 15) readonly buffer SectorVisibleBuffer {
    uint sectorVisible[];
};
uniform int uCullWalls;

// Bones of the models being drawn: three vec4 each, the top rows of the matrix
// from the mesh to where the bone puts it (ModelBone). 10 and 11 are also
// WallBuild.cs.glsl's, which binds its own.
layout(std430, binding = 10) readonly buffer ModelBoneBuffer {
    vec4 modelBones[];
};

// The mesh's vertices: the four bones each follows and how much, two 16-bit
// numbers per part (ModelVertexSkin).
layout(std430, binding = 11) readonly buffer ModelSkinBuffer {
    uvec4 modelSkin[];
};
// The mesh's first bone in modelBones, or -1 when it has none and
// uModelLocal places it whole.
uniform int uModelFirstBone;

// Model vertices. Every other mode is procedural and leaves these disabled.
layout(location = 0) in vec3 aModelPosition;
layout(location = 1) in vec3 aModelNormal;
layout(location = 2) in vec2 aModelUV;

uniform mat4 uView;
uniform mat4 uProjection;
uniform int renderMode;
uniform vec3 uCameraWorldPos;
uniform vec2 uViewportSize; // pixels

// Seconds the game has run (real seconds in the editor's view) and since the
// last frame. Only the project's vertex shader (Vertex() below) reads them.
uniform float uTime;
// 0: the normal draw, which leaves out Draw Only To Mask objects. 1: the draw
// of only those, after everything else (OpenGL/Vulkan DrawSceneGeometry).
uniform int uMaskPass;
// Bits: 1 = walls, 2 = floors and ceilings are drawn from both sides
// (RendererCore::DrawnBackfaces). 0, the default: back faces are culled.
uniform int uNoBackfaceCulling;
uniform float uDeltaTime;

// Model draw: first instance of the current batch, and the node transform
// (plus unit-box normalization) of the mesh being drawn.
uniform int uModelInstanceOffset;

// Flat draw: first triangle of the current run. Play mode draws only the
// visible sectors' runs of the flat triangle buffer.
uniform int uFlatInstanceOffset;
uniform mat4 uModelLocal;
uniform mat3 uModelLocalNormal;

// A view through a gateway keeps only what is in front of the exit wall:
// dot(vec4(world, 1), uClipPlane) >= 0, a hair behind it so what touches the
// wall reaches the opening's edges. Walls on the exit wall's line are left
// out instead. Not a gateway view: (0, 0, 0, 1).
uniform vec4 uClipPlane;

// How near the exit wall's line a wall's ends must be to be left out.
#define GATEWAY_EXIT_LINE 0.01

// Gateway box: corners 0-3 the opening on its wall (bottom start, bottom
// end, top end, top start), 4-7 the same a little behind it. uGatewayFarDepth
// puts it on the far plane (reverse Z: depth 0).
uniform vec4 uGatewayCorners[8];
uniform int uGatewayFarDepth;

out vec2 vWallUV;
out vec2 vFlatUV;

flat out int vTextureIndex;
flat out int vFlatTextureIndex;
flat out vec4 vColor;
// A vertex shader's colour (VertexData.color), blended across the shape like
// any corner value; vColor is one colour per shape. White without one.
out vec4 vHookColor;

// SurfaceMetaData flags of the wall piece / floor / ceiling / entity being drawn.
flat out int vSurfaceMetaData;

// The object's Shader Mask (bits 0-7) and Draw Only To Mask (bit 8), for the
// mask post shaders read (SurfaceMask). 0 for everything else.
flat out int vShaderMask;
#define SHADER_MASK_ONLY 256

// The wall piece being drawn (its index in the wall buffer), for the
// automap's seen pass (WallSeen.fs.glsl). Vulkan builds it only into that
// pass's pipeline (WALL_SEEN_PASS), since validation flags an output the
// fragment shader doesn't read.
#if !defined(TILKY_VULKAN) || defined(WALL_SEEN_PASS)
#define HAS_WALL_INDEX 1
flat out int vWallIndex;
#endif

out vec2 vSpriteUV;
flat out int vSpriteTextureIndex;

out vec3 vWorldPos;
out vec2 vSurfaceCoord;
flat out vec2 vSurfaceSize;

out vec3 vModelNormal;
out vec2 vModelUV;

// For Lights (Rendering.fs.glsl's AddLights). xyz = the way the surface faces,
// 0 = no fixed side (a camera-facing sprite, see vSpriteFace) and for models, which use
// vModelNormal; w = its light list, -1 for none.
flat out vec4 vLightNormal;
// A Sprite that turns to the camera: the way to the camera on the map, which
// is the side of it that shows. 0 for everything else, particles too.
flat out vec2 vSpriteFace;
// The surface's colour before the sector's light.
out vec3 vLightTint;
uniform int uLightListCount; // 0 = the level has no lit Light

// What the project's vertex shader (Vertex(), near the end) is told about the
// corner being drawn. The draw functions below fill them in; hookKind stays -1
// for what it never sees (colliders, gizmos, markers, gateway boxes, walls
// left out of a gateway view).
int hookKind;
int hookState;
bool hookCeiling;
vec3 hookNormal;

uniform int uTextureCount;

// Texture pixels per world unit at scale 1 (project setting).
uniform float uTexelsPerUnit;

// World size of one repeat for a missing texture, so UVs stay finite.
const float FALLBACK_TILE_SIZE = 32.0;
const float PI = 3.14159265359;

// World units one repeat of the texture covers at scale 1: its pixel size
// over texels per unit, so it keeps its aspect ratio.
vec2 GetTextureTileSize(int textureIndex) {
    if (textureIndex < 0 || textureIndex >= uTextureCount) return vec2(FALLBACK_TILE_SIZE);

    vec2 pixels = textureRegions[textureIndex].data.zw;
    if (pixels.x < 0.5 || pixels.y < 0.5) return vec2(FALLBACK_TILE_SIZE);

    return pixels / max(uTexelsPerUnit, 0.01);
}

vec3 ToRenderWorld(vec3 entityWorld) {
    return vec3(
    entityWorld.x,
    entityWorld.z,
    entityWorld.y
    );
}

vec2 SafeNormalize2(vec2 value, vec2 fallback) {
    float lenSq = dot(value, value);

    if (lenSq < 0.000001) {
        return fallback;
    }

    return value * inversesqrt(lenSq);
}

float SignedAngle(vec2 from, vec2 to) {
    float crossValue = from.x * to.y - from.y * to.x;
    float dotValue = dot(from, to);

    return atan(crossValue, dotValue);
}

float NormalizeAnglePositive(float angle) {
    angle = mod(angle, PI * 2.0);

    if (angle < 0.0) {
        angle += PI * 2.0;
    }

    return angle;
}

int GetSpriteTextureIndex(Sprite sprite, int slot) {
    if (slot < 4) {
        return sprite.textureIndices0[slot];
    }

    return sprite.textureIndices1[slot - 4];
}

int Pick8WaySpriteSlot(vec2 spriteForward, vec2 toCamera) {
    float angle = SignedAngle(spriteForward, toCamera);
    angle = NormalizeAnglePositive(angle);

    return int(floor((angle + PI / 8.0) / (PI / 4.0))) % 8;
}

int Pick4WaySpriteSlot(vec2 spriteForward, vec2 toCamera) {
    float angle = SignedAngle(spriteForward, toCamera);
    angle = NormalizeAnglePositive(angle);

    int quadrant = int(floor((angle + PI / 4.0) / (PI / 2.0))) % 4;

    if (quadrant == 0) return 0; // N
    if (quadrant == 1) return 2; // E
    if (quadrant == 2) return 4; // S

    return 6; // W
}

int SelectSpriteTextureIndex(Sprite sprite, vec3 spriteWorldPos) {
    int sideCount = int(sprite.data.y);

    if (sideCount == SIDECOUNT_SINGLE) {
        return sprite.textureIndices0.x;
    }

    vec2 spriteForward = SafeNormalize2(sprite.data.zw, vec2(0.0, 1.0));
    vec2 toCamera = SafeNormalize2(
    uCameraWorldPos.xz - spriteWorldPos.xz,
    spriteForward
    );

    int slot = 0;

    if (sideCount == SIDECOUNT_90) {
        slot = Pick4WaySpriteSlot(spriteForward, toCamera);
    }
    else if (sideCount == SIDECOUNT_45) {
        slot = Pick8WaySpriteSlot(spriteForward, toCamera);
    }

    return GetSpriteTextureIndex(sprite, slot);
}

vec3 GetBoxCorner(vec3 center, vec3 halfSize, int index) {
    return center + vec3(
    (index & 1) != 0 ? halfSize.x : -halfSize.x,
    (index & 2) != 0 ? halfSize.y : -halfSize.y,
    (index & 4) != 0 ? halfSize.z : -halfSize.z
    );
}

vec3 GetBoxVertex(Collider collider, int localVertex) {
    const int edgeIndices[24] = int[24](
    0, 1,
    1, 3,
    3, 2,
    2, 0,

    4, 5,
    5, 7,
    7, 6,
    6, 4,

    0, 4,
    1, 5,
    2, 6,
    3, 7
    );

    vec3 center = collider.positionType.xyz;
    vec3 halfSize = collider.scale.xyz * 0.5;

    if (localVertex >= COLLIDER_BOX_VERTEX_COUNT) {
        return center;
    }

    return GetBoxCorner(center, halfSize, edgeIndices[localVertex]);
}

vec3 GetSphereVertex(Collider collider, int localVertex) {
    vec3 center = collider.positionType.xyz;

    float radius = collider.scale.x;

    int ringVertexCount = COLLIDER_SPHERE_SEGMENTS * 2;

    int ring = localVertex / ringVertexCount;
    int ringLocal = localVertex % ringVertexCount;

    int segment = ringLocal / 2;
    bool secondPoint = (ringLocal & 1) != 0;

    float t = float(segment + (secondPoint ? 1 : 0)) / float(COLLIDER_SPHERE_SEGMENTS);
    float angle = t * PI * 2.0;

    float c = cos(angle);
    float s = sin(angle);

    // A capsule's upright rings split at the middle: the top half rises to
    // the upper cap, the bottom half sinks to the lower one, and the segment
    // crossing the split draws the straight side. Zero for a sphere.
    float capOffset = collider.scale.w;
    float verticalShift = s >= -0.0001 ? capOffset : -capOffset;

    if (ring == 0) return center + vec3(c * radius, s * radius + verticalShift, 0.0);
    if (ring == 1) return center + vec3(c * radius, 0.0, s * radius);

    return center + vec3(0.0, c * radius + (c >= -0.0001 ? capOffset : -capOffset), s * radius);
}

void RenderColliderVertex() {
    int colliderIndex = gl_VertexID / COLLIDER_VERTICES_PER_COLLIDER;
    int localVertex = gl_VertexID % COLLIDER_VERTICES_PER_COLLIDER;

    Collider collider = colliders[colliderIndex];

    // Spheres and capsules (types 0 and 2) are round; boxes are type 1.
    bool isRound = abs(collider.positionType.w - 1.0) > 0.5;

    vec3 worldPosition;

    // Some lines of a mesh: which ones is in scale, see BuildGpuColliders.
    // Past the last, every vertex is the same point.
    if (collider.positionType.w > 2.5) {
        int count = int(collider.scale.y + 0.5);
        int line = localVertex / 2;
        Collider ends = colliders[int(collider.scale.x + 0.5) + min(line, count - 1)];
        worldPosition = line < count && localVertex % 2 == 1 ? ends.scale.xyz : ends.positionType.xyz;
        vColor = vec4(0.4, 1.0, 0.4, 1.0);
    }
    else {
        worldPosition = isRound
        ? GetSphereVertex(collider, localVertex)
        : GetBoxVertex(collider, localVertex);

        vColor = isRound
        ? vec4(0.2, 0.8, 1.0, 1.0)
        : vec4(1.0, 0.8, 0.2, 1.0);
    }

    vWorldPos = worldPosition;
    vSurfaceCoord = vec2(0.0);
    vSurfaceSize = vec2(1.0);

    gl_Position = uProjection * uView * vec4(worldPosition, 1.0);
}

// A screen-facing quad of ENTITY_MARKER_HALF_SIZE pixels around each
// entity's position. vSpriteUV runs -1..1 across it for the fragment shader.
void RenderEntityMarkerVertex() {
    const vec2 CORNERS[6] = vec2[](
        vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
        vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0)
    );

    vec3 position = entityMarkers[gl_VertexID / 6].xyz;
    vec2 corner = CORNERS[gl_VertexID % 6];

    // The whole quad sits at the centre's depth, so a marker on a floor would
    // lose its lower half to the floor sloping away from the camera. Pulled
    // two marker sizes toward the camera to clear it.
    vec4 clip = uProjection * uView * vec4(position, 1.0);
    float worldPerPixel = 2.0 * abs(clip.w) / (uViewportSize.y * uProjection[1][1]);
    vec3 toCamera = uCameraWorldPos - position;
    float cameraDistance = length(toCamera);

    if (cameraDistance > 0.0001) {
        position += toCamera / cameraDistance * min(4.0 * ENTITY_MARKER_HALF_SIZE * worldPerPixel, cameraDistance * 0.5);
        clip = uProjection * uView * vec4(position, 1.0);
    }

    clip.xy += corner * ENTITY_MARKER_HALF_SIZE * 2.0 / uViewportSize * clip.w;

    vColor = vec4(1.0, 1.0, 1.0, 220.0 / 255.0);
    vSpriteUV = corner;

    vWorldPos = position;
    vSurfaceCoord = vec2(0.0);
    vSurfaceSize = vec2(1.0);

    gl_Position = clip;
}

vec3 GetYawOnlySpriteRight(vec3 spriteWorldPos) {
    vec2 toCamera = uCameraWorldPos.xz - spriteWorldPos.xz;

    if (dot(toCamera, toCamera) < 0.000001) {
        return vec3(1.0, 0.0, 0.0);
    }

    toCamera = normalize(toCamera);

    // The camera's screen right: LookAt's cross(forward, up) with forward =
    // -toCamera. The opposite sign drew every billboard mirrored, which also
    // swapped the left and right views of directional sprites.
    return vec3(toCamera.y, 0.0, -toCamera.x);
}

vec3 RotateByQuaternion(vec3 value, vec4 quaternion) {
    float lengthSquared = dot(quaternion, quaternion);

    if (lengthSquared < 0.000001) {
        return value;
    }

    vec4 normalizedQuaternion = quaternion * inversesqrt(lengthSquared);
    vec3 quaternionVector = normalizedQuaternion.xyz;

    return value + 2.0 * cross(
    quaternionVector,
    cross(quaternionVector, value) +
    normalizedQuaternion.w * value
    );
}

void renderSprite() {
    Sprite sprite = sprites[gl_InstanceID];

    vec3 spriteWorldPos = sprite.positionSize.xyz;

    float spriteHeight = sprite.positionSize.w;
    float spriteWidth = sprite.data.x;

    int textureIndex = SelectSpriteTextureIndex(sprite, spriteWorldPos);

    // Entity sprites: the Transform's scale times this view's picture size,
    // as MapQueries::SpriteWorldSize works it out on the CPU.
    if ((sprite.flags.x & SPRITE_SIZE_FROM_TEXTURE) != 0) {
        vec2 pictureSize = GetTextureTileSize(textureIndex);
        spriteWidth *= pictureSize.x;
        spriteHeight *= pictureSize.y;
    }

    float halfWidth = spriteWidth * 0.5;

    float side;
    float heightT;
    vec2 uv;

    if (gl_VertexID == 0) {
        side = -1.0;
        heightT = 0.0;
        uv = vec2(0.0, 1.0);
    }
    else if (gl_VertexID == 1) {
        side = -1.0;
        heightT = 1.0;
        uv = vec2(0.0, 0.0);
    }
    else if (gl_VertexID == 2) {
        side = 1.0;
        heightT = 0.0;
        uv = vec2(1.0, 1.0);
    }
    else {
        side = 1.0;
        heightT = 1.0;
        uv = vec2(1.0, 0.0);
    }

    vec3 bottomCenter = spriteWorldPos;

    vec3 spriteRight;
    vec3 spriteUp;

    if ((sprite.flags.x & SPRITE_STATIC) != 0) {
        spriteRight = RotateByQuaternion(
        vec3(1.0, 0.0, 0.0),
        sprite.rotation
        );

        spriteUp = RotateByQuaternion(
        vec3(0.0, 1.0, 0.0),
        sprite.rotation
        );
    }
    else {
        spriteRight = GetYawOnlySpriteRight(spriteWorldPos);
        spriteUp = vec3(0.0, 1.0, 0.0);
    }

    vec3 worldPos =
    bottomCenter +
    spriteRight * side * halfWidth +
    spriteUp * heightT * spriteHeight;

    vSpriteUV = uv;
    vSpriteTextureIndex = (sprite.flags.x & SPRITE_BLOB) != 0 ? BLOB_TEXTURE : textureIndex;
    vColor = sprite.color;
    vSurfaceMetaData = sprite.flags.y;
    vLightTint = sprite.light.rgb;
    vLightNormal = vec4(0.0, 0.0, 0.0, sprite.light.w);

    hookKind = 2; // VERTEX_SPRITE
    hookState = sprite.flags.z;
    vShaderMask = sprite.flags.w;
    hookNormal = normalize(cross(spriteRight, spriteUp));
    // A flat picture is lit on the side being looked at. One that turns to the
    // camera is lit as a round body, by where the light stands around it.
    if ((sprite.flags.x & SPRITE_STATIC) != 0)
        vLightNormal.xyz = dot(hookNormal, uCameraWorldPos - spriteWorldPos) < 0.0 ? -hookNormal : hookNormal;
    else if ((sprite.flags.x & SPRITE_SIZE_FROM_TEXTURE) != 0) {
        vec2 toCamera = uCameraWorldPos.xz - spriteWorldPos.xz;
        if (dot(toCamera, toCamera) > 0.000001) vSpriteFace = normalize(toCamera);
    }

    vWallUV = vec2(0.0);
    vFlatUV = vec2(0.0);

    vTextureIndex = -1;
    vFlatTextureIndex = -1;

    vWorldPos = worldPos;
    vSurfaceCoord = uv;
    vSurfaceSize = bottomCenter.xz; // where it stands, for its shadows (LightShadow)

    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
}

float GetSlopeOffset(
vec2 worldXZ,
vec4 sectorBounds,
int slopeDirection,
float slopeStrength
) {
    if (slopeStrength == 0.0) return 0.0;

    switch (slopeDirection) {
        case SLOPE_PLUS_X:
        return (worldXZ.x - sectorBounds.x) * slopeStrength;

        case SLOPE_MINUS_X:
        return (sectorBounds.z - worldXZ.x) * slopeStrength;

        case SLOPE_PLUS_Z:
        return (worldXZ.y - sectorBounds.y) * slopeStrength;

        case SLOPE_MINUS_Z:
        return (sectorBounds.w - worldXZ.y) * slopeStrength;
    }

    return 0.0;
}

// The camera's world position, from the view matrix (in a view through a
// gateway, the camera on the far side).
vec3 ViewCameraPosition() {
    return -transpose(mat3(uView)) * uView[3].xyz;
}

void renderFlat() {
    FlatTriangle triangle = flatTriangles[uFlatInstanceOffset + gl_InstanceID];

    vec4 point =
    gl_VertexID == 0
    ? triangle.a
    : gl_VertexID == 1
    ? triangle.b
    : triangle.c;

    int sectorIndex = int(triangle.data.x);
    int floorIndex = int(triangle.data.y);
    int surfaceType = int(triangle.data.z);

    Sector sector = sectors[sectorIndex];

    int packedFloorIndex =
    int(sector.floorData.x) + floorIndex;

    SectorFloor sectorFloor =
    sectorFloors[packedFloorIndex];

    bool isCeiling = surfaceType == 1;

    float baseHeight;
    int slopeDirection;
    float slopeStrength;

    if (isCeiling) {
        baseHeight = sectorFloor.heights.y;
        slopeDirection = int(sectorFloor.slopeData.z);
        slopeStrength = sectorFloor.slopeData.w;

        vColor = sectorFloor.ceilingColor;
        vFlatTextureIndex = int(sectorFloor.textureData.y);
        vSurfaceMetaData = int(sectorFloor.textureData.w);
    }
    else {
        baseHeight = sectorFloor.heights.x;
        slopeDirection = int(sectorFloor.slopeData.x);
        slopeStrength = sectorFloor.slopeData.y;

        vColor = sectorFloor.floorColor;
        vFlatTextureIndex = int(sectorFloor.textureData.x);
        vSurfaceMetaData = int(sectorFloor.textureData.z);
    }

    // Backface culling: a floor is seen only from above, a ceiling only
    // from below. The plane's height under the camera decides (slopes are
    // planes, so this holds past the sector's edges too), so it doesn't
    // depend on the triangles' winding and is the same on both renderers.
    vec3 cameraPosition = ViewCameraPosition();
    float planeUnderCamera = baseHeight + GetSlopeOffset(cameraPosition.xz, sector.bounds, slopeDirection, slopeStrength);
    if ((uNoBackfaceCulling & 2) == 0 && (isCeiling ? cameraPosition.y >= planeUnderCamera : cameraPosition.y <= planeUnderCamera)) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    point.z = baseHeight + GetSlopeOffset(
    point.xy,
    sector.bounds,
    slopeDirection,
    slopeStrength
    );

    vTextureIndex = -1;
    vSpriteTextureIndex = -1;

    vec2 textureOffset = isCeiling
    ? sectorFloor.textureOffsets.zw
    : sectorFloor.textureOffsets.xy;

    vec2 textureScale = isCeiling
    ? sectorFloor.textureScales.zw
    : sectorFloor.textureScales.xy;

    vec2 textureFlip = isCeiling
    ? sectorFloor.textureFlip.zw
    : sectorFloor.textureFlip.xy;

    // Match wall UV behaviour: scale, then flip, then offset.
    // Map X/Y correspond to world X/Z. A scale of 2.0 doubles repeats.
    vec2 tileSize = GetTextureTileSize(vFlatTextureIndex);
    vec2 uv = (point.xy / tileSize) * textureScale;

    if (textureFlip.x > 0.5) uv.x = -uv.x;
    if (textureFlip.y > 0.5) uv.y = -uv.y;

    // Keep UVs unwrapped; the fragment shader repeats the atlas texture.
    vFlatUV = uv + textureOffset / tileSize;

    vWallUV = vec2(0.0);
    vSpriteUV = vec2(0.0);

    vec3 worldPos = vec3(point.x, point.z, point.y);

    hookKind = 1; // VERTEX_FLAT
    hookState = sectorFloor.info.x;
    vShaderMask = sectorFloor.info.y;
    hookCeiling = isCeiling;
    hookNormal = isCeiling ? vec3(0.0, -1.0, 0.0) : vec3(0.0, 1.0, 0.0);

    // Across the slope, unlike hookNormal.
    vec3 up = vec3(0.0, 1.0, 0.0);
    if (slopeDirection == SLOPE_PLUS_X) up.x = -slopeStrength;
    else if (slopeDirection == SLOPE_MINUS_X) up.x = slopeStrength;
    else if (slopeDirection == SLOPE_PLUS_Z) up.z = -slopeStrength;
    else if (slopeDirection == SLOPE_MINUS_Z) up.z = slopeStrength;
    vLightNormal = vec4(normalize(isCeiling ? -up : up), float(packedFloorIndex));
    vLightTint = isCeiling ? sectorFloor.ceilingTint.rgb : sectorFloor.floorTint.rgb;

    vWorldPos = worldPos;
    vSurfaceCoord = point.xy;
    vSurfaceSize = vec2(1.0);

    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
}

// V grows downward from the anchor on both faces, so a texture reads
// upright whichever side the wall is seen from.
float GetWallV(float height, float anchorHeight, float tileHeight) {
    return (anchorHeight - height) / tileHeight;
}

// A wall piece's culling key (info.w): front and back sector index + 1 in
// the low and high 16 bits, 0 for none. Hidden when no sector of it is
// visible, as RendererCore::IsWallCulled decides on the CPU.
bool IsWallPieceCulled(int key) {
    if (uCullWalls == 0 || key == 0) return false;

    int front = key & 0xFFFF;
    int back = (key >> 16) & 0xFFFF;

    if (front > 0 && sectorVisible[front - 1] != 0u) return false;
    if (back > 0 && sectorVisible[back - 1] != 0u) return false;
    return true;
}

void renderWall() {
    Wall wall = walls[gl_InstanceID];

    if (IsWallPieceCulled(wall.info.w)) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    vec2 wallStart2D = wall.startEnd.xy;
    vec2 wallEnd2D = wall.startEnd.zw;

    // In a view through a gateway, the wall it is looked out of.
    if (abs(dot(vec4(wallStart2D.x, 0.0, wallStart2D.y, 1.0), uClipPlane)) < GATEWAY_EXIT_LINE &&
        abs(dot(vec4(wallEnd2D.x, 0.0, wallEnd2D.y, 1.0), uClipPlane)) < GATEWAY_EXIT_LINE) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    // Heights are stored per end of the wall so a piece can follow a
    // sloped floor or ceiling instead of being a flat-topped quad.
    // heights.xy = bottom/top at the start point
    // heights.zw = bottom/top at the end point
    float bottomStartHeight = wall.heights.x;
    float topStartHeight = wall.heights.y;
    float bottomEndHeight = wall.heights.z;
    float topEndHeight = wall.heights.w;

    float wallLength = length(wallEnd2D - wallStart2D);

    float textureAnchorHeight = wall.data.z;

    vec2 tileSize = GetTextureTileSize(int(wall.data.x));

    // The anchor stays a single world height, so the texture keeps a
    // constant vertical alignment and the sloped edges just cut it.
    float bottomStartV = GetWallV(bottomStartHeight, textureAnchorHeight, tileSize.y);
    float topStartV = GetWallV(topStartHeight, textureAnchorHeight, tileSize.y);
    float bottomEndV = GetWallV(bottomEndHeight, textureAnchorHeight, tileSize.y);
    float topEndV = GetWallV(topEndHeight, textureAnchorHeight, tileSize.y);

    // U runs along the whole wall, so the pieces of a wall cut at a slope
    // crossing line up. Like Doom's sidedefs, it starts at the end on the
    // viewer's left, so a texture never reads mirrored: from the back side
    // (the one the normal (-dir.y, dir.x) points to) that is the wall's
    // start, from the front its end. The camera decides the side, so a
    // middle texture seen from both reads right from both.
    // WallPieces::SeenFromFront / WallUAlong mirror this on the CPU.
    vec3 cameraPosition = ViewCameraPosition();
    vec2 wallDirection = wallEnd2D - wallStart2D;
    vec2 wallNormal = vec2(-wallDirection.y, wallDirection.x);
    bool seenFromFront = dot(cameraPosition.xz - wallStart2D, wallNormal) < 0.0;

    // Backface culling: a piece facing the front sector is seen only from
    // the front, one facing the back only from the back. Done here, not by
    // the rasteriser, as every piece has the same winding and two-sided
    // pieces (data.y 2) are drawn in the same call.
    if ((uNoBackfaceCulling & 1) == 0 && wall.data.y < 1.5 && seenFromFront != (wall.data.y < 0.5)) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    float wholeLength = wall.data3.w;
    float startAlong = seenFromFront ? wholeLength - wall.data3.z : wall.data3.z;
    float endAlong = seenFromFront ? startAlong - wallLength : startAlong + wallLength;

    float leftU = startAlong / tileSize.x;
    float rightU = endAlong / tileSize.x;

    vec2 uvOffset = wall.data2.xy / tileSize;

    vec3 bottomLeft = vec3(
    wallStart2D.x,
    bottomStartHeight,
    wallStart2D.y
    );

    vec3 topLeft = vec3(
    wallStart2D.x,
    topStartHeight,
    wallStart2D.y
    );

    vec3 bottomRight = vec3(
    wallEnd2D.x,
    bottomEndHeight,
    wallEnd2D.y
    );

    vec3 topRight = vec3(
    wallEnd2D.x,
    topEndHeight,
    wallEnd2D.y
    );

    vec3 positions[6] = vec3[6](
    bottomLeft,
    topLeft,
    bottomRight,

    bottomRight,
    topLeft,
    topRight
    );

    vec2 uvs[6] = vec2[6](
    vec2(leftU, bottomStartV),
    vec2(leftU, topStartV),
    vec2(rightU, bottomEndV),

    vec2(rightU, bottomEndV),
    vec2(leftU, topStartV),
    vec2(rightU, topEndV)
    );

    float startHeight = max(topStartHeight - bottomStartHeight, 0.0);
    float endHeight = max(topEndHeight - bottomEndHeight, 0.0);

    float wallHeight = max(max(startHeight, endHeight), 0.0001);

    float leftX = wall.data3.z;
    float rightX = wall.data3.z + wallLength;

    vec2 surfaceCoords[6] = vec2[6](
    vec2(leftX, 0.0),
    vec2(leftX, startHeight),
    vec2(rightX, 0.0),

    vec2(rightX, 0.0),
    vec2(leftX, startHeight),
    vec2(rightX, endHeight)
    );

    vec3 worldPos = positions[gl_VertexID];

    // Scale the repeat rate independently on each axis.
    // A scale of 2.0 gives twice as many repeats on that axis.
    vec2 uv = uvs[gl_VertexID] * wall.data2.zw;

    if (wall.data3.x > 0.5) uv.x = -uv.x;
    if (wall.data3.y > 0.5) uv.y = -uv.y;

    // Apply the offset last so scaling/flipping does not change it.
    vWallUV = uv + uvOffset;
    vFlatUV = vec2(0.0);
    vSpriteUV = vec2(0.0);

    vTextureIndex = int(wall.data.x);
    vFlatTextureIndex = -1;
    vSpriteTextureIndex = -1;
    vColor = wall.color;
    vSurfaceMetaData = int(wall.data.w);
#ifdef HAS_WALL_INDEX
    vWallIndex = wall.info.z; // the level wall the piece is part of
#endif

    hookKind = 0; // VERTEX_WALL
    hookState = wall.info.x;
    vShaderMask = wall.info.y;
    // The side the camera is on.
    vec2 facing = normalize(seenFromFront ? -wallNormal : wallNormal);
    hookNormal = vec3(facing.x, 0.0, facing.y);
    vLightNormal = vec4(hookNormal, wall.light.w);
    vLightTint = wall.light.rgb;

    vWorldPos = worldPos;
    vSurfaceCoord = surfaceCoords[gl_VertexID];
    vSurfaceSize = vec2(max(wall.data3.w, 0.0001), wallHeight);

    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
}

void renderModel() {
    ModelInstance instance = modelInstances[uModelInstanceOffset + gl_InstanceID];

    // Inverse transpose on both levels keeps normals correct under
    // nonuniform scale. Normalized per fragment.
    vec3 localPosition;
    vec3 localNormal;

    if (uModelFirstBone >= 0) {
        uvec4 skin = modelSkin[gl_VertexID];
        uvec4 bones = uvec4(skin.x & 0xFFFFu, skin.x >> 16, skin.y & 0xFFFFu, skin.y >> 16);
        vec4 weights = vec4(unpackUnorm2x16(skin.z), unpackUnorm2x16(skin.w));

        vec4 row0 = vec4(0.0);
        vec4 row1 = vec4(0.0);
        vec4 row2 = vec4(0.0);
        for (int i = 0; i < 4; ++i) {
            if (weights[i] <= 0.0) continue;
            int bone = (uModelFirstBone + int(bones[i])) * 3;
            row0 += modelBones[bone] * weights[i];
            row1 += modelBones[bone + 1] * weights[i];
            row2 += modelBones[bone + 2] * weights[i];
        }

        vec4 corner = vec4(aModelPosition, 1.0);
        localPosition = vec3(dot(row0, corner), dot(row1, corner), dot(row2, corner));

        // The cofactors: the inverse transpose but for its length.
        vec3 side = cross(row1.xyz, row2.xyz);
        localNormal = vec3(dot(side, aModelNormal), dot(cross(row2.xyz, row0.xyz), aModelNormal), dot(cross(row0.xyz, row1.xyz), aModelNormal));
        if (dot(row0.xyz, side) < 0.0) localNormal = -localNormal;
        localNormal = normalize(localNormal + vec3(0.0, 1e-20, 0.0));
    }
    else {
        localPosition = (uModelLocal * vec4(aModelPosition, 1.0)).xyz;
        localNormal = uModelLocalNormal * aModelNormal;
    }

    vec4 worldPos = instance.model * vec4(localPosition, 1.0);
    vModelNormal = instance.normalMatrix * localNormal;
    vModelUV = aModelUV;

    vColor = vec4(instance.color.rgb, 1.0);
    vSurfaceMetaData = int(instance.color.a);

    hookKind = 3; // VERTEX_MODEL
    hookState = instance.info.x;
    vShaderMask = instance.info.y;
    hookNormal = vModelNormal;
    vLightNormal = vec4(0.0, 0.0, 0.0, instance.light.w);
    vLightTint = instance.light.rgb;

    vWallUV = vec2(0.0);
    vFlatUV = vec2(0.0);
    vSpriteUV = vec2(0.0);

    vTextureIndex = -1;
    vFlatTextureIndex = -1;
    vSpriteTextureIndex = -1;

    vWorldPos = worldPos.xyz;
    vSurfaceCoord = vec2(0.0);
    vSurfaceSize = vec2(1.0);

    gl_Position = uProjection * uView * worldPos;
}

// Runtime editor facing arrows and camera frustum edges, as
// RendererCoreScene.cpp's AddFacingArrow / AddBeam used to build them on the
// CPU: same sizes, triangles, colours and light (keep the two in step).
const float GIZMO_PI = 3.14159265358979;
const int GIZMO_SIDES = 6;
const float GIZMO_ARROW_LENGTH = 20.0;
const float GIZMO_ARROW_HEAD_LENGTH = 6.0;
const float GIZMO_ARROW_SHAFT_PIXELS = 18.0;
const float GIZMO_ARROW_HEAD_PIXELS = 45.0;
const float GIZMO_ARROW_MAX_SHAFT_RADIUS = 0.9;
const float GIZMO_ARROW_MAX_HEAD_RADIUS = 2.0;
const vec3 GIZMO_ARROW_COLOR = vec3(1.0, 0.82, 0.1);
const float GIZMO_BEAM_PIXELS = 10.0;
const float GIZMO_BEAM_MAX_RADIUS = 0.4;
const vec3 GIZMO_BEAM_COLOR = vec3(1.0, 0.3, 0.85);
const float GIZMO_LINE_PIXELS = 2.0; // beams with a colour (b.w): as wide at any distance

float GizmoRadius(vec3 point, float pixels, float maxRadius) {
    float depth = max(dot(point - uGizmoEye, uGizmoForward), 0.05);
    return min(depth * uGizmoWorldPerPixel * pixels * 0.5, maxRadius);
}

void GizmoBasis(vec3 axis, out vec3 u, out vec3 v) {
    vec3 helper = abs(axis.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    u = normalize(cross(axis, helper));
    v = cross(axis, u);
}

vec3 GizmoRadial(vec3 u, vec3 v, float side) {
    float angle = 2.0 * GIZMO_PI * side / float(GIZMO_SIDES);
    return u * cos(angle) + v * sin(angle);
}

void RenderEditorGizmoVertex() {
    bool beam = uGizmoKind == 1;
    int perGizmo = beam ? 36 : 90;
    EditorGizmo gizmo = editorGizmos[uGizmoFirst + gl_VertexID / perGizmo];

    int local = gl_VertexID % perGizmo;
    int trianglesPerSide = beam ? 2 : 5;
    float side = float(local / (trianglesPerSide * 3));
    int triangle = (local / 3) % trianglesPerSide;
    int corner = local % 3;

    vec3 position = vec3(0.0);
    vec3 normal = vec3(0.0, 1.0, 0.0);
    vec3 color = beam ? GIZMO_BEAM_COLOR : GIZMO_ARROW_COLOR;

    if (beam) {
        vec3 a = gizmo.a.xyz;
        vec3 b = gizmo.b.xyz;
        vec3 span = b - a;

        if (dot(span, span) > 1e-6) {
            bool line = gizmo.b.w > 0.5;
            float pixels = line ? GIZMO_LINE_PIXELS : GIZMO_BEAM_PIXELS;
            float maxRadius = line ? 1e6 : GIZMO_BEAM_MAX_RADIUS;
            float startRadius = GizmoRadius(a, pixels, maxRadius);
            float endRadius = GizmoRadius(b, pixels, maxRadius);
            vec3 axis = normalize(span);
            vec3 start = a - axis * startRadius;
            vec3 end = b + axis * endRadius;

            vec3 u, v;
            GizmoBasis(axis, u, v);
            vec3 radial0 = GizmoRadial(u, v, side);
            vec3 radial1 = GizmoRadial(u, v, side + 1.0);
            normal = GizmoRadial(u, v, side + 0.5);

            vec3 start0 = start + radial0 * startRadius;
            vec3 start1 = start + radial1 * startRadius;
            vec3 end0 = end + radial0 * endRadius;
            vec3 end1 = end + radial1 * endRadius;

            if (triangle == 0) position = corner == 0 ? start0 : corner == 1 ? start1 : end1;
            else position = corner == 0 ? start0 : corner == 1 ? end1 : end0;
        }
        else {
            // Too short to draw: nothing (every corner in one place).
            position = a;
        }
    }
    else {
        vec3 origin = gizmo.a.xyz;
        vec3 direction = gizmo.b.xyz;

        vec3 u, v;
        GizmoBasis(direction, u, v);

        vec3 headBase = origin + direction * (GIZMO_ARROW_LENGTH - GIZMO_ARROW_HEAD_LENGTH);
        vec3 tip = origin + direction * GIZMO_ARROW_LENGTH;

        // One size for the whole arrow, measured at its middle.
        vec3 middle = origin + direction * (GIZMO_ARROW_LENGTH * 0.5);
        float shaftRadius = GizmoRadius(middle, GIZMO_ARROW_SHAFT_PIXELS, GIZMO_ARROW_MAX_SHAFT_RADIUS);
        float headRadius = GizmoRadius(middle, GIZMO_ARROW_HEAD_PIXELS, GIZMO_ARROW_MAX_HEAD_RADIUS);
        float headSlope = headRadius / GIZMO_ARROW_HEAD_LENGTH;

        vec3 radial0 = GizmoRadial(u, v, side);
        vec3 radial1 = GizmoRadial(u, v, side + 1.0);
        vec3 radialMid = GizmoRadial(u, v, side + 0.5);

        vec3 shaftBack0 = origin + radial0 * shaftRadius;
        vec3 shaftBack1 = origin + radial1 * shaftRadius;
        vec3 shaftFront0 = headBase + radial0 * shaftRadius;
        vec3 shaftFront1 = headBase + radial1 * shaftRadius;
        vec3 headEdge0 = headBase + radial0 * headRadius;
        vec3 headEdge1 = headBase + radial1 * headRadius;

        if (triangle == 0) {        // shaft side
            position = corner == 0 ? shaftBack0 : corner == 1 ? shaftBack1 : shaftFront1;
            normal = radialMid;
        }
        else if (triangle == 1) {   // shaft side
            position = corner == 0 ? shaftBack0 : corner == 1 ? shaftFront1 : shaftFront0;
            normal = radialMid;
        }
        else if (triangle == 2) {   // back cap
            position = corner == 0 ? origin : corner == 1 ? shaftBack1 : shaftBack0;
            normal = -direction;
        }
        else if (triangle == 3) {   // head side
            position = corner == 0 ? headEdge0 : corner == 1 ? headEdge1 : tip;
            normal = normalize(radialMid + direction * headSlope);
        }
        else {                      // head base
            position = corner == 0 ? headBase : corner == 1 ? headEdge1 : headEdge0;
            normal = -direction;
        }
    }

    // Fixed light, so shapes and directions read at a glance.
    vec3 lightDirection = normalize(vec3(0.4, 1.0, 0.3));
    float light = 0.45 + 0.55 * max(0.0, dot(normal, lightDirection));

    // A line is one flat colour (RendererGpu::GpuEditorGizmo::b.w).
    if (beam && gizmo.b.w > 0.5) {
        int packedColor = int(gizmo.b.w + 0.5) - 1;
        color = vec3(float(packedColor & 255), float((packedColor >> 8) & 255), float((packedColor >> 16) & 255)) / 255.0;
        light = 1.0;
    }

    vColor = vec4(color * light, 1.0);

    vWorldPos = position;
    vSurfaceCoord = vec2(0.0);
    vSurfaceSize = vec2(1.0);

    gl_Position = uProjection * uView * vec4(position, 1.0);
}

// Six faces of the box around a gateway's opening, two triangles each.
void RenderGatewayVertex() {
    const int INDICES[36] = int[36](
        0, 1, 2, 0, 2, 3, // front: the opening itself
        4, 6, 5, 4, 7, 6, // back
        0, 4, 5, 0, 5, 1, // bottom
        3, 2, 6, 3, 6, 7, // top
        0, 3, 7, 0, 7, 4, // start side
        1, 5, 6, 1, 6, 2  // end side
    );

    vec3 worldPos = uGatewayCorners[INDICES[gl_VertexID]].xyz;

    vColor = vec4(0.0, 0.0, 0.0, 1.0);
    vWorldPos = worldPos;
    vSurfaceCoord = vec2(0.0);
    vSurfaceSize = vec2(1.0);

    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
    if (uGatewayFarDepth != 0) gl_Position.z = 0.0;
}

// ============================================================================
// The project's vertex shader
// ============================================================================
// A Shader file that defines Vertex() (PostShaders.hpp) replaces the function
// between the two markers: Renderer.SetVertexShader, or Project Settings'
// default. The engine has built the corner already; Vertex() may move it and
// change its texture place and colour, then it's projected as before. The
// user's file also defines TILKY_VERTEX_HOOK, so without one main() skips the
// call and this program draws exactly as it did before.

#define VERTEX_WALL 0
#define VERTEX_FLAT 1
#define VERTEX_SPRITE 2
#define VERTEX_MODEL 3

struct VertexData {
    vec3 position; // the corner in the world (Y up); move it
    vec3 normal;   // the way the surface faces (walls and sprites: towards the camera)
    vec2 uv;       // texture place: walls/flats in texture repeats, sprites 0..1, models the mesh's
    vec4 color;    // tint with the sector's light in it, alpha (called again with the plain tint for Lights)
    int kind;      // VERTEX_WALL, VERTEX_FLAT, VERTEX_SPRITE or VERTEX_MODEL
    int state;     // Object State of the wall, floor layer or entity it belongs to
    bool ceiling;  // a flat that is a ceiling
};

// @TILKY_VERTEX_HOOK_BEGIN@
void Vertex(inout VertexData v) {}
// @TILKY_VERTEX_HOOK_END@

#ifdef TILKY_VERTEX_HOOK
void ApplyVertexHook() {
    if (hookKind < 0) return;

    VertexData v;
    v.position = vWorldPos;
    v.normal = hookNormal;
    v.uv = hookKind == VERTEX_WALL ? vWallUV
         : hookKind == VERTEX_FLAT ? vFlatUV
         : hookKind == VERTEX_SPRITE ? vSpriteUV
         : vModelUV;
    v.color = vColor;
    v.kind = hookKind;
    v.state = hookState;
    v.ceiling = hookCeiling;

    // What Lights shine on, and what glows, goes through it too, as the
    // colour, so a tint it gives also tints them.
    VertexData tint = v;
    tint.color.rgb = vLightTint;
    Vertex(tint);
    vLightTint = tint.color.rgb;

    Vertex(v);

    vWorldPos = v.position;
    // Per corner: blended through vHookColor, as vColor (flat) would give the
    // whole shape one corner's colour, a different corner on each backend.
    vHookColor = v.color;
    vColor = vec4(1.0);
    if (hookKind == VERTEX_WALL) vWallUV = v.uv;
    else if (hookKind == VERTEX_FLAT) vFlatUV = v.uv;
    else if (hookKind == VERTEX_SPRITE) vSpriteUV = v.uv;
    else {
        vModelUV = v.uv;
        vModelNormal = v.normal;
    }

    gl_Position = uProjection * uView * vec4(v.position, 1.0);
}
#endif

void main() {
    vSurfaceMetaData = 0;
    vHookColor = vec4(1.0);
    vShaderMask = 0;
    vLightNormal = vec4(0.0, 0.0, 0.0, -1.0);
    vSpriteFace = vec2(0.0);
    vLightTint = vec3(0.0);
#ifdef HAS_WALL_INDEX
    vWallIndex = 0;
#endif

    hookKind = -1;
    hookState = 0;
    hookCeiling = false;
    hookNormal = vec3(0.0, 1.0, 0.0);

    if (renderMode == RENDER_FLAT) renderFlat();
    else if (renderMode == RENDER_WALL) renderWall();
    else if (renderMode == RENDER_SPRITE) renderSprite();
    else if (renderMode == RENDER_COLLIDER) RenderColliderVertex();
    else if (renderMode == RENDER_MODEL) renderModel();
    else if (renderMode == RENDER_ENTITY_MARKER) RenderEntityMarkerVertex();
    else if (renderMode == RENDER_EDITOR_GIZMO) RenderEditorGizmoVertex();
    else if (renderMode == RENDER_GATEWAY) RenderGatewayVertex();
    else gl_Position = vec4(2.0, 2.0, 0.0, 1.0);

#ifdef TILKY_VERTEX_HOOK
    ApplyVertexHook();
#endif

    // Draw Only To Mask objects only in the mask pass, everything else only
    // outside it: the rest go to a point off screen, which draws nothing.
    bool worldMode = renderMode == RENDER_FLAT || renderMode == RENDER_WALL || renderMode == RENDER_SPRITE || renderMode == RENDER_MODEL;
    if (worldMode && ((vShaderMask & SHADER_MASK_ONLY) != 0) != (uMaskPass != 0)) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);

    gl_ClipDistance[0] = dot(vec4(vWorldPos, 1.0), uClipPlane);
}