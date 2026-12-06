#include "Headers/Runtime/Scripting/Lua/LuaWrapperCache.hpp"

#include "Headers/Objects/LuaWrappers.hpp"

#include <functional>
#include <unordered_map>

namespace {
    struct KeyHash {
        std::size_t operator()(const LuaWrapperCache::Key& key) const noexcept {
            std::size_t hash = std::hash<const void*>{}(key.type);
            const auto mix = [&hash](const std::size_t value) { hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2); };
            mix(std::hash<const void*>{}(key.level));
            mix(std::hash<std::uint64_t>{}(key.instance));
            mix(std::hash<std::uint32_t>{}(key.owner));
            mix(std::hash<std::uint32_t>{}(key.epoch));
            return hash;
        }
    };

    // Key -> slot in the weak table. A slot whose object was collected reads
    // nil and is filled again on the next Push.
    std::unordered_map<LuaWrapperCache::Key, int, KeyHash> slots;

    // The weak-valued table, a registry reference into `owner`'s state.
    lua_State* owner = nullptr;
    int tableRef = LUA_NOREF;
    int nextSlot = 0;

    void PushTable(lua_State* L) {
        lua_State* main = sol::main_thread(L, L);
        if (main != owner || tableRef == LUA_NOREF) {
            // A Lua state we haven't seen: nothing cached belongs to it.
            slots.clear();
            nextSlot = 0;
            owner = main;
            lua_createtable(L, 64, 0);
            lua_createtable(L, 0, 1);
            lua_pushliteral(L, "v");
            lua_setfield(L, -2, "__mode");
            lua_setmetatable(L, -2);
            lua_pushvalue(L, -1);
            tableRef = luaL_ref(L, LUA_REGISTRYINDEX);
            return;
        }
        lua_rawgeti(L, LUA_REGISTRYINDEX, tableRef);
    }
}

void LuaWrapperCache::Push(lua_State* L, const Key& key, const PushFunction push, const void* handle) {
    PushTable(L);
    const int table = lua_gettop(L);
    const auto [it, inserted] = slots.try_emplace(key, 0);
    if (!inserted) {
        if (lua_rawgeti(L, table, it->second) != LUA_TNIL) {
            lua_remove(L, table);
            return;
        }
        lua_pop(L, 1);
    }
    else it->second = ++nextSlot;

    // `it` stays valid: `push` makes a Lua object and never touches `slots`.
    const int slot = it->second;
    push(L, handle);
    lua_pushvalue(L, -1);
    lua_rawseti(L, table, slot);
    lua_remove(L, table);
}

void LuaWrapperCache::Reset() {
    // The registry reference dies with its state; Reset runs before the state
    // is replaced, and a new state is noticed by PushTable anyway.
    if (owner != nullptr && tableRef != LUA_NOREF) luaL_unref(owner, LUA_REGISTRYINDEX, tableRef);
    slots.clear();
    owner = nullptr;
    tableRef = LUA_NOREF;
    nextSlot = 0;
}

// Every Entity handed to Lua - Game.GetEntity, FindEntitiesWithTag, ray hits,
// the `entity` global... - is the cached one. sol2's own value push makes it
// the first time.
int sol_lua_push(sol::types<ScriptEntity>, lua_State* L, const ScriptEntity& entity) {
    LuaWrapperCache::Push(L, LuaWrapperCache::KeyOf(entity), [](lua_State* state, const void* handle) {
        sol::stack::unqualified_pusher<sol::detail::as_value_tag<ScriptEntity>>::push(state, *static_cast<const ScriptEntity*>(handle));
    }, &entity);
    return 1;
}
