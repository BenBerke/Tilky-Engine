// The CPU side of drawing a level, shared by every backend: the per-frame
// GPU arrays, visibility culling, the camera's eye, gateway view math, the
// UI draw order and the 2D editors' label layout.

#include "Headers/Runtime/Renderer/RendererCore.hpp"

#include <algorithm>
#include <cstring>
#include <bit>
#include <cmath>
#include <cstdint>

#include <spdlog/spdlog.h>

#include "Headers/Engine/ThreadPool.hpp"

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Map/WallPieces.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Project/AutomapSettings.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Renderer/Editor2DTypes.hpp"
#include "Headers/Runtime/Renderer/ModelCache.hpp"
#include "Headers/UISystem.hpp"

using namespace RendererGpu;

// ============================================================================
// Walls and flats
// ============================================================================

namespace {
    // Everything baked into the flat triangle instances: how many exist,
    // which (sector, floor) each one points at, and where its corners are -
    // so a vertex the 2D editor moves shows in its 3D view at once. Compared
    // every frame. A game's corners never move, so there it only looks at how
    // many triangles there are and where they're kept.
    size_t ComputeFlatLayoutSignature(const Level& level) {
        constexpr size_t PRIME = 1000003u;

#ifndef TILKY_STANDALONE
        const auto mixPoint = [](size_t signature, const Vector2 point) {
            signature = signature * PRIME + std::bit_cast<std::uint32_t>(point.x);
            return signature * PRIME + std::bit_cast<std::uint32_t>(point.y);
        };
#endif

        size_t signature = level.sectors.size();

        for (const Sector& sector : level.sectors) {
            signature = signature * PRIME + sector.floors.size();
            signature = signature * PRIME + sector.triangles.size();

#ifndef TILKY_STANDALONE
            for (const Triangle& triangle : sector.triangles) {
                signature = mixPoint(signature, triangle.a);
                signature = mixPoint(signature, triangle.b);
                signature = mixPoint(signature, triangle.c);
            }
#else
            signature = signature * PRIME + reinterpret_cast<std::uintptr_t>(sector.triangles.data());
#endif
        }

        return signature;
    }

    // The piece is lit by the sector it is seen from, with the same
    // subtractive rule as floors and ceilings (light 255 = unlit color).
    // Fake contrast nudges that light by the wall's direction: +contrast for
    // a wall along Z, -contrast along X, smoothly in between (dz^2 - dx^2 of
    // the unit direction), clamped so it never goes past zero or full light
    // (a sector lit above 255 has its own light as the limit).
    // The wall's color times the piece's own (its showing frame's color).
    Vector4 PieceColor(const Wall& wall, const WallPieces::WallPiece& piece) {
        const Vector4 own = wall.Surface(piece.slot).texture.ShownColor();
        return {wall.color.x * own.x, wall.color.y * own.y, wall.color.z * own.z, wall.color.w * own.w};
    }

    Vector4 LitWallColor(const Wall& wall, const WallPieces::WallPiece& piece, const float contrast, const bool fullbright) {
        const Vector4 color = PieceColor(wall, piece);
        if (piece.facingSector == nullptr || fullbright) return color;

        Vector3 light = piece.facingSector->light;

        const float dx = wall.end.x - wall.start.x;
        const float dz = wall.end.y - wall.start.y;
        const float lengthSq = dx * dx + dz * dz;

        if (contrast != 0.0f && lengthSq > 0.0f) {
            const float adjustment = contrast * (dz * dz - dx * dx) / lengthSq;

            light = {
                std::clamp(light.x + adjustment, 0.0f, std::max(light.x, 255.0f)),
                std::clamp(light.y + adjustment, 0.0f, std::max(light.y, 255.0f)),
                std::clamp(light.z + adjustment, 0.0f, std::max(light.z, 255.0f))
            };
        }

        return {
            color.x - (255.0f - light.x) / 255.0f,
            color.y - (255.0f - light.y) / 255.0f,
            color.z - (255.0f - light.z) / 255.0f,
            color.w
        };
    }

    void PushGpuWallPiece(
        std::vector<GpuWall>& gpuWalls,
        const Wall& wall,
        const WallPieces::WallPiece& piece,
        const float textureRegionIndex,
        const Vector2 scroll,
        const float wallContrast,
        const bool fullbright,
        const uint8_t metaData,
        const int wallIndex,
        const int cullingKey,
        const int lightList
    ) {
        // The showing frame's placement.
        const TextureFrame& frame = wall.Surface(piece.slot).texture.Shown();

        GpuWall gpuWall{};

        // The side that shows the piece (the shader's backface culling):
        // middle textures and walls outside every sector show from both.
        const bool twoSided = piece.slot == WallSurfaceSlot::Middle || piece.facingSector == nullptr;

        gpuWall.data = {
            textureRegionIndex,
            twoSided ? 2.0f : piece.frontFacing ? 0.0f : 1.0f,
            piece.anchorHeight,
            static_cast<float>(metaData)
        };

        // Only the part of the wall the piece covers.
        const Vector2 pieceStart = piece.Start(wall);
        const Vector2 pieceEnd = piece.End(wall);

        gpuWall.startEnd = {
            pieceStart.x,
            pieceStart.y,
            pieceEnd.x,
            pieceEnd.y
        };

        gpuWall.color = LitWallColor(wall, piece, wallContrast, fullbright);

        // heights.xy = bottom/top at the start point
        // heights.zw = bottom/top at the end point
        gpuWall.heights = {
            piece.bottomStart,
            piece.topStart,
            piece.bottomEnd,
            piece.topEnd
        };

        // data2.xy = texture offset; data2.zw = independent X/Y scale.
        gpuWall.data2 = {
            frame.textureOffset.x + scroll.x,
            frame.textureOffset.y + scroll.y,
            frame.textureScale.x,
            frame.textureScale.y
        };

        // Store flip flags as floats to match the GPU vec4 layout. zw place
        // the piece along its wall, so a wall cut into pieces keeps one
        // continuous texture.
        const float wallLength = wall.length;

        gpuWall.data3 = {
            frame.flipTextureX ? 1.0f : 0.0f,
            frame.flipTextureY ? 1.0f : 0.0f,
            piece.startT * wallLength,
            wallLength
        };

        // For the project's vertex shader (Vertex() in Rendering.vs.glsl).
        // y: Shader Mask + 256 for Draw Only To Mask (RendererCore::PackShaderMask).
        // z: the level wall (the automap's seen pass), w: culling key.
        gpuWall.info = {wall.state, wall.shaderMask | (wall.HasFlag(Wall::WallFlag::MASK_ONLY) ? 256 : 0), wallIndex, cullingKey};

        const Vector4 tint = PieceColor(wall, piece);
        gpuWall.light = {tint.x, tint.y, tint.z, static_cast<float>(lightList)};

        gpuWalls.push_back(gpuWall);
    }
}

