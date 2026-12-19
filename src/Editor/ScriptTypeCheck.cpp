#include "Headers/Editor/ScriptTypeCheck.hpp"

#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "Luau/BuiltinDefinitions.h"
#include "Luau/Config.h"
#include "Luau/Error.h"
#include "Luau/FileResolver.h"
#include "Luau/Frontend.h"
#include "Luau/Type.h"

namespace ScriptTypeCheck {
namespace {
    using LuaBindingMetadata::MethodDoc;
    using LuaBindingMetadata::ParamDoc;
    using LuaBindingMetadata::TypeDoc;

    constexpr const char* kModule = "script";

    constexpr const char* kPackage = "@tilky";

    // The documentation's type names as Luau types. What isn't known is any.
    class TypeNames {
    public:
        TypeNames() {
            for (const TypeDoc& type : LuaBindingMetadata::AllTypes())
                if (IsEnum(type)) enums.insert(type.name);
                else if (!type.isGlobalTable) types.insert(type.name);
            types.erase("Behaviour"); // another script, with whatever that one has
        }

        // The monster and pathfinder enums are documented as plain types.
        static bool IsEnum(const TypeDoc& type) {
            return !type.enumValues.empty()
                || (!type.isGlobalTable && type.methods.empty() && !type.properties.empty()
                    && std::ranges::all_of(type.properties, [](const auto& p) { return p.readOnly && p.luaType == "integer"; }));
        }

        [[nodiscard]] std::string Luau(std::string_view name) const {
            while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
            while (!name.empty() && name.back() == ' ') name.remove_suffix(1);

            if (const std::size_t bar = name.find('|'); bar != std::string_view::npos)
                return Luau(name.substr(0, bar)) + " | " + Luau(name.substr(bar + 1));
            if (name.ends_with('?')) return Luau(name.substr(0, name.size() - 1)) + "?";
            if (name.ends_with("[]")) return "{" + Luau(name.substr(0, name.size() - 2)) + "}";

            if (name == "number" || name == "string" || name == "boolean" || name == "nil") return std::string(name);
            if (name == "integer") return "number";
            if (name == "function") return "(...any) -> ...any";
            if (name == "table") return "{[any]: any}";
            if (enums.contains(std::string(name))) return "number";
            if (types.contains(std::string(name))) return std::string(name);
            return "any";
        }

        // "number, number": several values.
        [[nodiscard]] std::string Returned(const std::string_view names) const {
            if (names.empty()) return "()";
            std::string list;
            for (std::size_t begin = 0; begin <= names.size();) {
                const std::size_t end = std::min(names.find(',', begin), names.size());
                list += (list.empty() ? "" : ", ") + Luau(names.substr(begin, end - begin));
                begin = end + 1;
            }
            return "(" + list + ")";
        }

        // "a: number, ...any"
        [[nodiscard]] std::string Parameters(const MethodDoc& method) const {
            std::string list;
            for (const ParamDoc& param : method.params) {
                if (!list.empty()) list += ", ";
                // Extra arguments: bare in a function's type, `...: any` in a method's.
                if (param.name == "...") list += "...any";
                else list += (LuaBindingMetadata::IsLuaKeyword(param.name) ? "_" : param.name) + ": (" + Luau(param.luaType) + ")";
            }
            return list;
        }

        // "@checked ": wrong arguments are reported in scripts without --!strict
        // too. Luau can't do that for functions and tables as arguments.
        static std::string Checked(const MethodDoc& method) {
            const bool simple = std::ranges::none_of(method.params, [](const ParamDoc& param) {
                return param.luaType.starts_with("function") || param.luaType.starts_with("table") || param.luaType.ends_with("[]");
            });
            return simple ? "@checked " : "";
        }

        [[nodiscard]] std::string Function(const MethodDoc& method) const {
            return Checked(method) + "(" + Parameters(method) + ") -> " + Returned(method.returnType);
        }

    private:
        std::unordered_set<std::string> types, enums;
    };

