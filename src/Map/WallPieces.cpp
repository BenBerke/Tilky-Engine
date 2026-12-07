#include "Headers/Map/WallPieces.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <thread>

#include "Headers/Engine/ThreadPool.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/Level.hpp"

namespace WallPieces {
    namespace {
        constexpr float MIN_WALL_HEIGHT = 0.0001f;

        // A pure one-sided wall with no sector at all still draws, at this
        // fixed height, so it can be seen and picked.
        constexpr float ORPHAN_WALL_HEIGHT = 32.0f;

        enum class WallSpanSide {
            Front,
            Back,
            Opening // open on both sides: where a middle texture goes
        };

        // Mirrors GetSlopeOffset() in Rendering_vs.glsl, which is handed the
        // same rise-per-unit gradient by BuildGpuSectors().
        float GetSlopeOffset(const Vector2& point, const SectorBounds& bounds, const SlopeDirection slopeDirection, const float slopeStrength) {
            if (!bounds.valid || slopeStrength == 0.0f) return 0.0f;

            const float gradient = SectorSurface::GradientFromDegrees(slopeStrength);

            switch (slopeDirection) {
                case PLUS_X: return (point.x - bounds.minX) * gradient;
                case MINUS_X: return (bounds.maxX - point.x) * gradient;
                case PLUS_Z: return (point.y - bounds.minY) * gradient;
                case MINUS_Z: return (bounds.maxY - point.y) * gradient;
            }

            return 0.0f;
        }
    }

    SectorBounds ComputeSectorBounds(const Sector& sector) {
        SectorBounds bounds;

        for (const Triangle& triangle : sector.triangles) {
            const Vector2 points[3] = {triangle.a, triangle.b, triangle.c};

            for (const Vector2& point : points) {
                if (!bounds.valid) {
                    bounds.minX = point.x;
                    bounds.maxX = point.x;
                    bounds.minY = point.y;
                    bounds.maxY = point.y;
                    bounds.valid = true;

                    continue;
                }

                bounds.minX = std::min(bounds.minX, point.x);
                bounds.maxX = std::max(bounds.maxX, point.x);
                bounds.minY = std::min(bounds.minY, point.y);
                bounds.maxY = std::max(bounds.maxY, point.y);
            }
        }

        return bounds;
    }

    float GetSurfaceHeight(const SectorSurface& surface, const SectorBounds& bounds, const Vector2& point) {
        return surface.height + GetSlopeOffset(point, bounds, surface.slopeDirection, surface.slopeStrength);
    }

    namespace {
        struct SectorSample {
            const Sector* sector = nullptr;
            SectorBounds bounds;
        };

        // The three points along the wall we evaluate slopes at. Start and end
        // give the geometry, middle decides the topology (which spans exist).
        struct WallSamplePoints {
            Vector2 start;
            Vector2 middle;
            Vector2 end;
        };

        // Which sector surfaces a height plane came from. Several can share
        // one plane (a step where one sector's ceiling meets the other's
        // floor), so this is a set of bits.
        enum HeightOwner : uint8_t {
            FRONT_FLOOR = 1 << 0,
            FRONT_CEILING = 1 << 1,
            BACK_FLOOR = 1 << 2,
            BACK_CEILING = 1 << 3,
        };

        // One floor or ceiling plane, sampled at each of those three points.
        struct HeightSample {
            float start = 0.0f;
            float middle = 0.0f;
            float end = 0.0f;
            uint8_t owners = 0;
        };

        // `bottom`/`top` are sampled at the span's own ends, which are
        // startT/endT along the wall.
        struct WallSpan {
            HeightSample bottom;
            HeightSample top;
            WallSpanSide side;
            float startT = 0.0f;
            float endT = 1.0f;
        };

