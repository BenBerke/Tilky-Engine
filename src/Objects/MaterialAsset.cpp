#include "Headers/Objects/MaterialAsset.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    // Bumped when the layout changes in a way older engines can't read.
    constexpr int MATERIAL_FORMAT_VERSION = 1;

    void SetMaterialError(std::string* errorMessage, const std::string& message) {
        if (errorMessage != nullptr) *errorMessage = message;
    }

    struct LoadedMaterial {
        std::optional<MaterialAsset> asset; // empty = couldn't be read
        fs::file_time_type writeTime = fs::file_time_type::min(); // min() = no file
        bool unsaved = false; // the editor's version: the file isn't looked at
    };

    std::mutex materialMutex;
    std::map<std::string, LoadedMaterial> loadedMaterials;
    std::string lastPolled;
    std::atomic<std::uint64_t> materialGeneration{1};

    fs::path MaterialPath(const std::string& reference) {
        return ProjectManager::GetAssetsPath() / fs::path(reference).lexically_normal();
    }

    LoadedMaterial ReadMaterial(const std::string& reference) {
        LoadedMaterial material;
        const fs::path file = MaterialPath(reference);
        // Read first: a write during the load is then seen as a change.
        if (!AssetFS::WriteTime(file, material.writeTime)) material.writeTime = fs::file_time_type::min();

        MaterialAsset asset;
        std::string error;
        if (MaterialIO::Load(file, asset, &error)) material.asset = std::move(asset);
        else spdlog::error("Material '{}' could not be loaded: {}", reference, error);
        return material;
    }
}

