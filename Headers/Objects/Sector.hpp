#ifndef TILKY_ENGINE_SECTOR_H
#define TILKY_ENGINE_SECTOR_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Objects/Types.hpp"
#include "Headers/Objects/ScriptPublicType.hpp"
#include "Wall.hpp"
#include "Event.hpp"

struct Linedef;

using ID = uint32_t;

struct Triangle {
    Vector2 a, b, c;
};

// Axis-aligned box on the map plane (x, y of Vector2 = world x, z).
struct SectorBox {
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;

    [[nodiscard]] bool Contains(const Vector2 point) const {
        return point.x >= minX && point.x <= maxX && point.y >= minY && point.y <= maxY;
    }

    [[nodiscard]] static SectorBox Of(const std::vector<Vector2>& loop) {
        SectorBox box;
        if (loop.empty()) return box;
        box.minX = box.maxX = loop[0].x;
        box.minY = box.maxY = loop[0].y;
        for (const Vector2& v : loop) {
            box.minX = std::min(box.minX, v.x);
            box.maxX = std::max(box.maxX, v.x);
            box.minY = std::min(box.minY, v.y);
            box.maxY = std::max(box.maxY, v.y);
        }
        return box;
    }
};

// Towards
enum SlopeDirection {
    PLUS_X = 0,
    MINUS_X = 1,
    PLUS_Z = 2,
    MINUS_Z = 3
};

struct SectorSurface {
    float height = 0.0f;
    Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    SurfaceTexture texture; // frames, each with its own offset/scale/flip

    SlopeDirection slopeDirection = PLUS_X;
    float slopeStrength = 0.0f; // the slope's angle in degrees

    // Height gained per world unit for a slope of `degrees`. Held just short
    // of vertical so it stays finite.
    static float GradientFromDegrees(const float degrees) {
        constexpr float MAX_DEGREES = 89.0f;
        return std::tan(std::clamp(degrees, -MAX_DEGREES, MAX_DEGREES) * Constants::DegToRad);
    }

    // Height gained per world unit along slopeDirection.
    [[nodiscard]] float SlopeGradient() const { return GradientFromDegrees(slopeStrength); }

};

// A floor or ceiling travelling toward the opposite surface of its
// SectorFloor, or toward a fixed height. Started from Lua
// (Sector:MoveFloorToCeiling, Sector:MoveFloorTo and friends) and advanced
// once per frame by SectorFloor::UpdateMovement. Runtime-only state: never
// serialized.
struct SurfaceMove {
    bool active = false;
    float speed = 0.0f; // units per second
    float gap = 0.0f;   // distance to stop short of the opposite surface

    // Set by MoveFloorTo/MoveCeilingTo: head for `targetHeight` instead of
    // the opposite surface. Still never passes the opposite surface.
    bool hasTargetHeight = false;
    float targetHeight = 0.0f;

    SectorCollision collision = SECTOR_FORCE_MOVE;
    float startHeight = 0.0f; // where SECTOR_RETRACT goes back to

    bool retracting = false; // heading back after being blocked (SECTOR_RETRACT)
};

// A light colour change spread over time (Sector:FadeLight), advanced once
// per frame by Level::UpdateSectorMovement. Runtime-only: never serialized.
struct LightFade {
    bool active = false;
    Vector3 from = {0.0f, 0.0f, 0.0f};
    Vector3 to = {0.0f, 0.0f, 0.0f};
    float elapsed = 0.0f;
    float duration = 0.0f;
};

// A sector, or one of its floors, linked to a .sectorpreset (see
// SectorPreset.hpp). The preset's parts follow the file, except what the
// sector overrides. Override units: "tags", "light", "scripts",
// "floor/<floor index>" and "ceiling/<floor index>" (a surface's texture and
// color; a floor's own link uses its own index), "events/<row>" (by
// position) and "dispatches/<name>#<n>" (the nth dispatch with that name).
// `added` holds the rows and dispatches it has that the preset doesn't, in
// the same form. Both lists are worked out by SectorPreset::RefreshOverrides.
// The parts of a sector a .sectorpreset can hold, as bits.
enum SectorPresetPart : std::uint32_t {
    SECTOR_PRESET_EVENTS = 1u << 0,  // events and dispatches
    SECTOR_PRESET_TAGS = 1u << 1,
    SECTOR_PRESET_FLOOR = 1u << 2,   // every floor surface's texture and color
    SECTOR_PRESET_CEILING = 1u << 3, // every ceiling surface's texture and color
    SECTOR_PRESET_LIGHT = 1u << 4,
    SECTOR_PRESET_SCRIPTS = 1u << 5,
    // Not a value but a stamp: applying the preset marks every wall around
    // the sector Secret on the automap (WALL_AUTOMAP_SECRET). Unlinking or
    // applying another preset leaves the walls as they are.
    SECTOR_PRESET_SECRET_WALLS = 1u << 6
};