void RendererCore::BuildGpuWallInputs() {
    Level& level = LevelManager::CurrentLevel();

    gpuWallInputs.clear();
    gpuWallSectors.clear();
    gpuPrebuiltWallPieces.clear();
    gpuWallPieceBound = 0;
    ClearMaskOnly(MaskSource::Walls);

    // Sectors: bounds of the flat triangles, light, and their run of floors
    // in the floor buffer BuildGpuSectors just filled.
    gpuWallSectors.resize(level.sectors.size());

    for (size_t sectorIndex = 0; sectorIndex < level.sectors.size(); ++sectorIndex) {
        const Sector& sector = level.sectors[sectorIndex];
        GpuWallSector& gpuSector = gpuWallSectors[sectorIndex];

        const bool boundsValid = sectorIndex < flatSectorBoundsValid.size() && flatSectorBoundsValid[sectorIndex] != 0;
        if (boundsValid) gpuSector.bounds = flatSectorBounds[sectorIndex];

        gpuSector.light = {sector.light.x, sector.light.y, sector.light.z, boundsValid ? 1.0f : 0.0f};

        const Vector4 floorData = sectorIndex < gpuSectors.size() ? gpuSectors[sectorIndex].floorData : Vector4{0.0f, 0.0f, 0.0f, 0.0f};
        gpuSector.floors = {static_cast<int>(floorData.x), static_cast<int>(floorData.y), 0, 0};
    }

    // Culling keys hold a sector index in 16 bits.
    const bool keysFit = level.sectors.size() < 0xFFFF;

    const float wallContrast = level.rendererSettings.wallContrast;
    gpuWallInputs.resize(level.walls.size());

    // Each wall's surface marks, a byte per slot (as WallPieceMetaData),
    // in one pass over the marks instead of one per wall.
    wallMarkMetaData.assign(level.walls.size(), 0);
    for (const SurfaceMark& mark : surfaceMarks) {
        if (mark.kind != MarkedSurfaceKind::Wall || mark.wallIndex < 0 || mark.wallIndex >= static_cast<int>(level.walls.size())) continue;
        wallMarkMetaData[static_cast<size_t>(mark.wallIndex)] |= static_cast<uint32_t>(mark.metaData) << (static_cast<int>(mark.wallSlot) * 8);
    }

    // Each wall packs on its own, so the walls are shared out over the
    // thread pool. Only plain reads happen there: the texture lookups'
    // bookkeeping and walls the CPU builds wait for the pass after.
    wallPieceBounds.assign(level.walls.size(), 0);
    wallPackFlags.assign(level.walls.size(), 0);

    constexpr uint8_t PACK_NOTE_TEXTURES = 1; // GetTextureRegionIndex has something to note
    constexpr uint8_t PACK_PREBUILT = 2;      // too much for the GPU build

    const auto packWall = [&](const int wallIndex) {
        const Wall& wall = level.walls[wallIndex];
        GpuWallInput& input = gpuWallInputs[wallIndex];

        const Sector* front = MapQueries::GetSectorByID(level, wall.frontSector);
        const Sector* back = MapQueries::GetSectorByID(level, wall.backSector);
        if (back == front) back = nullptr;

        const int frontIndex = front != nullptr ? static_cast<int>(front - level.sectors.data()) : -1;
        const int backIndex = back != nullptr ? static_cast<int>(back - level.sectors.data()) : -1;
        const int cullingKey = keysFit ? (frontIndex + 1) | ((backIndex + 1) << 16) : 0;

        // The frame showing right now, as the CPU build used.
        bool note = false;
        const int topTexture = PeekTextureRegionIndex(wall.top.texture.Current(), note);
        const int bottomTexture = PeekTextureRegionIndex(wall.bottom.texture.Current(), note);
        const int middleTexture = wall.HasMiddle() ? PeekTextureRegionIndex(wall.middle.texture.Current(), note) : 0;
        const int textures[3] = {topTexture, bottomTexture, middleTexture};

        input.startEnd = {wall.start.x, wall.start.y, wall.end.x, wall.end.y};
        input.color = wall.color;

        int metaData = static_cast<int>(wallMarkMetaData[static_cast<size_t>(wallIndex)]);
        int anchorsAndFlips = 0;

        for (int slotIndex = 0; slotIndex < 3; ++slotIndex) {
            const WallSurfaceSlot slot = WALL_SURFACE_SLOTS[slotIndex];
            const WallSurface& surface = wall.Surface(slot);
            const TextureFrame& frame = surface.texture.Shown();
            const Vector2 scroll = SurfaceScroll(surface.texture, textures[slotIndex]);

            input.surfaceColor[slotIndex] = frame.color;
            input.surfaceOffsetScale[slotIndex] = {
                frame.textureOffset.x + scroll.x,
                frame.textureOffset.y + scroll.y,
                frame.textureScale.x,
                frame.textureScale.y
            };

            metaData |= static_cast<int>(SurfaceSkyMetaData(surface.sky)) << (slotIndex * 8);
            anchorsAndFlips |= (static_cast<int>(surface.anchor) & 15) << (slotIndex * 4);
            anchorsAndFlips |= (frame.flipTextureX ? 1 : 0) << (12 + slotIndex * 2);
            anchorsAndFlips |= (frame.flipTextureY ? 1 : 0) << (13 + slotIndex * 2);
        }

        int flags = 0;
        if (wall.HasMiddle()) flags |= GPU_WALL_HAS_MIDDLE;
        if (wall.IsPortal()) flags |= GPU_WALL_IS_PORTAL;

        input.build = {frontIndex, backIndex, flags, std::bit_cast<int>(wall.length)};
        input.info = {wall.state, wall.shaderMask | (wall.HasFlag(Wall::WallFlag::MASK_ONLY) ? 256 : 0), metaData, anchorsAndFlips};
        input.textures = {topTexture, bottomTexture, middleTexture, cullingKey};
        input.prebuilt = {0, 0, 0, 0};

        // The most pieces the GPU build can make of it: each cut of the wall
        // (only sloped planes cross) gives at most one fewer than its planes.
        const int planes = 2 * static_cast<int>((front != nullptr ? front->floors.size() : 0) + (back != nullptr ? back->floors.size() : 0));
        size_t bound = 1;

        if (front != nullptr || back != nullptr) {
            const auto sloped = [](const Sector* sector) {
                if (sector == nullptr) return false;
                for (const SectorFloor& floor : sector->floors)
                    if (floor.floor.slopeStrength != 0.0f || floor.ceiling.slopeStrength != 0.0f) return true;
                return false;
            };

            const size_t cuts = sloped(front) || sloped(back) ? static_cast<size_t>(planes) * (planes - 1) / 2 + 1 : 1;
            bound = cuts * static_cast<size_t>(std::max(planes - 1, 1));
        }

        uint8_t packFlags = note ? PACK_NOTE_TEXTURES : 0;
        if (cpuWallPieces || planes > GPU_WALL_MAX_PLANES || bound > static_cast<size_t>(GPU_WALL_MAX_RESERVED_PIECES)) packFlags |= PACK_PREBUILT;

        wallPackFlags[static_cast<size_t>(wallIndex)] = packFlags;
        wallPieceBounds[static_cast<size_t>(wallIndex)] = static_cast<uint32_t>(std::min<size_t>(bound, UINT32_MAX));
    };

    ThreadPool::Shared().ParallelFor(level.walls.size(), 256, [&](const size_t begin, const size_t end) {
        for (size_t i = begin; i < end; ++i) packWall(static_cast<int>(i));
    });

    // In wall order, on this thread: what the pass above left.
    for (int wallIndex = 0; wallIndex < static_cast<int>(level.walls.size()); ++wallIndex) {
        const Wall& wall = level.walls[wallIndex];
        GpuWallInput& input = gpuWallInputs[wallIndex];
        const uint8_t packFlags = wallPackFlags[static_cast<size_t>(wallIndex)];

        if ((input.info.y & 256) != 0) maskOnlyIn[static_cast<int>(MaskSource::Walls)] = true;

        // Same answers; this time noting missed textures and the level's set.
        if ((packFlags & PACK_NOTE_TEXTURES) != 0) {
            (void)GetTextureRegionIndex(wall.top.texture.Current());
            (void)GetTextureRegionIndex(wall.bottom.texture.Current());
            if (wall.HasMiddle()) (void)GetTextureRegionIndex(wall.middle.texture.Current());
        }

        size_t bound = wallPieceBounds[static_cast<size_t>(wallIndex)];

        if ((packFlags & PACK_PREBUILT) != 0) {
            // Too much for the GPU build: the CPU's pieces, copied there as they are.
            const std::vector<WallPieces::WallPiece>& pieces = WallPieces::CachedPieces(level, wall);
            const auto first = static_cast<int>(gpuPrebuiltWallPieces.size());
            const int cullingKey = input.textures.w;
            const int metaData = input.info.z;
            const int textures[3] = {input.textures.x, input.textures.y, input.textures.z};

            for (const WallPieces::WallPiece& piece : pieces) {
                const int textureIndex = textures[static_cast<int>(piece.slot)];

                // The floor layer the piece's middle is in, as WallBuild.cs.glsl's FacingLayer.
                int lightList = -1;
                if (piece.facingSector != nullptr) {
                    const Vector2 start = piece.Start(wall);
                    const Vector2 end = piece.End(wall);
                    const Vector3 middle = {(start.x + end.x) * 0.5f,
                                            (piece.bottomStart + piece.topStart + piece.bottomEnd + piece.topEnd) * 0.25f,
                                            (start.y + end.y) * 0.5f};
                    const int layer = MapQueries::FindFloorAtHeight(*piece.facingSector, {middle.x, middle.z}, middle.y);
                    if (layer >= 0) lightList = gpuWallSectors[static_cast<size_t>(piece.facingSector - level.sectors.data())].floors.x + layer;
                }

                PushGpuWallPiece(gpuPrebuiltWallPieces, wall, piece, static_cast<float>(textureIndex),
                                 SurfaceScroll(wall.Surface(piece.slot).texture, textureIndex), wallContrast, fullbright,
                                 static_cast<uint8_t>(metaData >> (static_cast<int>(piece.slot) * 8)), wallIndex, cullingKey, lightList);
            }

            input.build.z |= GPU_WALL_PREBUILT;
            input.prebuilt = {first, static_cast<int>(gpuPrebuiltWallPieces.size()) - first, 0, 0};
            bound = pieces.size();
        }

        gpuWallPieceBound += bound;
    }
}

bool RendererCore::WallBuildInputsChanged() {
    const Level& level = LevelManager::CurrentLevel();

    wallBuildFloorScratch.resize(gpuSectorFloors.size() * 2);
    for (size_t i = 0; i < gpuSectorFloors.size(); ++i) {
        wallBuildFloorScratch[i * 2] = gpuSectorFloors[i].heights;
        wallBuildFloorScratch[i * 2 + 1] = gpuSectorFloors[i].slopeData;
    }

    // Byte compares: the structs are plain floats and ints with no padding.
    const auto same = [](const auto& a, const auto& b) {
        return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
    };

    WallBuildKey& last = lastWallBuild;
    if (last.valid && last.fullbright == fullbright && last.wallContrast == level.rendererSettings.wallContrast &&
        same(last.inputs, gpuWallInputs) && same(last.sectors, gpuWallSectors) && same(last.prebuilt, gpuPrebuiltWallPieces) &&
        same(last.floors, wallBuildFloorScratch))
        return false;

    last.inputs = gpuWallInputs;
    last.sectors = gpuWallSectors;
    last.prebuilt = gpuPrebuiltWallPieces;
    last.floors.swap(wallBuildFloorScratch);
    last.fullbright = fullbright;
    last.wallContrast = level.rendererSettings.wallContrast;
    last.valid = true;
    return true;
}

bool RendererCore::BuildGpuSectorVisibility() {
    if (!visibilityCulling) return false;

    gpuSectorVisible.assign(sectorVisible.size(), 0u);
    for (size_t i = 0; i < sectorVisible.size(); ++i) gpuSectorVisible[i] = sectorVisible[i] != 0 ? 1u : 0u;

    // Keys only fit 16-bit sector indices; more sectors draw everything.
    return !gpuSectorVisible.empty() && gpuSectorVisible.size() < 0xFFFF;
}

// ============================================================================
// Automap seen walls
// ============================================================================

void RendererCore::SetWallSeenTracking(const bool enabled) {
    if (wallSeenTracking && !enabled) ++wallSeenGeneration;
    IRenderer::SetWallSeenTracking(enabled);
}

void RendererCore::ApplyWallSeenFlags(const std::uint32_t* flags, const size_t count, const WallSeenPass& pass) const {
    if (!wallSeenTracking || pass.generation != wallSeenGeneration || !LevelManager::HasCurrentLevel()) return;

    std::vector<Wall>& walls = LevelManager::CurrentLevel().walls;
    const size_t flagged = std::min({count, pass.wallCount, walls.size()});

    for (size_t wallIndex = 0; wallIndex < flagged; ++wallIndex)
        if (flags[wallIndex] != 0) walls[wallIndex].automap |= WALL_AUTOMAP_SEEN;
}

void RendererCore::MarkVisibleWallsSeen() const {
    if (!LevelManager::HasCurrentLevel()) return;

    Level& level = LevelManager::CurrentLevel();

    for (Wall& wall : level.walls)
        if (!IsWallCulled(level, wall)) wall.automap |= WALL_AUTOMAP_SEEN;
}

bool RendererCore::AnyUnseenWallInView() const {
    const std::vector<Wall>& walls = LevelManager::CurrentLevel().walls;
    if (gpuWallInputs.size() != walls.size()) return true;

    for (size_t i = 0; i < walls.size(); ++i) {
        if (walls[i].IsAutomapSeen()) continue;

        // As IsWallCulled: a wall without a sector is always drawn.
        const int front = gpuWallInputs[i].build.x, back = gpuWallInputs[i].build.y;
        if ((front < 0 && back < 0) || (front >= 0 && !IsSectorCulled(front)) || (back >= 0 && !IsSectorCulled(back))) return true;
    }
    return false;
}

void RendererCore::BuildFlatTrianglesFromSectors() {
    Level& level = LevelManager::CurrentLevel();

    flatTriangles.clear();
    flatSectorRanges.assign(level.sectors.size(), {});
    flatSectorBounds.assign(level.sectors.size(), {});
    flatSectorBoundsValid.assign(level.sectors.size(), 0);

    for (int sectorIndex = 0; sectorIndex < static_cast<int>(level.sectors.size()); ++sectorIndex) {
        const Sector& sector = level.sectors[sectorIndex];

        flatSectorRanges[sectorIndex].first = static_cast<int>(flatTriangles.size());

        if (const WallPieces::SectorBounds bounds = WallPieces::ComputeSectorBounds(sector); bounds.valid) {
            flatSectorBounds[sectorIndex] = {bounds.minX, bounds.minY, bounds.maxX, bounds.maxY};
            flatSectorBoundsValid[sectorIndex] = 1;
        }

        for (int floorIndex = 0; floorIndex < static_cast<int>(sector.floors.size()); ++floorIndex) {
            for (const Triangle& triangle : sector.triangles) {
                {
                    GpuFlatTriangle flatTriangle;

                    flatTriangle.a = {triangle.a.x, triangle.a.y, 0.0f, 0.0f};
                    flatTriangle.b = {triangle.c.x, triangle.c.y, 0.0f, 0.0f};
                    flatTriangle.c = {triangle.b.x, triangle.b.y, 0.0f, 0.0f};

                    flatTriangle.color = {255.0f, 255.0f, 255.0f, 255.0f};

                    flatTriangle.data = {
                        static_cast<float>(sectorIndex),
                        static_cast<float>(floorIndex),
                        0.0f, // floor surface
                        0.0f
                    };

                    flatTriangles.push_back(flatTriangle);
                }

                {
                    GpuFlatTriangle flatTriangle;

                    flatTriangle.a = {triangle.a.x, triangle.a.y, 0.0f, 0.0f};
                    flatTriangle.b = {triangle.b.x, triangle.b.y, 0.0f, 0.0f};
                    flatTriangle.c = {triangle.c.x, triangle.c.y, 0.0f, 0.0f};

                    flatTriangle.color = {255.0f, 255.0f, 255.0f, 255.0f};

                    flatTriangle.data = {
                        static_cast<float>(sectorIndex),
                        static_cast<float>(floorIndex),
                        1.0f, // ceiling surface
                        0.0f
                    };

                    flatTriangles.push_back(flatTriangle);
                }
            }
        }

        flatSectorRanges[sectorIndex].count = static_cast<int>(flatTriangles.size()) - flatSectorRanges[sectorIndex].first;
    }

    flatTriangleCount = static_cast<int>(flatTriangles.size());
    flatLayoutSignature = ComputeFlatLayoutSignature(level);
}

