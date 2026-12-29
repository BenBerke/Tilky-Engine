#include "Headers/Map/SectorLighting.hpp"

#include <algorithm>
#include <ranges>

#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Objects/Level.hpp"

namespace {
    bool Same(const Vector2& a, const Vector2& b) { return a.x == b.x && a.y == b.y; }
    bool Same(const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
}

const SectorLighting::Light* SectorLighting::GetLight(const ComponentInstanceID light) const {
    const auto it = lights.find(light);
    return it == lights.end() ? nullptr : &it->second;
}

const std::vector<ComponentInstanceID>& SectorLighting::LitBy(const int sector, const int floor) const {
    static const std::vector<ComponentInstanceID> none;
    if (sector < 0 || sector >= static_cast<int>(sectors.size())) return none;
    const SectorRecord& record = sectors[sector];
    return floor < 0 || floor >= static_cast<int>(record.litBy.size()) ? none : record.litBy[floor];
}

SectorLighting::FloorShape SectorLighting::ShapeOf(const SectorFloor& floor) {
    return {
        floor.floor.height,
        floor.ceiling.height,
        floor.floor.slopeStrength,
        floor.ceiling.slopeStrength,
        static_cast<std::uint8_t>(floor.floor.slopeDirection),
        static_cast<std::uint8_t>(floor.ceiling.slopeDirection),
        floor.floor.texture.ShownColor().w < 1.0f,
        floor.ceiling.texture.ShownColor().w < 1.0f
    };
}

void SectorLighting::Update(const Level& level) {
    ++updateCount;
    lastFloodCount = 0;

    const bool anyLit = std::ranges::any_of(level.lights.components, &ComponentLight::IsLit);

    if (!anyLit) {
        if (!sectors.empty() || !lights.empty()) Clear();
        return;
    }

    // Sectors or walls added, removed or reordered (the editor, another
    // level): every index held here is worthless, so start over.
    const bool sameLayout =
        sectors.size() == level.sectors.size() &&
        walls.size() == level.walls.size() &&
        std::ranges::equal(sectors, level.sectors, {}, &SectorRecord::id, &Sector::id);

    if (!sameLayout) Reset(level);
    else {
        CheckWalls(level);
        CheckSectors(level);
    }

    CheckLights(level);

    for (const ComponentInstanceID id : activeLights) {
        Light& light = lights.at(id);
        if (light.changed || light.signals != SECTOR_SIGNAL_NONE) Flood(level, id, light);
    }
}

void SectorLighting::Clear() {
    sectors.clear();
    walls.clear();
    lights.clear();
    activeLights.clear();
    portals = {};
    ++version;
}

void SectorLighting::Reset(const Level& level) {
    Clear();

    sectors.resize(level.sectors.size());
    for (size_t i = 0; i < sectors.size(); ++i) {
        const Sector& sector = level.sectors[i];
        sectors[i].id = sector.id;
        sectors[i].floors.reserve(sector.floors.size());
        for (const SectorFloor& floor : sector.floors) sectors[i].floors.push_back(ShapeOf(floor));
        sectors[i].litBy.resize(sector.floors.size());
    }

    walls.reserve(level.walls.size());
    for (const Wall& wall : level.walls) walls.push_back({wall.start, wall.end, wall.frontSector, wall.backSector});

    MapQueries::BuildSectorPortals(level, portals);
}

void SectorLighting::Signal(const int sector, const std::uint8_t what) {
    for (const ComponentInstanceID id : sectors[sector].watchedBy) lights.at(id).signals |= what;
}

void SectorLighting::CheckWalls(const Level& level) {
    bool relinked = false;
    bool anyChanged = false;

    for (size_t i = 0; i < walls.size(); ++i) {
        const Wall& wall = level.walls[i];
        WallShape& last = walls[i];

        const bool linksChanged = last.frontSector != wall.frontSector || last.backSector != wall.backSector;
        if (!linksChanged && Same(last.start, wall.start) && Same(last.end, wall.end)) continue;

        // The sectors it was part of, and the ones it is part of now.
        for (const ID id : {last.frontSector, last.backSector, wall.frontSector, wall.backSector})
            if (const auto it = std::ranges::find(sectors, id, &SectorRecord::id); id != INVALID_ID && it != sectors.end())
                Signal(static_cast<int>(it - sectors.begin()), SECTOR_SIGNAL_SHAPE_CHANGED);

        relinked |= linksChanged;
        anyChanged = true;
        last = {wall.start, wall.end, wall.frontSector, wall.backSector};
    }

    if (relinked) MapQueries::BuildSectorPortals(level, portals);

    // A light outside every sector watches none; one may cover it now.
    if (anyChanged)
        for (Light& light : lights | std::views::values)
            if (light.watching.empty()) light.changed = true;
}

void SectorLighting::CheckSectors(const Level& level) {
    for (size_t i = 0; i < sectors.size(); ++i) {
        const std::vector<SectorFloor>& now = level.sectors[i].floors;
        SectorRecord& record = sectors[i];

        // The quick check: nearly always nothing changed.
        const bool sameCount = record.floors.size() == now.size();
        if (sameCount && std::ranges::equal(record.floors, now, {}, {}, ShapeOf)) continue;

        std::uint8_t what = SECTOR_SIGNAL_NONE;

        if (!sameCount) {
            what |= SECTOR_SIGNAL_FLOORS_CHANGED;
            record.floors.resize(now.size());
            record.litBy.resize(now.size());
            ++version;
        }

        for (size_t f = 0; f < now.size(); ++f) {
            const FloorShape shape = ShapeOf(now[f]);
            const FloorShape& last = record.floors[f];

            if (shape.floorHeight != last.floorHeight || shape.ceilingHeight != last.ceilingHeight ||
                shape.floorSlope != last.floorSlope || shape.ceilingSlope != last.ceilingSlope ||
                shape.floorDirection != last.floorDirection || shape.ceilingDirection != last.ceilingDirection)
                what |= SECTOR_SIGNAL_SURFACE_MOVED;
            if (shape.floorSeeThrough != last.floorSeeThrough || shape.ceilingSeeThrough != last.ceilingSeeThrough)
                what |= SECTOR_SIGNAL_SEE_THROUGH;

            record.floors[f] = shape;
        }

        Signal(static_cast<int>(i), what);
    }
}

void SectorLighting::CheckLights(const Level& level) {
    activeLights.clear();

    for (const ComponentLight& component : level.lights.components) {
        if (!component.IsLit()) continue;

        const ComponentTransform* transform = level.transforms.Get(component.ownerID);
        if (transform == nullptr) continue;

        activeLights.push_back(component.instanceID);
        Light& light = lights[component.instanceID];
        light.seenUpdate = updateCount;

        const bool spot = component.type == LightType::SPOT;
        const Vector3 position = transform->LocalToWorld(component.offset);
        const Vector3 direction = QuaternionMath::Rotate(transform->rotation.Normalized(), QuaternionMath::LocalForward());
        const float halfAngle = spot ? component.outerAngle * 0.5f * Constants::DegToRad : 0.0f;

        // Turning a Point light changes nothing.
        if (!Same(light.position, position) || light.range != component.range || light.halfAngle != halfAngle ||
            (spot && !Same(light.direction, direction)))
            light.changed = true;

        light.position = position;
        light.direction = direction;
        light.range = component.range;
        light.halfAngle = halfAngle;
    }

    // Gone, disabled or turned off: out of every sector's lists.
    for (auto it = lights.begin(); it != lights.end();) {
        if (it->second.seenUpdate == updateCount) {
            ++it;
            continue;
        }
        Unregister(it->first, it->second);
        it = lights.erase(it);
    }
}

void SectorLighting::Unregister(const ComponentInstanceID id, Light& light) {
    for (const MapQueries::FloorLayerRef& layer : light.reached)
        if (std::vector<std::vector<ComponentInstanceID>>& litBy = sectors[layer.sector].litBy; layer.floor < static_cast<int>(litBy.size()))
            std::erase(litBy[layer.floor], id);
    for (const int sector : light.watching) std::erase(sectors[sector].watchedBy, id);

    light.reached.clear();
    light.watching.clear();
    ++version;
}

void SectorLighting::Flood(const Level& level, const ComponentInstanceID id, Light& light) {
    Unregister(id, light);
    ++lastFloodCount;

    const int startSector = MapQueries::FindSectorContainingPoint(level.sectors, {light.position.x, light.position.z});

    const MapQueries::ReachCone cone{light.direction, light.halfAngle};
    MapQueries::GetFloorsInReach(level, portals, startSector, light.position, light.range,
                                 light.halfAngle > 0.0f ? &cone : nullptr, light.reached, light.watching);

    for (const MapQueries::FloorLayerRef& layer : light.reached) sectors[layer.sector].litBy[layer.floor].push_back(id);
    for (const int sector : light.watching) sectors[sector].watchedBy.push_back(id);

    light.signals = SECTOR_SIGNAL_NONE;
    light.changed = false;
    light.version = version;
}
