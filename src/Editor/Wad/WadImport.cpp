#include "Headers/Editor/Wad/WadImport.hpp"
#include "Headers/Engine/CpuThreads.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "imgui.h"
#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Editor/Wad/WadFolders.hpp"
#include "Headers/Editor/Wad/WadLevels.hpp"
#include "Headers/Editor/Wad/WadSwap.hpp"
#include "Headers/Engine/WadReader.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    const std::string& Loc(const char* key) { return Localisation::Get(key); }

    std::string LocFmt(const char* key, const std::initializer_list<std::string> args) {
        std::string text = Localisation::Get(key);
        std::size_t position = 0;
        for (const std::string& arg : args) {
            position = text.find("%s", position);
            if (position == std::string::npos) break;
            text.replace(position, 2, arg);
            position += arg.size();
        }
        return text;
    }

    // Paths go into the registry as UTF-8.
    std::string PathToUtf8(const fs::path& path) {
        const std::u8string text = path.u8string();
        return {text.begin(), text.end()};
    }

    fs::path PathFromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

    Wad::Status StatusFromName(const std::string& name) {
        if (name == "commercial") return Wad::Status::Commercial;
        if (name == "free") return Wad::Status::Free;
        return Wad::Status::Unknown;
    }

    std::string StatusName(const Wad::Status status) {
        switch (status) {
            case Wad::Status::Commercial: return "commercial";
            case Wad::Status::Free: return "free";
            case Wad::Status::Unknown: return "unknown";
        }
        return "unknown";
    }
}

namespace {
    // `path` relative to Assets with '/' separators, or empty if it isn't under Assets.
    std::string AssetKey(const fs::path& path) {
        const fs::path assets = ProjectManager::GetAssetsPath();
        if (assets.empty()) return {};

        const fs::path relative = path.lexically_normal().lexically_relative(assets.lexically_normal());
        if (relative.empty() || *relative.begin() == ".." || relative == ".") return {};
        return relative.generic_string();
    }

    json LoadRegistry() {
        const fs::path file = WadAssets::RegistryPath();
        std::error_code ec;
        if (file.empty() || !fs::exists(file, ec)) return json::object();

        std::ifstream in(file);
        json registry = json::parse(in, nullptr, false);
        if (registry.is_discarded() || !registry.is_object()) {
            spdlog::error("WAD assets: {} is damaged; starting a new one", file.string());
            return json::object();
        }
        return registry;
    }

    bool SaveRegistry(const json& registry) {
        const fs::path file = WadAssets::RegistryPath();
        if (file.empty()) return false;

        const fs::path temporary = fs::path(file).concat(".tmp");
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            if (!out) {
                spdlog::error("WAD assets: could not write {}", temporary.string());
                return false;
            }
            out << registry.dump(2) << '\n';
        }

        std::error_code ec;
        fs::rename(temporary, file, ec);
        if (ec) {
            spdlog::error("WAD assets: could not replace {}: {}", file.string(), ec.message());
            return false;
        }
        return true;
    }
}

// ============================================================
// Registry
// ============================================================

namespace WadAssets {
    namespace {
        // Whether `key` is `prefix` itself or lies under the folder `prefix`.
        bool IsUnder(const std::string& key, const std::string& prefix) {
            return key == prefix || (key.size() > prefix.size() && key.compare(0, prefix.size(), prefix) == 0 && key[prefix.size()] == '/');
        }

        // Moves every asset under `from` to the same place under `to` (an
        // empty `to` forgets them); `keepOld` keeps the old entries too (a copy).
        void Remap(const fs::path& from, const fs::path& to, const bool keepOld) {
            const std::string fromKey = AssetKey(from);
            if (fromKey.empty()) return;
            const std::string toKey = AssetKey(to); // empty = moved out of Assets: forget it

            json registry = LoadRegistry();
            if (!registry.contains("assets") || !registry["assets"].is_object()) return;

            json& assets = registry["assets"];
            std::vector<std::pair<std::string, json>> moved;
            for (auto it = assets.begin(); it != assets.end(); ++it)
                if (IsUnder(it.key(), fromKey)) moved.emplace_back(it.key(), it.value());

            if (moved.empty()) return;

            for (auto& [key, entry] : moved) {
                if (!keepOld) assets.erase(key);
                if (!toKey.empty()) assets[toKey + key.substr(fromKey.size())] = std::move(entry);
            }

            SaveRegistry(registry);
        }
    }

    fs::path RegistryPath() {
        const fs::path project = ProjectManager::GetProjectFolder();
        return project.empty() ? fs::path() : project / "WadAssets.json";
    }

    std::optional<Origin> Find(const fs::path& assetAbsolutePath) {
        const std::string key = AssetKey(assetAbsolutePath);
        if (key.empty()) return std::nullopt;

        const json registry = LoadRegistry();
        if (!registry.contains("assets") || !registry["assets"].contains(key)) return std::nullopt;

        const json& entry = registry["assets"][key];
        Origin origin;
        origin.wadMd5 = entry.value("wad", "");
        origin.lump = entry.value("lump", "");
        origin.kind = entry.value("kind", "");
        origin.copyrighted = entry.value("copyrighted", true);
        if (registry.contains("wads") && registry["wads"].contains(origin.wadMd5))
            origin.wadFile = registry["wads"][origin.wadMd5].value("file", "");
        return origin;
    }

    bool HasCopyrighted() {
        const json registry = LoadRegistry();
        if (!registry.contains("assets") || !registry["assets"].is_object()) return false;
        for (const json& entry : registry["assets"])
            if (entry.is_object() && entry.value("copyrighted", true)) return true;
        return false;
    }