    // Calls and arithmetic, which the documentation only has in words.
    std::string VectorOperators(const std::string& type) {
        const std::string one = "(self: " + type + ", other: " + type + ") -> " + type;
        const std::string either = "(self: " + type + ", other: " + type + " | number) -> " + type;
        return "    __add: " + one + "\n    __sub: " + one + "\n    __mul: " + either + "\n    __div: " + either +
               "\n    __unm: (self: " + type + ") -> " + type + "\n";
    }

    std::string VectorConstructor(const std::string& type) {
        std::string parameters = "x: number?, y: number?";
        if (type != "Vector2") parameters += ", z: number?";
        if (type == "Vector4") parameters += ", w: number?";
        return "declare " + type + ": @checked (" + parameters + ") -> " + type + "\n";
    }

    bool IsVector(const std::string_view name) { return name == "Vector2" || name == "Vector3" || name == "Vector4"; }

    // The type a `public` field has in the script. References can be empty.
    std::string FieldType(const TypeNames& names, const LuaScriptCompiler::DeclarationInfo& field) {
        if (IsVector(field.luaType)) return field.luaType;
        if (!field.luaType.empty()) return names.Luau(field.luaType) + "?";
        if (field.typeName == "number" || field.typeName == "float" || field.typeName == "int" || field.typeName == "enum") return "number";
        if (field.typeName == "bool") return "boolean";
        if (field.typeName == "string") return "string";
        return "any";
    }

