//
// Created by berke on 6/22/2026.
//

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"

#include <sstream>
#include <string>

#include <spdlog/spdlog.h>

namespace {
    using namespace LuaBindingMetadata;

    void RegisterDebugMetadata() {
        RegisterType(GlobalTable("Debug", "Global logging table. Every function accepts any number of arguments, "
            "space-joined via tostring() (like Lua's print).", {}, {
            Method("Print", {Param("...", "any")}, "", "Shows the message in the in-editor console."),
            Method("LogInfo", {Param("...", "any")}, "", "Writes the message to the engine log."),
            Method("LogError", {Param("...", "any")}, "", "Writes the message to the engine log."),
            Method("LogCritical", {Param("...", "any")}, "", "Writes the message to the engine log."),
            Method("LogWarning", {Param("...", "any")}, "", "Writes the message to the engine log."),
        }));
    }

    luau::table GetOrCreateTable(luau::state& lua, const char* name) {
        const luau::object existing = lua[name];

        if (existing.get_type() == luau::type::table) {
            return existing.as<luau::table>();
        }

        if (existing.get_type() != luau::type::lua_nil) {
            spdlog::warn("Replacing Lua global '{}' because it is not a table", name);
        }

        return lua.create_named_table(name);
    }

    std::string LuaArgsToString(const luau::this_state state, const luau::variadic_args args) {
        const luau::state_view lua(state);
        const luau::protected_function toString = lua["tostring"];
        std::ostringstream out;

        bool first = true;

        for (const luau::object& arg : args) {
            if (!first) out << " ";
            first = false;

            if (!toString.valid()) {
                out << "<unprintable>";
                continue;
            }

            const luau::protected_function_result result = toString(arg);

            if (!result.valid()) {
                out << "<unprintable>";
                continue;
            }

            out << result.get<std::string>();
        }

        return out.str();
    }
}

void LuaScriptSystem::RegisterEditorFunctionBindings(luau::state& lua) {
    RegisterDebugMetadata();

    luau::table debug = GetOrCreateTable(lua, "Debug");

    debug.set_function("Print", [](const luau::this_state state, const luau::variadic_args args) {
        const std::string message = LuaArgsToString(state, args);
        EditorFunctions::Print(message);
    });

    debug.set_function("LogInfo", [](const luau::this_state state, const luau::variadic_args args) {
        spdlog::info("{}", LuaArgsToString(state, args));
    });

    debug.set_function("LogError", [](const luau::this_state state, const luau::variadic_args args) {
        spdlog::error("{}", LuaArgsToString(state, args));
    });

    debug.set_function("LogCritical", [](const luau::this_state state, const luau::variadic_args args) {
        spdlog::critical("{}", LuaArgsToString(state, args));
    });

    debug.set_function("LogWarning", [](const luau::this_state state, const luau::variadic_args args) {
        spdlog::warn("{}", LuaArgsToString(state, args));
    });
}
