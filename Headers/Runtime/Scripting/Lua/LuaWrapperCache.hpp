#ifndef TILKY_ENGINE_LUAWRAPPERCACHE_HPP
#define TILKY_ENGINE_LUAWRAPPERCACHE_HPP

// One Lua object per handle, so `entity.transform` read twice hands back the
// same object instead of making a new one each time. Making a sol2 usertype
// object cost ~430 ns and 87+ bytes of garbage per read (measured
// 2026-12-06); finding the cached one is a hash lookup. Used for component
// handles, Behaviours from GetScript, and every Entity (see sol_lua_push in
// LuaWrappers.hpp).
//
// A handle is the same handle when its type, level, owner, instance and
// LevelEpoch all match, so a cached object holds exactly what a fresh one
// would. The objects sit in a weak-valued Lua table: one no script keeps is
// collected as before and simply made again next time.

#include <sol/sol.hpp>

#include <cstdint>

#include "Headers/Objects/Types.hpp"

struct Level;

namespace LuaWrapperCache {
    struct Key {
        const void* type = nullptr;
        const Level* level = nullptr;
        std::uint64_t instance = 0;
        ID owner = 0;
        std::uint32_t epoch = 0;

        bool operator==(const Key&) const = default;
    };

    // Pushes a fresh object for `handle`.
    using PushFunction = void (*)(lua_State* state, const void* handle);

    // Pushes the cached object for `key`, or the one `push` makes, now cached.
    void Push(lua_State* state, const Key& key, PushFunction push, const void* handle);

    // Forgets every cached object. Called when a play session starts and
    // before the Lua state goes away.
    void Reset();

    template<typename Handle>
    const void* TypeTag() {
        static const char tag = 0;
        return &tag;
    }

    // `handle` is a Script* handle ({level, ownerID, [instanceID], epoch}).
    template<typename Handle>
    Key KeyOf(const Handle& handle) {
        Key key;
        key.type = TypeTag<Handle>();
        key.level = handle.level;
        key.owner = handle.ownerID;
        key.epoch = handle.epoch;
        if constexpr (requires { handle.instanceID; }) key.instance = static_cast<std::uint64_t>(handle.instanceID);
        return key;
    }

    template<typename Handle>
    sol::object Get(lua_State* state, const Handle& handle) {
        Push(state, KeyOf(handle), [](lua_State* L, const void* h) {
            sol::stack::push(L, *static_cast<const Handle*>(h));
        }, &handle);
        sol::object object(state, -1);
        lua_pop(state, 1);
        return object;
    }
}

#endif
