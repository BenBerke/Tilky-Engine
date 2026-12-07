//
// Created by berke on 4/13/2026.
//

#ifndef TILKY_ENGINE_WALL_H
#define TILKY_ENGINE_WALL_H

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Types.hpp"
#include "CollisionFilter.hpp"
#include "Event.hpp"
#include "SurfaceTexture.hpp"
#include "../Math/Vector/Vector2.hpp"
#include "../Math/Vector/Vector2Math.hpp"
#include "../Math/Vector/Vector3.hpp"
#include "../Math/Vector/Vector4.hpp"

// Which world height a wall texture's V = 0 sits at. The texture stays
// pinned there while the piece's edges move, so a moving edge either
// carries the texture with it (the anchored edge) or slides over it.
enum class WallTextureAnchor : int {
    Auto = 0,       // TopEdge, except an upper piece (under the neighbour's ceiling) uses BottomEdge
    TopEdge = 1,
    BottomEdge = 2,
    World = 3,      // world height 0: the texture never moves
    SectorCeiling = 4, // the ceiling of the sector the piece faces (Doom's lower unpegged)
};

// Which sides of a two-sided wall go through its gateway. Saved by name.
enum class GatewaySide : uint8_t {
    Both = 0,
    Front = 1, // from the front sector
    Back = 2,  // from the back sector
};

inline constexpr const char* GATEWAY_SIDE_NAMES[] = {"both", "front", "back"};

struct WallTextureAnchorInfo {
    WallTextureAnchor anchor;
    const char* name;     // level files and the Lua WallAnchor table
    const char* labelKey; // editor label (localisation key)
    const char* tooltipKey;
};

inline constexpr std::array WALL_TEXTURE_ANCHORS = {
    WallTextureAnchorInfo{WallTextureAnchor::Auto, "Auto", "wall.anchor.auto", "editor.tooltip.wall.anchor.auto"},
    WallTextureAnchorInfo{WallTextureAnchor::TopEdge, "TopEdge", "wall.anchor.top_edge", "editor.tooltip.wall.anchor.top_edge"},
    WallTextureAnchorInfo{WallTextureAnchor::BottomEdge, "BottomEdge", "wall.anchor.bottom_edge", "editor.tooltip.wall.anchor.bottom_edge"},
    WallTextureAnchorInfo{WallTextureAnchor::World, "World", "wall.anchor.world", "editor.tooltip.wall.anchor.world"},
    WallTextureAnchorInfo{WallTextureAnchor::SectorCeiling, "SectorCeiling", "wall.anchor.sector_ceiling", "editor.tooltip.wall.anchor.sector_ceiling"},
};

inline const WallTextureAnchorInfo* FindWallTextureAnchor(const WallTextureAnchor anchor) {
    for (const WallTextureAnchorInfo& info : WALL_TEXTURE_ANCHORS) if (info.anchor == anchor) return &info;
    return nullptr;
}

inline std::optional<WallTextureAnchor> FindWallTextureAnchorByName(const std::string_view name) {
    for (const WallTextureAnchorInfo& info : WALL_TEXTURE_ANCHORS) if (name == info.name) return info.anchor;
    return std::nullopt;
}

inline std::optional<WallTextureAnchor> WallTextureAnchorFromInt(const int value) {
    for (const WallTextureAnchorInfo& info : WALL_TEXTURE_ANCHORS) if (static_cast<int>(info.anchor) == value) return info.anchor;
    return std::nullopt;
}

// One texture (its animation frames, each placed on its own) and its anchor. A wall has three: Top covers a solid wall
// and, on a portal, everything except the step under the neighbour's
// floor, which uses Bottom. Middle fills the openings, where both sides are
// open space, and only exists while it has a texture.
struct WallSurface {
    SurfaceTexture texture; // frames, each with its own offset/scale/flip
    WallTextureAnchor anchor = WallTextureAnchor::Auto;
    // Multiplies the wall's own color for this piece only, 0..1 like it.
    // Alpha 0 hides the piece (the sky or what's behind shows there).
    Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f};
};

enum class WallSurfaceSlot {
    Top,
    Bottom,
    Middle
};

inline constexpr std::array WALL_SURFACE_SLOTS = {WallSurfaceSlot::Top, WallSurfaceSlot::Bottom, WallSurfaceSlot::Middle};