namespace MaterialIO {
    bool IsMaterial(const std::string_view name) {
        if (name.size() <= kExtension.size()) return false;
        return std::ranges::equal(name.substr(name.size() - kExtension.size()), kExtension,
                                  [](const char a, const char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
    }

    bool Load(const fs::path& file, MaterialAsset& outAsset, std::string* errorMessage) {
        std::vector<std::uint8_t> bsonData;
        if (!AssetFS::ReadFile(file, bsonData)) {
            SetMaterialError(errorMessage, "Could not open material file: " + file.string());
            return false;
        }

        try {
            const json data = json::from_bson(bsonData);
            MaterialAsset asset;
            asset.texture = data.value("texture", std::string{});
            if (IsMaterial(asset.texture)) asset.texture.clear();

            if (const json color = data.value("color", json::array()); color.size() == 3)
                asset.color = {color[0].get<float>(), color[1].get<float>(), color[2].get<float>()};

            const MaterialAsset defaults;
            asset.normalMap = data.value("normalMap", std::string{});
            if (IsMaterial(asset.normalMap)) asset.normalMap.clear();
            asset.normalStrength = std::clamp(data.value("normalStrength", defaults.normalStrength), 0.0f, MaterialAsset::MAX_NORMAL_STRENGTH);
            asset.normalFlipY = data.value("normalFlipY", defaults.normalFlipY);
            asset.specularMap = data.value("specularMap", std::string{});
            if (IsMaterial(asset.specularMap)) asset.specularMap.clear();
            asset.specularStrength = std::clamp(data.value("specularStrength", defaults.specularStrength), 0.0f, 1.0f);
            asset.shininess = std::clamp(data.value("shininess", defaults.shininess), 0.0f, 1.0f);
            asset.glowMap = data.value("glowMap", std::string{});
            if (IsMaterial(asset.glowMap)) asset.glowMap.clear();
            asset.glowStrength = std::clamp(data.value("glowStrength", defaults.glowStrength), 0.0f, MaterialAsset::MAX_GLOW_STRENGTH);
            asset.heightMap = data.value("heightMap", std::string{});
            if (IsMaterial(asset.heightMap)) asset.heightMap.clear();
            asset.heightDepth = std::clamp(data.value("heightDepth", defaults.heightDepth), 0.0f, MaterialAsset::MAX_HEIGHT_DEPTH);
            outAsset = std::move(asset);
        }
        catch (const std::exception& e) {
            SetMaterialError(errorMessage, "Failed to read material " + file.string() + ": " + e.what());
            return false;
        }
        return true;
    }

    bool Save(const fs::path& file, const MaterialAsset& asset, std::string* errorMessage) {
        std::vector<std::uint8_t> bsonData;

        try {
            bsonData = json::to_bson({{"version", MATERIAL_FORMAT_VERSION},
                                      {"texture", asset.texture},
                                      {"color", json::array({asset.color.x, asset.color.y, asset.color.z})},
                                      {"normalMap", asset.normalMap},
                                      {"normalStrength", asset.normalStrength},
                                      {"normalFlipY", asset.normalFlipY},
                                      {"specularMap", asset.specularMap},
                                      {"specularStrength", asset.specularStrength},
                                      {"shininess", asset.shininess},
                                      {"glowMap", asset.glowMap},
                                      {"glowStrength", asset.glowStrength},
                                      {"heightMap", asset.heightMap},
                                      {"heightDepth", asset.heightDepth}});
        }
        catch (const std::exception& e) {
            SetMaterialError(errorMessage, "Failed to encode material " + file.string() + ": " + e.what());
            return false;
        }

        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        if (!stream.is_open()) {
            SetMaterialError(errorMessage, "Could not open material file for saving: " + file.string());
            return false;
        }

        stream.write(reinterpret_cast<const char*>(bsonData.data()), static_cast<std::streamsize>(bsonData.size()));
        stream.close();
        if (!stream) {
            SetMaterialError(errorMessage, "Failed to write material file: " + file.string());
            return false;
        }
        return true;
    }

    int RenameTextureReferenceInProject(const std::string& oldReference, const std::string& newReference) {
        if (oldReference == newReference) return 0;

        const fs::path assetsPath = ProjectManager::GetAssetsPath();
        int rewritten = 0;

        const std::shared_ptr<const AssetFileIndex::FileList> files = AssetFileIndex::Files(assetsPath);
        for (const fs::path& file : *files) {
            if (!IsMaterial(file.filename().string())) continue;

            MaterialAsset asset;
            std::string error;
            if (!Load(file, asset, &error)) {
                spdlog::warn("Texture rename: skipped a material that could not be read: {}", error);
                continue;
            }
            if (!asset.RenamePicture(oldReference, newReference)) continue;

            if (!Save(file, asset, &error)) {
                spdlog::error("Texture rename: {}", error);
                continue;
            }

            MaterialLibrary::Invalidate(file.lexically_relative(assetsPath).generic_string());
            ++rewritten;
        }
        return rewritten;
    }
}

namespace MaterialLibrary {
    std::optional<MaterialAsset> Get(const std::string& reference) {
        if (reference.empty()) return std::nullopt;

        const std::lock_guard lock(materialMutex);
        auto found = loadedMaterials.find(reference);
        if (found == loadedMaterials.end()) found = loadedMaterials.emplace(reference, ReadMaterial(reference)).first;
        return found->second.asset;
    }

    std::string PictureOf(const std::string& name) {
        if (!MaterialIO::IsMaterial(name)) return name;
        const std::optional<MaterialAsset> material = Get(name);
        return material ? material->texture : std::string{};
    }

    void Set(const std::string& reference, const MaterialAsset& asset) {
        if (reference.empty()) return;

        const std::lock_guard lock(materialMutex);
        LoadedMaterial& material = loadedMaterials[reference];
        material.unsaved = true;
        if (material.asset == asset) return;
        material.asset = asset;
        ++materialGeneration;
    }

    void Invalidate(const std::string& reference) {
        const std::lock_guard lock(materialMutex);
        if (loadedMaterials.erase(reference) > 0) ++materialGeneration;
    }

    void Poll() {
        constexpr size_t FILES_PER_CALL = 4;

        const std::lock_guard lock(materialMutex);
        for (size_t i = 0; i < std::min(loadedMaterials.size(), FILES_PER_CALL); ++i) {
            auto next = loadedMaterials.upper_bound(lastPolled);
            if (next == loadedMaterials.end()) next = loadedMaterials.begin();
            lastPolled = next->first;
            if (next->second.unsaved) continue;

            fs::file_time_type writeTime;
            if (!AssetFS::WriteTime(MaterialPath(next->first), writeTime)) writeTime = fs::file_time_type::min();
            if (writeTime == next->second.writeTime) continue;

            next->second = ReadMaterial(next->first);
            ++materialGeneration;
        }
    }

    std::uint64_t Generation() {
        return materialGeneration;
    }
}
