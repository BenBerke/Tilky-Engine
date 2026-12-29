#include "Headers/Editor/VS/VSBlocks.hpp"
#include "Headers/Editor/VS/VSMerge.hpp"
#include "Headers/Editor/VS/VSPriority.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"

namespace VS {
namespace {
    using LuaBindingMetadata::CallbackDoc;
    using LuaBindingMetadata::MethodDoc;
    using LuaBindingMetadata::ParamDoc;
    using LuaBindingMetadata::PropertyDoc;
    using LuaBindingMetadata::TypeDoc;

    // --- The language's own blocks ---
    //
    // Text: "editor.vs.block.<key>" in en.json.

    SlotDef Value(std::string name, std::string type, Input defaultInput = {}) {
        return {.name = std::move(name), .type = std::move(type), .defaultInput = std::move(defaultInput)};
    }

    // Starts on the first choice.
    SlotDef Dropdown(std::string name, std::vector<ChoiceDef> choices) {
        SlotDef slot{.name = std::move(name), .kind = SlotKind::Choice, .defaultInput = Choice{choices.front().key}};
        slot.choices = std::move(choices);
        return slot;
    }

    constexpr const char* ANY_LIST = "any[]";
    constexpr const char* ANY_DICTIONARY = "Dictionary<any, any>";

