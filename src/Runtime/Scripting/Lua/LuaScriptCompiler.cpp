//
// Created by berke on 10/5/2026.
//

#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/Engine/Local/Local.hpp"

#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <optional>
#include <unordered_set>

namespace {
    using LuaScriptCompiler::Diagnostic;
    using LuaScriptCompiler::Result;

    // ------------------------------------------------------------------
    // Tokenizer
    // ------------------------------------------------------------------

    enum class TokenKind { Name, String, Number, Symbol };

    struct Token {
        TokenKind kind;
        std::size_t begin;
        std::size_t end;
    };

    bool IsNameStart(const char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
    bool IsNameChar(const char c)  { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
    bool IsDigit(const char c)     { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

    // `[[`, `[=[`, `[==[` ... -> the level (number of '='), or nullopt.
    std::optional<std::size_t> LongBracketLevel(const std::string_view source, const std::size_t i) {
        if (i >= source.size() || source[i] != '[') return std::nullopt;
        std::size_t j = i + 1;
        while (j < source.size() && source[j] == '=') ++j;
        if (j < source.size() && source[j] == '[') return j - i - 1;
        return std::nullopt;
    }

    // `i` is at the opening `[`. Returns the index just past the closing bracket.
    std::size_t SkipLongBracket(const std::string_view source, const std::size_t i, const std::size_t level) {
        std::string closing = "]";
        closing.append(level, '=');
        closing += ']';
        const std::size_t close = source.find(closing, i + level + 2);
        return close == std::string_view::npos ? source.size() : close + closing.size();
    }

    // `text {expression} text`: the expressions are ordinary code; each piece
    // of text between them, with its ` or brace on both sides, is skipped.
    class InterpolatedText {
    public:
        explicit InterpolatedText(const std::string_view source) : source(source) {}

        // Asked for every character outside strings and comments, in order.
        // The end of the piece of text starting at `i`, or `i` if none does.
        std::size_t Skip(std::size_t i) {
            const char c = source[i];
            const bool goesOn = c == '}' && !braces.empty() && braces.back() == 0;
            if (c != '`' && !goesOn) {
                if (!braces.empty() && c == '{') ++braces.back();
                if (!braces.empty() && c == '}') --braces.back();
                return i;
            }
            if (goesOn) braces.pop_back();
            ++i;
            while (i < source.size() && source[i] != '`' && source[i] != '{') i += source[i] == '\\' ? 2 : 1;
            if (i >= source.size()) return source.size();
            if (source[i] == '{') braces.push_back(0);
            return i + 1;
        }

    private:
        std::string_view source;
        std::vector<int> braces; // per open `text {`, how many { of the expression's own are open
    };

    // Lexes just enough Lua to find names, strings and punctuation; anything
    // the real parser would reject is still tokenized somehow and the passes
    // simply won't match, leaving the error to Lua.
    std::vector<Token> Tokenize(const std::string_view source) {
        std::vector<Token> tokens;
        std::size_t i = 0;
        const std::size_t n = source.size();
        InterpolatedText text(source);

        while (i < n) {
            const char c = source[i];

            if (const std::size_t end = text.Skip(i); end != i) {
                tokens.push_back({TokenKind::Symbol, i, end});
                i = end;
                continue;
            }

            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }

            if (c == '-' && i + 1 < n && source[i + 1] == '-') {
                if (const auto level = LongBracketLevel(source, i + 2)) i = SkipLongBracket(source, i + 2, *level);
                else {
                    const std::size_t newline = source.find('\n', i);
                    i = newline == std::string_view::npos ? n : newline;
                }
                continue;
            }

            const std::size_t begin = i;

            if (IsNameStart(c)) {
                while (i < n && IsNameChar(source[i])) ++i;
                tokens.push_back({TokenKind::Name, begin, i});
                continue;
            }

            if (IsDigit(c) || (c == '.' && i + 1 < n && IsDigit(source[i + 1]))) {
                const bool hex = c == '0' && i + 1 < n && (source[i + 1] == 'x' || source[i + 1] == 'X');
                if (hex) i += 2;
                while (i < n) {
                    const char d = source[i];
                    const bool exponent = hex ? (d == 'p' || d == 'P') : (d == 'e' || d == 'E');
                    if (exponent && i + 1 < n && (source[i + 1] == '+' || source[i + 1] == '-')) { i += 2; continue; }
                    if (IsNameChar(d) || d == '.') { ++i; continue; }
                    break;
                }
                tokens.push_back({TokenKind::Number, begin, i});
                continue;
            }

            if (c == '"' || c == '\'') {
                ++i;
                while (i < n && source[i] != c && source[i] != '\n') {
                    if (source[i] == '\\' && i + 1 < n) {
                        ++i;
                        if (source[i] == 'z') { // skips the spaces and line breaks after it
                            ++i;
                            while (i < n && std::isspace(static_cast<unsigned char>(source[i]))) ++i;
                            continue;
                        }
                        if (source[i] == '\r' && i + 1 < n && source[i + 1] == '\n') ++i;
                    }
                    ++i;
                }
                if (i < n && source[i] == c) ++i;
                tokens.push_back({TokenKind::String, begin, i});
                continue;
            }

            if (const auto level = LongBracketLevel(source, i)) {
                i = SkipLongBracket(source, i, *level);
                tokens.push_back({TokenKind::String, begin, i});
                continue;
            }

            if (source.substr(i, 3) == "...")
                i += 3;
            else {
                static constexpr std::array<std::string_view, 9> kTwoChar = {"==", "~=", "<=", ">=", "//", "..", "::", "<<", ">>"};
                const std::string_view two = source.substr(i, 2);
                i += std::ranges::find(kTwoChar, two) != kTwoChar.end() ? 2 : 1;
            }
            tokens.push_back({TokenKind::Symbol, begin, i});
        }

        return tokens;
    }

    // Luau's keywords plus `global`, which scripts may not use as a name either.
    bool IsLuaKeyword(const std::string_view word) {
        return word == "global" || LuaBindingMetadata::IsLuaKeyword(word);
    }

    // ------------------------------------------------------------------
    // Registries
    // ------------------------------------------------------------------

    // A type a declaration can name, e.g. `number` or `Rigidbody`.
    struct FieldTypeDef {
        std::string_view name;
        ScriptValueType type;
        std::string_view luaType;  // runtime usertype, for editor member completion
        int componentType = -1;    // type == Component only
        ScriptAssetKind assetKind = ScriptAssetKind::Texture; // type == Asset only
    };

    // `enum(A, B, C)`, `Key`, `Dictionary<K, V>` and `Type[]` are handled on top
    // of this table - see ReadType.
    const std::vector<FieldTypeDef>& FieldTypes() {
        static const std::vector<FieldTypeDef> types = {
            {"int",              ScriptValueType::Int,       ""},
            {"integer",          ScriptValueType::Int,       ""},
            {"number",           ScriptValueType::Float,     ""},
            {"float",            ScriptValueType::Float,     ""},
            {"bool",             ScriptValueType::Bool,      ""},
            {"boolean",          ScriptValueType::Bool,      ""},
            {"string",           ScriptValueType::String,    ""},
            {"Vector2",          ScriptValueType::Vector2,   "Vector2"},
            {"Vector3",          ScriptValueType::Vector3,   "Vector3"},
            {"Vector4",          ScriptValueType::Vector4,   "Vector4"},
            {"Entity",           ScriptValueType::Entity,    "Entity"},
            {"Behaviour",        ScriptValueType::Behaviour, "Behaviour"},
            {"Script",           ScriptValueType::Behaviour, "Behaviour"},
            {"Asset",            ScriptValueType::Asset,     ""},
            {"Texture",          ScriptValueType::Asset,     ""},
            {"FlipbookAsset",    ScriptValueType::Asset,     "",                 -1, ScriptAssetKind::Flipbook},
            {"Shader",           ScriptValueType::Asset,     "",                 -1, ScriptAssetKind::Shader},
            {"Wall",             ScriptValueType::Wall,      "Wall"},
            {"Sector",           ScriptValueType::Sector,    "Sector"},
            {"Key",              ScriptValueType::Enum,      ""},
            {"enum",             ScriptValueType::Enum,      ""},
            {"Transform",        ScriptValueType::Component, "Transform",        CMP_TRANSFORM},
            {"Sprite",           ScriptValueType::Component, "Sprite",           CMP_SPRITE},
            {"AudioSource",      ScriptValueType::Component, "AudioSource",      CMP_AUDIO_SOURCE},
            {"PlayerController", ScriptValueType::Component, "PlayerController", CMP_PLAYER_CONTROLLER},
            {"Camera",           ScriptValueType::Component, "Camera",           CMP_CAMERA},
            {"Collider",         ScriptValueType::Component, "Collider",         CMP_COLLIDER},
            {"Rigidbody",        ScriptValueType::Component, "Rigidbody",        CMP_RIGIDBODY},
            {"Model",            ScriptValueType::Component, "Model",            CMP_MODEL},
            {"Flipbook",         ScriptValueType::Component, "Flipbook",         CMP_FLIPBOOK},
            {"ModelAnimation",   ScriptValueType::Component, "ModelAnimation",   CMP_MODEL_ANIMATION},
            {"Pathfinder",       ScriptValueType::Component, "Pathfinder",       CMP_PATHFINDER},
            {"MonsterAI",        ScriptValueType::Component, "MonsterAI",        CMP_MONSTER_AI},
            {"ParticleEmitter",  ScriptValueType::Component, "ParticleEmitter",  CMP_PARTICLE_EMITTER},
            {"Light",            ScriptValueType::Component, "Light",            CMP_LIGHT},
            {"Dictionary",       ScriptValueType::Dictionary, ""},
        };
        return types;
    }

    const FieldTypeDef* FindFieldType(const std::string_view name) {
        for (const FieldTypeDef& type : FieldTypes())
            if (type.name == name) return &type;
        return nullptr;
    }

    // An attribute as written: `range(0, 100)` -> {"range", {"0", "100"}}.
    struct AttributeUse {
        std::string name;
        std::vector<std::string> arguments; // trimmed source text of each argument
        int line = 0;
    };

    // A fully parsed declaration, handed to its keyword's handler.
    struct Declaration {
        std::string keyword;
        std::vector<AttributeUse> attributes;
        ScriptFieldType type;
        std::string typeName;
        std::string name;
        ScriptValue defaultValue;
        std::string luaValue; // what `name` is assigned in the compiled Lua
        bool hidden = false;  // written `hidden public ...`
        std::string tooltip;  // from the @tooltip lines above it
        int line = 0;
    };

    // Written before `public` on a variable: `hidden public number ammo = 5`.
    // The variable stays reachable from other scripts but gets no Inspector field.
    constexpr std::string_view kHiddenKeyword = "hidden";

    // What handlers can do besides returning their Lua: report errors and
    // add to the compile result.
    class CompileContext {
    public:
        explicit CompileContext(Result& result) : result(result) {}

        void Error(const int line, std::string message) const {
            result.errors.push_back({line, std::move(message)});
        }

        Result& result;
    };

    struct FieldAttribute {
        std::string_view name;
        // Applies the attribute to a public field; reports problems through context.
        void (*apply)(const AttributeUse& use, ScriptPublicField& field, CompileContext& context);
    };

    // Attributes a public field can carry (`public <attribute>(...) Type name`).
    // None yet - add an entry here to introduce one.
    const std::vector<FieldAttribute>& FieldAttributes() {
        static const std::vector<FieldAttribute> attributes = {};
        return attributes;
    }

    const FieldAttribute* FindFieldAttribute(const std::string_view name) {
        for (const FieldAttribute& attribute : FieldAttributes())
            if (attribute.name == name) return &attribute;
        return nullptr;
    }

    bool IsReservedFieldName(const std::string& name) {
        return LuaBindingMetadata::IsEngineName(name)
            || name == LuaScriptCompiler::kVectorRefFunction
            || name == LuaScriptCompiler::kSelfParameter;
    }

    // A parsed `<keyword> function name(params)` header.
    struct FunctionDeclaration {
        std::string keyword;
        std::string name;
        std::vector<std::string> parameters; // as written, `...` included
        int line = 0;
    };

    // Shared by `public` and `expose`. `isPrivate` marks an `expose` field.
    std::string CompileField(const Declaration& declaration, const bool isPrivate, CompileContext& context) {
        Result& result = context.result;
        const std::string_view kind = isPrivate ? "exposed" : "public";

        if (IsReservedFieldName(declaration.name)) {
            context.Error(declaration.line, fmt::format("'{}' is a reserved name and can't be a {} field", declaration.name, kind));
            return {};
        }

        // Hidden fields aren't in publicFields, but every declaration is.
        const bool duplicate = std::ranges::any_of(result.declarations, [&](const LuaScriptCompiler::DeclarationInfo& info) {
            return info.name == declaration.name;
        });
        if (duplicate) {
            context.Error(declaration.line, fmt::format("{} field '{}' is declared twice", kind, declaration.name));
            return {};
        }
        if (std::ranges::find(result.publicFunctions, declaration.name) != result.publicFunctions.end()) {
            context.Error(declaration.line, fmt::format("'{}' is already a public function", declaration.name));
            return {};
        }

        if (declaration.hidden) return declaration.name + " = " + declaration.luaValue;

        ScriptPublicField field;
        field.name = declaration.name;
        static_cast<ScriptFieldType&>(field) = declaration.type;
        field.isPrivate = isPrivate;
        field.defaultValue = declaration.defaultValue;
        field.displayName = LuaScriptCompiler::DisplayNameFromIdentifier(declaration.name);
        field.tooltip = declaration.tooltip;

        for (const AttributeUse& use : declaration.attributes)
            FindFieldAttribute(use.name)->apply(use, field, context);

        result.publicFields.push_back(std::move(field));

        return declaration.name + " = " + declaration.luaValue;
    }

    // `public` - an Inspector-editable field other scripts can reach, or with
    // `hidden` one that is only reachable from scripts. Returns the Lua the
    // declaration compiles to.
    std::string CompilePublic(const Declaration& declaration, CompileContext& context) {
        return CompileField(declaration, false, context);
    }

    // `expose` - an Inspector-editable field other scripts can't reach.
    std::string CompileExpose(const Declaration& declaration, CompileContext& context) {
        return CompileField(declaration, true, context);
    }

    // `public function` - callable from other scripts as `ref:Name(...)`.
    // Returns false after reporting an error.
    bool CompilePublicFunction(const FunctionDeclaration& declaration, CompileContext& context) {
        Result& result = context.result;

        if (IsReservedFieldName(declaration.name)) {
            context.Error(declaration.line, fmt::format("'{}' is a reserved name and can't be a public function", declaration.name));
            return false;
        }
        if (std::ranges::find(result.publicFunctions, declaration.name) != result.publicFunctions.end()) {
            context.Error(declaration.line, fmt::format("public function '{}' is declared twice", declaration.name));
            return false;
        }
        if (std::ranges::find(declaration.parameters, LuaScriptCompiler::kSelfParameter) != declaration.parameters.end()) {
            context.Error(declaration.line, fmt::format("'{}' is a reserved name and can't be a parameter", LuaScriptCompiler::kSelfParameter));
            return false;
        }

        result.publicFunctions.push_back(declaration.name);
        return true;
    }

    struct DeclarationKeyword {
        std::string_view name;
        // Turns a parsed declaration into compiler output; returns the Lua
        // that replaces it (empty after reporting an error).
        std::string (*compile)(const Declaration& declaration, CompileContext& context);
        bool allowsAttributes;
        // Accepts `<keyword> function name(...)`, which compiles to a function
        // with the hidden handle parameter whose same-script calls pass nil
        // for it. nullptr: the keyword can't be used on functions.
        bool (*compileFunction)(const FunctionDeclaration& declaration, CompileContext& context) = nullptr;
    };

    // Every declaration keyword. Add an entry here to introduce one.
    const std::vector<DeclarationKeyword>& DeclarationKeywords() {
        static const std::vector<DeclarationKeyword> keywords = {
            {"public", CompilePublic, true, CompilePublicFunction},
            {"expose", CompileExpose, true},
        };
        return keywords;
    }

    const DeclarationKeyword* FindDeclarationKeyword(const std::string_view name) {
        for (const DeclarationKeyword& keyword : DeclarationKeywords())
            if (keyword.name == name) return &keyword;
        return nullptr;
    }

    const std::vector<ScriptEnumOption>& KeyOptions() {
        static const std::vector<ScriptEnumOption> options = LuaScriptSystem::KeyEnumOptions();
        return options;
    }

    bool IsContainer(const ScriptFieldType& type) { return type.type == ScriptValueType::List || type.type == ScriptValueType::Dictionary; }

    // The type as one writes it, without an enum's options.
    std::string WrittenType(const ScriptFieldType& type) {
        if (type.type == ScriptValueType::List) return WrittenType(type.arguments[0]) + "[]";
        if (type.type == ScriptValueType::Dictionary)
            return "Dictionary<" + WrittenType(type.arguments[0]) + ", " + WrittenType(type.arguments[1]) + ">";
        return type.typeName;
    }

    // What a string literal stands for, as Luau reads it.
    std::string UnquoteString(const std::string_view literal) {
        std::string text;

        if (literal.starts_with('[')) {
            const std::size_t open = literal.find('[', 1) + 1;
            const std::size_t level = open - 2;
            for (const char c : literal.substr(open, literal.size() - open - level - 2)) if (c != '\r') text += c;
            if (text.starts_with('\n')) text.erase(0, 1); // Lua drops a first newline
            return text;
        }

        const std::string_view body = literal.substr(1, literal.size() - 2);
        const auto hexDigits = [&](std::size_t& i, const std::size_t most) {
            std::uint32_t value = 0;
            for (std::size_t count = 0; count < most && i < body.size() && std::isxdigit(static_cast<unsigned char>(body[i])); ++count, ++i)
                value = value * 16 + static_cast<std::uint32_t>(IsDigit(body[i]) ? body[i] - '0' : (body[i] | 0x20) - 'a' + 10);
            return value;
        };

        for (std::size_t i = 0; i < body.size();) {
            const char c = body[i++];
            if (c != '\\' || i == body.size()) { text += c; continue; }

            switch (const char escaped = body[i++]) {
                case 'n': text += '\n'; break;
                case 't': text += '\t'; break;
                case 'r': text += '\r'; break;
                case 'a': text += '\a'; break;
                case 'b': text += '\b'; break;
                case 'f': text += '\f'; break;
                case 'v': text += '\v'; break;
                case 'z': while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i; break;
                case 'x': text += static_cast<char>(hexDigits(i, 2)); break;
                case 'u': {
                    if (i < body.size() && body[i] == '{') ++i;
                    const std::uint32_t code = hexDigits(i, 8);
                    if (i < body.size() && body[i] == '}') ++i;
                    const auto tail = [&](const int shift) { text += static_cast<char>(0x80 | ((code >> shift) & 0x3F)); };
                    if (code < 0x80) text += static_cast<char>(code);
                    else if (code < 0x800) { text += static_cast<char>(0xC0 | (code >> 6)); tail(0); }
                    else if (code < 0x10000) { text += static_cast<char>(0xE0 | (code >> 12)); tail(6); tail(0); }
                    else { text += static_cast<char>(0xF0 | ((code >> 18) & 0x07)); tail(12); tail(6); tail(0); }
                    break;
                }
                case '\r':
                    if (i < body.size() && body[i] == '\n') ++i;
                    text += '\n';
                    break;
                default:
                    if (!IsDigit(escaped)) { text += escaped; break; } // \\ \" \' and a line break
                    int code = escaped - '0';
                    for (int count = 1; count < 3 && i < body.size() && IsDigit(body[i]); ++count) code = code * 10 + (body[i++] - '0');
                    text += static_cast<char>(code);
            }
        }
        return text;
    }

    // A number as Luau writes them: 1_000, 0xFF, 0b101, 1e3.
    std::optional<double> ParseNumber(std::string text) {
        std::erase(text, '_');
        const bool negative = text.starts_with('-');
        if (negative) text.erase(0, 1);
        if (text.empty() || !(IsDigit(text.front()) || text.front() == '.')) return std::nullopt;

        char* end = nullptr;
        const bool binary = text.starts_with("0b") || text.starts_with("0B");
        const double value = binary ? static_cast<double>(std::strtoull(text.c_str() + 2, &end, 2)) : std::strtod(text.c_str(), &end);
        if (end != text.c_str() + text.size() || (binary && text.size() == 2)) return std::nullopt;
        return negative ? -value : value;
    }

    // One `@tooltip "text"` line.
    struct TooltipLine {
        int line = 0;
        std::string text;
    };

    // ------------------------------------------------------------------
    // Compiler
    // ------------------------------------------------------------------

    class Compiler {
    public:
        explicit Compiler(const std::string_view source, std::vector<TooltipLine> tooltipLines = {})
            : source(source), tokens(Tokenize(source)), tooltipLines(std::move(tooltipLines)) {
            MatchBrackets();
            FindIfExpressions();
            ComputeLineStarts();
            ComputeTopLevel();
        }

        // The source as one type and nothing else.
        [[nodiscard]] std::optional<ScriptFieldType> WholeType() const {
            ScriptFieldType type;
            std::size_t i = 0;
            if (ReadType(i, type) || i != tokens.size()) return std::nullopt;
            return type;
        }

        Result Run() {
            Result result;
            CompileContext context(result);

            CompileClasses(context);
            AttachTooltips(context);

            // Function declarations first, so calls above a definition are
            // rewritten too.
            for (const bool functions : {true, false}) {
                for (std::size_t i = 0; i < tokens.size(); ++i) {
                    if (tokens[i].kind != TokenKind::Name) continue;
                    if (inClass[i]) continue; // CompileClasses reported these
                    if (Text(i) == kHiddenKeyword) {
                        if (!functions) CheckHidden(i, context);
                        continue;
                    }
                    const DeclarationKeyword* keyword = FindDeclarationKeyword(Text(i));
                    if (keyword == nullptr) continue;
                    if (i > 0 && (IsSymbol(i - 1, ".") || IsSymbol(i - 1, ":"))) continue; // `obj.public` is a field access

                    const bool function = IsWord(i + 1, "function") || (IsWord(i + 1, "local") && IsWord(i + 2, "function"));
                    if (function != functions) continue;

                    if (function) CompileFunctionDeclaration(i, *keyword, context);
                    else CompileDeclaration(i, *keyword, context);
                }
            }

            CompilePublicFunctionUses(context);
            CompileInvokedMethods();
            CompileNew(context);
            CompileVectorAssignments();

            result.luaSource = ApplyEdits();
            std::ranges::stable_sort(result.errors, {}, &Diagnostic::line);
            return result;
        }

    private:
        struct Edit {
            std::size_t begin;
            std::size_t end; // == begin for a pure insertion
            std::string text;
        };

        static constexpr std::size_t npos = static_cast<std::size_t>(-1);

        std::string_view source;
        std::vector<Token> tokens;
        std::vector<std::size_t> match;      // matching bracket index, or npos
        std::vector<std::size_t> lineStarts; // source offset of each line
        std::vector<bool> ifExpression;       // an `if` that is a value, without `end`
        std::vector<TooltipLine> tooltipLines;
        std::unordered_map<std::size_t, std::string> tooltips; // by the first token of the declaration they're above
        std::vector<bool> topLevel;          // token sits outside every block and bracket
        std::vector<Edit> edits;
        std::vector<std::size_t> declaredFunctions; // name token of each compiled function declaration
        std::vector<std::size_t> classHeaders;      // the `class` token of each class
        std::vector<bool> inClass;                  // token sits in a class, header and `end` included

        // -- token helpers -------------------------------------------------

        [[nodiscard]] std::string_view Text(const std::size_t i) const {
            return source.substr(tokens[i].begin, tokens[i].end - tokens[i].begin);
        }

        [[nodiscard]] std::string_view Span(const std::size_t first, const std::size_t last) const {
            return source.substr(tokens[first].begin, tokens[last].end - tokens[first].begin);
        }

        [[nodiscard]] int LineOf(const std::size_t i) const {
            const std::size_t offset = i < tokens.size() ? tokens[i].begin : source.size();
            return static_cast<int>(std::ranges::upper_bound(lineStarts, offset) - lineStarts.begin());
        }

        [[nodiscard]] bool IsSymbol(const std::size_t i, const std::string_view symbol) const {
            return i < tokens.size() && tokens[i].kind == TokenKind::Symbol && Text(i) == symbol;
        }

        [[nodiscard]] bool IsWord(const std::size_t i, const std::string_view word) const {
            return i < tokens.size() && tokens[i].kind == TokenKind::Name && Text(i) == word;
        }

        [[nodiscard]] bool IsOpenBracket(const std::size_t i) const {
            return IsSymbol(i, "(") || IsSymbol(i, "[") || IsSymbol(i, "{");
        }

        [[nodiscard]] bool IsPlainName(const std::size_t i) const {
            return i < tokens.size() && tokens[i].kind == TokenKind::Name && !IsLuaKeyword(Text(i));
        }

        void MatchBrackets() {
            match.assign(tokens.size(), npos);
            std::vector<std::size_t> stack;
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if (tokens[i].kind != TokenKind::Symbol) continue;
                const std::string_view t = Text(i);
                if (t == "(" || t == "[" || t == "{") {
                    stack.push_back(i);
                } else if (t == ")" || t == "]" || t == "}") {
                    if (stack.empty()) continue;
                    const std::size_t open = stack.back();
                    stack.pop_back();
                    match[open] = i;
                    match[i] = open;
                }
            }
        }

        // Luau's `local x = if a then b else c` is a value with no `end`, unlike
        // the statement. It stands where a value is expected.
        void FindIfExpressions() {
            enum class Part { Condition, Then, Else };
            struct Block {
                bool isIf = false;
                bool expression = false;
                Part part = Part::Condition;
            };
            static constexpr std::string_view kBeforeValue[] = {
                "=", "(", ",", "{", "[", "+", "-", "*", "/", "//", "%", "^", "..", "==", "~=", "<", ">", "<=", ">=", "#",
                "return", "and", "or"
            };

            ifExpression.assign(tokens.size(), false);
            std::vector<Block> blocks;
            const auto dropFinishedExpressions = [&] {
                while (!blocks.empty() && blocks.back().expression && blocks.back().part == Part::Else) blocks.pop_back();
            };

            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if (tokens[i].kind != TokenKind::Name) continue;
                const std::string_view t = Text(i);

                if (t == "if") {
                    bool expression = false;
                    if (i > 0) {
                        const std::string_view before = Text(i - 1);
                        if (before == "then" || before == "else") expression = !blocks.empty() && blocks.back().expression;
                        else expression = before == "not" || before == "elseif" || before == "until" || before == "while" || before == "in" || before == "if"
                            || (tokens[i - 1].kind == TokenKind::Symbol && before.size() > 1 && before.back() == '{') // `text {if a then b else c}`
                            || (tokens[i - 1].kind != TokenKind::String && std::ranges::find(kBeforeValue, before) != std::end(kBeforeValue));
                    }
                    ifExpression[i] = expression;
                    blocks.push_back({true, expression, Part::Condition});
                }
                else if (t == "function" || t == "do" || t == "repeat") {
                    if (!IsAbstractFunction(i)) blocks.push_back({});
                }
                else if (t == "then") {
                    dropFinishedExpressions();
                    if (!blocks.empty()) blocks.back().part = Part::Then;
                }
                else if (t == "elseif" || t == "else") {
                    dropFinishedExpressions();
                    if (!blocks.empty()) blocks.back().part = t == "else" ? Part::Else : Part::Condition;
                }
                else if (t == "end" || t == "until") {
                    while (!blocks.empty() && blocks.back().expression) blocks.pop_back();
                    if (!blocks.empty()) blocks.pop_back();
                }
            }
        }

        // `function`, `do`, `repeat` or an `if` that has an `end`.
        [[nodiscard]] bool OpensBlock(const std::size_t i) const {
            if (tokens[i].kind != TokenKind::Name) return false;
            const std::string_view t = Text(i);
            return t == "function" || t == "do" || t == "repeat" || (t == "if" && !ifExpression[i]);
        }

        void ComputeLineStarts() {
            lineStarts.push_back(0);
            for (std::size_t i = 0; i < source.size(); ++i)
                if (source[i] == '\n') lineStarts.push_back(i + 1);
        }

        // Block openers are `function`, `do` (also ending `while`/`for`
        // headers), `if` and `repeat`, plus a class header at the top level;
        // `end` and `until` close them.
        void ComputeTopLevel() {
            topLevel.assign(tokens.size(), false);
            int blocks = 0;
            int brackets = 0;

            for (std::size_t i = 0; i < tokens.size(); ++i) {
                const std::string_view t = Text(i);

                if (tokens[i].kind == TokenKind::Symbol) {
                    if (t == "(" || t == "[" || t == "{") ++brackets;
                    else if (t == ")" || t == "]" || t == "}") brackets = std::max(0, brackets - 1);
                } else if (tokens[i].kind == TokenKind::Name) {
                    if (t == "end" || t == "until") blocks = std::max(0, blocks - 1);
                }

                topLevel[i] = blocks == 0 && brackets == 0;

                if (topLevel[i] && IsClassHeader(i)) {
                    classHeaders.push_back(i);
                    ++blocks;
                    continue;
                }

                if (OpensBlock(i) && !IsAbstractFunction(i)) ++blocks;
            }
        }

        // `abstract function` on one line: a method without a body (or `end`).
        [[nodiscard]] bool IsAbstractFunction(const std::size_t functionIndex) const {
            return IsWord(functionIndex, "function") && functionIndex > 0 && IsWord(functionIndex - 1, "abstract")
                && LineOf(functionIndex - 1) == LineOf(functionIndex);
        }

        // `class Name` starting a statement, both words on one line. Any other
        // `class` is an ordinary name, as it always was.
        [[nodiscard]] bool IsClassHeader(const std::size_t i) const {
            if (!IsWord(i, "class") || !IsPlainName(i + 1) || LineOf(i + 1) != LineOf(i)) return false;
            if (i == 0) return true;

            // What the statement before it can end with.
            const std::size_t previous = i - 1;
            switch (tokens[previous].kind) {
                case TokenKind::String:
                case TokenKind::Number:
                    return true;
                case TokenKind::Symbol:
                    return IsSymbol(previous, ")") || IsSymbol(previous, "]") || IsSymbol(previous, "}")
                        || IsSymbol(previous, ";") || IsSymbol(previous, "...");
                case TokenKind::Name: {
                    const std::string_view word = Text(previous);
                    return word == "end" || word == "true" || word == "false" || word == "nil" || !IsLuaKeyword(word);
                }
            }
            return false;
        }

        // The `end`/`until` closing the block `opener` opens, or npos.
        [[nodiscard]] std::size_t BlockEnd(const std::size_t opener) const {
            int depth = 0;
            for (std::size_t i = opener; i < tokens.size(); ++i) {
                if (tokens[i].kind != TokenKind::Name) continue;
                const std::string_view t = Text(i);
                if (OpensBlock(i)) {
                    if (i == opener || !IsAbstractFunction(i)) ++depth;
                }
                else if ((t == "end" || t == "until") && --depth == 0) return i;
            }
            return npos;
        }

        // Replaces source[begin, end) with `text`, keeping the replaced
        // range's newlines so every later line keeps its number.
        void Replace(const std::size_t begin, const std::size_t end, std::string text) {
            text.append(static_cast<std::size_t>(std::ranges::count(source.substr(begin, end - begin), '\n')), '\n');
            edits.push_back({begin, end, std::move(text)});
        }

        std::string ApplyEdits() {
            std::ranges::stable_sort(edits, {}, &Edit::begin);

            std::string output;
            output.reserve(source.size() + edits.size() * 8);
            std::size_t cursor = 0;
            for (const Edit& edit : edits) {
                output.append(source.substr(cursor, edit.begin - cursor));
                output += edit.text;
                cursor = edit.end;
            }
            output.append(source.substr(cursor));
            return output;
        }

        // `( a, b, c )` at `open` -> {"a", "b", "c"} (each argument's trimmed text).
        [[nodiscard]] std::vector<std::string> Arguments(const std::size_t open) const {
            std::vector<std::string> arguments;
            const std::size_t close = match[open];
            std::size_t first = open + 1;

            for (std::size_t i = open + 1; i <= close; ++i) {
                if (IsOpenBracket(i) && match[i] != npos) { i = match[i]; continue; }
                if (i != close && !IsSymbol(i, ",")) continue;
                if (i > first) arguments.emplace_back(Span(first, i - 1));
                else if (i != close || !arguments.empty()) arguments.emplace_back();
                first = i + 1;
            }
            return arguments;
        }

        // -- classes -----------------------------------------------------------

        [[nodiscard]] int LineOfOffset(const std::size_t offset) const {
            return static_cast<int>(std::ranges::upper_bound(lineStarts, offset) - lineStarts.begin());
        }

        // The first token on a later line than `i`'s, or `limit`.
        [[nodiscard]] std::size_t NextLine(const std::size_t i, const std::size_t limit) const {
            std::size_t j = i + 1;
            while (j < limit && LineOf(j) == LineOf(i)) ++j;
            return j;
        }

        // Last token of a field's default starting at `first`: the rest of the
        // line, where a bracket or an inline function may run on to later lines.
        [[nodiscard]] std::size_t DefaultEnd(const std::size_t first) const {
            std::size_t last = first;
            std::size_t j = first;
            while (j < tokens.size()) {
                if (j > first && LineOf(j) != LineOfOffset(tokens[last].end - 1)) break;
                if (j > first && (IsWord(j, "end") || (IsWord(j, "function") && IsPlainName(j + 1)))) break;

                if (IsOpenBracket(j) && match[j] != npos) last = match[j];
                else if (IsWord(j, "function")) {
                    const std::size_t end = BlockEnd(j);
                    last = end == npos ? j : end;
                } else last = j;
                j = last + 1;
            }
            return last;
        }

        static bool IsClassMetamethod(const std::string_view name) {
            static constexpr std::array<std::string_view, 14> kNames = {
                "__tostring", "__eq", "__lt", "__le", "__add", "__sub", "__mul", "__div",
                "__mod", "__pow", "__unm", "__idiv", "__concat", "__len"
            };
            return std::ranges::find(kNames, name) != kNames.end();
        }

        static bool IsReservedClassName(const std::string& name) {
            static const std::unordered_set<std::string_view> kNames = {
                "class", "inherits", "new", "super", "self", "entity", "sector", "Global", "_G", "_VERSION",
                "print", "type", "pairs", "ipairs", "next", "select", "tostring", "tonumber", "error", "assert",
                "pcall", "xpcall", "rawget", "rawset", "rawequal", "rawlen", "setmetatable", "getmetatable",
                "load", "collectgarbage", "warn", "math", "string", "table", "utf8", "coroutine"
            };
            return kNames.contains(name) || name.starts_with("__") || IsReservedFieldName(name);
        }

        void CompileClasses(CompileContext& context) {
            inClass.assign(tokens.size(), false);
            for (const std::size_t header : classHeaders) CompileClass(header, context);
        }

        void CompileClass(const std::size_t header, CompileContext& context) {
            LuaScriptCompiler::ClassInfo info;
            info.name = std::string(Text(header + 1));
            info.line = LineOf(header);

            // `abstract class Name`, both on one line.
            std::size_t start = header;
            if (header > 0 && IsWord(header - 1, "abstract") && LineOf(header - 1) == info.line) {
                info.isAbstract = true;
                start = header - 1;
            }

            std::size_t bodyStart = header + 2;
            if (IsWord(bodyStart, "inherits")) {
                if (!IsPlainName(bodyStart + 1)) {
                    context.Error(LineOf(bodyStart), "expected a class name after 'inherits'");
                } else {
                    info.base = std::string(Text(bodyStart + 1));
                    bodyStart += 2;
                }
            }

            if (IsReservedClassName(info.name))
                context.Error(info.line, fmt::format("'{}' is a reserved name and can't be a class name", info.name));
            if (info.base == info.name)
                context.Error(info.line, fmt::format("class {} can't inherit itself", info.name));
            if (std::ranges::any_of(context.result.classes, [&](const auto& other) { return other.name == info.name; }))
                context.Error(info.line, fmt::format("class {} is declared twice", info.name));

            // Members, up to the `end` closing the class.
            std::size_t classEnd = npos;
            std::size_t i = bodyStart;
            while (i < tokens.size()) {
                if (IsWord(i, "end")) {
                    classEnd = i;
                    break;
                }
                if (IsSymbol(i, ";")) {
                    ++i;
                    continue;
                }
                if (IsWord(i, "function")) {
                    const std::size_t end = CompileMethod(i, info, context);
                    if (end == npos) break;
                    i = end + 1;
                    continue;
                }
                if (IsWord(i, "abstract") || IsWord(i, "override")) {
                    if (!IsWord(i + 1, "function") || LineOf(i + 1) != LineOf(i)) {
                        context.Error(LineOf(i), fmt::format("'{}' goes before a method: {} function Name(...)", Text(i), Text(i)));
                        i = NextLine(i, tokens.size());
                        continue;
                    }
                    const std::size_t end = IsWord(i, "abstract") ? CompileAbstractMethod(i, info, context)
                                                                  : CompileMethod(i + 1, info, context, i);
                    if (end == npos) break;
                    i = end + 1;
                    continue;
                }
                if (IsWord(i, "public") || IsWord(i, "expose") || IsWord(i, "hidden")) {
                    context.Error(LineOf(i), fmt::format("'{}' isn't used in a class - every class field and method is public already", Text(i)));
                    i = NextLine(i, tokens.size());
                    continue;
                }
                if (const std::size_t name = TypeEnd(i) + 1; IsPlainName(i) && IsPlainName(name) && LineOf(name) == LineOf(i)) {
                    i = CompileField(i, name, info, context) + 1;
                    continue;
                }

                context.Error(LineOf(i), fmt::format(
                    "only fields (Type name = value) and methods (function Name(...) ... end) can be inside class {}", info.name));
                i = NextLine(i, tokens.size());
            }

            const std::size_t last = classEnd == npos ? tokens.size() - 1 : classEnd;
            for (std::size_t t = start; t <= last && t < tokens.size(); ++t) inClass[t] = true;

            if (classEnd == npos) {
                context.Error(info.line, fmt::format("class {} has no matching 'end'", info.name));
                return;
            }
            info.endLine = LineOf(classEnd);

            const std::string arguments = fmt::format("\"{}\", {}, {}", info.name,
                                                info.base.empty() ? std::string("nil") : fmt::format("\"{}\"", info.base),
                                                info.isAbstract ? "true" : "nil");
            Replace(tokens[start].begin, tokens[bodyStart - 1].end, fmt::format(
                "do local __class, __base, __super, __field, __abstract, __override = {}({})",
                LuaScriptCompiler::kClassBeginFunction, arguments));
            Replace(tokens[classEnd].begin, tokens[classEnd].end, fmt::format("{}(__class) end", LuaScriptCompiler::kClassEndFunction));

            context.result.classes.push_back(std::move(info));
        }

        [[nodiscard]] bool IsMemberNameTaken(const LuaScriptCompiler::ClassInfo& info, const std::string& name) const {
            return std::ranges::any_of(info.fields, [&](const auto& f) { return f.name == name; })
                || std::ranges::any_of(info.methods, [&](const auto& m) { return m.name == name; });
        }

        // The last token of a class field's type at `i`: past a dictionary's
        // <...> and a list's []. The types in it can be classes, so they aren't checked.
        [[nodiscard]] std::size_t TypeEnd(const std::size_t i) const {
            std::size_t last = i;
            if (IsWord(i, "Dictionary") && IsSymbol(i + 1, "<")) {
                int depth = 0;
                for (std::size_t j = i + 1; j < tokens.size() && LineOf(j) == LineOf(i); ++j) {
                    if (IsSymbol(j, "<")) ++depth;
                    else if (IsSymbol(j, ">")) --depth;
                    else if (IsSymbol(j, ">>")) depth -= 2;
                    if (depth > 0) continue;
                    last = j;
                    break;
                }
            }
            while (IsSymbol(last + 1, "[") && IsSymbol(last + 2, "]")) last += 2;
            return last;
        }

        // `Type name [= default]` at `typeIndex`. Returns its last token.
        std::size_t CompileField(const std::size_t typeIndex, const std::size_t nameIndex, LuaScriptCompiler::ClassInfo& info, CompileContext& context) {
            const int line = LineOf(typeIndex);
            const std::string typeName(Span(typeIndex, nameIndex - 1));
            const bool isContainer = nameIndex > typeIndex + 1;
            const std::string name(Text(nameIndex));

            std::size_t last = nameIndex;
            std::size_t first = npos; // first token of the default
            if (IsSymbol(nameIndex + 1, "=")) {
                if (nameIndex + 2 >= tokens.size() || LineOf(nameIndex + 2) != LineOf(nameIndex + 1)) {
                    context.Error(line, fmt::format("expected a value after '{} ='", name));
                    return nameIndex + 1;
                }
                first = nameIndex + 2;
                last = DefaultEnd(first);
            }

            if (typeName == "enum") {
                context.Error(line, "enum fields aren't supported in classes - use int");
                return last;
            }
            if (name.starts_with("__")) {
                context.Error(line, fmt::format("'{}' is a reserved name - class members can't start with __", name));
                return last;
            }
            if (IsMemberNameTaken(info, name)) {
                context.Error(line, fmt::format("class {} already has a member called '{}'", info.name, name));
                return last;
            }
            info.fields.push_back({typeName, name, line});

            const FieldTypeDef* type = FindFieldType(typeName);
            const ScriptValueType valueType = type != nullptr && !isContainer ? type->type : ScriptValueType::Entity; // Entity: "anything nil by default"

            if (first == npos) {
                std::string value;
                switch (valueType) {
                    case ScriptValueType::Int:
                    case ScriptValueType::Enum:    value = "0"; break;
                    case ScriptValueType::Float:   value = "0"; break;
                    case ScriptValueType::Bool:    value = "false"; break;
                    case ScriptValueType::String:  value = "\"\""; break;
                    case ScriptValueType::Vector2: value = "nil, function() return Vector2(0, 0) end"; break;
                    case ScriptValueType::Vector3: value = "nil, function() return Vector3(0, 0, 0) end"; break;
                    case ScriptValueType::Vector4: value = "nil, function() return Vector4(0, 0, 0, 0) end"; break;
                    default: break; // nil
                }
                if (isContainer) value = "nil, function() return {} end";
                Replace(tokens[typeIndex].begin, tokens[nameIndex].end,
                        value.empty() ? std::string() : fmt::format("__field(\"{}\", {})", name, value));
                return last;
            }

            // A plain literal is stored as it is; anything else is run for each object.
            const bool negative = IsSymbol(first, "-") && last == first + 1 && tokens[last].kind == TokenKind::Number;
            const std::size_t valueIndex = negative ? last : first;
            const bool single = last == valueIndex;
            const TokenKind kind = tokens[valueIndex].kind;
            const std::string_view word = Text(valueIndex);
            const bool isNumber = single && kind == TokenKind::Number;
            const bool isString = single && !negative && kind == TokenKind::String;
            const bool isBool = single && !negative && (word == "true" || word == "false");
            const bool isNil = single && !negative && word == "nil";
            const bool literal = isNumber || isString || isBool || isNil;

            if (literal && !isNil) {
                std::string expected;
                switch (valueType) {
                    case ScriptValueType::Int:
                    case ScriptValueType::Float:  if (!isNumber) expected = "a number"; break;
                    case ScriptValueType::Bool:   if (!isBool) expected = "true or false"; break;
                    case ScriptValueType::String: if (!isString) expected = "a string"; break;
                    case ScriptValueType::Enum:   if (!isNumber) expected = "a key such as Key.E"; break;
                    default:
                        if (typeName != "any") expected = fmt::format("a {} (or nil)", typeName);
                        break;
                }
                if (!expected.empty()) {
                    context.Error(line, fmt::format("the default value of '{}' must be {}", name, expected));
                    return last;
                }
            }

            if (literal) {
                Replace(tokens[typeIndex].begin, tokens[first].begin, fmt::format("__field(\"{}\", ", name));
                edits.push_back({tokens[last].end, tokens[last].end, ")"});
            } else {
                Replace(tokens[typeIndex].begin, tokens[first].begin, fmt::format("__field(\"{}\", nil, function(self) return ", name));
                edits.push_back({tokens[last].end, tokens[last].end, " end)"});
            }
            return last;
        }

        // `function Name(params) ... end` at `functionIndex`. Returns its
        // `end`, or npos when it has none (the class can't go on).
        std::size_t CompileMethod(const std::size_t functionIndex, LuaScriptCompiler::ClassInfo& info, CompileContext& context,
                                  const std::size_t overrideIndex = npos) {
            const int line = LineOf(functionIndex);
            const std::size_t end = BlockEnd(functionIndex);
            if (end == npos) {
                context.Error(line, "this function has no matching 'end'");
                return npos;
            }

            const std::size_t nameIndex = functionIndex + 1;
            if (!IsPlainName(nameIndex)) {
                context.Error(line, "expected a method name after 'function'");
                return end;
            }
            if (IsSymbol(nameIndex + 1, ".") || IsSymbol(nameIndex + 1, ":")) {
                context.Error(line, "inside a class, methods are written function Name(...) - no '.' or ':', self is there already");
                return end;
            }
            const std::size_t open = nameIndex + 1;
            if (!IsSymbol(open, "(") || match[open] == npos) {
                context.Error(line, fmt::format("expected '(' after '{}'", Text(nameIndex)));
                return end;
            }

            const std::string name(Text(nameIndex));
            const bool constructor = name == info.name;
            LuaScriptCompiler::ClassMethodInfo method{name, Arguments(open), line};
            method.isOverride = overrideIndex != npos;

            if (method.isOverride) {
                if (constructor) {
                    context.Error(line, "a constructor can't be 'override' - it calls its parent's with super(...)");
                    return end;
                }
                if (info.base.empty()) {
                    context.Error(line, fmt::format("class {} doesn't inherit another class, so {} has nothing to override", info.name, name));
                    return end;
                }
            }

            if (name.starts_with("__") && !IsClassMetamethod(name)) {
                context.Error(line, fmt::format("'{}' is a reserved name - class members can't start with __ (apart from metamethods like __tostring)", name));
                return end;
            }
            if (std::ranges::find(method.parameters, "self") != method.parameters.end()) {
                context.Error(line, "'self' is already there in a method - leave it out of the parameters");
                return end;
            }
            if (IsMemberNameTaken(info, name)) {
                context.Error(line, constructor
                    ? fmt::format("class {} has two constructors - a class can only have one", info.name)
                    : fmt::format("class {} already has a member called '{}'", info.name, name));
                return end;
            }

            const std::size_t bodyFirst = match[open] + 1;
            bool callsSuper = false;

            for (std::size_t t = bodyFirst; t < end; ++t) {
                if (!IsWord(t, "super")) continue;
                if (IsSymbol(t - 1, ".") || IsSymbol(t - 1, ":") || IsSymbol(t - 1, "::") || IsWord(t - 1, "goto")) continue;

                if (IsSymbol(t + 1, "(") && match[t + 1] != npos) {
                    if (!constructor) {
                        context.Error(LineOf(t), fmt::format("super(...) calls the parent constructor, so it can only be used in the constructor (function {})", info.name));
                        continue;
                    }
                    if (info.base.empty()) {
                        context.Error(LineOf(t), fmt::format("class {} doesn't inherit another class, so there's no super(...) to call", info.name));
                        continue;
                    }
                    callsSuper = true;
                    edits.push_back({tokens[t].begin, tokens[t].end, "__super"});
                    edits.push_back({tokens[t + 1].end, tokens[t + 1].end, match[t + 1] == t + 2 ? "self" : "self, "});
                    continue;
                }

                if (IsSymbol(t + 1, ".") || IsSymbol(t + 1, ":")) {
                    const bool call = IsPlainName(t + 2) && IsSymbol(t + 3, "(") && match[t + 3] != npos;
                    if (!call) {
                        context.Error(LineOf(t), "super.Name can only be called: super.Name(...)");
                        continue;
                    }
                    if (info.base.empty()) {
                        context.Error(LineOf(t), fmt::format("class {} doesn't inherit another class, so there's no super.{}", info.name, Text(t + 2)));
                        continue;
                    }
                    edits.push_back({tokens[t].begin, tokens[t + 1].end, "__base."});
                    edits.push_back({tokens[t + 3].end, tokens[t + 3].end, match[t + 3] == t + 4 ? "self" : "self, "});
                }
                // Any other `super` is an ordinary name (a local, say).
            }

            // Checked when the classes load: a parent must have it.
            if (method.isOverride)
                Replace(tokens[overrideIndex].begin, tokens[overrideIndex].end, fmt::format("__override(\"{}\")", name));

            if (constructor) {
                Replace(tokens[nameIndex].begin, tokens[nameIndex].end, "__class:__ctor");
                // Like Java: no super(...) of its own means super() first.
                if (!callsSuper && !info.base.empty())
                    edits.push_back({tokens[match[open]].end, tokens[match[open]].end, " __super(self)"});
            } else {
                edits.push_back({tokens[nameIndex].begin, tokens[nameIndex].begin, "__class:"});
            }

            info.methods.push_back(std::move(method));
            return end;
        }

        // `abstract function Name(params)` at `abstractIndex`: no body, no
        // `end`. Becomes `__abstract("Name")`. Returns its last token, or
        // npos when the class can't go on.
        std::size_t CompileAbstractMethod(const std::size_t abstractIndex, LuaScriptCompiler::ClassInfo& info, CompileContext& context) {
            const std::size_t functionIndex = abstractIndex + 1;
            const std::size_t nameIndex = functionIndex + 1;
            const int line = LineOf(abstractIndex);

            if (!IsPlainName(nameIndex) || !IsSymbol(nameIndex + 1, "(") || match[nameIndex + 1] == npos) {
                context.Error(line, "expected abstract function Name(...)");
                return NextLine(abstractIndex, tokens.size()) - 1;
            }
            const std::size_t close = match[nameIndex + 1];
            const std::string name(Text(nameIndex));

            // Code after it: the user wrote a body. Skip it with its `end`.
            const std::size_t next = close + 1;
            const bool memberFollows = next >= tokens.size() || IsWord(next, "end") || IsWord(next, "function")
                || IsWord(next, "abstract") || IsWord(next, "override") || IsSymbol(next, ";")
                || IsWord(next, "public") || IsWord(next, "expose") || IsWord(next, "hidden")
                || (IsPlainName(next) && IsPlainName(next + 1) && LineOf(next + 1) == LineOf(next));
            if (!memberFollows) {
                context.Error(line, fmt::format("abstract function {} can't have a body - subclasses write it. Remove its code and its 'end'", name));
                return BlockEnd(functionIndex);
            }

            LuaScriptCompiler::ClassMethodInfo method{name, Arguments(nameIndex + 1), line};
            method.isAbstract = true;

            if (!info.isAbstract) {
                context.Error(line, fmt::format("class {} has an abstract function, so it must be abstract too: abstract class {}", info.name, info.name));
                return close;
            }
            if (name == info.name) {
                context.Error(line, "a constructor can't be abstract");
                return close;
            }
            if (name.starts_with("__")) {
                context.Error(line, fmt::format("'{}' is a reserved name - class members can't start with __", name));
                return close;
            }
            if (std::ranges::find(method.parameters, "self") != method.parameters.end()) {
                context.Error(line, "'self' is already there in a method - leave it out of the parameters");
                return close;
            }
            if (IsMemberNameTaken(info, name)) {
                context.Error(line, fmt::format("class {} already has a member called '{}'", info.name, name));
                return close;
            }

            Replace(tokens[abstractIndex].begin, tokens[close].end, fmt::format("__abstract(\"{}\")", name));
            info.methods.push_back(std::move(method));
            return close;
        }

        // `new Name(args)` -> `__new("Name", args)`. Both words on one line;
        // `new` stays an ordinary name everywhere else.
        void CompileNew(CompileContext& context) {
            for (std::size_t i = 0; i + 2 < tokens.size(); ++i) {
                if (!IsWord(i, "new") || !IsPlainName(i + 1) || LineOf(i + 1) != LineOf(i)) continue;
                if (!IsSymbol(i + 2, "(") || match[i + 2] == npos) continue;
                if (i > 0 && (IsSymbol(i - 1, ".") || IsSymbol(i - 1, ":") || IsSymbol(i - 1, "::")
                              || IsWord(i - 1, "function") || IsWord(i - 1, "local") || IsWord(i - 1, "goto"))) continue;

                // Abstract classes from other scripts are refused when `new` runs.
                const auto declared = std::ranges::find(context.result.classes, Text(i + 1), &LuaScriptCompiler::ClassInfo::name);
                if (declared != context.result.classes.end() && declared->isAbstract)
                    context.Error(LineOf(i), fmt::format("{} is abstract - make an object of a class that inherits it", declared->name));

                Replace(tokens[i].begin, tokens[i + 1].end, fmt::format("{}(\"{}\"", LuaScriptCompiler::kNewFunction, Text(i + 1)));
                edits.push_back({tokens[i + 2].begin, tokens[i + 2].end, match[i + 2] == i + 3 ? "" : ", "});
            }
        }

        // -- declarations ------------------------------------------------------

        // Top level only, and never after `local`/`global`. `what` is
        // "variables" or "functions", for the message.
        bool CheckDeclarationPosition(const std::size_t keywordIndex, const std::string& keywordName,
                                      const std::string_view what, CompileContext& context) const {
            const int line = LineOf(keywordIndex);
            if (!topLevel[keywordIndex]) {
                context.Error(line, fmt::format("'{}' is only allowed at the top level of a script, outside functions and blocks", keywordName));
                return false;
            }
            if (keywordIndex > 0 && (IsWord(keywordIndex - 1, "local") || IsWord(keywordIndex - 1, "global"))) {
                context.Error(line, fmt::format("'{} {}' is not allowed - '{}' {} can't be local", Text(keywordIndex - 1), keywordName, keywordName, what));
                return false;
            }
            return true;
        }

        // `hidden` must read `hidden public <variable declaration>`; the
        // `public` after it is compiled on its own and sees the `hidden`.
        void CheckHidden(const std::size_t hiddenIndex, CompileContext& context) const {
            if (hiddenIndex > 0 && (IsSymbol(hiddenIndex - 1, ".") || IsSymbol(hiddenIndex - 1, ":"))) return; // `obj.hidden`

            const bool function = IsWord(hiddenIndex + 2, "function") || (IsWord(hiddenIndex + 2, "local") && IsWord(hiddenIndex + 3, "function"));
            if (IsWord(hiddenIndex + 1, "public") && !function) return;

            context.Error(LineOf(hiddenIndex), function
                ? "'hidden' can't be used on functions - only on public variables"
                : "'hidden' must be followed by 'public' and a variable: hidden public <Type> <name>");
        }

        [[nodiscard]] bool IsHidden(const std::size_t keywordIndex) const {
            return keywordIndex > 0 && IsWord(keywordIndex - 1, kHiddenKeyword)
                && !(keywordIndex > 1 && (IsSymbol(keywordIndex - 2, ".") || IsSymbol(keywordIndex - 2, ":")));
        }

        // Gives each @tooltip to the variable declared right after it.
        void AttachTooltips(CompileContext& context) {
            std::size_t next = 0; // the first token below the directive
            for (const TooltipLine& tooltip : tooltipLines) {
                while (next < tokens.size() && LineOf(next) <= tooltip.line) ++next;

                const std::size_t keyword = IsWord(next, kHiddenKeyword) ? next + 1 : next;
                const bool variable = keyword < tokens.size() && !inClass[keyword] && tokens[keyword].kind == TokenKind::Name
                    && FindDeclarationKeyword(Text(keyword)) != nullptr
                    && !IsWord(keyword + 1, "function") && !IsWord(keyword + 1, "local");
                if (!variable) {
                    context.Error(tooltip.line, Localisation::Get("script_error.tooltip_no_field"));
                    continue;
                }

                const auto [known, first] = tooltips.try_emplace(next, tooltip.text);
                if (!first) known->second += '\n' + tooltip.text;
            }
        }

        void CompileDeclaration(const std::size_t keywordIndex, const DeclarationKeyword& keyword, CompileContext& context) {
            const int line = LineOf(keywordIndex);
            const std::string keywordName(keyword.name);
            const bool hidden = keywordName == "public" && IsHidden(keywordIndex);
            const std::size_t startIndex = hidden ? keywordIndex - 1 : keywordIndex;

            if (!CheckDeclarationPosition(startIndex, keywordName, "variables", context)) return;

            Declaration declaration;
            declaration.keyword = keywordName;
            declaration.hidden = hidden;
            declaration.line = line;
            if (const auto tooltip = tooltips.find(startIndex); tooltip != tooltips.end()) declaration.tooltip = tooltip->second;

            std::size_t i = keywordIndex + 1;

            // Attributes, up to the first type name.
            while (true) {
                if (!IsPlainName(i)) {
                    context.Error(line, fmt::format("expected a type after '{}'", keywordName));
                    return;
                }
                if (FindFieldType(Text(i)) != nullptr) break;

                AttributeUse use{std::string(Text(i)), {}, LineOf(i)};
                const bool hasArguments = IsSymbol(i + 1, "(") && match[i + 1] != npos;

                if (FindFieldAttribute(use.name) == nullptr) {
                    context.Error(line, hasArguments
                        ? fmt::format("unknown attribute '{}'", use.name)
                        : fmt::format("unknown type '{}'", use.name));
                    return;
                }
                if (!keyword.allowsAttributes) {
                    context.Error(line, fmt::format("'{}' declarations can't have attributes", keywordName));
                    return;
                }

                if (hasArguments) {
                    use.arguments = Arguments(i + 1);
                    i = match[i + 1] + 1;
                } else {
                    ++i;
                }
                declaration.attributes.push_back(std::move(use));
            }

            if (!ParseType(i, declaration, context)) return;

            if (!IsPlainName(i)) {
                context.Error(line, fmt::format("expected a variable name after '{}'", declaration.typeName));
                return;
            }
            declaration.name = std::string(Text(i));
            std::size_t last = i;
            ++i;

            if (IsSymbol(i, "=")) {
                const std::optional<std::size_t> valueLast = ParseDefault(i + 1, declaration, context);
                if (!valueLast) return;
                last = *valueLast;
            } else {
                declaration.defaultValue = EmptyScriptValue(declaration.type);
                declaration.luaValue = IsContainer(declaration.type) ? "{}" : "nil";
            }

            std::string lua = keyword.compile(declaration, context);
            if (lua.empty()) return;

            context.result.declarations.push_back({
                keywordName, declaration.typeName, IsContainer(declaration.type) ? LuaScriptCompiler::LuaTypeOf(declaration.type)
                    : std::string(FindFieldType(declaration.typeName)->luaType), declaration.name, line, hidden, declaration.tooltip
            });
            Replace(tokens[startIndex].begin, tokens[last].end, std::move(lua));
        }

        // `<keyword> function name(params)`: drops the keyword and inserts
        // the hidden handle parameter. CompilePublicFunctionUses rewrites the calls.
        void CompileFunctionDeclaration(const std::size_t keywordIndex, const DeclarationKeyword& keyword, CompileContext& context) {
            const int line = LineOf(keywordIndex);
            const std::string keywordName(keyword.name);

            if (keyword.compileFunction == nullptr) {
                context.Error(line, fmt::format("'{}' can't be used on functions", keywordName));
                return;
            }
            if (!CheckDeclarationPosition(keywordIndex, keywordName, "functions", context)) return;
            if (IsWord(keywordIndex + 1, "local")) {
                context.Error(line, fmt::format("'{} local function' is not allowed - '{}' functions can't be local", keywordName, keywordName));
                return;
            }

            const std::size_t nameIndex = keywordIndex + 2;
            if (!IsPlainName(nameIndex)) {
                context.Error(line, fmt::format("expected a function name after '{} function'", keywordName));
                return;
            }
            if (IsSymbol(nameIndex + 1, ".") || IsSymbol(nameIndex + 1, ":")) {
                context.Error(line, fmt::format("'{} function' needs a plain name - '{}' functions can't be fields or methods of a table", keywordName, keywordName));
                return;
            }
            const std::size_t open = nameIndex + 1;
            if (!IsSymbol(open, "(") || match[open] == npos) {
                context.Error(line, fmt::format("expected '(' after '{}'", Text(nameIndex)));
                return;
            }

            FunctionDeclaration declaration;
            declaration.keyword = keywordName;
            declaration.name = std::string(Text(nameIndex));
            declaration.parameters = Arguments(open);
            declaration.line = line;
            if (!keyword.compileFunction(declaration, context)) return;

            declaredFunctions.push_back(nameIndex);
            Replace(tokens[keywordIndex].begin, tokens[keywordIndex + 1].begin, "");
            const std::string hidden = LuaScriptCompiler::kSelfParameter;
            edits.push_back({tokens[open].end, tokens[open].end, declaration.parameters.empty() ? hidden : hidden + ", "});
        }

        // -- function declaration calls ----------------------------------------

        // Every call of a declared function by name passes nil for its hidden
        // parameter, and so does the wrapper an Invoke function's first argument
        // gets. Any other use of the name would bypass that, so it's an error.
        void CompilePublicFunctionUses(CompileContext& context) {
            if (declaredFunctions.empty()) return;

            std::unordered_set<std::string_view> names;
            for (const std::size_t i : declaredFunctions) names.insert(Text(i));
            const std::vector<bool> parameters = ParameterTokens();
            const std::vector<std::size_t> enclosing = EnclosingBrackets();

            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if (tokens[i].kind != TokenKind::Name || !names.contains(Text(i))) continue;
                if (std::ranges::find(declaredFunctions, i) != declaredFunctions.end()) continue;
                // `obj.name`, `obj:name`, `goto name`, `::name::`
                if (i > 0 && (IsSymbol(i - 1, ".") || IsSymbol(i - 1, ":") || IsSymbol(i - 1, "::") || IsWord(i - 1, "goto"))) continue;

                const std::string name(Text(i));
                const int line = LineOf(i);

                if (i > 0 && IsWord(i - 1, "function") && !(i > 1 && IsWord(i - 2, "local"))) {
                    context.Error(line, fmt::format("public function '{}' is defined twice", name));
                    continue;
                }
                if (parameters[i] || IsDeclaredVariable(i) || (i > 1 && IsWord(i - 1, "function"))) {
                    context.Error(line, fmt::format("'{}' is a public function and can't also be a local, parameter or loop variable", name));
                    continue;
                }

                // `{ name = value }` is a table key, not the function.
                const std::size_t open = enclosing[i];
                const bool tableKey = open != npos && IsSymbol(open, "{") && IsSymbol(i + 1, "=")
                    && (i - 1 == open || IsSymbol(i - 1, ",") || IsSymbol(i - 1, ";"));
                if (tableKey) continue;

                if (IsSymbol(i + 1, "(") && match[i + 1] != npos) {
                    const std::size_t call = i + 1;
                    edits.push_back({tokens[call].end, tokens[call].end, match[call] == call + 1 ? "nil" : "nil, "});
                    continue;
                }

                // `name "text"` / `name { ... }` -> `name(nil, "text")` / `name(nil, { ... })`
                const bool tableArgument = IsSymbol(i + 1, "{") && match[i + 1] != npos;
                if (tableArgument || (i + 1 < tokens.size() && tokens[i + 1].kind == TokenKind::String)) {
                    const std::size_t last = tableArgument ? match[i + 1] : i + 1;
                    edits.push_back({tokens[i + 1].begin, tokens[i + 1].begin, "(nil, "});
                    edits.push_back({tokens[last].end, tokens[last].end, ")"});
                    continue;
                }

                // `Invoke(name, 1, a)` -> `Invoke(function(...) name(nil, ...) end, 1, a)`
                if (i > 0 && IsInvokeCallOpen(i - 1) && (IsSymbol(i + 1, ",") || i + 1 == match[i - 1])) {
                    edits.push_back({tokens[i].begin, tokens[i].begin, "function(...) "});
                    edits.push_back({tokens[i].end, tokens[i].end, "(nil, ...) end"});
                    continue;
                }

                context.Error(line, fmt::format(
                    "public function '{}' can only be called, not used as a value - wrap it instead: function(...) {}(...) end", name, name));
            }
        }

