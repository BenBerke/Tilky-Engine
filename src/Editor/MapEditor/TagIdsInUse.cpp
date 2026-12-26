#include "Headers/Editor/MapEditor/TagIdsInUse.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/FlipbookAsset.hpp"
#include "Headers/Objects/ModelAnimationAsset.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/TagRegistry.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace TagIdsInUse {
    namespace {
        // Every key a tag ID is saved under, in levels, prefabs, presets and
        // layouts (LevelSerialization, LevelSerializationEvents): object and
        // filter tags, event/dispatch links, direct calls to tagged objects,
        // relay/reset targets, change tag, locks, component tag fields,
        // flipbook frame calls.
        // A key some other number also uses only costs that number.
        constexpr std::array<std::string_view, 8> TAG_KEYS = {
            "tag", "tagId", "tagIds", "tags", "target", "requiredTag", "targetTags", "noStainTag",
        };

        bool IsTagKey(const std::string& key) {
            for (const std::string_view tagKey : TAG_KEYS)
                if (key == tagKey) return true;
            return false;
        }

        void AddId(const json& value, std::vector<TagId>& out) {
            if (!value.is_number_integer()) return;

            const auto id = value.get<std::int64_t>();
            if (id >= 0 && id < NO_TAG) out.push_back(static_cast<TagId>(id));
        }

        void Collect(const json& node, std::vector<TagId>& out) {
            if (node.is_object()) {
                for (const auto& [key, value] : node.items()) {
                    if (IsTagKey(key)) {
                        if (value.is_array())
                            for (const json& element : value) AddId(element, out);
                        else AddId(value, out);
                    }

                    if (value.is_structured()) Collect(value, out);
                }
            }
            else if (node.is_array()) {
                for (const json& element : node)
                    if (element.is_structured()) Collect(element, out);
            }
        }

        bool HoldsTags(const fs::path& file) {
            const std::string extension = file.extension().string();
            return extension == ".bson" || extension == Prefab::kExtension ||
                   extension == SectorPreset::kExtension || extension == UILayouts::kExtension ||
                   extension == FlipbookIO::kExtension || extension == ModelAnimationIO::kExtension;
        }

        std::vector<TagId> ReadFile(const fs::path& file) {
            std::vector<TagId> ids;

            std::ifstream input(file, std::ios::binary);
            if (!input) return ids;

            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

            json data = json::from_bson(bytes, true, false);
            if (data.is_discarded()) data = json::parse(bytes, nullptr, false);
            if (data.is_discarded()) return ids;

            Collect(data, ids);
            return ids;
        }

        // What each file held when it was last read.
        struct CachedFile {
            fs::file_time_type time;
            std::uintmax_t size = 0;
            std::vector<TagId> ids;
        };

        std::mutex cacheMutex;
        std::unordered_map<std::string, CachedFile> cache;

        void AddFileIds(std::unordered_set<TagId>& reserved) {
            const fs::path assets = ProjectManager::GetAssetsPath();
            if (assets.empty()) return;

            const std::scoped_lock lock(cacheMutex);
            std::unordered_set<std::string> seen;

            for (const fs::path& file : *AssetFileIndex::Files(assets)) {
                if (!HoldsTags(file)) continue;

                std::error_code ec;
                const fs::file_time_type time = fs::last_write_time(file, ec);
                if (ec) continue;
                const std::uintmax_t size = fs::file_size(file, ec);
                if (ec) continue;

                std::string key = file.string();
                CachedFile& cached = cache[key];
                // A new entry's time is the epoch, so it's read too.
                if (cached.time != time || cached.size != size) {
                    cached.time = time;
                    cached.size = size;
                    cached.ids = ReadFile(file);
                }

                reserved.insert(cached.ids.begin(), cached.ids.end());
                seen.insert(std::move(key));
            }

            // Files gone (or another project's): forgotten.
            std::erase_if(cache, [&seen](const auto& entry) { return !seen.contains(entry.first); });
        }

        void AddOpenLevelIds(std::unordered_set<TagId>& reserved) {
            for (const Level& level : LevelManager::loadedLevels) {
                std::vector<TagId> ids;
                Collect(LevelSerialization::LevelToJson(level), ids);
                reserved.insert(ids.begin(), ids.end());
            }
        }
    }

    void Install() {
        TagRegistry::SetReservedIdSource([](std::unordered_set<TagId>& reserved) {
            AddFileIds(reserved);
            AddOpenLevelIds(reserved);
        });
    }
}