    std::vector<BlockDef> LanguageBlocks() {
        const auto Statement = [](std::string key, std::string category, std::string code, std::vector<SlotDef> slots) {
            return BlockDef{.key = std::move(key), .category = std::move(category), .code = std::move(code), .slots = std::move(slots)};
        };
        const auto Expression = [](std::string key, std::string category, std::string type, std::string code, std::vector<SlotDef> slots) {
            return BlockDef{.key = std::move(key), .category = std::move(category), .kind = BlockKind::Expression,
                            .code = std::move(code), .type = std::move(type), .slots = std::move(slots)};
        };

        return {
            // Flow
            {.key = "flow.if", .category = "flow", .slots = {Value("condition", "boolean")},
             .bodies = {{.open = "if %0 then"}, {.open = "else", .skipIfEmpty = true}}, .close = "end"},
            {.key = "flow.while", .category = "flow", .slots = {Value("condition", "boolean")},
             .bodies = {{.open = "while %0 do", .isLoop = true}}, .close = "end"},
            {.key = "flow.for", .category = "flow", .slots = {Value("from", "number", 1.0), Value("to", "number", 10.0)},
             .values = {{"index", "number"}}, .bodies = {{.open = "for %v = %0, %1 do", .isLoop = true}}, .close = "end"},
            {.key = "flow.for_each", .category = "flow", .slots = {Value("list", "table")},
             .values = {{"item", "$value0"}}, .bodies = {{.open = "for _, %v in %0 do", .isLoop = true}}, .close = "end"},
            {.key = "flow.for_each_pair", .category = "flow", .slots = {Value("dictionary", ANY_DICTIONARY)},
             .values = {{"key", "$key0"}, {"value", "$value0"}}, .bodies = {{.open = "for %v in %0 do", .isLoop = true}}, .close = "end"},
            {.key = "flow.after", .category = "flow", .slots = {Value("seconds", "number", 1.0)},
             .bodies = {{.open = "Invoke(function()", .isFunction = true}}, .close = "end, %0)"},
            // Luau wants these last in their block. In one of their own they always are.
            {.key = "flow.break", .category = "flow", .code = "do break end", .needsLoop = true},
            {.key = "flow.continue", .category = "flow", .code = "do continue end", .needsLoop = true},
            {.key = "flow.stop", .category = "flow", .code = "do return end"},
            {.key = "flow.comment", .category = "flow", .code = "-- %0", .slots = {Value("text", "string", std::string())}},

            // The script's own functions, and other scripts
            {.key = "function.define", .category = "function", .kind = BlockKind::Hat, .code = "public function %0(%v)",
             .slots = {{.name = "name", .kind = SlotKind::Name, .defaultInput = std::string("MyFunction")}}, .close = "end"},
            {.key = "function.return", .category = "function", .code = "do return %0 end", .slots = {Value("value", "any", 0.0)}},
            // Its other slots are the function's parameters, see SlotOf.
            {.key = "function.call", .category = "function", .kind = BlockKind::Expression, .code = "%0(%@)", .type = "any",
             .slots = {{.name = "name", .kind = SlotKind::Name, .defaultInput = std::string("MyFunction")}}, .firstArgument = 1, .isCall = true},
            {.key = "script.call", .category = "function", .kind = BlockKind::Expression, .code = "%1:%0(%@)", .type = "any",
             .slots = {{.name = "name", .kind = SlotKind::Name, .defaultInput = std::string("MyFunction")}, Value("script", "Behaviour"),
                       {.name = "...", .optional = true, .variadic = true}}, .firstArgument = 2, .isCall = true},
            {.key = "script.get", .category = "function", .kind = BlockKind::Expression, .code = "%1.%0", .type = "any",
             .slots = {{.name = "variable", .kind = SlotKind::Name, .defaultInput = std::string("health")}, Value("script", "Behaviour")}},
            {.key = "script.set", .category = "function", .code = "%1.%0 = %2",
             .slots = {{.name = "variable", .kind = SlotKind::Name, .defaultInput = std::string("health")}, Value("script", "Behaviour"), Value("value", "any", 0.0)}},

            // Variables
            {.key = "variable.set", .category = "variable", .code = "%0 = %1",
             .slots = {{.name = "variable", .kind = SlotKind::Variable}, {.name = "value", .sameTypeAs = 0}}},
            {.key = "variable.change", .category = "variable", .code = "%0 = %0 + %1",
             .slots = {{.name = "variable", .type = "number", .kind = SlotKind::Variable}, Value("amount", "number", 1.0)}},

            // Maths. Everything with an operator is in brackets, so what it is plugged into can't pull it apart.
            Expression("math.arithmetic", "math", "number", "(%0 %1 %2)",
                {Value("left", "number", 0.0),
                 Dropdown("operator", {{"add", "+", "+"}, {"subtract", "-", "-"}, {"multiply", "*", "*"}, {"divide", "/", "/"},
                                       {"modulo", "%", "%%"}, {"power", "^", "^"}}),
                 Value("right", "number", 0.0)}),

            // Logic
            Expression("logic.operation", "logic", "boolean", "%1",
                {Value("left", "any", 0.0),
                 Dropdown("operator", {
                     {"less", "<", "(%0 < %2)", "number"},
                     {"less_equal", "<=", "(%0 <= %2)", "number"},
                     {"greater", ">", "(%0 > %2)", "number"},
                     {"greater_equal", ">=", "(%0 >= %2)", "number"},
                     {"equal", "==", "(%0 == %2)", "any"},
                     {"not_equal", "!=", "(%0 ~= %2)", "any"},
                     {"and", "AND", "(%0 and %2)", "boolean"},
                     {"or", "OR", "(%0 or %2)", "boolean"},
                     {"xor", "XOR", "((not %0) ~= (not %2))", "boolean"},
                     {"nand", "NAND", "(not (%0 and %2))", "boolean"},
                     {"nor", "NOR", "(not (%0 or %2))", "boolean"},
                     {"xnor", "XNOR", "((not %0) == (not %2))", "boolean"},
                 }),
                 Value("right", "any", 0.0)}),
            Expression("logic.not", "logic", "boolean", "(not %0)", {Value("value", "boolean")}),
            Expression("logic.exists", "logic", "boolean", "(%0 ~= nil)", {Value("value", "any")}),
            Expression("logic.select", "logic", "any", "(if %0 then %1 else %2)",
                {Value("condition", "boolean"), Value("yes", "any"), Value("no", "any")}),

            // Text
            Expression("text.join", "text", "string", "(tostring(%0) .. tostring(%1))", {Value("first", "any", std::string()), Value("second", "any", std::string())}),

            // Lists. What is in a slot is written once: it could be a call. So what
            // needs it twice is a function that is called with it.
            Expression("list.create", "list", ANY_LIST, "({%@})", {{.name = "...", .optional = true, .variadic = true}}),
            Expression("list.get", "list", "$value0", "%0[%1]", {Value("list", ANY_LIST), Value("index", "number", 1.0)}),
            Statement("list.set", "list", "%0[%1] = %2", {Value("list", ANY_LIST), Value("index", "number", 1.0), Value("value", "$value0")}),
            Statement("list.add", "list", "table.insert(%0, %1)", {Value("list", ANY_LIST), Value("value", "$value0")}),
            Statement("list.insert", "list", "table.insert(%0, %1, %2)", {Value("list", ANY_LIST), Value("index", "number", 1.0), Value("value", "$value0")}),
            Statement("list.remove", "list", "(function(l, v) local i = table.find(l, v) if i then table.remove(l, i) end end)(%0, %1)",
                {Value("list", ANY_LIST), Value("value", "$value0")}),
            Statement("list.remove_at", "list", "table.remove(%0, %1)", {Value("list", ANY_LIST), Value("index", "number", 1.0)}),
            Statement("list.clear", "list", "table.clear(%0)", {Value("list", ANY_LIST)}),
            Expression("list.count", "list", "number", "(#%0)", {Value("list", ANY_LIST)}),
            Expression("list.contains", "list", "boolean", "(table.find(%0, %1) ~= nil)", {Value("list", ANY_LIST), Value("value", "$value0")}),
            Expression("list.index_of", "list", "number?", "table.find(%0, %1)", {Value("list", ANY_LIST), Value("value", "$value0")}),
            Statement("list.sort", "list", "table.sort(%0%1)",
                {Value("list", ANY_LIST), Dropdown("order", {{"ascending", "editor.vs.choice.ascending", ""},
                                                             {"descending", "editor.vs.choice.descending", ", function(a, b) return a > b end"}})}),
            Expression("list.copy", "list", "$value0[]", "table.clone(%0)", {Value("list", ANY_LIST)}),

            // Dictionaries
            {.key = "dictionary.create", .category = "dictionary", .kind = BlockKind::Expression, .code = "({%@})", .type = ANY_DICTIONARY, .inPairs = true},
            Expression("dictionary.get", "dictionary", "$value0", "%0[%1]", {Value("dictionary", ANY_DICTIONARY), Value("key", "$key0")}),
            Statement("dictionary.set", "dictionary", "%0[%1] = %2",
                {Value("dictionary", ANY_DICTIONARY), Value("key", "$key0"), Value("value", "$value0")}),
            Statement("dictionary.remove", "dictionary", "%0[%1] = nil", {Value("dictionary", ANY_DICTIONARY), Value("key", "$key0")}),
            Statement("dictionary.clear", "dictionary", "table.clear(%0)", {Value("dictionary", ANY_DICTIONARY)}),
            Expression("dictionary.contains", "dictionary", "boolean", "(%0[%1] ~= nil)", {Value("dictionary", ANY_DICTIONARY), Value("key", "$key0")}),
            Expression("dictionary.count", "dictionary", "number", "(function(d) local n = 0 for _ in d do n += 1 end return n end)(%0)",
                {Value("dictionary", ANY_DICTIONARY)}),
            Expression("dictionary.list", "dictionary", ANY_LIST, "(function(d) local t = {} for k, v in d do table.insert(t, %1) end return t end)(%0)",
                {Value("dictionary", ANY_DICTIONARY),
                 Dropdown("part", {{.key = "keys", .text = "editor.vs.choice.keys", .code = "k", .gives = "$key0[]"},
                                   {.key = "values", .text = "editor.vs.choice.values", .code = "v", .gives = "$value0[]"}})}),
            Expression("dictionary.copy", "dictionary", ANY_DICTIONARY, "table.clone(%0)", {Value("dictionary", ANY_DICTIONARY)}),

            // Vectors
            Expression("vector.vector2", "vector", "Vector2", "Vector2(%@)",
                {Value("x", "number", 0.0), Value("y", "number", 0.0)}),
            Expression("vector.vector3", "vector", "Vector3", "Vector3(%@)",
                {Value("x", "number", 0.0), Value("y", "number", 0.0), Value("z", "number", 0.0)}),
            Expression("vector.vector4", "vector", "Vector4", "Vector4(%@)",
                {Value("x", "number", 0.0), Value("y", "number", 0.0), Value("z", "number", 0.0), Value("w", "number", 0.0)}),
            Expression("vector.arithmetic", "vector", "Vector3", "(%0 %1 %2)",
                {Value("left", "Vector3"), Dropdown("operator", {{"add", "+", "+"}, {"subtract", "-", "-"}}), Value("right", "Vector3")}),
            Expression("vector.scale", "vector", "Vector3", "(%0 %1 %2)",
                {Value("vector", "Vector3"), Dropdown("operator", {{"multiply", "*", "*"}, {"divide", "/", "/"}}), Value("number", "number", 1.0)}),
        };
    }

