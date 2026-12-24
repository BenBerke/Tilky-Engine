//
// Created by berke on 10/6/2026.
//

#ifndef TILKY_ENGINE_LUARAYHIT_HPP
#define TILKY_ENGINE_LUARAYHIT_HPP

#include <optional>
#include <string>
#include <vector>

#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/Level.hpp"
#include "Headers/Objects/RayHit.hpp"

namespace LuaRayHit {
    // The table Game.Raycast and Camera:Raycast return: type/typeID/position/
    // distance/entityID/wallID/sectorID/linedefID and entity/wall/sector, or nil
    // on a miss.
    // Defined in LuaGameBindings.cpp.
    luau::object ToLua(luau::state_view lua, Level& level, const std::optional<RayHit>& hit);

    // A RayType value passed from Lua (nil = General); raises a Lua error
    // naming `function` on anything else. Defined in LuaGameBindings.cpp.
    RayType ToRayType(const luau::optional<int>& value, const char* function);

    // A list of tag names from Lua, or nil.
    using TagNames = luau::optional<std::vector<std::string>>;

    // The two tag lists of a ray. Nil and an empty list filter nothing; a
    // tag the project doesn't have is one no entity has. Defined in
    // LuaGameBindings.cpp.
    RayTagFilter ToTagFilter(const TagNames& required, const TagNames& ignored);
}

#endif //TILKY_ENGINE_LUARAYHIT_HPP