// Wall::automap bits: what the automap knows about a wall.
enum WallAutomapBits : uint8_t {
    // Kept off the map by Project Settings > Automap's "Everything Except
    // Secret Walls" until seen. Saved with the level.
    WALL_AUTOMAP_SECRET = 1u << 0,
    // The renderer drew some of it on screen while playing. Never saved:
    // every level starts unseen.
    WALL_AUTOMAP_SEEN = 1u << 1,
};

// The bits a level file keeps.
inline constexpr uint8_t WALL_AUTOMAP_SAVED_BITS = WALL_AUTOMAP_SECRET;

struct Wall {
    ID id = INVALID_ID;

    // Object State: a number of its own that events read and set
    // (Set Variable's Object State / Instigator State). Starts at 0.
    ObjectState state = 0;

    std::string name;

    // TagRegistry IDs; names are looked up with TagRegistry::GetName.
    std::vector<TagId> tagIds;

    // Gateway (Headers/Map/Gateways.hpp): the wall this one's opening shows
    // and leads to. Two-way is the target linking back. INVALID_ID: an
    // ordinary wall.
    ID gatewayTarget = INVALID_ID;

    // Stable ID of the sector that is to the front or to the left of the Wall in top down view
    // Should be -1 if there is no sector
    ID frontSector  = INVALID_ID;

    // Stable ID of the sector that is to the back or to the right of the Wall in top down view
    // Should be -1 if there is no sector
    ID backSector   = INVALID_ID;

    // On a wall with a sector on both sides: which of them go through the
    // gateway. The other side stays an ordinary opening. Ignored on a
    // one-sided wall.
    GatewaySide gatewaySide = GatewaySide::Both;

    // The wall's on/off settings, one bit each (WallFlag).
    enum class WallFlag : uint16_t {
        // Save Permanently: Object State changes made while playing are written
        // to disk and come back when the level starts again (ObjectStateSaves).
        SAVE_STATE = 1u << 0,
        // Only matter while middle has a texture. Collision blocks movement
        // through the opening; raycasts (scripts and the runtime editor's
        // picking) pass through unless they are ignored here.
        MIDDLE_HAS_COLLISION = 1u << 1,
        MIDDLE_IGNORED_BY_RAYCAST = 1u << 2,
        // Doom's block-monsters line: Pathfinders won't step across it, whatever
        // the heights. Everything else still can.
        BLOCKS_PATHFINDERS = 1u << 3,
        // Doom's sound-block line: a Noise Alert crosses one of these, and stops
        // at the second.
        BLOCKS_SOUND = 1u << 4,
        // That side faces a void: a hole left inside the map on purpose (the 2D
        // editor's Delete and Leave Hole, Ctrl+Delete). Its sector is INVALID_ID
        // like the level's outside; the flag only tells MapTopology to keep the
        // space enclosed there empty instead of filling it with a new sector.
        // Rewritten by every topology rebuild.
        FRONT_VOID = 1u << 5,
        BACK_VOID = 1u << 6,
        // Draw Only To Mask: the wall isn't painted, it only writes its
        // shaderMask (see Entity::EntityFlag::MASK_ONLY).
        MASK_ONLY = 1u << 7,
        // Raycasts pass through the upper and lower pieces (Top and Bottom),
        // like MIDDLE_IGNORED_BY_RAYCAST does for the middle.
        UPPER_LOWER_IGNORED_BY_RAYCAST = 1u << 8,
    };

    uint16_t flags = static_cast<uint16_t>(WallFlag::MIDDLE_HAS_COLLISION);

    void SetFlag(const WallFlag flag, const bool on) {
        const auto bit = static_cast<uint16_t>(flag);
        flags = static_cast<uint16_t>(on ? flags | bit : flags & ~bit);
    }

    [[nodiscard]] bool HasFlag(const WallFlag flag) const {
        return (flags & static_cast<uint16_t>(flag)) != 0;
    }

    // Which entities physics and Pathfinders let it block. Default: every one.
    CollisionFilter collisionFilter;

    // WallAutomapBits.
    uint8_t automap = 0;

    // Shader Mask: 0-255 written for each of the wall's pixels into the mask
    // post shaders read with SurfaceMask(). 0 = none.
    uint8_t shaderMask = 0;