        bool IsSectorOpenAtHeight(
            const SectorSample& sample,
            const Vector2& point,
            const float height
        ) {
            if (sample.sector == nullptr) return false;

            for (const SectorFloor& floor: sample.sector->floors) {
                const float floorHeight = GetSurfaceHeight(floor.floor, sample.bounds, point);
                const float ceilingHeight = GetSurfaceHeight(floor.ceiling, sample.bounds, point);

                if (height > floorHeight + MIN_WALL_HEIGHT &&
                    height < ceilingHeight - MIN_WALL_HEIGHT) {
                    return true;
                }
            }

            return false;
        }

        void AddSectorHeights(
            const SectorSample& sample,
            const WallSamplePoints& points,
            const uint8_t floorOwner,
            const uint8_t ceilingOwner,
            std::vector<HeightSample>& heights
        ) {
            if (sample.sector == nullptr) return;

            for (const SectorFloor& floor: sample.sector->floors) {
                for (const SectorSurface* surface: {&floor.floor, &floor.ceiling}) {
                    heights.push_back({
                        GetSurfaceHeight(*surface, sample.bounds, points.start),
                        GetSurfaceHeight(*surface, sample.bounds, points.middle),
                        GetSurfaceHeight(*surface, sample.bounds, points.end),
                        surface == &floor.floor ? floorOwner : ceilingOwner
                    });
                }
            }
        }

        // Two planes only count as the same plane if they agree along the
        // whole wall - equal in the middle but diverging at the ends is a
        // real gap that still needs covering.
        bool SamePlane(const HeightSample& a, const HeightSample& b) {
            return std::abs(a.start - b.start) <= MIN_WALL_HEIGHT &&
                   std::abs(a.middle - b.middle) <= MIN_WALL_HEIGHT &&
                   std::abs(a.end - b.end) <= MIN_WALL_HEIGHT;
        }

        // Duplicates are folded into one plane that keeps every owner.
        // Stable, so planes with the same middle keep the order they were
        // added in, as the GPU build's insertion sort does.
        void SortAndMergeDuplicateHeights(std::vector<HeightSample>& heights) {
            std::ranges::stable_sort(
                heights,
                [](const HeightSample& a, const HeightSample& b) {
                    return a.middle < b.middle;
                }
            );

            std::vector<HeightSample> merged;
            merged.reserve(heights.size());

            for (const HeightSample& height : heights) {
                if (!merged.empty() && SamePlane(merged.back(), height)) merged.back().owners |= height.owners;
                else merged.push_back(height);
            }

            heights = std::move(merged);
        }

        void PushOrMergeWallSpan(
            std::vector<WallSpan>& spans,
            const HeightSample& bottom,
            const HeightSample& top,
            const WallSpanSide side,
            const float startT,
            const float endT
        ) {
            if (!spans.empty()) {
                WallSpan& previous = spans.back();

                if (previous.side == side && previous.startT == startT && SamePlane(previous.top, bottom)) {
                    previous.top = top;

                    return;
                }
            }

            spans.push_back({bottom, top, side, startT, endT});
        }

        // Where two of the planes cross between the wall's ends, as fractions
        // along the wall. Planes are straight lines along a straight wall, so
        // between two neighbouring crossings their order never changes.
        // Sorting by the middle alone misordered the half past a crossing (a
        // sloped floor rising through the neighbour's floor), and that half
        // got no piece - a hole in the wall.
        void FindPlaneCrossings(const std::vector<HeightSample>& heights, std::vector<float>& crossings) {
            constexpr float MIN_T = 0.0001f;

            for (size_t i = 0; i < heights.size(); ++i) {
                for (size_t j = i + 1; j < heights.size(); ++j) {
                    const float startDifference = heights[i].start - heights[j].start;
                    const float endDifference = heights[i].end - heights[j].end;

                    if (std::abs(startDifference) <= MIN_WALL_HEIGHT || std::abs(endDifference) <= MIN_WALL_HEIGHT) continue;
                    if ((startDifference < 0.0f) == (endDifference < 0.0f)) continue;

                    const float t = startDifference / (startDifference - endDifference);

                    if (t > MIN_T && t < 1.0f - MIN_T) crossings.push_back(t);
                }
            }

            std::ranges::sort(crossings);
            crossings.erase(
                std::unique(crossings.begin(), crossings.end(), [](const float a, const float b) { return b - a <= MIN_T; }),
                crossings.end()
            );
        }

