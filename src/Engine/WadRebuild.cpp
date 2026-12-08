#include "Headers/Engine/WadRebuild.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <optional>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/WadReader.hpp"

namespace fs = std::filesystem;

namespace WadRebuild {
    namespace {
        std::string Lower(std::string text) {
            std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        // The kinds the import writes ("kind" in the list), pictures first.
        // COMPOSE is a template's picture put together from lumps (WadSwap).
        enum Kind { WALL, FLAT, SPRITE, GRAPHIC, COMPOSE, SOUND, MUSIC, KIND_COUNT };
        constexpr const char* kKindNames[KIND_COUNT] = {"wall", "flat", "sprite", "graphic", "compose", "sound", "music"};

        bool IsAudio(const int kind) { return kind == SOUND || kind == MUSIC; }

        struct Need {
            std::string path;
            std::size_t wad = 0;
            std::vector<std::size_t> stack; // the WADs it's made from, game WAD first, when an add-on WAD is involved
            std::string lump;
            int kind = -1;    // -1: a kind this game doesn't know, never rebuilt
            std::string hash; // Wad::PixelHash for pictures, Wad::DataHash for sounds and music
            ComposeSpec compose; // COMPOSE only
            bool done = false;
        };

        // A WAD's pictures, sounds and songs, decoded the first time a need asks for that kind.
        struct OpenWad {
            fs::path path;
            Wad::File file;
            std::optional<std::map<std::string, Wad::Image>> images[SOUND];
            std::optional<std::map<std::string, Wad::Audio>> audio[KIND_COUNT - SOUND];

            const std::map<std::string, Wad::Image>& Images(const int kind) {
                std::optional<std::map<std::string, Wad::Image>>& cache = images[kind];
                if (!cache) {
                    cache.emplace();
                    std::vector<std::string> warnings;
                    std::vector<Wad::Image> decoded;
                    switch (kind) {
                        case WALL:
                            // A texture pack may have flats and no wall textures.
                            if (file.Find("PNAMES") >= 0 && file.Find("TEXTURE1") >= 0) decoded = Wad::DecodeWalls(file, warnings);
                            break;
                        case FLAT: decoded = Wad::DecodeFlats(file, warnings); break;
                        case SPRITE: decoded = Wad::DecodeSprites(file, warnings); break;
                        default: decoded = Wad::DecodeGraphics(file, warnings); break;
                    }
                    for (Wad::Image& image : decoded) cache->emplace(image.name, std::move(image));
                }
                return *cache;
            }

            const std::map<std::string, Wad::Audio>& Audio(const int kind) {
                std::optional<std::map<std::string, Wad::Audio>>& cache = audio[kind - SOUND];
                if (!cache) {
                    cache.emplace();
                    std::vector<std::string> warnings;
                    for (Wad::Audio& item : kind == SOUND ? Wad::DecodeSounds(file, warnings) : Wad::DecodeMusic(file, warnings))
                        cache->emplace(item.name, std::move(item));
                }
                return *cache;
            }
        };

        // Every .wad in the search folders; files named like a needed WAD first.
        std::vector<fs::path> Candidates(const fs::path& dataRoot, const std::vector<std::string>& wantedNames) {
            std::vector<fs::path> found;
            for (const fs::path& folder : SearchFolders(dataRoot)) {
                std::error_code ec;
                for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                    std::error_code fileEc;
                    if (!it->is_regular_file(fileEc) || Lower(it->path().extension().string()) != ".wad") continue;
                    found.push_back(it->path());
                }
            }

            const auto wanted = [&](const fs::path& path) {
                const std::string name = Lower(path.filename().string());
                return std::ranges::any_of(wantedNames, [&](const std::string& w) { return Lower(w) == name; });
            };
            std::ranges::stable_partition(found, wanted);
            return found;
        }
    }

    bool ParseCompose(const nlohmann::json& spec, ComposeSpec& out) {
        if (!spec.is_object() || !spec.contains("layers") || !spec["layers"].is_array()) return false;
        out.width = spec.value("w", 0);
        out.height = spec.value("h", 0);
        out.layers.clear();
        for (const nlohmann::json& item : spec["layers"]) {
            if (!item.is_object()) return false;
            Wad::Layer layer;
            layer.lump = item.value("lump", "");
            layer.x = item.value("x", 0);
            layer.y = item.value("y", 0);
            layer.flip = item.value("flip", false);
            layer.flat = item.value("flat", false);
            layer.tile = item.value("tile", false);
            if (layer.lump.empty()) return false;
            out.layers.push_back(std::move(layer));
        }
        return out.width > 0 && out.height > 0 && !out.layers.empty();
    }