    [[nodiscard]] bool IsAutomapSecret() const { return (automap & WALL_AUTOMAP_SECRET) != 0; }
    [[nodiscard]] bool IsAutomapSeen() const { return (automap & WALL_AUTOMAP_SEEN) != 0; }

    void SetAutomapBit(const uint8_t bit, const bool on) {
        automap = static_cast<uint8_t>(on ? automap | bit : automap & ~bit);
    }

    Vector2 start, end;
    Vector4 color;

    WallSurface top;
    WallSurface bottom;
    WallSurface middle;

    std::vector<Event> events;
    std::vector<Dispatch> dispatches;

    // Read only — do not change
    Vector2 dir, normal, vector;
    float lengthSq; // lengthSquared
    float length;
    float angle;
    int quad3DCount = 0; // how many of quads3D are used

    std::array<std::array<Vector3, 4>, 2> quads3D = {};

    // Per-quad 3D AABBs for physics early-out.
    // Filled by RebuildQuadAabbs() whenever quads3D is written.
    std::array<Vector3, 2> quadAabbMin = {};
    std::array<Vector3, 2> quadAabbMax = {};

    //quads3D[0] // first quad
    //quads3D[1] // second quad

    // quad[0] = bottomStart
    // quad[1] = bottomEnd
    // quad[2] = topEnd
    // quad[3] = topStart

    Wall(
    const Vector2& start,
    const Vector2& end,
    const Vector4 color,
    const ID fs = INVALID_ID,
    const ID bs = INVALID_ID,
    std::string topTexture = {},
    const int floor = 0 // Currently unused
    )
    : frontSector(fs),
      backSector(bs),
      start(start),
      end(end),
      color(color)
    {
        top.texture.Set(std::move(topTexture));
        RefreshDerived();
    }

    // A sector on both sides: the wall can show a Bottom texture too.
    [[nodiscard]] bool IsPortal() const {
        return frontSector != INVALID_ID && backSector != INVALID_ID && frontSector != backSector;
    }

    [[nodiscard]] WallSurface& Surface(const WallSurfaceSlot slot) {
        switch (slot) {
            case WallSurfaceSlot::Bottom: return bottom;
            case WallSurfaceSlot::Middle: return middle;
            default: return top;
        }
    }

    [[nodiscard]] const WallSurface& Surface(const WallSurfaceSlot slot) const {
        return const_cast<Wall*>(this)->Surface(slot);
    }

    // Openings exist only on portals, and a middle without a texture draws
    // nothing at all.
    [[nodiscard]] bool HasMiddle() const {
        return !middle.texture.Empty();
    }

    // Recomputes dir/normal/vector/lengthSq/length from the current
    // start/end. The constructor calls this itself; call it again after
    // directly mutating start or end (e.g. MapTopology splitting a wall
    // during a topology rebuild) so those fields don't go stale - this
    // is the only place that math lives, so it can't drift between the
    // two call sites.
    void RefreshDerived() {
        vector = end - start;
        lengthSq = Vector2Math::Dot(vector, vector);
        length = std::sqrt(lengthSq);

        if (length > Constants::Epsilon) {
            dir = vector / length;
            normal = {-dir.y, dir.x};
        }
        else {
            dir = {0.0f, 0.0f};
            normal = {0.0f, 0.0f};
        }

        // Degrees in [0, 360), measured from +X towards +Y along start -> end.
        if (length > Constants::Epsilon) {
            angle = std::atan2(vector.y, vector.x) * Constants::RadToDeg;
            if (angle < 0.0f) angle += 360.0f;
        }
        else angle = 0.0f;
    }

    void RebuildQuadAabbs() {
        for (int i = 0; i < quad3DCount; ++i) {
            const auto& q = quads3D[i];
            quadAabbMin[i] = {
                std::min({ q[0].x, q[1].x, q[2].x, q[3].x }),
                std::min({ q[0].y, q[1].y, q[2].y, q[3].y }),
                std::min({ q[0].z, q[1].z, q[2].z, q[3].z })
            };
            quadAabbMax[i] = {
                std::max({ q[0].x, q[1].x, q[2].x, q[3].x }),
                std::max({ q[0].y, q[1].y, q[2].y, q[3].y }),
                std::max({ q[0].z, q[1].z, q[2].z, q[3].z })
            };
        }
    }
};

#endif //TILKY_ENGINE_WALL_H