        // -- invoked methods ---------------------------------------------------

        // `Invoke(ref:Fn, 1, a)` -> `Invoke(function(...) ref:Fn(...) end, 1, a)`.
        // `ref:Fn` without a call isn't valid Lua, so this can't change the
        // meaning of a script that already compiled.
        void CompileInvokedMethods() {
            for (std::size_t open = 0; open < tokens.size(); ++open) {
                if (!IsInvokeCallOpen(open)) continue;

                // An inline function's body can hold commas of its own.
                const std::size_t first = open + 1;
                if (IsWord(first, "function")) continue;

                // The first argument ends at the first comma outside brackets.
                std::size_t end = first;
                while (end < match[open] && !IsSymbol(end, ",")) {
                    if (IsOpenBracket(end) && match[end] != npos) end = match[end];
                    ++end;
                }

                // Needs something before the colon: `ref:Fn`.
                if (end < first + 3 || !IsPlainName(end - 1) || !IsSymbol(end - 2, ":")) continue;

                edits.push_back({tokens[first].begin, tokens[first].begin, "function(...) "});
                edits.push_back({tokens[end - 1].end, tokens[end - 1].end, "(...) end"});
            }
        }

        // `open` is the `(` of a call to one of the Invoke functions.
        [[nodiscard]] bool IsInvokeCallOpen(const std::size_t open) const {
            if (open == 0 || !IsSymbol(open, "(") || match[open] == npos) return false;

            const std::size_t name = open - 1;
            if (tokens[name].kind != TokenKind::Name) return false;
            const std::string_view text = Text(name);
            if (text != "Invoke" && text != "InvokeReal" && text != "InvokeFrame" && text != "InvokeRepeating") return false;

            return name == 0 || !(IsSymbol(name - 1, ".") || IsSymbol(name - 1, ":") || IsWord(name - 1, "function"));
        }