    // --- The engine's blocks ---

    bool CanBeNil(const std::string_view type) { return type.ends_with('?') || type.ends_with("|nil"); }

    Input DefaultFor(const std::string_view type) {
        if (type == "number" || type == "integer") return 0.0;
        if (type == "boolean") return true;
        if (type == "string") return std::string();
        return {};
    }

    // Where the palette puts an event.
    std::string EventGroup(const std::string& name) {
        static const std::vector<std::pair<std::string, std::string>> groups = {
            {"Collision", "physics"}, {"Trigger", "physics"}, {"Teleport", "physics"}, {"Entity", "sector"}, {"Sector", "sector"},
            {"Click", "ui"}, {"Release", "ui"}, {"Hover", "ui"}, {"Pathfinder", "pathfinder"},
            {"Target", "monster"}, {"Melee", "monster"}, {"Missile", "monster"}, {"Pain", "monster"}, {"Active", "monster"}, {"Death", "monster"},
            {"Level", "level"}, {"SaveGame", "level"}, {"LoadGame", "level"},
        };
        for (const auto& [part, group] : groups) if (name.find(part) != std::string::npos) return group;
        return "lifecycle";
    }

    // The same for mathT, which has everything from Abs to quaternions.
    std::string MathGroup(const std::string& name, const bool isConstant) {
        if (isConstant) return "constant";
        for (const auto& [start, group] : {std::pair{"Vector2", "Vector2"}, {"Vector3", "Vector3"}, {"Vector4", "Vector4"}, {"Quaternion", "quaternion"}, {"Random", "random"}})
            if (name.starts_with(start)) return group;
        return "function";
    }