bool RendererCore::FlatLayoutChanged() const {
    return ComputeFlatLayoutSignature(LevelManager::CurrentLevel()) != flatLayoutSignature;
}

// ============================================================================
// Sectors
// ============================================================================

void RendererCore::BuildGpuSectors() {
    const Level& level = LevelManager::CurrentLevel();

    gpuSectors.clear();
    gpuSectorFloors.clear();
    ClearMaskOnly(MaskSource::Floors);

    gpuSectors.reserve(level.sectors.size());

    size_t totalFloorCount = 0;
    for (const Sector& sector : level.sectors) totalFloorCount += sector.floors.size();

    gpuSectorFloors.reserve(totalFloorCount);

    for (size_t sectorIndex = 0; sectorIndex < level.sectors.size(); ++sectorIndex) {
        const Sector& sector = level.sectors[sectorIndex];
        GpuSector gpuSector{};

        gpuSector.floorData = {
            static_cast<float>(gpuSectorFloors.size()),
            static_cast<float>(sector.floors.size()),
            0.0f,
            0.0f
        };

        // Baked with the flat triangles; a sector added since then has no
        // triangles drawn yet either.
        if (sectorIndex < flatSectorBounds.size()) gpuSector.bounds = flatSectorBounds[sectorIndex];

        for (int floorIndex = 0; floorIndex < static_cast<int>(sector.floors.size()); ++floorIndex) {
            const SectorFloor& floor = sector.floors[floorIndex];
            GpuSectorFloor gpuFloor{};

            const Vector4 floorColor = floor.floor.texture.ShownColor();
            const Vector4 ceilingColor = floor.ceiling.texture.ShownColor();

            gpuFloor.heights = {
                floor.floor.height,
                floor.ceiling.height,
                0.0f,
                0.0f
            };

            gpuFloor.slopeData = {
                static_cast<float>(floor.floor.slopeDirection),
                floor.floor.SlopeGradient(),
                static_cast<float>(floor.ceiling.slopeDirection),
                floor.ceiling.SlopeGradient(),
            };

            const Vector3 light = SectorLight(sector);

            gpuFloor.floorColor = {
                floorColor.x - (255.0f - light.x) / 255.0f,
                floorColor.y - (255.0f - light.y) / 255.0f,
                floorColor.z - (255.0f - light.z) / 255.0f,
                floorColor.w
            };

            gpuFloor.ceilingColor = {
                ceilingColor.x - (255.0f - light.x) / 255.0f,
                ceilingColor.y - (255.0f - light.y) / 255.0f,
                ceilingColor.z - (255.0f - light.z) / 255.0f,
                ceilingColor.w
            };

            gpuFloor.floorTint = {floorColor.x, floorColor.y, floorColor.z, 0.0f};
            gpuFloor.ceilingTint = {ceilingColor.x, ceilingColor.y, ceilingColor.z, 0.0f};

            // The frame showing right now, its placement, and the scroll so far.
            const TextureFrame& floorFrame = floor.floor.texture.Shown();
            const TextureFrame& ceilingFrame = floor.ceiling.texture.Shown();
            const int floorTextureIndex = GetTextureRegionIndex(floor.floor.texture.Current());
            const int ceilingTextureIndex = GetTextureRegionIndex(floor.ceiling.texture.Current());
            const Vector2 floorScroll = SurfaceScroll(floor.floor.texture, floorTextureIndex);
            const Vector2 ceilingScroll = SurfaceScroll(floor.ceiling.texture, ceilingTextureIndex);

            gpuFloor.textureData = {
                static_cast<float>(floorTextureIndex),
                static_cast<float>(ceilingTextureIndex),
                static_cast<float>(FlatMetaData(static_cast<int>(sectorIndex), floorIndex, MarkedSurfaceKind::Floor) | SurfaceSkyMetaData(floor.floor.sky)),
                static_cast<float>(FlatMetaData(static_cast<int>(sectorIndex), floorIndex, MarkedSurfaceKind::Ceiling) | SurfaceSkyMetaData(floor.ceiling.sky))
            };

            gpuFloor.textureOffsets = {
                floorFrame.textureOffset.x + floorScroll.x,
                floorFrame.textureOffset.y + floorScroll.y,
                ceilingFrame.textureOffset.x + ceilingScroll.x,
                ceilingFrame.textureOffset.y + ceilingScroll.y
            };

            gpuFloor.textureFlip = {
                floorFrame.flipTextureX ? 1.0f : 0.0f,
                floorFrame.flipTextureY ? 1.0f : 0.0f,
                ceilingFrame.flipTextureX ? 1.0f : 0.0f,
                ceilingFrame.flipTextureY ? 1.0f : 0.0f
            };

            gpuFloor.textureScales = {
                floorFrame.textureScale.x,
                floorFrame.textureScale.y,
                ceilingFrame.textureScale.x,
                ceilingFrame.textureScale.y
            };

            // For the project's vertex shader (Vertex() in Rendering.vs.glsl).
            gpuFloor.info = {floor.state, PackShaderMask(floor.shaderMask, floor.HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY), MaskSource::Floors), 0, 0};

            gpuSectorFloors.push_back(gpuFloor);
        }

        gpuSectors.push_back(gpuSector);
    }
}

// ============================================================================
// Lights
// ============================================================================

int RendererCore::LightListOf(const int sectorIndex, const int floorIndex) const {
    if (lightListCount == 0 || sectorIndex < 0 || sectorIndex >= static_cast<int>(firstLightList.size()) || floorIndex < 0) return -1;
    return firstLightList[sectorIndex] + floorIndex;
}

int RendererCore::LightListAt(const int sectorIndex, const Vector3& position) const {
    if (lightListCount == 0 || sectorIndex < 0 || sectorIndex >= static_cast<int>(firstLightList.size())) return -1;

    const Sector& sector = LevelManager::CurrentLevel().sectors[sectorIndex];
    return LightListOf(sectorIndex, sector.floors.size() == 1 ? 0 : MapQueries::FindFloorAtHeight(sector, {position.x, position.z}, position.y));
}

int RendererCore::ModelLightList(const ComponentModel& model, const ComponentTransform& transform) const {
    if (drawingViewModels) return viewModelLightList;

    const auto own = modelLightLists.find(model.instanceID);
    return own != modelLightLists.end() ? own->second : LightListAt(transform.sectorIndex, transform.position);
}

void RendererCore::BuildGpuLights(const Vector3& eye) {
    const Level& level = LevelManager::CurrentLevel();

    gpuLights.clear();
    lightListCount = 0;
    shadowLights.clear();
    modelPacked.assign(level.models.components.size(), 0);

    const auto noLights = [&] {
        gpuLightLists.clear();
        firstLightList.clear();
        modelLightLists.clear();
        layerListsValid = false;
    };

    // Fullbright hides all lighting. The next lit frame finds what changed meanwhile.
    if (fullbright) return noLights();

    lighting.Update(level);
    if (lighting.ActiveLights().empty()) return noLights();

    // Ones that reach nothing (outside every sector) aren't sent.
    std::unordered_map<ComponentInstanceID, std::int32_t> indices;
    std::vector<ComponentInstanceID> sent; // indices the other way round
    for (const ComponentInstanceID id : lighting.ActiveLights()) {
        const ComponentLight* component = level.lights.GetInstance(id);
        const SectorLighting::Light* light = lighting.GetLight(id);
        if (component == nullptr || light->reached.empty() || component->intensity <= 0.0f) continue;

        const bool spot = component->type == LightType::SPOT;
        const float inner = std::min(component->innerAngle, component->outerAngle);

        indices[id] = static_cast<std::int32_t>(gpuLights.size());
        sent.push_back(id);
        gpuLights.push_back({
            {light->position.x, light->position.y, light->position.z, light->range},
            {component->color.x * component->intensity, component->color.y * component->intensity, component->color.z * component->intensity,
             std::cos(inner * 0.5f * Constants::DegToRad)},
            {light->direction.x, light->direction.y, light->direction.z,
             spot ? std::cos(component->outerAngle * 0.5f * Constants::DegToRad) : -2.0f}
        });
    }
    AssignShadowSlots(eye, indices);
    if (gpuLights.empty()) return noLights();

    const auto addLights = [&](std::vector<std::int32_t>& list, const std::vector<ComponentInstanceID>& ids) {
        for (const ComponentInstanceID id : ids)
            if (const auto it = indices.find(id); it != indices.end() && std::ranges::find(list, it->second) == list.end()) list.push_back(it->second);
    };

    std::vector<std::vector<std::int32_t>>& lists = layerLightLists;
    const bool keepLists = layerListsValid && layerListVersion == lighting.Version() && layerListLights == sent &&
                           firstLightList.size() == level.sectors.size();
    if (!keepLists) {
        lists.clear();
        firstLightList.clear();
        firstLightList.reserve(level.sectors.size());
        for (int sector = 0; sector < static_cast<int>(level.sectors.size()); ++sector) {
            firstLightList.push_back(static_cast<int>(lists.size()));
            for (int floor = 0; floor < static_cast<int>(level.sectors[sector].floors.size()); ++floor)
                addLights(lists.emplace_back(), lighting.LitBy(sector, floor));
        }
        layerListLights = std::move(sent);
        layerListVersion = lighting.Version();
        layerListsValid = true;
    }
    lightListCount = static_cast<int>(lists.size());

    // A model can stand in one sector and stick out into others, whose lights
    // its own may not have.
    std::vector<std::pair<ComponentInstanceID, std::vector<std::int32_t>>> ownLists;
    std::vector<MapQueries::FloorLayerRef> around;
    std::vector<int> tested;
    for (const ComponentModel& model : level.models.components) {
        const ComponentTransform* transform = level.transforms.Get(model.ownerID);
        const int own = transform != nullptr ? LightListAt(transform->sectorIndex, transform->position) : -1;
        if (own < 0) continue;

        // Half the diagonal of the box it's fitted into.
        const Vector3 size = {transform->scale.x * MODEL_BASE_SIZE, transform->scale.y * MODEL_BASE_SIZE, transform->scale.z * MODEL_BASE_SIZE};
        const float radius = std::sqrt(size.x * size.x + size.y * size.y + size.z * size.z) * 0.5f;
        const Vector3 centre = transform->LocalToWorld(model.offset);

        const bool missesOne = [&] {
            for (int i = 0; i < static_cast<int>(gpuLights.size()); ++i) {
                const Vector4& light = gpuLights[i].positionRange;
                const Vector3 apart = {light.x - centre.x, light.y - centre.y, light.z - centre.z};
                const float reach = light.w + radius;
                if (apart.x * apart.x + apart.y * apart.y + apart.z * apart.z < reach * reach && std::ranges::find(lists[own], i) == lists[own].end())
                    return true;
            }
            return false;
        }();
        if (!missesOne) continue;

        MapQueries::GetFloorsInReach(level, lighting.Portals(), transform->sectorIndex, centre, radius, nullptr, around, tested);

        std::vector<std::int32_t> list = lists[own];
        for (const MapQueries::FloorLayerRef& layer : around) addLights(list, lighting.LitBy(layer.sector, layer.floor));
        if (list.size() == lists[own].size()) continue;

        ownLists.emplace_back(model.instanceID, std::move(list));
    }
    lightListCount = static_cast<int>(lists.size() + ownLists.size());

    if (keepLists && ownLists == modelLists) return;
    modelLists = std::move(ownLists);

    modelLightLists.clear();
    gpuLightLists.assign(static_cast<size_t>(lightListCount) * 2, 0);
    int next = 0;
    const auto write = [&](const std::vector<std::int32_t>& list) {
        gpuLightLists[next * 2] = static_cast<std::int32_t>(gpuLightLists.size());
        gpuLightLists[next * 2 + 1] = static_cast<std::int32_t>(list.size());
        gpuLightLists.insert(gpuLightLists.end(), list.begin(), list.end());
        ++next;
    };
    for (const std::vector<std::int32_t>& list : lists) write(list);
    for (const auto& [model, list] : modelLists) {
        modelLightLists[model] = next;
        write(list);
    }
}