struct SectorPresetLink {
    std::string preset; // Assets-relative, with extension; empty: not linked
    std::vector<std::string> overrides;
    std::vector<std::string> added;

    [[nodiscard]] bool IsLinked() const { return !preset.empty(); }
    bool operator==(const SectorPresetLink&) const = default;
};

// Ceiling height of a new sector (its floor is at 0): Ultimate Doom
// Builder's default.
inline constexpr float DEFAULT_SECTOR_CEILING_HEIGHT = 128.0f;

struct SectorFloor {
    SectorSurface floor;
    SectorSurface ceiling;

    SurfaceMove floorMove;
    SurfaceMove ceilingMove;

    // The floor's layer: tags, events and dispatches that only concern
    // things on this floor (between it and its ceiling), and a preset link
    // of its own. Sectors have no tags, events or dispatches of their own:
    // they all live on floors (old levels' sector ones load onto floor 1).
    // Event owner: EventOwnerKind::FLOOR. A new floor starts without any.
    std::vector<uint16_t> tagIds;
    std::vector<Event> events;
    std::vector<Dispatch> dispatches;
    SectorPresetLink presetLink;

    // Object State: a number of its own that events read and set
    // (Set Variable's Object State / Instigator State). Starts at 0.
    ObjectState state = 0;

    // How far the floor moved in this frame's Level::UpdateSectorMovement
    // (moves and parent propagation): positive up, negative down. Physics
    // snaps grounded bodies down a lowering floor instead of letting them
    // fall after it, and the camera doesn't smooth-step a rising one.
    // Runtime-only.
    float floorDelta = 0.0f;

    // The floor's on/off settings, one bit each (SectorFloorFlag).
    enum class SectorFloorFlag : uint8_t {
        // Save Permanently: Object State changes made while playing are written
        // to disk and come back when the level starts again (ObjectStateSaves).
        SAVE_STATE = 1u << 0,
        // Draw Only To Mask: the floor/ceiling isn't painted, it only writes
        // its shaderMask (see Entity::EntityFlag::MASK_ONLY).
        MASK_ONLY = 1u << 1,
    };

    uint8_t flags = 0;

    // Shader Mask: 0-255 written for each of this floor layer's pixels (floor
    // and ceiling) into the mask post shaders read with SurfaceMask(). 0 = none.
    uint8_t shaderMask = 0;

    void SetFlag(const SectorFloorFlag flag, const bool on) {
        const auto bit = static_cast<uint8_t>(flag);
        flags = static_cast<uint8_t>(on ? flags | bit : flags & ~bit);
    }

    [[nodiscard]] bool HasFlag(const SectorFloorFlag flag) const {
        return (flags & static_cast<uint8_t>(flag)) != 0;
    }

    // Drops the layer (a copied floor that shouldn't keep it).
    void ClearLayer() {
        tagIds.clear();
        state = 0;
        SetFlag(SectorFloorFlag::SAVE_STATE, false);
        events.clear();
        dispatches.clear();
        presetLink = {};
    }

    // A move never closes the room completely: the floor has to stay below
    // its ceiling, so any smaller gap is raised to this.
    static constexpr float MIN_MOVE_GAP = 0.01f;

    // Where each move stops. Follows the opposite surface, so a floor moving
    // up still stops `gap` below a ceiling that is itself moving. A move to a
    // fixed height stops there, or at the opposite surface if that is closer.
    [[nodiscard]] float FloorMoveTarget() const {
        const float limit = ceiling.height - floorMove.gap;
        return floorMove.hasTargetHeight ? std::min(floorMove.targetHeight, limit) : limit;
    }

    [[nodiscard]] float CeilingMoveTarget() const {
        const float limit = floor.height + ceilingMove.gap;
        return ceilingMove.hasTargetHeight ? std::max(ceilingMove.targetHeight, limit) : limit;
    }

    void MoveFloorToCeiling(const float speed, const float gap, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        floorMove = {true, speed, std::max(gap, MIN_MOVE_GAP), false, 0.0f, collision, floor.height};
    }

    void MoveCeilingToFloor(const float speed, const float gap, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        ceilingMove = {true, speed, std::max(gap, MIN_MOVE_GAP), false, 0.0f, collision, ceiling.height};
    }

    // Moves toward an absolute height, up or down.
    void MoveFloorTo(const float height, const float speed, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        floorMove = {true, speed, MIN_MOVE_GAP, true, height, collision, floor.height};
    }