    void OnRenamed(const fs::path& from, const fs::path& to) { Remap(from, to, false); }
    void OnCopied(const fs::path& from, const fs::path& to) { Remap(from, to, true); }
    void OnDeleted(const fs::path& path) { Remap(path, fs::path(), false); }
}

// ============================================================
// Import
// ============================================================

namespace WadImport {
    namespace {
        enum class Phase { Confirm, Working, Converting, Done };

        // Not movable (atomics, the worker): lives in place in `session`.
        struct Session {
            const void* owner = nullptr;
            fs::path wadPath;
            fs::path assetsRoot;
            std::unique_ptr<Wad::File> wad;
            Wad::Identity identity;
            fs::path destination;
            fs::path browseFolder; // where the file picker starts (the Asset Browser's folder)
            int unknownChoice = 0; // 0 = treat as copyrighted, 1 = free to redistribute
            Phase phase = Phase::Confirm;

            // An add-on WAD (PWAD) is imported on top of a game WAD (IWAD)
            // imported earlier, which the user picks from `bases`. Only what
            // the add-on adds or changes is extracted.
            struct Base {
                std::string md5, file, game;
                fs::path path; // where it was imported from (empty for imports before paths were kept)
                std::string folder; // Assets-relative folder its art went to ("WAD/DOOM2"); empty if none is left
                Wad::Status status = Wad::Status::Unknown;
                bool copyrighted = true;
            };
            bool pwad = false;
            std::vector<Base> bases;
            int baseIndex = 0;
            std::unique_ptr<Wad::File> base; // the chosen game WAD, opened; null while it can't be used
            std::string baseProblem;         // why not
            std::unique_ptr<Wad::File> stacked; // the game WAD with the add-on on top, kept for the maps
            int unchanged = 0;               // the add-on's files left out for being the same as the game WAD's

            // Replacing the template's own art too (WadSwap): offered only in
            // a project made from a template that ships the recipes.
            std::vector<std::string> swapGroups; // empty: not offered
            bool swap = true;
            std::map<std::string, bool> swapChosen;
            std::atomic<bool> swapping{false}; // the worker has moved on to the swap
            WadSwap::Result swapResult;

            // Turning its maps into levels (WadLevels): offered when the WAD
            // has maps and the project ships WadLevels.json. Main thread, one
            // map a frame, after extraction.
            std::vector<std::string> maps; // empty: not offered
            bool convert = true;
            nlohmann::json recipe;
            std::size_t nextMap = 0;
            std::vector<WadLevels::MapResult> mapResults;
            bool justOpened = true;
            std::string summary;
            std::string error;

            // Extraction runs on `worker`; the dialog shows its progress.
            std::thread worker;
            std::atomic<int> progressDone{0};
            std::atomic<int> progressTotal{0};
            std::atomic<bool> workerFinished{false};

            Session() = default;
            Session(const Session&) = delete;
            Session& operator=(const Session&) = delete;
            ~Session() {
                if (worker.joinable()) worker.join();
            }
        };

        std::optional<Session> session;

        // The system's file picker answers on its own thread.
        std::mutex pickedMutex;
        std::optional<fs::path> pickedBase;

        // The editor's working folder before the picker opened. Windows' Open
        // dialog changes it to wherever the user browsed (OFN_NOCHANGEDIR does
        // nothing for Open dialogs), and the editor saves imgui.ini and reads
        // other files relative to it.
        fs::path folderBeforePicker;

        void SDLCALL BasePicked(void*, const char* const* fileList, int) {
            if (!folderBeforePicker.empty()) {
                std::error_code ec;
                fs::current_path(folderBeforePicker, ec);
            }
            if (fileList == nullptr || fileList[0] == nullptr) return; // error or cancelled
            std::lock_guard lock(pickedMutex);
            pickedBase = PathFromUtf8(fileList[0]);
        }

        // The folder each kind of asset goes in, under the WAD's folder.
        const char* KindFolder(const std::string& kind) {
            if (kind == "wall") return "Walls";
            if (kind == "flat") return "Flats";
            if (kind == "sprite") return "Sprites";
            if (kind == "graphic") return "Graphics";
            if (kind == "sound") return "Sounds";
            if (kind == "music") return "Music";
            return nullptr;
        }

        // The WAD's folder an extracted asset is in: the parent of its kind's
        // folder, however deep it was sorted (WAD/DOOM2/Walls/Metal/X.png ->
        // WAD/DOOM2). Empty when the path has no such folder.
        std::string WadFolderOf(const std::string& assetKey, const std::string& kind) {
            const char* kindFolder = KindFolder(kind);
            if (kindFolder == nullptr) return {};
            for (fs::path folder = fs::path(assetKey).parent_path(); !folder.empty(); folder = folder.parent_path())
                if (folder.filename() == kindFolder) return folder.parent_path().generic_string();
            return {};
        }

        // Every game WAD (IWAD) imported into this project, from the registry.
        std::vector<Session::Base> ImportedGameWads(const json& registry) {
            std::vector<Session::Base> bases;
            if (!registry.contains("wads") || !registry["wads"].is_object()) return bases;
            for (auto it = registry["wads"].begin(); it != registry["wads"].end(); ++it) {
                const json& entry = it.value();
                if (!entry.is_object() || entry.value("pwad", false)) continue;
                Session::Base base;
                base.md5 = it.key();
                base.file = entry.value("file", "");
                base.game = entry.value("game", "");
                base.path = PathFromUtf8(entry.value("path", ""));
                base.status = StatusFromName(entry.value("status", ""));
                base.copyrighted = entry.value("copyrighted", true);
                // Where its own extraction went (not files a template swap wrote with its art).
                if (registry.contains("assets") && registry["assets"].is_object())
                    for (auto asset = registry["assets"].begin(); asset != registry["assets"].end() && base.folder.empty(); ++asset)
                        if (asset.value().is_object() && asset.value().value("wad", "") == base.md5 && !asset.value().value("template", false))
                            base.folder = WadFolderOf(asset.key(), asset.value().value("kind", ""));
                bases.push_back(std::move(base));
            }
            return bases;
        }

