#include "Headers/Runtime/Renderer/PostShaders.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/EmbeddedShaders.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"

#include <SDL3/SDL_timer.h>

namespace PostShaders {
namespace {
    namespace fs = std::filesystem;
    using json = nlohmann::json;

    // ------------------------------------------------------------------
    // Reading the user's uniforms
    // ------------------------------------------------------------------

    // The source with every comment turned into spaces (line breaks kept),
    // so positions in it are positions in the source.
    std::string WithoutComments(const std::string_view source) {
        std::string out(source);
        size_t i = 0;
        while (i < out.size()) {
            if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '/') {
                while (i < out.size() && out[i] != '\n') out[i++] = ' ';
            } else if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '*') {
                out[i++] = ' ';
                out[i++] = ' ';
                while (i < out.size() && !(out[i] == '*' && i + 1 < out.size() && out[i + 1] == '/')) {
                    if (out[i] != '\n') out[i] = ' ';
                    ++i;
                }
                if (i < out.size()) {
                    out[i++] = ' ';
                    out[i++] = ' ';
                }
            } else ++i;
        }
        return out;
    }

    bool IsIdentifierStart(const char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
    bool IsIdentifierChar(const char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

    int LineAt(const std::string& text, const size_t position) {
        return 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(std::min(position, text.size())), '\n'));
    }

    std::string Trimmed(std::string_view text) {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) text.remove_prefix(1);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) text.remove_suffix(1);
        return std::string(text);
    }

    std::optional<float> ParseNumber(std::string text) {
        text = Trimmed(text);
        if (!text.empty() && (text.back() == 'f' || text.back() == 'F')) text.pop_back();
        if (text.empty()) return std::nullopt;

        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        if (end != text.c_str() + text.size()) return std::nullopt;
        return value;
    }

    struct TypeInfo {
        std::string_view name;
        UniformType type;
        int components;
    };

    constexpr TypeInfo kTypes[] = {
        {"float", UniformType::Float, 1},
        {"vec2", UniformType::Vec2, 2},
        {"vec3", UniformType::Vec3, 3},
        {"vec4", UniformType::Vec4, 4},
        {"int", UniformType::Int, 1},
        {"bool", UniformType::Bool, 1},
    };

    const TypeInfo* FindType(const std::string_view name) {
        for (const TypeInfo& type : kTypes)
            if (type.name == name) return &type;
        return nullptr;
    }

    // `text` is what follows `=`: a number, true/false or vecN(...).
    std::optional<UniformValue> ParseStartValue(const TypeInfo& type, const std::string& text) {
        UniformValue value;
        const std::string trimmed = Trimmed(text);

        if (type.type == UniformType::Bool) {
            if (trimmed == "true") value.v[0] = 1.0f;
            else if (trimmed != "false") return std::nullopt;
            return value;
        }

        if (type.components == 1) {
            const std::optional<float> number = ParseNumber(trimmed);
            if (!number) return std::nullopt;
            value.v[0] = type.type == UniformType::Int ? static_cast<float>(static_cast<int>(*number)) : *number;
            return value;
        }

        // vecN(a) fills every component, vecN(a, b, ...) one each.
        const std::string prefix = std::string(type.name) + "(";
        if (!trimmed.starts_with(prefix) || trimmed.back() != ')') return std::nullopt;

        const std::string inside = trimmed.substr(prefix.size(), trimmed.size() - prefix.size() - 1);
        std::vector<float> numbers;
        size_t start = 0;
        while (start <= inside.size()) {
            const size_t comma = inside.find(',', start);
            const std::optional<float> number = ParseNumber(inside.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
            if (!number) return std::nullopt;
            numbers.push_back(*number);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }

        if (numbers.size() == 1) {
            for (int i = 0; i < type.components; ++i) value.v[i] = numbers[0];
            return value;
        }
        if (static_cast<int>(numbers.size()) != type.components) return std::nullopt;
        for (int i = 0; i < type.components; ++i) value.v[i] = numbers[static_cast<size_t>(i)];
        return value;
    }

    // ------------------------------------------------------------------
    // glslang
    // ------------------------------------------------------------------

    struct GlslangProcess {
        GlslangProcess() { glslang_initialize_process(); }
        ~GlslangProcess() { glslang_finalize_process(); }
    };

    void EnsureGlslang() {
        static GlslangProcess process;
    }

    // glslang's grammar token names as the user typed them.
    std::string TokenText(const std::string_view token) {
        static const std::unordered_map<std::string_view, std::string_view> names = {
            {"SEMICOLON", "';'"}, {"COMMA", "','"}, {"COLON", "':'"}, {"EQUAL", "'='"}, {"DOT", "'.'"},
            {"LEFT_PAREN", "'('"}, {"RIGHT_PAREN", "')'"}, {"LEFT_BRACKET", "'['"}, {"RIGHT_BRACKET", "']'"},
            {"LEFT_BRACE", "'{'"}, {"RIGHT_BRACE", "'}'"}, {"BANG", "'!'"}, {"DASH", "'-'"}, {"TILDE", "'~'"},
            {"PLUS", "'+'"}, {"STAR", "'*'"}, {"SLASH", "'/'"}, {"PERCENT", "'%'"}, {"LEFT_ANGLE", "'<'"},
            {"RIGHT_ANGLE", "'>'"}, {"VERTICAL_BAR", "'|'"}, {"CARET", "'^'"}, {"AMPERSAND", "'&'"}, {"QUESTION", "'?'"},
            {"INC_OP", "'++'"}, {"DEC_OP", "'--'"}, {"LE_OP", "'<='"}, {"GE_OP", "'>='"}, {"EQ_OP", "'=='"},
            {"NE_OP", "'!='"}, {"AND_OP", "'&&'"}, {"OR_OP", "'||'"}, {"XOR_OP", "'^^'"}, {"LEFT_OP", "'<<'"},
            {"RIGHT_OP", "'>>'"}, {"ADD_ASSIGN", "'+='"}, {"SUB_ASSIGN", "'-='"}, {"MUL_ASSIGN", "'*='"},
            {"DIV_ASSIGN", "'/='"}, {"MOD_ASSIGN", "'%='"},
            {"IDENTIFIER", "a name"}, {"TYPE_NAME", "a type name"}, {"FLOATCONSTANT", "a number"},
            {"INTCONSTANT", "a number"}, {"UINTCONSTANT", "a number"}, {"DOUBLECONSTANT", "a number"},
            {"BOOLCONSTANT", "true/false"}, {"$end", "the end of the file"}, {"end of file", "the end of the file"},
        };
        if (const auto it = names.find(token); it != names.end()) return std::string(it->second);
        // A keyword or type (FLOAT, VEC3, RETURN ...): as written in the code.
        std::string lower;
        for (const char c : token) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return "'" + lower + "'";
    }

    // glslang's wording made easier to read:
    //   "'' : syntax error, unexpected IDENTIFIER, expecting COMMA or SEMICOLON"
    //   -> "syntax error: unexpected a name, expecting ',' or ';'"
    //   "'foo' : undeclared identifier" -> "'foo': undeclared identifier"
    std::string FriendlyMessage(const std::string_view message) {
        std::string subject;
        std::string_view rest = message;
        // "'<subject>' : <rest>"
        if (rest.starts_with('\'')) {
            const size_t split = rest.find("' : ");
            if (split != std::string_view::npos) {
                subject = std::string(rest.substr(1, split - 1));
                rest.remove_prefix(split + 4);
            }
        }
        while (rest.starts_with(' ')) rest.remove_prefix(1);

        std::string text;
        if (rest.starts_with("syntax error")) {
            // Token names in the "unexpected X, expecting Y or Z" part.
            text = "syntax error";
            std::string_view tail = rest.substr(12);
            if (tail.starts_with(',')) tail.remove_prefix(1);
            if (!tail.empty()) text += ':';
            size_t i = 0;
            while (i < tail.size()) {
                const char c = tail[i];
                const bool tokenStart = std::isupper(static_cast<unsigned char>(c)) || c == '$';
                size_t end = i;
                if (tokenStart) {
                    ++end;
                    while (end < tail.size() && (std::isupper(static_cast<unsigned char>(tail[end])) ||
                                                 std::isdigit(static_cast<unsigned char>(tail[end])) || tail[end] == '_')) ++end;
                }
                if (tokenStart && end - i >= 2) {
                    text += TokenText(tail.substr(i, end - i));
                    i = end;
                } else {
                    text += c;
                    ++i;
                }
            }
            // Near what: glslang names the token it stopped at.
            if (!subject.empty()) text += " (at '" + subject + "')";
            return text;
        }

        if (!subject.empty()) text = "'" + subject + "': ";
        text += rest;
        return text;
    }

    // "ERROR: 0:12:5: 'x' : undeclared identifier" -> {12, "'x': undeclared identifier", 5}.
    void ReadGlslangLog(const char* log, std::vector<Diagnostic>& out) {
        if (log == nullptr) return;

        std::string_view text(log);
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);

            if (!line.starts_with("ERROR: ")) continue;
            line.remove_prefix(7);

            // The closing count ("1 compilation errors.  No code generated.").
            if (line.find("compilation errors") != std::string_view::npos) continue;

            Diagnostic diagnostic;
            // <string>:<line>[:<column>]: message
            const size_t firstColon = line.find(':');
            const size_t secondColon = firstColon == std::string_view::npos ? std::string_view::npos : line.find(':', firstColon + 1);
            int number = 0;
            if (secondColon != std::string_view::npos) {
                const std::string_view lineText = line.substr(firstColon + 1, secondColon - firstColon - 1);
                if (std::from_chars(lineText.data(), lineText.data() + lineText.size(), number).ec == std::errc{}) {
                    diagnostic.line = std::max(0, number);
                    line.remove_prefix(secondColon + 1);

                    const size_t columnEnd = line.find(':');
                    int column = 0;
                    if (columnEnd != std::string_view::npos && columnEnd > 0 &&
                        std::from_chars(line.data(), line.data() + columnEnd, column).ptr == line.data() + columnEnd) {
                        diagnostic.column = std::max(0, column);
                        line.remove_prefix(columnEnd + 1);
                    }
                }
            }

            diagnostic.message = FriendlyMessage(Trimmed(line));
            if (!diagnostic.message.empty()) out.push_back(std::move(diagnostic));
        }
    }

    // ------------------------------------------------------------------
    // State
    // ------------------------------------------------------------------

    std::mutex revisionMutex;
    std::uint64_t sourceRevision = 1;

    std::vector<std::string> stack;
    std::map<std::string, std::map<std::string, UniformValue>> params;

    PreviewMode previewMode = PreviewMode::None;
    std::string previewShader;

    Settings settings;

    std::string Lower(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }
}