        struct SpanProbe {
            Vector2 point;
            float bottom = 0.0f;
            float top = 0.0f;
        };

        // Slopes can make a slab pinch to nothing at one end while still being
        // open at the other, so the openness test runs where the slab is
        // thickest rather than always at the wall's middle.
        SpanProbe PickThickestProbe(
            const HeightSample& bottom,
            const HeightSample& top,
            const WallSamplePoints& points
        ) {
            const SpanProbe probes[3] = {
                {points.start, bottom.start, top.start},
                {points.middle, bottom.middle, top.middle},
                {points.end, bottom.end, top.end}
            };

            SpanProbe best = probes[0];

            for (int i = 1; i < 3; ++i) {
                if (probes[i].top - probes[i].bottom > best.top - best.bottom) {
                    best = probes[i];
                }
            }

            return best;
        }

        // With `withOpenings`, the parts open on both sides come back too,
        // as Opening spans.
        Vector2 PointAlong(const Vector2& start, const Vector2& end, const float t) {
            return {start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t};
        }

        // The wall is cut at every plane crossing and each part is split on
        // its own. With `withOpenings`, the parts open on both sides come
        // back too, as Opening spans.
        std::vector<WallSpan> BuildWallSpans(
            const SectorSample& frontSector,
            const SectorSample& backSector,
            const Vector2& wallStart,
            const Vector2& wallEnd,
            const bool withOpenings
        ) {
            std::vector<HeightSample> heights;
            std::vector<float> cuts;

            const WallSamplePoints wallPoints{wallStart, PointAlong(wallStart, wallEnd, 0.5f), wallEnd};

            AddSectorHeights(frontSector, wallPoints, FRONT_FLOOR, FRONT_CEILING, heights);
            AddSectorHeights(backSector, wallPoints, BACK_FLOOR, BACK_CEILING, heights);

            cuts.push_back(0.0f);
            FindPlaneCrossings(heights, cuts);
            cuts.push_back(1.0f);

            std::vector<WallSpan> spans;

            for (size_t cut = 0; cut + 1 < cuts.size(); ++cut) {
                const float startT = cuts[cut];
                const float endT = cuts[cut + 1];

                const WallSamplePoints points{
                    PointAlong(wallStart, wallEnd, startT),
                    PointAlong(wallStart, wallEnd, (startT + endT) * 0.5f),
                    PointAlong(wallStart, wallEnd, endT)
                };

                heights.clear();

                AddSectorHeights(frontSector, points, FRONT_FLOOR, FRONT_CEILING, heights);
                AddSectorHeights(backSector, points, BACK_FLOOR, BACK_CEILING, heights);

                SortAndMergeDuplicateHeights(heights);

                for (size_t i = 0; i + 1 < heights.size(); ++i) {
                    const HeightSample& bottom = heights[i];
                    const HeightSample& top = heights[i + 1];

                    const SpanProbe probe = PickThickestProbe(bottom, top, points);

                    if (probe.top - probe.bottom <= MIN_WALL_HEIGHT) continue;

                    const float sampleHeight = (probe.bottom + probe.top) * 0.5f;

                    const bool frontOpen = IsSectorOpenAtHeight(frontSector, probe.point, sampleHeight);

                    const bool backOpen = IsSectorOpenAtHeight(backSector, probe.point, sampleHeight);

                    WallSpanSide side;

                    if (frontOpen != backOpen) side = frontOpen ? WallSpanSide::Front : WallSpanSide::Back;
                    else if (frontOpen && withOpenings) side = WallSpanSide::Opening;
                    else continue;

                    PushOrMergeWallSpan(spans, bottom, top, side, startT, endT);
                }
            }

            return spans;
        }

