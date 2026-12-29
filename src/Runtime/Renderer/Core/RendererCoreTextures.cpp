// The texture atlas and standalone textures, shared by every backend. The
// backends only make, fill and destroy the GPU objects (RendererCore hooks).

#include "Headers/Runtime/Renderer/RendererCore.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Engine/AssetFSImage.hpp"
#include "Headers/Engine/CpuThreads.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <SDL3_image/SDL_image.h>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <spdlog/spdlog.h>

#include "Headers/Engine/FolderWatcher.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"

namespace fs = std::filesystem;

namespace {
    using namespace RendererGpu;

    // The names as the level has them, materials (.mat) included.
    std::vector<std::string> CollectReferencedTextureNames(const Level& level) {
        std::set<std::string> uniqueNames;

        // Every frame, so an animation never waits on the atlas mid-Play.
        const auto addSurface = [&uniqueNames](const SurfaceTexture& texture) {
            for (const TextureFrame& frame : texture.frames)
                if (!frame.texture.empty()) uniqueNames.insert(frame.texture);
        };

        for (const Wall& wall : level.walls) {
            addSurface(wall.top.texture);
            addSurface(wall.bottom.texture);
            addSurface(wall.middle.texture);
        }

        for (const Sector& sector : level.sectors) {
            for (const SectorFloor& floor : sector.floors) {
                addSurface(floor.floor.texture);
                addSurface(floor.ceiling.texture);
            }
        }

        for (const ComponentSprite& sprite : level.sprites.components) {
            for (const std::string& fileName : sprite.textureFileNames) {
                if (!fileName.empty()) uniqueNames.insert(fileName);
            }
        }

        return {uniqueNames.begin(), uniqueNames.end()};
    }

    // Everything the level draws from the atlas: its surfaces and sprites
    // above, then its UI images, in that order without repeats. Materials included.
    std::vector<std::string> CollectLevelTextureNames(const Level& level) {
        std::vector<std::string> names;
        std::set<std::string> listed;

        const auto add = [&](const std::string& fileName) {
            if (!fileName.empty() && listed.insert(fileName).second) names.push_back(fileName);
        };

        for (const std::string& fileName : CollectReferencedTextureNames(level)) add(fileName);
        for (const ComponentUISprite& uiSprite : level.ui_sprites.components) add(uiSprite.texture);
        for (const ComponentUIButton& button : level.ui_buttons.components)
            for (const std::string* texture : {&button.normalTexture, &button.hoverTexture, &button.pressedTexture, &button.disabledTexture})
                add(*texture);
        for (const ComponentUIToggle& toggle : level.ui_toggles.components)
            for (const UIToggleLooks* looks : {&toggle.off, &toggle.on})
                for (const std::string* texture : {&looks->normalTexture, &looks->hoverTexture, &looks->pressedTexture, &looks->disabledTexture})
                    add(*texture);
        // Every message template: a script can show any of them.
        for (const MessageTemplate& entry : MessageTemplates::All()) add(entry.style.backgroundTexture);
        if (level.worldSettings.messageStyleOverride) add(level.worldSettings.messageStyleOverride->backgroundTexture);
        return names;
    }

    // The same with each material's pictures in its place: the files the atlas needs.
    std::vector<std::string> CollectLevelImageFileNames(const Level& level) {
        std::vector<std::string> names;
        std::set<std::string> listed;
        const auto add = [&](const std::string& picture) {
            if (!picture.empty() && listed.insert(picture).second) names.push_back(picture);
        };
        for (const std::string& name : CollectLevelTextureNames(level)) {
            if (!MaterialIO::IsMaterial(name)) add(name);
            else if (const std::optional<MaterialAsset> material = MaterialLibrary::Get(name))
                for (const std::string* picture : material->Pictures()) add(*picture);
        }
        return names;
    }

    // Every .mat under Assets. Cheap: a list kept by AssetFileIndex, or the pack's.
    std::vector<std::string> CollectProjectMaterialNames() {
        const fs::path assetsPath = ProjectManager::GetAssetsPath();
        std::vector<std::string> names;
        const auto add = [&](const fs::path& file) {
            if (MaterialIO::IsMaterial(file.filename().string())) names.push_back(file.lexically_relative(assetsPath).generic_string());
        };

        if (AssetFS::IsPacked())
            for (const fs::path& file : AssetFS::ListPackedFiles(assetsPath, true)) add(file);
        else
            for (const fs::path& file : *AssetFileIndex::Files(assetsPath)) add(file);
        return names;
    }

    // RGBA8 pixels times a material's colour.
    void TintPixels(unsigned char* pixels, const size_t count, const Vector3& tint) {
        for (int channel = 0; channel < 3; ++channel) {
            const float factor = std::clamp(channel == 0 ? tint.x : channel == 1 ? tint.y : tint.z, 0.0f, 1.0f);
            if (factor >= 1.0f) continue;
            std::array<unsigned char, 256> table{};
            for (int value = 0; value < 256; ++value) table[value] = static_cast<unsigned char>(static_cast<float>(value) * factor + 0.5f);
            for (size_t i = channel; i < count * 4; i += 4) pixels[i] = table[pixels[i]];
        }
    }