// ----------------------------------------------------------------------
// Source
// ----------------------------------------------------------------------

const std::vector<std::string_view>& BuiltInNames() {
    static const std::vector<std::string_view> names = {
        "vUV", "FragColor", "uScene", "uDepth", "uResolution", "uTime", "uDeltaTime",
        "uCameraPosition", "uCameraForward", "uFov", "uView", "uProjection",
        "uInverseView", "uInverseProjection",
        "SceneDepth", "ViewPosition", "LinearDepth", "WorldPosition",
    };
    return names;
}

ParsedSource Parse(const std::string_view userSource) {
    ParsedSource result;
    result.body = std::string(userSource);

    const std::string code = WithoutComments(userSource);
    std::set<std::string> declared;

    int braceDepth = 0;
    size_t i = 0;
    while (i < code.size()) {
        const char c = code[i];
        if (c == '{') { ++braceDepth; ++i; continue; }
        if (c == '}') { braceDepth = std::max(0, braceDepth - 1); ++i; continue; }

        if (!IsIdentifierStart(c) || (i > 0 && IsIdentifierChar(code[i - 1]))) {
            ++i;
            continue;
        }

        size_t wordEnd = i;
        while (wordEnd < code.size() && IsIdentifierChar(code[wordEnd])) ++wordEnd;
        const std::string_view word(code.data() + i, wordEnd - i);

        if (word != "uniform" || braceDepth != 0) {
            i = wordEnd;
            continue;
        }

        // The declaration runs to its ';'.
        const size_t semicolon = code.find(';', wordEnd);
        const int line = LineAt(code, i);
        if (semicolon == std::string::npos) {
            result.errors.push_back({line, "This uniform has no ';' at its end."});
            break;
        }

        // Words after `uniform`: precision words, the type, then the declarators.
        size_t cursor = wordEnd;
        const auto skipSpaces = [&] { while (cursor < semicolon && std::isspace(static_cast<unsigned char>(code[cursor])) != 0) ++cursor; };
        const auto readWord = [&]() -> std::string {
            skipSpaces();
            const size_t start = cursor;
            while (cursor < semicolon && IsIdentifierChar(code[cursor])) ++cursor;
            return code.substr(start, cursor - start);
        };

        std::string typeName = readWord();
        while (typeName == "highp" || typeName == "mediump" || typeName == "lowp") typeName = readWord();

        const TypeInfo* type = FindType(typeName);
        if (type == nullptr) {
            result.errors.push_back({line, "'" + typeName + "': your own values can be float, int, bool, vec2, vec3 or vec4."});
            i = semicolon + 1;
            continue;
        }

        // name [= value] {, name [= value]}
        while (cursor < semicolon) {
            const std::string name = readWord();
            const int nameLine = LineAt(code, cursor);
            if (name.empty()) {
                result.errors.push_back({nameLine, "A uniform needs a name: uniform " + typeName + " strength;"});
                break;
            }

            skipSpaces();
            if (cursor < semicolon && code[cursor] == '[') {
                result.errors.push_back({nameLine, "'" + name + "': arrays can't be your own values."});
                break;
            }

            UniformValue startValue;
            bool valid = true;

            if (cursor < semicolon && code[cursor] == '=') {
                // To the next ',' outside parentheses, or the ';'.
                const size_t valueStart = cursor + 1;
                int parens = 0;
                size_t valueEnd = valueStart;
                while (valueEnd < semicolon) {
                    if (code[valueEnd] == '(') ++parens;
                    else if (code[valueEnd] == ')') --parens;
                    else if (code[valueEnd] == ',' && parens == 0) break;
                    ++valueEnd;
                }

                const std::optional<UniformValue> parsed = ParseStartValue(*type, code.substr(valueStart, valueEnd - valueStart));
                if (!parsed) {
                    std::string example = type->type == UniformType::Bool ? "true"
                        : type->components == 1 ? (type->type == UniformType::Int ? "3" : "1.0")
                        : std::string(type->name) + "(" + (type->components == 2 ? "1.0, 0.5" : type->components == 3 ? "1.0, 0.5, 0.0" : "1.0, 0.5, 0.0, 1.0") + ")";
                    result.errors.push_back({nameLine, "'" + name + "': a starting value must be written out plainly, e.g. " + example + "."});
                    valid = false;
                } else startValue = *parsed;

                // Blank `= value` out of the body: the engine sets it.
                for (size_t k = cursor; k < valueEnd; ++k)
                    if (result.body[k] != '\n') result.body[k] = ' ';
                cursor = valueEnd;
            }

            if (std::ranges::find(BuiltInNames(), name) != BuiltInNames().end()) {
                result.errors.push_back({nameLine, "'" + name + "' is one of the engine's own names; it is already declared for you. Pick another name."});
                valid = false;
            } else if (!declared.insert(name).second) {
                result.errors.push_back({nameLine, "'" + name + "' is declared twice."});
                valid = false;
            }

            if (valid) result.uniforms.push_back({name, type->type, startValue, nameLine});

            skipSpaces();
            if (cursor < semicolon && code[cursor] == ',') ++cursor;
            else break;
        }

        i = semicolon + 1;
    }

    return result;
}