        // The ceiling of the facing sector's floor layer the piece is in:
        // the highest floor at or below the piece's bottom, else the lowest
        // one. Taken at the wall's middle, so a sloped ceiling gives one
        // height for the whole piece.
        float FacingCeilingHeight(const Wall& wall, const WallPiece& piece) {
            const Sector* sector = piece.facingSector;
            if (sector == nullptr || sector->floors.empty()) return std::max(piece.topStart, piece.topEnd);

            constexpr float TOLERANCE = 0.01f;
            const Vector2 middle = (wall.start + wall.end) * 0.5f;
            const float pieceBottom = std::min(piece.bottomStart, piece.bottomEnd);

            const SectorFloor* layer = &sector->floors.front();
            float layerFloor = MapQueries::SurfaceHeightAt(*sector, layer->floor, middle);

            for (const SectorFloor& candidate : sector->floors) {
                const float floorHeight = MapQueries::SurfaceHeightAt(*sector, candidate.floor, middle);
                const bool layerBelow = layerFloor <= pieceBottom + TOLERANCE;
                const bool candidateBelow = floorHeight <= pieceBottom + TOLERANCE;

                if ((candidateBelow && (!layerBelow || floorHeight > layerFloor)) ||
                    (!candidateBelow && !layerBelow && floorHeight < layerFloor)) {
                    layer = &candidate;
                    layerFloor = floorHeight;
                }
            }

            return MapQueries::SurfaceHeightAt(*sector, layer->ceiling, middle);
        }

        float ResolveAnchorHeight(
            const WallTextureAnchor anchor,
            const WallTextureAnchor autoAnchor,
            const Wall& wall,
            const WallPiece& piece
        ) {
            switch (anchor == WallTextureAnchor::Auto ? autoAnchor : anchor) {
                case WallTextureAnchor::BottomEdge: return std::min(piece.bottomStart, piece.bottomEnd);
                case WallTextureAnchor::World: return 0.0f;
                case WallTextureAnchor::SectorCeiling: return FacingCeilingHeight(wall, piece);
                case WallTextureAnchor::TopEdge:
                case WallTextureAnchor::Auto:
                default: return std::max(piece.topStart, piece.topEnd);
            }
        }