// ============================================================================
// Sprites, stains and particles
// ============================================================================

namespace {
    // GpuSprite::flags.x bits; SPRITE_* in Rendering.vs.glsl.
    constexpr int SPRITE_STATIC = 1;            // turned with its rotation instead of facing the camera
    constexpr int SPRITE_SIZE_FROM_TEXTURE = 2; // width/height are multipliers of the picture's size
    constexpr int SPRITE_BLOB = 4;              // a round shadow instead of a picture
}

GpuSprite RendererCore::PackSprite(const ComponentSprite& sprite, const ComponentTransform& transform) const {
    GpuSprite gpuSprite{};

    // Scale multiplies the picture's own size, which the shader takes
    // from each view's texture (flags.x bit SPRITE_SIZE_FROM_TEXTURE).
    const Vector3 position = transform.LocalToWorld(sprite.offset);
    gpuSprite.positionSize = {position.x, position.y, position.z, std::abs(transform.scale.y)};

    gpuSprite.color = sprite.color;
    gpuSprite.light = {sprite.color.x, sprite.color.y, sprite.color.z, -1.0f};

    gpuSprite.textureIndices0 = {
        GetTextureRegionIndex(sprite.textureFileNames[0]),
        GetTextureRegionIndex(sprite.textureFileNames[1]),
        GetTextureRegionIndex(sprite.textureFileNames[2]),
        GetTextureRegionIndex(sprite.textureFileNames[3])
    };

    gpuSprite.textureIndices1 = {
        GetTextureRegionIndex(sprite.textureFileNames[4]),
        GetTextureRegionIndex(sprite.textureFileNames[5]),
        GetTextureRegionIndex(sprite.textureFileNames[6]),
        GetTextureRegionIndex(sprite.textureFileNames[7])
    };

    // Directional sprites face the rotation's local +Z, flattened onto the map.
    const Vector3 facing = QuaternionMath::Rotate(transform.rotation, QuaternionMath::LocalForward());
    gpuSprite.data = {std::abs(transform.scale.x), static_cast<float>(sprite.sideCount), facing.x, facing.z};

    const Quaternion rotation = sprite.isStatic ? transform.rotation.Normalized() : Quaternion::Identity();
    gpuSprite.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};

    const Entity* owner = LevelManager::CurrentLevel().GetEntity(sprite.ownerID);
    gpuSprite.flags = {(sprite.isStatic ? SPRITE_STATIC : 0) | SPRITE_SIZE_FROM_TEXTURE, 0, owner != nullptr ? owner->state : 0, 0};
    return gpuSprite;
}

void RendererCore::BuildShadowSprites() {
    const Level& level = LevelManager::CurrentLevel();
    gpuSprites.clear();

    for (const ComponentSprite& sprite : level.sprites.components) {
        const ComponentTransform* transform = level.transforms.Get(sprite.ownerID);
        if (transform == nullptr || !CastsShadow(*shadowPass, sprite, *transform)) continue;

        const Entity* owner = level.GetEntity(sprite.ownerID);
        if (owner != nullptr && owner->HasFlag(Entity::EntityFlag::MASK_ONLY)) continue;
        gpuSprites.push_back(PackSprite(sprite, *transform));
    }
    spriteCount = static_cast<int>(gpuSprites.size());
}

float RendererCore::ModelFootprint(const std::string& fileName) {
    if (const auto it = modelFootprints.find(fileName); it != modelFootprints.end()) return it->second;

    const std::optional<ModelCache::Result> loaded = ModelCache::Find(fileName);
    if (!loaded.has_value()) return 0.0f; // still being read

    // Half the box a model is fitted into, for one that only its bones place.
    float width = MODEL_BASE_SIZE * 0.5f;
    if (loaded->model != nullptr) {
        float low[2] = {1e9f, 1e9f}, high[2] = {-1e9f, -1e9f};
        for (const ModelLoader::ModelDraw& draw : loaded->model->draws) {
            const ModelLoader::ModelMesh& mesh = loaded->model->meshes[draw.meshIndex];
            if (mesh.skinIndex >= 0) continue;
            for (const ModelLoader::ModelVertex& vertex : mesh.vertices)
                for (int axis = 0; axis < 2; ++axis) {
                    const auto& row = draw.localTransform.m[axis * 2];
                    const float at = row[0] * vertex.position[0] + row[1] * vertex.position[1] + row[2] * vertex.position[2] + row[3];
                    low[axis] = std::min(low[axis], at);
                    high[axis] = std::max(high[axis], at);
                }
        }
        if (high[0] > low[0]) width = (high[0] - low[0] + high[1] - low[1]) * 0.5f * MODEL_BASE_SIZE;
    }
    return modelFootprints[fileName] = width;
}

void RendererCore::AddBlobShadows() {
    const Level& level = LevelManager::CurrentLevel();

    // `width`: the thing's, in world units.
    const auto add = [&](const ComponentTransform& transform, const Vector3& position, const float width, const float opacity) {
        if (width <= 0.0f || transform.sectorIndex < 0 || transform.sectorIndex >= static_cast<int>(level.sectors.size())) return;

        const Sector& sector = level.sectors[transform.sectorIndex];
        const Vector2 at = {position.x, position.z};
        const int layer = MapQueries::FindFloorAtHeight(sector, at, position.y);
        if (layer < 0) return;

        // Smaller and fainter the higher it is, gone at three times its width.
        const SectorSurface& surface = sector.floors[layer].floor;
        const float floor = MapQueries::SurfaceHeightAt(sector, surface, at);
        const float nearness = 1.0f - std::max(position.y - floor, 0.0f) / (width * 3.0f);
        if (nearness <= 0.0f || position.y < floor - width) return;

        const float slopeX = MapQueries::SurfaceHeightAt(sector, surface, {at.x + 1.0f, at.y}) - floor;
        const float slopeZ = MapQueries::SurfaceHeightAt(sector, surface, {at.x, at.y + 1.0f}) - floor;
        const float flatten = 1.0f / std::sqrt(slopeX * slopeX + slopeZ * slopeZ + 1.0f);
        const Vector3 normal = {-slopeX * flatten, flatten, -slopeZ * flatten};

        // Turns the picture's +Z, the way it faces, onto the floor's normal.
        const float length = std::sqrt(normal.y * normal.y + normal.x * normal.x + (1.0f + normal.z) * (1.0f + normal.z));
        const Quaternion rotation = {-normal.y / length, normal.x / length, 0.0f, (1.0f + normal.z) / length};
        const Vector3 up = QuaternionMath::Rotate(rotation, {0.0f, 1.0f, 0.0f});

        // Just over the stains.
        constexpr float LIFT = 0.1f;
        const float size = width * (0.5f + 0.5f * nearness);
        const Vector3 bottom = Vector3{position.x, floor, position.z} + normal * LIFT - up * (size * 0.5f);

        GpuSprite blob{};
        blob.positionSize = {bottom.x, bottom.y, bottom.z, size};
        blob.color = {0.0f, 0.0f, 0.0f, 0.6f * nearness * opacity};
        blob.light = {0.0f, 0.0f, 0.0f, -1.0f};
        blob.data = {size, static_cast<float>(SIDECOUNT_SINGLE), 0.0f, 1.0f};
        blob.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
        blob.flags = {SPRITE_STATIC | SPRITE_BLOB, 0, 0, 0};
        gpuSprites.push_back(blob);
    };

    const auto shows = [&](const ID ownerID, const bool ownerEnabled, const ComponentTransform* transform) {
        if (transform == nullptr || !ownerEnabled || IsEntityCulled(*transform)) return false;
        const Entity* owner = level.GetEntity(ownerID);
        return owner == nullptr || !owner->HasFlag(Entity::EntityFlag::MASK_ONLY);
    };

    for (const ComponentSprite& sprite : level.sprites.components) {
        if (sprite.shadow != ShadowMode::BLOB || !sprite.isActive) continue;
        const ComponentTransform* transform = level.transforms.Get(sprite.ownerID);
        if (shows(sprite.ownerID, sprite.ownerEnabled, transform))
            add(*transform, transform->LocalToWorld(sprite.offset), MapQueries::SpriteWorldSize(sprite, *transform).x, std::clamp(sprite.color.w, 0.0f, 1.0f));
    }

    for (const ComponentModel& model : level.models.components) {
        if (model.shadow != ShadowMode::BLOB || model.fileName.empty() || model.drawAsViewModel) continue;
        const ComponentTransform* transform = level.transforms.Get(model.ownerID);
        if (shows(model.ownerID, model.ownerEnabled, transform))
            add(*transform, transform->LocalToWorld(model.offset),
                ModelFootprint(model.fileName) * (std::abs(transform->scale.x) + std::abs(transform->scale.z)) * 0.5f, 1.0f);
    }
}

