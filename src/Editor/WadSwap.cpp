#include "Headers/Editor/WadSwap.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <optional>
#include <thread>
#include <unordered_map>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/WadRebuild.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace WadSwap {
    namespace {
        json LoadPlan(std::string& error) {
            const fs::path file = PlanPath();
            std::ifstream in(file);
            if (!in) {
                error = "could not open " + file.string();
                return {};
            }
            json plan = json::parse(in, nullptr, false);
            if (plan.is_discarded() || !plan.is_object() || !plan.contains("recipes") || !plan["recipes"].is_array()) {
                error = file.string() + " is damaged";
                return {};
            }
            return plan;
        }

        std::string FileMd5(const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            if (!in) return {};
            const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return Wad::ToHex(Wad::ComputeMd5(bytes.data(), bytes.size()));
        }

        // A PNG's size from its header, or {0, 0}.
        std::pair<int, int> PngSize(const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            unsigned char head[24]{};
            if (!in.read(reinterpret_cast<char*>(head), sizeof(head))) return {0, 0};
            const auto be = [&](const int at) { return static_cast<int>(head[at] << 24 | head[at + 1] << 16 | head[at + 2] << 8 | head[at + 3]); };
            return {be(16), be(20)};
        }

        // Written beside the file first, then moved over it, so a failure
        // never leaves half a file.
        bool WriteFile(const fs::path& path, const Wad::Image* image, const std::vector<std::uint8_t>* bytes, std::string& error) {
            const fs::path temporary = fs::path(path).concat(".swap.tmp");
            if (image != nullptr) {
                SDL_Surface* surface = SDL_CreateSurfaceFrom(image->width, image->height, SDL_PIXELFORMAT_RGBA32,
                                                             const_cast<std::uint8_t*>(image->rgba.data()), image->width * 4);
                if (surface == nullptr) {
                    error = SDL_GetError();
                    return false;
                }
                const bool written = IMG_SavePNG(surface, temporary.string().c_str());
                if (!written) error = SDL_GetError();
                SDL_DestroySurface(surface);
                if (!written) return false;
            }
            else {
                std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
                if (!out) {
                    error = "could not write " + temporary.string();
                    return false;
                }
            }

            std::error_code ec;
            fs::rename(temporary, path, ec);
            if (ec) {
                error = ec.message();
                fs::remove(temporary, ec);
                return false;
            }
            return true;
        }

        // 1 for a Doom 1 style WAD (E1M1...), 2 for a Doom 2 style one (MAP01...), 0 if neither.
        int WadPhase(const Wad::File& wad) {
            for (const Wad::Lump& lump : wad.Lumps()) {
                const std::string& n = lump.name;
                if (n.size() == 4 && n[0] == 'E' && std::isdigit(static_cast<unsigned char>(n[1])) && n[2] == 'M' &&
                    std::isdigit(static_cast<unsigned char>(n[3])))
                    return 1;
                if (n.size() == 5 && n.starts_with("MAP") && std::isdigit(static_cast<unsigned char>(n[3])) &&
                    std::isdigit(static_cast<unsigned char>(n[4])))
                    return 2;
            }
            return 0;
        }

        // One file to write. Encoding PNGs is the slow part, so the swap
        // first works out every file, then writes them on several threads.
        struct Job {
            std::string path; // relative to Assets
            std::string lump;
            std::string kind; // the registry's kind: wall, flat, compose, sound, music
            std::optional<Wad::Image> image;
            const std::vector<std::uint8_t>* bytes = nullptr; // a sound or song (lives in the Context's cache)
            std::optional<WadRebuild::ComposeSpec> compose;
            std::uint32_t sources = 0; // a sound's or song's (a picture's is in `image`)
            // Filled in when written:
            bool ok = false;
            std::string md5, hash, error;
        };

        // What one swap needs while it runs.
        struct Context {
            const Wad::File& wad;
            const bool free;
            const Origin& origin;
            const int wadPhase;
            const fs::path assets;
            const json& md5;    // the template's MD5 per file
            json& assetsEntries; // registry["assets"]
            Result& result;
            std::atomic<int>& done;

            std::optional<std::map<std::string, Wad::Image>> walls, flats;
            std::optional<std::map<std::string, Wad::Audio>> sounds, songs;
            std::vector<Job> jobs;

            // Sprite name + frame letter -> the lump for each Doom rotation
            // (0 = all angles, 1-8), and whether it is drawn mirrored.
            struct Rotation {
                std::string lump;
                bool flip = false;
            };
            std::optional<std::unordered_map<std::string, std::array<std::optional<Rotation>, 9>>> frames;

            // The lump showing `frame` of `sprite` at Doom rotation `rot`
            // (0 = a picture for all angles). A WAD with only all-angle
            // pictures for the frame gives that one for every rotation; one
            // with only rotations gives the front for an all-angles file.
            std::optional<Rotation> FindFrame(const std::string& sprite, const std::string& frame, const int rot) {
                if (!frames) {
                    frames.emplace();
                    std::string open;
                    for (const Wad::Lump& lump : wad.Lumps()) {
                        if (open.empty()) {
                            if (lump.name == "S_START" || lump.name == "SS_START") open = lump.name == "S_START" ? "S_END" : "SS_END";
                            continue;
                        }
                        if (lump.name == open || lump.name == "S_END" || lump.name == "SS_END") {
                            open.clear();
                            continue;
                        }
                        if (lump.size == 0 || lump.name.size() < 6) continue;
                        const auto add = [&](const char frameLetter, const char rotation, const bool flip) {
                            if (rotation < '0' || rotation > '8') return;
                            (*frames)[lump.name.substr(0, 4) + frameLetter][rotation - '0'] = Rotation{lump.name, flip};
                        };
                        add(lump.name[4], lump.name[5], false);
                        if (lump.name.size() >= 8) add(lump.name[6], lump.name[7], true);
                    }
                }

                const auto found = frames->find(sprite + frame);
                if (found == frames->end()) return std::nullopt;
                const std::array<std::optional<Rotation>, 9>& rotations = found->second;
                if (rot >= 0 && rot <= 8 && rotations[rot]) return rotations[rot];
                return rot == 0 ? rotations[1] : rotations[0];
            }

            const std::map<std::string, Wad::Image>& Images(const bool wall) {
                std::optional<std::map<std::string, Wad::Image>>& cache = wall ? walls : flats;
                if (!cache) {
                    cache.emplace();
                    std::vector<std::string> warnings;
                    std::vector<Wad::Image> decoded;
                    if (!wall) decoded = Wad::DecodeFlats(wad, warnings);
                    else if (wad.Find("PNAMES") >= 0 && wad.Find("TEXTURE1") >= 0) decoded = Wad::DecodeWalls(wad, warnings);
                    for (Wad::Image& image : decoded) cache->emplace(image.name, std::move(image));
                }
                return *cache;
            }

            const std::map<std::string, Wad::Audio>& Audio(const bool sound) {
                std::optional<std::map<std::string, Wad::Audio>>& cache = sound ? sounds : songs;
                if (!cache) {
                    cache.emplace();
                    std::vector<std::string> warnings;
                    for (Wad::Audio& item : sound ? Wad::DecodeSounds(wad, warnings) : Wad::DecodeMusic(wad, warnings))
                        cache->emplace(item.name, std::move(item));
                }
                return *cache;
            }
        };

        enum class Check { Write, Edited, OtherPhase };

        // Whether `path` may be overwritten: still the template's file (or
        // what an earlier swap wrote), and not kept for the other Doom.
        Check CheckFile(Context& c, const std::string& path, const json& spec) {
            const int phase = spec.value("phase", 0);
            if (phase != 0 && c.wadPhase != 0 && phase != c.wadPhase) return Check::OtherPhase;

            const std::string current = FileMd5(c.assets / path);
            if (current.empty()) return Check::Edited; // moved or deleted

            const json* earlier = c.assetsEntries.contains(path) ? &c.assetsEntries[path] : nullptr;
            const bool fromSwap = earlier != nullptr && earlier->value("template", false) && earlier->value("md5", "") == current;
            if (!fromSwap) return c.md5.value(path, "") == current ? Check::Write : Check::Edited;

            // Shared by both Doom games: Doom 2's version wins over Doom 1's.
            if (phase == 0 && earlier->value("wadPhase", 0) == 2 && c.wadPhase == 1) return Check::OtherPhase;
            return Check::Write;
        }

        // Queues one picture made by `compose` (or a wall / flat when compose is null).
        void PutImage(Context& c, const std::string& path, const std::string& lump, const std::string& kind, Wad::Image image,
                      const WadRebuild::ComposeSpec* compose) {
            Job job{path, lump, kind, std::move(image)};
            if (compose != nullptr) job.compose = *compose;
            c.jobs.push_back(std::move(job));
        }

        // Writes every queued file (several threads), then records the
        // written ones in the registry.
        void WriteJobs(Context& c) {
            std::atomic<std::size_t> next{0};
            const auto work = [&] {
                for (std::size_t i = next++; i < c.jobs.size(); i = next++) {
                    Job& job = c.jobs[i];
                    job.ok = WriteFile(c.assets / job.path, job.image ? &*job.image : nullptr, job.bytes, job.error);
                    if (job.ok) {
                        job.md5 = FileMd5(c.assets / job.path);
                        job.hash = job.image ? Wad::PixelHash(*job.image) : Wad::DataHash(*job.bytes);
                    }
                    ++c.done;
                }
            };
            const unsigned threadCount = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
            std::vector<std::thread> threads;
            for (unsigned t = 1; t < threadCount; ++t) threads.emplace_back(work);
            work();
            for (std::thread& thread : threads) thread.join();

            for (Job& job : c.jobs) {
                if (!job.ok) {
                    spdlog::warn("WAD swap: could not write {}: {}", job.path, job.error);
                    c.result.failed.push_back(job.path);
                    // Its old picture stays, so its layouts mustn't change.
                    std::erase_if(c.result.sizes, [&](const SizeChange& change) { return !change.actor && change.files.front() == job.path; });
                    continue;
                }
                // Unknown sources (a picture no lump drew): the strictest answer.
                std::uint32_t sources = job.image ? job.image->sources : job.sources;
                if (sources == 0) sources = ~0u;
                json entry = {
                    {"wad", c.origin.wadMd5}, {"lump", job.lump}, {"kind", job.kind}, {"copyrighted", (sources & c.origin.copyrightedSources) != 0},
                    {"md5", job.md5}, {"template", true}, {"wadPhase", c.wadPhase},
                };
                if (!c.origin.stack.empty()) entry["stack"] = c.origin.stack;
                entry[job.image ? "pixels" : "data"] = job.hash;
                if (job.compose) entry["compose"] = WadRebuild::ComposeToJson(*job.compose);
                c.assetsEntries[job.path] = std::move(entry);
                ++c.result.written;
            }
            c.jobs.clear();
        }

        bool PutCompose(Context& c, const std::string& path, const std::string& lump, const WadRebuild::ComposeSpec& spec,
                        const bool uiPicture) {
            std::string error;
            const std::optional<Wad::Image> image = Wad::Compose(c.wad, lump, spec.width, spec.height, spec.layers, error);
            if (!image) {
                c.result.notInWad.push_back(path);
                return false;
            }

            const auto [oldWidth, oldHeight] = PngSize(c.assets / path);
            if (uiPicture && oldWidth > 0 && (oldWidth != image->width || oldHeight != image->height))
                c.result.sizes.push_back({{path}, oldWidth, oldHeight, image->width, image->height, false});
            PutImage(c, path, lump, "compose", std::move(*image), &spec);
            return true;
        }

        // The files of a recipe that may be written; the others are reported.
        std::vector<std::pair<std::string, const json*>> Writable(Context& c, const json& files) {
            std::vector<std::pair<std::string, const json*>> out;
            for (auto it = files.begin(); it != files.end(); ++it) {
                switch (CheckFile(c, it.key(), it.value())) {
                    case Check::Write: out.emplace_back(it.key(), &it.value()); break;
                    case Check::Edited: c.result.edited.push_back(it.key()); ++c.done; break;
                    case Check::OtherPhase: c.result.otherPhase.push_back(it.key()); ++c.done; break;
                }
            }
            return out;
        }

        void RunLumps(Context& c, const std::string& kind, const json& files) {
            const bool audio = kind == "sound" || kind == "music";
            for (const auto& [path, spec] : Writable(c, files)) {
                const std::string lump = spec->value("lump", "");
                if (audio) {
                    const std::map<std::string, Wad::Audio>& items = c.Audio(kind == "sound");
                    const auto it = items.find(lump);
                    // The file keeps its name, so the WAD's file must be the same kind (a .mid stays a .mid).
                    std::string extension = fs::path(path).extension().string();
                    std::ranges::transform(extension, extension.begin(), [](const unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (it == items.end() || it->second.extension != extension) c.result.notInWad.push_back(path);
                    else {
                        Job job{path, lump, kind};
                        job.bytes = &it->second.bytes;
                        job.sources = it->second.sources;
                        c.jobs.push_back(std::move(job));
                    }
                }
                else {
                    const std::map<std::string, Wad::Image>& images = c.Images(kind == "wall");
                    const auto it = images.find(lump);
                    if (it == images.end()) c.result.notInWad.push_back(path);
                    else PutImage(c, path, lump, kind, it->second, nullptr);
                }
                ++c.done;
            }
        }

        void RunPictures(Context& c, const json& files) {
            for (const auto& [path, spec] : Writable(c, files)) {
                const std::string lump = spec->value("lump", "");
                if (const std::optional<Wad::PictureHeader> header = Wad::ReadPictureHeader(c.wad, lump)) {
                    WadRebuild::ComposeSpec compose{header->width, header->height, {Wad::Layer{lump, 0, 0}}};
                    PutCompose(c, path, lump, compose, path.starts_with("UI/"));
                }
                else c.result.notInWad.push_back(path);
                ++c.done;
            }
        }

        void RunCompose(Context& c, const json& files) {
            for (const auto& [path, spec] : Writable(c, files)) {
                WadRebuild::ComposeSpec compose{spec->value("w", 0), spec->value("h", 0), {}};
                bool missing = false;
                for (const json& item : spec->value("layers", json::array())) {
                    Wad::Layer layer;
                    layer.lump = item.value("lump", "");
                    layer.x = item.value("x", 0);
                    layer.y = c.free && item.contains("yFree") ? item.value("yFree", 0) : item.value("y", 0);
                    layer.flat = item.value("flat", false);
                    layer.tile = item.value("tile", false);
                    if (item.value("anchor", false)) {
                        // Placed by Doom's offsets, as Doom draws it.
                        const std::optional<Wad::PictureHeader> header = Wad::ReadPictureHeader(c.wad, layer.lump);
                        if (!header) {
                            missing = true;
                            break;
                        }
                        layer.x -= header->left;
                        layer.y -= header->top;
                    }
                    compose.layers.push_back(std::move(layer));
                }

                if (missing || compose.layers.empty()) c.result.notInWad.push_back(path);
                else PutCompose(c, path, compose.layers.front().lump, compose, path.starts_with("UI/"));
                ++c.done;
            }
        }

        // Number pictures on one canvas the size of the largest, right-aligned.
        void RunDigits(Context& c, const json& files) {
            std::map<std::string, Wad::PictureHeader> headers;
            int width = 0, height = 0;
            for (auto it = files.begin(); it != files.end(); ++it) {
                const std::string lump = it.value().value("lump", "");
                const std::optional<Wad::PictureHeader> header = Wad::ReadPictureHeader(c.wad, lump);
                if (!header) {
                    // A set is all or nothing: mixed digits would look broken.
                    for (auto all = files.begin(); all != files.end(); ++all) c.result.notInWad.push_back(all.key());
                    c.done += static_cast<int>(files.size());
                    return;
                }
                headers[lump] = *header;
                width = std::max(width, header->width);
                height = std::max(height, header->height);
            }

            for (const auto& [path, spec] : Writable(c, files)) {
                const std::string lump = spec->value("lump", "");
                const Wad::PictureHeader& header = headers[lump];
                WadRebuild::ComposeSpec compose{width, height, {Wad::Layer{lump, width - header.width, height - header.height}}};
                PutCompose(c, path, lump, compose, true);
                ++c.done;
            }
        }

        // A monster, item, decoration or effect: every frame on one canvas, so
        // the feet (or the centre, for effects) stay in place from frame to
        // frame, exactly as Tools/FpsKit/extract.py's extract_actor.
        void RunActor(Context& c, const json& recipe) {
            const json& files = recipe["files"];
            const bool centred = recipe.value("centred", false);
            const std::string sprite = recipe.value("sprite", "");

            // Each file's lump in this WAD.
            std::map<std::string, Context::Rotation> lumps;
            std::map<std::string, Wad::PictureHeader> headers;
            int halfWidth = 1, up = 1, down = 0;
            for (auto it = files.begin(); it != files.end(); ++it) {
                const std::optional<Context::Rotation> rotation = c.FindFrame(sprite, it.value().value("frame", ""), it.value().value("rot", 0));
                const std::optional<Wad::PictureHeader> header = rotation ? Wad::ReadPictureHeader(c.wad, rotation->lump) : std::nullopt;
                if (!header) {
                    // All frames or none: half a Doom monster would be worse than a Freedoom one.
                    for (auto all = files.begin(); all != files.end(); ++all) c.result.notInWad.push_back(all.key());
                    c.done += static_cast<int>(files.size());
                    return;
                }
                lumps[it.key()] = *rotation;
                headers[rotation->lump] = *header;
                if (!it.value().value("sizes", true)) continue;
                halfWidth = std::max({halfWidth, std::abs(header->left), std::abs(header->width - header->left)});
                up = std::max(up, header->top);
                down = std::max(down, header->height - header->top);
            }
            if (centred) up = down = std::max(up, down);
            else down = 0; // below the floor: cut off, as Doom's floor would
            const int width = halfWidth * 2, height = up + down;

            const std::vector<std::pair<std::string, const json*>> writable = Writable(c, files);

            // The size the prefabs are drawn at now: the pictures' own (an
            // earlier swap may have changed them), else the template's.
            SizeChange change;
            change.actor = true;
            if (!writable.empty()) std::tie(change.oldWidth, change.oldHeight) = PngSize(c.assets / writable.front().first);
            if (change.oldWidth <= 0 && recipe.contains("size") && recipe["size"].is_array() && recipe["size"].size() == 2) {
                change.oldWidth = recipe["size"][0].get<int>();
                change.oldHeight = recipe["size"][1].get<int>();
            }
            change.newWidth = width;
            change.newHeight = height;

            bool any = false;
            for (const auto& [path, spec] : writable) {
                const std::string& lump = lumps[path].lump;
                const bool flip = lumps[path].flip;
                const Wad::PictureHeader& header = headers[lump];
                // A mirrored lump's left offset mirrors too.
                const int x = halfWidth - (flip ? header.width - header.left : header.left);
                WadRebuild::ComposeSpec compose{width, height, {Wad::Layer{lump, x, up - header.top, flip}}};
                any = PutCompose(c, path, lump, compose, false) || any;
                ++c.done;
            }

            if (any && (change.oldWidth != width || change.oldHeight != height) && change.oldWidth > 0 && change.oldHeight > 0) {
                for (auto it = files.begin(); it != files.end(); ++it) change.files.push_back(it.key());
                c.result.sizes.push_back(std::move(change));
            }
        }

        bool Near(const float a, const float b) { return std::fabs(a - b) <= 0.01f * std::max(1.0f, std::fabs(b)); }
    }

    fs::path PlanPath() {
        const fs::path project = ProjectManager::GetProjectFolder();
        return project.empty() ? fs::path() : project / "WadSwap.json";
    }

    bool Available() {
        // The plan only ships with a template, so it alone says where the project
        // came from: a launcher older than the project.tilky "template" stamp
        // makes kit projects without it.
        std::error_code ec;
        const fs::path plan = PlanPath();
        return !plan.empty() && fs::is_regular_file(plan, ec);
    }

    std::vector<std::string> Groups() {
        std::vector<std::string> groups;
        if (!Available()) return groups;

        std::string error;
        const json plan = LoadPlan(error);
        if (!error.empty()) return groups;
        for (const json& group : plan.value("groups", json::array()))
            if (group.is_string()) groups.push_back(group.get<std::string>());
        return groups;
    }

    Result Run(const Wad::File& wad, const Wad::Identity& identity, const Origin& origin,
               const std::set<std::string>& groups, json& registry, std::atomic<int>& done, std::atomic<int>& total) {
        Result result;
        const json plan = LoadPlan(result.error);
        if (!result.error.empty()) return result;

        const fs::path assets = ProjectManager::GetAssetsPath();
        if (!registry.contains("assets") || !registry["assets"].is_object()) registry["assets"] = json::object();

        int count = 0;
        for (const json& recipe : plan["recipes"])
            if (groups.contains(recipe.value("group", "")) && recipe.contains("files") && recipe["files"].is_object())
                count += static_cast<int>(recipe["files"].size());
        total = count;

        const json emptyObject = json::object();
        Context c{wad, identity.status == Wad::Status::Free, origin, WadPhase(wad), assets,
                  plan.contains("md5") && plan["md5"].is_object() ? plan["md5"] : emptyObject, registry["assets"], result, done};

        for (const json& recipe : plan["recipes"]) {
            if (!groups.contains(recipe.value("group", "")) || !recipe.contains("files") || !recipe["files"].is_object()) continue;

            const std::string kind = recipe.value("kind", "");
            const json& files = recipe["files"];
            if (kind == "wall" || kind == "flat" || kind == "sound" || kind == "music") RunLumps(c, kind, files);
            else if (kind == "picture") RunPictures(c, files);
            else if (kind == "compose") RunCompose(c, files);
            else if (kind == "digits") RunDigits(c, files);
            else if (kind == "actor") RunActor(c, recipe);
            else {
                // Written by a newer engine's tools: leave those files alone.
                spdlog::warn("WAD swap: unknown recipe kind '{}' ({} files left as they are)", kind, files.size());
                for (auto it = files.begin(); it != files.end(); ++it) result.notInWad.push_back(it.key());
                done += static_cast<int>(files.size());
            }
        }

        total = count + static_cast<int>(c.jobs.size());
        WriteJobs(c);

        spdlog::info("WAD swap: {} written, {} not in the WAD, {} changed by the user, {} kept for the other game, {} failed",
                     result.written, result.notInWad.size(), result.edited.size(), result.otherPhase.size(), result.failed.size());
        for (const std::string& path : result.edited) spdlog::info("WAD swap: left alone (changed since the template): {}", path);
        return result;
    }

    void ApplySizeChanges(const Result& result, int& prefabsChanged, int& layoutsChanged, std::vector<std::string>& problems) {
        prefabsChanged = 0;
        layoutsChanged = 0;

        std::unordered_map<std::string, const SizeChange*> actorFiles, uiFiles;
        for (const SizeChange& change : result.sizes)
            for (const std::string& file : change.files) (change.actor ? actorFiles : uiFiles)[file] = &change;

        const fs::path assets = ProjectManager::GetAssetsPath();

        // Prefabs drawing a resized monster, item...: the picture is drawn at
        // the Transform's scale, so the scale follows it; colliders are local
        // to the scale, so they shrink by as much to keep their world size.
        if (!actorFiles.empty()) {
            std::error_code ec;
            for (fs::recursive_directory_iterator it(assets, ec), end; !ec && it != end; it.increment(ec)) {
                if (!it->is_regular_file() || it->path().extension() != ".prefab") continue;

                Level prefab;
                std::string error;
                if (!LevelSerialization::LoadPrefabFromFile(it->path(), prefab, &error)) continue;

                bool changed = false;
                for (ComponentSprite& sprite : prefab.sprites.components) {
                    const SizeChange* change = nullptr;
                    for (const std::string& texture : sprite.textureFileNames)
                        if (const auto found = actorFiles.find(texture); found != actorFiles.end()) change = found->second;
                    if (change == nullptr) continue;

                    ComponentTransform* transform = prefab.transforms.Get(sprite.ownerID);
                    // Only a prefab still at the template's size: one resized by hand stays as it is.
                    if (transform == nullptr || !Near(transform->scale.x, static_cast<float>(change->oldWidth)) ||
                        !Near(transform->scale.z, static_cast<float>(change->oldHeight)))
                        continue;

                    // Width follows x; height drives y and z (the kit's scale is {w, h, h}).
                    const float sx = static_cast<float>(change->newWidth) / static_cast<float>(change->oldWidth);
                    const float sy = static_cast<float>(change->newHeight) / static_cast<float>(change->oldHeight);
                    const float sz = static_cast<float>(change->newHeight) / transform->scale.z;
                    transform->scale.x = static_cast<float>(change->newWidth);
                    transform->scale.y *= sy;
                    transform->scale.z = static_cast<float>(change->newHeight);
                    // ComponentCollider::WorldSize and Base: local size and offset times the scale.
                    for (ComponentCollider* collider : prefab.colliders.GetAll(sprite.ownerID)) {
                        collider->scale.x /= sx;
                        collider->scale.y /= sy;
                        collider->scale.z /= sz;
                        collider->offset.x /= sx;
                        collider->offset.y /= sy;
                        collider->offset.z /= sz;
                    }
                    // Centred effects are lowered by half their height.
                    if (Near(sprite.offset.y, -0.5f * static_cast<float>(change->oldHeight)))
                        sprite.offset.y = -0.5f * static_cast<float>(change->newHeight);
                    changed = true;
                }

                if (!changed) continue;
                const std::string reference = it->path().lexically_relative(assets).generic_string();
                if (!LevelSerialization::SavePrefabToFile(it->path(), prefab, &error)) {
                    problems.push_back(reference + ": " + error);
                    continue;
                }
                Prefab::Invalidate(reference);
                ++prefabsChanged;
            }

            // The open level's instances follow their prefabs now; others do when they load.
            if (prefabsChanged > 0 && LevelManager::HasCurrentLevel()) Prefab::SyncAllInstances(LevelManager::CurrentLevel());
        }

        // UI pictures in layouts: the rect grows or shrinks with the picture,
        // from its top left (or its centre, for one centred on the screen).
        if (!uiFiles.empty()) {
            for (const UILayouts::Info& info : UILayouts::List()) {
                const bool wasDirty = UILayouts::IsDirty(info.id);
                Level* layout = UILayouts::Get(info.id);
                if (layout == nullptr) continue;

                bool changed = false;
                for (ComponentUISprite& sprite : layout->ui_sprites.components) {
                    const auto found = uiFiles.find(sprite.texture);
                    if (found == uiFiles.end()) continue;
                    ComponentUITransform* transform = layout->ui_transforms.Get(sprite.ownerID);
                    if (transform == nullptr) continue;

                    const SizeChange& change = *found->second;
                    const float width = (transform->anchorMax.x - transform->anchorMin.x) * static_cast<float>(change.newWidth) / static_cast<float>(change.oldWidth);
                    const float height = (transform->anchorMax.y - transform->anchorMin.y) * static_cast<float>(change.newHeight) / static_cast<float>(change.oldHeight);
                    const float centre = (transform->anchorMin.x + transform->anchorMax.x) * 0.5f;
                    if (std::fabs(centre - 0.5f) < 0.001f) {
                        transform->anchorMin.x = centre - width * 0.5f;
                        transform->anchorMax.x = centre + width * 0.5f;
                    }
                    else transform->anchorMax.x = transform->anchorMin.x + width;
                    transform->anchorMax.y = transform->anchorMin.y + height;
                    changed = true;
                }

                if (!changed) continue;
                ++layoutsChanged;
                // A layout with unsaved edits of the user's stays unsaved: they decide.
                std::string error;
                if (!wasDirty && !UILayouts::Save(info.id, &error)) problems.push_back(info.name + ": " + error);
            }
        }
    }
}