        // Marks the parameter names of every function definition.
        [[nodiscard]] std::vector<bool> ParameterTokens() const {
            std::vector<bool> parameters(tokens.size(), false);
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if (!IsWord(i, "function")) continue;

                // `function a.b:c(` / `function(`
                std::size_t open = i + 1;
                if (IsPlainName(open)) {
                    ++open;
                    while ((IsSymbol(open, ".") || IsSymbol(open, ":")) && IsPlainName(open + 1)) open += 2;
                }
                if (!IsSymbol(open, "(") || match[open] == npos) continue;

                for (std::size_t p = open + 1; p < match[open]; ++p)
                    parameters[p] = tokens[p].kind == TokenKind::Name;
            }
            return parameters;
        }

        // Innermost open bracket around each token, or npos.
        [[nodiscard]] std::vector<std::size_t> EnclosingBrackets() const {
            std::vector<std::size_t> enclosing(tokens.size(), npos);
            std::vector<std::size_t> stack;
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if ((IsSymbol(i, ")") || IsSymbol(i, "]") || IsSymbol(i, "}")) && !stack.empty()) stack.pop_back();
                enclosing[i] = stack.empty() ? npos : stack.back();
                if (IsOpenBracket(i)) stack.push_back(i);
            }
            return enclosing;
        }

        // `name` is one of the variables a `local` or `for` statement declares.
        [[nodiscard]] bool IsDeclaredVariable(std::size_t name) const {
            while (name > 0) {
                const std::size_t previous = name - 1;
                if (IsWord(previous, "local") || IsWord(previous, "for")) return true;
                if (!IsSymbol(previous, ",") || previous == 0) return false;

                // Step back over the previous variable: `local a <const>, b`
                std::size_t before = previous - 1;
                if (IsSymbol(before, ">") && before >= 2 && IsSymbol(before - 2, "<")) before -= 3;
                if (!IsPlainName(before)) return false;
                name = before;
            }
            return false;
        }

        // Reads the type at `i` into `type`; leaves `i` after it. An error if
        // there is no type there.
        std::optional<std::string> ReadType(std::size_t& i, ScriptFieldType& type) const {
            bool halfClosed = false;
            return ReadType(i, type, halfClosed);
        }

        // `halfClosed`: the first half of the `>>` at `i` closed the inner of
        // two dictionaries.
        std::optional<std::string> ReadType(std::size_t& i, ScriptFieldType& type, bool& halfClosed) const {
            const FieldTypeDef* def = i < tokens.size() ? FindFieldType(Text(i)) : nullptr;
            if (def == nullptr) return i < tokens.size() ? fmt::format("unknown type '{}'", Text(i)) : std::string("expected a type");

            type = {};
            type.type = def->type;
            type.typeName = std::string(def->name);
            type.componentType = def->componentType;
            type.assetKind = def->assetKind;
            ++i;

            if (type.typeName == "Key") {
                type.enumOptions = KeyOptions();
            } else if (type.typeName == "enum") {
                if (!IsSymbol(i, "(") || match[i] == npos) return "enum needs its options: enum(OptionA, OptionB, ...)";

                for (const std::string& option : Arguments(i)) {
                    const bool validName = !option.empty() && IsNameStart(option.front())
                        && std::ranges::all_of(option, IsNameChar) && !IsLuaKeyword(option);
                    if (!validName) return fmt::format("enum option '{}' is not a valid name", option);
                    if (std::ranges::any_of(type.enumOptions, [&](const ScriptEnumOption& o) { return o.name == option; }))
                        return fmt::format("enum option '{}' is listed twice", option);
                    type.enumOptions.push_back({option, static_cast<int>(type.enumOptions.size())});
                }

                if (type.enumOptions.empty()) return "enum needs at least one option";
                i = match[i] + 1;
            } else if (type.type == ScriptValueType::Dictionary) {
                static constexpr const char* kShape = "a dictionary needs its key and value types: Dictionary<string, number>";
                type.typeName.clear();
                type.arguments.resize(2);

                if (!IsSymbol(i, "<")) return kShape;
                ++i;
                if (auto error = ReadType(i, type.arguments[0], halfClosed)) return error;
                const ScriptValueType key = type.arguments[0].type;
                if (key != ScriptValueType::String && key != ScriptValueType::Int && key != ScriptValueType::Enum)
                    return "a dictionary's keys must be string, int, enum(...) or Key";
                if (halfClosed || !IsSymbol(i, ",")) return kShape;
                ++i;
                if (auto error = ReadType(i, type.arguments[1], halfClosed)) return error;

                if (halfClosed) {
                    halfClosed = false;
                    ++i;
                }
                else if (IsSymbol(i, ">>")) halfClosed = true;
                else if (IsSymbol(i, ">")) ++i;
                else return kShape;
            }

            while (!halfClosed && IsSymbol(i, "[") && IsSymbol(i + 1, "]")) {
                ScriptFieldType list;
                list.type = ScriptValueType::List;
                list.arguments.push_back(std::move(type));
                type = std::move(list);
                i += 2;
            }
            return std::nullopt;
        }

        bool ParseType(std::size_t& i, Declaration& declaration, CompileContext& context) const {
            if (const std::optional<std::string> error = ReadType(i, declaration.type)) {
                context.Error(declaration.line, *error);
                return false;
            }
            declaration.typeName = WrittenType(declaration.type);
            return true;
        }

        // Parses the literal after `=` at `first` into the declaration's
        // default. Returns the literal's last token, or nullopt after an error.
        std::optional<std::size_t> ParseDefault(const std::size_t first, Declaration& declaration, CompileContext& context) const {
            std::map<std::size_t, std::string> enumNumbers;
            const std::optional<std::size_t> last = ParseValue(first, declaration.type, declaration, declaration.defaultValue, enumNumbers, false, context);
            if (!last) return std::nullopt;

            if (!IsContainer(declaration.type)) {
                const auto number = enumNumbers.find(first);
                declaration.luaValue = number != enumNumbers.end() ? number->second : std::string(Span(first, *last));
                return last;
            }

            // On one line: Replace adds the line breaks that were in it. Comments go.
            for (std::size_t i = first; i <= *last; ++i) {
                const auto number = enumNumbers.find(i);
                if (i > first) declaration.luaValue += ' ';
                declaration.luaValue += number != enumNumbers.end() ? number->second : std::string(Text(i));
            }
            return last;
        }

        // One literal of the type, at `first`. `inside`: in the braces of a
        // list or dictionary. `enumNumbers` gets the tokens that are an enum's
        // option, with its number: that is what scripts see.
        std::optional<std::size_t> ParseValue(const std::size_t first, const ScriptFieldType& fieldType, const Declaration& declaration, ScriptValue& out,
                                              std::map<std::size_t, std::string>& enumNumbers, const bool inside, CompileContext& context) const {
            const int line = first < tokens.size() && inside ? LineOf(first) : declaration.line;
            const ScriptValueType type = fieldType.type;
            const std::string& typeName = fieldType.typeName;

            const auto fail = [&](const std::string& expected) -> std::optional<std::size_t> {
                context.Error(line, inside ? fmt::format("a value in '{}' must be {}", declaration.name, expected)
                                           : fmt::format("the default value of '{}' must be {}", declaration.name, expected));
                return std::nullopt;
            };

            // Extent: [-] Number | String | Name{.Name}[(args)] | {...}
            std::size_t last = first;
            const bool negative = IsSymbol(first, "-");
            const std::size_t valueStart = negative ? first + 1 : first;
            if (valueStart >= tokens.size()) return fail("a value");

            if (tokens[valueStart].kind == TokenKind::Name) {
                last = valueStart;
                while (IsSymbol(last + 1, ".") && IsPlainName(last + 2)) last += 2;
                if (IsSymbol(last + 1, "(") && match[last + 1] != npos) last = match[last + 1];
            } else if (IsContainer(fieldType) && IsSymbol(first, "{") && match[first] != npos) {
                last = match[first];
            } else {
                last = valueStart;
            }

            // Only a plain value: `= 15 * 2` would run fine but store 15 as the default.
            const auto endsValue = [&](const std::size_t i) {
                if (IsSymbol(i, ";") || IsSymbol(i, "::")) return true;
                return inside && (IsSymbol(i, ",") || IsSymbol(i, "}") || IsSymbol(i, "]"));
            };
            if ((tokens.size() > last + 1 && tokens[last + 1].kind == TokenKind::Symbol && !endsValue(last + 1))
                || IsWord(last + 1, "and") || IsWord(last + 1, "or"))
                return fail("a plain value, not an expression");

            const TokenKind kind = tokens[valueStart].kind;
            const std::string_view value = Text(valueStart);

            const auto numberAt = [&](const std::string& text, float& out) {
                const std::optional<double> number = ParseNumber(text);
                out = static_cast<float>(number.value_or(0.0));
                return number.has_value();
            };

            switch (type) {
                case ScriptValueType::Int: {
                    if (kind != TokenKind::Number || last != valueStart) return fail("a whole number");
                    const bool hex = value.starts_with("0x") || value.starts_with("0X");
                    const std::optional<double> parsed = ParseNumber(std::string(value));
                    if (!parsed || value.find('.') != std::string_view::npos || (!hex && value.find_first_of("eE") != std::string_view::npos))
                        return fail("a whole number");
                    out = ScriptValue{static_cast<int>(std::clamp(negative ? -*parsed : *parsed, -2147483648.0, 2147483647.0))};
                    break;
                }

                case ScriptValueType::Float: {
                    float parsed = 0.0f;
                    if (kind != TokenKind::Number || last != valueStart || !numberAt(std::string(value), parsed)) return fail("a number");
                    out = ScriptValue{negative ? -parsed : parsed};
                    break;
                }

                case ScriptValueType::Bool:
                    if (negative || (value != "true" && value != "false") || last != valueStart) return fail("true or false");
                    out = ScriptValue{value == "true"};
                    break;

                case ScriptValueType::String:
                    if (negative || kind != TokenKind::String) return fail("a string in quotes");
                    out = ScriptValue{UnquoteString(value)};
                    break;

                case ScriptValueType::Vector2:
                case ScriptValueType::Vector3:
                case ScriptValueType::Vector4: {
                    const std::size_t size = type == ScriptValueType::Vector2 ? 2 : type == ScriptValueType::Vector3 ? 3 : 4;
                    const std::string expected = size == 2 ? "Vector2(x, y)" : size == 3 ? "Vector3(x, y, z)" : "Vector4(x, y, z, w)";
                    if (negative || value != typeName || !IsSymbol(valueStart + 1, "(")) return fail(expected);

                    const std::vector<std::string> arguments = Arguments(valueStart + 1);
                    if (!arguments.empty() && arguments.size() != size) return fail(expected);

                    std::array<float, 4> components{};
                    for (std::size_t c = 0; c < arguments.size(); ++c) {
                        std::string text = arguments[c];
                        text.erase(std::remove_if(text.begin(), text.end(), [](const unsigned char ch) { return std::isspace(ch); }), text.end());
                        if (!numberAt(text, components[c])) return fail(expected + " with plain numbers");
                    }

                    if (size == 2) out = ScriptValue{Vector2{components[0], components[1]}};
                    else if (size == 3) out = ScriptValue{Vector3{components[0], components[1], components[2]}};
                    else out = ScriptValue{Vector4{components[0], components[1], components[2], components[3]}};
                    break;
                }

                case ScriptValueType::Enum: {
                    if (typeName == "Key") {
                        // Stays `Key.E` in the Lua; the Key table holds the number.
                        const bool shape = !negative && value == "Key" && last == valueStart + 2 && IsSymbol(valueStart + 1, ".");
                        const auto option = shape
                            ? std::ranges::find(fieldType.enumOptions, Text(last), &ScriptEnumOption::name)
                            : fieldType.enumOptions.end();
                        if (option == fieldType.enumOptions.end()) return fail("a key such as Key.E");
                        out = ScriptValue{option->value};
                        break;
                    }

                    std::vector<std::string> names;
                    for (const ScriptEnumOption& option : fieldType.enumOptions) names.push_back(option.name);
                    const auto option = std::ranges::find(fieldType.enumOptions, value, &ScriptEnumOption::name);
                    if (negative || last != valueStart || option == fieldType.enumOptions.end())
                        return fail(fmt::format("one of its options ({})", fmt::join(names, ", ")));

                    // Scripts see enum fields as numbers: `mode = Patrol` compiles to `mode = 1`.
                    out = ScriptValue{option->value};
                    enumNumbers[valueStart] = std::to_string(option->value);
                    break;
                }

                case ScriptValueType::Entity:
                case ScriptValueType::Component:
                case ScriptValueType::Behaviour:
                case ScriptValueType::Asset:
                case ScriptValueType::Wall:
                case ScriptValueType::Sector:
                    if (negative || value != "nil" || last != valueStart)
                        return fail("nil (pick the " + typeName + " in the Inspector)");
                    out = EmptyScriptValue(fieldType);
                    break;

                case ScriptValueType::List: {
                    if (!IsSymbol(first, "{") || match[first] == npos) return fail("a list in braces: {...}");
                    ScriptListValue list;
                    for (std::size_t i = first + 1; i < last;) {
                        ScriptValue item;
                        const std::optional<std::size_t> itemLast = ParseValue(i, fieldType.arguments[0], declaration, item, enumNumbers, true, context);
                        if (!itemLast) return std::nullopt;
                        list.items.push_back({std::move(item)});
                        i = *itemLast + 1;
                        if (i < last && !IsSymbol(i, ",") && !IsSymbol(i, ";")) return fail("a list with commas between its values");
                        ++i;
                    }
                    out = std::move(list);
                    break;
                }

                case ScriptValueType::Dictionary: {
                    static constexpr const char* kShape = "a dictionary in braces: {name = value} or {[key] = value}";
                    if (!IsSymbol(first, "{") || match[first] == npos) return fail(kShape);
                    const ScriptFieldType& keyType = fieldType.arguments[0];
                    ScriptDictionaryValue dictionary;
                    for (std::size_t i = first + 1; i < last;) {
                        ScriptDictionaryEntry entry;
                        if (IsSymbol(i, "[") && match[i] != npos) {
                            const std::optional<std::size_t> keyLast = ParseValue(i + 1, keyType, declaration, entry.key, enumNumbers, true, context);
                            if (!keyLast) return std::nullopt;
                            if (*keyLast + 1 != match[i]) return fail(kShape);
                            i = match[i] + 1;
                        }
                        else if (IsPlainName(i) && keyType.type == ScriptValueType::String) entry.key = std::string(Text(i++));
                        else return fail(keyType.type == ScriptValueType::String ? kShape : "a dictionary with its keys in brackets: {[key] = value}");

                        if (!IsSymbol(i, "=")) return fail(kShape);
                        const std::optional<std::size_t> valueLast = ParseValue(i + 1, fieldType.arguments[1], declaration, entry.value, enumNumbers, true, context);
                        if (!valueLast) return std::nullopt;
                        if (std::ranges::find(dictionary.entries, entry.key, &ScriptDictionaryEntry::key) != dictionary.entries.end())
                            return fail("a dictionary with every key only once");
                        dictionary.entries.push_back(std::move(entry));

                        i = *valueLast + 1;
                        if (i < last && !IsSymbol(i, ",") && !IsSymbol(i, ";")) return fail("a dictionary with commas between its entries");
                        ++i;
                    }
                    out = std::move(dictionary);
                    break;
                }
            }

            return last;
        }

        // -- vector write-through ----------------------------------------------

        // <prefix> . <key> . <x|y|z|w>  followed by `=`, `+=` and the like, or
        // `, <more targets> =`  becomes  __vref(<prefix>, "key").x
        // <prefix> [ <index> ] . <x|y|z|w>  becomes  __vref(<prefix>, <index>).x
        void CompileVectorAssignments() {
            for (std::size_t close = 2; close + 2 < tokens.size(); ++close) {
                if (!IsSymbol(close, "]") || match[close] == npos || match[close] == 0) continue;
                if (!IsSymbol(close + 1, ".") || !IsComponentName(close + 2) || !IsAssignmentTarget(close + 3)) continue;

                const std::size_t open = match[close];
                const std::optional<std::size_t> prefixStart = FindPrefixStart(open - 1);
                if (!prefixStart) continue;

                const std::size_t at = tokens[*prefixStart].begin;
                edits.push_back({at, at, std::string(LuaScriptCompiler::kVectorRefFunction) + "("});
                edits.push_back({tokens[open].begin, tokens[open].end, ","});
                edits.push_back({tokens[close].begin, tokens[close].end, ")"});
            }

            for (std::size_t dot = 1; dot + 3 < tokens.size(); ++dot) {
                if (!IsSymbol(dot, ".") || !IsPlainName(dot + 1) || !IsSymbol(dot + 2, ".")) continue;
                if (!IsComponentName(dot + 3)) continue;
                if (!IsAssignmentTarget(dot + 4)) continue;

                const std::optional<std::size_t> prefixStart = FindPrefixStart(dot - 1);
                if (!prefixStart) continue;

                const std::size_t at = tokens[*prefixStart].begin;
                edits.push_back({at, at, std::string(LuaScriptCompiler::kVectorRefFunction) + "("});
                // Replace `.` and the key separately so whatever sits between
                // them (whitespace, newlines, comments) survives.
                edits.push_back({tokens[dot].begin, tokens[dot].end, ","});
                edits.push_back({tokens[dot + 1].begin, tokens[dot + 1].end, "\"" + std::string(Text(dot + 1)) + "\")"});
            }
        }

        [[nodiscard]] bool IsComponentName(const std::size_t i) const {
            if (!IsPlainName(i)) return false;
            const std::string_view t = Text(i);
            return t == "x" || t == "y" || t == "z" || t == "w";
        }

        // `+=`, `//=`, `..=`...: an operator right before an `=`.
        [[nodiscard]] bool IsCompoundAssignment(const std::size_t i) const {
            std::size_t last = i;
            while (last < i + 2 && last + 1 < tokens.size() && !IsSymbol(last, "=")) {
                if (tokens[last + 1].begin != tokens[last].end) return false;
                ++last;
            }
            if (last == i) return false;
            const std::string_view op = source.substr(tokens[i].begin, tokens[last].end - tokens[i].begin);
            return op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "//=" || op == "%=" || op == "^=" || op == "..=";
        }

        // `i` is the token right after the matched `.x`. True for `=`, `+=` and
        // the like, and for `, a.b, c[1] =` (the rest of a target list).
        [[nodiscard]] bool IsAssignmentTarget(std::size_t i) const {
            if (i >= tokens.size()) return false;
            if (IsCompoundAssignment(i)) return true;
            while (true) {
                if (IsSymbol(i, "=")) return true;
                if (!IsSymbol(i, ",")) return false;
                ++i;

                // One more target: Name or (expr), then any suffixes.
                if (IsPlainName(i)) ++i;
                else if (IsSymbol(i, "(") && match[i] != npos) i = match[i] + 1;
                else return false;

                while (i < tokens.size()) {
                    if ((IsSymbol(i, ".") || IsSymbol(i, ":")) && IsPlainName(i + 1)) i += 2;
                    else if (IsOpenBracket(i) && match[i] != npos) i = match[i] + 1;
                    else if (tokens[i].kind == TokenKind::String) ++i;
                    else break;
                }
            }
        }

        // Walks back from `last` (the final token of the prefix expression)
        // to its first token. nullopt if it isn't a prefix expression.
        [[nodiscard]] std::optional<std::size_t> FindPrefixStart(std::size_t last) const {
            while (true) {
                if (IsPlainName(last)) {
                    if (last >= 2 && (IsSymbol(last - 1, ".") || IsSymbol(last - 1, ":"))) {
                        last -= 2;
                        continue;
                    }
                    return last;
                }

                std::size_t open = last;
                if (tokens[last].kind == TokenKind::String) {
                    // f"str" call argument; must follow a callable.
                } else if ((IsSymbol(last, ")") || IsSymbol(last, "]") || IsSymbol(last, "}")) && match[last] != npos) {
                    open = match[last];
                } else {
                    return std::nullopt;
                }

                const bool isParen = IsSymbol(open, "(");
                const bool followsExpression = open > 0 && (IsPlainName(open - 1) || IsSymbol(open - 1, ")")
                    || IsSymbol(open - 1, "]") || IsSymbol(open - 1, "}") || tokens[open - 1].kind == TokenKind::String);

                if (followsExpression) {
                    last = open - 1;
                    continue;
                }
                // `(expr).position.y = ...` - a parenthesized expression starts the prefix.
                if (isParen) return open;
                return std::nullopt;
            }
        }
    };
}