std::string BuildGlFragmentSource(const ParsedSource& parsed) {
    const std::optional<std::string_view> header = EmbeddedShaders::Find("Post/PostHeader.fs.glsl");
    std::string source = header ? std::string(*header) : std::string("#version 430 core\n");
    if (!source.empty() && source.back() != '\n') source += '\n';
    // The next line is the user's line 1.
    source += "#line 1\n";
    source += parsed.body;
    source += '\n';
    return source;
}

std::string_view GlVertexSource() {
    const std::optional<std::string_view> vertex = EmbeddedShaders::Find("Post/Post.vs.glsl");
    return vertex ? *vertex : std::string_view{};
}

std::vector<Diagnostic> Validate(const std::string_view userSource) {
    const ParsedSource parsed = Parse(userSource);
    std::vector<Diagnostic> diagnostics = parsed.errors;

    EnsureGlslang();

    const std::string source = BuildGlFragmentSource(parsed);

    glslang_input_t input{};
    input.language = GLSLANG_SOURCE_GLSL;
    input.stage = GLSLANG_STAGE_FRAGMENT;
    // Plain desktop GLSL, as an OpenGL driver takes it (no SPIR-V rules).
    input.client = GLSLANG_CLIENT_NONE;
    input.target_language = GLSLANG_TARGET_NONE;
    input.code = source.c_str();
    input.default_version = 430;
    input.default_profile = GLSLANG_CORE_PROFILE;
    input.force_default_version_and_profile = false;
    input.forward_compatible = false;
    input.messages = static_cast<glslang_messages_t>(GLSLANG_MSG_DEFAULT_BIT | GLSLANG_MSG_DISPLAY_ERROR_COLUMN);
    input.resource = glslang_default_resource();

    glslang_shader_t* shader = glslang_shader_create(&input);
    std::vector<Diagnostic> compileErrors;

    if (!glslang_shader_preprocess(shader, &input) || !glslang_shader_parse(shader, &input)) {
        ReadGlslangLog(glslang_shader_get_info_log(shader), compileErrors);
        if (compileErrors.empty()) compileErrors.push_back({0, "The shader doesn't compile."});
    } else {
        glslang_program_t* program = glslang_program_create();
        glslang_program_add_shader(program, shader);
        if (!glslang_program_link(program, GLSLANG_MSG_DEFAULT_BIT)) {
            ReadGlslangLog(glslang_program_get_info_log(program), compileErrors);
            // Link errors name no line ("Missing entry point" = no main()).
            if (compileErrors.empty()) compileErrors.push_back({0, "The shader doesn't link."});
        }
        glslang_program_delete(program);
    }

    glslang_shader_delete(shader);

    // Parse's own messages say more than glslang's about the same lines.
    for (Diagnostic& error : compileErrors) {
        const bool known = std::ranges::any_of(diagnostics, [&](const Diagnostic& d) { return d.line == error.line && error.line != 0; });
        if (!known) diagnostics.push_back(std::move(error));
    }

    std::ranges::stable_sort(diagnostics, [](const Diagnostic& a, const Diagnostic& b) { return a.line < b.line; });
    return diagnostics;
}