    void MoveCeilingTo(const float height, const float speed, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        ceilingMove = {true, speed, MIN_MOVE_GAP, true, height, collision, ceiling.height};
    }

    void MoveFloorToOverTime(const float height, const float seconds, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        MoveFloorTo(height, 0.0f, collision);
        floorMove.speed = SpeedForDuration(FloorMoveTarget() - floor.height, seconds);
    }

    void MoveCeilingToOverTime(const float height, const float seconds, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        MoveCeilingTo(height, 0.0f, collision);
        ceilingMove.speed = SpeedForDuration(CeilingMoveTarget() - ceiling.height, seconds);
    }

    // Same as above, with the speed picked so the move takes `seconds` from
    // the current heights. 0 seconds snaps on the next update.
    void MoveFloorToCeilingOverTime(const float seconds, const float gap, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        MoveFloorToCeiling(0.0f, gap, collision);
        floorMove.speed = SpeedForDuration(FloorMoveTarget() - floor.height, seconds);
    }

    void MoveCeilingToFloorOverTime(const float seconds, const float gap, const SectorCollision collision = SECTOR_FORCE_MOVE) {
        MoveCeilingToFloor(0.0f, gap, collision);
        ceilingMove.speed = SpeedForDuration(CeilingMoveTarget() - ceiling.height, seconds);
    }

    // Turns a blocked move around (SECTOR_RETRACT): heads back to where it
    // started at the same speed. Going back moves away from whatever blocked
    // it, so the way back doesn't check for entities.
    static void Retract(SurfaceMove& move) {
        move = {true, move.speed, MIN_MOVE_GAP, true, move.startHeight, SECTOR_FORCE_MOVE, move.startHeight, true};
    }

    [[nodiscard]] bool IsMoving() const {
        return floorMove.active || ceilingMove.active;
    }

    [[nodiscard]] bool IsFloorMoving() const { return floorMove.active; }
    [[nodiscard]] bool IsCeilingMoving() const { return ceilingMove.active; }

    void StopMoving() {
        floorMove.active = false;
        ceilingMove.active = false;
    }

    // Advances the active moves by `deltaTime` seconds. `lowest`/`highest`
    // are the heights this interval may not leave (the previous interval's
    // ceiling and the next one's floor). Returns true if a height changed.
    bool UpdateMovement(const float deltaTime, const float lowest, const float highest) {
        const float floorBefore = floor.height;
        const float ceilingBefore = ceiling.height;

        if (floorMove.active) {
            const float target = std::max(FloorMoveTarget(), lowest);
            floor.height = MoveToward(floor.height, target, floorMove.speed * deltaTime);
            if (floor.height == target) floorMove.active = false;
        }

        if (ceilingMove.active) {
            const float target = std::min(CeilingMoveTarget(), highest);
            ceiling.height = MoveToward(ceiling.height, target, ceilingMove.speed * deltaTime);
            if (ceiling.height == target) ceilingMove.active = false;
        }

        return floor.height != floorBefore || ceiling.height != ceilingBefore;
    }

private:
    static float SpeedForDuration(const float distance, const float seconds) {
        if (seconds <= 0.0f) return std::numeric_limits<float>::infinity();
        return std::abs(distance) / seconds;
    }

    // Written as !(maxDelta < distance) so an infinite speed times a zero
    // deltaTime (NaN) snaps to the target instead of poisoning the height.
    static float MoveToward(const float current, const float target, const float maxDelta) {
        if (!(maxDelta < std::abs(target - current))) return target;
        return target > current ? current + maxDelta : current - maxDelta;
    }
};

// A Lua script attached to a sector. Deliberately NOT a ComponentScript and
// not part of Level::scripts: sectors are not entities.
using SectorScript = ScriptAttachmentData;

struct Sector {
    std::string name;

    // Scripts attached to this sector (zero or more). They live on the
    // sector itself, so deleting a sector, snapshotting/restoring geometry
    // for undo, and copying a sector all carry or drop them with it. The
    // runtime never holds a pointer to this vector - it finds the sector by
    // `id` (Level::sectorIDToIndex) and the script by instanceID every time
    // it ticks, so vector reallocation can't leave it dangling.
    std::vector<SectorScript> scripts;

    // Next instanceID AddScript() hands out. Only ever increases, so an ID
    // freed by RemoveScript() is never reused while a live instance might
    // still be bound to it. Not serialized - rebuilt from `scripts` on load.
    ScriptInstanceID nextScriptInstanceID = 1;

    // Tags, events and dispatches are on the floors (SectorFloor).

    // The whole sector's preset link: light, scripts and looks, and its
    // events and tags go to floor 1 (unless floor 1 has its own link).
    SectorPresetLink presetLink;

