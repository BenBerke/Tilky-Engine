#ifndef TILKY_ENGINE_GLSLINTELLISENSE_HPP
#define TILKY_ENGINE_GLSLINTELLISENSE_HPP

#include "Headers/Editor/CodeEditor/ScriptIntellisense.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The script editor's help for post shaders (.glsl Shader assets): the
// suggestion list and parameter hints, the GLSL counterpart of
// ScriptIntellisense. It knows GLSL's keywords, types, built-in functions and
// preprocessor directives, the names the engine declares in front of every
// post shader (PostHeader.fs.glsl: uScene, uTime, SceneDepth ...) and the
// names the file declares itself (uniforms, functions, locals, #defines).
// No ImGui in here, so it can be tested headlessly.
//
// Positions are byte offsets into the text as TextEditor::GetText() gives it.
// The results reuse ScriptIntellisense's types so the editor draws both the
// same way.

namespace GlslIntellisense {
    // One name the editor knows without reading the file.
    struct KnownName {
        std::string name;
        ScriptIntellisense::ItemKind kind;
        std::string detail; // signature or type
        std::string doc;
    };

    // GLSL's own functions, the engine's built-ins, keywords and types.
    [[nodiscard]] const std::vector<KnownName>& BuiltInFunctions();
    [[nodiscard]] const std::vector<KnownName>& EngineNames();
    // A vertex shader's (Vertex(), Rendering.vs.glsl): VertexData, VERTEX_*, uTime ...
    [[nodiscard]] const std::vector<KnownName>& VertexEngineNames();
    [[nodiscard]] const std::vector<KnownName>& Keywords(); // keywords and types
    [[nodiscard]] const std::vector<KnownName>& Directives(); // after '#', without it

    // Suggestions at `cursor`. `manual` (Ctrl+Space) shows the list even with
    // fewer than two characters typed. Nothing inside comments or after '.'.
    [[nodiscard]] ScriptIntellisense::Completion Complete(std::string_view text, int cursor, bool manual);

    // The call whose parentheses `cursor` sits in (GLSL's functions, the
    // engine's helpers and the file's own functions), or nullopt.
    [[nodiscard]] std::optional<ScriptIntellisense::SignatureHelp> GetSignatureHelp(std::string_view text, int cursor);
}

#endif // TILKY_ENGINE_GLSLINTELLISENSE_HPP