std::string NewShaderTemplate() {
    return
R"glsl(// A post shader: runs over the whole picture after the world is drawn and
// before the UI. UI entities with "Affected by Post Shaders" ticked are drawn
// before it, so they get it too.
//
// Turn it on from Lua, with a `public Shader effect` field on a script:
//     Renderer.AddPostShader(effect)
// or for every level: Project Settings > Default Assets > Post Shaders.
//
// The engine declares these for you; don't declare them again:
//   in  vec2  vUV               this pixel's place on screen, 0..1 ((0, 0) = bottom left)
//   out vec4  FragColor         write the pixel's colour here
//   uniform sampler2D uScene    the picture so far (with several shaders: the one before's)
//   uniform sampler2D uDepth    the depth buffer (reverse Z: 1 = near, 0 = far)
//   uniform vec2  uResolution   the picture's size in pixels
//   uniform float uTime         seconds the game has run (real seconds in the editor)
//   uniform float uDeltaTime    seconds since the last frame
//   uniform vec3  uCameraPosition, uCameraForward
//   uniform float uFov          vertical field of view in degrees
//   uniform mat4  uView, uProjection, uInverseView, uInverseProjection
// Helpers:
//   float SceneDepth(vec2 uv)     the depth buffer at uv
//   float LinearDepth(vec2 uv)    distance from the camera there, in world units
//   vec3  ViewPosition(vec2 uv)   the surface there, in camera space
//   vec3  WorldPosition(vec2 uv)  the surface there, in the world
//
// Your own values: float, int, bool, vec2, vec3 or vec4, at the top of the file.
// They start at what's after "=" (0 / false without one). Change them from Lua:
//     Renderer.SetShaderParam(effect, "strength", 0.5)

uniform float strength = 1.0;

void main() {
    // texture(picture, place) reads one colour out of a picture.
    //   picture: uScene is the picture drawn so far (uDepth is the depth buffer).
    //   place:   where to read, from (0, 0) at the bottom left to (1, 1) at
    //            the top right. vUV is the pixel being drawn, so this reads
    //            the colour right under it.
    // It gives back a vec4: red, green, blue and alpha, each 0 to 1. Use
    // .rgb for the colour alone, or .r / .g / .b for one channel.
    //
    // The place doesn't have to be your own: vUV + vec2(0.01, 0.0) reads a
    // little to the right (shifts, blurs), vUV * 0.5 + 0.25 zooms in.
    // 1.0 / uResolution is the size of one pixel in these units.
    vec4 color = texture(uScene, vUV);

    FragColor = vec4(color.rgb * strength, color.a);
}
)glsl";
}