void RendererCore::BuildGpuSprites() {
    gpuSprites.clear();
    ClearMaskOnly(MaskSource::Sprites);

    Level& level = LevelManager::CurrentLevel();

    // One flat or camera-facing image with a texture region already looked up.
    const auto addImage = [&](const Vector3& bottomCentre, const float size, const Vector4& color, const int sectorIndex,
                              const int region, const Quaternion* flatRotation) {
        GpuSprite gpuSprite{};
        gpuSprite.positionSize = {bottomCentre.x, bottomCentre.y, bottomCentre.z, size};
        gpuSprite.color = color;
        gpuSprite.light = {color.x, color.y, color.z,
                           static_cast<float>(LightListAt(sectorIndex, {bottomCentre.x, bottomCentre.y + size * 0.5f, bottomCentre.z}))};

        if (sectorIndex >= 0 && sectorIndex < static_cast<int>(level.sectors.size())) {
            const Vector3 light = SectorLight(level.sectors[sectorIndex]);
            gpuSprite.color.x -= (255.0f - light.x) / 255.0f;
            gpuSprite.color.y -= (255.0f - light.y) / 255.0f;
            gpuSprite.color.z -= (255.0f - light.z) / 255.0f;
        }

        gpuSprite.textureIndices0 = {region, region, region, region};
        gpuSprite.textureIndices1 = {region, region, region, region};
        gpuSprite.data = {size, static_cast<float>(SIDECOUNT_SINGLE), 0.0f, 1.0f};

        const Quaternion rotation = flatRotation != nullptr ? *flatRotation : Quaternion::Identity();
        gpuSprite.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
        gpuSprite.flags = {flatRotation != nullptr ? SPRITE_STATIC : 0, 0, 0, 0};

        gpuSprites.push_back(gpuSprite);
    };

    // Stains first: they're on the surfaces, so everything else draws over them.
    for (const ParticleSystem::Stain& stain : ParticleSystem::Stains()) {
        const int region = GetTextureRegionIndex(stain.texture);
        if (region < 0) continue;

        Vector4 color = stain.color;
        // The last quarter of a timed stain's life fades it out.
        if (stain.lifetime > 0.0f) color.w *= std::min(1.0f, (stain.lifetime - stain.age) / (stain.lifetime * 0.25f));

        addImage(stain.bottomCentre, stain.size, color, stain.sectorIndex, region, &stain.rotation);
    }

    AddBlobShadows();

    for (ComponentSprite& spriteComponent : level.sprites.components) {
        if (!spriteComponent.isActive || spriteComponent.ownerID == hiddenBodyID) continue;

        // A disabled entity's sprites are hidden in game; the editor camera
        // still shows them, dimmed.
        if (!spriteComponent.ownerEnabled && !useEditorCamera) continue;

        ComponentTransform* transform = level.transforms.Get(spriteComponent.ownerID);

        if (IsEntityCulled(*transform)) continue;


        GpuSprite gpuSprite = PackSprite(spriteComponent, *transform);

        gpuSprite.light = {spriteComponent.color.x, spriteComponent.color.y, spriteComponent.color.z,
                           static_cast<float>(LightListAt(transform->sectorIndex, transform->position))};

        if (transform->sectorIndex >= 0 &&transform->sectorIndex < static_cast<int>(level.sectors.size())) {
            const Vector3 light = SectorLight(level.sectors[transform->sectorIndex]);

            gpuSprite.color = {
                spriteComponent.color.x - (255.0f - light.x) / 255.0f,
                spriteComponent.color.y - (255.0f - light.y) / 255.0f,
                spriteComponent.color.z - (255.0f - light.z) / 255.0f,
                spriteComponent.color.w
            };
        }

        if (!spriteComponent.ownerEnabled) {
            constexpr float DISABLED_DIM = 0.35f;
            gpuSprite.color.x *= DISABLED_DIM;
            gpuSprite.color.y *= DISABLED_DIM;
            gpuSprite.color.z *= DISABLED_DIM;
            gpuSprite.light.x *= DISABLED_DIM;
            gpuSprite.light.y *= DISABLED_DIM;
            gpuSprite.light.z *= DISABLED_DIM;
        }

        const Entity* owner = level.GetEntity(spriteComponent.ownerID);
        gpuSprite.flags.y = EntityMetaData(spriteComponent.ownerID);
        gpuSprite.flags.w = owner != nullptr ? PackShaderMask(owner->shaderMask, owner->HasFlag(Entity::EntityFlag::MASK_ONLY), MaskSource::Sprites) : 0;

        gpuSprites.push_back(gpuSprite);
    }

    // Particles after the sprites, so their faded edges blend over them.
    for (const ParticleSystem::Particle& particle : ParticleSystem::Particles()) {
        const ParticleSystem::Style& style = *particle.style;
        const float life = std::min(particle.age / particle.lifetime, 1.0f);

        const std::size_t frame = style.animate
            ? std::min(static_cast<std::size_t>(life * static_cast<float>(style.textures.size())), style.textures.size() - 1)
            : static_cast<std::size_t>(particle.textureIndex);
        const int region = GetTextureRegionIndex(style.textures[frame]);
        if (region < 0) continue;

        const float size = particle.size * (1.0f + (style.sizeEnd - 1.0f) * life);
        const Vector4 color = {
            style.colorStart.x + (style.colorEnd.x - style.colorStart.x) * life,
            style.colorStart.y + (style.colorEnd.y - style.colorStart.y) * life,
            style.colorStart.z + (style.colorEnd.z - style.colorStart.z) * life,
            style.colorStart.w + (style.colorEnd.w - style.colorStart.w) * life
        };
        const Vector3 bottomCentre = {particle.position.x, particle.position.y - size * 0.5f, particle.position.z};
        addImage(bottomCentre, size, color, particle.sectorIndex, region, nullptr);
    }

    spriteCount = static_cast<int>(gpuSprites.size());
}

// ============================================================================
// Collider debug view, entity markers, runtime editor gizmos
// ============================================================================

void RendererCore::BuildGpuColliders() {
    CollisionMeshes::Resolve(LevelManager::CurrentLevel(), false);
    const Level& level = LevelManager::CurrentLevel();

    gpuColliders.clear();
    std::vector<MeshPlacement> meshes;

    for (const ComponentCollider& collider : level.colliders.ActiveColliders()) {
        const ComponentTransform* transform = level.transforms.Get(collider.ownerID);

        if (collider.type == COLLIDERTYPE_MESH) {
            if (const MeshPlacement mesh = CollisionMeshes::Place(*transform, collider); mesh.mesh != nullptr) meshes.push_back(mesh);
            continue;
        }

        GpuCollider gpuCollider;

        // The collider's bottom, as physics and Raycast place it: a sphere or
        // capsule rests on it, a box stands on it. The shader draws them
        // around a centre, so lift that by half the height.
        const Vector3 position = collider.Base(*transform);
        const float height = collider.Height(*transform);
        const float radius = collider.Radius(*transform);
        const Vector3 size = collider.WorldSize(*transform);

        gpuCollider.positionType.x = position.x;
        gpuCollider.positionType.y = position.y + height * 0.5f;
        gpuCollider.positionType.z = position.z;

        // The ColliderType: 0 sphere, 1 box, 2 capsule.
        gpuCollider.positionType.w = static_cast<float>(collider.type);

        // World sizes: x is a sphere's or capsule's radius, xyz a box's size.
        gpuCollider.scale.x = collider.IsRound() ? radius : size.x;
        gpuCollider.scale.y = size.y;
        gpuCollider.scale.z = size.z;
        // A capsule's caps sit this far above and below the centre.
        gpuCollider.scale.w = collider.type == COLLIDERTYPE_CAPSULE ? height * 0.5f - radius : 0.0f;

        gpuColliders.push_back(gpuCollider);
    }

    // A mesh's outline is drawn a batch of lines at a time (type 3): scale.x
    // is where its lines are in this buffer, scale.y how many. They come
    // after everything that's drawn, a line in each: from positionType.xyz
    // to scale.xyz.
    constexpr std::size_t LINES_PER_BATCH = COLLIDER_VERTICES_PER_COLLIDER / 2;
    std::size_t batches = 0;
    for (const MeshPlacement& mesh : meshes) batches += (mesh.mesh->edges.size() + LINES_PER_BATCH - 1) / LINES_PER_BATCH;

    colliderCount = static_cast<int>(gpuColliders.size() + batches);
    std::size_t firstLine = static_cast<std::size_t>(colliderCount);
    for (const MeshPlacement& mesh : meshes)
        for (std::size_t from = 0; from < mesh.mesh->edges.size(); from += LINES_PER_BATCH) {
            const std::size_t count = std::min(LINES_PER_BATCH, mesh.mesh->edges.size() - from);
            GpuCollider batch{};
            batch.positionType.w = static_cast<float>(COLLIDERTYPE_MESH);
            batch.scale.x = static_cast<float>(firstLine);
            batch.scale.y = static_cast<float>(count);
            gpuColliders.push_back(batch);
            firstLine += count;
        }
    for (const MeshPlacement& mesh : meshes)
        for (const CollisionMesh::Edge& edge : mesh.mesh->edges) {
            const Vector3 a = mesh.ToWorld(edge.a), b = mesh.ToWorld(edge.b);
            gpuColliders.push_back({{a.x, a.y, a.z, 0.0f}, {b.x, b.y, b.z, 0.0f}});
        }
}

void RendererCore::BuildGpuEntityMarkers() {
    const Level& level = LevelManager::CurrentLevel();

    gpuEntityMarkers.clear();

    for (const ComponentTransform& transform : level.transforms.components)
        gpuEntityMarkers.push_back({transform.position.x, transform.position.y, transform.position.z, 0.0f});

    entityMarkerCount = static_cast<int>(gpuEntityMarkers.size());
}

/// Runtime editor gizmos: a facing arrow on every entity and a frustum on
/// every camera. Drawn in the scene rather than over it, so they read apart
/// from the transform gizmo's screen-sized axis arrows. Only where they are
/// goes to the GPU; Rendering.vs.glsl (RenderEditorGizmoVertex) makes their
/// triangles, sizes them in screen pixels and lights them.

namespace {
    // Lengths in world units; entities face local +Z. The shader holds the
    // arrow's and beams' own sizes and colours.
    constexpr float FACING_ARROW_LIFT = 1.0f; // off the feet, so it clears the floor
    constexpr float CAMERA_FRUSTUM_DEPTH = 8.0f;

    void AddBeam(std::vector<GpuEditorGizmo>& beams, const Vector3& a, const Vector3& b) {
        beams.push_back({{a.x, a.y, a.z, 0.0f}, {b.x, b.y, b.z, 0.0f}});
    }

    // A pyramid from the eye along the view, with a triangle past its top
    // edge marking up: 15 edges.
    void AddCameraFrustum(
        std::vector<GpuEditorGizmo>& beams,
        const Vector3& eye,
        const ComponentCamera& camera,
        const Quaternion& entityRotation,
        const float aspectRatio
    ) {
        // Where the camera looks: before Play adds the entity's rotation
        // (LevelSystem), add it here too, so the gizmo turns with the entity.
        ComponentCamera drawn = camera;
        if (!camera.entityRotationApplied) CameraSystem::AddEntityRotation(entityRotation, drawn.yaw, drawn.pitch);

        drawn.viewPitch = camera.rotationOffset.x;
        drawn.viewYaw = camera.rotationOffset.y;
        drawn.viewRoll = camera.rotationOffset.z;

        Vector3 forward, right, up;
        CameraSystem::DrawnBasis(drawn, forward, right, up);
        const Vector3 left = right * -1.0f;

        const float halfHeight = CAMERA_FRUSTUM_DEPTH * std::tan(camera.fov * Constants::DegToRad * 0.5f);
        const float halfWidth = halfHeight * aspectRatio;
        const Vector3 farCentre = eye + forward * CAMERA_FRUSTUM_DEPTH;

        const Vector3 corners[4] = {
            farCentre + left * halfWidth + up * halfHeight,
            farCentre - left * halfWidth + up * halfHeight,
            farCentre - left * halfWidth - up * halfHeight,
            farCentre + left * halfWidth - up * halfHeight
        };

        for (int i = 0; i < 4; ++i) {
            AddBeam(beams, eye, corners[i]);
            AddBeam(beams, corners[i], corners[(i + 1) % 4]);
        }

        const Vector3 upTip = farCentre + up * (halfHeight * 1.6f);
        const Vector3 upLeft = farCentre + left * (halfWidth * 0.4f) + up * (halfHeight * 1.1f);
        const Vector3 upRight = farCentre - left * (halfWidth * 0.4f) + up * (halfHeight * 1.1f);

        AddBeam(beams, upLeft, upTip);
        AddBeam(beams, upTip, upRight);
        AddBeam(beams, upRight, upLeft);
    }

    // Thin lines in one colour, for GpuEditorGizmo::b.w.
    struct LineDrawer {
        std::vector<GpuEditorGizmo>& beams;
        float color = 0.0f;

        LineDrawer(std::vector<GpuEditorGizmo>& beams, const Vector3& rgb) : beams(beams) {
            // As bright as the hue goes, so a dim light's outline still shows; a black one's is white.
            const float brightest = std::max({rgb.x, rgb.y, rgb.z});
            const auto channel = [&](const float value) {
                return brightest > 0.0f ? std::round(std::clamp(value / brightest, 0.0f, 1.0f) * 255.0f) : 255.0f;
            };
            color = 1.0f + channel(rgb.x) + channel(rgb.y) * 256.0f + channel(rgb.z) * 65536.0f;
        }

        void Line(const Vector3& a, const Vector3& b) const {
            beams.push_back({{a.x, a.y, a.z, 0.0f}, {b.x, b.y, b.z, color}});
        }

        // Part of a circle: centre + u * cos + v * sin, over these angles in radians.
        void Arc(const Vector3& centre, const Vector3& u, const Vector3& v, const float from, const float to, const int segments) const {
            Vector3 last = centre + u * std::cos(from) + v * std::sin(from);
            for (int i = 1; i <= segments; ++i) {
                const float angle = from + (to - from) * static_cast<float>(i) / static_cast<float>(segments);
                const Vector3 next = centre + u * std::cos(angle) + v * std::sin(angle);
                Line(last, next);
                last = next;
            }
        }

        void Circle(const Vector3& centre, const Vector3& u, const Vector3& v) const {
            Arc(centre, u, v, 0.0f, Constants::Pi * 2.0f, 64);
        }
    };