        // `top`/`bottom` are the span's edge planes. The sector on the
        // span's hidden side ("the neighbour") decides what the piece is:
        //  - its top edge is the neighbour's floor: the step under that
        //    floor (lower wall). Shows Bottom and follows the floor.
        //  - its bottom edge is the neighbour's ceiling: the wall above that
        //    ceiling (upper wall). Shows Top and follows the ceiling.
        //  - anything else (no neighbour, or a slab between two of the
        //    neighbour's floors) shows Top, anchored at its top edge.
        void PushPiece(
            std::vector<WallPiece>& pieces,
            const Wall& wall,
            const HeightSample& bottom,
            const HeightSample& top,
            const WallSpanSide side,
            const bool hasNeighbour,
            const Sector* facingSector,
            const float startT,
            const float endT
        ) {
            WallPiece piece;

            piece.startT = startT;
            piece.endT = endT;

            piece.bottomStart = bottom.start;
            piece.bottomEnd = bottom.end;

            // Crossing slopes could invert a quad at one end; clamping keeps
            // the piece degenerate there instead of flipping it inside out.
            piece.topStart = std::max(top.start, piece.bottomStart);
            piece.topEnd = std::max(top.end, piece.bottomEnd);

            if (piece.topStart - piece.bottomStart <= MIN_WALL_HEIGHT &&
                piece.topEnd - piece.bottomEnd <= MIN_WALL_HEIGHT) {
                return;
            }

            piece.frontFacing = side != WallSpanSide::Back;
            piece.facingSector = facingSector;

            // Anchors are taken from the edge planes over the whole wall, so
            // pieces of one plane cut apart at a slope crossing still line up.
            WallPiece wholeWall = piece;
            const float length = endT - startT;

            if (length > 0.0f && length < 1.0f) {
                const auto atWallEnds = [&](const HeightSample& plane, float& atStart, float& atEnd) {
                    const float rate = (plane.end - plane.start) / length;
                    atStart = plane.start - rate * startT;
                    atEnd = plane.end + rate * (1.0f - endT);
                };

                atWallEnds(bottom, wholeWall.bottomStart, wholeWall.bottomEnd);
                atWallEnds(top, wholeWall.topStart, wholeWall.topEnd);
            }

            // Seen from both sides, so neither sector's floor or ceiling
            // decides anything: always Middle, anchored at the top like a
            // solid wall.
            if (side == WallSpanSide::Opening) {
                piece.slot = WallSurfaceSlot::Middle;
                piece.anchorHeight = ResolveAnchorHeight(wall.middle.anchor, WallTextureAnchor::TopEdge, wall, wholeWall);
                pieces.push_back(piece);
                return;
            }

            const uint8_t neighbourFloor = piece.frontFacing ? BACK_FLOOR : FRONT_FLOOR;
            const uint8_t neighbourCeiling = piece.frontFacing ? BACK_CEILING : FRONT_CEILING;

            const bool underNeighbourFloor = hasNeighbour && (top.owners & neighbourFloor) != 0;
            const bool overNeighbourCeiling = hasNeighbour && (bottom.owners & neighbourCeiling) != 0;

            piece.slot = wall.IsPortal() && underNeighbourFloor && !overNeighbourCeiling
                ? WallSurfaceSlot::Bottom
                : WallSurfaceSlot::Top;

            const WallTextureAnchor autoAnchor = overNeighbourCeiling && !underNeighbourFloor
                ? WallTextureAnchor::BottomEdge
                : WallTextureAnchor::TopEdge;

            piece.anchorHeight = ResolveAnchorHeight(wall.Surface(piece.slot).anchor, autoAnchor, wall, wholeWall);

            pieces.push_back(piece);
        }
    }

    const SectorBounds& SectorBoundsCache::Get(const Sector* sector) {
        if (sector == nullptr) return emptyBounds;

        const auto existing = cache.find(sector);

        if (existing != cache.end()) return existing->second;

        return cache.emplace(sector, ComputeSectorBounds(*sector)).first->second;
    }

    void Build(const Level& level, const Wall& wall, SectorBoundsCache& boundsCache, std::vector<WallPiece>& pieces) {
        const Sector* frontSectorPtr = MapQueries::GetSectorByID(level, wall.frontSector);

        const Sector* backSectorPtr = MapQueries::GetSectorByID(level, wall.backSector);

        if (frontSectorPtr == backSectorPtr) backSectorPtr = nullptr;

        const SectorSample frontSector{frontSectorPtr, boundsCache.Get(frontSectorPtr)};

        const SectorSample backSector{backSectorPtr, boundsCache.Get(backSectorPtr)};

        const std::vector<WallSpan> spans = BuildWallSpans(frontSector, backSector, wall.start, wall.end, wall.HasMiddle());

        if (spans.empty() && frontSectorPtr == nullptr && backSectorPtr == nullptr) {
            PushPiece(
                pieces,
                wall,
                HeightSample{0.0f, 0.0f, 0.0f},
                HeightSample{ORPHAN_WALL_HEIGHT, ORPHAN_WALL_HEIGHT, ORPHAN_WALL_HEIGHT},
                WallSpanSide::Front,
                false,
                nullptr,
                0.0f,
                1.0f
            );

            return;
        }

        for (const WallSpan& span : spans) {
            // An opening is lit by the front sector.
            const bool frontSide = span.side != WallSpanSide::Back;
            const bool hasNeighbour = frontSide ? backSectorPtr != nullptr : frontSectorPtr != nullptr;

            PushPiece(pieces, wall, span.bottom, span.top, span.side, hasNeighbour,
                      frontSide ? frontSectorPtr : backSectorPtr, span.startT, span.endT);
        }
    }

