#include "Headers/Editor/VS/VSCompiler.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <ranges>
#include <unordered_set>

#include "Headers/Editor/VS/VSBlocks.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"

namespace VS {
namespace {
    // "editor.vs.error.<name>" with {0} filled in.
    std::string Message(const std::string& name, const std::string& value = {}) {
        std::string text = Localisation::Get("editor.vs.error." + name);
        if (const std::size_t at = text.find("{0}"); at != std::string::npos) text.replace(at, 3, value);
        return text;
    }

    std::string Number(const double value) {
        char buffer[64];
        const std::to_chars_result end = std::to_chars(buffer, buffer + sizeof(buffer), value);
        const std::string text(buffer, end.ptr);
        return std::signbit(value) ? "(" + text + ")" : text; // -2^2 would be -(2^2)
    }

    // One line, whatever is in it: lines have to stay with their blocks.
    std::string Quoted(const std::string& text) {
        std::string quoted = "\"";
        for (const char c : text) {
            if (c == '"' || c == '\\') quoted += {'\\', c};
            else if (c == '\n') quoted += "\\n";
            else if (static_cast<unsigned char>(c) < 32 || c == 127) {
                const std::string code = std::to_string(static_cast<int>(c));
                quoted += "\\" + std::string(3 - code.size(), '0') + code;
            }
            else quoted += c;
        }
        return quoted + "\"";
    }

    // Names the script language, the engine or the blocks' own code uses.
    bool IsReserved(const std::string& name) {
        const auto in = [&name](const std::vector<std::string>& names) { return std::ranges::find(names, name) != names.end(); };
        return name == "_" || name == "tostring" || LuaBindingMetadata::IsLuaKeyword(name) || LuaBindingMetadata::IsEngineName(name)
            || in(LuaScriptCompiler::DeclarationKeywordNames()) || in(LuaScriptCompiler::ClassKeywordNames());
    }

    class Compiler {
    public:
        explicit Compiler(const Graph& graph) : graph(graph) {}

        CompileResult Run() {
            Line(INVALID_ID, "-- Made from blocks. Changes made here are lost.");
            usesTable = std::ranges::any_of(graph.blocks | std::views::values, [](const Block& block) {
                const BlockDef* def = FindBlockDef(block.def);
                return !block.disabled && def && def->code.find("table.") != std::string::npos;
            });
            Variables();

            std::unordered_set<BlockId> off; // disabled, by themselves or by what they are in
            for (const Block& block : graph.blocks | std::views::values)
                if (block.disabled)
                    for (const BlockId id : graph.Contents(block.id, false)) off.insert(id);

            for (const Block& block : graph.blocks | std::views::values)
                if (block.def == "function.define" && !block.disabled) {
                    functions.insert(FunctionName(block));
                    for (const BlockId id : graph.Contents(block.id, true))
                        if (graph.FindBlock(id)->def == "function.return" && !off.contains(id)) returning.insert(FunctionName(block));
                }

            std::unordered_set<std::string> events;
            for (const Block& block : graph.blocks | std::views::values) {
                const BlockDef* def = FindBlockDef(block.def);
                if (!def || def->kind != BlockKind::Hat || block.disabled) continue;

                // Luau would silently keep only the last one.
                const bool isFunction = block.def == "function.define";
                const std::string name = FunctionName(block);
                const ChoiceDef* which = PickedChoice(block); // On Collision Enter and Exit are two events
                if (!events.insert(isFunction ? "function " + name : block.def + (which ? " " + which->key : "")).second) {
                    Fail(block.id, -1, isFunction ? "duplicate_function" : "duplicate_event", name);
                    continue;
                }
                if (isFunction && (IsTaken(name) || std::ranges::find(graph.variables, name, &Variable::name) != graph.variables.end())) {
                    Fail(block.id, 0, "function_name", name);
                    continue;
                }
                if (isFunction && !CheckParameters(block)) continue;
                inFunction = isFunction;
                Event(block, *def);
            }
            return std::move(result);
        }

    private:
        // A value blocks can use where the compiler is now.
        struct Local {
            BlockId source;
            std::string name;    // ValueDef::name
            std::string written; // its name in the script
        };

