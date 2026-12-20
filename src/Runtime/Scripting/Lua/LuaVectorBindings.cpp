//
// Created by berke on 6/20/2026.
//

#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include <fmt/format.h>

#include <functional>
#include <string_view>
#include <type_traits>

namespace {
    using namespace LuaBindingMetadata;

    void RegisterVectorMetadata() {
        RegisterType(Type("Vector2", "A 2D vector. Callable as Vector2(x, y) or Vector2(). Supports +, -, * and / with another Vector2 (per component) or a number, unary -, == and tostring().", {
            Prop("x", "number"),
            Prop("y", "number"),
            Prop("length", "number", true),
            Prop("lengthSquared", "number", true),
            Prop("normalized", "Vector2", true),
        }));

        RegisterType(Type("Vector3", "A 3D vector. A value, like a number: its x, y and z can't be changed one by one in a local variable (make a new Vector3), but `transform.position.y = 5` works. Callable as Vector3(x, y, z) or Vector3(). Supports +, -, * and / with another Vector3 (per component) or a number, unary -, == and tostring().", {
            Prop("x", "number", true),
            Prop("y", "number", true),
            Prop("z", "number", true),
            Prop("length", "number", true),
            Prop("lengthSquared", "number", true),
            Prop("normalized", "Vector3", true),
        }));

        RegisterType(Type("Vector4", "A 4D vector, commonly used for RGBA colors. Callable as Vector4(x, y, z, w) or Vector4(). Supports +, -, * and / with another Vector4 (per component) or a number, unary -, == and tostring().", {
            Prop("x", "number"),
            Prop("y", "number"),
            Prop("z", "number"),
            Prop("w", "number"),
        }));
    }
}

namespace {
    // ref[component]: owner[key][component]. ref = {owner, key}.
    int VectorRefIndex(lua_State* L) {
        lua_rawgeti(L, 1, 1);
        lua_rawgeti(L, 1, 2);
        lua_gettable(L, -2);
        lua_pushvalue(L, 2);
        lua_gettable(L, -2);
        return 1;
    }

    // ref[component] = value: reads owner[key], changes the component and
    // assigns the vector back through owner's setter.
    int VectorRefNewIndex(lua_State* L) {
        lua_settop(L, 3);
        lua_rawgeti(L, 1, 1); // 4: owner
        lua_rawgeti(L, 1, 2); // 5: key
        lua_pushvalue(L, 5);
        lua_gettable(L, 4);   // 6: vector

        if (const float* old = lua_tovector(L, 6)) {
            const char* component = lua_tostring(L, 2);
            const int axis = component != nullptr && component[0] != '\0' && component[1] == '\0' ? component[0] - 'x' : -1;
            if (axis < 0 || axis > 2) luaL_error(L, "Vector3 has no '%s'", component != nullptr ? component : "?");
            if (!lua_isnumber(L, 3)) luaL_error(L, "Vector3.%s expects a number, got %s", component, luaL_typename(L, 3));
            float v[3] = {old[0], old[1], old[2]};
            v[axis] = static_cast<float>(lua_tonumber(L, 3));
            lua_pushvalue(L, 5);
            lua_pushvector(L, v[0], v[1], v[2]);
            lua_settable(L, 4);
            return 0;
        }
        if (lua_isnil(L, 6)) {
            const char* key = lua_tostring(L, 5);
            luaL_error(L, "attempt to index a nil value (field '%s')", key != nullptr ? key : "?");
        }

        // A Vector2, a Vector4 or a table: changed in place. Only the first
        // two are copies that have to be put back.
        lua_pushvalue(L, 2);
        lua_pushvalue(L, 3);
        lua_settable(L, 6);
        if (!lua_isuserdata(L, 6)) return 0;
        lua_pushvalue(L, 5);
        lua_pushvalue(L, 6);
        lua_settable(L, 4);
        return 0;
    }

    // __vref(owner, key). Upvalue 1: the metatable of a reference.
    int MakeVectorRef(lua_State* L) {
        if (lua_isnoneornil(L, 1)) {
            const char* key = lua_tostring(L, 2);
            luaL_error(L, "attempt to index a nil value (reading field '%s')", key != nullptr ? key : "?");
        }
        lua_createtable(L, 2, 0);
        lua_pushvalue(L, 1);
        lua_rawseti(L, -2, 1);
        lua_pushvalue(L, 2);
        lua_rawseti(L, -2, 2);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_setmetatable(L, -2);
        return 1;
    }

    // Vector3(x, y, z) or Vector3(). With three arguments the VM makes the
    // vector itself and never calls this.
    int MakeVector3(lua_State* L) {
        if (lua_gettop(L) == 0) lua_pushvector(L, 0.0f, 0.0f, 0.0f);
        else lua_pushvector(L, static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                            static_cast<float>(luaL_checknumber(L, 3)));
        return 1;
    }

    // v.x is read by the VM itself; x, y and z only come here as keys made at
    // run time.
    int Vector3Index(lua_State* L) {
        const Vector3 v = luau::stack::get<Vector3>(L, 1);
        const std::string_view key = luau::stack::get<std::string_view>(L, 2);
        if (key.size() == 1 && key[0] >= 'x' && key[0] <= 'z') lua_pushnumber(L, key[0] == 'x' ? v.x : key[0] == 'y' ? v.y : v.z);
        else if (key == "length") lua_pushnumber(L, Vector3Math::Length(v));
        else if (key == "lengthSquared") lua_pushnumber(L, Vector3Math::LengthSquared(v));
        else if (key == "normalized") luau::stack::push(L, Vector3Math::Normalized(v));
        else lua_pushnil(L);
        return 1;
    }