    // How far a Light shines: a Point's sphere, or a Spot's cone, which ends
    // on that sphere.
    void AddLightOutline(std::vector<GpuEditorGizmo>& beams, const ComponentLight& light, const ComponentTransform& transform, const Vector3& eye) {
        const LineDrawer draw(beams, light.color);
        const Vector3 position = transform.LocalToWorld(light.offset);
        const float range = light.range;
        if (range <= 0.0f) return;

        if (light.type == LightType::POINT) {
            const Vector3 x = {range, 0.0f, 0.0f}, y = {0.0f, range, 0.0f}, z = {0.0f, 0.0f, range};
            draw.Circle(position, x, z);
            draw.Circle(position, x, y);
            draw.Circle(position, z, y);

            // The sphere's edge as seen from here; none from inside it.
            const Vector3 toEye = eye - position;
            const float distance = std::sqrt(Vector3Math::LengthSquared(toEye));
            if (distance > range * 1.001f) {
                const Vector3 axis = toEye * (1.0f / distance);
                const Vector3 side = Vector3Math::Normalized(std::abs(axis.y) < 0.9f ? Vector3{-axis.z, 0.0f, axis.x} : Vector3{0.0f, axis.z, -axis.y});
                const Vector3 up = {axis.y * side.z - axis.z * side.y, axis.z * side.x - axis.x * side.z, axis.x * side.y - axis.y * side.x};
                const float sine = range / distance;
                const float radius = range * std::sqrt(1.0f - sine * sine);
                draw.Circle(position + axis * (range * sine), side * radius, up * radius);
            }
            return;
        }

        const Quaternion rotation = transform.rotation.Normalized();
        const Vector3 forward = QuaternionMath::Rotate(rotation, QuaternionMath::LocalForward());
        const Vector3 right = QuaternionMath::Rotate(rotation, {1.0f, 0.0f, 0.0f});
        const Vector3 up = QuaternionMath::Rotate(rotation, {0.0f, 1.0f, 0.0f});

        const float outer = light.outerAngle * 0.5f * Constants::DegToRad;
        const float inner = std::min(light.innerAngle, light.outerAngle) * 0.5f * Constants::DegToRad;

        const auto ring = [&](const float angle) {
            const float radius = range * std::sin(angle);
            draw.Circle(position + forward * (range * std::cos(angle)), right * radius, up * radius);
        };
        ring(outer);
        if (inner > 0.0f && inner < outer) ring(inner); // the fully lit middle

        const Vector3 tip = forward * range;
        for (const Vector3& side : {right * range, up * range}) {
            draw.Line(position, position + tip * std::cos(outer) + side * std::sin(outer));
            draw.Line(position, position + tip * std::cos(outer) - side * std::sin(outer));
            draw.Arc(position, tip, side, -outer, outer, 24); // the rounded end
        }
    }
}

void RendererCore::BuildGpuEditorGizmos(
    const ID cameraOwner,
    const ComponentTransform& viewTransform,
    const ComponentCamera& viewCamera
) {
    const Level& level = LevelManager::CurrentLevel();

    gpuEditorGizmos.clear();
    gpuEditorGizmos.reserve(level.transforms.components.size() + level.cameras.components.size() * 15);

    // What the shader sizes them by: depth along the view, so a gizmo keeps
    // its width on screen.
    editorGizmoEye = viewTransform.position;
    editorGizmoForward = Vector3Math::Normalized(CameraSystem::GetCameraForwardEngineSpace(viewCamera.yaw, viewCamera.pitch));
    editorGizmoWorldPerPixel = screenHeight > 0
        ? 2.0f * std::tan(viewCamera.fov * Constants::DegToRad * 0.5f) / static_cast<float>(screenHeight)
        : 0.0f;

    for (const ComponentTransform& transform : level.transforms.components) {
        if (transform.ownerID == cameraOwner) continue;

        const Vector3 facing = QuaternionMath::Rotate(transform.rotation, {0.0f, 0.0f, 1.0f});
        if (Vector3Math::LengthSquared(facing) <= Constants::Epsilon) continue;

        const Vector3 origin = transform.position + Vector3{0.0f, FACING_ARROW_LIFT, 0.0f};
        const Vector3 direction = Vector3Math::Normalized(facing);
        gpuEditorGizmos.push_back({{origin.x, origin.y, origin.z, 0.0f}, {direction.x, direction.y, direction.z, 0.0f}});
    }

    editorGizmoArrowCount = static_cast<int>(gpuEditorGizmos.size());

    // The aspect the camera would get if it were the one drawing.
    const float aspectRatio = screenHeight > 0 ? static_cast<float>(screenWidth) / static_cast<float>(screenHeight) : 1.0f;

    for (const ComponentCamera& camera : level.cameras.components) {
        if (camera.ownerID == cameraOwner) continue;

        const ComponentTransform* transform = level.transforms.Get(camera.ownerID);

        // Where the renderer puts the eye: the feet plus an active
        // controller's eye height.
        Vector3 eye = transform->position;

        for (const ComponentPlayerController& controller : level.playerControllers.components) {
            if (controller.ownerID != camera.ownerID || !controller.isActive) continue;

            if (controller.IsThirdPerson()) {
                // The level start adds the entity's rotation to the view.
                ComponentCamera placed = camera;
                if (!placed.entityRotationApplied) CameraSystem::AddEntityRotation(transform->rotation, placed.yaw, placed.pitch);
                eye = PlayerCamera::EyePosition(level, placed);
            }
            else eye.y += controller.EyeHeight();
            break;
        }

        // A running player's camera entity is where the view is drawn already.
        const ComponentPlayerController* placer = PlayerCamera::ControllerOf(level, camera.ownerID);
        if (placer == nullptr || !placer->cameraMeasured) eye += camera.positionOffset;

        AddCameraFrustum(gpuEditorGizmos, eye, camera, transform->rotation, aspectRatio);
    }

    // Only selected Lights: every one's at once would hide the level. Ones
    // that are off too, as they're still being placed.
    for (const ComponentLight& light : level.lights.components) {
        if ((EntityMetaData(light.ownerID) & SURFACE_META_SELECTED) == 0) continue;
        if (const ComponentTransform* transform = level.transforms.Get(light.ownerID))
            AddLightOutline(gpuEditorGizmos, light, *transform, editorGizmoEye);
    }

    editorGizmoBeamCount = static_cast<int>(gpuEditorGizmos.size()) - editorGizmoArrowCount;
}

// ============================================================================
// Visibility culling
// ============================================================================

void RendererCore::UpdateVisibleSectors(
    const Level& level,
    const ComponentCamera& camera,
    const ComponentTransform& renderCameraTransform
) {
    // The camera entity's own sector as the hint - it's almost always right.
    const int cameraSector = MapQueries::FindSectorContainingPoint(
        level.sectors,
        {renderCameraTransform.position.x, renderCameraTransform.position.z},
        renderCameraTransform.sectorIndex
    );

    UpdateVisibleSectorsFrom(level, cameraSector, camera.projection * camera.view);
}

void RendererCore::UpdateVisibleSectorsFrom(const Level& level, const int startSector, const Matrix4& viewProjection) {
    ProfileZone("visibility");

    const size_t sectorCount = level.sectors.size();

    MapQueries::GetVisibleSectors(
        level,
        startSector,
        viewProjection,
        static_cast<float>(screenWidth),
        static_cast<float>(screenHeight),
        visibleSectors
    );

    sectorVisible.assign(sectorCount, 0);
    sectorShowsEntities.assign(sectorCount, 0);

    for (const Sector* sector : visibleSectors) {
        const size_t index = static_cast<size_t>(sector - level.sectors.data());

        sectorVisible[index] = 1;
        sectorShowsEntities[index] = 1;

        for (const Sector* neighbour : sector->neighbors)
            if (neighbour != nullptr) sectorShowsEntities[static_cast<size_t>(neighbour - level.sectors.data())] = 1;
    }

    visibilityCulling = true;
}

// Indices the culling data doesn't cover (outside every sector, or a level
// that changed size since the last frame) are drawn, never hidden.
bool RendererCore::IsSectorCulled(const int sectorIndex) const {
    return visibilityCulling &&
           sectorIndex >= 0 &&
           sectorIndex < static_cast<int>(sectorVisible.size()) &&
           !sectorVisible[sectorIndex];
}

// A wall is seen from one of its sectors, so it is hidden only when every
// sector it has is. A wall with no sector at all is always drawn.
bool RendererCore::IsWallCulled(const Level& level, const Wall& wall) const {
    if (!visibilityCulling) return false;

    bool hasSector = false;

    for (const ID sectorID : {wall.frontSector, wall.backSector}) {
        const Sector* sector = MapQueries::GetSectorByID(level, sectorID);
        if (sector == nullptr) continue;

        hasSector = true;
        if (!IsSectorCulled(static_cast<int>(sector - level.sectors.data()))) return false;
    }

    return hasSector;
}

bool RendererCore::IsEntityCulled(const ComponentTransform& transform) const {
    return visibilityCulling &&
           transform.sectorIndex >= 0 &&
           transform.sectorIndex < static_cast<int>(sectorShowsEntities.size()) &&
           !sectorShowsEntities[transform.sectorIndex];
}

// ============================================================================
// Camera
// ============================================================================

RendererCore::FrameCamera RendererCore::ResolveFrameCamera(Level& level, ComponentCamera*& camera, ComponentTransform*& cameraTransform) {
    camera = nullptr;
    cameraTransform = nullptr;
    hiddenBodyID = INVALID_ENTITY_ID;
    viewModelCameraID = INVALID_ENTITY_ID;
    viewModelsDrawn = false;

    if (useEditorCamera) {
        camera = GetEditorCamera();
        cameraTransform = GetEditorCameraTransform();

        if (camera == nullptr || cameraTransform == nullptr) [[unlikely]] {
            spdlog::error("{}::Update failed: editor camera was not created", GetName());
            return FrameCamera::Failed;
        }

        return FrameCamera::Ready;
    }

    camera = LevelSystem::GetActiveCamera(level);

    if (camera == nullptr || !camera->ownerEnabled) [[unlikely]] return FrameCamera::NoCamera;

    cameraTransform = level.transforms.Get(camera->ownerID);
    hiddenBodyID = PlayerCamera::HiddenBodyOf(level, *camera);

    const ComponentPlayerController* viewer = PlayerCamera::ViewerOf(level, *camera);
    if (viewer == nullptr || !viewer->IsThirdPerson()) viewModelCameraID = camera->ownerID;
    return FrameCamera::Ready;
}

ComponentTransform RendererCore::ComputeRenderCameraTransform(Level& level, ComponentCamera& cameraRef, const ComponentTransform& cameraTransformRef) {
    if (useEditorCamera) return cameraTransformRef;

    // The player's eye, with the view bob, smooth steps and view effects.
    return PlayerCamera::DrawnView(level, cameraRef, cameraTransformRef);
}

// ============================================================================
// View models
// ============================================================================

bool RendererCore::IsFrameViewModel(const ID ownerID) const {
    if (viewModelCameraID == INVALID_ENTITY_ID) return false;

    const Level& level = LevelManager::CurrentLevel();
    for (const Entity* entity = level.GetEntity(ownerID); entity != nullptr; entity = level.GetEntity(entity->parentID))
        if (entity->id == viewModelCameraID) return true;
    return false;
}

bool RendererCore::PrepareViewModels(const ComponentCamera& camera, const Vector3& eye) {
    // An open automap that hides the game hides them too, as in Doom.
    if (viewModelCameraID == INVALID_ENTITY_ID || (automapFrame != nullptr && AutomapSettings::Current().backgroundColor.w >= 1.0f)) return false;

    const Level& level = LevelManager::CurrentLevel();
    const bool any = std::ranges::any_of(level.models.components, [&](const ComponentModel& model) {
        return model.drawAsViewModel && model.ownerEnabled && !model.fileName.empty() && IsFrameViewModel(model.ownerID);
    });
    if (!any) return false;

    const ComponentTransform* transform = level.transforms.Get(camera.ownerID);
    viewModelSector = transform != nullptr ? transform->sectorIndex : -1;
    viewModelLightList = LightListAt(viewModelSector, eye);
    viewModelDrawOrder = camera.viewModelDrawOrder;
    return true;
}