    nlohmann::json ComposeToJson(const ComposeSpec& spec) {
        nlohmann::json layers = nlohmann::json::array();
        for (const Wad::Layer& layer : spec.layers) {
            nlohmann::json item = {{"lump", layer.lump}, {"x", layer.x}, {"y", layer.y}};
            if (layer.flip) item["flip"] = true;
            if (layer.flat) item["flat"] = true;
            if (layer.tile) item["tile"] = true;
            layers.push_back(std::move(item));
        }
        return {{"w", spec.width}, {"h", spec.height}, {"layers", std::move(layers)}};
    }

    std::vector<fs::path> SearchFolders(const fs::path& dataRoot) {
        std::vector<fs::path> folders = {dataRoot};

        // <Game>.app/Contents/Resources: also beside the .app.
        const fs::path normal = dataRoot.lexically_normal();
        fs::path resources = normal.has_filename() ? normal : normal.parent_path();
        if (resources.filename() == "Resources" && resources.parent_path().filename() == "Contents")
            folders.push_back(resources.parent_path().parent_path().parent_path());

        return folders;
    }

    bool RebuildFromPlayerWads(const fs::path& dataRoot, std::vector<MissingWad>& missing, bool* freedoomAllowedOut) {
        missing.clear();
        if (freedoomAllowedOut != nullptr) *freedoomAllowedOut = false;
        if (!AssetFS::IsPacked()) return true;

        std::string text;
        if (!AssetFS::ReadFile(dataRoot / LIST_FILE, text)) return true; // this game needs no WAD

        const auto started = std::chrono::steady_clock::now();

        const nlohmann::json list = nlohmann::json::parse(text, nullptr, false);
        if (!list.is_object() || !list.contains("wads") || !list.contains("files")) {
            spdlog::error("WAD art: the game's {} is damaged", LIST_FILE);
            missing.push_back({"?", "", 0});
            return false;
        }

        std::vector<MissingWad> wads;
        for (const nlohmann::json& wad : list["wads"]) wads.push_back({wad.value("file", ""), wad.value("game", ""), 0});

        std::vector<Need> needs;
        for (const nlohmann::json& file : list["files"]) {
            Need need;
            need.path = file.value("path", "");
            need.wad = file.value("wad", static_cast<std::size_t>(0));
            need.lump = file.value("lump", "");
            const std::string kind = file.value("kind", "");
            for (int k = 0; k < KIND_COUNT; ++k)
                if (kind == kKindNames[k]) need.kind = k;
            need.hash = file.value(IsAudio(need.kind) ? "data" : "pixels", "");
            if (need.kind == COMPOSE && !ParseCompose(file.value("compose", nlohmann::json()), need.compose)) {
                spdlog::error("WAD art: {} has a damaged recipe", need.path);
                need.kind = -1;
            }
            bool stackOk = true;
            for (const nlohmann::json& index : file.value("stack", nlohmann::json::array())) {
                stackOk = stackOk && index.is_number_unsigned() && index.get<std::size_t>() < wads.size();
                if (stackOk) need.stack.push_back(index.get<std::size_t>());
            }
            if (!stackOk) need.kind = -1;
            if (!need.path.empty() && need.wad < wads.size()) needs.push_back(std::move(need));
        }

        // Export Game's "Players may use a custom WAD instead".
        const bool freedoomAllowed = list.value("freedoom", false);
        if (freedoomAllowedOut != nullptr) *freedoomAllowedOut = freedoomAllowed;

        std::vector<std::string> wantedNames;
        for (const MissingWad& wad : wads) wantedNames.push_back(wad.file);

        std::vector<AssetFS::GeneratedFile> generated;
        std::size_t remaining = needs.size();

        // Takes `need` from a picture or a file of `wad`: exactly the art the
        // export listed, or (by name) whatever this WAD has under that name.
        const auto take = [&](OpenWad& wad, Need& need, const bool exact) {
            if (need.kind < 0) return false;

            if (IsAudio(need.kind)) {
                const std::map<std::string, Wad::Audio>& items = wad.Audio(need.kind);
                const auto it = items.find(need.lump);
                if (it == items.end()) return false;
                if (exact ? Wad::DataHash(it->second.bytes) != need.hash
                          : Lower(fs::path(need.path).extension().string()) != it->second.extension) // an .ogg can't stand in for a .mid
                    return false;
                generated.push_back({need.path, it->second.bytes});
            }
            else if (need.kind == COMPOSE) {
                // Made from whatever this WAD has under the lump names; exact
                // when its pixels match what the export saw.
                std::string error;
                const std::optional<Wad::Image> image = Wad::Compose(wad.file, need.lump, need.compose.width, need.compose.height,
                                                                     need.compose.layers, error);
                if (!image || (exact && Wad::PixelHash(*image) != need.hash)) return false;
                const std::vector<std::uint8_t> png = Wad::EncodeStoredPng(*image);
                generated.push_back({need.path, {png.begin(), png.end()}});
            }
            else {
                const std::map<std::string, Wad::Image>& images = wad.Images(need.kind);
                const auto it = images.find(need.lump);
                if (it == images.end() || (exact && Wad::PixelHash(it->second) != need.hash)) return false;
                const std::vector<std::uint8_t> png = Wad::EncodeStoredPng(it->second);
                generated.push_back({need.path, {png.begin(), png.end()}});
            }

            need.done = true;
            --remaining;
            return true;
        };

        // Every WAD found, kept (with what it decoded) for the by-name pass
        // below when the export allows it.
        std::vector<OpenWad> substitutes;
        // Every WAD that opened, for art made from a game WAD with an add-on on top.
        std::vector<fs::path> gameWads, addOnWads;

        // Each WAD found is tried for whatever is still missing; the art must
        // match exactly, so the version of the WAD doesn't matter.
        for (const fs::path& candidate : Candidates(dataRoot, wantedNames)) {
            if (remaining == 0) break;

            OpenWad wad{candidate};
            std::string error;
            // Any WAD with its own palette: an IWAD, or an add-on WAD that
            // carries its pictures and palette (a texture pack).
            const auto hasPalette = [&] {
                const int palette = wad.file.Find("PLAYPAL");
                return palette >= 0 && wad.file.Lumps()[palette].size >= 768;
            };
            const bool opened = wad.file.Open(candidate, error);
            if (opened) (wad.file.IsIwad() ? gameWads : addOnWads).push_back(candidate);
            if (!opened || !hasPalette()) {
                spdlog::info("WAD art: skipping {} ({})", candidate.string(), error.empty() ? "not a game WAD on its own" : error);
                continue;
            }

            int used = 0;
            for (Need& need : needs)
                if (!need.done && take(wad, need, true)) ++used;

            spdlog::info("WAD art: {} file(s) from {}", used, candidate.string());

            if (freedoomAllowed) substitutes.push_back(std::move(wad));
        }

        // Art made from an add-on WAD loaded over a game WAD: each pair the
        // player has is tried, the add-on on top, for what is still missing.
        const auto stackNeedsLeft = [&] {
            return std::ranges::any_of(needs, [](const Need& need) { return !need.done && need.stack.size() > 1; });
        };
        for (const fs::path& gamePath : gameWads) {
            for (const fs::path& addOnPath : addOnWads) {
                if (!stackNeedsLeft()) break;

                OpenWad stack{addOnPath};
                Wad::File addOn;
                std::string error;
                if (!stack.file.Open(gamePath, error) || !addOn.Open(addOnPath, error) || !stack.file.AddOnTop(addOn, error)) {
                    spdlog::info("WAD art: can't load {} over {} ({})", addOnPath.string(), gamePath.string(), error);
                    continue;
                }

                int used = 0;
                for (Need& need : needs)
                    if (!need.done && need.stack.size() > 1 && take(stack, need, true)) ++used;
                spdlog::info("WAD art: {} file(s) from {} loaded over {}", used, addOnPath.string(), gamePath.string());
            }
        }

        // What no WAD had exactly: a file of the same name from any WAD the
        // player has (Freedoom, a texture pack...). It looks and sounds
        // different, and a picture's size may differ too.
        for (OpenWad& wad : substitutes) {
            if (remaining == 0) break;

            int used = 0;
            for (Need& need : needs)
                if (!need.done && take(wad, need, false)) ++used;

            spdlog::info("WAD art: {} file(s) from {} in place of the original (by name)", used, wad.path.string());
        }

        AssetFS::AddGeneratedFiles(std::move(generated));

        for (const Need& need : needs) {
            if (need.done) continue;
            ++wads[need.wad].missingFiles;
            // Made over a game WAD and the player has none: that one is missing too.
            if (need.stack.size() > 1 && gameWads.empty() && need.stack.front() != need.wad) ++wads[need.stack.front()].missingFiles;
        }
        for (const MissingWad& wad : wads)
            if (wad.missingFiles > 0) missing.push_back(wad);

        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        spdlog::info("WAD art: rebuilt {} of {} file(s) in {} ms", needs.size() - remaining, needs.size(), milliseconds);
        return missing.empty();
    }
}