    BlockDef EventBlock(const CallbackDoc& callback) {
        // OnCollisionEnter already says "On".
        const std::string name = LuaScriptCompiler::DisplayNameFromIdentifier(callback.name);
        BlockDef def{.key = "event." + callback.name, .category = "event", .group = EventGroup(callback.name), .kind = BlockKind::Hat, .code = "function " + callback.name + "(%v)",
                     .close = "end", .textPattern = name.starts_with("On ") ? "" : "editor.vs.generated.event", .textName = name,
                     .doc = LuaBindingMetadata::CallbackOwnerNote(callback.owner) + callback.doc};
        for (const ParamDoc& param : callback.params) def.values.push_back({param.name, param.luaType});
        return def;
    }

    // `owner` is what the function is called on: a type for ref:Name(), a
    // global table for Table.Name(), nullptr for a bare Name(). False if a
    // block can't call it: nothing can be plugged in for a function.
    bool CallBlock(const TypeDoc* owner, const MethodDoc& method, BlockDef& def) {
        const bool onObject = owner && !owner->isGlobalTable;

        def = {.key = "call." + (owner ? owner->name + "." : std::string()) + method.name, .category = owner ? owner->name : "flow",
               .doc = method.doc};
        if (onObject) def.slots.push_back({.name = owner->name, .type = owner->name});
        def.firstArgument = static_cast<int>(def.slots.size());

        def.code = (onObject ? "%0:" : owner ? owner->name + "." : std::string()) + method.name + "(%@)";
        def.textPattern = onObject ? "editor.vs.generated.call" : owner ? "editor.vs.generated.global_call" : "";
        def.textName = LuaScriptCompiler::DisplayNameFromIdentifier(method.name);
        if (owner) def.textType = owner->name;

        for (const ParamDoc& param : method.params) {
            if (param.luaType == "function") return false;

            const bool variadic = param.name == "...";
            const std::size_t index = def.slots.size();
            def.slots.push_back({.name = param.name, .type = param.luaType, .defaultInput = DefaultFor(param.luaType),
                                 .optional = variadic || CanBeNil(param.luaType), .variadic = variadic});
            def.textArguments += " {" + std::to_string(index) + "}";
        }

        if (!method.returnType.empty()) {
            def.kind = BlockKind::Expression;
            def.isCall = true;
            def.type = method.returnType.substr(0, method.returnType.find(','));
            def.returnsSeveral = def.type.size() != method.returnType.size();
        }
        return true;
    }

    bool IsVector(const std::string_view type) { return type == "Vector2" || type == "Vector3" || type == "Vector4"; }

    void AddPropertyBlocks(const TypeDoc& owner, const PropertyDoc& property, const std::vector<std::string>& globalTables, std::vector<BlockDef>& defs) {
        // Game.Sky and the like: its own functions and properties have blocks.
        if (std::ranges::find(globalTables, property.luaType) != globalTables.end()) return;

        const bool onObject = !owner.isGlobalTable;
        const std::string name = owner.name + "." + property.name;
        // Wall.end: a keyword can't be written after a dot.
        const std::string member = LuaBindingMetadata::IsLuaKeyword(property.name) ? "[\"" + property.name + "\"]" : "." + property.name;
        const std::string code = (onObject ? "%0" : owner.name) + member;
        std::vector<SlotDef> slots;
        if (onObject) slots.push_back({.name = owner.name, .type = owner.name});

        defs.push_back({.key = "get." + name, .category = owner.name, .kind = BlockKind::Expression, .code = code, .type = property.luaType, .slots = slots,
                        .textPattern = onObject ? "editor.vs.generated.get" : "editor.vs.generated.global_get",
                        .textName = LuaScriptCompiler::DisplayNameFromIdentifier(property.name), .textType = owner.name, .doc = property.doc});

        // A vector's x is changed by making a new vector: setting it on what a
        // property or function gave would change a copy.
        if (property.readOnly || IsVector(owner.name)) return;

        const std::string value = onObject ? "%1" : "%0";
        slots.push_back({.name = "value", .type = property.luaType, .defaultInput = DefaultFor(property.luaType), .optional = CanBeNil(property.luaType)});
        defs.push_back({.key = "set." + name, .category = owner.name, .kind = BlockKind::Statement, .code = code + " = " + value, .slots = std::move(slots),
                        .textPattern = onObject ? "editor.vs.generated.set" : "editor.vs.generated.global_set",
                        .textName = LuaScriptCompiler::DisplayNameFromIdentifier(property.name), .textType = owner.name, .doc = property.doc});
    }