GpuModelInstance RendererCore::PackModel(const ComponentModel& model, const ComponentTransform& transform) {
    const Level& level = LevelManager::CurrentLevel();

    // View models are lit where the eye is, so theirs aren't kept.
    const auto index = static_cast<size_t>(&model - level.models.components.data());
    const bool keep = !drawingViewModels && index < modelPacked.size();
    if (keep && modelPacked[index]) {
        const GpuModelInstance& packed = packedModels[index];
        maskOnlyIn[static_cast<int>(MaskSource::Models)] |= (packed.info.y & 256) != 0;
        return packed;
    }

    ComponentTransform placed = transform;
    if (drawingViewModels) placed.sectorIndex = viewModelSector;

    GpuModelInstance instance = Models::BuildModelInstance(placed, model.offset, level, fullbright);
    // The component's colour tints the sector light, as a sprite's does.
    const Vector3 tint = {std::max(model.color.x, 0.0f), std::max(model.color.y, 0.0f), std::max(model.color.z, 0.0f)};
    instance.color.x *= tint.x;
    instance.color.y *= tint.y;
    instance.color.z *= tint.z;
    instance.color.w = static_cast<float>(EntityMetaData(model.ownerID));
    instance.light = {tint.x, tint.y, tint.z, static_cast<float>(ModelLightList(model, transform))};
    // For the project's vertex shader (Vertex() in Rendering.vs.glsl).
    const Entity* owner = level.GetEntity(model.ownerID);
    instance.info = {owner != nullptr ? owner->state : 0,
                     owner != nullptr ? PackShaderMask(owner->shaderMask, owner->HasFlag(Entity::EntityFlag::MASK_ONLY), MaskSource::Models) : 0, 0, 0};

    if (keep) {
        packedModels.resize(modelPacked.size());
        packedModels[index] = instance;
        modelPacked[index] = 1;
    }
    return instance;
}

bool RendererCore::SkipsModel(const ComponentModel& model, const ComponentTransform& transform) const {
    if (shadowPass != nullptr) return !CastsShadow(*shadowPass, model, transform);

    const bool viewModel = model.drawAsViewModel && !useEditorCamera;
    if (viewModel != drawingViewModels) return true;
    if (viewModel) return !IsFrameViewModel(model.ownerID);

    return model.ownerID == hiddenBodyID || IsEntityCulled(transform);
}

// ============================================================================
// Gateways
// ============================================================================

namespace RendererGpu::GatewayMath {
    // How far the box reaches behind its wall: more than the near plane, so
    // a camera standing in the opening still sees through it.
    float BoxDepth(const ComponentCamera& camera) {
        return std::max(camera.nearPlane * 4.0f, 0.25f);
    }

    // Only a camera this near the opening needs the whole box. Further away
    // its sides could show beside the opening (on a wall in line with them,
    // past a two-sided gateway), where the view through it has nothing.
    bool NeedsWholeBox(const Gateways::Opening& opening, const Vector2 eye, const float boxDepth) {
        return opening.SideDistance(eye) < boxDepth * 2.0f;
    }

    // Opening::MapPoint undone: a point past the exit wall to where it is
    // seen, beyond the opening.
    Matrix4 ExitToEntry(const Gateways::Opening& opening) {
        const float c = opening.cosTurn;
        const float s = opening.sinTurn;
        const Vector2 entry = opening.centre;
        const Vector2 exit = opening.exitCentre;

        Matrix4 matrix = Matrix4::Identity();
        matrix.m[0][0] = c;
        matrix.m[0][2] = s;
        matrix.m[0][3] = entry.x - c * exit.x - s * exit.y;
        matrix.m[1][3] = -opening.heightOffset;
        matrix.m[2][0] = -s;
        matrix.m[2][2] = c;
        matrix.m[2][3] = entry.y + s * exit.x - c * exit.y;
        return matrix;
    }

    std::array<Vector3, 4> OpeningCorners(const Gateways::Opening& opening) {
        const Vector2 start = opening.StartPoint();
        const Vector2 end = opening.EndPoint();

        return {
            Vector3{start.x, opening.bottom, start.y},
            Vector3{end.x, opening.bottom, end.y},
            Vector3{end.x, opening.top, end.y},
            Vector3{start.x, opening.top, start.y}
        };
    }

    // The pixels (x, y, width, height from the bottom left) the opening can
    // cover, within `bounds`. Corners at or behind the eye could land
    // anywhere, so then it is all of `bounds`. False when it is off them.
    bool OpeningScreenRect(const Gateways::Opening& opening, const Matrix4& viewProjection,
                           const int screenWidth, const int screenHeight, const int bounds[4], int out[4]) {
        const Matrix4& m = viewProjection;

        float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
        bool any = false;
        bool behindEye = false;

        for (const Vector3& corner : OpeningCorners(opening)) {
            const float x = m.m[0][0] * corner.x + m.m[0][1] * corner.y + m.m[0][2] * corner.z + m.m[0][3];
            const float y = m.m[1][0] * corner.x + m.m[1][1] * corner.y + m.m[1][2] * corner.z + m.m[1][3];
            const float w = m.m[3][0] * corner.x + m.m[3][1] * corner.y + m.m[3][2] * corner.z + m.m[3][3];

            if (w <= 0.0001f) {
                behindEye = true;
                break;
            }

            const float px = (x / w + 1.0f) * 0.5f * static_cast<float>(screenWidth);
            const float py = (y / w + 1.0f) * 0.5f * static_cast<float>(screenHeight);

            if (!any) {
                minX = maxX = px;
                minY = maxY = py;
                any = true;
                continue;
            }

            minX = std::min(minX, px);
            maxX = std::max(maxX, px);
            minY = std::min(minY, py);
            maxY = std::max(maxY, py);
        }

        int x0 = bounds[0];
        int y0 = bounds[1];
        int x1 = bounds[0] + bounds[2];
        int y1 = bounds[1] + bounds[3];

        if (!behindEye && any) {
            // Clamped before the int cast; a pixel of padding for rounding.
            const auto clampPixel = [](const float value, const int limit) {
                return static_cast<int>(std::clamp(value, -2.0f, static_cast<float>(limit) + 2.0f));
            };

            x0 = std::max(x0, clampPixel(std::floor(minX), screenWidth) - 1);
            y0 = std::max(y0, clampPixel(std::floor(minY), screenHeight) - 1);
            x1 = std::min(x1, clampPixel(std::ceil(maxX), screenWidth) + 1);
            y1 = std::min(y1, clampPixel(std::ceil(maxY), screenHeight) + 1);
        }

        if (x1 <= x0 || y1 <= y0) return false;

        out[0] = x0;
        out[1] = y0;
        out[2] = x1 - x0;
        out[3] = y1 - y0;
        return true;
    }

    std::array<float, 8 * 4> BoxCorners(const Gateways::Opening& opening, const float depthBehind) {
        const std::array<Vector3, 4> front = OpeningCorners(opening);
        const Vector3 back = {-opening.inward.x * depthBehind, 0.0f, -opening.inward.y * depthBehind};

        std::array<float, 8 * 4> corners{};
        for (int i = 0; i < 4; ++i) {
            const Vector3& corner = front[i];
            const Vector3 behind = corner + back;

            corners[i * 4 + 0] = corner.x;
            corners[i * 4 + 1] = corner.y;
            corners[i * 4 + 2] = corner.z;
            corners[i * 4 + 3] = 1.0f;

            corners[(i + 4) * 4 + 0] = behind.x;
            corners[(i + 4) * 4 + 1] = behind.y;
            corners[(i + 4) * 4 + 2] = behind.z;
            corners[(i + 4) * 4 + 3] = 1.0f;
        }

        return corners;
    }
}

std::vector<RendererCore::SeenGateway> RendererCore::CollectSeenGateways(const GatewayView& view) const {
    const Matrix4 viewProjection = view.camera.projection * view.camera.view;
    const Vector2 eye = {view.eye.x, view.eye.z};

    std::vector<SeenGateway> seen;

    for (const Gateways::Opening& opening : gatewayOpenings) {
        // Looked out of, so it is behind this view.
        if (opening.wall == view.exitWall) continue;
        if (IsSectorCulled(opening.sectorIndex)) continue;

        // Only its room's side shows the view; behind it is the void.
        if (opening.SideDistance(eye) <= 0.0f) continue;

        if (view.clipped) {
            bool inFront = false;
            for (const Vector3& corner : GatewayMath::OpeningCorners(opening))
                inFront = inFront || corner.x * view.clipPlane.x + corner.y * view.clipPlane.y +
                                     corner.z * view.clipPlane.z + view.clipPlane.w > 0.0f;
            if (!inFront) continue;
        }

        SeenGateway entry{&opening, {}};
        if (!GatewayMath::OpeningScreenRect(opening, viewProjection, screenWidth, screenHeight, view.scissor, entry.scissor)) continue;

        seen.push_back(entry);
    }

    return seen;
}

RendererCore::GatewayView RendererCore::ViewThrough(const GatewayView& view, const SeenGateway& seen) {
    const Gateways::Opening& opening = *seen.opening;

    GatewayView through;
    through.camera = view.camera;
    through.camera.yaw = opening.MapYaw(view.camera.yaw);
    through.camera.forward = opening.MapDirection(view.camera.forward);
    through.eye = opening.MapPoint(view.eye);

    // This view's matrix composed with the gateway's, not rebuilt from
    // the moved eye and yaw: that differs by a few thousandths, enough
    // for the opening's edges and the view's to miss by a pixel.
    through.camera.view = view.camera.view * GatewayMath::ExitToEntry(opening);

    through.exitWall = opening.exit;
    through.clipPlane = {
        opening.exitInward.x,
        0.0f,
        opening.exitInward.y,
        -(opening.exitInward.x * opening.exitCentre.x + opening.exitInward.y * opening.exitCentre.y) + GatewayMath::CLIP_EPSILON
    };
    through.clipped = true;
    through.depth = view.depth + 1;
    std::copy(std::begin(seen.scissor), std::end(seen.scissor), through.scissor);

    return through;
}

// ============================================================================
// Models
// ============================================================================

namespace RendererGpu::Models {
    void ToColumnMajor(const Matrix4& matrix, float out[16]) {
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                out[column * 4 + row] = matrix.m[row][column];
    }

