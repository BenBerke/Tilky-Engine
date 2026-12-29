#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFSImage.hpp"

#include <algorithm>
#include <filesystem>
#include <unordered_map>
#include <utility>
#include <vector>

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

        // Which pixels of an image are drawn on a sprite.
        struct ImageMask {
            fs::file_time_type writeTime{};
            int width = 0; // 0x0 when it can't be read
            int height = 0;
            std::vector<bool> shows; // row by row from the top
            float reach = 0.5f;      // VisibleReachCached
        };

        std::unordered_map<std::string, ImageMask> imageMaskCache; // by the picture's path under Assets

        const ImageMask& ReadImageMask(const std::string& picture, const bool checkFile) {
            const auto it = imageMaskCache.find(picture);
            if (it != imageMaskCache.end() && !checkFile) return it->second;

            const fs::path path = ProjectManager::GetAssetsPath() / fs::path(picture).lexically_normal();
            fs::file_time_type writeTime{};
            const bool exists = !picture.empty() && AssetFS::WriteTime(path, writeTime);
            if (it != imageMaskCache.end() && it->second.writeTime == writeTime) return it->second;

            ImageMask mask;
            mask.writeTime = writeTime;

            SDL_Surface* loaded = !exists ? nullptr : AssetFS::IsPacked() ? AssetFS::LoadImage(path) : IMG_Load(path.string().c_str());
            SDL_Surface* surface = loaded != nullptr ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
            SDL_DestroySurface(loaded);

            if (surface != nullptr) {
                // Rendering.fs.glsl discards a sprite's pixels below alpha 0.1.
                constexpr int LEAST_ALPHA = 26;

                mask.width = surface->w;
                mask.height = surface->h;
                mask.shows.resize(static_cast<size_t>(surface->w) * surface->h);

                int left = surface->w;
                int right = -1;
                for (int y = 0; y < surface->h; ++y) {
                    const auto* row = static_cast<const unsigned char*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch;
                    for (int x = 0; x < surface->w; ++x) {
                        if (row[x * 4 + 3] < LEAST_ALPHA) continue;
                        mask.shows[static_cast<size_t>(y) * surface->w + x] = true;
                        left = (std::min)(left, x);
                        right = (std::max)(right, x);
                    }
                }
                if (right >= left) {
                    const auto width = static_cast<float>(surface->w);
                    mask.reach = (std::max)(0.5f - static_cast<float>(left) / width, static_cast<float>(right + 1) / width - 0.5f);
                }
                SDL_DestroySurface(surface);
            }

            return imageMaskCache[picture] = std::move(mask);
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

    bool ShowsAt(const std::string& texture, const float u, const float v) {
        const ImageMask& mask = ReadImageMask(MaterialLibrary::PictureOf(texture), true);
        if (mask.shows.empty()) return true;

        const int x = std::clamp(static_cast<int>(u * static_cast<float>(mask.width)), 0, mask.width - 1);
        const int y = std::clamp(static_cast<int>(v * static_cast<float>(mask.height)), 0, mask.height - 1);
        return mask.shows[static_cast<size_t>(y) * mask.width + x];
    }

    float VisibleReachCached(const std::string& texture) {
        return ReadImageMask(MaterialLibrary::PictureOf(texture), false).reach;
    }
}