    std::vector<BlockDef> EngineBlocks() {
        std::vector<BlockDef> defs;
        BlockDef call;

        for (const CallbackDoc& callback : LuaBindingMetadata::AllCallbacks()) defs.push_back(EventBlock(callback));

        for (const PropertyDoc& global : LuaBindingMetadata::AllScriptGlobals())
            defs.push_back({.key = "global." + global.name, .category = "event", .kind = BlockKind::Expression, .code = global.name, .type = global.luaType,
                            .textName = LuaScriptCompiler::DisplayNameFromIdentifier(global.name), .doc = global.doc});

        for (const MethodDoc& function : LuaBindingMetadata::AllScriptFunctions())
            if (CallBlock(nullptr, function, call)) defs.push_back(call);

        std::vector<std::string> globalTables;
        for (const TypeDoc& type : LuaBindingMetadata::AllTypes())
            if (type.isGlobalTable && !LuaBindingMetadata::IsEnum(type)) globalTables.push_back(type.name);

        for (const TypeDoc& type : LuaBindingMetadata::AllTypes()) {
            if (LuaBindingMetadata::IsEnum(type)) continue; // picked in a slot, see EnumValue
            for (const PropertyDoc& property : type.properties) AddPropertyBlocks(type, property, globalTables, defs);
            for (const MethodDoc& method : type.methods)
                if (CallBlock(&type, method, call)) defs.push_back(call);
        }

        // A function documented once per way to call it gets one block.
        std::unordered_set<std::string> keys;
        std::erase_if(defs, [&keys](const BlockDef& def) { return !keys.insert(def.key).second; });

        for (BlockDef& def : defs)
            if (def.category == "mathT") def.group = MathGroup(def.key.substr(def.key.rfind('.') + 1), def.key.starts_with("get."));
        return defs;
    }

    struct Registry {
        std::deque<BlockDef> defs;
        std::unordered_map<std::string_view, const BlockDef*> byKey; // views of the defs' own keys
        std::unordered_map<std::string, MergedInto> merged; // by the key a block had on its own
        bool hasEngine = false;

        // The first with a key wins.
        void Add(std::vector<BlockDef> added) {
            for (BlockDef& def : added) {
                if (byKey.contains(def.key)) continue;
                const BlockDef& kept = defs.emplace_back(std::move(def));
                byKey.emplace(kept.key, &kept);
            }
        }
    };

    const Registry& Blocks() {
        static Registry registry;
        if (registry.defs.empty()) registry.Add(LanguageBlocks());
        if (!registry.hasEngine && !LuaBindingMetadata::AllCallbacks().empty()) {
            registry.hasEngine = true;
            registry.Add(MergeAlike(EngineBlocks(), registry.merged));
        }
        return registry;
    }

    // --- Types ---

    std::string_view NextType(std::string_view& types) {
        const std::size_t bar = types.find('|');
        std::string_view type = types.substr(0, bar);
        types = bar == std::string_view::npos ? std::string_view() : types.substr(bar + 1);

        while (type.starts_with(' ')) type.remove_prefix(1);
        while (type.ends_with(' ') || type.ends_with('?')) type.remove_suffix(1);
        return type == "integer" ? "number" : type;
    }

    const TypeDoc* FindEnum(const std::string_view name) {
        for (const TypeDoc& type : LuaBindingMetadata::AllTypes())
            if (type.name == name && LuaBindingMetadata::IsEnum(type)) return &type;
        return nullptr;
    }

    // "$value0", but not yet what it stands for.
    bool IsPlaceholder(const std::string_view type) { return type.starts_with('$') && !type.ends_with("[]"); }