// ----------------------------------------------------------------------
// Files
// ----------------------------------------------------------------------

bool IsShaderPath(const std::string_view path) {
    if (path.size() < kExtension.size()) return false;
    return Lower(std::string(path.substr(path.size() - kExtension.size()))) == kExtension;
}

std::vector<std::string> ListShaderAssets() {
    std::vector<std::string> shaders;
    const fs::path assets = ProjectManager::GetAssetsPath();

    if (AssetFS::IsPacked()) {
        for (const fs::path& file : AssetFS::ListPackedFiles(assets, true)) {
            const std::string relative = file.lexically_relative(assets).generic_string();
            if (IsShaderPath(relative)) shaders.push_back(relative);
        }
    } else if (const auto files = AssetFileIndex::Files(assets)) {
        for (const fs::path& file : *files) {
            const std::string relative = file.lexically_relative(assets).generic_string();
            if (IsShaderPath(relative)) shaders.push_back(relative);
        }
    }

    std::ranges::sort(shaders);
    return shaders;
}

bool ReadSource(const std::string& shader, std::string& out) {
    if (shader.empty()) return false;
    return AssetFS::ReadFile(ProjectManager::GetAssetsPath() / fs::path(shader), out);
}

std::uint64_t SourceRevision() {
    std::scoped_lock lock(revisionMutex);
    return sourceRevision;
}

