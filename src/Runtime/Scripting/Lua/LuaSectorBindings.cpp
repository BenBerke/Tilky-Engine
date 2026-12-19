//
// Created by berke on 7/6/2026.
//

#include <Headers/Objects/LuaWrappers.hpp>
#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaSurfaceTextureBindings.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

namespace {
    using namespace LuaBindingMetadata;

    // The floor or ceiling's frames, for LuaSurfaceTextureBindings::Bind.
    template<bool CEILING>
    struct FlatAccess {
        static const SurfaceTexture& Read(const ScriptSectorFloor& floor) { return floor.ReadTexture(CEILING); }

        template<typename Fn>
        static void Write(const ScriptSectorFloor& floor, Fn&& write) { floor.WriteTexture(CEILING, std::forward<Fn>(write)); }
    };

    void RegisterSectorMetadata() {
        std::vector<PropertyDoc> floorProperties = {
            Prop("index", "integer", true, "1-based."),
            Prop("isValid", "boolean", true),
            Prop("floorHeight", "number"),
            Prop("ceilingHeight", "number"),
            Prop("floorColor", "Vector4", false, "Reading gives the showing frame's color; writing sets every frame's."),
            Prop("ceilingColor", "Vector4", false, "Reading gives the showing frame's color; writing sets every frame's."),
            Prop("floorSky", "boolean", false, "Draws the floor as a sky: its texture wrapped around the camera, unlit."),
            Prop("ceilingSky", "boolean", false, "Draws the ceiling as a sky: its texture wrapped around the camera, unlit."),
            Prop("floorSkyProjection", "SkyProjection", false, "How the floor's sky wraps its texture."),
            Prop("ceilingSkyProjection", "SkyProjection", false, "How the ceiling's sky wraps its texture."),
            Prop("floorTexture", "string"),
            Prop("ceilingTexture", "string"),
            Prop("tagCount", "integer", true, "This floor's own tags (set under the floor in the sector inspector)."),
            Prop("state", "integer", false, "This floor's Object State: a 32-bit whole number (-2147483648 to 2147483647) that events read and Set Variable changes. Values outside are clamped."),
            Prop("shaderMask", "integer", false, "This floor layer's Shader Mask: 0 to 255, written for each of its pixels into the mask post shaders read with SurfaceMask(vUV). 0 = none. Values outside are clamped."),
            Prop("maskOnly", "boolean", false, "Draw Only To Mask: not drawn, only writes its shaderMask, for a post shader to draw it from what's behind it."),
        };

        std::vector<MethodDoc> floorMethods = {
            Method("ClearFloorTexture"),
            Method("ClearCeilingTexture"),
            Method("HasTag", {Param("tag", "string")}, "boolean", "True if this floor itself has the tag. The sector's own tags aren't counted: see Sector:HasTag."),
            Method("GetTag", {Param("index", "integer")}, "string", "1-based, this floor's own tags."),
        };

        LuaSurfaceTextureBindings::AppendDocs(floorProperties, floorMethods, "floor", "Floor", "floor");
        LuaSurfaceTextureBindings::AppendDocs(floorProperties, floorMethods, "ceiling", "Ceiling", "ceiling");

        RegisterType(Type("SectorFloor", "One floor/ceiling height interval within a Sector.",
                          std::move(floorProperties), std::move(floorMethods)));

        RegisterType(Type("Sector", "A safe reference to one map sector.", {
            Prop("id", "integer", true),
            Prop("isValid", "boolean", true),
            Prop("name", "string", false, "The sector's name (empty if none was set)."),
            Prop("floorHeight", "number", false, "Floor height of the first floor - same as GetFloor(1).floorHeight."),
            Prop("light", "Vector3"),
            Prop("floorCount", "integer", true),
            Prop("vertexCount", "integer", true),
            Prop("wallCount", "integer", true),
            Prop("entityCount", "integer", true),
            Prop("neighborCount", "integer", true),
            Prop("tagCount", "integer", true, "How many different tags the sector's floors have."),
        }, {
            Method("GetFloor", {Param("index", "integer")}, "SectorFloor", "1-based."),
            Method("GetVertex", {Param("index", "integer")}, "Vector2", "1-based."),
            Method("GetWall", {Param("index", "integer")}, "Wall", "1-based."),
            Method("GetEntity", {Param("index", "integer")}, "Entity", "1-based."),
            Method("GetNeighbor", {Param("index", "integer")}, "Sector", "1-based."),
            Method("HasTag", {Param("tag", "string"), Param("floorIndex", "integer?")}, "boolean",
                   "True if floor `floorIndex` (1-based) has the tag. Without a floor index, any of the sector's floors counts."),
            Method("GetFloorIndexAt", {Param("position", "Vector3")}, "integer",
                   "The floor (1-based) whose floor-to-ceiling space `position` is in, or the nearest one. For an entity, pass its transform position (its feet)."),
            Method("GetTag", {Param("index", "integer")}, "string", "1-based, over every floor's tags (no duplicates, floor 1's first). Tags are assigned in the editor - there is no SetTag."),
            Method("MoveFloorToCeiling", {Param("floorIndex", "integer"), Param("speed", "number"), Param("gap", "number?"), Param("collision", "SectorCollision?")}, {},
                   "Moves floor `floorIndex` (1-based) toward its ceiling at `speed` units/s, stopping `gap` below it (default 0). The move runs by itself every frame; starting another replaces it. `collision` (default SectorCollision.ForceMove) is what happens when it would hit an entity's collider."),
            Method("MoveCeilingToFloor", {Param("floorIndex", "integer"), Param("speed", "number"), Param("gap", "number?"), Param("collision", "SectorCollision?")}, {},
                   "Moves the ceiling of floor `floorIndex` (1-based) toward its floor at `speed` units/s, stopping `gap` above it (default 0)."),
            Method("MoveFloorToCeilingOverTime", {Param("floorIndex", "integer"), Param("seconds", "number"), Param("gap", "number?"), Param("collision", "SectorCollision?")}, {},
                   "Like MoveFloorToCeiling, but arrives after `seconds` instead of moving at a set speed."),
            Method("MoveCeilingToFloorOverTime", {Param("floorIndex", "integer"), Param("seconds", "number"), Param("gap", "number?"), Param("collision", "SectorCollision?")}, {},
                   "Like MoveCeilingToFloor, but arrives after `seconds` instead of moving at a set speed."),
            Method("IsMoving", {Param("floorIndex", "integer")}, "boolean", "True while the floor or ceiling of floor `floorIndex` is still moving."),
            Method("StopMoving", {Param("floorIndex", "integer")}, {}, "Stops floor `floorIndex`'s floor and ceiling where they are."),

            // Occupancy
            Method("ContainsEntity", {Param("entity", "Entity")}, "boolean",
                   "True if `entity` is inside this sector. Only the innermost sector counts: an entity in a child sector is not inside the parent."),
            Method("ContainsEntityWithTag", {Param("tag", "string")}, "boolean", "True if any entity inside this sector has `tag`."),
            Method("GetEntities", {}, "Entity[]", "Every entity inside this sector."),
            Method("GetEntitiesWithTag", {Param("tag", "string")}, "Entity[]", "Every entity inside this sector that has `tag`."),
            Method("CountEntities", {Param("tag", "string?")}, "integer", "How many entities are inside; only those with `tag` if given."),
            Method("IsEmpty", {}, "boolean", "True if no entity is inside this sector."),

            // Moving to a set height
            Method("MoveFloorTo", {Param("floorIndex", "integer"), Param("height", "number"), Param("speed", "number"), Param("collision", "SectorCollision?")}, {},
                   "Moves floor `floorIndex`'s floor up or down to `height` at `speed` units/s. Never passes its ceiling. `collision` defaults to SectorCollision.ForceMove."),
            Method("MoveCeilingTo", {Param("floorIndex", "integer"), Param("height", "number"), Param("speed", "number"), Param("collision", "SectorCollision?")}, {},
                   "Moves floor `floorIndex`'s ceiling up or down to `height` at `speed` units/s. Never passes its floor."),
            Method("MoveFloorToOverTime", {Param("floorIndex", "integer"), Param("height", "number"), Param("seconds", "number"), Param("collision", "SectorCollision?")}, {},
                   "Like MoveFloorTo, but arrives after `seconds`."),
            Method("MoveCeilingToOverTime", {Param("floorIndex", "integer"), Param("height", "number"), Param("seconds", "number"), Param("collision", "SectorCollision?")}, {},
                   "Like MoveCeilingTo, but arrives after `seconds`."),
            Method("IsFloorMoving", {Param("floorIndex", "integer")}, "boolean", "True while floor `floorIndex`'s floor is moving."),
            Method("IsCeilingMoving", {Param("floorIndex", "integer")}, "boolean", "True while floor `floorIndex`'s ceiling is moving."),

            // Light
            Method("FadeLight", {Param("color", "Vector3"), Param("seconds", "number")}, {},
                   "Fades `light` to `color` over `seconds`. Setting `light` directly cancels the fade."),
            Method("IsLightFading", {}, "boolean", "True while a FadeLight is running."),

            // Shape
            Method("GetCenter", {}, "Vector2", "Area-weighted centre (x, z). Can lie outside L-shaped or ring-shaped sectors."),
            Method("GetArea", {}, "number", "Floor area, not counting child sectors cut out of it."),
            Method("GetBounds", {}, "Vector2, Vector2", "Returns min, max of the sector's bounding rectangle (x, z)."),
            Method("DistanceToSector", {Param("entity", "Entity")}, "number",
                   "Distance from `entity` (x, z) to the nearest edge of this sector, holes included. 0 while the entity is inside."),
            Method("DistanceToSectorSquared", {Param("entity", "Entity")}, "number",
                   "DistanceToSector squared. Cheaper: compare it against range * range."),
            Method("RandomPointInside", {Param("floorIndex", "integer?")}, "Vector3",
                   "A random point inside the sector, standing on floor `floorIndex` (default 1). Follows mathT.RandomSeed."),
            Method("GetFloorHeightAt", {Param("position", "Vector2|Vector3"), Param("floorIndex", "integer?")}, "number",
                   "Floor height at `position` (x, z), slopes included. floorIndex defaults to 1."),
            Method("GetCeilingHeightAt", {Param("position", "Vector2|Vector3"), Param("floorIndex", "integer?")}, "number",
                   "Ceiling height at `position` (x, z), slopes included. floorIndex defaults to 1."),
        }));

        RegisterType(Enum("SectorCollision",
                          "What a moving floor or ceiling does when it would hit an entity's collider: a ceiling coming down onto it, or a floor lifting it into the ceiling. Last argument of the Sector move functions.", {
            {"ForceMove", SECTOR_FORCE_MOVE, "Moves through entities as if they weren't there. The default."},
            {"Stop", SECTOR_STOP, "Stops the move at the last height that fit."},
            {"Retract", SECTOR_RETRACT, "Goes back to the height the move started from, at the same speed."},
            {"DontMove", SECTOR_DONT_MOVE, "Holds still while blocked and carries on once the entity is out of the way."},
        }));
    }
}