    struct OneScript : Luau::FileResolver {
        const std::string& source;
        explicit OneScript(const std::string& source) : source(source) {}
        std::optional<Luau::SourceCode> readSource(const Luau::ModuleName& name) override {
            if (name != kModule) return std::nullopt;
            return Luau::SourceCode{source, Luau::SourceCode::Script};
        }
    };
}

namespace {
// `assumeThere`: what can be nil (entity.rigidbody, ...) counts as there.
std::string Definitions(const bool assumeThere) {
    const TypeNames names;
    std::string types, globals;

    const auto property = [&](const LuaBindingMetadata::PropertyDoc& documented) {
        std::string_view type = documented.luaType;
        if (assumeThere && type.ends_with('?')) type.remove_suffix(1);
        // Wall's "end" is a word of the language: wall["end"]. `read` can't
        // stand before that form.
        if (LuaBindingMetadata::IsLuaKeyword(documented.name)) return "[\"" + documented.name + "\"]: " + names.Luau(type);
        return (documented.readOnly ? "read " : "") + documented.name + ": " + names.Luau(type);
    };

    // Game, with Game.Sky as a table in it.
    const auto table = [&](const auto& self, const TypeDoc& type) -> std::string {
        std::string text = "{\n";
        for (const TypeDoc& inner : LuaBindingMetadata::AllTypes())
            if (inner.isGlobalTable && inner.name.starts_with(type.name + "."))
                text += "    " + inner.name.substr(type.name.size() + 1) + ": " + self(self, inner) + ",\n";
        for (const auto& documented : type.properties)
            if (documented.luaType != type.name + "." + documented.name) text += "    " + property(documented) + ",\n";
        for (const MethodDoc& method : type.methods) text += "    " + method.name + ": " + names.Function(method) + ",\n";
        return text + "}";
    };

    for (const TypeDoc& type : LuaBindingMetadata::AllTypes()) {
        if (TypeNames::IsEnum(type)) {
            globals += "declare " + type.name + ": {\n";
            for (const auto& value : type.enumValues) globals += "    read " + value.name + ": number,\n";
            for (const auto& value : type.properties) globals += "    read " + value.name + ": number,\n";
            globals += "}\n";
        }
        else if (type.isGlobalTable) {
            if (type.name.find('.') == std::string::npos) globals += "declare " + type.name + ": " + table(table, type) + "\n";
        }
        else {
            types += "declare extern type " + type.name + " with\n";
            for (const auto& documented : type.properties) types += "    " + property(documented) + "\n";
            for (const MethodDoc& method : type.methods) {
                const std::string parameters = names.Parameters(method);
                types += "    " + TypeNames::Checked(method) + "function " + method.name + "(self" + (parameters.empty() ? "" : ", " + parameters) + "): " + names.Returned(method.returnType) + "\n";
            }
            if (IsVector(type.name)) {
                types += VectorOperators(type.name);
                globals += VectorConstructor(type.name);
            }
            types += "end\n";
        }
    }

    for (const auto& global : LuaBindingMetadata::AllScriptGlobals())
        globals += "declare " + global.name + ": " + names.Luau(global.luaType) + "\n";
    for (const MethodDoc& function : LuaBindingMetadata::AllScriptFunctions())
        globals += "declare " + function.name + ": " + names.Function(function) + "\n";

    // What LuaScriptCompiler's output calls.
    globals += std::string("declare ") + LuaScriptCompiler::kClassBeginFunction + ": (...any) -> (any, any, any, any, any, any)\n";
    globals += std::string("declare ") + LuaScriptCompiler::kClassEndFunction + ": (any) -> ()\n";
    globals += std::string("declare ") + LuaScriptCompiler::kNewFunction + ": (...any) -> any\n";
    globals += std::string("declare ") + LuaScriptCompiler::kVectorRefFunction + ": (any, any) -> any\n";
    return types + globals;
}

// A script's own names: its public fields, and every class.
std::string ScriptDefinitions(const LuaScriptCompiler::Result& script, const std::vector<std::string>& classNames) {
    const TypeNames names;
    std::string definitions;
    std::unordered_set<std::string> declared;
    for (const auto& field : script.declarations)
        if (declared.insert(field.name).second) definitions += "declare " + field.name + ": " + FieldType(names, field) + "\n";
    for (const std::string& name : classNames)
        if (declared.insert(name).second) definitions += "declare " + name + ": any\n";
    for (const auto& info : script.classes)
        if (declared.insert(info.name).second) definitions += "declare " + info.name + ": any\n";
    return definitions;
}

struct Outcome {
    std::vector<Luau::TypeError> errors;
    std::vector<std::string> messages; // one per error; they need the checker's types, which are gone by now
    bool modeChosen = false;           // the script starts with --!strict, --!nonstrict or --!nocheck
};

// Whether a type is plainly a number, string or boolean.
bool IsPlainValue(Luau::TypeId type) {
    type = Luau::follow(type);
    if (Luau::get<Luau::SingletonType>(type)) return true;
    const auto* primitive = Luau::get<Luau::PrimitiveType>(type);
    return primitive != nullptr && (primitive->type == Luau::PrimitiveType::Number || primitive->type == Luau::PrimitiveType::String
                                    || primitive->type == Luau::PrimitiveType::Boolean);
}

// onlyEngineMembers: unknown members of the script's own tables, whose shape
// the checker guesses, aren't reported.
Outcome Run(const std::string& source, const std::string& definitions, const Luau::Mode mode, const bool onlyEngineMembers) {
    OneScript files(source);
    Luau::NullConfigResolver config;
    config.defaultConfig.mode = mode;
    Luau::FrontendOptions options;
    options.moduleTimeLimitSec = 2.0;

    Luau::Frontend frontend(Luau::SolverMode::New, &files, &config, options);
    Luau::unfreeze(frontend.globals.globalTypes);
    Luau::registerBuiltinGlobals(frontend, frontend.globals);
    const Luau::LoadDefinitionFileResult loaded =
        frontend.loadDefinitionFile(frontend.globals, frontend.globals.globalScope, definitions, kPackage, false);

    // The engine's math.atan also takes (y, x), see luau::state::open_libraries.
    if (auto* math = Luau::getMutable<Luau::TableType>(Luau::follow(Luau::getGlobalBinding(frontend.globals, "math")))) {
        const Luau::TypeId number = frontend.builtinTypes->numberType;
        const Luau::TypeId optional = frontend.builtinTypes->optionalNumberType;
        math->props["atan"] = Luau::makeProperty(
            Luau::makeFunction(frontend.globals.globalTypes, std::nullopt, {number, optional}, {number}));
    }

    // Messages then say 'Game', not everything that is in it.
    if (loaded.success)
        for (const TypeDoc& type : LuaBindingMetadata::AllTypes())
            if (type.isGlobalTable && type.name.find('.') == std::string::npos)
                if (auto* table = Luau::getMutable<Luau::TableType>(Luau::follow(Luau::getGlobalBinding(frontend.globals, type.name))))
                    table->name = type.name;
    Luau::freeze(frontend.globals.globalTypes);

    Outcome outcome;
    if (!loaded.success) {
        static std::atomic<bool> told = false;
        if (told.exchange(true)) return outcome;
        for (const Luau::ParseError& error : loaded.parseResult.errors)
            spdlog::error("Script type definitions, line {}: {}", error.getLocation().begin.line + 1, error.getMessage());
        if (loaded.module)
            for (const Luau::TypeError& error : loaded.module->errors)
                spdlog::error("Script type definitions, line {}: {}", error.location.begin.line + 1, Luau::toString(error));
        return outcome;
    }

    const Luau::CheckResult result = frontend.check(kModule);
    if (const Luau::SourceModule* module = frontend.getSourceModule(kModule)) outcome.modeChosen = Luau::parseMode(module->hotcomments).has_value();
    if (!result.timeoutHits.empty()) return outcome;

    for (const Luau::TypeError& error : result.errors) {
        if (const auto* unknown = Luau::get<Luau::UnknownProperty>(error); unknown != nullptr && onlyEngineMembers) {
            const Luau::TypeId owner = Luau::follow(unknown->table);
            const auto* table = Luau::get<Luau::TableType>(owner);
            if (!Luau::get<Luau::ExternType>(owner) && (table == nullptr || table->definitionModuleName != kPackage)) continue;
        }
        // About the checker, not the script.
        if (Luau::get<Luau::InternalError>(error) || Luau::get<Luau::CodeTooComplex>(error) || Luau::get<Luau::UnificationTooComplex>(error)
            || Luau::get<Luau::NormalizationTooComplex>(error) || Luau::get<Luau::ConstraintSolvingIncompleteError>(error)) continue;

        // Without types in the script, what the checker thinks a variable holds
        // is often only part of the truth.
        if (const auto* argument = Luau::get<Luau::CheckedFunctionCallError>(error); argument != nullptr && !IsPlainValue(argument->passed)) continue;

        outcome.errors.push_back(error);
        outcome.messages.push_back(Luau::toString(error));
    }
    return outcome;
}
}

std::string EngineDefinitions() { return Definitions(false); }

std::vector<Problem> Check(const LuaScriptCompiler::Result& script, const std::vector<std::string>& classNames) {
    static const std::string engine = Definitions(false);
    static const std::string engineAssumed = Definitions(true);

    std::vector<Problem> problems;
    const auto add = [&](const Outcome& outcome, const std::size_t i) {
        problems.push_back({static_cast<int>(outcome.errors[i].location.begin.line) + 1, outcome.messages[i]});
    };

    try {
        const std::string own = ScriptDefinitions(script, classNames);

        const Outcome asked = Run(script.luaSource, engine + own, Luau::Mode::Nonstrict, false);
        for (std::size_t i = 0; i < asked.errors.size(); ++i) add(asked, i);

        // Nonstrict says nothing about a misspelled engine member. Strict does,
        // with much that is fine in a script without types: take only the
        // findings that are mistakes in any script.
        if (!asked.modeChosen) {
            const Outcome strict = Run(script.luaSource, engineAssumed + own, Luau::Mode::Strict, true);
            for (std::size_t i = 0; i < strict.errors.size(); ++i)
                if (Luau::get<Luau::UnknownProperty>(strict.errors[i]) || Luau::get<Luau::PropertyAccessViolation>(strict.errors[i]))
                    add(strict, i);
        }
    }
    catch (const std::exception& e) {
        spdlog::warn("The script type checker gave up: {}", e.what());
        return {};
    }

    std::ranges::stable_sort(problems, {}, &Problem::line);
    const auto repeated = std::ranges::unique(problems, [](const Problem& a, const Problem& b) { return a.line == b.line && a.message == b.message; });
    problems.erase(repeated.begin(), repeated.end());
    return problems;
}
}