    // Inverse transpose of the upper 3x3, column major. It is the cofactor
    // matrix divided by the determinant; the shader normalizes the result, so
    // a degenerate (zero scale) matrix keeps its cofactors instead of failing.
    void ToNormalMatrix(const Matrix4& matrix, float out[9]) {
        const auto& a = matrix.m;

        float cofactor[3][3];
        cofactor[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
        cofactor[0][1] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
        cofactor[0][2] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
        cofactor[1][0] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
        cofactor[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
        cofactor[1][2] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
        cofactor[2][0] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
        cofactor[2][1] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
        cofactor[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];

        const float determinant = a[0][0] * cofactor[0][0] + a[0][1] * cofactor[0][1] + a[0][2] * cofactor[0][2];
        const float inverse = std::abs(determinant) > 1e-12f ? 1.0f / determinant : 1.0f;

        for (int column = 0; column < 3; ++column)
            for (int row = 0; row < 3; ++row)
                out[column * 3 + row] = cofactor[row][column] * inverse;
    }

    GpuModelInstance BuildModelInstance(const ComponentTransform& transform, const Vector3& offset, const Level& level, const bool fullbright) {
        const Quaternion q = transform.rotation.Normalized();

        // Rotation matrix columns.
        const float rotation[3][3] = {
            {1.0f - 2.0f * (q.y * q.y + q.z * q.z), 2.0f * (q.x * q.y + q.z * q.w), 2.0f * (q.x * q.z - q.y * q.w)},
            {2.0f * (q.x * q.y - q.z * q.w), 1.0f - 2.0f * (q.x * q.x + q.z * q.z), 2.0f * (q.y * q.z + q.x * q.w)},
            {2.0f * (q.x * q.z + q.y * q.w), 2.0f * (q.y * q.z - q.x * q.w), 1.0f - 2.0f * (q.x * q.x + q.y * q.y)}
        };

        // The mesh is fitted into a 1-unit box, MODEL_BASE_SIZE units at scale 1.
        const float scale[3] = {transform.scale.x * MODEL_BASE_SIZE, transform.scale.y * MODEL_BASE_SIZE, transform.scale.z * MODEL_BASE_SIZE};

        GpuModelInstance instance;

        for (int column = 0; column < 3; ++column) {
            // Normal matrix of rotation * scale is rotation * scale^-1, which
            // keeps normals perpendicular under nonuniform scale.
            const float inverseScale = std::abs(scale[column]) > Constants::Epsilon ? 1.0f / scale[column] : 0.0f;

            for (int row = 0; row < 3; ++row) {
                instance.modelMatrix[column * 4 + row] = rotation[column][row] * scale[column];
                instance.normalMatrix[column * 4 + row] = rotation[column][row] * inverseScale;
            }
        }

        const Vector3 position = transform.LocalToWorld(offset);

        instance.modelMatrix[12] = position.x;
        instance.modelMatrix[13] = position.y;
        instance.modelMatrix[14] = position.z;
        instance.modelMatrix[15] = 1.0f;

        instance.color = {1.0f, 1.0f, 1.0f, 1.0f};

        // Same sector light rule as sprites: light 255 = unlit color.
        if (transform.sectorIndex >= 0 && transform.sectorIndex < static_cast<int>(level.sectors.size())) {
            const Vector3 light = fullbright ? Vector3{255.0f, 255.0f, 255.0f} : level.sectors[transform.sectorIndex].light;

            instance.color = {
                std::max(light.x / 255.0f, 0.0f),
                std::max(light.y / 255.0f, 0.0f),
                std::max(light.z / 255.0f, 0.0f),
                1.0f
            };
        }

        return instance;
    }
}

// ============================================================================
// UI
// ============================================================================

std::optional<RendererCore::UISpriteDraw> RendererCore::PrepareUISprite(const Level& level, const ComponentUISprite& sprite) const {
    if (!sprite.isActive || !sprite.ownerEnabled || level.IsUIHidden(sprite.ownerID)) return std::nullopt;

    const std::string& texture = sprite.buttonTexture.empty() ? sprite.texture : sprite.buttonTexture;
    if (texture.empty() && !sprite.fillWhenEmpty) return std::nullopt;

    const ComponentUITransform* transform = level.ui_transforms.Get(sprite.ownerID);
    if (transform == nullptr) [[unlikely]] {
        spdlog::error("UI Sprite does not have UI transform");
        return std::nullopt;
    }

    UISpriteDraw draw;
    draw.texture = &texture;
    draw.rotation = transform->resolvedRotation;

    // With the owner's UI Button or UI Toggle look (white without one).
    draw.color255 = {
        sprite.color.x * sprite.buttonTint.x * 255.0f, sprite.color.y * sprite.buttonTint.y * 255.0f,
        sprite.color.z * sprite.buttonTint.z * 255.0f, sprite.color.w * sprite.buttonTint.w * transform->resolvedOpacity * 255.0f
    };
    if (draw.color255.w <= 0.0f) return std::nullopt;

    // The texture's own size, for its proportions and tiles.
    Vector2 textureSize = {0.0f, 0.0f};
    if (!texture.empty()) {
        const int index = GetTextureRegionIndex(texture);
        if (index >= 0 && index < static_cast<int>(textureRegions.size())) {
            const Vector4& data = textureRegions[static_cast<size_t>(index)].data;
            textureSize = {data.z, data.w};
        }
    }

    draw.image = UISystem::LayoutImage(level, sprite, *transform, textureSize, GameTime::unscaledTime);
    if (draw.image.FillEmpty()) return std::nullopt;
    return draw;
}

// ============================================================================
// 2D editor labels
// ============================================================================

void RendererCore::LayoutEditor2DLabels(const Editor2D::Frame& frame, const int layer, const Editor2D::LabelBatch& batch,
                                        std::vector<PlacedEditor2DLabel>& placed, std::vector<Editor2D::GpuOverlayVertex>& pills) {
    placed.clear();
    pills.clear();

    if (frame.labels.empty() || defaultFontFace == nullptr) return;

    placed.reserve(frame.labels.size());

    const float width = static_cast<float>(frame.view.width);
    const float height = static_cast<float>(frame.view.height);

    const auto addRect = [&pills](const float x, const float y, const float w, const float h, const Vector4& color) {
        const Editor2D::GpuOverlayVertex v0{{x, y, 0, 0}, color};
        const Editor2D::GpuOverlayVertex v1{{x + w, y, 0, 0}, color};
        const Editor2D::GpuOverlayVertex v2{{x + w, y + h, 0, 0}, color};
        const Editor2D::GpuOverlayVertex v3{{x, y + h, 0, 0}, color};
        pills.insert(pills.end(), {v0, v1, v2, v0, v2, v3});
    };

    for (const Editor2D::Label& label : frame.labels) {
        if (label.text.empty() || static_cast<int>(label.layer) != layer || !batch.Takes(label)) continue;

        const FT_Face face = GetFontFace(label.font);
        if (face == nullptr) continue;

        const unsigned pixelSize = PixelSizeFor(label.pixelSize);
        if (pixelSize == 0) continue;
        SetFontPixelSize(face, pixelSize);
        const float ascender = static_cast<float>(face->size->metrics.ascender) / 64.0f;
        const float descender = static_cast<float>(face->size->metrics.descender) / 64.0f;
        const float textHeight = std::ceil(ascender - descender);

        if (label.style == Editor2D::LabelStyle::Baseline) {
            const float x = label.alignX != 0.0f ? label.anchor.x - std::round(MeasureTextLine(label.font, label.pixelSize, label.text) * label.alignX) : label.anchor.x;
            placed.push_back({&label, face, x, label.anchor.y});
            continue;
        }

        const float textWidth = std::ceil(MeasureTextLine(label.font, label.pixelSize, label.text));

        if (label.style == Editor2D::LabelStyle::Tag) {
            constexpr float PADDING = 4.0f;
            const float tagW = textWidth + PADDING * 2.0f;
            const float tagH = textHeight + PADDING * 2.0f;
            const float x = std::clamp(label.anchor.x, 2.0f, std::max(2.0f, width - tagW - 2.0f));
            const float y = std::clamp(label.anchor.y, 2.0f, std::max(2.0f, height - tagH - 2.0f));

            addRect(x, y, tagW, tagH, {20.0f / 255.0f, 20.0f / 255.0f, 26.0f / 255.0f, 210.0f / 255.0f});
            placed.push_back({&label, face, x + PADDING, y + PADDING + ascender});
            continue;
        }

        if (label.style == Editor2D::LabelStyle::LengthPill) {
            constexpr float PAD_X = 7.0f;
            constexpr float PAD_Y = 2.0f;

            const Vector2 mid = label.anchor;
            if (mid.x < 0.0f || mid.y < 0.0f || mid.x > width || mid.y > height) continue;

            const float pillW = textWidth + PAD_X * 2.0f;
            const float pillH = textHeight + PAD_Y * 2.0f;
            const float x = std::floor(mid.x - pillW * 0.5f);
            const float y = std::floor(mid.y - pillH * 0.5f);

            // Rounded box, one row at a time: soft shadow, light border, dark fill.
            const auto addRounded = [&addRect](const float rx, const float ry, const float rw, const float rh, float radius,
                                               const Vector4& color) {
                radius = std::min(radius, std::floor(std::min(rw, rh) * 0.5f));
                const int rows = static_cast<int>(radius);
                for (int i = 0; i < rows; ++i) {
                    const float dy = radius - (static_cast<float>(i) + 0.5f);
                    const float inset = std::round(radius - std::sqrt(std::max(0.0f, radius * radius - dy * dy)));
                    addRect(rx + inset, ry + static_cast<float>(i), rw - inset * 2.0f, 1.0f, color);
                    addRect(rx + inset, ry + rh - 1.0f - static_cast<float>(i), rw - inset * 2.0f, 1.0f, color);
                }
                addRect(rx, ry + radius, rw, rh - radius * 2.0f, color);
            };

            constexpr float RADIUS = 5.0f;
            addRounded(x + 1.0f, y + 2.0f, pillW, pillH, RADIUS, {0.0f, 0.0f, 0.0f, 90.0f / 255.0f});
            addRounded(x, y, pillW, pillH, RADIUS, {120.0f / 255.0f, 130.0f / 255.0f, 150.0f / 255.0f, 200.0f / 255.0f});
            addRounded(x + 1.0f, y + 1.0f, pillW - 2.0f, pillH - 2.0f, RADIUS - 1.0f,
                       {24.0f / 255.0f, 26.0f / 255.0f, 32.0f / 255.0f, 235.0f / 255.0f});

            placed.push_back({&label, face, x + PAD_X, y + PAD_Y + ascender});
            continue;
        }

        // Centred just above the anchor, kept on screen.
        const float maxX = std::max(2.0f, width - textWidth - 2.0f);
        const float maxY = std::max(2.0f, height - textHeight - 2.0f);
        const float x = std::clamp(label.anchor.x - textWidth * 0.5f, 2.0f, maxX);
        const float y = std::clamp(label.anchor.y - textHeight - 8.0f, 2.0f, maxY);
        placed.push_back({&label, face, x, y + ascender});
    }
}

// The background image, tiled from the world origin so the tiles stay put on
// the map as the view moves.
bool RendererCore::BuildEditor2DBackground(const Editor2D::Frame& frame, const GPUTexture& texture,
                                           std::vector<Editor2D::GpuOverlayVertex>& quad) {
    const Editor2D::TiledBackground& background = frame.background;
    const Vector2 screen = {static_cast<float>(frame.view.width), static_cast<float>(frame.view.height)};

    const float tileWidth = static_cast<float>(texture.width) * background.tileScale;
    const float tileHeight = static_cast<float>(texture.height) * background.tileScale;

    // Tiles this small would read as a flat colour anyway.
    constexpr float MIN_TILE_PIXELS = 2.0f;

    if (tileWidth < MIN_TILE_PIXELS || tileHeight < MIN_TILE_PIXELS) return false;

    const float startX = background.origin.x - std::ceil(background.origin.x / tileWidth) * tileWidth;
    const float startY = background.origin.y - std::ceil(background.origin.y / tileHeight) * tileHeight;
    const float endU = (screen.x - startX) / tileWidth;
    const float endV = (screen.y - startY) / tileHeight;
    const Vector4 color = {1.0f, 1.0f, 1.0f, std::clamp(background.opacity, 0.0f, 1.0f)};

    const Editor2D::GpuOverlayVertex v0{{startX, startY, 0.0f, 0.0f}, color};
    const Editor2D::GpuOverlayVertex v1{{screen.x, startY, endU, 0.0f}, color};
    const Editor2D::GpuOverlayVertex v2{{screen.x, screen.y, endU, endV}, color};
    const Editor2D::GpuOverlayVertex v3{{startX, screen.y, 0.0f, endV}, color};
    quad = {v0, v1, v2, v0, v2, v3};
    return true;
}