    // Every image the Asset Browser shows as a texture, anywhere under
    // Assets, as the same Assets-relative reference the browser hands out.
    // Safe on any thread: the background atlas load runs it on a worker.
    std::vector<std::string> CollectProjectImageFileNames(const fs::path& assetsPath) {
        static const std::set<std::string> kImageExtensions = {".png", ".jpg", ".jpeg"};

        std::vector<std::string> imageNames;

        if (AssetFS::IsPacked()) {
            for (const fs::path& file : AssetFS::ListPackedFiles(assetsPath, true)) {
                const fs::path relative = file.lexically_relative(assetsPath);

                // Hidden entries aren't shown in the Asset Browser either.
                bool hidden = false;
                for (const fs::path& part : relative) {
                    const std::string partName = part.string();
                    if (!partName.empty() && partName.front() == '.') hidden = true;
                }
                if (hidden) continue;

                std::string extension = file.extension().string();
                std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

                if (kImageExtensions.contains(extension)) imageNames.push_back(relative.generic_string());
            }

            std::ranges::sort(imageNames);
            return imageNames;
        }

        std::error_code ec;
        for (fs::recursive_directory_iterator it(assetsPath, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();

            // Hidden entries aren't shown in the Asset Browser either.
            if (!name.empty() && name.front() == '.') {
                if (it->is_directory()) it.disable_recursion_pending();
                continue;
            }

            if (!it->is_regular_file()) continue;

            std::string extension = it->path().extension().string();
            std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

            if (kImageExtensions.contains(extension))
                imageNames.push_back(it->path().lexically_relative(assetsPath).generic_string());
        }

        std::ranges::sort(imageNames);
        return imageNames;
    }

#ifndef TILKY_STANDALONE
    // CollectProjectImageFileNames and those images' write times, kept until
    // an image under Assets changes. Walking Assets and reading every
    // image's time took ~200 ms on a 1700-image project, on every switch
    // into the runtime editor or Play.
    FolderWatcher imageWatcher({".png", ".jpg", ".jpeg"});
    std::uint64_t cachedImageGeneration = 0;
    std::vector<std::string> cachedProjectImages;
    std::unordered_map<std::string, size_t> cachedWriteTimes; // project images only
#endif

    std::vector<std::string> CollectProjectImageFileNames() {
        return CollectProjectImageFileNames(ProjectManager::GetAssetsPath());
    }

    size_t WriteTimeHash(const fs::path& assetsPath, const std::string& fileName) {
        fs::file_time_type writeTime;
        const bool found = AssetFS::WriteTime(assetsPath / fs::path(fileName).lexically_normal(), writeTime);
        return !found ? 0 : std::hash<long long>{}(static_cast<long long>(writeTime.time_since_epoch().count()));
    }

    size_t WriteTimeHash(const std::string& fileName) {
        return WriteTimeHash(ProjectManager::GetAssetsPath(), fileName);
    }

    // Reads an image to tightly packed RGBA8. Safe on any thread. Why it
    // failed goes to `error`, or the log without one. The parallel decodes
    // below are quiet: a file they can't read is tried again by
    // GetDecodedImage, which reports it once.
    bool DecodeImageFile(const fs::path& path, DecodedImage& out, std::string* error = nullptr) {
        const auto fail = [&](const std::string& reason) {
            if (error != nullptr) *error = reason;
            else spdlog::error("Couldn't load texture {}: {}", path.string(), reason);
            return false;
        };

        fs::file_time_type writeTime;
        if (!AssetFS::WriteTime(path, writeTime)) return fail("the file does not exist");

        const std::string key = path.string();
        SDL_Surface* loadedSurface = AssetFS::IsPacked() ? AssetFS::LoadImage(path) : IMG_Load(key.c_str());

        if (loadedSurface == nullptr) return fail(std::string("IMG_Load failed: ") + SDL_GetError());

        SDL_Surface* surface = SDL_ConvertSurface(loadedSurface, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(loadedSurface);

        if (surface == nullptr) return fail(std::string("SDL_ConvertSurface failed: ") + SDL_GetError());

        out.width = surface->w;
        out.height = surface->h;
        out.writeTime = writeTime;
        out.pixels.resize(static_cast<std::size_t>(out.width) * out.height * 4);

        for (int row = 0; row < out.height; ++row) {
            const unsigned char* srcRow = static_cast<unsigned char*>(surface->pixels) + row * surface->pitch;
            std::memcpy(out.pixels.data() + static_cast<std::size_t>(row) * out.width * 4, srcRow, out.width * 4);
        }

        SDL_DestroySurface(surface);
        return true;
    }

    // Decodes `paths` on several threads (this one among them); a file that
    // fails stays empty. Stops early once `cancelled` is set, and counts
    // each decoded file in `done`.
    std::vector<std::optional<DecodedImage>> DecodeImagesInParallel(const std::vector<fs::path>& paths,
                                                                     const std::atomic<bool>* cancelled = nullptr,
                                                                     std::atomic<size_t>* done = nullptr,
                                                                     const unsigned sharedWith = 1) {
        std::vector<std::optional<DecodedImage>> images(paths.size());
        std::atomic<size_t> next{0};

        const auto work = [&] {
            while (cancelled == nullptr || !*cancelled) {
                const size_t index = next.fetch_add(1);
                if (index >= paths.size()) return;

                std::string quiet;
                if (DecodedImage image; DecodeImageFile(paths[index], image, &quiet)) images[index] = std::move(image);
                if (done != nullptr) done->fetch_add(1);
            }
        };

        // As many threads as the CPU has, but one for the main thread;
        // `sharedWith` jobs running at once split them.
        const size_t helperCount = CpuThreads::ForJob(paths.size(), 1, sharedWith) - 1;

        std::vector<std::thread> helpers;
        helpers.reserve(helperCount);
        for (size_t i = 0; i < helperCount; ++i) helpers.emplace_back(work);

        work();
        for (std::thread& helper : helpers) helper.join();

        return images;
    }
}

// The engine's first atlas: the project's image list, and the open level's
// images with their write times decoded on workers, then built on the main
// thread by UpdateBackgroundLoad (or FinishBackgroundLoad, which Play calls)
// from what it left in the caches.
struct RendererCore::BackgroundAtlasLoad {
    fs::path assetsPath;
    std::uint64_t imageGeneration = 0; // the image watcher's, read before the scan
    std::vector<std::string> levelImages; // set before the worker starts
    bool listProjectImages = true;        // false: the list the renderer has is still current

    // Written by the worker before `finished`.
    std::vector<std::string> projectImages;
    std::unordered_map<std::string, size_t> writeTimes;
    std::vector<std::pair<std::string, DecodedImage>> decoded; // keyed as decodedImageCache is

    std::atomic<bool> listed{false};
    std::atomic<size_t> total{0};
    std::atomic<size_t> done{0};
    std::atomic<bool> cancelled{false};
    std::atomic<bool> finished{false};

    std::thread worker;

    ~BackgroundAtlasLoad() {
        cancelled = true;
        if (worker.joinable()) worker.join();
    }

    void Run() {
        // Walking a big Assets folder takes seconds; a level switch skips it.
        if (listProjectImages) projectImages = CollectProjectImageFileNames(assetsPath);

        std::vector<fs::path> paths;
        paths.reserve(levelImages.size());

        for (const std::string& fileName : levelImages) {
            if (cancelled) break;
            writeTimes.emplace(fileName, WriteTimeHash(assetsPath, fileName));
            paths.push_back(assetsPath / fs::path(fileName).lexically_normal());
        }

        total = paths.size();
        listed = true;

        // The sound load runs at the same time.
        std::vector<std::optional<DecodedImage>> images = DecodeImagesInParallel(paths, &cancelled, &done, 2);

        decoded.reserve(images.size());
        for (size_t i = 0; i < images.size(); ++i)
            if (images[i]) decoded.emplace_back(paths[i].string(), std::move(*images[i]));

        finished = true;
    }
};

// A level change's images, decoding on worker threads (BeginTexturePreload).
struct RendererCore::TexturePreload {
    std::vector<fs::path> paths;
    std::vector<std::optional<DecodedImage>> images; // written by the worker before `finished`
    std::atomic<size_t> done{0};
    std::atomic<bool> cancelled{false};
    std::atomic<bool> finished{false};
    std::thread worker;

    ~TexturePreload() {
        cancelled = true;
        if (worker.joinable()) worker.join();
    }
};

void RendererCore::BeginTexturePreload(const std::vector<std::string>& imageNames) {
    FinishTexturePreload();

    auto job = std::make_shared<TexturePreload>();
    for (const std::string& fileName : imageNames) {
        fs::path path = ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal();
        if (!decodedImageCache.contains(path.string())) job->paths.push_back(std::move(path));
    }
    if (job->paths.empty()) return;

    job->worker = std::thread([raw = job.get()] {
        raw->images = DecodeImagesInParallel(raw->paths, &raw->cancelled, &raw->done, 2); // with the sound preload
        raw->finished = true;
    });
    texturePreload = std::move(job);
}

std::pair<size_t, size_t> RendererCore::TexturePreloadProgress() const {
    if (!texturePreload) return {0, 0};
    return {texturePreload->done.load(), texturePreload->paths.size()};
}

void RendererCore::FinishTexturePreload() {
    if (!texturePreload) return;

    const std::shared_ptr<TexturePreload> job = std::move(texturePreload);
    if (job->worker.joinable()) job->worker.join();

    for (size_t i = 0; i < job->images.size() && i < job->paths.size(); ++i)
        if (job->images[i]) decodedImageCache[job->paths[i].string()] = std::move(*job->images[i]);
}

bool RendererCore::BuildTextureAtlasFromLevel() {
#ifndef TILKY_STANDALONE
    // Still decoding: UpdateBackgroundLoad builds it, with whatever the
    // level uses by then. Until then the 3D view draws untextured.
    if (backgroundAtlas) return true;

    // The engine's first atlas, and one for a level whose images aren't
    // decoded yet (another level opened), decode in the background so the
    // editor never waits; the old atlas stays meanwhile. Play builds at once:
    // it can't start without them. The exported game builds its own before
    // the first frame.
    std::vector<std::string> levelImages = CollectLevelImageFileNames(LevelManager::CurrentLevel());
    const auto notDecoded = [&] {
        constexpr size_t IN_THE_BACKGROUND = 16; // fewer decode at once
        size_t count = 0;
        for (const std::string& fileName : levelImages)
            if (!decodedImageCache.contains((ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal()).string()) &&
                ++count >= IN_THE_BACKGROUND)
                return true;
        return false;
    };

    const bool justDecoded = std::exchange(buildingAfterBackgroundLoad, false);
    if (!AssetSets::HasCurrentSet() && !justDecoded && (!AtlasExists() || notDecoded())) {
        auto job = std::make_shared<BackgroundAtlasLoad>();
        job->assetsPath = ProjectManager::GetAssetsPath();
        job->levelImages = std::move(levelImages);
        // Read before the scan, like below: a change during it rescans.
        job->imageGeneration = imageWatcher.Generation(job->assetsPath);
        job->listProjectImages = job->imageGeneration != cachedImageGeneration;
        job->worker = std::thread([raw = job.get()] { raw->Run(); });
        backgroundAtlas = std::move(job);

        spdlog::info("Building the texture atlas in the background");
        return true;
    }
#endif

    const Level& level = LevelManager::CurrentLevel();

    // What goes in: the images the level draws (added below), and in an
    // exported game with per-level sets the rest of the level's set. A
    // texture outside that (assigned in the editor, or set from Lua) goes in
    // the spare room the first time it is drawn (ServiceLateTextures).
#ifndef TILKY_STANDALONE
    // The editor works the same way, with editor Play's simulated set in
    // place of the packed one. With every image in Assets in it, a big
    // project took seconds to open and Play waited for all of them.
    lateTexturesEnabled = true;

    // Read before scanning: a change made during the scan moves the
    // generation on, so the next call scans again.
    const std::uint64_t imageGeneration = imageWatcher.Generation(ProjectManager::GetAssetsPath());

    if (imageGeneration != cachedImageGeneration) {
        cachedProjectImages = CollectProjectImageFileNames();
        cachedWriteTimes.clear();
        cachedImageGeneration = imageGeneration;
    }

    // What the atlas held since the level was opened stays in it, in the
    // order it came, so going into Play and back reuses the atlas instead of
    // rebuilding it: the first Play adds the level's set, later ones find it
    // there. Images deleted since drop out.
    if (keptAtlasLevel != level.name) {
        keptAtlasImages.clear();
        keptAtlasLevel = level.name;
    }

    std::vector<std::string> referencedFileNames;
    for (const std::string& fileName : keptAtlasImages)
        if (AssetFS::IsFile(ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal())) referencedFileNames.push_back(fileName);

    if (AssetSets::HasCurrentSet()) {
        std::set<std::string> kept(referencedFileNames.begin(), referencedFileNames.end());
        for (const std::string& fileName : cachedProjectImages)
            if (AssetSets::InCurrentSet(fileName) && !kept.contains(fileName)) referencedFileNames.push_back(fileName);
    }

    if (lateTexturesGeneration != AssetSets::SessionGeneration()) {
        lateTextures.clear();
        lateTexturesGeneration = AssetSets::SessionGeneration();
    }
#else
    // An exported game with per-level sets: only the level's (and the
    // Always Loaded ones), still in name order.
    lateTexturesEnabled = AssetFS::IsPacked() && AssetSets::HasPackedSets();

    std::vector<std::string> referencedFileNames;
    if (lateTexturesEnabled) {
        for (std::string& fileName : CollectProjectImageFileNames())
            if (AssetSets::InCurrentSet(fileName)) referencedFileNames.push_back(std::move(fileName));
    }
    else referencedFileNames = CollectProjectImageFileNames();

    // Late textures of an earlier level go with it.
    if (lateTexturesGeneration != AssetSets::SessionGeneration()) {
        lateTextures.clear();
        lateTexturesGeneration = AssetSets::SessionGeneration();
    }
#endif

    // Images only post shaders read (sampler2D uniforms) get their own GPU
    // texture: lookup tables can be big, and they'd fill the atlas for
    // nothing. One a level draws too is added again below.
    if (const std::set<std::string> postTextures = PostShaders::TextureAssets(); !postTextures.empty())
        std::erase_if(referencedFileNames, [&](const std::string& fileName) { return postTextures.contains(fileName); });

    {
        std::set<std::string> alreadyListed(referencedFileNames.begin(), referencedFileNames.end());

        const auto addIfMissing = [&](const std::string& fileName) {
            if (!fileName.empty() && alreadyListed.insert(fileName).second) referencedFileNames.push_back(fileName);
        };

        for (const std::string& fileName : CollectLevelImageFileNames(level)) addIfMissing(fileName);
        for (const std::string& fileName : lateTextures) addIfMissing(fileName);
    }

#ifndef TILKY_STANDALONE
    keptAtlasImages = referencedFileNames;
#endif

    // The engine keeps the atlas between Play sessions; it only has to be
    // rebuilt when an image, the image order or the sampling changed.
    size_t signature = std::hash<int>{}(static_cast<int>(level.rendererSettings.Filter(TextureUse::Walls).preset));

    const auto combine = [&signature](const size_t value) {
        signature ^= value + 0x9e3779b97f4a7c15ULL + (signature << 6) + (signature >> 2);
    };

    for (size_t index = 0; index < referencedFileNames.size(); ++index) {
        const std::string& fileName = referencedFileNames[index];
        combine(std::hash<std::string>{}(fileName));

#ifndef TILKY_STANDALONE
        // Images in Assets: their times are kept until the image watcher sees
        // a change. One outside Assets (a level may name any path) is read
        // every time.
        if (!fs::path(fileName).is_absolute()) {
            const auto [cached, inserted] = cachedWriteTimes.try_emplace(fileName, 0);
            if (inserted) cached->second = WriteTimeHash(fileName);

            combine(cached->second);
            continue;
        }
#endif

        combine(WriteTimeHash(fileName));
    }

    if (AtlasExists() && signature == atlasSignature) {
        if (AddLevelMaterials()) RefreshAtlasGpu(ResolveTextureSampling(level.rendererSettings, TextureUse::Walls));
        spdlog::info("Texture atlas unchanged, reusing it");
        return true;
    }

    // Only the atlas itself. The standalone textures - the asset browser's
    // and inspector's previews, the sky - stay; just the ones whose file
    // changed are reloaded. Deleting them all made every preview reload at
    // once, so the browser went blank for a moment after each rebuild.
    DestroyAtlas();
    ReloadChangedTextures();

    textureRegions.clear();
    textureRegions.resize(referencedFileNames.size());
    atlasLevelRegions.clear();
    textureRegionIndexByName.clear();

    // Pass 1: decode (or reuse) each image and give it a spot. Images are
    // packed in shelves; when a page is full the next one starts.
    struct Placement {
        const DecodedImage* image;
        AtlasBlockLayout layout;
        int page;
        int x;
        int y;
    };

    std::vector<Placement> placements;
    placements.reserve(referencedFileNames.size());

    std::unordered_set<std::string> stillOnDisk;

    // Images never decoded before, decoded together on several threads.
    // Ones decoded already but changed since are few; GetDecodedImage
    // redoes those below.
    {
        std::vector<fs::path> notDecoded;

        for (const std::string& fileName : referencedFileNames) {
            fs::path path = ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal();
            if (!decodedImageCache.contains(path.string())) notDecoded.push_back(std::move(path));
        }

        if (notDecoded.size() > 1) {
            std::vector<std::optional<DecodedImage>> images = DecodeImagesInParallel(notDecoded);
            for (size_t i = 0; i < images.size(); ++i)
                if (images[i]) decodedImageCache[notDecoded[i].string()] = std::move(*images[i]);
        }
    }

    AtlasCursor cursor;

    const int maxLayers = MaxAtlasPages();

    // Reported together after the loop: "name (why)".
    std::vector<std::string> failed;

    // Each image's block first, then packed tallest first: shelves of
    // similar heights waste far less of a page than file order did.
    struct Candidate {
        int index;
        const DecodedImage* image;
        AtlasBlockLayout layout;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(referencedFileNames.size());

    for (int i = 0; i < static_cast<int>(referencedFileNames.size()); ++i) {
        const std::string& fileName = referencedFileNames[i];
        const fs::path path = ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal();

        std::string error;
        const DecodedImage* image = GetDecodedImage(path, &error);
        if (image == nullptr) {
            failed.push_back(fmt::format("{} ({})", fileName, error));
            continue;
        }

        stillOnDisk.insert(path.string());

        AtlasBlockLayout layout = LayoutAtlasBlock(image->width, image->height);
        if (layout.width > ATLAS_SIZE || layout.height > ATLAS_SIZE) {
            failed.push_back(fmt::format("{} (too large for the atlas: {}x{})", fileName, image->width, image->height));
            continue;
        }

        candidates.push_back({i, image, std::move(layout)});
    }

    std::ranges::stable_sort(candidates, [](const Candidate& a, const Candidate& b) { return a.layout.height > b.layout.height; });

    for (Candidate& candidate : candidates) {
        const std::string& fileName = referencedFileNames[candidate.index];

        int page = 0;
        int cursorX = 0;
        int cursorY = 0;
        if (!PlaceInAtlas(candidate.layout.width, candidate.layout.height, maxLayers, cursor, page, cursorX, cursorY)) {
            failed.push_back(fmt::format("{} (the atlas is full: {} pages)", fileName, maxLayers));
            continue;
        }

        textureRegions[candidate.index] = MakeAtlasRegion(*candidate.image, candidate.layout, page, cursorX, cursorY);

        // Only recorded once packing has actually succeeded, so a texture
        // that failed to load/pack correctly resolves through
        // GetTextureRegionIndex() to -1 ("no texture") instead of pointing
        // at an unused, zero-initialized region slot.
        textureRegionIndexByName[fileName] = candidate.index;

        placements.push_back({candidate.image, std::move(candidate.layout), page, cursorX, cursorY});
    }

    // Images deleted from disk since the last build don't need to stay
    // decoded. The rest stay, so going back to a level, or into Play, finds
    // its images ready.
    std::erase_if(decodedImageCache, [&](const auto& entry) {
        return !stillOnDisk.contains(entry.first) && !AssetFS::IsFile(fs::path(entry.first));
    });

    // Room for textures used outside the set: the rest of the last page and a spare one.
    const int pageCount = std::min(cursor.page + 1 + (lateTexturesEnabled ? 1 : 0), std::max(maxLayers, 1));
    atlasPageCount = pageCount;
    atlasCursor = cursor;

    // Pass 2: fill each page on the CPU and upload it as one layer. Each
    // texture's block brings its own mips (BuildAtlasBlock).
    CreateAtlasGpu(pageCount);

    std::vector<unsigned char> atlasPixels(static_cast<size_t>(ATLAS_SIZE) * ATLAS_SIZE * 4);

    for (int currentPage = 0; currentPage < pageCount; ++currentPage) {
        std::ranges::fill(atlasPixels, 0);

        std::vector<const Placement*> onPage;
        for (const Placement& placement : placements)
            if (placement.page == currentPage) onPage.push_back(&placement);

        // Each block written straight into the page, on several threads: blocks never overlap.
        std::atomic<size_t> next{0};
        const auto work = [&] {
            for (size_t index = next.fetch_add(1); index < onPage.size(); index = next.fetch_add(1)) {
                const Placement& placement = *onPage[index];
                const std::vector<unsigned char> block = BuildAtlasBlock(*placement.image, placement.layout);
                const size_t rowBytes = static_cast<size_t>(placement.layout.width) * 4;
                for (int row = 0; row < placement.layout.height; ++row)
                    std::memcpy(atlasPixels.data() + (static_cast<size_t>(placement.y + row) * ATLAS_SIZE + placement.x) * 4,
                                block.data() + row * rowBytes, rowBytes);
            }
        };
        std::vector<std::thread> helpers;
        for (unsigned i = 1; i < CpuThreads::ForJob(onPage.size()); ++i) helpers.emplace_back(work);
        work();
        for (std::thread& helper : helpers) helper.join();

        UploadAtlasPage(currentPage, atlasPixels.data());
    }

    AddLevelMaterials();
    FinishAtlasGpu(ResolveTextureSampling(level.rendererSettings, TextureUse::Walls));

    atlasSignature = signature;

    spdlog::info("Created texture atlas with {} texture region(s) on {} page(s)", placements.size(), pageCount);
    if (!failed.empty())
        spdlog::error("Couldn't load {} texture(s): {}", failed.size(), fmt::join(failed, "; "));

    return true;
}

bool RendererCore::PlaceInAtlas(const int width, const int height, const int pageLimit, AtlasCursor& cursor, int& outPage, int& outX,
                                int& outY) {
    if (cursor.x + width > ATLAS_SIZE) {
        cursor.x = 0;
        cursor.y += cursor.shelfHeight;
        cursor.shelfHeight = 0;
    }

    if (cursor.y + height > ATLAS_SIZE) {
        if (cursor.page + 1 >= pageLimit) return false;

        ++cursor.page;
        cursor.x = 0;
        cursor.y = 0;
        cursor.shelfHeight = 0;
    }

    outPage = cursor.page;
    outX = cursor.x;
    outY = cursor.y;

    cursor.x += width;
    cursor.shelfHeight = std::max(cursor.shelfHeight, height);
    return true;
}

namespace {
    // Whether light gets through some of it (Rendering.fs.glsl's BlocksLight).
    bool HasHoles(const DecodedImage& image) {
        const unsigned char* pixels = image.pixels.data();
        for (size_t i = 3; i < image.pixels.size(); i += 4) if (pixels[i] < 128) return true;
        return false;
    }
}

RendererCore::AtlasBlockLayout RendererCore::LayoutAtlasBlock(const int imageWidth, const int imageHeight) {
    AtlasBlockLayout layout;

    int width = std::max(imageWidth, 1);
    int height = std::max(imageHeight, 1);
    layout.levels.push_back({ATLAS_PADDING, ATLAS_PADDING, width, height});
    layout.width = width + ATLAS_PADDING * 2;
    layout.height = height + ATLAS_PADDING * 2;

    // The smaller levels in a row under level 0 (wide images) or a column
    // beside it (tall ones): the long side of the strip follows the image's.
    const bool row = imageWidth >= imageHeight;
    int along = 0; // the strip's length so far
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);

        AtlasBlockLayout::Level level{0, 0, width, height};
        if (row) {
            level.x = along + ATLAS_PADDING;
            level.y = layout.levels[0].height + ATLAS_PADDING * 3;
            along += width + ATLAS_PADDING * 2;
        } else {
            level.x = layout.levels[0].width + ATLAS_PADDING * 3;
            level.y = along + ATLAS_PADDING;
            along += height + ATLAS_PADDING * 2;
        }
        layout.levels.push_back(level);
    }

    // Big enough for level 0 and the strip.
    const AtlasBlockLayout::Level& first = layout.levels[0];
    if (layout.levels.size() > 1) {
        const AtlasBlockLayout::Level& second = layout.levels[1];
        if (row) {
            layout.width = std::max(layout.width, along);
            layout.height = first.height + ATLAS_PADDING * 2 + second.height + ATLAS_PADDING * 2;
        } else {
            layout.width = first.width + ATLAS_PADDING * 2 + second.width + ATLAS_PADDING * 2;
            layout.height = std::max(layout.height, along);
        }
    }

    return layout;
}

std::vector<unsigned char> RendererCore::BuildAtlasBlock(const DecodedImage& image, const AtlasBlockLayout& layout) {
    std::vector<unsigned char> block(static_cast<size_t>(layout.width) * layout.height * 4, 0);

    // Each level's pixels, tightly packed: level 0 is the image.
    std::vector<unsigned char> current = image.pixels;
    int currentWidth = image.width;
    int currentHeight = image.height;

    for (size_t levelIndex = 0; levelIndex < layout.levels.size(); ++levelIndex) {
        const AtlasBlockLayout::Level& level = layout.levels[levelIndex];

        if (levelIndex > 0) {
            // Each texel the alpha-weighted mean of the texels above it
            // covers (2x2, or 3 wide/tall where an odd side was halved).
            std::vector<unsigned char> next(static_cast<size_t>(level.width) * level.height * 4);
            for (int y = 0; y < level.height; ++y) {
                const int y0 = y * currentHeight / level.height;
                const int y1 = std::max((y + 1) * currentHeight / level.height, y0 + 1);
                for (int x = 0; x < level.width; ++x) {
                    const int x0 = x * currentWidth / level.width;
                    const int x1 = std::max((x + 1) * currentWidth / level.width, x0 + 1);

                    unsigned alphaSum = 0;
                    unsigned weighted[3] = {0, 0, 0};
                    unsigned plain[3] = {0, 0, 0};
                    unsigned count = 0;
                    for (int sy = y0; sy < y1; ++sy)
                        for (int sx = x0; sx < x1; ++sx) {
                            const unsigned char* texel = current.data() + (static_cast<size_t>(sy) * currentWidth + sx) * 4;
                            alphaSum += texel[3];
                            for (int channel = 0; channel < 3; ++channel) {
                                weighted[channel] += static_cast<unsigned>(texel[channel]) * texel[3];
                                plain[channel] += texel[channel];
                            }
                            ++count;
                        }

                    unsigned char* out = next.data() + (static_cast<size_t>(y) * level.width + x) * 4;
                    for (int channel = 0; channel < 3; ++channel)
                        out[channel] = static_cast<unsigned char>(alphaSum > 0 ? (weighted[channel] + alphaSum / 2) / alphaSum
                                                                               : (plain[channel] + count / 2) / count);
                    out[3] = static_cast<unsigned char>((alphaSum + count / 2) / count);
                }
            }
            current = std::move(next);
            currentWidth = level.width;
            currentHeight = level.height;
        }

        // The level and its edges repeated ATLAS_PADDING out.
        for (int row = -ATLAS_PADDING; row < level.height + ATLAS_PADDING; ++row) {
            const int sourceRow = std::clamp(row, 0, level.height - 1);
            const unsigned char* source = current.data() + static_cast<size_t>(sourceRow) * level.width * 4;
            unsigned char* destination = block.data() + (static_cast<size_t>(level.y + row) * layout.width + level.x) * 4;

            for (int column = -ATLAS_PADDING; column < 0; ++column) std::memcpy(destination + column * 4, source, 4);
            std::memcpy(destination, source, static_cast<size_t>(level.width) * 4);
            const unsigned char* lastPixel = source + static_cast<size_t>(level.width - 1) * 4;
            for (int column = level.width; column < level.width + ATLAS_PADDING; ++column)
                std::memcpy(destination + column * 4, lastPixel, 4);
        }
    }

    return block;
}

RendererGpu::GPUTextureRegion RendererCore::MakeAtlasRegion(const DecodedImage& image, const AtlasBlockLayout& layout, const int page,
                                                            const int x, const int y) {
    // Inset half a texel, as the shaders map 0..1 onto texel centres.
    constexpr float halfTexel = .5f;
    const auto rectOf = [&](const AtlasBlockLayout::Level& level) {
        const float left = static_cast<float>(x + level.x);
        const float top = static_cast<float>(y + level.y);
        return Vector4{(left + halfTexel) / static_cast<float>(ATLAS_SIZE), (top + halfTexel) / static_cast<float>(ATLAS_SIZE),
                       (left + static_cast<float>(level.width) - halfTexel) / static_cast<float>(ATLAS_SIZE),
                       (top + static_cast<float>(level.height) - halfTexel) / static_cast<float>(ATLAS_SIZE)};
    };

    const float firstLevel = static_cast<float>(atlasLevelRegions.size());
    for (const AtlasBlockLayout::Level& level : layout.levels)
        atlasLevelRegions.push_back({rectOf(level),
                                     {1.0f, static_cast<float>(page), static_cast<float>(level.width), static_cast<float>(level.height)},
                                     {},
                                     {}});

    return {
        rectOf(layout.levels[0]),
        {1.0f, static_cast<float>(page), static_cast<float>(image.width), static_cast<float>(image.height)},
        SkyCapOf(image),
        {firstLevel, static_cast<float>(layout.levels.size()), HasHoles(image) ? 1.0f : 0.0f, 0.0f}
    };
}

Vector4 RendererCore::AtlasMipSettings(const TextureSampling& sampling) {
    using Mip = CustomRendererSettings::MipmapMode;
    float mode = 0.0f;
    if (sampling.mipmaps && sampling.mipmapMode == Mip::NEAREST) mode = 1.0f;
    else if (sampling.mipmaps && sampling.mipmapMode == Mip::LINEAR) mode = 2.0f;

    // OpenGL's base/max level (Custom) narrow the range as they did with hardware mips.
    const float minLod = std::max(sampling.minLod, static_cast<float>(std::max(sampling.baseLevel, 0)));
    const float maxLod = std::max(std::min(sampling.maxLod, static_cast<float>(std::max(sampling.maxLevel, 0))), minLod);
    return {mode, sampling.lodBias, minLod, maxLod};
}

std::vector<RendererGpu::GPUTextureRegion> RendererCore::AtlasRegionBuffer() const {
    std::vector<RendererGpu::GPUTextureRegion> buffer;
    buffer.reserve(textureRegions.size() + atlasLevelRegions.size());
    buffer.insert(buffer.end(), textureRegions.begin(), textureRegions.end());
    buffer.insert(buffer.end(), atlasLevelRegions.begin(), atlasLevelRegions.end());
    return buffer;
}

// A material's own region: its picture's, plus the rest of it in an entry of
// the level list (GPUTextureRegion::mip.w). False when its picture isn't in the
// atlas, or it has none.
bool RendererCore::PlaceMaterial(const std::string& name) {
    const std::optional<MaterialAsset> material = MaterialLibrary::Get(name);
    const auto picture = material && !MaterialIO::IsMaterial(material->texture) ? textureRegionIndexByName.find(material->texture)
                                                                                 : textureRegionIndexByName.end();

    if (picture == textureRegionIndexByName.end()) {
        textureRegionIndexByName.erase(name);
        return false;
    }

    const Vector3 color = material->color;
    RendererGpu::GPUTextureRegion region = textureRegions[static_cast<size_t>(picture->second)];
    region.skyCap = {region.skyCap.x * color.x, region.skyCap.y * color.y, region.skyCap.z * color.z, region.skyCap.w};

    // Its other pictures' regions + 1, 0 for one that isn't in the atlas (yet, MapMissing).
    const auto regionOf = [&](const std::string& map) {
        const auto found = textureRegionIndexByName.find(map);
        return found != textureRegionIndexByName.end() ? static_cast<float>(found->second + 1) : 0.0f;
    };
    const float normalRegion = material->normalStrength > 0.0f ? regionOf(material->normalMap) : 0.0f;
    const float specularRegion = regionOf(material->specularMap);
    // Without its map nothing shines, rather than all of it.
    const float specularStrength = material->specularMap.empty() || specularRegion > 0.0f ? material->specularStrength : 0.0f;
    const float glowRegion = regionOf(material->glowMap);
    // The same for its glow.
    const float glowStrength = material->glowMap.empty() || glowRegion > 0.0f ? material->glowStrength : 0.0f;
    const float heightRegion = material->heightDepth > 0.0f ? regionOf(material->heightMap) : 0.0f;

    const RendererGpu::GPUTextureRegion entry{
        {color.x, color.y, color.z, 1.0f},
        {normalRegion, material->normalStrength, material->normalFlipY ? -material->normalStrength : material->normalStrength, 0.0f},
        {material->SpecularExponent(), specularStrength, glowStrength, glowRegion},
        {heightRegion, material->heightDepth, specularRegion, 0.0f}
    };

    // Changed: in the place it has, so nothing that holds its index notices.
    if (const auto placed = textureRegionIndexByName.find(name); placed != textureRegionIndexByName.end()) {
        RendererGpu::GPUTextureRegion& own = textureRegions[static_cast<size_t>(placed->second)];
        region.mip.w = own.mip.w;
        atlasLevelRegions[static_cast<size_t>(own.mip.w) - 1] = entry;
        own = region;
        return true;
    }

    atlasLevelRegions.push_back(entry);
    region.mip.w = static_cast<float>(atlasLevelRegions.size());
    textureRegions.push_back(region);
    textureRegionIndexByName[name] = static_cast<int>(textureRegions.size()) - 1;
    return true;
}

// Its normal, specular, glow or height map isn't in the atlas, and is worth a try (ServiceLateTextures).
bool RendererCore::MapMissing(const std::string& name) const {
    const std::optional<MaterialAsset> material = MaterialLibrary::Get(name);
    return material && std::ranges::any_of(std::array{&material->normalMap, &material->specularMap, &material->glowMap, &material->heightMap},
                                           [&](const std::string* map) {
               return !map->empty() && !textureRegionIndexByName.contains(*map) && !unresolvedLevelTextures.contains(*map);
           });
}

// The materials that may be drawn, ahead of their first frame: the level's,
// the ones used before, and in a game the rest of what it may switch to. One
// still missing when it's drawn comes through ServiceLateTextures.
bool RendererCore::AddLevelMaterials() {
    for (const std::string& name : CollectLevelTextureNames(LevelManager::CurrentLevel()))
        if (MaterialIO::IsMaterial(name)) atlasMaterials.insert(name);

#ifdef TILKY_STANDALONE
    const bool all = true;
#else
    const bool all = AssetSets::HasCurrentSet();
#endif
    if (all)
        for (std::string& name : CollectProjectMaterialNames())
            if (!AssetSets::HasCurrentSet() || AssetSets::InCurrentSet(name)) atlasMaterials.insert(std::move(name));

    bool added = false;
    for (const std::string& name : atlasMaterials)
        if (!textureRegionIndexByName.contains(name) && PlaceMaterial(name)) {
            added = true;
            if (MapMissing(name)) missedTextures.insert(name);
        }
    return added;
}

// A material was edited: its region and the rest again. One whose new picture
// or map isn't in the atlas goes through the late textures below.
bool RendererCore::UpdateChangedMaterials() {
    if (atlasMaterialsGeneration == MaterialLibrary::Generation()) return false;
    atlasMaterialsGeneration = MaterialLibrary::Generation();

    std::erase_if(unresolvedLevelTextures, [](const std::string& name) { return MaterialIO::IsMaterial(name); });

    bool changed = false;
    for (const std::string& name : atlasMaterials) {
        changed = true;
        if (!PlaceMaterial(name) || MapMissing(name)) missedTextures.insert(name);
    }
    if (changed) ++atlasMaterialsVersion;
    return changed;
}

// Textures first used last frame that the atlas lacks (the editor, and
// exported games with per-level sets): into the spare room, or a rebuild
// once it's full.
void RendererCore::ServiceLateTextures() {
    const bool materialsChanged = AtlasExists() && !backgroundAtlas && UpdateChangedMaterials();
    if (missedTextures.empty()) {
        if (materialsChanged) RefreshAtlasGpu(ResolveTextureSampling(LevelManager::CurrentLevel().rendererSettings, TextureUse::Walls));
        return;
    }

    // The level's images are decoding in the background (the editor opened
    // another level): the atlas built from them will have these.
    if (backgroundAtlas) {
        missedTextures.clear();
        return;
    }

    std::vector<std::string> names(missedTextures.begin(), missedTextures.end());
    missedTextures.clear();
    std::ranges::sort(names);

    if (!AtlasExists()) return;

    // Materials come after the pictures, theirs among them.
    std::vector<std::string> materials;
    std::erase_if(names, [&](const std::string& name) {
        if (!MaterialIO::IsMaterial(name)) return false;
        if (!unresolvedLevelTextures.contains(name)) materials.push_back(name);
        return true;
    });
    for (const std::string& name : materials) {
        atlasMaterials.insert(name);
        if (const std::optional<MaterialAsset> material = MaterialLibrary::Get(name))
            for (const std::string* picture : material->Pictures())
                if (!picture->empty() && std::ranges::find(names, *picture) == names.end()) names.push_back(*picture);
    }
    // A game with every image in the atlas already.
    if (!lateTexturesEnabled) names.clear();

    const Level& level = LevelManager::CurrentLevel();
    bool added = materialsChanged;
    bool rebuild = false;

    for (const std::string& fileName : names) {
        if (textureRegionIndexByName.contains(fileName) || unresolvedLevelTextures.contains(fileName)) continue;

        const fs::path path = ProjectManager::GetAssetsPath() / fs::path(fileName).lexically_normal();
        const DecodedImage* image = AssetFS::IsFile(path) ? GetDecodedImage(path) : nullptr;

        const AtlasBlockLayout layout = image != nullptr ? LayoutAtlasBlock(image->width, image->height) : AtlasBlockLayout{};
        if (image == nullptr || layout.width > ATLAS_SIZE || layout.height > ATLAS_SIZE) {
            unresolvedLevelTextures.insert(fileName);
            continue;
        }

        AssetSets::NoteOnDemandUse(fileName, "Texture");
        lateTextures.push_back(fileName);

        int page = 0;
        int x = 0;
        int y = 0;
        if (rebuild || !PlaceInAtlas(layout.width, layout.height, atlasPageCount, atlasCursor, page, x, y)) {
            rebuild = true;
            continue;
        }

        // Its block, mips and all, as the full build makes it.
        const std::vector<unsigned char> block = BuildAtlasBlock(*image, layout);
        UploadAtlasRegionGpu(page, x, y, layout.width, layout.height, block.data());

        textureRegions.push_back(MakeAtlasRegion(*image, layout, page, x, y));
        textureRegionIndexByName[fileName] = static_cast<int>(textureRegions.size()) - 1;
        added = true;

        spdlog::info("Added texture '{}' to the atlas on demand", fileName);
    }

    if (rebuild) {
        spdlog::info("The atlas's spare room is used up: rebuilding it with the late textures");
        atlasSignature = 0;
        if (!BuildTextureAtlasFromLevel()) spdlog::error("Failed to rebuild the texture atlas");
        // Didn't fit: not again every frame.
        for (const std::string& fileName : names)
            if (!backgroundAtlas && !textureRegionIndexByName.contains(fileName)) unresolvedLevelTextures.insert(fileName);
        return;
    }

    for (const std::string& name : materials) {
        if (PlaceMaterial(name)) added = true;
        else unresolvedLevelTextures.insert(name); // until the material changes
    }

    if (added) RefreshAtlasGpu(ResolveTextureSampling(level.rendererSettings, TextureUse::Walls));
}

// Decodes an image to RGBA8 once and keeps it until the file changes on disk,
// so rebuilding the atlas doesn't re-read every image in the project.
// Returns nullptr if the file can't be loaded.
const DecodedImage* RendererCore::GetDecodedImage(const fs::path& path, std::string* error) {
    fs::file_time_type writeTime;
    if (!AssetFS::WriteTime(path, writeTime)) {
        if (error != nullptr) *error = "the file does not exist";
        else spdlog::error("Couldn't load texture {}: the file does not exist", path.string());
        return nullptr;
    }

    const std::string key = path.string();

    if (const auto found = decodedImageCache.find(key); found != decodedImageCache.end() && found->second.writeTime == writeTime)
        return &found->second;

    DecodedImage image;
    if (!DecodeImageFile(path, image, error)) return nullptr;

    return &(decodedImageCache[key] = std::move(image));
}

void RendererCore::UpdateBackgroundLoad() {
    if (backgroundAtlas && backgroundAtlas->finished) FinishBackgroundLoad();
}

void RendererCore::FinishBackgroundLoad() {
    if (!backgroundAtlas) return;

    if (!backgroundAtlas->finished) spdlog::info("Waiting for the background texture atlas to finish");

    const std::shared_ptr<BackgroundAtlasLoad> job = std::move(backgroundAtlas);
    if (job->worker.joinable()) job->worker.join();

#ifndef TILKY_STANDALONE
    // What the worker found is what a scan here would: the build below
    // reuses it and only decodes what the level adds from outside Assets.
    if (job->listProjectImages) {
        cachedProjectImages = std::move(job->projectImages);
        cachedWriteTimes.clear();
        cachedImageGeneration = job->imageGeneration;
    }
    cachedWriteTimes.merge(job->writeTimes);
#endif

    for (auto& [key, image] : job->decoded) decodedImageCache[key] = std::move(image);

    // Names that went unresolved while there was no atlas may be in it now.
    unresolvedLevelTextures.clear();

    buildingAfterBackgroundLoad = true; // even if some failed to decode: no second round
    if (!BuildTextureAtlasFromLevel()) {
        spdlog::error("Failed to build texture atlas from level");
        return;
    }

    spdlog::info("Built texture atlas with {} texture region(s) in the background", textureRegions.size());
}

bool RendererCore::IsBackgroundLoading() const {
    return backgroundAtlas != nullptr;
}

IRenderer::BackgroundLoadProgress RendererCore::GetBackgroundLoadProgress() const {
    if (!backgroundAtlas) return {};

    BackgroundLoadProgress progress;
    progress.listed = backgroundAtlas->listed;
    progress.total = backgroundAtlas->total;
    progress.done = backgroundAtlas->done;
    return progress;
}

void RendererCore::CancelBackgroundAtlas() {
    // Its destructor stops the worker and waits for it.
    backgroundAtlas.reset();
}

// The full refresh rescans every image under Assets and reloads the fonts,
// which stalls a frame. A texture already in the atlas needs none of that:
// walls and flats look their region up by name every frame. So only a name
// the atlas has never seen - an image added since it was built - pays.
void RendererCore::ReloadChangedTextureFiles() {
    // The previews (standalone textures) first: the atlas below reuses
    // itself when the image signature looks unchanged.
    ReloadChangedTextures();

#ifndef TILKY_STANDALONE
    // Don't wait for the image watcher to notice the writes: read every
    // write time again, so the atlas sees them now.
    cachedImageGeneration = 0;
    cachedWriteTimes.clear();
#endif

    RefreshTexturesFromLevel();
}

void RendererCore::RefreshTexturesIfLevelNeedsNew() {
    // A new name is drawn as missing once, then ServiceLateTextures adds it
    // to the atlas's spare room at the start of the next frame.
    if (lateTexturesEnabled) return;

    const std::vector<std::string> referenced = CollectReferencedTextureNames(LevelManager::CurrentLevel());

    const auto isNew = [&](const std::string& name) {
        return !textureRegionIndexByName.contains(name) && !unresolvedLevelTextures.contains(name);
    };

    if (std::ranges::none_of(referenced, isNew)) return;

    RefreshTexturesFromLevel();

    // Whatever is still missing doesn't exist (yet); don't rescan for it
    // after every edit.
    for (const std::string& name : referenced)
        if (!textureRegionIndexByName.contains(name)) unresolvedLevelTextures.insert(name);
}

// Resolves a texture filename to its slot in the atlas built above.
// Returns -1 (the same "no texture" sentinel used throughout the wall/
// sector/sprite GPU builders) if the name is empty, was never
// referenced by the level, or failed to pack. Safe to call every frame -
// it's a plain hash lookup, no loading happens here.
int RendererCore::GetTextureRegionIndex(const std::string& fileName) const {
    if (fileName.empty()) return -1;

    const auto found = textureRegionIndexByName.find(fileName);

    if (found == textureRegionIndexByName.end()) {
        // Loaded at the start of the next frame (exported games with per-level sets).
        if (lateTexturesEnabled || MaterialIO::IsMaterial(fileName)) missedTextures.insert(fileName);
        return -1;
    }

    // Editor Play: a texture outside the level's set is reported once.
    if (AssetSets::HasCurrentSet()) {
        if (regionSetCheckedGeneration != AssetSets::SessionGeneration() || regionSetChecked.size() != textureRegions.size()) {
            regionSetChecked.assign(textureRegions.size(), 0);
            regionSetCheckedGeneration = AssetSets::SessionGeneration();
        }

        const auto index = static_cast<size_t>(found->second);
        if (index < regionSetChecked.size() && regionSetChecked[index] == 0) {
            regionSetChecked[index] = 1;
            if (!AssetSets::InCurrentSet(fileName)) AssetSets::NoteOnDemandUse(fileName, "Texture");
        }
    }

    return found->second;
}

int RendererCore::PeekTextureRegionIndex(const std::string& fileName, bool& note) const {
    if (fileName.empty()) return -1;

    const auto found = textureRegionIndexByName.find(fileName);

    if (found == textureRegionIndexByName.end()) {
        if (lateTexturesEnabled || MaterialIO::IsMaterial(fileName)) note = true;
        return -1;
    }

    if (AssetSets::HasCurrentSet()) {
        const auto index = static_cast<size_t>(found->second);
        if (regionSetCheckedGeneration != AssetSets::SessionGeneration() || regionSetChecked.size() != textureRegions.size() ||
            (index < regionSetChecked.size() && regionSetChecked[index] == 0))
            note = true;
    }

    return found->second;
}

// Same tile size as GetTextureTileSize() in Rendering.vs.glsl.
Vector2 RendererCore::SurfaceScroll(const SurfaceTexture& texture, const int regionIndex) const {
    if (texture.scrollX == 0.0 && texture.scrollY == 0.0) return {0.0f, 0.0f};

    Vector2 tile = {TextureTiling::FALLBACK_TILE_SIZE, TextureTiling::FALLBACK_TILE_SIZE};

    if (regionIndex >= 0 && regionIndex < static_cast<int>(textureRegions.size())) {
        const Vector4& data = textureRegions[static_cast<size_t>(regionIndex)].data;
        const float texelsPerUnit = std::max(ProjectManager::GetTexelsPerUnit(), 0.01f);
        if (data.z >= 0.5f && data.w >= 0.5f) tile = {data.z / texelsPerUnit, data.w / texelsPerUnit};
    }

    return texture.WrappedScroll(tile);
}

// ============================================================================
// Standalone textures
// ============================================================================

bool RendererCore::LoadTextureFile(const fs::path& path, GPUTexture& out, const Vector3& tint) {
    SDL_Surface* loadedSurface = AssetFS::IsPacked() ? AssetFS::LoadImage(path) : IMG_Load(path.string().c_str());

    if (loadedSurface == nullptr) {
        spdlog::error("IMG_Load failed for {}: {}", path.string(), SDL_GetError());
        return false;
    }

    SDL_Surface* convertedSurface = SDL_ConvertSurface(loadedSurface, SDL_PIXELFORMAT_RGBA32);

    SDL_DestroySurface(loadedSurface);

    if (convertedSurface == nullptr) {
        spdlog::error("SDL_ConvertSurface failed for {}: {}", path.string(), SDL_GetError());
        return false;
    }

    // Tightly packed rows for the backends.
    std::vector<unsigned char> pixels;
    const void* rows = convertedSurface->pixels;

    const bool tinted = tint.x < 1.0f || tint.y < 1.0f || tint.z < 1.0f;
    if (convertedSurface->pitch != convertedSurface->w * 4 || tinted) {
        pixels.resize(static_cast<size_t>(convertedSurface->w) * convertedSurface->h * 4);
        for (int row = 0; row < convertedSurface->h; ++row)
            std::memcpy(pixels.data() + static_cast<size_t>(row) * convertedSurface->w * 4,
                        static_cast<const unsigned char*>(convertedSurface->pixels) + row * convertedSurface->pitch,
                        static_cast<size_t>(convertedSurface->w) * 4);
        TintPixels(pixels.data(), pixels.size() / 4, tint);
        rows = pixels.data();
    }

    UploadTexturePixels(path, rows, convertedSurface->w, convertedSurface->h, out);
    out.tint = tint;

    SDL_DestroySurface(convertedSurface);

    return true;
}

void RendererCore::UploadTexturePixels(const fs::path& path, const void* pixels, const int width, const int height, GPUTexture& out) {
    out.id = UploadTextureGpu(pixels, width, height);
    out.width = width;
    out.height = height;
    out.path = path;
    // As fs::last_write_time with an error code: min() for a missing file.
    if (!AssetFS::WriteTime(path, out.writeTime)) out.writeTime = fs::file_time_type::min();
}

bool RendererCore::FindLoadedTexture(const std::string& fileName, LoadedTexture* out) const {
    const auto found = textureIndexByName.find(fileName);
    if (found == textureIndexByName.end() || found->second < 0 || found->second >= GetTextureCount()) return false;

    const GPUTexture& texture = textures[found->second];
    if (texture.id == 0) return false;

    *out = {texture.id, texture.width, texture.height, TextureImGuiID(texture.id)};
    return true;
}

bool RendererCore::AddDecodedTexture(const std::string& fileName, const fs::path& path, const void* pixels, const int width,
                                     const int height) {
    if (fileName.empty() || textureIndexByName.contains(fileName)) return false;

    // A failed decode is cached as a failed load is, so it isn't retried every frame.
    if (pixels == nullptr || width <= 0 || height <= 0) {
        textureIndexByName.emplace(fileName, -1);
        return false;
    }

    // A material's is its picture with the colour in it.
    std::vector<unsigned char> tinted;
    GPUTexture texture;
    if (const auto material = MaterialIO::IsMaterial(fileName) ? MaterialLibrary::Get(fileName) : std::nullopt) {
        const size_t count = static_cast<size_t>(width) * height;
        tinted.assign(static_cast<const unsigned char*>(pixels), static_cast<const unsigned char*>(pixels) + count * 4);
        TintPixels(tinted.data(), count, material->color);
        pixels = tinted.data();
        texture.tint = material->color;
    }
    UploadTexturePixels(path, pixels, width, height, texture);
    textures.push_back(std::move(texture));
    textureIndexByName.emplace(fileName, static_cast<int>(textures.size()) - 1);
    return true;
}

int RendererCore::CreateTexture(const std::string& fileName) {
    Vector3 tint = {1.0f, 1.0f, 1.0f};
    std::string picture = fileName;
    if (MaterialIO::IsMaterial(fileName)) {
        const std::optional<MaterialAsset> material = MaterialLibrary::Get(fileName);
        if (!material || material->texture.empty()) return -1;
        picture = material->texture;
        tint = material->color;
    }

    fs::path path(picture);

    if (!path.is_absolute()) path = ProjectManager::GetAssetsPath() / path.lexically_normal();

    GPUTexture texture;
    if (!LoadTextureFile(path, texture, tint)) return -1;

    textures.push_back(std::move(texture));

    return static_cast<int>(textures.size()) - 1;
}

void RendererCore::ReloadChangedTextures() {
    for (GPUTexture& texture : textures) {
        if (texture.id == 0 || texture.path.empty()) continue;

        fs::file_time_type writeTime;

        // A deleted file keeps its last good texture rather than going blank.
        if (!AssetFS::WriteTime(texture.path, writeTime) || writeTime == texture.writeTime) continue;

        GPUTexture reloaded;
        if (!LoadTextureFile(texture.path, reloaded, texture.tint)) continue;

        DestroyTextureGpu(texture.id);
        texture = std::move(reloaded);
    }
}

// The previews and skies that show a material, after it changed. Between
// frames only: it replaces textures ImGui may have been given.
void RendererCore::UpdateMaterialTextures() {
    if (materialTexturesGeneration == MaterialLibrary::Generation()) return;
    materialTexturesGeneration = MaterialLibrary::Generation();

    std::erase_if(textureIndexByName, [&](const auto& entry) {
        if (!MaterialIO::IsMaterial(entry.first)) return false;
        if (entry.second < 0 || entry.second >= GetTextureCount()) return true; // failed: worth another try

        GPUTexture& texture = textures[entry.second];
        const std::optional<MaterialAsset> material = MaterialLibrary::Get(entry.first);
        const fs::path path = material && !material->texture.empty()
                                  ? ProjectManager::GetAssetsPath() / fs::path(material->texture).lexically_normal()
                                  : fs::path();

        if (path == texture.path && material->color.x == texture.tint.x && material->color.y == texture.tint.y && material->color.z == texture.tint.z)
            return false;

        std::string error;
        const DecodedImage* image = path.empty() ? nullptr : GetDecodedImage(path, &error);
        // Dropped, not kept: a colour being dragged comes here every frame, and
        // EditorTextureCache asks for the id again after this.
        DropTextureGpu(texture.id);
        texture = {};
        if (image == nullptr) return true; // no picture (yet); its slot stays empty

        std::vector<unsigned char> pixels = image->pixels;
        TintPixels(pixels.data(), pixels.size() / 4, material->color);
        UploadTexturePixels(path, pixels.data(), image->width, image->height, texture);
        texture.tint = material->color;
        return false;
    });
}

// Lazy, filename-keyed resolution on top of the plain textures[] list
// above (NOT the atlas - see GetTextureRegionIndex for that). Used by
// anything that binds a single standalone texture directly, such as
// the background. Loads and caches on first request; returns -1 (never
// crashes) if the file is missing or fails to decode - a failed load is
// cached too, so a broken reference isn't retried every frame.
int RendererCore::GetOrCreateTextureIndex(const std::string& fileName) {
    if (fileName.empty()) return -1;

    const auto found = textureIndexByName.find(fileName);
    if (found != textureIndexByName.end()) return found->second;

    const int index = CreateTexture(fileName);
    textureIndexByName.emplace(fileName, index); // cache -1 too, on failure

    return index;
}

// Like UZDoom's sky cap: the top 30 rows (all of a shorter image) averaged,
// colour weighted by alpha so see-through pixels don't darken it.
Vector4 RendererCore::SkyCapOf(const RendererGpu::DecodedImage& image) {
    if (image.width <= 0 || image.height <= 0) return {};

    const int rows = std::min(30, image.height);
    double red = 0.0, green = 0.0, blue = 0.0, alpha = 0.0;

    for (int row = 0; row < rows; ++row) {
        const unsigned char* pixel = image.pixels.data() + static_cast<size_t>(row) * image.width * 4;
        for (int column = 0; column < image.width; ++column, pixel += 4) {
            const double a = pixel[3];
            red += pixel[0] * a;
            green += pixel[1] * a;
            blue += pixel[2] * a;
            alpha += a;
        }
    }

    if (alpha <= 0.0) return {};

    const double scale = 1.0 / (alpha * 255.0);
    const double count = static_cast<double>(rows) * image.width;
    return {static_cast<float>(red * scale), static_cast<float>(green * scale), static_cast<float>(blue * scale),
            static_cast<float>(alpha / (count * 255.0))};
}

// SkyCapOf for a standalone sky texture (World Settings' Cylinder sky).
// Worked out once per file until the file changes.
Vector4 RendererCore::GetSkyCapColor(const std::string& fileName) {
    const int textureIndex = GetOrCreateTextureIndex(fileName);
    if (textureIndex < 0 || textureIndex >= GetTextureCount()) return {};

    const GPUTexture& texture = GetTexture(textureIndex);
    if (texture.path.empty()) return {};

    const auto tinted = [&texture](const Vector4& color) {
        return Vector4{color.x * texture.tint.x, color.y * texture.tint.y, color.z * texture.tint.z, color.w};
    };

    const std::string key = texture.path.string();
    if (const auto found = skyCapColors.find(key); found != skyCapColors.end() && found->second.writeTime == texture.writeTime)
        return tinted(found->second.color);

    Vector4 color{};
    std::string error;
    if (const DecodedImage* image = GetDecodedImage(texture.path, &error); image != nullptr) color = SkyCapOf(*image);

    skyCapColors[key] = {texture.writeTime, color};
    return tinted(color);
}

void RendererCore::RefreshTexturesFromLevel() {
    // A model that failed to load may have been imported or fixed since.
    failedModelFiles.clear();
    unresolvedLevelTextures.clear();
    // Same for fonts; ones that loaded are reread in case the file changed.
    ReloadFonts();

    if (!BuildTextureAtlasFromLevel()) {
        spdlog::error("Failed to build texture atlas from level");
        return;
    }

    // Still in the background: FinishBackgroundLoad reports it.
    if (backgroundAtlas) return;

    spdlog::info("Built texture atlas with {} texture region(s)", textureRegions.size());
}

const GPUTexture& RendererCore::GetTexture(const int index) const {
    return textures[index];
}

int RendererCore::GetTextureCount() const {
    return static_cast<int>(textures.size());
}

void RendererCore::DestroyAllTextures() {
    for (GPUTexture& texture : textures) {
        if (texture.id != 0) {
            DestroyTextureGpu(texture.id);
            texture.id = 0;
        }

        texture.width = 0;
        texture.height = 0;
    }

    textures.clear();
    textureIndexByName.clear();

    CancelBackgroundAtlas();
    DestroyAtlas();
}

void RendererCore::DestroyAtlas() {
    DestroyAtlasGpu();
    textureRegions.clear();
    atlasLevelRegions.clear();
}

ImTextureID RendererCore::GetImGuiTextureID(const std::string& fileName) {
    const int textureIndex = GetOrCreateTextureIndex(fileName);

    if (textureIndex < 0 || textureIndex >= GetTextureCount()) return ImTextureID{};

    return TextureImGuiID(GetTexture(textureIndex).id);
}