    WallSurfaceSlot SlotAtHeight(const Level& level, const Wall& wall, const Vector2& point, const float height) {
        constexpr float TOLERANCE = 0.01f;

        const std::vector<WallPiece>& pieces = CachedPieces(level, wall);

        float t = 0.0f;

        if (wall.lengthSq > 0.0f) {
            const Vector2 toPoint = point - wall.start;
            t = std::clamp(Vector2Math::Dot(toPoint, wall.vector) / wall.lengthSq, 0.0f, 1.0f);
        }

        // Pieces share edges, so a piece the height is strictly inside wins
        // over one it only touches within the tolerance.
        for (const float tolerance : {0.0f, TOLERANCE}) {
            for (const WallPiece& piece : pieces) {
                if (t < piece.startT - TOLERANCE || t > piece.endT + TOLERANCE) continue;

                const float length = piece.endT - piece.startT;
                const float local = length > 0.0f ? std::clamp((t - piece.startT) / length, 0.0f, 1.0f) : 0.0f;

                const float bottom = piece.bottomStart + (piece.bottomEnd - piece.bottomStart) * local;
                const float top = piece.topStart + (piece.topEnd - piece.topStart) * local;

                if (height >= bottom - tolerance && height <= top + tolerance) return piece.slot;
            }
        }

        return WallSurfaceSlot::Top;
    }

    bool SeenFromFront(const Level& level, const Wall& wall, const WallSurfaceSlot slot) {
        if (slot == WallSurfaceSlot::Middle) return false;

        const std::vector<WallPiece>& pieces = CachedPieces(level, wall);

        bool any = false;
        for (const WallPiece& piece : pieces) {
            if (piece.slot != slot) continue;
            if (!piece.frontFacing) return false;
            any = true;
        }

        return any;
    }

    // ========================================================================
    // Piece cache
    // ========================================================================

    namespace {
        struct CachedWall {
            std::uint64_t signature = 0;
            bool built = false;
            std::vector<WallPiece> pieces;
        };

        // One level's walls by index. A few levels are kept, since the
        // editor and Play can each ask about their own.
        struct LevelPieceCache {
            const Level* level = nullptr;
            std::uint64_t lastUse = 0;
            std::vector<CachedWall> walls;
        };

        std::array<LevelPieceCache, 4> levelCaches;
        std::uint64_t cacheClock = 0;

        struct SignatureBuilder {
            std::uint64_t value = 1469598103934665603ull;

            void Mix(const std::uint64_t part) {
                // splitmix64 of the running value and the part.
                std::uint64_t z = value ^ (part + 0x9e3779b97f4a7c15ull + (value << 6) + (value >> 2));
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                value = z ^ (z >> 31);
            }

            void Mix(const float part) { Mix(static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(part))); }
            void Mix(const Vector2& part) { Mix(part.x); Mix(part.y); }
        };

        void MixSurface(SignatureBuilder& signature, const SectorSurface& surface) {
            signature.Mix(surface.height);
            signature.Mix(static_cast<std::uint64_t>(surface.slopeDirection));
            signature.Mix(surface.slopeStrength);
        }

