#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector4.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"

#include <spdlog/spdlog.h>

#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

// Lua's Renderer table - switches on the renderer drawing the game window,
// and the post shader stack (PostShaders.hpp).
namespace {
    using namespace LuaBindingMetadata;

    void RegisterRendererMetadata() {
        const std::string shaderDoc =
            " `shader` is a Shader field's value (`public Shader effect`) or a path in Assets such as \"Shaders/Glow.glsl\".";

        RegisterType(GlobalTable("Renderer",
            "Switches on the renderer that draws the game, the post shaders: Shader (.glsl) files run over the "
            "whole picture after the world is drawn, before the UI, in the order they were added, and the vertex "
            "shader, which moves the world's corners before they're drawn. Every level starts with Project "
            "Settings' defaults.",
            {},
            {
                Method("SetFullbright", {Param("enabled", "boolean")}, {},
                       "Draws every sector at full light, with no distance darkening or wall shading - "
                       "the same as the runtime editor's Toggle Fullbright. Turns off when the session ends."),
                Method("AddPostShader", {Param("shader", "string")}, {},
                       "Runs this post shader after the ones already on (again on top if it's already on)." + shaderDoc),
                Method("RemovePostShader", {Param("shader", "string")}, {},
                       "Stops this post shader, wherever it is in the list." + shaderDoc),
                Method("SetPostShader", {Param("shader", "string")}, {},
                       "Stops every post shader and runs only this one." + shaderDoc),
                Method("ClearPostShaders", {}, {},
                       "Stops every post shader. The next level starts with the project's default ones again."),
                Method("SetVertexShader", {Param("shader", "string|nil")}, {},
                       "Runs this vertex shader (a Shader file with a `Vertex(inout VertexData v)` function) on the world's "
                       "walls, floors, sprites and models instead of the one running now; nil turns it off. Only one runs at "
                       "a time, and only the picture changes: collision and rays use the real places. The next level starts "
                       "with the project's default (Project Settings > Default Assets) again." + shaderDoc),
                Method("GetVertexShader", {}, "string|nil",
                       "The vertex shader running now, as a path in Assets, or nil."),
                Method("SetShaderParam", {Param("shader", "string"), Param("name", "string"), Param("value", "number|boolean|Vector2|Vector3|Vector4|string")}, {},
                       "Sets one of the shader's own uniforms (`uniform float strength = 1.0;` in its file) until the level "
                       "ends, whether or not the shader is on. Numbers go to float and int uniforms, true/false to bool, "
                       "Vector2/3/4 to vec2/3/4, and an image's path in Assets (\"Textures/Noise.png\") to a sampler2D "
                       "(\"\" = none, reads black)." + shaderDoc),
            }));
    }

    // nil (an empty Shader field) or not a string: nothing to do.
    std::optional<std::string> ShaderArgument(const luau::object& shader, const char* function) {
        if (shader.is<std::string>()) {
            std::string path = shader.as<std::string>();
            if (!path.empty()) return path;
        }
        else if (shader.get_type() != luau::type::lua_nil)
            spdlog::warn("Renderer.{}: the shader must be a Shader field or a path such as \"Shaders/Glow.glsl\"", function);
        return std::nullopt;
    }
}

void LuaScriptSystem::RegisterRendererBindings(luau::state& lua) {
    RegisterRendererMetadata();

    luau::table rendererTable = lua.create_named_table("Renderer");

    // Without a renderer (headless runs) it does nothing.
    rendererTable.set_function("SetFullbright", [](const bool enabled) {
        if (IRenderer* renderer = IRenderer::Current()) renderer->SetFullbright(enabled);
    });

    rendererTable.set_function("AddPostShader", [](const luau::object& shader) {
        if (const auto path = ShaderArgument(shader, "AddPostShader")) PostShaders::Add(*path);
    });

    rendererTable.set_function("RemovePostShader", [](const luau::object& shader) {
        if (const auto path = ShaderArgument(shader, "RemovePostShader")) PostShaders::Remove(*path);
    });

    rendererTable.set_function("SetPostShader", [](const luau::object& shader) {
        if (const auto path = ShaderArgument(shader, "SetPostShader")) PostShaders::Set(*path);
        else PostShaders::ClearStack();
    });

    rendererTable.set_function("ClearPostShaders", [] {
        PostShaders::ClearStack();
    });

    rendererTable.set_function("SetVertexShader", [](const luau::object& shader) {
        const auto path = ShaderArgument(shader, "SetVertexShader");
        PostShaders::SetVertexShader(path ? *path : std::string());
    });

    rendererTable.set_function("GetVertexShader", [](luau::this_state state) -> luau::object {
        const std::string& shader = PostShaders::CurrentVertexShader();
        if (shader.empty()) return luau::lua_nil;
        return luau::make_object(state, shader);
    });

    rendererTable.set_function("SetShaderParam", [](const luau::object& shader, const std::string& name, const luau::object& value) {
        const auto path = ShaderArgument(shader, "SetShaderParam");
        if (!path) return;

        // An image for a sampler2D uniform.
        if (value.is<std::string>()) {
            PostShaders::SetTextureParam(*path, name, value.as<std::string>());
            return;
        }

        PostShaders::UniformValue set;
        if (value.is<bool>()) set.v[0] = value.as<bool>() ? 1.0f : 0.0f;
        else if (value.is<double>()) set.v[0] = static_cast<float>(value.as<double>());
        else if (value.is<Vector2>()) {
            const Vector2 v = value.as<Vector2>();
            set.v[0] = v.x;
            set.v[1] = v.y;
        }
        else if (value.is<Vector3>()) {
            const Vector3 v = value.as<Vector3>();
            set.v[0] = v.x;
            set.v[1] = v.y;
            set.v[2] = v.z;
        }
        else if (value.is<Vector4>()) {
            const Vector4 v = value.as<Vector4>();
            set.v[0] = v.x;
            set.v[1] = v.y;
            set.v[2] = v.z;
            set.v[3] = v.w;
        }
        else {
            spdlog::warn("Renderer.SetShaderParam(\"{}\", \"{}\"): the value must be a number, true/false, a Vector2/3/4 or an image's path", *path, name);
            return;
        }

        PostShaders::SetParam(*path, name, set);
    });
}
