#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"

#include <sol/sol.hpp>

// Lua's Renderer table - switches on the renderer drawing the game window.
namespace {
    using namespace LuaBindingMetadata;

    void RegisterRendererMetadata() {
        RegisterType(GlobalTable("Renderer",
            "Switches on the renderer that draws the game.",
            {},
            {
                Method("SetFullbright", {Param("enabled", "boolean")}, {},
                       "Draws every sector at full light, with no distance darkening or wall shading - "
                       "the same as the runtime editor's Toggle Fullbright. Turns off when the session ends."),
            }));
    }
}

void LuaScriptSystem::RegisterRendererBindings(sol::state& lua) {
    RegisterRendererMetadata();

    sol::table rendererTable = lua.create_named_table("Renderer");

    // Without a renderer (headless runs) it does nothing.
    rendererTable.set_function("SetFullbright", [](const bool enabled) {
        if (IRenderer* renderer = IRenderer::Current()) renderer->SetFullbright(enabled);
    });
}
