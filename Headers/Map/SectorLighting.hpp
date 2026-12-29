#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Objects/Components.hpp"

struct Level;

// What changed in a sector, as told to the lights watching it.
enum SectorSignal : std::uint8_t {
    SECTOR_SIGNAL_NONE = 0,
    SECTOR_SIGNAL_SURFACE_MOVED = 1 << 0,  // a floor or ceiling's height or slope: doors, lifts
    SECTOR_SIGNAL_SEE_THROUGH = 1 << 1,    // a floor or ceiling became see-through, or solid
    SECTOR_SIGNAL_FLOORS_CHANGED = 1 << 2, // a floor layer was added or removed
    SECTOR_SIGNAL_SHAPE_CHANGED = 1 << 3   // one of its walls moved or joins other sectors
};

// Which lights reach which floors, kept up to date by signals. Every sector
// knows the lights that watch it. Once a frame each sector is checked for a
// change; one that changed works out what it was and signals its lights, and
// only signalled lights (or ones that changed themselves) flood again.
//
// The changes are found by comparing with the last update, not reported by
// whoever makes them, so scripts, dispatches and the editor can't forget to.
// A level with no lit Light does none of this.
class SectorLighting {
public:
    struct Light {
        // What the flood used. A light whose own differ floods again; colour,
        // intensity and the rest don't matter to it.
        Vector3 position;
        Vector3 direction;
        float range = 0.0f;
        float halfAngle = 0.0f; // of a Spot's cone in radians, 0 = Point

        std::uint8_t signals = SECTOR_SIGNAL_NONE; // since its last flood
        bool changed = true;                       // new, or one of the above changed
        std::uint32_t seenUpdate = 0;
        std::uint32_t version = 0; // different after every flood

        std::vector<MapQueries::FloorLayerRef> reached; // is in these layers' litBy
        std::vector<int> watching;                      // is in these sectors' watchedBy
    };

    // Before drawing, once a frame.
    void Update(const Level& level);

    // The lit Lights, in the level's component order.
    [[nodiscard]] const std::vector<ComponentInstanceID>& ActiveLights() const { return activeLights; }
    [[nodiscard]] const Light* GetLight(ComponentInstanceID light) const;

    // The lights that reach a floor layer.
    [[nodiscard]] const std::vector<ComponentInstanceID>& LitBy(int sector, int floor) const;

    // Goes up whenever some LitBy may have changed.
    [[nodiscard]] std::uint32_t Version() const { return version; }
    // Floods run by the last Update.
    [[nodiscard]] int LastFloodCount() const { return lastFloodCount; }

    // For what reaches past one floor layer, such as a big model.
    [[nodiscard]] const MapQueries::SectorPortals& Portals() const { return portals; }

private:
    struct FloorShape {
        float floorHeight = 0.0f;
        float ceilingHeight = 0.0f;
        float floorSlope = 0.0f;
        float ceilingSlope = 0.0f;
        std::uint8_t floorDirection = 0;
        std::uint8_t ceilingDirection = 0;
        bool floorSeeThrough = false;
        bool ceilingSeeThrough = false;

        bool operator==(const FloorShape&) const = default;
    };

    struct WallShape {
        Vector2 start;
        Vector2 end;
        ID frontSector = INVALID_ID;
        ID backSector = INVALID_ID;
    };

    struct SectorRecord {
        ID id = INVALID_ID;
        std::vector<FloorShape> floors;                      // at the last update
        std::vector<std::vector<ComponentInstanceID>> litBy; // by floor layer
        std::vector<ComponentInstanceID> watchedBy;          // lights whose flood tested this sector, blocked or not
    };

    static FloorShape ShapeOf(const SectorFloor& floor);

    void Clear();
    void Reset(const Level& level);
    void CheckWalls(const Level& level);
    void CheckSectors(const Level& level);
    void Signal(int sector, std::uint8_t what);
    void CheckLights(const Level& level);
    void Flood(const Level& level, ComponentInstanceID id, Light& light);
    void Unregister(ComponentInstanceID id, Light& light);

    std::vector<SectorRecord> sectors; // as level.sectors
    std::vector<WallShape> walls;      // as level.walls
    std::unordered_map<ComponentInstanceID, Light> lights;
    std::vector<ComponentInstanceID> activeLights;
    MapQueries::SectorPortals portals;

    std::uint32_t version = 0;
    std::uint32_t updateCount = 0;
    int lastFloodCount = 0;
};