        const Graph& graph;
        CompileResult result;
        std::vector<Local> scope;
        std::unordered_set<BlockId> used; // every block has one place, which also rules out circles
        std::unordered_set<std::string> functions; // the script's own
        std::unordered_set<std::string> returning; // those with a return in them
        bool inFunction = false; // where a return can give a value back
        int indent = 0;
        int loops = 0; // how many a break could be for
        bool usesTable = false; // Luau's own table functions, by the list blocks

        [[nodiscard]] bool IsTaken(const std::string& name) const { return IsReserved(name) || (usesTable && name == "table"); }

        // `enum` needs its options written out, which there is no place for.
        static bool IsFieldType(const std::string& type) {
            return type.find("enum") == std::string::npos && LuaScriptCompiler::ParseFieldType(type).has_value();
        }

        bool CheckParameters(const Block& function) {
            std::unordered_set<std::string> names;
            for (const Parameter& parameter : function.parameters) {
                const bool goodName = IsIdentifier(parameter.name) && names.insert(parameter.name).second;
                if (goodName && (parameter.type == "any" || IsFieldType(parameter.type))) continue;
                Fail(function.id, -1, goodName ? "parameter_type" : "parameter_name", parameter.name);
                return false;
            }
            return true;
        }

        // False: a call of a function there isn't.
        bool CheckCall(const Block& block) {
            if (block.def != "function.call" || functions.contains(FunctionName(block))) return true;
            Fail(block.id, 0, "no_function", FunctionName(block));
            return false;
        }

        void Fail(const BlockId block, const int slot, const std::string& error, const std::string& value = {}) {
            result.problems.push_back({block, slot, Message(error, value)});
        }

        void Line(const BlockId block, const std::string& text) {
            result.source += std::string(static_cast<std::size_t>(indent) * 4, ' ') + text + "\n";
            result.lineBlocks.push_back(block);
        }

        void Variables() {
            std::unordered_set<std::string> names;

            for (const Variable& variable : graph.variables) {
                if (!IsFieldType(variable.type)) {
                    Fail(INVALID_ID, -1, "variable_type", variable.name);
                    continue;
                }
                if (!IsIdentifier(variable.name) || IsTaken(variable.name) || !names.insert(variable.name).second) {
                    Fail(INVALID_ID, -1, "variable_name", variable.name);
                    continue;
                }

                std::string value;
                if (!std::holds_alternative<std::monostate>(variable.defaultValue)) {
                    const bool literal = std::holds_alternative<double>(variable.defaultValue) || std::holds_alternative<bool>(variable.defaultValue)
                                      || std::holds_alternative<std::string>(variable.defaultValue);
                    if (!literal || !TypesFit(InputType(graph, variable.defaultValue), InputType(graph, VariableRef{variable.id}))) {
                        Fail(INVALID_ID, -1, "variable_default", variable.name);
                        continue;
                    }
                    // Public fields take a plain -5, not (-5).
                    if (const double* number = std::get_if<double>(&variable.defaultValue); number && std::isfinite(*number) && std::signbit(*number))
                        value = "-" + Number(-*number);
                    else value = Literal(INVALID_ID, -1, variable.defaultValue);
                }

                if (variable.startsAs) {
                    const std::optional<ScriptFieldType> type = LuaScriptCompiler::ParseFieldType(variable.type);
                    if (!type || HoldsScriptReferences(*type) || !ScriptValueFits(*variable.startsAs, *type)) {
                        Fail(INVALID_ID, -1, "variable_default", variable.name);
                        continue;
                    }
                    value = StartingValue(*type, *variable.startsAs);
                }

                if (variable.isPublic && !variable.tooltip.empty()) Line(INVALID_ID, "@tooltip " + Quoted(variable.tooltip));
                if (variable.isPublic) Line(INVALID_ID, "public " + variable.type + " " + variable.name + (value.empty() ? "" : " = " + value));
                else {
                    if (value.empty()) value = EmptyValue(InputType(graph, VariableRef{variable.id}));
                    Line(INVALID_ID, "local " + variable.name + " = " + value);
                }
            }
        }

