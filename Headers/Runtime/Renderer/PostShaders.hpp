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
//
// A Shader file that defines `void Vertex(inout VertexData v)` instead of
// main() is a vertex shader: the world's vertex shader (Rendering.vs.glsl)
// calls it for every corner of every wall, flat, sprite and model, after
// building it and before projecting it, so it can move them. One runs at a
// time (Renderer.SetVertexShader, Project Settings' default). It only changes
// the picture: collision, rays and picking use the real geometry.

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace PostShaders {
    inline constexpr std::string_view kExtension = ".glsl";

    // What a Shader file is: decided by its text (KindOf).
    enum class ShaderKind : std::uint8_t { Post, Vertex };

    // Vertex if the file defines a Vertex( function, else Post.
    [[nodiscard]] ShaderKind KindOf(std::string_view userSource);
    // The same for a Shader asset (Post when there's no such file).
    [[nodiscard]] ShaderKind KindOfAsset(const std::string& shader);

    // ---- The user's uniforms ----

    // Texture: a post shader's `uniform sampler2D name;`. Its image is an
    // image asset (TextureFor), read pixel-exact: nearest, clamped at the
    // edges, no mipmaps, (0, 0) the bottom left like vUV.
    enum class UniformType : std::uint8_t { Float, Vec2, Vec3, Vec4, Int, Bool, Texture };

    // The most textures one post shader may declare.
    inline constexpr int kMaxTextures = 8;

    // Up to four numbers; an int or bool is v[0] (bool: 0 or 1).
    struct UniformValue {
        float v[4]{};
    };

    struct UserUniform {
        std::string name;
        UniformType type = UniformType::Float;
        UniformValue startValue; // `= value` in the file, else zero
        std::string startTexture; // a Texture's `= "path"` in the file, else empty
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
        ShaderKind kind = ShaderKind::Post;
        std::vector<UserUniform> uniforms;
        std::vector<Diagnostic> errors;
        // The user's file with each uniform's `= value` blanked out (lines
        // and columns unchanged), ready to go after the engine's header.
        std::string body;
        // A post shader that calls SurfaceMask: the frame then draws the
        // shader mask for it.
        bool usesMask = false;
        // Reads uTime or uDeltaTime: it looks different every frame.
        bool usesClock = false;
    };

    // Reads the user's own `uniform <type> <name> [= value];` lines. Errors
    // for built-in names declared again, unsupported types and starting
    // values that aren't plain numbers. The kind comes from KindOf.
    ParsedSource Parse(std::string_view userSource);

    // The full fragment shader: the engine's header, a #line so compile
    // errors name the user's lines, then `parsed.body`. OpenGL compiles it as
    // is; Vulkan runs it through its GL-to-Vulkan translator with TILKY_VULKAN
    // defined, which the header uses to read rendered images the right way up.
    std::string BuildGlFragmentSource(const ParsedSource& parsed);
    // The engine's full-screen vertex shader for them.
    std::string_view GlVertexSource();

    // A vertex shader's whole program source: the world's vertex shader
    // (Rendering.vs.glsl) with the user's file in place of its empty
    // Vertex(), between `#line 1 1` and a #line back to the engine's own
    // numbering, so errors in source string 1 are the user's lines.
    // The user's uniforms are renamed to HookUniformName(name) in it: the
    // Vulkan translator rewrites every use of a uniform's name in the whole
    // program, which would also hit the engine's own variables of that name.
    std::string BuildWorldVertexSource(const ParsedSource& parsed);
    // What a vertex shader's uniform `name` is called in its program.
    std::string HookUniformName(std::string_view name);
    // Rendering.vs.glsl as embedded (no user code).
    std::string_view WorldVertexSource();

    // Parse plus a real compile with glslang (OpenGL rules), without a GPU:
    // the script editor's live errors and the exporter's check. Empty when
    // the shader is fine.
    std::vector<Diagnostic> Validate(std::string_view userSource);

    // The names the engine declares itself (uniforms and helpers).
    const std::vector<std::string_view>& BuiltInNames(ShaderKind kind = ShaderKind::Post);

    // What a new Shader asset starts with.
    std::string NewShaderTemplate(ShaderKind kind = ShaderKind::Post);

    // ---- Files ----

    // A Shader asset's path in Assets (forward slashes, with ".glsl"), as
    // Shader fields and Lua name it.
    [[nodiscard]] bool IsShaderPath(std::string_view path);

    // Every Shader asset in the project, sorted (loose files or the pack).
    std::vector<std::string> ListShaderAssets();
    // Only those of one kind (reads each file).
    std::vector<std::string> ListShaderAssets(ShaderKind kind);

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

    // "Post shader <shader>: <message>" in the log and the editor's console
    // ("Vertex shader ..." for that kind).
    void ReportError(const std::string& shader, const std::string& message, ShaderKind kind = ShaderKind::Post);

    // ---- The stack ----

    // Back to Project Settings' default stack, every value back to its start.
    // Called when a level starts.
    void ResetForLevel();

    // The running stack, vertex shader and parameters, for a saved game
    // (GameSaves); Restore puts them back after ResetForLevel.
    [[nodiscard]] nlohmann::json CaptureState();
    void RestoreState(const nlohmann::json& state);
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
    // A fingerprint of the values `uniforms` have right now (not textures).
    [[nodiscard]] std::uint64_t ValuesPrint(const std::string& shader, const std::vector<UserUniform>& uniforms);

    // ---- Texture uniforms ----

    // A Texture uniform's image from Lua (an image asset path; empty = none),
    // until the level ends, like SetParam.
    void SetTextureParam(const std::string& shader, const std::string& name, const std::string& texture);

    // The image a Texture uniform reads: Lua's, else Project Settings', else
    // the file's `= "path"`. Empty = none (it reads black).
    [[nodiscard]] std::string TextureFor(const std::string& shader, const UserUniform& uniform);

    // Every image a post shader may read (start values in every Shader file,
    // Project Settings' and Lua's): the texture atlas leaves them out.
    [[nodiscard]] std::set<std::string> TextureAssets();

    // An image for a Texture uniform, as the GPU takes it: one channel when
    // every pixel is an opaque grey (the renderer shows it as grey, r = g = b,
    // a = 1), else RGBA. Rows bottom first when `bottomRowFirst` (OpenGL),
    // else top first (Vulkan, whose post header flips every lookup).
    struct TextureImage {
        int width = 0;
        int height = 0;
        int channels = 4; // 1 or 4
        std::vector<unsigned char> pixels;
    };
    bool LoadTextureImage(const std::string& texture, bool bottomRowFirst, TextureImage& out, std::string& error);

    // What a renderer remembers about one loaded image, to load it again
    // when the file changes (not in an exported game).
    struct TextureWatch {
        std::int64_t writeStamp = 0;
        std::uint64_t lastCheckMs = 0;
        bool tried = false;
    };
    // True when the image should be (re)loaded now: the first time, then
    // every half second if its write time changed.
    bool PollTexture(TextureWatch& watch, const std::string& texture);

    // ---- The editor's Scene view ----

    enum class PreviewMode : std::uint8_t { None, ProjectDefault, Shader };

    void SetPreview(PreviewMode mode, const std::string& shader = {});
    [[nodiscard]] PreviewMode GetPreviewMode();
    [[nodiscard]] const std::string& GetPreviewShader();

    // What the renderer runs: the preview in the editor's view, else the stack.
    [[nodiscard]] std::vector<std::string> ActiveStack(bool editorView);

    // ---- The vertex shader (one at a time) ----

    // Empty = none: the world draws as the engine builds it. ResetForLevel
    // sets Project Settings' default; Lua's Renderer.SetVertexShader changes it.
    void SetVertexShader(const std::string& shader);
    [[nodiscard]] const std::string& CurrentVertexShader();

    // The Scene view's own choice, like the post preview.
    void SetVertexPreview(PreviewMode mode, const std::string& shader = {});
    [[nodiscard]] PreviewMode GetVertexPreviewMode();
    [[nodiscard]] const std::string& GetVertexPreviewShader();

    // What the renderer runs: the preview in the editor's view, else the
    // current one. Empty = none.
    [[nodiscard]] std::string ActiveVertexShader(bool editorView);

    // ---- Project Settings (ProjectSettings.json, "postShaders") ----

    inline constexpr const char* SETTINGS_KEY = "postShaders";

    struct Settings {
        std::vector<std::string> defaultStack; // Shader asset paths, first runs first
        std::string defaultVertexShader;       // empty = none ("vertexShader": {"default": ...})
        // Texture uniforms' images, per shader and uniform name; they win
        // over the file's `= "path"` ("postShaders": {"textures": ...}).
        std::map<std::string, std::map<std::string, std::string>> textures;
    };

    Settings& CurrentSettings();
    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // A Shader asset was renamed or moved: the settings and the preview
    // follow. True if the settings named it (save them).
    bool RenameReference(const std::string& oldReference, const std::string& newReference);
    // The same for an image: Project Settings' textures and Lua's follow.
    bool RenameTextureReference(const std::string& oldReference, const std::string& newReference);
}

#endif // TILKY_ENGINE_POST_SHADERS_HPP
