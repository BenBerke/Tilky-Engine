//
// Created by berke on 6/20/2026.
//

#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "sol/sol.hpp"

#include <fmt/format.h>

#include <iterator>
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

        RegisterType(Type("Vector3", "A 3D vector. Callable as Vector3(x, y, z) or Vector3(). Supports +, -, * and / with another Vector3 (per component) or a number, unary -, == and tostring().", {
            Prop("x", "number"),
            Prop("y", "number"),
            Prop("z", "number"),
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
    // owner[key] = vector, run under lua_pcall so a setter's error can be
    // rethrown at the script's line.
    int VectorRefAssign(lua_State* L) {
        lua_settable(L, 1);
        return 0;
    }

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
        lua_rawgeti(L, 1, 1); // 4: owner
        lua_rawgeti(L, 1, 2); // 5: key
        lua_pushvalue(L, 5);
        lua_gettable(L, 4);   // 6: vector
        if (lua_isnil(L, 6)) {
            const char* key = lua_tostring(L, 5);
            return luaL_error(L, "attempt to index a nil value (field '%s')", key != nullptr ? key : "?");
        }
        lua_pushvalue(L, 2);
        lua_pushvalue(L, 3);
        lua_settable(L, 6);

        lua_pushcfunction(L, VectorRefAssign);
        lua_pushvalue(L, 4);
        lua_pushvalue(L, 5);
        lua_pushvalue(L, 6);
        if (lua_pcall(L, 3, 0, 0) != LUA_OK) {
            // At the script's line (e.g. a read-only property).
            luaL_tolstring(L, -1, nullptr);
            luaL_where(L, 1);
            lua_insert(L, -2);
            lua_concat(L, 2);
            return lua_error(L);
        }
        return 0;
    }
}

// Fast paths for Vector2/3/4 (measured 2026-12-06): sol2's overload
// dispatch made `Vector3(1, 2, 3)` ~300 ns and `a + b` ~250 ns, of which
// making the result is ~85; its __gc finaliser made every vector ~3x as
// costly to collect, though a vector has nothing to clean up. These C
// functions replace the constructor and the arithmetic metamethods on the
// metatables sol2 made, keeping their results and their layout.
namespace {
    template<typename V> struct VectorTraits;
    template<> struct VectorTraits<Vector2> {
        static constexpr float Vector2::* members[] = {&Vector2::x, &Vector2::y};
        static constexpr const char* name = "Vector2";
    };
    template<> struct VectorTraits<Vector3> {
        static constexpr float Vector3::* members[] = {&Vector3::x, &Vector3::y, &Vector3::z};
        static constexpr const char* name = "Vector3";
    };
    template<> struct VectorTraits<Vector4> {
        static constexpr float Vector4::* members[] = {&Vector4::x, &Vector4::y, &Vector4::z, &Vector4::w};
        static constexpr const char* name = "Vector4";
    };

    constexpr int kVectorMetatableCount = 4;

    // The metatables sol2 gives a V (value, pointer, unique, container),
    // pushed in this order. Absent ones push nil.
    template<typename V>
    void PushVectorMetatables(lua_State* L) {
        luaL_getmetatable(L, sol::usertype_traits<V>::metatable().c_str());
        luaL_getmetatable(L, sol::usertype_traits<V*>::metatable().c_str());
        luaL_getmetatable(L, sol::usertype_traits<sol::d::u<V>>::metatable().c_str());
        luaL_getmetatable(L, sol::usertype_traits<sol::as_container_t<V>>::metatable().c_str());
    }

    // The V at `index`, or nullptr. Matches the closure's upvalues (the
    // metatables above) first; anything else gets sol2's own check, so this
    // accepts exactly what the old sol2 functions did.
    template<typename V>
    const V* ToVector(lua_State* L, const int index) {
        if (lua_type(L, index) != LUA_TUSERDATA) return nullptr;
        bool known = false;
        if (lua_getmetatable(L, index)) {
            for (int i = 1; i <= kVectorMetatableCount && !known; ++i)
                known = lua_rawequal(L, -1, lua_upvalueindex(i)) != 0;
            lua_pop(L, 1);
        }
        if (!known && !sol::stack::check<V>(L, index, sol::no_panic)) return nullptr;
        return sol::stack::get<V*>(L, index);
    }

    bool ToFloat(lua_State* L, const int index, float& out) {
        if (lua_type(L, index) != LUA_TNUMBER) return false;
        out = static_cast<float>(lua_tonumber(L, index));
        return true;
    }

    int NoMatchingCall(lua_State* L) {
        return luaL_error(L, "sol: no matching function call takes this number of arguments and the specified types");
    }

    template<typename V, typename F>
    V Componentwise(const V& a, const V& b, F f) {
        V result;
        for (const auto member : VectorTraits<V>::members) result.*member = f(a.*member, b.*member);
        return result;
    }

    template<typename V, typename F>
    V Componentwise(const V& a, F f) {
        V result;
        for (const auto member : VectorTraits<V>::members) result.*member = f(a.*member);
        return result;
    }

    template<typename V>
    int PushVector(lua_State* L, const V& value) {
        sol::stack::push(L, value);
        return 1;
    }

    // Vector2(), Vector3(x, y, z)...: arg 1 is the Vector table itself.
    template<typename V>
    int VectorConstruct(lua_State* L) {
        const int count = lua_gettop(L) - 1;
        if (count == 0) return PushVector(L, V());
        if (count != static_cast<int>(std::size(VectorTraits<V>::members))) return NoMatchingCall(L);
        V result;
        int index = 2;
        for (const auto member : VectorTraits<V>::members)
            if (!ToFloat(L, index++, result.*member)) return NoMatchingCall(L);
        return PushVector(L, result);
    }

    template<typename V>
    int VectorAdd(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        const V* b = ToVector<V>(L, 2);
        if (a == nullptr || b == nullptr) return NoMatchingCall(L);
        return PushVector(L, Componentwise(*a, *b, [](const float x, const float y) { return x + y; }));
    }

    template<typename V>
    int VectorSubtract(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        const V* b = ToVector<V>(L, 2);
        if (a == nullptr || b == nullptr) return NoMatchingCall(L);
        return PushVector(L, Componentwise(*a, *b, [](const float x, const float y) { return x - y; }));
    }

    // V * V (per component), V * number, number * V.
    template<typename V>
    int VectorMultiply(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        const V* b = ToVector<V>(L, 2);
        if (a != nullptr && b != nullptr) return PushVector(L, Componentwise(*a, *b, [](const float x, const float y) { return x * y; }));
        float s = 0.0f;
        if (a != nullptr && ToFloat(L, 2, s)) return PushVector(L, Componentwise(*a, [s](const float x) { return x * s; }));
        if (b != nullptr && ToFloat(L, 1, s)) return PushVector(L, Componentwise(*b, [s](const float x) { return x * s; }));
        return NoMatchingCall(L);
    }

    // V / V (per component), V / number.
    template<typename V>
    int VectorDivide(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        if (a == nullptr) return NoMatchingCall(L);
        if (const V* b = ToVector<V>(L, 2); b != nullptr)
            return PushVector(L, Componentwise(*a, *b, [](const float x, const float y) { return x / y; }));
        float s = 0.0f;
        if (ToFloat(L, 2, s)) return PushVector(L, Componentwise(*a, [s](const float x) { return x / s; }));
        return NoMatchingCall(L);
    }

    template<typename V>
    int VectorNegate(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        if (a == nullptr) return NoMatchingCall(L);
        return PushVector(L, Componentwise(*a, [](const float x) { return -x; }));
    }

    // Lua only asks when both sides are full userdata: anything but two V is unequal.
    template<typename V>
    int VectorEqual(lua_State* L) {
        const V* a = ToVector<V>(L, 1);
        const V* b = ToVector<V>(L, 2);
        bool equal = a != nullptr && b != nullptr;
        if (equal)
            for (const auto member : VectorTraits<V>::members) equal = equal && (*a).*member == (*b).*member;
        lua_pushboolean(L, equal);
        return 1;
    }

    // Sets key = closure(fn, the V metatables as upvalues) on the table at `table`.
    template<typename V>
    void SetVectorFunction(lua_State* L, const int table, const char* key, const lua_CFunction function) {
        lua_pushstring(L, key);
        PushVectorMetatables<V>(L);
        lua_pushcclosure(L, function, kVectorMetatableCount);
        lua_rawset(L, table);
    }

    template<typename V>
    void InstallVectorFastPaths(lua_State* L) {
        static_assert(std::is_trivially_destructible_v<V>, "dropping __gc is only safe for trivially destructible vectors");
        const int top = lua_gettop(L);

        PushVectorMetatables<V>(L);
        for (int i = 0; i < kVectorMetatableCount; ++i) {
            const int table = top + 1 + i;
            if (lua_type(L, table) != LUA_TTABLE) continue;
            // Value vectors (the first metatable) own nothing to destroy.
            if (i == 0) {
                lua_pushliteral(L, "__gc");
                lua_pushnil(L);
                lua_rawset(L, table);
            }
            // The container metatable is sol2's, not a vector's.
            if (i == 3) continue;
            SetVectorFunction<V>(L, table, "__add", VectorAdd<V>);
            SetVectorFunction<V>(L, table, "__sub", VectorSubtract<V>);
            SetVectorFunction<V>(L, table, "__mul", VectorMultiply<V>);
            SetVectorFunction<V>(L, table, "__div", VectorDivide<V>);
            SetVectorFunction<V>(L, table, "__unm", VectorNegate<V>);
            SetVectorFunction<V>(L, table, "__eq", VectorEqual<V>);
        }
        lua_settop(L, top);

        // The constructor: __call on the global Vector table's metatable,
        // replaced only where sol2 put one.
        lua_getglobal(L, VectorTraits<V>::name);
        if (lua_getmetatable(L, -1)) {
            const int meta = lua_gettop(L);
            lua_pushliteral(L, "__call");
            lua_rawget(L, meta);
            const bool hasCall = !lua_isnil(L, -1);
            lua_pop(L, 1);
            if (hasCall) SetVectorFunction<V>(L, meta, "__call", VectorConstruct<V>);
        }
        lua_settop(L, top);
    }
}

void LuaScriptSystem::RegisterVectorBindings(sol::state& lua) {
    RegisterVectorMetadata();

    lua.new_usertype<Vector2>(
        "Vector2",
        sol::call_constructor,
        sol::constructors<
            Vector2(),
            Vector2(float, float)
        >(),
        "x", &Vector2::x,
        "y", &Vector2::y,

        "length", sol::property([](const Vector2& self) {
            return Vector2Math::Length(self);
        }),
        "lengthSquared", sol::property([](const Vector2& self) {
            return Vector2Math::LengthSquared(self);
        }),
        "normalized", sol::property([](const Vector2& self) {
            return Vector2Math::Normalized(self);
        }),

        sol::meta_function::addition, [](const Vector2& a, const Vector2& b) { return Vector2(a.x + b.x, a.y + b.y); },
        sol::meta_function::subtraction, [](const Vector2& a, const Vector2& b) { return Vector2(a.x - b.x, a.y - b.y); },
        sol::meta_function::multiplication, sol::overload(
            [](const Vector2& a, const Vector2& b) { return Vector2(a.x * b.x, a.y * b.y); },
            [](const Vector2& v, const float s) { return Vector2(v.x * s, v.y * s); },
            [](const float s, const Vector2& v) { return Vector2(v.x * s, v.y * s); }
        ),
        sol::meta_function::division, sol::overload(
            [](const Vector2& a, const Vector2& b) { return Vector2(a.x / b.x, a.y / b.y); },
            [](const Vector2& v, const float s) { return Vector2(v.x / s, v.y / s); }
        ),
        sol::meta_function::unary_minus, [](const Vector2& v) { return Vector2(-v.x, -v.y); },
        sol::meta_function::equal_to, [](const Vector2& a, const Vector2& b) { return a.x == b.x && a.y == b.y; },
        sol::meta_function::to_string, [](const Vector2& v) { return fmt::format("Vector2({}, {})", v.x, v.y); }
    );

    lua.new_usertype<Vector3>(
        "Vector3",
        sol::call_constructor,
        sol::constructors<
            Vector3(),
            Vector3(float, float, float)
        >(),
        "x", &Vector3::x,
        "y", &Vector3::y,
        "z", &Vector3::z,

        "length", sol::property([](const Vector3& self) {
            return Vector3Math::Length(self);
        }),
        "lengthSquared", sol::property([](const Vector3& self) {
            return Vector3Math::LengthSquared(self);
        }),
        "normalized", sol::property([](const Vector3& self) {
            return Vector3Math::Normalized(self);
        }),

        sol::meta_function::addition, [](const Vector3& a, const Vector3& b) { return Vector3(a.x + b.x, a.y + b.y, a.z + b.z); },
        sol::meta_function::subtraction, [](const Vector3& a, const Vector3& b) { return Vector3(a.x - b.x, a.y - b.y, a.z - b.z); },
        sol::meta_function::multiplication, sol::overload(
            [](const Vector3& a, const Vector3& b) { return Vector3(a.x * b.x, a.y * b.y, a.z * b.z); },
            [](const Vector3& v, const float s) { return Vector3(v.x * s, v.y * s, v.z * s); },
            [](const float s, const Vector3& v) { return Vector3(v.x * s, v.y * s, v.z * s); }
        ),
        sol::meta_function::division, sol::overload(
            [](const Vector3& a, const Vector3& b) { return Vector3(a.x / b.x, a.y / b.y, a.z / b.z); },
            [](const Vector3& v, const float s) { return Vector3(v.x / s, v.y / s, v.z / s); }
        ),
        sol::meta_function::unary_minus, [](const Vector3& v) { return Vector3(-v.x, -v.y, -v.z); },
        sol::meta_function::equal_to, [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; },
        sol::meta_function::to_string, [](const Vector3& v) { return fmt::format("Vector3({}, {}, {})", v.x, v.y, v.z); }
    );

    lua.new_usertype<Vector4>(
        "Vector4",
        sol::call_constructor,
        sol::constructors<
            Vector4(),
            Vector4(float, float, float, float)
        >(),
        "x", &Vector4::x,
        "y", &Vector4::y,
        "z", &Vector4::z,
        "w", &Vector4::w,

        sol::meta_function::addition, [](const Vector4& a, const Vector4& b) { return Vector4(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w); },
        sol::meta_function::subtraction, [](const Vector4& a, const Vector4& b) { return Vector4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w); },
        sol::meta_function::multiplication, sol::overload(
            [](const Vector4& a, const Vector4& b) { return Vector4(a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w); },
            [](const Vector4& v, const float s) { return Vector4(v.x * s, v.y * s, v.z * s, v.w * s); },
            [](const float s, const Vector4& v) { return Vector4(v.x * s, v.y * s, v.z * s, v.w * s); }
        ),
        sol::meta_function::division, sol::overload(
            [](const Vector4& a, const Vector4& b) { return Vector4(a.x / b.x, a.y / b.y, a.z / b.z, a.w / b.w); },
            [](const Vector4& v, const float s) { return Vector4(v.x / s, v.y / s, v.z / s, v.w / s); }
        ),
        sol::meta_function::unary_minus, [](const Vector4& v) { return Vector4(-v.x, -v.y, -v.z, -v.w); },
        sol::meta_function::equal_to, [](const Vector4& a, const Vector4& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; },
        sol::meta_function::to_string, [](const Vector4& v) { return fmt::format("Vector4({}, {}, {}, {})", v.x, v.y, v.z, v.w); }
    );

    InstallVectorFastPaths<Vector2>(lua.lua_state());
    InstallVectorFastPaths<Vector3>(lua.lua_state());
    InstallVectorFastPaths<Vector4>(lua.lua_state());

    // Target of the vector write-through pass in LuaScriptCompiler: `a.position.y = 5`
    // runs as `__vref(a, "position").y = 5`. Reading the vector, changing it
    // and assigning it back goes through the property's setter, so side
    // effects (dirty flags, sector updates, ...) still happen. Plain tables
    // work too: they hand back the same vector object.
    //
    // The reference's metamethods are C (VectorRefIndex/VectorRefNewIndex),
    // and __vref hands out one reference per (owner, key) instead of a new
    // table each time: a reference only ever holds that pair, so sharing it
    // is safe even when the right-hand side runs another write to the same
    // field. Cached weakly by owner, so dropped owners are still collected.
    lua_State* L = lua.lua_state();
    lua_createtable(L, 0, 2);
    lua_pushcfunction(L, VectorRefIndex);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, VectorRefNewIndex);
    lua_setfield(L, -2, "__newindex");
    const sol::table refMeta(L, -1);
    lua_pop(L, 1);

    const sol::protected_function makeVref = lua.safe_script(R"lua(
        return function(refMeta)
            local error, setmetatable = error, setmetatable
            local refs = setmetatable({}, {__mode = "k"})

            return function(owner, key)
                if owner == nil then
                    error("attempt to index a nil value (reading field '" .. key .. "')", 2)
                end
                local byKey = refs[owner]
                if byKey == nil then
                    byKey = {}
                    refs[owner] = byKey
                end
                local ref = byKey[key]
                if ref == nil then
                    ref = setmetatable({owner, key}, refMeta)
                    byKey[key] = ref
                end
                return ref
            end
        end
    )lua", "=(vector reference)");
    lua[LuaScriptCompiler::kVectorRefFunction] = makeVref(refMeta).get<sol::function>();
}