        // As a public field's starting value is written: plain, with no expressions.
        static std::string StartingValue(const ScriptFieldType& type, const ScriptValue& value) {
            const auto number = [](const float n) {
                char buffer[64];
                return std::string(buffer, std::to_chars(buffer, buffer + sizeof(buffer), std::isfinite(n) ? n : 0.0f).ptr);
            };
            if (const float* n = std::get_if<float>(&value)) return number(*n);
            if (const bool* b = std::get_if<bool>(&value)) return *b ? "true" : "false";
            if (const std::string* text = std::get_if<std::string>(&value)) return Quoted(*text);
            if (const Vector2* v = std::get_if<Vector2>(&value)) return "Vector2(" + number(v->x) + ", " + number(v->y) + ")";
            if (const Vector3* v = std::get_if<Vector3>(&value)) return "Vector3(" + number(v->x) + ", " + number(v->y) + ", " + number(v->z) + ")";
            if (const Vector4* v = std::get_if<Vector4>(&value))
                return "Vector4(" + number(v->x) + ", " + number(v->y) + ", " + number(v->z) + ", " + number(v->w) + ")";
            if (const int* n = std::get_if<int>(&value)) {
                if (type.type != ScriptValueType::Enum) return std::to_string(*n);
                const auto option = std::ranges::find(type.enumOptions, *n, &ScriptEnumOption::value);
                const std::string& name = option != type.enumOptions.end() ? option->name : type.enumOptions.front().name;
                return type.typeName == "Key" ? "Key." + name : name;
            }

            std::string code;
            if (const ScriptListValue* list = std::get_if<ScriptListValue>(&value))
                for (const ScriptListItem& item : list->items) code += (code.empty() ? "" : ", ") + StartingValue(type.arguments[0], item.value);
            if (const ScriptDictionaryValue* dictionary = std::get_if<ScriptDictionaryValue>(&value))
                for (auto entry = dictionary->entries.begin(); entry != dictionary->entries.end(); ++entry) {
                    if (std::ranges::find(dictionary->entries.begin(), entry, entry->key, &ScriptDictionaryEntry::key) != entry) continue; // the first counts
                    code += (code.empty() ? "[" : ", [") + StartingValue(type.arguments[0], entry->key) + "] = " + StartingValue(type.arguments[1], entry->value);
                }
            return "{" + code + "}";
        }

        // What a public field of the type starts as.
        static std::string EmptyValue(const std::string& type) {
            if (type == "number") return "0";
            if (type == "boolean") return "false";
            if (type == "string") return "\"\"";
            if (LuaScriptCompiler::SplitContainerType(type)) return "{}";
            if (type.starts_with("Vector")) return type + "()";
            return "nil";
        }

        void Event(const Block& block, const BlockDef& def) {
            used.insert(block.id);
            const std::size_t outer = scope.size();
            AddLocals(block);
            Line(block.id, Fill(block, def, def.code));
            Chain(block.nextId);
            Line(block.id, def.close);
            scope.resize(outer);
        }

        // `written` can't be a name that means something else here.
        void AddLocals(const Block& block) {
            for (const ValueDef& value : ValuesOf(block)) {
                std::string written = value.name;
                while (IsTaken(written) || functions.contains(written) || std::ranges::find(graph.variables, written, &Variable::name) != graph.variables.end()
                       || std::ranges::find(scope, written, &Local::written) != scope.end()) written += "_";
                scope.push_back({block.id, value.name, written});
            }
        }

        // `first` and the blocks under it, one level in.
        void Chain(const BlockId first) {
            ++indent;
            for (BlockId id = first; id != INVALID_ID;) {
                const Block* block = graph.FindBlock(id);
                if (!block) break; // deleted
                if (!used.insert(id).second) {
                    Fail(id, -1, "used_twice");
                    break;
                }
                if (!block->disabled) Statement(*block);
                id = block->nextId;
            }
            --indent;
        }