    // Puts the types in the block's slot 0 where `type` names them.
    std::string FillType(const Graph& graph, const Block& block, const std::string& type) {
        if (!type.starts_with('$')) return type;
        const std::string slotType = block.inputs.empty() ? std::string() : InputType(graph, block.inputs.front());
        const auto parts = LuaScriptCompiler::SplitContainerType(slotType);
        if (!parts) return type.ends_with("[]") ? "any[]" : "any";
        // A list's keys are its indices.
        const std::string part = !type.starts_with("$key0") ? parts->value : parts->key.empty() ? "number" : parts->key;
        return type.ends_with("[]") ? part + "[]" : part;
    }

    bool OneTypeFits(const std::string_view from, const std::string_view to) {
        if (from == "nil" || to == "nil") return false;
        if (from == to || from == "any" || to == "any") return true;
        if (IsPlaceholder(from) || IsPlaceholder(to)) return true;

        const auto fromParts = LuaScriptCompiler::SplitContainerType(from), toParts = LuaScriptCompiler::SplitContainerType(to);
        if ((from == "table" && toParts) || (to == "table" && fromParts)) return true;
        if (fromParts && toParts)
            return fromParts->key.empty() == toParts->key.empty() && TypesFit(fromParts->value, toParts->value)
                && (fromParts->key.empty() || TypesFit(fromParts->key, toParts->key));
        return to == "number" && FindEnum(from); // an enum's values are numbers
    }