void NotifySourceSaved(const std::string& /*shader*/) {
    std::scoped_lock lock(revisionMutex);
    ++sourceRevision;
}

std::int64_t WriteStamp(const std::string& shader) {
    fs::file_time_type time;
    if (shader.empty() || !AssetFS::WriteTime(ProjectManager::GetAssetsPath() / fs::path(shader), time)) return 0;
    return static_cast<std::int64_t>(time.time_since_epoch().count());
}

SourceCheck PollSource(SourceWatch& watch, const std::string& shader) {
    // How often a file on disk is checked for edits from other programs.
    constexpr std::uint64_t FILE_CHECK_MS = 500;

    const std::uint64_t revision = SourceRevision();
    const std::uint64_t now = SDL_GetTicks();
    const bool firstLook = watch.checkedRevision == 0;
    const bool revisionChanged = revision != watch.checkedRevision;

    const bool look = firstLook || revisionChanged || (!AssetFS::IsPacked() && now - watch.lastCheckMs >= FILE_CHECK_MS);
    if (!look) return SourceCheck::Unchanged;

    watch.checkedRevision = revision;
    watch.lastCheckMs = now;

    const std::int64_t stamp = AssetFS::IsPacked() ? watch.writeStamp : WriteStamp(shader);
    if (!firstLook && !revisionChanged && stamp == watch.writeStamp) return SourceCheck::Unchanged;
    watch.writeStamp = stamp;

    std::string text;
    if (!ReadSource(shader, text)) {
        if (!watch.missingReported) ReportError(shader, "there's no such file in Assets");
        watch.missingReported = true;
        return SourceCheck::Missing;
    }
    watch.missingReported = false;

    if (!firstLook && text == watch.source) return SourceCheck::Unchanged;
    watch.source = std::move(text);
    return SourceCheck::Changed;
}