        void Statement(const Block& block) {
            const BlockDef* def = FindBlockDef(block.def);
            if (!def) return Fail(block.id, -1, "unknown_block", block.def);
            if (def->kind != BlockKind::Statement && !def->isCall) return Fail(block.id, -1, "not_a_statement");
            if (def->needsLoop && loops == 0) return Fail(block.id, -1, "outside_loop");
            if (block.def == "function.return" && !inFunction) return Fail(block.id, -1, "outside_function");
            if (!CheckCall(block)) return;
            CheckExtraInputs(block);

            if (def->bodies.empty()) {
                std::string code = Fill(block, *def, def->code);
                // Luau would take a line that starts with a bracket for a call of the line before.
                if (code.starts_with('(')) code = "do " + code + " end";
                return Line(block.id, code);
            }

            // Written before the values are there: `for index = index, 5` means the outer index.
            // The last body's close comes after them.
            for (std::size_t i = 0; i < def->bodies.size(); ++i) {
                const BodyDef& body = def->bodies[i];
                const BlockId first = i < block.bodies.size() ? block.bodies[i] : INVALID_ID;
                if (body.skipIfEmpty && !graph.FindBlock(first)) continue;

                const std::size_t outer = scope.size();
                const std::string open = FillWithLocals(block, *def, body.open);
                Line(block.id, open);

                const int outerLoops = loops;
                const bool outerFunction = inFunction;
                if (body.isFunction) inFunction = false;
                loops = body.isFunction ? 0 : loops + (body.isLoop ? 1 : 0);
                Chain(first);
                loops = outerLoops;
                inFunction = outerFunction;
                scope.resize(outer);
            }
            Line(block.id, Fill(block, *def, def->close));
        }

        // Fills a body's opening line, whose slots don't see the block's own
        // values yet, and leaves those in scope for the body.
        std::string FillWithLocals(const Block& block, const BlockDef& def, const std::string& code) {
            const std::size_t outer = scope.size();
            AddLocals(block);
            const std::vector<Local> inner(scope.begin() + static_cast<std::ptrdiff_t>(outer), scope.end());
            scope.resize(outer);

            std::string names;
            for (const Local& local : inner) names += (names.empty() ? "" : ", ") + local.written;
            std::string line = Fill(block, def, code, &names);

            scope.insert(scope.end(), inner.begin(), inner.end());
            return line;
        }

        // Inputs the block has no slot for: its def lost some since it was saved.
        void CheckExtraInputs(const Block& block) {
            for (std::size_t i = SlotCount(graph, block); i < block.inputs.size(); ++i)
                if (!SlotOf(graph, block, i) && !std::holds_alternative<std::monostate>(block.inputs[i])) Fail(block.id, static_cast<int>(i), "wrong_input");
        }

        // A template with its holes filled, see VSBlocks.hpp.
        std::string Fill(const Block& block, const BlockDef& def, const std::string& code, const std::string* valueNames = nullptr) {
            std::string text;
            for (std::size_t i = 0; i < code.size(); ++i) {
                if (code[i] != '%' || i + 1 == code.size()) {
                    text += code[i];
                    continue;
                }

                const char hole = code[++i];
                if (hole == '%') text += '%';
                else if (hole == '@') text += Arguments(block, def);
                else if (hole == 'v') text += valueNames ? *valueNames : ValueNames(block.id);
                else {
                    const std::size_t index = static_cast<std::size_t>(hole - '0');
                    if (index < def.slots.size() && def.slots[index].kind == SlotKind::Choice) text += FillChoice(block, def, index);
                    else text += InputCode(block, index);
                }
            }
            return text;
        }

        std::string FillChoice(const Block& block, const BlockDef& def, const std::size_t index) {
            const Input input = index < block.inputs.size() ? block.inputs[index] : Input();
            if (!InputFits(graph, block, index, input)) {
                Fail(block.id, static_cast<int>(index), "missing_input", def.slots[index].name);
                return "nil";
            }
            return Fill(block, def, std::ranges::find(def.slots[index].choices, std::get<Choice>(input).key, &ChoiceDef::key)->code);
        }

        std::string ValueNames(const BlockId source) const {
            std::string names;
            for (const Local& local : scope)
                if (local.source == source) names += (names.empty() ? "" : ", ") + local.written;
            return names;
        }

