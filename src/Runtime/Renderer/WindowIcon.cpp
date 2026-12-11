#include "Headers/Runtime/Renderer/WindowIcon.hpp"

#include <filesystem>
#include <string>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;

namespace WindowIcon {
namespace {
    // Big enough for the taskbar and Alt+Tab on high-DPI screens; the
    // system scales it down where it needs less.
    constexpr int SVG_ICON_SIZE = 256;

    // Read through AssetFS so an exported game finds it in Data.pak.
    SDL_Surface* LoadProjectIcon(const std::string& reference) {
        const fs::path path = ProjectManager::GetAssetsPath() / fs::path(reference).lexically_normal();

        std::string bytes;
        if (!AssetFS::ReadFile(path, bytes)) {
            spdlog::warn("Game window icon not found: {}. Using the default icon.", path.string());
            return nullptr;
        }

        SDL_IOStream* stream = SDL_IOFromConstMem(bytes.data(), bytes.size());
        if (stream == nullptr) return nullptr;

        SDL_Surface* icon = IMG_LoadSizedSVG_IO(stream, SVG_ICON_SIZE, SVG_ICON_SIZE);
        SDL_CloseIO(stream);

        if (icon == nullptr)
            spdlog::warn("Game window icon {} couldn't be read as an SVG: {}. Using the default icon.", path.string(), SDL_GetError());
        return icon;
    }

    SDL_Surface* LoadDefaultIcon() {
        const fs::path iconPath = ProjectManager::FindAssetPath(fs::path("LauncherAssets") / "Fox.png");
        SDL_Surface* icon = IMG_Load(iconPath.string().c_str());
        if (icon == nullptr)
            spdlog::warn("Renderer window icon failed to load. This does not break the renderer. Path: {} Error: {}",
                         iconPath.string(), SDL_GetError());
        return icon;
    }
}

void Apply(SDL_Window* window) {
    if (window == nullptr) return;

    const std::string reference = ProjectManager::GetGameWindowSettings().icon;
    SDL_Surface* icon = reference.empty() ? nullptr : LoadProjectIcon(reference);
    if (icon == nullptr) icon = LoadDefaultIcon();
    if (icon == nullptr) return;

    if (!SDL_SetWindowIcon(window, icon))
        spdlog::warn("Failed to set renderer window icon. This does not break the renderer. Error: {}", SDL_GetError());

    SDL_DestroySurface(icon);
}
}