    SectorScript& AddScript() {
        SectorScript& script = scripts.emplace_back();
        script.instanceID = nextScriptInstanceID++;
        return script;
    }

    SectorScript* GetScript(const ScriptInstanceID instanceID) {
        for (SectorScript& script : scripts) if (script.instanceID == instanceID) return &script;
        return nullptr;
    }

    [[nodiscard]] const SectorScript* GetScript(const ScriptInstanceID instanceID) const {
        for (const SectorScript& script : scripts) if (script.instanceID == instanceID) return &script;
        return nullptr;
    }

    bool RemoveScript(const ScriptInstanceID instanceID) {
        return std::erase_if(scripts, [instanceID](const SectorScript& script) {
            return script.instanceID == instanceID;
        }) != 0;
    }

    std::vector<SectorFloor> floors = {
        {
            {0.0f, {1.0f, 1.0f, 1.0f, 1.0f}, {}},
            {DEFAULT_SECTOR_CEILING_HEIGHT, {1.0f, 1.0f, 1.0f, 1.0f}, {}}
        }
    };

    Vector3 light = {255.0f, 255.0f, 255.0f};

    // Runtime-only (see LightFade). Not serialized, not carried by MapTopology.
    LightFade lightFade;

    // Advances lightFade by `deltaTime`. Returns true if `light` changed.
    bool UpdateLightFade(const float deltaTime) {
        if (!lightFade.active) return false;

        lightFade.elapsed += deltaTime;

        if (lightFade.duration <= 0.0f || lightFade.elapsed >= lightFade.duration) {
            light = lightFade.to;
            lightFade.active = false;
            return true;
        }

        const float t = lightFade.elapsed / lightFade.duration;
        light = {
            lightFade.from.x + (lightFade.to.x - lightFade.from.x) * t,
            lightFade.from.y + (lightFade.to.y - lightFade.from.y) * t,
            lightFade.from.z + (lightFade.to.z - lightFade.from.z) * t
        };
        return true;
    }

    std::vector<Vector2> vertices;

    // Boundary of each sector nested directly inside this one - a pillar,
    // island, or any other fully-enclosed sector cut out of this one's
    // floor/ceiling. Only direct children: a hole inside one of these
    // holes belongs to that child's own innerLoops, not here. Rebuilt
    // from scratch by MapTopology alongside `vertices`/`triangles` on
    // every topology edit, same as the outer boundary.
    std::vector<std::vector<Vector2>> innerLoops;

    std::vector<Triangle> triangles;

    // Cache derived from `vertices`/`innerLoops` so point lookups can skip
    // the full polygon test: a box round the outer boundary, one per inner
    // loop, and the outer boundary's area (smallest-area tie-break).
    // Refilled by RecalculateBounds wherever those loops are written and by
    // MapQueries::RebuildSectorRuntimeLinks. Until then boundsValid is
    // false and lookups fall back to the plain polygon test. Not
    // serialized.
    SectorBox bounds;
    std::vector<SectorBox> innerLoopBounds;
    float area = 0.0f;
    bool boundsValid = false;

    void RecalculateBounds() {
        bounds = SectorBox::Of(vertices);
        innerLoopBounds.clear();
        innerLoopBounds.reserve(innerLoops.size());
        for (const std::vector<Vector2>& loop : innerLoops) innerLoopBounds.push_back(SectorBox::Of(loop));

        float twiceArea = 0.0f;
        for (size_t i = 0, j = vertices.empty() ? 0 : vertices.size() - 1; i < vertices.size(); j = i++)
            twiceArea += vertices[j].x * vertices[i].y - vertices[i].x * vertices[j].y;
        area = std::fabs(twiceArea) * 0.5f;

        boundsValid = true;
    }

    ID id = INVALID_ID;

    // Logical parent, INVALID_ID for a root sector. This is the source of
    // truth for the hierarchy - only change it through Level::SetSectorParent.
    ID parentID = INVALID_ID;

    // Direct children's IDs. A cache derived from every sector's parentID,
    // kept in sync by Level::SetSectorParent and refilled from scratch by
    // Level::RebuildSectorChildren. Not a source of truth, don't serialize it.
    std::vector<ID> children;

    std::vector<ID> entitiesInside;
    std::vector<Sector*> neighbors;
    std::vector<Wall*> walls;
    std::vector<Sector*> pvs;

    // Every linedef touching this sector's floor area (one spanning several
    // sectors is in each). Runtime only: built by
    // MapQueries::AssignLinedefsToSectors when the level starts, so it goes
    // stale if linedefs or sectors are added or removed after that.
    std::vector<Linedef*> linedefs;
};

#endif