namespace {
    // ------------------------------------------------------------------
    // Directives (@editor, @export, @end, @define, @tooltip) - see the header.
    // Runs before the Compiler, on the raw text.
    // ------------------------------------------------------------------

    bool IsLineBlank(const char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }

    class Preprocessor {
    public:
        Preprocessor(const std::string_view source, const LuaScriptCompiler::Target target, std::vector<Diagnostic>& errors,
                     std::vector<TooltipLine>& tooltips)
            : source(source), target(target), errors(errors), tooltips(tooltips) {}

        std::string Run() {
            out.reserve(source.size());
            const std::size_t n = source.size();
            std::size_t i = 0;
            InterpolatedText text(source);
            bool lineStart = true;

            while (i < n) {
                if (lineStart) {
                    lineStart = false;
                    std::size_t first = i;
                    while (first < n && IsLineBlank(source[first])) ++first;
                    if (first < n && source[first] == '@') {
                        const std::size_t end = std::min(source.find('\n', first), n);
                        Directive(source.substr(first + 1, end - first - 1));
                        i = end; // the newline itself is emitted below
                        continue;
                    }
                }

                const char c = source[i];
                const std::size_t begin = i;

                if (c == '\n') {
                    Emit("\n");
                    ++i;
                    lineStart = true;
                    continue;
                }

                if (c == '-' && i + 1 < n && source[i + 1] == '-') {
                    if (const auto level = LongBracketLevel(source, i + 2)) i = SkipLongBracket(source, i + 2, *level);
                    else i = std::min(source.find('\n', i), n);
                    Emit(source.substr(begin, i - begin));
                    continue;
                }

                if (const std::size_t end = text.Skip(i); end != i) {
                    i = end;
                    Emit(source.substr(begin, i - begin));
                    continue;
                }

                if (c == '"' || c == '\'') {
                    i = SkipShortString(i);
                    Emit(source.substr(begin, i - begin));
                    continue;
                }

                if (const auto level = LongBracketLevel(source, i)) {
                    i = SkipLongBracket(source, i, *level);
                    Emit(source.substr(begin, i - begin));
                    continue;
                }

                if (IsDigit(c) || (c == '.' && i + 1 < n && IsDigit(source[i + 1]))) {
                    // Same rules as Tokenize, so `1e5` or `0xFF` never yields a name.
                    const bool hex = c == '0' && i + 1 < n && (source[i + 1] == 'x' || source[i + 1] == 'X');
                    if (hex) i += 2;
                    while (i < n) {
                        const char d = source[i];
                        const bool exponent = hex ? (d == 'p' || d == 'P') : (d == 'e' || d == 'E');
                        if (exponent && i + 1 < n && (source[i + 1] == '+' || source[i + 1] == '-')) { i += 2; continue; }
                        if (IsNameChar(d) || d == '.') { ++i; continue; }
                        break;
                    }
                    Emit(source.substr(begin, i - begin));
                    continue;
                }

                if (IsNameStart(c)) {
                    while (i < n && IsNameChar(source[i])) ++i;
                    const std::string_view word = source.substr(begin, i - begin);
                    const auto define = defines.empty() ? defines.end() : defines.find(std::string(word));
                    Emit(define != defines.end() ? std::string_view(define->second.value) : word);
                    continue;
                }

                Emit(source.substr(i, 1));
                ++i;
            }

            if (block != Block::None)
                errors.push_back({blockLine, fmt::format("@{} has no matching @end", BlockName(block))});

            return std::move(out);
        }