        std::string Arguments(const Block& block, const BlockDef& def) {
            if (def.inPairs) {
                std::string entries;
                for (std::size_t i = 0; i < block.inputs.size(); i += 2) {
                    if (IsBlankInPair(block, i)) {
                        if (!IsBlankInPair(block, i + 1)) Fail(block.id, static_cast<int>(i), "missing_input", "key");
                        continue;
                    }
                    entries += entries.empty() ? "[" : ", [";
                    entries += InputCode(block, i) + "] = ";
                    entries += InputCode(block, i + 1);
                }
                return entries;
            }

            // A dropdown picks which function it is, it isn't passed.
            std::vector<std::size_t> passed;
            for (std::size_t i = static_cast<std::size_t>(def.firstArgument); i < std::max(SlotCount(graph, block), block.inputs.size()); ++i)
                if (i >= def.slots.size() || def.slots[i].kind != SlotKind::Choice) passed.push_back(i);

            // Arguments left empty at the end aren't passed at all.
            while (!passed.empty()) {
                const std::size_t last = passed.back();
                const std::optional<SlotDef> slot = SlotOf(graph, block, last);
                const bool empty = last >= block.inputs.size() || std::holds_alternative<std::monostate>(block.inputs[last]);
                if (slot && !(empty && slot->optional)) break;
                passed.pop_back();
            }

            std::string arguments;
            for (const std::size_t i : passed) arguments += (arguments.empty() ? "" : ", ") + InputCode(block, i);
            return arguments;
        }

        std::string InputCode(const Block& block, const std::size_t index) {
            const int slot = static_cast<int>(index);
            const Input input = index < block.inputs.size() ? block.inputs[index] : Input();
            const BlockRef* plugged = std::get_if<BlockRef>(&input);

            // Say what's wrong with the block rather than with its place.
            if (const Block* child = plugged ? graph.FindBlock(plugged->id) : nullptr; child && !FindBlockDef(child->def)) {
                Fail(child->id, -1, "unknown_block", child->def);
                return "nil";
            }

            if (const std::optional<SlotDef> def = SlotOf(graph, block, index); def && def->kind == SlotKind::Name && InputFits(graph, block, index, input))
                return std::get<std::string>(input);

            if (!InputFits(graph, block, index, input)) {
                const bool empty = std::holds_alternative<std::monostate>(input) || (plugged && !graph.FindBlock(plugged->id));
                const std::optional<SlotDef> def = SlotOf(graph, block, index);
                Fail(block.id, slot, empty ? "missing_input" : "wrong_input", def ? def->name : std::string());
                return "nil";
            }

            if (plugged) return Expression(*graph.FindBlock(plugged->id));
            if (const VariableRef* ref = std::get_if<VariableRef>(&input)) return graph.FindVariable(ref->id)->name;

            if (const LocalRef* ref = std::get_if<LocalRef>(&input)) {
                const auto local = std::ranges::find_if(scope, [&](const Local& l) { return l.source == ref->source && l.name == ref->name; });
                if (local != scope.end()) return local->written;
                Fail(block.id, slot, "out_of_reach", ref->name);
                return "nil";
            }

            return Literal(block.id, slot, input);
        }

        std::string Literal(const BlockId block, const int slot, const Input& input) {
            if (const bool* value = std::get_if<bool>(&input)) return *value ? "true" : "false";
            if (const std::string* value = std::get_if<std::string>(&input)) return Quoted(*value);
            if (const TextList* list = std::get_if<TextList>(&input)) {
                std::string code;
                for (const std::string& text : list->texts) code += (code.empty() ? "" : ", ") + Quoted(text);
                return "{" + code + "}";
            }
            if (const EnumValue* value = std::get_if<EnumValue>(&input)) return value->type + "." + value->value;
            if (const double* value = std::get_if<double>(&input)) {
                if (std::isfinite(*value)) return Number(*value);
                Fail(block, slot, "bad_number");
            }
            return "nil";
        }

        std::string Expression(const Block& block) {
            if (!used.insert(block.id).second) {
                Fail(block.id, -1, "used_twice");
                return "nil";
            }

            const BlockDef& def = *FindBlockDef(block.def);
            if (!CheckCall(block)) return "nil";
            if (block.def == "function.call" && !returning.contains(FunctionName(block))) {
                Fail(block.id, 0, "no_return", FunctionName(block));
                return "nil";
            }
            CheckExtraInputs(block);
            const std::string code = Fill(block, def, def.code);
            // Brackets keep the first of several values.
            return def.returnsSeveral ? "(" + code + ")" : code;
        }
    };
}

CompileResult Compile(const Graph& graph) { return Compiler(graph).Run(); }
}