    // v.x = 5 on a variable. (A field's, `transform.position.x = 5`, goes
    // through VectorRefNewIndex.)
    int Vector3NewIndex(lua_State* L) {
        const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
        luaL_error(L, "can't change '%s' of a Vector3 in a variable: a Vector3 is a value, like a number. Make a new one, e.g. v = Vector3(v.x, 5, v.z)", key);
    }

    int Vector3ToString(lua_State* L) {
        const float* v = luaL_checkvector(L, 1);
        luau::stack::push(L, fmt::format("Vector3({}, {}, {})", v[0], v[1], v[2]));
        return 1;
    }

    void RegisterVector3(lua_State* L) {
        lua_pushcfunction(L, MakeVector3, "Vector3");
        lua_setglobal(L, "Vector3");

        lua_pushvector(L, 0.0f, 0.0f, 0.0f);
        lua_createtable(L, 0, 4);
        lua_pushstring(L, "Vector3");
        lua_setfield(L, -2, "__type"); // typeof() and error messages
        lua_pushcfunction(L, Vector3Index, "Vector3");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, Vector3NewIndex, "Vector3");
        lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, Vector3ToString, "Vector3");
        lua_setfield(L, -2, "__tostring");
        lua_setreadonly(L, -1, true);
        lua_setmetatable(L, -2); // of every vector
        lua_pop(L, 1);
    }

    template<typename V, typename F>
    V Componentwise(const V& a, const V& b, F f) {
        if constexpr (std::is_same_v<V, Vector2>) return Vector2(f(a.x, b.x), f(a.y, b.y));
        else return Vector4(f(a.x, b.x), f(a.y, b.y), f(a.z, b.z), f(a.w, b.w));
    }

    template<typename V>
    V Splat(const float s) {
        if constexpr (std::is_same_v<V, Vector2>) return Vector2(s, s);
        else return Vector4(s, s, s, s);
    }

    // The operators Vector2 and Vector4 share.
    template<typename V>
    void RegisterOperators(const luau::usertype<V>& type) {
        type.set(luau::meta_function::addition, [](const V& a, const V& b) { return Componentwise(a, b, std::plus<>{}); });
        type.set(luau::meta_function::subtraction, [](const V& a, const V& b) { return Componentwise(a, b, std::minus<>{}); });
        type.set(luau::meta_function::multiplication, luau::overload(
            [](const V& a, const V& b) { return Componentwise(a, b, std::multiplies<>{}); },
            [](const V& v, const float s) { return Componentwise(v, Splat<V>(s), std::multiplies<>{}); },
            [](const float s, const V& v) { return Componentwise(v, Splat<V>(s), std::multiplies<>{}); }
        ));
        type.set(luau::meta_function::division, luau::overload(
            [](const V& a, const V& b) { return Componentwise(a, b, std::divides<>{}); },
            [](const V& v, const float s) { return Componentwise(v, Splat<V>(s), std::divides<>{}); }
        ));
        type.set(luau::meta_function::unary_minus, [](const V& v) { return Componentwise(v, Splat<V>(-1.0f), std::multiplies<>{}); });
    }
}

void LuaScriptSystem::RegisterVectorBindings(luau::state& lua) {
    RegisterVectorMetadata();
    RegisterVector3(lua.lua_state());

    const auto vector2 = lua.new_usertype<Vector2>(
        "Vector2",
        "x", &Vector2::x,
        "y", &Vector2::y,

        "length", luau::property([](const Vector2& self) { return Vector2Math::Length(self); }),
        "lengthSquared", luau::property([](const Vector2& self) { return Vector2Math::LengthSquared(self); }),
        "normalized", luau::property([](const Vector2& self) { return Vector2Math::Normalized(self); }),

        luau::meta_function::equal_to, [](const Vector2& a, const Vector2& b) { return a.x == b.x && a.y == b.y; },
        luau::meta_function::to_string, [](const Vector2& v) { return fmt::format("Vector2({}, {})", v.x, v.y); }
    );
    RegisterOperators(vector2);
    lua.set_function("Vector2", luau::overload(
        [] { return Vector2(); },
        [](const float x, const float y) { return Vector2(x, y); }
    ));

    const auto vector4 = lua.new_usertype<Vector4>(
        "Vector4",
        "x", &Vector4::x,
        "y", &Vector4::y,
        "z", &Vector4::z,
        "w", &Vector4::w,

        luau::meta_function::equal_to, [](const Vector4& a, const Vector4& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; },
        luau::meta_function::to_string, [](const Vector4& v) { return fmt::format("Vector4({}, {}, {}, {})", v.x, v.y, v.z, v.w); }
    );
    RegisterOperators(vector4);
    lua.set_function("Vector4", luau::overload(
        [] { return Vector4(); },
        [](const float x, const float y, const float z, const float w) { return Vector4(x, y, z, w); }
    ));

    // Target of the vector write-through pass in LuaScriptCompiler: `a.position.y = 5`
    // runs as `__vref(a, "position").y = 5`. Reading the vector, changing it
    // and assigning it back goes through the property's setter, so side
    // effects (dirty flags, sector updates, ...) still happen. Plain tables
    // work too: they hand back the same object.
    lua_State* L = lua.lua_state();
    lua_createtable(L, 0, 2);
    lua_pushcfunction(L, VectorRefIndex, "vector");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, VectorRefNewIndex, "vector");
    lua_setfield(L, -2, "__newindex");
    lua_setreadonly(L, -1, true);
    lua_pushcclosure(L, MakeVectorRef, "vector", 1);
    lua_setglobal(L, LuaScriptCompiler::kVectorRefFunction);
}