namespace {
    Vector3 RandomPointInside(const ScriptSector& sector, const int floorIndex) {
        const Vector2 point = sector.PointInside(
            LuaScriptSystem::SharedRandomUnitFloat(),
            LuaScriptSystem::SharedRandomUnitFloat(),
            LuaScriptSystem::SharedRandomUnitFloat()
        );

        return {point.x, sector.GetFloorHeightAt(point, floorIndex), point.y};
    }
}

void LuaScriptSystem::RegisterSectorBindings(luau::state& lua) {
    RegisterSectorMetadata();

    lua.create_named_table("SectorCollision",
        "ForceMove", static_cast<int>(SECTOR_FORCE_MOVE),
        "Stop", static_cast<int>(SECTOR_STOP),
        "Retract", static_cast<int>(SECTOR_RETRACT),
        "DontMove", static_cast<int>(SECTOR_DONT_MOVE));

    luau::usertype<ScriptSectorFloor> floorType = lua.new_usertype<ScriptSectorFloor>(
        "SectorFloor",

        "index", luau::readonly_property(
            &ScriptSectorFloor::GetIndex
        ),

        "isValid", luau::readonly_property(
            &ScriptSectorFloor::IsValid
        ),

        "state", luau::property(
            &ScriptSectorFloor::GetState,
            &ScriptSectorFloor::SetState
        ),

        "shaderMask", luau::property(
            &ScriptSectorFloor::GetShaderMask,
            &ScriptSectorFloor::SetShaderMask
        ),

        "maskOnly", luau::property(
            &ScriptSectorFloor::GetMaskOnly,
            &ScriptSectorFloor::SetMaskOnly
        ),

        "floorHeight", luau::property(
            &ScriptSectorFloor::GetFloorHeight,
            &ScriptSectorFloor::SetFloorHeight
        ),

        "ceilingHeight", luau::property(
            &ScriptSectorFloor::GetCeilingHeight,
            &ScriptSectorFloor::SetCeilingHeight
        ),

        "floorColor", luau::property(
            &ScriptSectorFloor::GetFloorColor,
            &ScriptSectorFloor::SetFloorColor
        ),

        "ceilingColor", luau::property(
            &ScriptSectorFloor::GetCeilingColor,
            &ScriptSectorFloor::SetCeilingColor
        ),

        "floorSky", luau::property(&ScriptSectorFloor::GetFloorSky, &ScriptSectorFloor::SetFloorSky),
        "ceilingSky", luau::property(&ScriptSectorFloor::GetCeilingSky, &ScriptSectorFloor::SetCeilingSky),
        "floorSkyProjection", luau::property(&ScriptSectorFloor::GetFloorSkyProjection, &ScriptSectorFloor::SetFloorSkyProjection),
        "ceilingSkyProjection", luau::property(&ScriptSectorFloor::GetCeilingSkyProjection, &ScriptSectorFloor::SetCeilingSkyProjection),

        "floorTexture", luau::property(
            &ScriptSectorFloor::GetFloorTexture,
            &ScriptSectorFloor::SetFloorTexture
        ),

        "ceilingTexture", luau::property(
            &ScriptSectorFloor::GetCeilingTexture,
            &ScriptSectorFloor::SetCeilingTexture
        ),

        "ClearFloorTexture",
        &ScriptSectorFloor::ClearFloorTexture,

        "tagCount", luau::readonly_property(&ScriptSectorFloor::GetTagCount),
        "HasTag", &ScriptSectorFloor::HasTag,
        "GetTag", &ScriptSectorFloor::GetTag,

        "ClearCeilingTexture",
        &ScriptSectorFloor::ClearCeilingTexture
    );

    LuaSurfaceTextureBindings::Bind<ScriptSectorFloor, FlatAccess<false>>(floorType, "floor", "Floor");
    LuaSurfaceTextureBindings::Bind<ScriptSectorFloor, FlatAccess<true>>(floorType, "ceiling", "Ceiling");

    lua.new_usertype<ScriptSector>(
        "Sector",

        "id", luau::readonly_property(
            &ScriptSector::GetID
        ),

        "isValid", luau::readonly_property(
            &ScriptSector::IsValid
        ),

        "name", luau::property(
            &ScriptSector::GetName,
            &ScriptSector::SetName
        ),

        // First floor interval's floor height; see ScriptSector::GetFloorHeight.
        "floorHeight", luau::property(
            &ScriptSector::GetFloorHeight,
            &ScriptSector::SetFloorHeight
        ),

        "light", luau::property(
            &ScriptSector::GetLight,
            &ScriptSector::SetLight
        ),

        "floorCount", luau::readonly_property(
            &ScriptSector::GetFloorCount
        ),

        "vertexCount", luau::readonly_property(
            &ScriptSector::GetVertexCount
        ),

        "wallCount", luau::readonly_property(
            &ScriptSector::GetWallCount
        ),

        "entityCount", luau::readonly_property(
            &ScriptSector::GetEntityCount
        ),

        "neighborCount", luau::readonly_property(
            &ScriptSector::GetNeighborCount
        ),

        // Read-only: tags are assigned from the editor only - no SetTag.
        "tagCount", luau::readonly_property(
            &ScriptSector::GetTagCount
        ),

        "GetFloor", &ScriptSector::GetFloor,
        "GetVertex", &ScriptSector::GetVertex,
        "GetWall", &ScriptSector::GetWall,
        "GetEntity", &ScriptSector::GetEntity,
        "GetNeighbor", &ScriptSector::GetNeighbor,
        "HasTag", luau::overload(
            [](const ScriptSector& self, const std::string& tag) { return self.HasTag(tag); },
            [](const ScriptSector& self, const std::string& tag, const int floorIndex) { return self.HasTag(tag, floorIndex); }
        ),
        "GetFloorIndexAt", &ScriptSector::GetFloorIndexAt,
        "GetTag", &ScriptSector::GetTag,

        // Each move has overloads that leave out the default gap (0) and
        // collision (SectorCollision.ForceMove).
        "MoveFloorToCeiling", luau::overload(
            &ScriptSector::MoveFloorToCeiling,
            [](const ScriptSector& self, const int floorIndex, const float speed, const float gap) {
                self.MoveFloorToCeiling(floorIndex, speed, gap, SECTOR_FORCE_MOVE);
            },
            [](const ScriptSector& self, const int floorIndex, const float speed) {
                self.MoveFloorToCeiling(floorIndex, speed, 0.0f, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveCeilingToFloor", luau::overload(
            &ScriptSector::MoveCeilingToFloor,
            [](const ScriptSector& self, const int floorIndex, const float speed, const float gap) {
                self.MoveCeilingToFloor(floorIndex, speed, gap, SECTOR_FORCE_MOVE);
            },
            [](const ScriptSector& self, const int floorIndex, const float speed) {
                self.MoveCeilingToFloor(floorIndex, speed, 0.0f, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveFloorToCeilingOverTime", luau::overload(
            &ScriptSector::MoveFloorToCeilingOverTime,
            [](const ScriptSector& self, const int floorIndex, const float seconds, const float gap) {
                self.MoveFloorToCeilingOverTime(floorIndex, seconds, gap, SECTOR_FORCE_MOVE);
            },
            [](const ScriptSector& self, const int floorIndex, const float seconds) {
                self.MoveFloorToCeilingOverTime(floorIndex, seconds, 0.0f, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveCeilingToFloorOverTime", luau::overload(
            &ScriptSector::MoveCeilingToFloorOverTime,
            [](const ScriptSector& self, const int floorIndex, const float seconds, const float gap) {
                self.MoveCeilingToFloorOverTime(floorIndex, seconds, gap, SECTOR_FORCE_MOVE);
            },
            [](const ScriptSector& self, const int floorIndex, const float seconds) {
                self.MoveCeilingToFloorOverTime(floorIndex, seconds, 0.0f, SECTOR_FORCE_MOVE);
            }
        ),
        "IsMoving", &ScriptSector::IsMoving,
        "StopMoving", &ScriptSector::StopMoving,

        // ---- Occupancy ----
        "ContainsEntity", &ScriptSector::ContainsEntity,
        "ContainsEntityWithTag", &ScriptSector::ContainsEntityWithTag,
        "GetEntities", [](const ScriptSector& self) { return luau::as_table(self.GetEntities()); },
        "GetEntitiesWithTag", [](const ScriptSector& self, const std::string& tag) {
            return luau::as_table(self.GetEntitiesWithTag(tag));
        },
        "CountEntities", luau::overload(
            &ScriptSector::CountEntities,
            &ScriptSector::CountEntitiesWithTag
        ),
        "IsEmpty", &ScriptSector::IsEmpty,

        // ---- Moving to a set height ----
        "MoveFloorTo", luau::overload(
            &ScriptSector::MoveFloorTo,
            [](const ScriptSector& self, const int floorIndex, const float height, const float speed) {
                self.MoveFloorTo(floorIndex, height, speed, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveCeilingTo", luau::overload(
            &ScriptSector::MoveCeilingTo,
            [](const ScriptSector& self, const int floorIndex, const float height, const float speed) {
                self.MoveCeilingTo(floorIndex, height, speed, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveFloorToOverTime", luau::overload(
            &ScriptSector::MoveFloorToOverTime,
            [](const ScriptSector& self, const int floorIndex, const float height, const float seconds) {
                self.MoveFloorToOverTime(floorIndex, height, seconds, SECTOR_FORCE_MOVE);
            }
        ),
        "MoveCeilingToOverTime", luau::overload(
            &ScriptSector::MoveCeilingToOverTime,
            [](const ScriptSector& self, const int floorIndex, const float height, const float seconds) {
                self.MoveCeilingToOverTime(floorIndex, height, seconds, SECTOR_FORCE_MOVE);
            }
        ),
        "IsFloorMoving", &ScriptSector::IsFloorMoving,
        "IsCeilingMoving", &ScriptSector::IsCeilingMoving,

        // ---- Light ----
        "FadeLight", &ScriptSector::FadeLight,
        "IsLightFading", &ScriptSector::IsLightFading,

        // ---- Shape ----
        "GetCenter", &ScriptSector::GetCenter,
        "GetArea", &ScriptSector::GetArea,
        "GetBounds", &ScriptSector::GetBounds,
        "DistanceToSector", &ScriptSector::DistanceToSector,
        "DistanceToSectorSquared", &ScriptSector::DistanceToSectorSquared,

        "RandomPointInside", luau::overload(
            [](const ScriptSector& self) { return RandomPointInside(self, 1); },
            [](const ScriptSector& self, const int floorIndex) { return RandomPointInside(self, floorIndex); }
        ),

        // Positions are map-space: a Vector2 is (x, z), a Vector3 uses its x and z.
        "GetFloorHeightAt", luau::overload(
            [](const ScriptSector& self, const Vector2& p) { return self.GetFloorHeightAt(p, 1); },
            [](const ScriptSector& self, const Vector2& p, const int i) { return self.GetFloorHeightAt(p, i); },
            [](const ScriptSector& self, const Vector3& p) { return self.GetFloorHeightAt({p.x, p.z}, 1); },
            [](const ScriptSector& self, const Vector3& p, const int i) { return self.GetFloorHeightAt({p.x, p.z}, i); }
        ),
        "GetCeilingHeightAt", luau::overload(
            [](const ScriptSector& self, const Vector2& p) { return self.GetCeilingHeightAt(p, 1); },
            [](const ScriptSector& self, const Vector2& p, const int i) { return self.GetCeilingHeightAt(p, i); },
            [](const ScriptSector& self, const Vector3& p) { return self.GetCeilingHeightAt({p.x, p.z}, 1); },
            [](const ScriptSector& self, const Vector3& p, const int i) { return self.GetCeilingHeightAt({p.x, p.z}, i); }
        )
    );
}