        // Everything about a sector that Build() reads.
        void MixSector(SignatureBuilder& signature, const Sector* sector) {
            signature.Mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(sector)));
            if (sector == nullptr) return;

            signature.Mix(static_cast<std::uint64_t>(sector->floors.size()));

            bool sloped = false;
            for (const SectorFloor& floor : sector->floors) {
                MixSurface(signature, floor.floor);
                MixSurface(signature, floor.ceiling);
                sloped |= floor.floor.slopeStrength != 0.0f || floor.ceiling.slopeStrength != 0.0f;
            }

            // Slopes are measured from the sector's bounds, so only then do
            // its triangles (or, without any, its vertices) matter.
            if (!sloped) return;

            const SectorBounds bounds = ComputeSectorBounds(*sector);
            signature.Mix(static_cast<std::uint64_t>(bounds.valid));
            signature.Mix(bounds.minX);
            signature.Mix(bounds.minY);
            signature.Mix(bounds.maxX);
            signature.Mix(bounds.maxY);

            if (sector->triangles.empty())
                for (const Vector2& vertex : sector->vertices) signature.Mix(vertex);
        }

        std::uint64_t PieceSignature(const Level& level, const Wall& wall) {
            SignatureBuilder signature;

            signature.Mix(static_cast<std::uint64_t>(wall.id));
            signature.Mix(wall.start);
            signature.Mix(wall.end);
            signature.Mix(static_cast<std::uint64_t>(wall.frontSector));
            signature.Mix(static_cast<std::uint64_t>(wall.backSector));
            signature.Mix(static_cast<std::uint64_t>(wall.HasMiddle()));
            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) signature.Mix(static_cast<std::uint64_t>(wall.Surface(slot).anchor));

            const Sector* front = MapQueries::GetSectorByID(level, wall.frontSector);
            const Sector* back = MapQueries::GetSectorByID(level, wall.backSector);
            MixSector(signature, front);
            MixSector(signature, back == front ? nullptr : back);

            return signature.value;
        }

        LevelPieceCache& CacheFor(const Level& level) {
            ++cacheClock;

            LevelPieceCache* chosen = nullptr;
            for (LevelPieceCache& cache : levelCaches) {
                if (cache.level == &level) {
                    chosen = &cache;
                    break;
                }
            }

            if (chosen == nullptr) {
                // The one used longest ago makes room.
                chosen = &levelCaches[0];
                for (LevelPieceCache& cache : levelCaches)
                    if (cache.lastUse < chosen->lastUse) chosen = &cache;

                chosen->level = &level;
                chosen->walls.clear();
            }

            chosen->lastUse = cacheClock;
            if (chosen->walls.size() != level.walls.size()) {
                chosen->walls.clear();
                chosen->walls.resize(level.walls.size());
            }

            return *chosen;
        }

        void RefreshEntry(const Level& level, const Wall& wall, CachedWall& entry, SectorBoundsCache& boundsCache) {
            const std::uint64_t signature = PieceSignature(level, wall);
            if (entry.built && entry.signature == signature) return;

            entry.pieces.clear();
            Build(level, wall, boundsCache, entry.pieces);
            entry.signature = signature;
            entry.built = true;
        }
    }

    const std::vector<WallPiece>& CachedPieces(const Level& level, const Wall& wall) {
        const Wall* first = level.walls.data();
        const bool inLevel = !level.walls.empty() && &wall >= first && &wall < first + level.walls.size();

        // The cache belongs to the first thread that asks (the main thread);
        // any other gets its pieces built each time.
        static const std::thread::id owner = std::this_thread::get_id();

        if (!inLevel || std::this_thread::get_id() != owner) {
            thread_local std::vector<WallPiece> loose;
            SectorBoundsCache boundsCache;
            loose.clear();
            Build(level, wall, boundsCache, loose);
            return loose;
        }

        LevelPieceCache& cache = CacheFor(level);
        CachedWall& entry = cache.walls[static_cast<size_t>(&wall - first)];

        SectorBoundsCache boundsCache;
        RefreshEntry(level, wall, entry, boundsCache);
        return entry.pieces;
    }

    void RefreshPieceCache(const Level& level) {
        LevelPieceCache& cache = CacheFor(level);

        // Each chunk writes only its own entries; sectors are only read.
        ThreadPool::Shared().ParallelFor(level.walls.size(), 64, [&](const size_t begin, const size_t end) {
            SectorBoundsCache boundsCache;
            for (size_t i = begin; i < end; ++i) RefreshEntry(level, level.walls[i], cache.walls[i], boundsCache);
        });
    }
}