    // A script field's type name as the API's.
    std::string VariableType(const std::string& type) {
        if (type == "int" || type == "integer" || type == "float" || type == "number") return "number";
        if (type == "bool" || type == "boolean") return "boolean";
        if (type == "Script") return "Behaviour";
        if (LuaScriptCompiler::SplitContainerType(type)) {
            const std::optional<ScriptFieldType> parsed = LuaScriptCompiler::ParseFieldType(type);
            return parsed ? LuaScriptCompiler::LuaTypeOf(*parsed) : std::string();
        }
        if (type == "Asset" || type == "Texture" || type == "FlipbookAsset" || type == "Shader") return "any";
        return type;
    }
}

const std::deque<BlockDef>& AllBlockDefs() { return Blocks().defs; }

const BlockDef* FindBlockDef(const std::string_view key) {
    const Registry& registry = Blocks();
    const auto found = registry.byKey.find(key);
    return found == registry.byKey.end() ? nullptr : found->second;
}

const std::vector<const BlockDef*>& BlocksByPriority() {
    static std::vector<const BlockDef*> sorted;
    const auto& defs = AllBlockDefs();
    if (sorted.size() == defs.size()) return sorted;

    std::vector<std::pair<int, const BlockDef*>> blocks;
    for (const BlockDef& def : defs) blocks.emplace_back(PriorityOf(def), &def);
    // Equal ones stay in the API's order.
    std::ranges::stable_sort(blocks, std::ranges::greater{}, &std::pair<int, const BlockDef*>::first);
    sorted.clear();
    for (const auto& [priority, def] : blocks) sorted.push_back(def);
    return sorted;
}

void UpgradeBlock(Block& block) {
    // One block with every operator; the choices kept their keys.
    if (block.def == "logic.compare" || block.def == "logic.equals") block.def = "logic.operation";

    const auto& merged = Blocks().merged;
    const auto found = merged.find(block.def);
    if (found == merged.end()) return;
    if (block.inputs.size() < found->second.slot) block.inputs.resize(found->second.slot);
    block.inputs.insert(block.inputs.begin() + static_cast<std::ptrdiff_t>(found->second.slot), Choice{found->second.choice});
    block.def = found->second.key;
}

const ChoiceDef* PickedChoice(const Block& block) {
    const BlockDef* def = FindBlockDef(block.def);
    if (!def) return nullptr;
    for (std::size_t i = 0; i < std::min(def->slots.size(), block.inputs.size()); ++i) {
        const Choice* picked = std::get_if<Choice>(&block.inputs[i]);
        if (!picked) continue;
        const auto choice = std::ranges::find(def->slots[i].choices, picked->key, &ChoiceDef::key);
        if (choice != def->slots[i].choices.end()) return &*choice;
    }
    return nullptr;
}

std::vector<BlockPick> UsualBlocks(const std::string_view type) {
    static const std::vector<std::pair<std::string_view, std::string_view>> language = {
        {"Vector2", "vector.vector2"}, {"Vector3", "vector.vector3"}, {"Vector4", "vector.vector4"},
        {"boolean", "logic.operation"}, {"number", "math.arithmetic"}, {"string", "text.join"},
    };
    for (const auto& [gives, key] : language) if (gives == type) return {{FindBlockDef(key)}};
    if (type.ends_with("[]")) return {{FindBlockDef("list.create")}};
    if (LuaScriptCompiler::SplitContainerType(type)) return {{FindBlockDef("dictionary.create")}};
    if (type.empty() || type == "any" || type == "table" || FindEnum(type)) return {};

    const auto isType = [type](std::string_view gives) { return NextType(gives) == type && gives.empty(); };
    std::vector<BlockPick> picks;
    for (const BlockDef& def : AllBlockDefs()) {
        // "this entity", or what an Entity has: its Rigidbody, its Sprite.
        const bool isThis = def.key.starts_with("global."), ofEntity = def.key.starts_with("get.Entity.") && type != "Entity";
        if (!isThis && !ofEntity) continue;
        const std::size_t before = picks.size();
        for (const SlotDef& slot : def.slots)
            for (const ChoiceDef& choice : slot.choices) if (isType(choice.gives)) picks.push_back({&def, &choice});
        if (picks.size() == before && isType(def.type)) picks.push_back({&def});
    }
    return picks;
}

std::optional<BlockPick> PickThatGives(const BlockDef& def, const std::string_view wanted) {
    if (def.kind != BlockKind::Expression) return std::nullopt;
    for (const SlotDef& slot : def.slots)
        for (const ChoiceDef& choice : slot.choices)
            if (const BlockPick pick{&def, &choice}; TypesFit(pick.Gives(), wanted)) return pick;
    const bool hasDropdown = std::ranges::any_of(def.slots, [](const SlotDef& slot) { return !slot.choices.empty(); });
    if (hasDropdown || !TypesFit(def.type, wanted)) return std::nullopt;
    return BlockPick{&def};
}

std::string DisplayText(const BlockDef& def) {
    if (const std::string* translated = Localisation::Find("editor.vs.block." + def.key)) return *translated;
    if (def.textName.empty()) return def.key;

    std::string text = def.textPattern.empty() ? def.textName : Localisation::Get(def.textPattern);
    const auto fill = [&text](const std::string_view hole, const std::string& value) {
        if (const std::size_t at = text.find(hole); at != std::string::npos) text.replace(at, hole.size(), value);
    };
    fill("[name]", def.textName);
    fill("[type]", def.textType);
    return text + def.textArguments;
}

std::string ChoiceText(const ChoiceDef& choice) {
    return choice.text.starts_with("editor.") ? Localisation::Get(choice.text) : choice.text;
}

bool IsIdentifier(const std::string_view name) {
    const auto letter = [](const char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    return !name.empty() && letter(name.front())
        && std::ranges::all_of(name, [&](const char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

std::vector<std::string> EnumValueNames(const std::string_view type) {
    std::vector<std::string> names;
    if (const TypeDoc* found = FindEnum(type)) {
        for (const auto& value : found->enumValues) names.push_back(value.name);
        if (names.empty()) for (const PropertyDoc& value : found->properties) names.push_back(value.name);
    }
    return names;
}

bool TypesFit(std::string_view from, const std::string_view to) {
    while (!from.empty()) {
        const std::string_view one = NextType(from);
        for (std::string_view wanted = to; !wanted.empty();)
            if (OneTypeFits(one, NextType(wanted))) return true;
    }
    return false;
}

std::string InputType(const Graph& graph, const Input& input) {
    if (std::holds_alternative<double>(input)) return "number";
    if (std::holds_alternative<bool>(input)) return "boolean";
    if (std::holds_alternative<std::string>(input)) return "string";
    if (std::holds_alternative<TextList>(input)) return "string[]";
    if (const EnumValue* value = std::get_if<EnumValue>(&input)) return value->type;

    if (const VariableRef* ref = std::get_if<VariableRef>(&input)) {
        const Variable* variable = graph.FindVariable(ref->id);
        return variable ? VariableType(variable->type) : std::string();
    }

    if (const BlockRef* ref = std::get_if<BlockRef>(&input)) {
        const Block* block = graph.FindBlock(ref->id);
        const BlockDef* def = block ? FindBlockDef(block->def) : nullptr;
        if (!def || def->kind != BlockKind::Expression) return {};
        const ChoiceDef* choice = PickedChoice(*block);
        // A copy of a dictionary is of the same type.
        if (block->def == "dictionary.copy" && !block->inputs.empty())
            if (std::string type = InputType(graph, block->inputs.front()); !type.empty()) return type;
        return FillType(graph, *block, choice && !choice->gives.empty() ? choice->gives : def->type);
    }

    if (const LocalRef* ref = std::get_if<LocalRef>(&input)) {
        const Block* source = graph.FindBlock(ref->source);
        if (!source) return {};
        const std::vector<ValueDef> values = ValuesOf(*source);
        const auto value = std::ranges::find(values, ref->name, &ValueDef::name);
        return value == values.end() ? std::string() : FillType(graph, *source, value->type);
    }

    return {};
}

std::string FunctionName(const Block& block) {
    const std::string* name = block.inputs.empty() ? nullptr : std::get_if<std::string>(&block.inputs.front());
    return name ? *name : std::string();
}

std::vector<ValueDef> ValuesOf(const Block& block) {
    if (block.def == "function.define") {
        std::vector<ValueDef> values;
        for (const Parameter& parameter : block.parameters) values.push_back({parameter.name, VariableType(parameter.type)});
        return values;
    }
    const BlockDef* def = FindBlockDef(block.def);
    return def ? def->values : std::vector<ValueDef>();
}

std::size_t SlotCount(const Graph& graph, const Block& block) {
    const BlockDef* def = FindBlockDef(block.def);
    if (!def) return 0;
    const Block* function = block.def == "function.call" ? graph.FindFunction(FunctionName(block)) : nullptr;
    return def->slots.size() + (function ? function->parameters.size() : 0);
}

bool IsBlankInPair(const Block& block, const std::size_t index) {
    if (index >= block.inputs.size() || std::holds_alternative<std::monostate>(block.inputs[index])) return true;
    const std::string* text = std::get_if<std::string>(&block.inputs[index]);
    return index % 2 == 0 && text && text->empty();
}

std::optional<SlotDef> SlotOf(const Graph& graph, const Block& block, const std::size_t inputIndex) {
    const BlockDef* def = FindBlockDef(block.def);
    if (def && def->inPairs) {
        // May be left empty as long as the other half is too.
        SlotDef slot = Value(inputIndex % 2 == 0 ? "key" : "value", "any");
        slot.optional = IsBlankInPair(block, inputIndex ^ 1);
        return slot;
    }
    if (!def || def->slots.empty()) return std::nullopt;
    if (inputIndex < def->slots.size()) {
        SlotDef slot = def->slots[inputIndex];
        if (slot.kind != SlotKind::Value) return slot;

        // `<` takes numbers, AND takes booleans.
        const ChoiceDef* choice = PickedChoice(block);
        if (choice && !choice->takes.empty()) {
            slot.type = choice->takes;
            slot.defaultInput = slot.type == "number" ? Input(0.0) : Input();
        }
        else if (choice && inputIndex < choice->types.size() && choice->types[inputIndex] != slot.type) {
            slot.type = choice->types[inputIndex];
            slot.defaultInput = slot.optional ? Input() : DefaultFor(slot.type);
        }
        slot.type = FillType(graph, block, slot.type);
        return slot;
    }
    if (def->slots.back().variadic) return def->slots.back();

    if (inputIndex >= SlotCount(graph, block)) return std::nullopt;
    const Parameter& parameter = graph.FindFunction(FunctionName(block))->parameters[inputIndex - def->slots.size()];
    const std::string type = VariableType(parameter.type);
    return SlotDef{.name = parameter.name, .type = type, .defaultInput = DefaultFor(type)};
}

bool InputFits(const Graph& graph, const Block& block, const std::size_t slotIndex, const Input& input) {
    const std::optional<SlotDef> slot = SlotOf(graph, block, slotIndex);
    if (!slot) return false;

    if (slot->kind == SlotKind::Choice) {
        const Choice* choice = std::get_if<Choice>(&input);
        return choice && std::ranges::find(slot->choices, choice->key, &ChoiceDef::key) != slot->choices.end();
    }

    if (slot->kind == SlotKind::Name) {
        const std::string* name = std::get_if<std::string>(&input);
        return name && IsIdentifier(*name) && !LuaBindingMetadata::IsLuaKeyword(*name);
    }

    if (std::holds_alternative<std::monostate>(input)) return slot->optional;
    if (slot->kind == SlotKind::Variable && !std::holds_alternative<VariableRef>(input)) return false;

    if (const EnumValue* value = std::get_if<EnumValue>(&input)) {
        const std::vector<std::string> names = EnumValueNames(value->type);
        if (std::ranges::find(names, value->value) == names.end()) return false;
    }

    std::string wanted = slot->type;
    if (slot->sameTypeAs >= 0 && static_cast<std::size_t>(slot->sameTypeAs) < block.inputs.size())
        if (const std::string type = InputType(graph, block.inputs[slot->sameTypeAs]); !type.empty()) wanted = type;

    return TypesFit(InputType(graph, input), wanted);
}
}
