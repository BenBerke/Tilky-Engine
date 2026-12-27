// Builds the wall pieces the renderer draws (Rendering.vs.glsl, renderWall)
// on the GPU, every frame, from the level's raw walls and sectors.
//
// The GLSL twin of WallPieces::Build (src/Map/WallPieces.cpp): any change
// there must be made here too. The CPU one stays the reference for
// gameplay, picking and export.
//
// No #version line: the renderer puts "#version 430 core" (OpenGL) or
// "#version 460" + TILKY_VULKAN (Vulkan) in front.
//
// Three passes over one dispatch each (uPass):
//   PASS_COUNT  one thread per wall: how many pieces it makes, into offsets[].
//   PASS_SCAN   one workgroup: offsets[] becomes each wall's first piece, and
//               the indirect draw gets the total.
//   PASS_WRITE  one thread per wall: its pieces, from its first one on.
// So the pieces come out in wall order, as the CPU build gives them.

layout(local_size_x = 64) in;

#define PASS_COUNT 0
#define PASS_SCAN 1
#define PASS_WRITE 2

#define MIN_WALL_HEIGHT 0.0001
#define ORPHAN_WALL_HEIGHT 32.0
#define MIN_T 0.0001
#define ANCHOR_TOLERANCE 0.01

// Planes one wall is cut by: a floor and a ceiling for each floor of both
// sectors. A wall with more is built on the CPU (WALL_PREBUILT).
#define MAX_PLANES 24

#define SIDE_FRONT 0
#define SIDE_BACK 1
#define SIDE_OPENING 2

#define FRONT_FLOOR 1
#define FRONT_CEILING 2
#define BACK_FLOOR 4
#define BACK_CEILING 8

#define SLOT_TOP 0
#define SLOT_BOTTOM 1
#define SLOT_MIDDLE 2

#define ANCHOR_AUTO 0
#define ANCHOR_TOP_EDGE 1
#define ANCHOR_BOTTOM_EDGE 2
#define ANCHOR_WORLD 3
#define ANCHOR_SECTOR_CEILING 4

// WallInput.build.z
#define WALL_HAS_MIDDLE 1
#define WALL_IS_PORTAL 2
#define WALL_PREBUILT 4

// RendererGpu::GpuWallInput.
struct WallInput {
    vec4 startEnd;              // start.xy, end.xy
    vec4 color;                 // the wall's colour
    vec4 surfaceColor[3];       // top, bottom, middle (WallSurface::color)
    vec4 surfaceOffsetScale[3]; // xy = shown frame's offset + scroll, zw = its scale
    ivec4 build;                // x = front sector index, y = back sector index (-1: none), z = WALL_* flags, w = wall length (float bits)
    ivec4 info;                 // x = Object State, y = Shader Mask (+256 Draw Only To Mask), z = SurfaceMetaData top | bottom << 8 | middle << 16,
                                // w = anchors top | bottom << 4 | middle << 8, flips from bit 12: topX, topY, bottomX, bottomY, middleX, middleY
    ivec4 textures;             // xyz = texture region of top, bottom, middle; w = culling key (front + 1) | (back + 1) << 16
    ivec4 prebuilt;             // WALL_PREBUILT: x = first piece in prebuiltPieces, y = count
};

// RendererGpu::GpuWallSector.
struct WallSector {
    vec4 bounds; // minX, minY, maxX, maxY of the flat triangles (WallPieces::SectorBounds)
    vec4 light;  // rgb = the sector's light 0..255, w = 1 when bounds are valid
    ivec4 floors; // x = first floor in sectorFloors, y = floor count
};

// Rendering.vs.glsl's SectorFloor (RendererGpu::GpuSectorFloor); only
// heights and slopeData are read here.
struct SectorFloor {
    vec4 heights;
    vec4 slopeData;
    vec4 floorColor;
    vec4 ceilingColor;
    vec4 textureData;
    vec4 textureOffsets;
    vec4 textureFlip;
    vec4 textureScales;
    ivec4 info;
    vec4 floorTint;
    vec4 ceilingTint;
};