    private:
        enum class Block { None, Editor, Export };

        struct Define {
            std::string value;
            int line = 0;
        };

        std::string_view source;
        LuaScriptCompiler::Target target;
        std::vector<Diagnostic>& errors;
        std::vector<TooltipLine>& tooltips;

        std::string out;
        int line = 1;
        Block block = Block::None;
        int blockLine = 0;
        std::unordered_map<std::string, Define> defines;

        static std::string_view BlockName(const Block b) { return b == Block::Editor ? "editor" : "export"; }

        // Lines inside the other target's block are dropped (only their line breaks stay).
        [[nodiscard]] bool Active() const {
            if (block == Block::None) return true;
            return (block == Block::Editor) == (target == LuaScriptCompiler::Target::Editor);
        }

        void Emit(const std::string_view text) {
            const auto newlines = std::ranges::count(text, '\n');
            line += static_cast<int>(newlines);
            if (Active()) out += text;
            else out.append(static_cast<std::size_t>(newlines), '\n');
        }

        // `i` is at the opening quote. Returns the index just past the string
        // (or the end of the line, if it's unterminated).
        [[nodiscard]] std::size_t SkipShortString(std::size_t i) const {
            const std::size_t n = source.size();
            const char quote = source[i++];
            while (i < n && source[i] != quote && source[i] != '\n') {
                if (source[i] == '\\' && i + 1 < n) {
                    // `\z` skips the whitespace (line breaks too) after it.
                    if (source[i + 1] == 'z') {
                        i += 2;
                        while (i < n && std::isspace(static_cast<unsigned char>(source[i]))) ++i;
                        continue;
                    }
                    ++i; // `\` + line break continues the string on the next line
                }
                ++i;
            }
            if (i < n && source[i] == quote) ++i;
            return i;
        }

