#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFSImage.hpp"

#include <algorithm>
#include <filesystem>
#include <unordered_map>

#include <SDL3_image/SDL_image.h>

#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;

namespace TextureTiling {
    namespace {
        struct ImageSize {
            fs::file_time_type writeTime{};
            int width = 0;
            int height = 0;
        };

        std::unordered_map<std::string, ImageSize> imageSizeCache;

        // GetTileSizeCached's answers by texture name, for the texels per unit
        // they were worked out with.
        std::unordered_map<std::string, Vector2> tileSizeCache;
        float tileSizeCacheTexelsPerUnit = 0.0f;
        std::uint64_t tileSizeCacheMaterials = 0; // MaterialLibrary::Generation() of them

        // Pixel size of the image at `path`, 0x0 when it can't be read.
        ImageSize ReadImageSize(const fs::path& path) {
            fs::file_time_type writeTime;
            if (!AssetFS::WriteTime(path, writeTime)) return {};

            const std::string key = path.string();
            const auto it = imageSizeCache.find(key);
            if (it != imageSizeCache.end() && it->second.writeTime == writeTime) return it->second;

            ImageSize size;
            size.writeTime = writeTime;

            if (SDL_Surface* surface = AssetFS::IsPacked() ? AssetFS::LoadImage(path) : IMG_Load(key.c_str())) {
                size.width = surface->w;
                size.height = surface->h;
                SDL_DestroySurface(surface);
            }

            imageSizeCache[key] = size;
            return size;
        }
    }

    Vector2 GetTileSize(const std::string& texture) {
        const float texelsPerUnit = (std::max)(ProjectManager::MIN_TEXELS_PER_UNIT, ProjectManager::GetTexelsPerUnit());
        if (texelsPerUnit != tileSizeCacheTexelsPerUnit) {
            tileSizeCache.clear();
            tileSizeCacheTexelsPerUnit = texelsPerUnit;
        }
        if (const std::uint64_t materials = MaterialLibrary::Generation(); materials != tileSizeCacheMaterials) {
            std::erase_if(tileSizeCache, [](const auto& entry) { return MaterialIO::IsMaterial(entry.first); });
            tileSizeCacheMaterials = materials;
        }

        Vector2 tile = {FALLBACK_TILE_SIZE, FALLBACK_TILE_SIZE};

        if (const std::string picture = MaterialLibrary::PictureOf(texture); !picture.empty()) {
            const ImageSize size = ReadImageSize(ProjectManager::GetAssetsPath() / fs::path(picture).lexically_normal());
            if (size.width > 0 && size.height > 0)
                tile = {static_cast<float>(size.width) / texelsPerUnit, static_cast<float>(size.height) / texelsPerUnit};
        }

        tileSizeCache[texture] = tile;
        return tile;
    }

    Vector2 GetTileSizeCached(const std::string& texture) {
        if ((std::max)(ProjectManager::MIN_TEXELS_PER_UNIT, ProjectManager::GetTexelsPerUnit()) == tileSizeCacheTexelsPerUnit &&
            (tileSizeCacheMaterials == MaterialLibrary::Generation() || !MaterialIO::IsMaterial(texture)))
            if (const auto it = tileSizeCache.find(texture); it != tileSizeCache.end()) return it->second;
        return GetTileSize(texture);
    }
}