void ReportError(const std::string& shader, const std::string& message) {
    const std::string text = "Post shader " + shader + ": " + message;
    spdlog::error("{}", text);
    EditorFunctions::Print(text, Vector3{200.0f, 60.0f, 60.0f}, 15.0f);
}

// ----------------------------------------------------------------------
// Stack
// ----------------------------------------------------------------------

void ResetForLevel() {
    stack = settings.defaultStack;
    std::erase_if(stack, [](const std::string& shader) { return shader.empty(); });
    params.clear();
}

void Clear() {
    stack.clear();
    params.clear();
}

void Add(const std::string& shader) {
    if (shader.empty()) return;
    stack.push_back(shader);
}

void Remove(const std::string& shader) {
    std::erase(stack, shader);
}

void Set(const std::string& shader) {
    stack.clear();
    Add(shader);
}

void ClearStack() {
    stack.clear();
}

const std::vector<std::string>& Stack() {
    return stack;
}

void SetParam(const std::string& shader, const std::string& name, const UniformValue& value) {
    if (shader.empty() || name.empty()) return;
    params[shader][name] = value;
}

const UniformValue* FindParam(const std::string& shader, const std::string& name) {
    const auto shaderIt = params.find(shader);
    if (shaderIt == params.end()) return nullptr;
    const auto it = shaderIt->second.find(name);
    return it == shaderIt->second.end() ? nullptr : &it->second;
}

// ----------------------------------------------------------------------
// Preview
// ----------------------------------------------------------------------

void SetPreview(const PreviewMode mode, const std::string& shader) {
    previewMode = mode;
    previewShader = mode == PreviewMode::Shader ? shader : std::string{};
}

PreviewMode GetPreviewMode() { return previewMode; }
const std::string& GetPreviewShader() { return previewShader; }

std::vector<std::string> ActiveStack(const bool editorView) {
    if (!editorView) return stack;

    switch (previewMode) {
        case PreviewMode::None: return {};
        case PreviewMode::ProjectDefault: {
            std::vector<std::string> defaults = settings.defaultStack;
            std::erase_if(defaults, [](const std::string& shader) { return shader.empty(); });
            return defaults;
        }
        case PreviewMode::Shader: return previewShader.empty() ? std::vector<std::string>{} : std::vector<std::string>{previewShader};
    }
    return {};
}

// ----------------------------------------------------------------------
// Settings
// ----------------------------------------------------------------------

Settings& CurrentSettings() { return settings; }

bool LoadFromProjectSettings(const std::filesystem::path& settingsPath) {
    settings = {};

    try {
        if (!AssetFS::Exists(settingsPath)) return true;

        std::string text;
        if (!AssetFS::ReadFile(settingsPath, text)) {
            spdlog::error("Failed to open project settings: {}", settingsPath.string());
            return false;
        }

        const json root = json::parse(text);
        const auto it = root.find(SETTINGS_KEY);
        if (it == root.end() || !it->is_object()) return true; // older project: none

        if (const auto list = it->find("defaultStack"); list != it->end() && list->is_array())
            for (const json& shader : *list)
                if (shader.is_string()) settings.defaultStack.push_back(shader.get<std::string>());
        return true;
    }
    catch (const std::exception& error) {
        spdlog::error("Project settings: couldn't read \"{}\": {}", SETTINGS_KEY, error.what());
        return false;
    }
}

void WriteToProjectSettings(json& out) {
    out[SETTINGS_KEY] = json{{"defaultStack", settings.defaultStack}};
}

bool RenameReference(const std::string& oldReference, const std::string& newReference) {
    if (previewShader == oldReference) previewShader = newReference;
    for (std::string& shader : stack)
        if (shader == oldReference) shader = newReference;

    bool changed = false;
    for (std::string& shader : settings.defaultStack)
        if (shader == oldReference) {
            shader = newReference;
            changed = true;
        }
    return changed;
}
}

#include "Headers/Runtime/Renderer/IRenderer.hpp"

void IRenderer::WarnPostShadersUnsupported() {
    spdlog::warn("Post shaders run on OpenGL only for now; this renderer ({}) draws without them",
                 Current() != nullptr ? Current()->GetName() : "?");
}