        void Error(std::string message) const { errors.push_back({line, std::move(message)}); }

        // `text` is the directive line after its `@`, without the line break.
        void Directive(std::string_view text) {
            while (!text.empty() && IsLineBlank(text.back())) text.remove_suffix(1);

            std::size_t i = 0;
            while (i < text.size() && IsNameChar(text[i])) ++i;
            const std::string_view name = text.substr(0, i);
            std::string_view rest = text.substr(i);

            const auto restIsEmpty = [&] {
                std::size_t j = 0;
                while (j < rest.size() && IsLineBlank(rest[j])) ++j;
                if (j == rest.size() || rest.substr(j).starts_with("--")) return true;
                Error(fmt::format("Unexpected text after @{}", name));
                return false;
            };

            if (name == "editor" || name == "export") {
                if (!restIsEmpty()) return;
                const Block opened = name == "editor" ? Block::Editor : Block::Export;
                if (block != Block::None) {
                    Error(fmt::format("@{} can't go inside the @{} block from line {} (blocks don't nest)",
                        name, BlockName(block), blockLine));
                    return;
                }
                block = opened;
                blockLine = line;
                return;
            }

            if (name == "end") {
                if (!restIsEmpty()) return;
                if (block == Block::None) Error("@end without an @editor or @export before it");
                block = Block::None;
                return;
            }

            if (name == "define") {
                // A @define in a removed block doesn't exist in this build.
                if (Active()) DefineDirective(rest);
                return;
            }

            if (name == "tooltip") {
                if (Active()) TooltipDirective(rest);
                return;
            }

            if (name.empty()) Error("Expected a directive after @: @editor, @export, @end, @define or @tooltip");
            else Error(fmt::format("Unknown directive @{}. Use @editor, @export, @end, @define or @tooltip", name));
        }

