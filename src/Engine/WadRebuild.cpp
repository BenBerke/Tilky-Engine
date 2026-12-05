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

        struct Need {
            std::string path;
            std::size_t wad = 0;
            std::string lump;
            bool wall = true;
            std::string pixels;
            bool done = false;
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
            need.wall = file.value("kind", "") == "wall";
            need.pixels = file.value("pixels", "");
            if (!need.path.empty() && need.wad < wads.size()) needs.push_back(std::move(need));
        }

        // Export Game's "Players may use Freedoom instead of the WAD".
        const bool freedoomAllowed = list.value("freedoom", false);
        if (freedoomAllowedOut != nullptr) *freedoomAllowedOut = freedoomAllowed;

        std::vector<std::string> wantedNames;
        for (const MissingWad& wad : wads) wantedNames.push_back(wad.file);

        std::vector<AssetFS::GeneratedFile> generated;
        std::size_t remaining = needs.size();

        // A WAD's pictures, decoded the first time a need asks for them.
        struct OpenWad {
            fs::path path;
            Wad::File file;
            std::optional<std::map<std::string, Wad::Image>> walls, flats;

            const std::map<std::string, Wad::Image>& Decoded(const bool wall) {
                std::optional<std::map<std::string, Wad::Image>>& cache = wall ? walls : flats;
                if (!cache) {
                    std::vector<std::string> warnings;
                    cache.emplace();
                    for (Wad::Image& image : wall ? Wad::DecodeWalls(file, warnings) : Wad::DecodeFlats(file, warnings))
                        cache->emplace(image.name, std::move(image));
                }
                return *cache;
            }
        };

        // Takes `need` from `image`.
        const auto use = [&](Need& need, const Wad::Image& image) {
            const std::vector<std::uint8_t> png = Wad::EncodeStoredPng(image);
            generated.push_back({need.path, {png.begin(), png.end()}});
            need.done = true;
            --remaining;
        };

        // Freedoom WADs found, kept (with what they decoded) for the by-name
        // pass below when the export allows it.
        std::vector<OpenWad> freedoomWads;

        // Each WAD found is tried for whatever is still missing; the art must
        // match exactly, so the version of the WAD doesn't matter.
        for (const fs::path& candidate : Candidates(dataRoot, wantedNames)) {
            if (remaining == 0) break;

            OpenWad wad{candidate};
            std::string error;
            if (!wad.file.Open(candidate, error) || !Wad::UnsupportedReasonKey(wad.file).empty()) {
                spdlog::info("WAD art: skipping {} ({})", candidate.string(), error.empty() ? "not a game WAD" : error);
                continue;
            }

            int used = 0;
            for (Need& need : needs) {
                if (need.done) continue;
                const std::map<std::string, Wad::Image>& images = wad.Decoded(need.wall);
                const auto it = images.find(need.lump);
                if (it == images.end() || Wad::PixelHash(it->second) != need.pixels) continue;
                use(need, it->second);
                ++used;
            }

            spdlog::info("WAD art: {} picture(s) from {}", used, candidate.string());

            if (freedoomAllowed && Wad::Identify(wad.file).status == Wad::Status::Free)
                freedoomWads.push_back(std::move(wad));
        }

        // What no WAD had exactly: Freedoom's picture of the same name, as
        // Doom source ports do with Freedoom. It looks different, and its
        // size may differ too.
        for (OpenWad& wad : freedoomWads) {
            if (remaining == 0) break;

            int used = 0;
            for (Need& need : needs) {
                if (need.done) continue;
                const std::map<std::string, Wad::Image>& images = wad.Decoded(need.wall);
                if (const auto it = images.find(need.lump); it != images.end()) {
                    use(need, it->second);
                    ++used;
                }
            }

            spdlog::info("WAD art: {} picture(s) from {} in place of the original (Freedoom)", used, wad.path.string());
        }

        AssetFS::AddGeneratedFiles(std::move(generated));

        for (const Need& need : needs)
            if (!need.done) ++wads[need.wad].missingFiles;
        for (const MissingWad& wad : wads)
            if (wad.missingFiles > 0) missing.push_back(wad);

        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        spdlog::info("WAD art: rebuilt {} of {} picture(s) in {} ms", needs.size() - remaining, needs.size(), milliseconds);
        return missing.empty();
    }
}
