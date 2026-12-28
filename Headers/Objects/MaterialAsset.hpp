#ifndef TILKY_ENGINE_MATERIALASSET_HPP
#define TILKY_ENGINE_MATERIALASSET_HPP

#include <array>
#include <cmath>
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

    // How Lights fall on it. Nothing else has a direction, so without a Light it looks the same.
    std::string normalMap; // a picture of its bumps, named like texture; empty = flat
    float normalStrength = 1.0f; // 0..MAX_NORMAL_STRENGTH
    bool normalFlipY = false; // made for DirectX: its green goes down, not up
    std::string specularMap; // a picture of what shines and in which colour, black = doesn't; empty = all of texture
    float specularStrength = 0.0f; // 0..1, how bright a Light's highlight is
    float shininess = 0.5f; // 0..1, how small and sharp the highlight is

    // What stays bright however dark it is.
    std::string glowMap; // a picture of what glows and in which colour, black = doesn't; empty = all of texture
    float glowStrength = 0.0f; // 0..MAX_GLOW_STRENGTH, 0 = nothing glows

    // Walls, floors and ceilings only. Needs no Light.
    std::string heightMap; // white = the surface, black = the deepest; empty = flat
    float heightDepth = 3.0f; // world units black looks deep, 0..MAX_HEIGHT_DEPTH

    static constexpr float MAX_NORMAL_STRENGTH = 2.0f;
    static constexpr float MAX_GLOW_STRENGTH = 2.0f;
    static constexpr float MAX_HEIGHT_DEPTH = 16.0f;

    // Every field that names a picture. Some may be empty.
    [[nodiscard]] std::array<std::string*, 5> Pictures() { return {&texture, &normalMap, &specularMap, &glowMap, &heightMap}; }
    [[nodiscard]] std::array<const std::string*, 5> Pictures() const { return {&texture, &normalMap, &specularMap, &glowMap, &heightMap}; }

    // A picture was moved or renamed. True when this named it.
    bool RenamePicture(const std::string& oldReference, const std::string& newReference) {
        bool named = false;
        for (std::string* picture : Pictures()) {
            if (*picture != oldReference) continue;
            *picture = newReference;
            named = true;
        }
        return named;
    }

    // The power the highlight falls off with (Blinn-Phong): 2 to 2048.
    [[nodiscard]] float SpecularExponent() const { return std::exp2(1.0f + 10.0f * shininess); }

    bool operator==(const MaterialAsset& other) const {
        return texture == other.texture && color.x == other.color.x && color.y == other.color.y && color.z == other.color.z &&
               normalMap == other.normalMap && normalStrength == other.normalStrength && normalFlipY == other.normalFlipY &&
               specularMap == other.specularMap && specularStrength == other.specularStrength && shininess == other.shininess &&
               glowMap == other.glowMap && glowStrength == other.glowStrength &&
               heightMap == other.heightMap && heightDepth == other.heightDepth;
    }
};

namespace MaterialIO {
    inline constexpr std::string_view kExtension = ".mat";

    // Whether a texture name is a material's.
    bool IsMaterial(std::string_view name);

    bool Load(const std::filesystem::path& file, MaterialAsset& outAsset, std::string* errorMessage = nullptr);
    bool Save(const std::filesystem::path& file, const MaterialAsset& asset, std::string* errorMessage = nullptr);

    // A picture was moved or renamed: rewrites every .mat in the project
    // that names it, also as its normal, specular, glow or height map. Returns how many.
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