        // `rest` is what follows `@tooltip`: one quoted text, then nothing but a comment.
        void TooltipDirective(std::string_view rest) {
            const auto skipBlanks = [&] { while (!rest.empty() && IsLineBlank(rest.front())) rest.remove_prefix(1); };
            skipBlanks();

            std::size_t end = 1;
            const char quote = rest.empty() ? '\0' : rest.front();
            while (end < rest.size() && rest[end] != quote) end += rest[end] == '\\' ? 2 : 1;
            if ((quote != '"' && quote != '\'') || end >= rest.size()) {
                Error(Localisation::Get("script_error.tooltip_text"));
                return;
            }

            const std::string_view text = rest.substr(0, end + 1);
            rest.remove_prefix(text.size());
            skipBlanks();
            if (!rest.empty() && !rest.starts_with("--")) {
                Error(Localisation::Get("script_error.tooltip_text"));
                return;
            }
            tooltips.push_back({line, UnquoteString(text)});
        }

        // `rest` is what follows `@define`.
        void DefineDirective(std::string_view rest) {
            const auto skipBlanks = [&] {
                std::size_t j = 0;
                while (j < rest.size() && IsLineBlank(rest[j])) ++j;
                const bool skipped = j > 0;
                rest.remove_prefix(j);
                return skipped;
            };

            if (!skipBlanks() || rest.empty() || !IsNameStart(rest[0]) || rest.starts_with("--")) {
                Error("@define needs a name and a value: @define NAME VALUE");
                return;
            }

            std::size_t nameEnd = 0;
            while (nameEnd < rest.size() && IsNameChar(rest[nameEnd])) ++nameEnd;
            const std::string name(rest.substr(0, nameEnd));
            rest.remove_prefix(nameEnd);

            if (!rest.empty() && rest[0] == '(') {
                Error(fmt::format("@define {} can't take parameters: @define only swaps a word for a value", name));
                return;
            }
            if (IsLuaKeyword(name)) {
                Error(fmt::format("@define can't redefine the Lua keyword '{}'", name));
                return;
            }
            if (const auto it = defines.find(name); it != defines.end()) {
                Error(fmt::format("{} is already defined on line {}", name, it->second.line));
                return;
            }

            const bool spaced = skipBlanks();

            // Cut a trailing `--` comment, ignoring `--` inside a quoted string.
            char quote = 0;
            std::size_t end = 0;
            for (; end < rest.size(); ++end) {
                const char c = rest[end];
                if (quote != 0) {
                    if (c == '\\') ++end;
                    else if (c == quote) quote = 0;
                } else if (c == '"' || c == '\'') {
                    quote = c;
                } else if (c == '-' && end + 1 < rest.size() && rest[end + 1] == '-') {
                    break;
                }
            }
            std::string_view value = rest.substr(0, std::min(end, rest.size()));
            while (!value.empty() && IsLineBlank(value.back())) value.remove_suffix(1);

            if (value.empty()) {
                Error(fmt::format("@define {} needs a value: @define NAME VALUE", name));
                return;
            }
            if (!spaced) {
                Error(fmt::format("Expected a space between @define {} and its value", name));
                return;
            }

            defines.emplace(name, Define{std::string(value), line});
        }
    };
}