// Rendering.vs.glsl's Wall (RendererGpu::GpuWall): one piece.
struct Wall {
    vec4 startEnd;
    vec4 color;
    vec4 heights;
    vec4 data;
    vec4 data2;
    vec4 data3;
    ivec4 info;
    vec4 light;
};

struct DrawCommand {
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
};

#ifdef TILKY_VULKAN
// GL_EXT_buffer_reference is enabled in the prefix the renderer adds.

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer WallInputRef { WallInput items[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer WallSectorRef { WallSector items[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer SectorFloorRef { SectorFloor items[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PrebuiltRef { Wall items[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) writeonly buffer PieceRef { Wall items[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) buffer OffsetRef { uint items[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) writeonly buffer CommandRef { DrawCommand command; };

layout(push_constant) uniform WallBuildPush {
    WallInputRef wallInputs;
    WallSectorRef wallSectors;
    SectorFloorRef sectorFloors;
    PrebuiltRef prebuiltPieces;
    PieceRef pieces;
    OffsetRef offsets;
    CommandRef command;
    int pass;
    int wallCount;
    int pieceCapacity;
    int fullbright;
    float wallContrast;
} pc;

#define WALL_INPUT(i) pc.wallInputs.items[i]
// Indices are clamped: a constant -1 in code that never runs (an orphan
// wall's missing sector) still stops some compilers.
#define WALL_SECTOR(i) pc.wallSectors.items[max(i, 0)]
#define SECTOR_FLOOR(i) pc.sectorFloors.items[i]
#define PREBUILT_PIECE(i) pc.prebuiltPieces.items[i]
#define PIECE(i) pc.pieces.items[i]
#define OFFSET(i) pc.offsets.items[i]
#define COMMAND pc.command.command
#define uPass pc.pass
#define uWallCount pc.wallCount
#define uPieceCapacity pc.pieceCapacity
#define uFullbright pc.fullbright
#define uWallContrast pc.wallContrast

#else

layout(std430, binding = 0) writeonly buffer PieceBuffer { Wall pieceItems[]; };
layout(std430, binding = 7) readonly buffer SectorFloorBuffer { SectorFloor sectorFloorItems[]; };
layout(std430, binding = 10) readonly buffer WallInputBuffer { WallInput wallInputItems[]; };
layout(std430, binding = 11) readonly buffer WallSectorBuffer { WallSector wallSectorItems[]; };
layout(std430, binding = 12) buffer OffsetBuffer { uint offsetItems[]; };
layout(std430, binding = 13) readonly buffer PrebuiltBuffer { Wall prebuiltItems[]; };
layout(std430, binding = 14) writeonly buffer CommandBuffer { DrawCommand commandItem; };

uniform int uPass;
uniform int uWallCount;
uniform int uPieceCapacity;
uniform int uFullbright;
uniform float uWallContrast;

#define WALL_INPUT(i) wallInputItems[i]
#define WALL_SECTOR(i) wallSectorItems[max(i, 0)]
#define SECTOR_FLOOR(i) sectorFloorItems[i]
#define PREBUILT_PIECE(i) prebuiltItems[i]
#define PIECE(i) pieceItems[i]
#define OFFSET(i) offsetItems[i]
#define COMMAND commandItem

#endif

// ---------------------------------------------------------------------------
// Heights (WallPieces::GetSurfaceHeight)
// ---------------------------------------------------------------------------

// WallPieces' GetSlopeOffset. `precise` keeps the GPU from fusing the
// multiply-add, so heights match the CPU's to the bit.
float SlopeOffset(vec2 point, int sectorIndex, int direction, float gradient) {
    WallSector sector = WALL_SECTOR(sectorIndex);
    if (sector.light.w < 0.5 || gradient == 0.0) return 0.0;

    precise float offset = 0.0;
    if (direction == 0) offset = (point.x - sector.bounds.x) * gradient;
    else if (direction == 1) offset = (sector.bounds.z - point.x) * gradient;
    else if (direction == 2) offset = (point.y - sector.bounds.y) * gradient;
    else if (direction == 3) offset = (sector.bounds.w - point.y) * gradient;
    return offset;
}

// A floor (ceiling false) or ceiling of floor layer `floorIndex` (absolute
// index into sectorFloors) at `point`.
float SurfaceHeight(int sectorIndex, int floorIndex, bool ceiling, vec2 point) {
    SectorFloor floorLayer = SECTOR_FLOOR(floorIndex);
    float base = ceiling ? floorLayer.heights.y : floorLayer.heights.x;
    int direction = int(ceiling ? floorLayer.slopeData.z : floorLayer.slopeData.x);
    float gradient = ceiling ? floorLayer.slopeData.w : floorLayer.slopeData.y;

    precise float height = base + SlopeOffset(point, sectorIndex, direction, gradient);
    return height;
}

vec2 PointAlong(vec2 start, vec2 end, float t) {
    precise vec2 point = vec2(start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t);
    return point;
}

bool HasSlope(int sectorIndex) {
    if (sectorIndex < 0) return false;
    WallSector sector = WALL_SECTOR(sectorIndex);
    for (int i = 0; i < sector.floors.y; ++i) {
        SectorFloor floorLayer = SECTOR_FLOOR(sector.floors.x + i);
        if (floorLayer.slopeData.y != 0.0 || floorLayer.slopeData.w != 0.0) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Planes (HeightSample)
// ---------------------------------------------------------------------------

// One floor or ceiling plane sampled at a part's start, middle and end;
// w = the owner bits (FRONT_FLOOR, ...).
vec4 planes[MAX_PLANES];
int planeCount;

void AddSectorPlanes(int sectorIndex, vec2 start, vec2 middle, vec2 end, int floorOwner, int ceilingOwner) {
    if (sectorIndex < 0) return;

    WallSector sector = WALL_SECTOR(sectorIndex);

    for (int i = 0; i < sector.floors.y; ++i) {
        int floorIndex = sector.floors.x + i;

        planes[planeCount++] = vec4(SurfaceHeight(sectorIndex, floorIndex, false, start),
                                    SurfaceHeight(sectorIndex, floorIndex, false, middle),
                                    SurfaceHeight(sectorIndex, floorIndex, false, end),
                                    float(floorOwner));
        planes[planeCount++] = vec4(SurfaceHeight(sectorIndex, floorIndex, true, start),
                                    SurfaceHeight(sectorIndex, floorIndex, true, middle),
                                    SurfaceHeight(sectorIndex, floorIndex, true, end),
                                    float(ceilingOwner));
    }
}

bool SamePlane(vec4 a, vec4 b) {
    return abs(a.x - b.x) <= MIN_WALL_HEIGHT &&
           abs(a.y - b.y) <= MIN_WALL_HEIGHT &&
           abs(a.z - b.z) <= MIN_WALL_HEIGHT;
}

// Stable sort by the middle height, then equal planes folded into one that
// keeps every owner (SortAndMergeDuplicateHeights).
void SortAndMergePlanes() {
    for (int i = 1; i < planeCount; ++i) {
        vec4 plane = planes[i];
        int j = i - 1;
        while (j >= 0 && planes[j].y > plane.y) {
            planes[j + 1] = planes[j];
            --j;
        }
        planes[j + 1] = plane;
    }

    int merged = 0;
    for (int i = 0; i < planeCount; ++i) {
        if (merged > 0 && SamePlane(planes[merged - 1], planes[i])) {
            planes[merged - 1].w = float(int(planes[merged - 1].w) | int(planes[i].w));
        }
        else planes[merged++] = planes[i];
    }
    planeCount = merged;
}

// ---------------------------------------------------------------------------
// The wall being built
// ---------------------------------------------------------------------------

// The wall being built: WallInput's fields, in a type of its own with no
// arrays (in SPIR-V a variable may not share the buffer's array types, which
// carry its layout).
struct WallData {
    vec4 startEnd;
    vec4 color;
    vec4 topColor;
    vec4 bottomColor;
    vec4 middleColor;
    vec4 topOffsetScale;
    vec4 bottomOffsetScale;
    vec4 middleOffsetScale;
    ivec4 build;
    ivec4 info;
    ivec4 textures;
    ivec4 prebuilt;
};

WallData wall;
int wallIndex;

vec4 SurfaceColor(int slot) {
    return slot == SLOT_BOTTOM ? wall.bottomColor : slot == SLOT_MIDDLE ? wall.middleColor : wall.topColor;
}

vec4 SurfaceOffsetScale(int slot) {
    return slot == SLOT_BOTTOM ? wall.bottomOffsetScale : slot == SLOT_MIDDLE ? wall.middleOffsetScale : wall.topOffsetScale;
}

int SurfaceTexture(int slot) {
    return slot == SLOT_BOTTOM ? wall.textures.y : slot == SLOT_MIDDLE ? wall.textures.z : wall.textures.x;
}
int frontSector;
int backSector;

// Pieces made so far, and where this wall's first one goes.
int emitted;
bool writing;
uint firstPiece;

bool IsSectorOpenAtHeight(int sectorIndex, vec2 point, float height) {
    if (sectorIndex < 0) return false;

    WallSector sector = WALL_SECTOR(sectorIndex);

    for (int i = 0; i < sector.floors.y; ++i) {
        int floorIndex = sector.floors.x + i;
        float floorHeight = SurfaceHeight(sectorIndex, floorIndex, false, point);
        float ceilingHeight = SurfaceHeight(sectorIndex, floorIndex, true, point);

        if (height > floorHeight + MIN_WALL_HEIGHT && height < ceilingHeight - MIN_WALL_HEIGHT) return true;
    }

    return false;
}

// FacingCeilingHeight: the ceiling of the facing sector's floor layer the
// piece is in, at the wall's middle.
float FacingCeilingHeight(int facing, vec4 wholeHeights) {
    // wholeHeights = bottomStart, topStart, bottomEnd, topEnd
    if (facing < 0) return max(wholeHeights.y, wholeHeights.w);

    WallSector sector = WALL_SECTOR(facing);
    if (sector.floors.y <= 0) return max(wholeHeights.y, wholeHeights.w);

    precise vec2 middle = vec2((wall.startEnd.x + wall.startEnd.z) * 0.5, (wall.startEnd.y + wall.startEnd.w) * 0.5);
    float pieceBottom = min(wholeHeights.x, wholeHeights.z);

    int layer = sector.floors.x;
    float layerFloor = SurfaceHeight(facing, layer, false, middle);

    for (int i = 0; i < sector.floors.y; ++i) {
        int candidate = sector.floors.x + i;
        float floorHeight = SurfaceHeight(facing, candidate, false, middle);
        bool layerBelow = layerFloor <= pieceBottom + ANCHOR_TOLERANCE;
        bool candidateBelow = floorHeight <= pieceBottom + ANCHOR_TOLERANCE;

        if ((candidateBelow && (!layerBelow || floorHeight > layerFloor)) ||
            (!candidateBelow && !layerBelow && floorHeight < layerFloor)) {
            layer = candidate;
            layerFloor = floorHeight;
        }
    }

    return SurfaceHeight(facing, layer, true, middle);
}

float ResolveAnchorHeight(int anchor, int autoAnchor, int facing, vec4 wholeHeights) {
    int resolved = anchor == ANCHOR_AUTO ? autoAnchor : anchor;

    if (resolved == ANCHOR_BOTTOM_EDGE) return min(wholeHeights.x, wholeHeights.z);
    if (resolved == ANCHOR_WORLD) return 0.0;
    if (resolved == ANCHOR_SECTOR_CEILING) return FacingCeilingHeight(facing, wholeHeights);
    return max(wholeHeights.y, wholeHeights.w);
}

// LitWallColor: the wall's colour times the piece's, lit by the facing
// sector with the fake contrast.
vec4 LitWallColor(int slot, int facing) {
    vec4 color = wall.color * SurfaceColor(slot);
    if (facing < 0 || uFullbright != 0) return color;

    vec3 light = WALL_SECTOR(facing).light.xyz;

    precise float dx = wall.startEnd.z - wall.startEnd.x;
    precise float dz = wall.startEnd.w - wall.startEnd.y;
    precise float lengthSq = dx * dx + dz * dz;

    if (uWallContrast != 0.0 && lengthSq > 0.0) {
        precise float adjustment = uWallContrast * (dz * dz - dx * dx) / lengthSq;
        light = clamp(light + adjustment, vec3(0.0), max(light, vec3(255.0)));
    }

    return vec4(color.xyz - (255.0 - light) / 255.0, color.w);
}

// The facing sector's floor layer nearest `height` (MapQueries::FindFloorAtHeight),
// as an index into sectorFloors: also the layer's light list. -1 without one.
int FacingLayer(int facing, vec2 point, float height) {
    if (facing < 0) return -1;

    WallSector sector = WALL_SECTOR(facing);
    int best = -1;
    float bestDistance = 0.0;

    for (int i = 0; i < sector.floors.y; ++i) {
        int candidate = sector.floors.x + i;
        float distance = max(max(SurfaceHeight(facing, candidate, false, point) - height,
                                 height - SurfaceHeight(facing, candidate, true, point)), 0.0);
        if (best < 0 || distance < bestDistance) {
            best = candidate;
            bestDistance = distance;
        }
    }

    return best;
}

void EmitPiece(Wall piece) {
    if (writing) {
        uint index = firstPiece + uint(emitted);
        if (index < uint(uPieceCapacity)) PIECE(index) = piece;
    }
    ++emitted;
}

// PushPiece + PushGpuWallPiece. bottom/top: the span's edge planes over
// [startT, endT].
void PushPiece(vec4 bottom, vec4 top, int side, bool hasNeighbour, int facing, float startT, float endT) {
    float bottomStart = bottom.x;
    float bottomEnd = bottom.z;
    float topStart = max(top.x, bottomStart);
    float topEnd = max(top.z, bottomEnd);

    if (topStart - bottomStart <= MIN_WALL_HEIGHT && topEnd - bottomEnd <= MIN_WALL_HEIGHT) return;

    if (!writing) {
        ++emitted;
        return;
    }

    bool frontFacing = side != SIDE_BACK;

    // Anchors come from the edge planes over the whole wall.
    vec4 wholeHeights = vec4(bottomStart, topStart, bottomEnd, topEnd);
    precise float partLength = endT - startT;

    if (partLength > 0.0 && partLength < 1.0) {
        precise float bottomRate = (bottom.z - bottom.x) / partLength;
        precise float topRate = (top.z - top.x) / partLength;
        precise float wholeBottomStart = bottom.x - bottomRate * startT;
        precise float wholeBottomEnd = bottom.z + bottomRate * (1.0 - endT);
        precise float wholeTopStart = top.x - topRate * startT;
        precise float wholeTopEnd = top.z + topRate * (1.0 - endT);
        wholeHeights = vec4(wholeBottomStart, wholeTopStart, wholeBottomEnd, wholeTopEnd);
    }

    int anchors = wall.info.w;
    int slot;
    float anchorHeight;

    if (side == SIDE_OPENING) {
        slot = SLOT_MIDDLE;
        anchorHeight = ResolveAnchorHeight((anchors >> 8) & 15, ANCHOR_TOP_EDGE, facing, wholeHeights);
    }
    else {
        int neighbourFloor = frontFacing ? BACK_FLOOR : FRONT_FLOOR;
        int neighbourCeiling = frontFacing ? BACK_CEILING : FRONT_CEILING;

        bool underNeighbourFloor = hasNeighbour && (int(top.w) & neighbourFloor) != 0;
        bool overNeighbourCeiling = hasNeighbour && (int(bottom.w) & neighbourCeiling) != 0;

        slot = (wall.build.z & WALL_IS_PORTAL) != 0 && underNeighbourFloor && !overNeighbourCeiling ? SLOT_BOTTOM : SLOT_TOP;

        int autoAnchor = overNeighbourCeiling && !underNeighbourFloor ? ANCHOR_BOTTOM_EDGE : ANCHOR_TOP_EDGE;
        anchorHeight = ResolveAnchorHeight((anchors >> (slot * 4)) & 15, autoAnchor, facing, wholeHeights);
    }

    float wallLength = intBitsToFloat(wall.build.w);
    int flips = anchors >> 12;
    vec4 offsetScale = SurfaceOffsetScale(slot);

    Wall piece;
    piece.startEnd = vec4(PointAlong(wall.startEnd.xy, wall.startEnd.zw, startT), PointAlong(wall.startEnd.xy, wall.startEnd.zw, endT));
    piece.color = LitWallColor(slot, facing);
    piece.heights = vec4(bottomStart, topStart, bottomEnd, topEnd);
    // Which side shows the piece (backface culling): middle textures and
    // walls outside every sector show from both.
    float seenFrom = side == SIDE_OPENING || facing < 0 ? 2.0 : frontFacing ? 0.0 : 1.0;
    piece.data = vec4(float(SurfaceTexture(slot)), seenFrom, anchorHeight, float((wall.info.z >> (slot * 8)) & 255));
    piece.data2 = offsetScale;
    precise float startAlong = startT * wallLength;
    piece.data3 = vec4(float((flips >> (slot * 2)) & 1), float((flips >> (slot * 2 + 1)) & 1), startAlong, wallLength);
    piece.info = ivec4(wall.info.x, wall.info.y, wallIndex, wall.textures.w);
    // The colour LitWallColor lights, and the lights shining on it.
    int layer = FacingLayer(facing, (piece.startEnd.xy + piece.startEnd.zw) * 0.5, (bottomStart + topStart + bottomEnd + topEnd) * 0.25);
    piece.light = vec4(wall.color.rgb * SurfaceColor(slot).rgb, float(layer));

    EmitPiece(piece);
}

// A span waiting to be pushed: the next one may still extend it
// (PushOrMergeWallSpan).
bool pendingValid;
vec4 pendingBottom;
vec4 pendingTop;
int pendingSide;
float pendingStartT;
float pendingEndT;

void FlushSpan() {
    if (!pendingValid) return;
    pendingValid = false;

    bool frontSide = pendingSide != SIDE_BACK;
    bool hasNeighbour = frontSide ? backSector >= 0 : frontSector >= 0;
    PushPiece(pendingBottom, pendingTop, pendingSide, hasNeighbour, frontSide ? frontSector : backSector, pendingStartT, pendingEndT);
}

void PushOrMergeSpan(vec4 bottom, vec4 top, int side, float startT, float endT) {
    if (pendingValid && pendingSide == side && pendingStartT == startT && SamePlane(pendingTop, bottom)) {
        pendingTop = top;
        return;
    }

    FlushSpan();
    pendingValid = true;
    pendingBottom = bottom;
    pendingTop = top;
    pendingSide = side;
    pendingStartT = startT;
    pendingEndT = endT;
}

// The whole-wall planes, sampled at the wall's ends, for finding crossings.
vec2 crossingPlanes[MAX_PLANES];
int crossingPlaneCount;

// The smallest plane crossing more than MIN_T past `after`, or 1 when
// there is none: FindPlaneCrossings' sorted, de-duplicated list, one at a
// time, without storing it.
float NextCut(float after) {
    float next = 1.0;
    bool found = false;

    for (int i = 0; i < crossingPlaneCount; ++i) {
        for (int j = i + 1; j < crossingPlaneCount; ++j) {
            precise float startDifference = crossingPlanes[i].x - crossingPlanes[j].x;
            precise float endDifference = crossingPlanes[i].y - crossingPlanes[j].y;

            if (abs(startDifference) <= MIN_WALL_HEIGHT || abs(endDifference) <= MIN_WALL_HEIGHT) continue;
            if ((startDifference < 0.0) == (endDifference < 0.0)) continue;

            precise float t = startDifference / (startDifference - endDifference);

            if (t > MIN_T && t < 1.0 - MIN_T && t - after > MIN_T && (!found || t < next)) {
                next = t;
                found = true;
            }
        }
    }

    return found ? next : 1.0;
}

void BuildWall() {
    vec2 wallStart = wall.startEnd.xy;
    vec2 wallEnd = wall.startEnd.zw;

    // A wall outside every sector still draws, at a fixed height.
    if (frontSector < 0 && backSector < 0) {
        PushPiece(vec4(0.0), vec4(ORPHAN_WALL_HEIGHT), SIDE_FRONT, false, -1, 0.0, 1.0);
        return;
    }

    bool withOpenings = (wall.build.z & WALL_HAS_MIDDLE) != 0;

    // Crossings: only where planes slope.
    crossingPlaneCount = 0;
    if (HasSlope(frontSector) || HasSlope(backSector)) {
        planeCount = 0;
        vec2 wallMiddle = PointAlong(wallStart, wallEnd, 0.5);
        AddSectorPlanes(frontSector, wallStart, wallMiddle, wallEnd, FRONT_FLOOR, FRONT_CEILING);
        AddSectorPlanes(backSector, wallStart, wallMiddle, wallEnd, BACK_FLOOR, BACK_CEILING);
        for (int i = 0; i < planeCount; ++i) crossingPlanes[i] = planes[i].xz;
        crossingPlaneCount = planeCount;
    }

    pendingValid = false;
    float startT = 0.0;

    for (int guard = 0; guard < 1024; ++guard) {
        float endT = crossingPlaneCount > 1 ? NextCut(startT) : 1.0;

        vec2 partStart = PointAlong(wallStart, wallEnd, startT);
        precise float middleT = (startT + endT) * 0.5;
        vec2 partMiddle = PointAlong(wallStart, wallEnd, middleT);
        vec2 partEnd = PointAlong(wallStart, wallEnd, endT);

        planeCount = 0;
        AddSectorPlanes(frontSector, partStart, partMiddle, partEnd, FRONT_FLOOR, FRONT_CEILING);
        AddSectorPlanes(backSector, partStart, partMiddle, partEnd, BACK_FLOOR, BACK_CEILING);
        SortAndMergePlanes();

        for (int i = 0; i + 1 < planeCount; ++i) {
            vec4 bottom = planes[i];
            vec4 top = planes[i + 1];

            // The thickest of the three probes (PickThickestProbe).
            vec2 probePoint = partStart;
            float probeBottom = bottom.x;
            float probeTop = top.x;
            if (top.y - bottom.y > probeTop - probeBottom) {
                probePoint = partMiddle;
                probeBottom = bottom.y;
                probeTop = top.y;
            }
            if (top.z - bottom.z > probeTop - probeBottom) {
                probePoint = partEnd;
                probeBottom = bottom.z;
                probeTop = top.z;
            }

            if (probeTop - probeBottom <= MIN_WALL_HEIGHT) continue;

            precise float sampleHeight = (probeBottom + probeTop) * 0.5;

            bool frontOpen = IsSectorOpenAtHeight(frontSector, probePoint, sampleHeight);
            bool backOpen = IsSectorOpenAtHeight(backSector, probePoint, sampleHeight);

            int side;
            if (frontOpen != backOpen) side = frontOpen ? SIDE_FRONT : SIDE_BACK;
            else if (frontOpen && withOpenings) side = SIDE_OPENING;
            else continue;

            PushOrMergeSpan(bottom, top, side, startT, endT);
        }

        if (endT >= 1.0) break;
        startT = endT;
    }

    FlushSpan();
}

// PASS_SCAN: where each thread's run of walls starts.
shared uint runStart[64];

void LoadWall(int index) {
    wallIndex = index;

    wall.startEnd = WALL_INPUT(index).startEnd;
    wall.color = WALL_INPUT(index).color;
    wall.topColor = WALL_INPUT(index).surfaceColor[0];
    wall.bottomColor = WALL_INPUT(index).surfaceColor[1];
    wall.middleColor = WALL_INPUT(index).surfaceColor[2];
    wall.topOffsetScale = WALL_INPUT(index).surfaceOffsetScale[0];
    wall.bottomOffsetScale = WALL_INPUT(index).surfaceOffsetScale[1];
    wall.middleOffsetScale = WALL_INPUT(index).surfaceOffsetScale[2];
    wall.build = WALL_INPUT(index).build;
    wall.info = WALL_INPUT(index).info;
    wall.textures = WALL_INPUT(index).textures;
    wall.prebuilt = WALL_INPUT(index).prebuilt;
    frontSector = wall.build.x;
    backSector = wall.build.y;
}

void main() {
    uint thread = gl_GlobalInvocationID.x;

    if (uPass == PASS_SCAN) {
        // One workgroup: each thread sums a run of walls, thread 0 lays the
        // runs out, then each thread turns its run into first pieces.
        uint localIndex = gl_LocalInvocationID.x;
        uint count = uint(uWallCount);
        uint perThread = (count + 63u) / 64u;
        uint begin = min(localIndex * perThread, count);
        uint end = min(begin + perThread, count);

        uint sum = 0u;
        for (uint i = begin; i < end; ++i) sum += OFFSET(i);
        runStart[localIndex] = sum;

        barrier();

        if (localIndex == 0u) {
            uint running = 0u;
            for (uint i = 0u; i < 64u; ++i) {
                uint run = runStart[i];
                runStart[i] = running;
                running += run;
            }

            COMMAND.vertexCount = 6u;
            COMMAND.instanceCount = min(running, uint(uPieceCapacity));
            COMMAND.firstVertex = 0u;
            COMMAND.firstInstance = 0u;
        }

        barrier();

        uint running = runStart[localIndex];
        for (uint i = begin; i < end; ++i) {
            uint pieces = OFFSET(i);
            OFFSET(i) = running;
            running += pieces;
        }
        return;
    }

    if (thread >= uint(uWallCount)) return;

    LoadWall(int(thread));

    // Built on the CPU: copied as they are.
    if ((wall.build.z & WALL_PREBUILT) != 0) {
        if (uPass == PASS_COUNT) {
            OFFSET(thread) = uint(wall.prebuilt.y);
            return;
        }

        uint first = OFFSET(thread);
        for (int i = 0; i < wall.prebuilt.y; ++i) {
            uint index = first + uint(i);
            if (index < uint(uPieceCapacity)) PIECE(index) = PREBUILT_PIECE(wall.prebuilt.x + i);
        }
        return;
    }

    emitted = 0;
    writing = uPass == PASS_WRITE;
    firstPiece = writing ? OFFSET(thread) : 0u;

    BuildWall();

    if (uPass == PASS_COUNT) OFFSET(thread) = uint(emitted);
}
