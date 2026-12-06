#ifndef TILKY_ENGINE_POST_SHADERS_HPP
#define TILKY_ENGINE_POST_SHADERS_HPP

// Post shaders: a project's own .glsl files (Shader assets) run over the
// whole picture after the world is drawn and before the UI. UI entities with
// "Affected by Post Shaders" ticked are drawn before them, so they get the
// effect too.
//
// A Shader file holds only the user's code: its main() plus its own uniforms.
// The engine puts the #version line, the built-in values (uScene, uDepth,
// uTime ...) and helpers in front of it (Shaders/Post/PostHeader.fs.glsl),
// whichever renderer runs it.
//
// Several can run one after another: the stack. Lua changes it
// (Renderer.AddPostShader ...); every level starts with Project Settings'
// default stack. The editor's Scene view shows a preview of its own instead.

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace PostShaders {
    inline constexpr std::string_view kExtension = ".glsl";

    // ---- The user's uniforms ----

    enum class UniformType : std::uint8_t { Float, Vec2, Vec3, Vec4, Int, Bool };

    // Up to four numbers; an int or bool is v[0] (bool: 0 or 1).
    struct UniformValue {
        float v[4]{};
    };

    struct UserUniform {
        std::string name;
        UniformType type = UniformType::Float;
        UniformValue startValue; // `= value` in the file, else zero
        int line = 0;            // 1-based, in the user's file
    };

    // A problem in the user's file. line and column are 1-based, 0 when
    // unknown.
    struct Diagnostic {
        int line = 0;
        std::string message;
        int column = 0;
    };

    struct ParsedSource {
        std::vector<UserUniform> uniforms;
        std::vector<Diagnostic> errors;
        // The user's file with each uniform's `= value` blanked out (lines
        // and columns unchanged), ready to go after the engine's header.
        std::string body;
    };

    // Reads the user's own `uniform <type> <name> [= value];` lines. Errors
    // for built-in names declared again, unsupported types and starting
    // values that aren't plain numbers.
    ParsedSource Parse(std::string_view userSource);

    // The full fragment shader: the engine's header, a #line so compile
    // errors name the user's lines, then `parsed.body`. OpenGL compiles it as
    // is; Vulkan runs it through its GL-to-Vulkan translator with TILKY_VULKAN
    // defined, which the header uses to read rendered images the right way up.
    std::string BuildGlFragmentSource(const ParsedSource& parsed);
    // The engine's full-screen vertex shader for them.
    std::string_view GlVertexSource();

    // Parse plus a real compile with glslang (OpenGL rules), without a GPU:
    // the script editor's live errors and the exporter's check. Empty when
    // the shader is fine.
    std::vector<Diagnostic> Validate(std::string_view userSource);

    // The names the engine declares itself (uniforms and helpers).
    const std::vector<std::string_view>& BuiltInNames();

    // What a new Shader asset starts with.
    std::string NewShaderTemplate();

    // ---- Files ----

    // A Shader asset's path in Assets (forward slashes, with ".glsl"), as
    // Shader fields and Lua name it.
    [[nodiscard]] bool IsShaderPath(std::string_view path);

    // Every Shader asset in the project, sorted (loose files or the pack).
    std::vector<std::string> ListShaderAssets();

    // Reads a Shader asset's text; false if there's no such file.
    bool ReadSource(const std::string& shader, std::string& out);

    // Goes up each time a Shader file is saved from the editor, so whatever
    // compiled it compiles it again. Files changed by other programs are
    // noticed by their write time (ChangedOnDisk).
    std::uint64_t SourceRevision();
    void NotifySourceSaved(const std::string& shader);
    // The write time of the file, for noticing outside edits (0: no file).
    std::int64_t WriteStamp(const std::string& shader);

    // ---- A renderer's compiled copy of one shader ----

    // What a renderer remembers about the text it compiled.
    struct SourceWatch {
        std::string source;           // the text last compiled (or tried)
        std::uint64_t checkedRevision = 0;
        std::int64_t writeStamp = 0;
        std::uint64_t lastCheckMs = 0;
        bool missingReported = false;
    };

    enum class SourceCheck : std::uint8_t {
        Unchanged, // compile nothing
        Changed,   // watch.source holds new text: compile it
        Missing    // no such file (reported once)
    };

    // Looks at the file when first asked, after a save from the editor, and
    // every half second for edits from other programs (not in an exported
    // game, whose files don't change).
    SourceCheck PollSource(SourceWatch& watch, const std::string& shader);

    // "Post shader <shader>: <message>" in the log and the editor's console.
    void ReportError(const std::string& shader, const std::string& message);

    // ---- The stack ----

    // Back to Project Settings' default stack, every value back to its start.
    // Called when a level starts.
    void ResetForLevel();
    // Empty stack and values (a play session ending).
    void Clear();

    void Add(const std::string& shader);    // again on top if already in it
    void Remove(const std::string& shader); // every place it's in
    void Set(const std::string& shader);    // the stack becomes only it
    void ClearStack();

    [[nodiscard]] const std::vector<std::string>& Stack();

    // Values set from Lua, per shader and uniform name. They stay until the
    // level ends, whether or not the shader is in the stack.
    void SetParam(const std::string& shader, const std::string& name, const UniformValue& value);
    [[nodiscard]] const UniformValue* FindParam(const std::string& shader, const std::string& name);

    // ---- The editor's Scene view ----

    enum class PreviewMode : std::uint8_t { None, ProjectDefault, Shader };

    void SetPreview(PreviewMode mode, const std::string& shader = {});
    [[nodiscard]] PreviewMode GetPreviewMode();
    [[nodiscard]] const std::string& GetPreviewShader();

    // What the renderer runs: the preview in the editor's view, else the stack.
    [[nodiscard]] std::vector<std::string> ActiveStack(bool editorView);

    // ---- Project Settings (ProjectSettings.json, "postShaders") ----

    inline constexpr const char* SETTINGS_KEY = "postShaders";

    struct Settings {
        std::vector<std::string> defaultStack; // Shader asset paths, first runs first
    };

    Settings& CurrentSettings();
    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // A Shader asset was renamed or moved: the settings and the preview
    // follow. True if the settings named it (save them).
    bool RenameReference(const std::string& oldReference, const std::string& newReference);
}

#endif // TILKY_ENGINE_POST_SHADERS_HPP