        // Opens `path` as the chosen game WAD: it must be the very file
        // imported (same MD5). `remember` saves its place in the registry.
        void OpenBase(Session& s, const fs::path& path, const bool remember) {
            Session::Base& chosen = s.bases[s.baseIndex];
            s.base.reset();

            auto file = std::make_unique<Wad::File>();
            std::string error;
            if (!file->Open(path, error)) {
                s.baseProblem = LocFmt("editor.wad_import.pwad_base_unreadable", {PathToUtf8(path.filename()), error});
                return;
            }
            if (Wad::ToHex(file->FileMd5()) != chosen.md5) {
                s.baseProblem = LocFmt("editor.wad_import.pwad_base_different", {PathToUtf8(path.filename()), chosen.file});
                return;
            }

            s.base = std::move(file);
            s.baseProblem.clear();
            if (!remember || chosen.path == path) return;

            chosen.path = path;
            json registry = LoadRegistry();
            if (registry.contains("wads") && registry["wads"].contains(chosen.md5)) {
                registry["wads"][chosen.md5]["path"] = PathToUtf8(path);
                SaveRegistry(registry);
            }
        }

        void SelectBase(Session& s, const int index) {
            s.baseIndex = index;
            s.base.reset();
            const Session::Base& chosen = s.bases[index];
            std::error_code ec;
            if (chosen.path.empty() || !fs::is_regular_file(chosen.path, ec)) {
                s.baseProblem = chosen.path.empty() ? LocFmt("editor.wad_import.pwad_base_unknown_place", {chosen.file})
                                                    : LocFmt("editor.wad_import.pwad_base_missing", {chosen.file, PathToUtf8(chosen.path)});
                return;
            }
            OpenBase(s, chosen.path, false);
        }

        // A WAD name as a file name: characters Windows refuses become '^'
        // (SLADE's choice for the '\' in names like VILE\), and DOS device
        // names get a '_' so Windows will create them.
        std::string SafeFileName(const std::string& name) {
            std::string safe;
            for (const char c : name) {
                const bool bad = static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
                safe += bad ? '^' : c;
            }
            while (!safe.empty() && (safe.back() == '.' || safe.back() == ' ')) safe.back() = '_';
            if (safe.empty()) safe = "_";

            std::string upper = safe;
            std::ranges::transform(upper, upper.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
            static const std::vector<std::string> kDeviceNames = {
                "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
            };
            if (std::ranges::find(kDeviceNames, upper) != kDeviceNames.end()) safe += '_';
            return safe;
        }

        // Assets/WAD/<WAD name>: the folder this WAD went to before (same
        // file hash) is reused, otherwise a free one.
        fs::path ChooseDestination(const fs::path& assetsRoot, const fs::path& wadPath, const std::string& wadMd5) {
            const fs::path parent = assetsRoot / "WAD";
            const std::string stem = SafeFileName(wadPath.stem().string());

            for (int suffix = 1;; ++suffix) {
                const fs::path candidate = parent / (suffix == 1 ? stem : stem + " (" + std::to_string(suffix) + ")");
                std::error_code ec;
                if (!fs::exists(candidate, ec)) return candidate;

                // Taken: ours only if the registry says it holds this WAD's files.
                const std::string folderKey = AssetKey(candidate);
                const json registry = LoadRegistry();
                bool sameWad = false;
                if (!folderKey.empty() && registry.contains("assets") && registry["assets"].is_object())
                    for (auto it = registry["assets"].begin(); it != registry["assets"].end() && !sameWad; ++it)
                        sameWad = it.key().starts_with(folderKey + "/") && it.value().value("wad", "") == wadMd5;
                if (sameWad) return candidate;
            }
        }

        bool WritePng(const Wad::Image& image, const fs::path& path, std::string& error) {
            SDL_Surface* surface = SDL_CreateSurfaceFrom(image.width, image.height, SDL_PIXELFORMAT_RGBA32,
                                                         const_cast<std::uint8_t*>(image.rgba.data()), image.width * 4);
            if (surface == nullptr) {
                error = SDL_GetError();
                return false;
            }

            const bool written = IMG_SavePNG(surface, path.string().c_str());
            if (!written) error = SDL_GetError();
            SDL_DestroySurface(surface);
            return written;
        }

        bool WriteBytes(const std::vector<std::uint8_t>& bytes, const fs::path& path, std::string& error) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!out) error = "could not write the file";
            return static_cast<bool>(out);
        }

        std::string FileMd5(const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return Wad::ToHex(Wad::ComputeMd5(bytes.data(), bytes.size()));
        }

        // Drops every item the game WAD alone decodes the same (same name and
        // hash): what's left is what the add-on WAD adds or changes.
        template <typename T, typename Decode, typename Hash>
        void KeepChanged(std::vector<T>& items, const Wad::File& base, Decode decode, Hash hash, int& unchanged) {
            std::unordered_map<std::string, std::string> baseHashes;
            {
                std::vector<std::string> ignored; // the game WAD's own warnings were shown when it was imported
                for (const T& item : decode(base, ignored)) baseHashes.emplace(item.name, hash(item));
            }
            const auto before = items.size();
            std::erase_if(items, [&](const T& item) {
                const auto found = baseHashes.find(item.name);
                return found != baseHashes.end() && found->second == hash(item);
            });
            unchanged += static_cast<int>(before - items.size());
        }

