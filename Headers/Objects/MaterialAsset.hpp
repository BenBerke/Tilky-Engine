#ifndef TILKY_ENGINE_MATERIALASSET_HPP
#define TILKY_ENGINE_MATERIALASSET_HPP

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "Headers/Math/Vector/Vector3.hpp"

// A picture and how it looks, stored in a .mat file (BSON). Anything that
// takes a picture (walls, floors, sprites, flipbooks, UI images, Lua) takes a
// .mat by the same kind of name, "Materials/Brick.mat". Where the picture sits
// (offset, scale, scrolling) stays with whatever uses it.
struct MaterialAsset {
    std::string texture; // the picture, Assets-relative with its extension. Never another .mat
    Vector3 color = {1.0f, 1.0f, 1.0f}; // multiplies the picture; how see-through it is stays with its user

    bool operator==(const MaterialAsset& other) const {
        return texture == other.texture && color.x == other.color.x && color.y == other.color.y && color.z == other.color.z;
    }
};

namespace MaterialIO {
    inline constexpr std::string_view kExtension = ".mat";

    // Whether a texture name is a material's.
    bool IsMaterial(std::string_view name);

    bool Load(const std::filesystem::path& file, MaterialAsset& outAsset, std::string* errorMessage = nullptr);
    bool Save(const std::filesystem::path& file, const MaterialAsset& asset, std::string* errorMessage = nullptr);

    // The picture was moved or renamed: rewrites every .mat in the project
    // that names it. Returns how many.
    int RenameTextureReferenceInProject(const std::string& oldReference, const std::string& newReference);
}

// Loaded .mat files by Assets-relative reference. Safe on any thread.
namespace MaterialLibrary {
    // Empty when it can't be read (reported once).
    std::optional<MaterialAsset> Get(const std::string& reference);

    // The picture file behind a texture name: the material's (empty when it
    // has none), or the name itself when it isn't a material.
    std::string PictureOf(const std::string& name);

    // The Material editor's unsaved version, shown until Invalidate.
    void Set(const std::string& reference, const MaterialAsset& asset);

    // Read the file again the next time it's asked for.
    void Invalidate(const std::string& reference);

    // The editor: notices .mat files changed or deleted outside it. Looks at a
    // few files per call, so call it every frame.
    void Poll();

    // Goes up whenever a loaded material changed.
    std::uint64_t Generation();
}

#endif //TILKY_ENGINE_MATERIALASSET_HPP