namespace LuaScriptCompiler {
    Result Compile(const std::string_view source, const Target target) {
        // luaL_loadfile skips a UTF-8 BOM and a leading `#` line, but scripts
        // are loaded from memory. The `#` line is emptied, not removed, so
        // line numbers stay put.
        std::string text(source);
        if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
        if (text.starts_with('#')) text.erase(0, std::min(text.find('\n'), text.size()));

        std::vector<Diagnostic> directiveErrors;
        std::vector<TooltipLine> tooltips;
        const std::string preprocessed = Preprocessor(text, target, directiveErrors, tooltips).Run();

        Result result = Compiler(preprocessed, std::move(tooltips)).Run();
        if (!directiveErrors.empty()) {
            result.errors.insert(result.errors.end(), directiveErrors.begin(), directiveErrors.end());
            std::ranges::stable_sort(result.errors, {}, &Diagnostic::line);
        }
        return result;
    }

    std::vector<std::string> DeclarationKeywordNames() {
        std::vector<std::string> names;
        for (const DeclarationKeyword& keyword : DeclarationKeywords()) names.emplace_back(keyword.name);
        names.emplace_back(kHiddenKeyword);
        return names;
    }

    std::optional<ScriptFieldType> ParseFieldType(const std::string_view type) { return Compiler(type).WholeType(); }

    std::string LuaTypeOf(const ScriptFieldType& type) {
        switch (type.type) {
            case ScriptValueType::Int:
            case ScriptValueType::Float:
            case ScriptValueType::Enum:   return "number";
            case ScriptValueType::Bool:   return "boolean";
            case ScriptValueType::String:
            case ScriptValueType::Asset:  return "string";
            case ScriptValueType::List:   return LuaTypeOf(type.arguments[0]) + "[]";
            case ScriptValueType::Dictionary:
                return "Dictionary<" + LuaTypeOf(type.arguments[0]) + ", " + LuaTypeOf(type.arguments[1]) + ">";
            default: break;
        }
        const FieldTypeDef* def = FindFieldType(type.typeName);
        return def != nullptr ? std::string(def->luaType) : "any";
    }

    std::optional<ContainerParts> SplitContainerType(const std::string_view type) {
        if (type.ends_with("[]")) return ContainerParts{{}, std::string(type.substr(0, type.size() - 2))};

        static constexpr std::string_view kStart = "Dictionary<";
        if (!type.starts_with(kStart) || !type.ends_with('>')) return std::nullopt;
        const std::string_view inner = type.substr(kStart.size(), type.size() - kStart.size() - 1);
        const std::size_t comma = inner.find(','); // a key has none in it
        if (comma == std::string_view::npos) return std::nullopt;
        std::string_view value = inner.substr(comma + 1);
        while (value.starts_with(' ')) value.remove_prefix(1);
        return ContainerParts{std::string(inner.substr(0, comma)), std::string(value)};
    }

    std::vector<std::string> FieldTypeNames() {
        std::vector<std::string> names;
        for (const FieldTypeDef& type : FieldTypes()) names.emplace_back(type.name);
        return names;
    }

    std::vector<std::string> FieldAttributeNames() {
        std::vector<std::string> names;
        for (const FieldAttribute& attribute : FieldAttributes()) names.emplace_back(attribute.name);
        return names;
    }

    std::vector<std::string> ClassKeywordNames() {
        return {"class", "inherits", "new", "super", "abstract", "override"};
    }

    std::string DisplayNameFromIdentifier(const std::string_view identifier) {
        const auto upper = [](const char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; };
        const auto lower = [](const char c) { return std::islower(static_cast<unsigned char>(c)) != 0; };
        const auto alpha = [](const char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };

        std::string name;
        for (std::size_t i = 0; i < identifier.size(); ++i) {
            const char c = identifier[i];
            if (c == '_') {
                if (!name.empty() && name.back() != ' ') name += ' ';
                continue;
            }

            if (i > 0 && !name.empty() && name.back() != ' ') {
                const char previous = identifier[i - 1];
                const bool nextIsLower = i + 1 < identifier.size() && lower(identifier[i + 1]);
                const bool boundary =
                    (upper(c) && (lower(previous) || IsDigit(previous)))   // moveSpeed, ammo2Max
                    || (upper(c) && upper(previous) && nextIsLower)        // UIScale -> UI Scale
                    || (IsDigit(c) && alpha(previous));                    // health2 -> Health 2
                if (boundary) name += ' ';
            }

            // Every word starts with a capital, including after `_`.
            const bool wordStart = name.empty() || name.back() == ' ';
            name += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        }

        while (!name.empty() && name.back() == ' ') name.pop_back();
        return name;
    }
}