        void Extract(Session& s) {
            const auto started = std::chrono::steady_clock::now();
            // The user always answers, for a game WAD as for an add-on.
            const bool copyrighted = s.unknownChoice == 0;
            // Automatic detection, turned off:
            // const bool copyrighted = s.pwad ? s.unknownChoice == 0
            //                                 : s.identity.status == Wad::Status::Commercial ||
            //                                       (s.identity.status == Wad::Status::Unknown && s.unknownChoice == 0);
            const std::string wadMd5 = Wad::ToHex(s.wad->FileMd5());

            // An add-on WAD is read loaded over its game WAD, as Doom loads it.
            const Wad::File* source = s.wad.get();
            std::vector<std::string> stack; // the stack's MD5s, game WAD first
            std::uint32_t copyrightedSources = copyrighted ? Wad::SourceBit(0) : 0;
            const Session::Base* base = s.pwad ? &s.bases[s.baseIndex] : nullptr;
            if (s.pwad) {
                std::string error;
                s.stacked = std::make_unique<Wad::File>(*s.base);
                if (!s.stacked->AddOnTop(*s.wad, error)) {
                    s.stacked.reset();
                    s.error = LocFmt("editor.wad_import.error.read", {s.wadPath.filename().string(), error});
                    return;
                }
                source = s.stacked.get();
                stack = {base->md5, wadMd5};
                copyrightedSources = (base->copyrighted ? Wad::SourceBit(0) : 0) | (copyrighted ? Wad::SourceBit(1) : 0);
            }

            std::vector<std::string> warnings;
            std::vector<Wad::Image> walls = Wad::DecodeWalls(*source, warnings);
            std::vector<Wad::Image> flats = Wad::DecodeFlats(*source, warnings);
            std::vector<Wad::Image> sprites = Wad::DecodeSprites(*source, warnings);
            std::vector<Wad::Image> graphics = Wad::DecodeGraphics(*source, warnings);
            std::vector<Wad::Audio> sounds = Wad::DecodeSounds(*source, warnings);
            std::vector<Wad::Audio> music = Wad::DecodeMusic(*source, warnings);

            if (s.pwad) {
                // Wall patches it keeps outside P_START...P_END are parts of
                // walls, not pictures of their own.
                const std::vector<std::string> patchList = Wad::PatchNames(*source);
                const std::set<std::string> patches(patchList.begin(), patchList.end());
                std::erase_if(graphics, [&](const Wad::Image& image) { return patches.contains(image.name); });

                s.unchanged = 0;
                const auto pixels = [](const Wad::Image& image) { return Wad::PixelHash(image); };
                const auto data = [](const Wad::Audio& audio) { return audio.extension + Wad::DataHash(audio.bytes); };
                KeepChanged(walls, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeWalls(f, w); }, pixels, s.unchanged);
                KeepChanged(flats, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeFlats(f, w); }, pixels, s.unchanged);
                KeepChanged(sprites, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeSprites(f, w); }, pixels, s.unchanged);
                KeepChanged(graphics, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeGraphics(f, w); }, pixels, s.unchanged);
                KeepChanged(sounds, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeSounds(f, w); }, data, s.unchanged);
                KeepChanged(music, *s.base, [](const Wad::File& f, std::vector<std::string>& w) { return Wad::DecodeMusic(f, w); }, data, s.unchanged);
            }

            // Encoding PNGs is the slow part: spread it over a few threads.
            struct Job {
                const Wad::Image* image; // a picture, or
                const Wad::Audio* audio; // a sound or song
                const char* kind;
                fs::path file;
                json entry;       // null when writing failed
                std::string error;
            };

            // A folder per kind (only kinds the WAD has), sorted further in a
            // template that ships WadFolders.json (Walls/Metal, Sprites/Enemies/Imp...).
            std::string sortingError;
            const std::optional<WadFolders::Rules> sorting = WadFolders::Load(sortingError);
            if (!sortingError.empty()) warnings.push_back(sortingError + " (the files went in unsorted folders)");
            // Doom's names for folders when the game is id's (for an add-on, the game WAD it goes over).
            const bool doomNames = (s.pwad ? base->status : s.identity.status) == Wad::Status::Commercial;
            const auto fileFor = [&](const char* kind, const std::string& name, const std::string& extension) {
                fs::path folder = s.destination / KindFolder(kind);
                if (sorting)
                    if (const std::string sub = sorting->Folder(kind, name, doomNames); !sub.empty()) folder /= PathFromUtf8(sub);
                return folder / (SafeFileName(name) + extension);
            };

            std::vector<Job> jobs;
            jobs.reserve(walls.size() + flats.size() + sprites.size() + graphics.size() + sounds.size() + music.size());
            const auto addImages = [&](const std::vector<Wad::Image>& images, const char* kind) {
                for (const Wad::Image& image : images) jobs.push_back({&image, nullptr, kind, fileFor(kind, image.name, ".png"), {}, {}});
            };
            const auto addAudio = [&](const std::vector<Wad::Audio>& list, const char* kind) {
                for (const Wad::Audio& audio : list) jobs.push_back({nullptr, &audio, kind, fileFor(kind, audio.name, audio.extension), {}, {}});
            };
            addImages(walls, "wall");
            addImages(flats, "flat");
            addImages(sprites, "sprite");
            addImages(graphics, "graphic");
            addAudio(sounds, "sound");
            addAudio(music, "music");

            std::error_code ec;
            std::set<fs::path> folders;
            for (const Job& job : jobs) folders.insert(job.file.parent_path());
            for (const fs::path& folder : folders)
                if (!ec) fs::create_directories(folder, ec);
            if (ec) {
                s.error = LocFmt("editor.wad_import.error.write", {s.destination.string(), ec.message()});
                return;
            }

            json registry = LoadRegistry();
            registry["about"] = "Which assets were extracted from which WAD. Written by the editor's WAD import; Export reads it.";
            registry["version"] = 1;

            json& wadEntry = registry["wads"][wadMd5];
            wadEntry["file"] = s.wadPath.filename().string();
            wadEntry["path"] = PathToUtf8(fs::absolute(s.wadPath)); // an add-on WAD dropped later is read over it
            wadEntry["size"] = s.wad->Bytes().size();
            wadEntry["game"] = s.identity.gameName;
            wadEntry["status"] = StatusName(s.identity.status);
            wadEntry["copyrighted"] = copyrighted;
            wadEntry["userSaidFree"] = !copyrighted;
            if (s.pwad) {
                wadEntry["pwad"] = true;
                wadEntry["base"] = base->md5; // the game WAD it was last imported over
            }


            s.progressTotal = static_cast<int>(jobs.size());

            std::atomic<std::size_t> next{0};
            const auto work = [&] {
                for (std::size_t i = next++; i < jobs.size(); i = next++) {
                    Job& job = jobs[i];
                    const bool written = job.image != nullptr ? WritePng(*job.image, job.file, job.error) : WriteBytes(job.audio->bytes, job.file, job.error);
                    if (written) {
                        // Copyrighted when any lump it was made from is (unknown: the strictest answer).
                        std::uint32_t sources = job.image != nullptr ? job.image->sources : job.audio->sources;
                        if (sources == 0) sources = ~0u;
                        job.entry = {
                            {"wad", wadMd5}, {"lump", job.image != nullptr ? job.image->name : job.audio->name}, {"kind", job.kind},
                            {"copyrighted", (sources & copyrightedSources) != 0}, {"md5", FileMd5(job.file)},
                        };
                        // The game rebuilds it from the same WADs loaded the same way.
                        if (!stack.empty()) job.entry["stack"] = stack;
                        // What the game checks the player's WAD against.
                        if (job.image != nullptr) job.entry["pixels"] = Wad::PixelHash(*job.image);
                        else job.entry["data"] = Wad::DataHash(job.audio->bytes);
                    }
                    ++s.progressDone;
                }
            };

            const unsigned threadCount = CpuThreads::ForJob(CpuThreads::Count());
            std::vector<std::thread> threads;
            for (unsigned t = 1; t < threadCount; ++t) threads.emplace_back(work);
            work();
            for (std::thread& thread : threads) thread.join();

            for (const Job& job : jobs) {
                if (job.entry.is_null()) {
                    warnings.push_back("could not write " + job.file.string() + ": " + job.error);
                    continue;
                }
                if (const std::string key = AssetKey(job.file); !key.empty()) registry["assets"][key] = job.entry;
            }

            // The template's own files, overwritten in place with this WAD's versions.
            if (s.swap && !s.swapGroups.empty()) {
                std::set<std::string> groups;
                for (const auto& [group, chosen] : s.swapChosen)
                    if (chosen) groups.insert(group);
                s.progressDone = 0;
                s.progressTotal = 0;
                s.swapping = true;
                const WadSwap::Origin origin{wadMd5, stack, copyrightedSources};
                // The look of the swap (Freedoom's layouts...) follows the game WAD.
                const Wad::Identity identity = s.pwad ? Wad::Identity{base->status, base->game} : s.identity;
                s.swapResult = WadSwap::Run(*source, identity, origin, groups, registry, s.progressDone, s.progressTotal);
            }

            if (!SaveRegistry(registry)) warnings.push_back("could not write " + WadAssets::RegistryPath().string());

            for (const std::string& warning : warnings) spdlog::warn("WAD import ({}): {}", s.wadPath.filename().string(), warning);

            const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            spdlog::info("WAD import: {} walls, {} flats, {} sprites, {} other pictures, {} sounds and {} songs from {} to {} in {} ms ({}, {})",
                         walls.size(), flats.size(), sprites.size(), graphics.size(), sounds.size(), music.size(),
                         s.wadPath.string(), s.destination.string(), milliseconds, StatusName(s.identity.status),
                         copyrighted ? "copyrighted" : "free");

            const std::string relative = s.destination.lexically_relative(s.assetsRoot).generic_string();
            s.summary = LocFmt("editor.wad_import.done", {std::to_string(walls.size()), std::to_string(flats.size()), std::to_string(sprites.size()),
                                                          std::to_string(graphics.size()), std::to_string(sounds.size()), std::to_string(music.size()), relative});
            if (s.pwad && s.unchanged > 0) s.summary += "\n\n" + LocFmt("editor.wad_import.pwad_unchanged", {std::to_string(s.unchanged), base->file});
            if (!warnings.empty()) s.summary += "\n\n" + LocFmt("editor.wad_import.done_warnings", {std::to_string(warnings.size())});
        }
    }

    namespace {
        // Turns the next of the WAD's maps into a level. Main thread.
        void ConvertNextMap(Session& s) {
            const std::string stem = s.destination.filename().string();
            WadLevels::Options options;
            options.wadFolder = s.destination.lexically_relative(s.assetsRoot).generic_string();
            options.levelsFolder = "Levels/" + stem;
            options.levelPrefix = stem;
            const Wad::File* mapSource = s.wad.get();
            if (s.pwad && s.stacked) {
                // Over its game WAD: the game WAD's art for what it doesn't
                // change, the game WAD's levels for maps it doesn't have.
                const Session::Base& base = s.bases[s.baseIndex];
                const std::string baseStem = fs::path(base.folder).filename().string();
                if (!base.folder.empty()) options.fallbackWadFolders = {base.folder};
                options.ownMaps = s.maps;
                options.baseLevelPrefix = baseStem.empty() ? fs::path(base.file).stem().string() : baseStem;
                options.baseLevelsFolder = "Levels/" + options.baseLevelPrefix;
                mapSource = s.stacked.get();
            }
            s.mapResults.push_back(WadLevels::ConvertMap(*mapSource, s.recipe, s.maps[s.nextMap], options));
            ++s.nextMap;
        }

        // Main thread, after the worker: resizes prefabs and layouts for the
        // swapped pictures and says what happened.
        void AddSwapSummary(Session& s) {
            const WadSwap::Result& r = s.swapResult;
            std::string text;
            if (!r.error.empty()) text = LocFmt("editor.wad_import.swap_error", {r.error});
            else {
                int prefabs = 0, layouts = 0;
                std::vector<std::string> problems;
                WadSwap::ApplySizeChanges(r, prefabs, layouts, problems);
                // The swapped pictures went over files the editor already shows.
                if (r.written > 0) EditorTextureCache::ReloadChangedFiles();
                for (const std::string& problem : problems) spdlog::warn("WAD swap: {}", problem);

                text = LocFmt("editor.wad_import.swap_done", {std::to_string(r.written), std::to_string(prefabs), std::to_string(layouts)});
                const auto line = [&](const char* key, const std::size_t count) {
                    if (count > 0) text += "\n" + LocFmt(key, {std::to_string(count)});
                };
                line("editor.wad_import.swap_kept", r.notInWad.size());
                line("editor.wad_import.swap_other", r.otherPhase.size());
                line("editor.wad_import.swap_edited", r.edited.size());
                line("editor.wad_import.swap_failed", r.failed.size());
                line("editor.wad_import.swap_problems", problems.size());
            }
            s.summary += "\n\n" + text;
        }
    }

    bool IsWadFile(const fs::path& path) {
        std::string extension = path.extension().string();
        std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::error_code ec;
        return extension == ".wad" && fs::is_regular_file(path, ec);
    }

    std::string Begin(const void* owner, const fs::path& wadPath, const fs::path& assetsRoot, const fs::path& browseFolder) {
        if (session.has_value()) return Loc("editor.wad_import.error.busy");

        auto wad = std::make_unique<Wad::File>();
        std::string error;
        if (!wad->Open(wadPath, error)) return LocFmt("editor.wad_import.error.read", {wadPath.filename().string(), error});

        if (const std::string reason = Wad::UnsupportedReasonKey(*wad); !reason.empty())
            return LocFmt(reason.c_str(), {wadPath.filename().string()});

        // An add-on WAD needs a game WAD imported before it.
        std::vector<Session::Base> bases;
        if (!wad->IsIwad()) {
            bases = ImportedGameWads(LoadRegistry());
            if (bases.empty()) return LocFmt("editor.wad_import.error.pwad_no_iwad", {wadPath.filename().string()});
        }

        {
            std::lock_guard lock(pickedMutex);
            pickedBase.reset(); // an answer meant for an earlier import
        }

        Session& s = session.emplace();
        s.owner = owner;
        s.wadPath = wadPath;
        s.assetsRoot = assetsRoot;
        s.browseFolder = browseFolder;
        s.pwad = !wad->IsIwad();
        // Only for the game's name, folder names and the swap's layouts: whether
        // the WAD may be shipped is the user's answer, never this.
        s.identity = s.pwad ? Wad::Identity{} : Wad::Identify(*wad);
        s.destination = ChooseDestination(assetsRoot, wadPath, Wad::ToHex(wad->FileMd5()));
        s.wad = std::move(wad);
        s.swapGroups = WadSwap::Groups();
        for (const std::string& group : s.swapGroups) s.swapChosen[group] = true;
        // An add-on's own maps only: they are read from it loaded over the game WAD.
        s.maps = WadLevels::MapNames(*s.wad);
        s.convert = WadLevels::Available();
        if (s.pwad) {
            s.bases = std::move(bases);
            // The first game WAD that can be found, else the first.
            int chosen = 0;
            for (int i = 0; i < static_cast<int>(s.bases.size()); ++i) {
                std::error_code ec;
                if (!s.bases[i].path.empty() && fs::is_regular_file(s.bases[i].path, ec)) {
                    chosen = i;
                    break;
                }
            }
            SelectBase(s, chosen);
        }

        spdlog::info("WAD import: {} is {} ({})", wadPath.string(), s.identity.gameName.empty() ? "unknown" : s.identity.gameName,
                     StatusName(s.identity.status));
        return {};
    }

    std::optional<fs::path> DrawModal(const void* owner) {
        if (!session.has_value() || session->owner != owner) return std::nullopt;

        Session& s = *session;
        const std::string popupId = Loc("editor.wad_import.title") + "##WadImport";

        if (s.justOpened) {
            ImGui::OpenPopup(popupId.c_str());
            s.justOpened = false;
        }

        if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            // Closed some other way (Escape): forget it.
            if (!ImGui::IsPopupOpen(popupId.c_str())) session.reset();
            return std::nullopt;
        }

        std::optional<fs::path> finished;
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34.0f);

        if (s.pwad && s.phase == Phase::Confirm) {
            std::optional<fs::path> picked;
            {
                std::lock_guard lock(pickedMutex);
                picked.swap(pickedBase);
            }
            if (picked) OpenBase(s, *picked, true);
        }

        const std::string file = s.wadPath.filename().string();
        const std::string folder = s.destination.lexically_relative(s.assetsRoot).generic_string();

        if (s.phase == Phase::Confirm && s.pwad) {
            ImGui::TextWrapped("%s", LocFmt("editor.wad_import.pwad", {file, folder}).c_str());
            ImGui::Spacing();
            ImGui::TextUnformatted(Loc("editor.wad_import.pwad_base").c_str());
            ImGui::Indent();
            for (int i = 0; i < static_cast<int>(s.bases.size()); ++i) {
                const Session::Base& base = s.bases[i];
                const std::string label = (base.game.empty() ? base.file : base.file + " (" + base.game + ")") + "##base" + std::to_string(i);
                if (ImGui::RadioButton(label.c_str(), s.baseIndex == i) && s.baseIndex != i) SelectBase(s, i);
            }
            ImGui::Unindent();

            if (s.base) ImGui::TextDisabled("%s", PathToUtf8(s.bases[s.baseIndex].path).c_str());
            else {
                ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), "%s", s.baseProblem.c_str());
                if (ImGui::Button(LocFmt("editor.wad_import.pwad_base_locate", {s.bases[s.baseIndex].file}).c_str())) {
                    static const SDL_DialogFileFilter filters[] = {{Loc("editor.wad_import.pwad_base_filter").c_str(), "wad;WAD"}};
                    // Starts in the folder the Asset Browser shows, with the WAD's name
                    // filled in. A file path, not a folder: Windows only honours a start
                    // folder the first time, then opens wherever a file was last picked,
                    // but it always opens in the folder of a file path. Kept until the
                    // picker answers.
                    static std::string startLocation;
                    std::error_code ec;
                    startLocation.clear();
                    if (!s.browseFolder.empty() && fs::is_directory(s.browseFolder, ec)) {
                        const std::string wadName = fs::path(s.bases[s.baseIndex].file).filename().string();
                        startLocation = PathToUtf8((s.browseFolder.lexically_normal() / (wadName.empty() ? "DOOM2.WAD" : wadName)).make_preferred());
                    }
                    std::error_code cwdError;
                    folderBeforePicker = fs::current_path(cwdError);
                    SDL_ShowOpenFileDialog(&BasePicked, nullptr, nullptr, filters, 1, startLocation.empty() ? nullptr : startLocation.c_str(), false);
                }
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextWrapped("%s", Loc("editor.wad_import.pwad_copyright").c_str());
            ImGui::RadioButton(Loc("editor.wad_import.unknown_restricted").c_str(), &s.unknownChoice, 0);
            ImGui::RadioButton(Loc("editor.wad_import.unknown_free").c_str(), &s.unknownChoice, 1);
            if (s.unknownChoice == 0) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), "%s", Loc("editor.wad_import.commercial_warning").c_str());
            }
            if (s.bases[s.baseIndex].copyrighted)
                ImGui::TextDisabled("%s", LocFmt("editor.wad_import.pwad_mixed_hint", {s.bases[s.baseIndex].file}).c_str());
        }
        else if (s.phase == Phase::Confirm) {
            // The user is asked on every import, whatever the WAD looks like.
            ImGui::TextWrapped("%s", LocFmt("editor.wad_import.ask", {file, folder}).c_str());
            ImGui::Spacing();
            ImGui::RadioButton(Loc("editor.wad_import.unknown_restricted").c_str(), &s.unknownChoice, 0);
            ImGui::RadioButton(Loc("editor.wad_import.unknown_free").c_str(), &s.unknownChoice, 1);
            if (s.unknownChoice == 0) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), "%s", Loc("editor.wad_import.commercial_warning").c_str());
            }

            // Automatic detection, turned off: only asked about WADs the engine didn't recognize.
            // switch (s.identity.status) {
            //     case Wad::Status::Commercial:
            //         ImGui::TextWrapped("%s", LocFmt("editor.wad_import.commercial", {file, s.identity.gameName, folder}).c_str());
            //         ImGui::Spacing();
            //         ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), "%s", Loc("editor.wad_import.commercial_warning").c_str());
            //         break;
            //     case Wad::Status::Free:
            //         ImGui::TextWrapped("%s", LocFmt("editor.wad_import.free", {file, s.identity.gameName, folder}).c_str());
            //         break;
            //     case Wad::Status::Unknown:
            //         ImGui::TextWrapped("%s", LocFmt("editor.wad_import.unknown", {file, folder}).c_str());
            //         ImGui::Spacing();
            //         ImGui::RadioButton(Loc("editor.wad_import.unknown_restricted").c_str(), &s.unknownChoice, 0);
            //         ImGui::RadioButton(Loc("editor.wad_import.unknown_free").c_str(), &s.unknownChoice, 1);
            //         if (s.unknownChoice == 0) {
            //             ImGui::Spacing();
            //             ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), "%s", Loc("editor.wad_import.commercial_warning").c_str());
            //         }
            //         break;
            // }

        }

        if (s.phase == Phase::Confirm) {
            if (!s.swapGroups.empty()) {
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Checkbox(Loc("editor.wad_import.swap").c_str(), &s.swap);
                ImGui::TextDisabled("%s", Loc("editor.wad_import.swap_hint").c_str());
                if (s.swap) {
                    ImGui::Indent();
                    int column = 0;
                    for (const std::string& group : s.swapGroups) {
                        const std::string key = "editor.wad_import.swap_group." + group;
                        const std::string* translated = Localisation::Find(key);
                        const std::string& label = translated != nullptr ? *translated : group;
                        if (column % 2 == 1) ImGui::SameLine(ImGui::GetFontSize() * 14.0f);
                        bool chosen = s.swapChosen[group];
                        if (ImGui::Checkbox((label + "##swap_" + group).c_str(), &chosen)) s.swapChosen[group] = chosen;
                        ++column;
                    }
                    ImGui::Unindent();
                }
            }

            if (!s.maps.empty()) {
                ImGui::Spacing();
                ImGui::Separator();
                if (WadLevels::Available()) {
                    ImGui::Checkbox(LocFmt("editor.wad_import.convert", {std::to_string(s.maps.size())}).c_str(), &s.convert);
                    ImGui::TextDisabled("%s", LocFmt("editor.wad_import.convert_hint", {"Levels/" + s.destination.filename().string()}).c_str());
                    // Doom goes on to the game WAD's next map after an add-on's last.
                    if (s.pwad) {
                        const Session::Base& base = s.bases[s.baseIndex];
                        const std::string stem = fs::path(base.folder).filename().string();
                        ImGui::TextDisabled("%s", LocFmt("editor.wad_import.convert_pwad_hint", {base.file, "Levels/" + (stem.empty() ? fs::path(base.file).stem().string() : stem)}).c_str());
                    }
                }
                // No recipe in this project: say why the maps can't become levels.
                else ImGui::TextDisabled("%s", LocFmt("editor.wad_import.convert_unavailable", {std::to_string(s.maps.size())}).c_str());
            }

            if (!s.error.empty()) ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "%s", s.error.c_str());

            ImGui::Spacing();
            const bool canExtract = !s.pwad || s.base != nullptr;
            ImGui::BeginDisabled(!canExtract);
            const bool extract = ImGui::Button(Loc("editor.wad_import.extract").c_str());
            ImGui::EndDisabled();
            if (extract) {
                s.error.clear();
                s.progressDone = 0;
                s.progressTotal = 0;
                s.workerFinished = false;
                s.phase = Phase::Working;
                s.worker = std::thread([&s] {
                    Extract(s);
                    s.workerFinished = true;
                });
            }
            else {
                ImGui::SameLine();
                if (ImGui::Button(Loc("editor.asset_browser.modal.cancel").c_str())) {
                    ImGui::CloseCurrentPopup();
                    session.reset();
                }
            }
        }
        else if (s.phase == Phase::Working) {
            if (s.swapping) ImGui::TextWrapped("%s", LocFmt("editor.wad_import.swapping", {file}).c_str());
            else ImGui::TextWrapped("%s", LocFmt("editor.wad_import.working", {file, folder}).c_str());
            ImGui::Spacing();

            const int total = s.progressTotal;
            const float fraction = total > 0 ? static_cast<float>(s.progressDone) / static_cast<float>(total) : 0.0f;
            const std::string label = std::to_string(s.progressDone.load()) + " / " + std::to_string(total);
            ImGui::ProgressBar(fraction, ImVec2(ImGui::GetFontSize() * 34.0f, 0.0f), label.c_str());

            if (s.workerFinished) {
                s.worker.join();
                if (s.error.empty()) {
                    if (s.swapping) AddSwapSummary(s);
                    std::string recipeError;
                    if (s.convert && !s.maps.empty()) s.recipe = WadLevels::LoadRecipe(WadLevels::RecipePath(), recipeError);
                    if (!recipeError.empty()) s.summary += "\n\n" + LocFmt("editor.wad_import.convert_error", {recipeError});
                    if (s.convert && !s.recipe.is_null()) s.phase = Phase::Converting;
                    else {
                        s.phase = Phase::Done;
                        s.wad.reset(); // the bytes aren't needed any more
                        s.stacked.reset();
                        finished = s.destination;
                    }
                }
                else s.phase = Phase::Confirm; // shows the error, can retry or cancel
            }
        }
        else if (s.phase == Phase::Converting) {
            const std::size_t total = s.maps.size();
            ImGui::TextWrapped("%s", LocFmt("editor.wad_import.converting", {file}).c_str());
            ImGui::Spacing();
            const std::string label = s.nextMap < total ? s.maps[s.nextMap] : std::string{};
            ImGui::ProgressBar(static_cast<float>(s.nextMap) / static_cast<float>(total), ImVec2(ImGui::GetFontSize() * 34.0f, 0.0f), label.c_str());

            if (s.nextMap < total) {
                // One map a frame keeps the dialog drawing.
                ConvertNextMap(s);
            }
            else {
                int converted = 0, skipped = 0, warned = 0;
                for (const WadLevels::MapResult& r : s.mapResults) {
                    if (r.error.empty()) ++converted;
                    else spdlog::warn("WAD levels: {}: {}", r.map, r.error);
                    skipped += static_cast<int>(r.skipped.size());
                    warned += static_cast<int>(r.warnings.size());
                }
                const fs::path report = ProjectManager::GetProjectFolder() / ("WadLevels report " + s.destination.filename().string() + ".txt");
                std::ofstream(report) << WadLevels::Report(s.mapResults);
                s.summary += "\n\n" + LocFmt("editor.wad_import.convert_done",
                                              {std::to_string(converted), std::to_string(total), "Levels/" + s.destination.filename().string(),
                                               std::to_string(skipped), std::to_string(warned), report.filename().string()});
                spdlog::info("WAD levels: {} of {} maps converted, report in {}", converted, total, report.string());
                s.phase = Phase::Done;
                s.wad.reset();
                s.stacked.reset();
                finished = s.destination;
            }
        }
        else {
            ImGui::TextWrapped("%s", s.summary.c_str());
            ImGui::Spacing();
            if (ImGui::Button(Loc("editor.wad_import.ok").c_str())) {
                ImGui::CloseCurrentPopup();
                session.reset();
            }
        }

        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
        return finished;
    }
}
