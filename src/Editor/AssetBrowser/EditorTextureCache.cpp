#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Engine/CpuThreads.hpp"
#include "Headers/Editor/AssetBrowser/ModelPreview.hpp"

#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <cstring>
#include <string_view>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <thread>
#include <unordered_map>
#include <vector>

#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/Renderer/ModelCache.hpp"

namespace {
    constexpr std::chrono::milliseconds UPLOAD_BUDGET{4};

    // Model previews are filed under "<model preview>" + model reference +
    // "|" + the file's write time. '<', '>' and '|' can't be in a Windows file
    // name, so these never clash with a real texture, and a changed model
    // gets a new name - so a new picture.
    constexpr std::string_view MODEL_PREVIEW_PREFIX = "<model preview>";
    constexpr int MODEL_PREVIEW_SIZE = 128;
    constexpr std::chrono::seconds MODEL_WRITE_TIME_RECHECK{1};

    // Main thread only. ModelPreviewName()'s answer per model reference, and
    // when it last read the write time.
    struct ModelPreviewNameEntry {
        std::string name;
        std::chrono::steady_clock::time_point checkedAt;
    };
    std::unordered_map<std::string, ModelPreviewNameEntry> modelPreviewNames;

    // The model reference inside a preview name.
    std::string ModelOfPreviewName(const std::string_view name) {
        std::string_view rest = name.substr(MODEL_PREVIEW_PREFIX.size());
        if (const size_t bar = rest.rfind('|'); bar != std::string_view::npos) rest = rest.substr(0, bar);
        return std::string(rest);
    }

    // A model preview drawn on the CPU, as an RGBA32 surface (nullptr and
    // `error` set when the model can't be drawn).
    SDL_Surface* RenderModelPreview(const std::string& modelReference, std::string& error) {
        std::vector<unsigned char> pixels;
        if (!ModelPreview::Render(modelReference, MODEL_PREVIEW_SIZE, pixels, error)) return nullptr;

        SDL_Surface* surface = SDL_CreateSurface(MODEL_PREVIEW_SIZE, MODEL_PREVIEW_SIZE, SDL_PIXELFORMAT_RGBA32);
        if (surface == nullptr) {
            error = SDL_GetError();
            return nullptr;
        }

        for (int y = 0; y < MODEL_PREVIEW_SIZE; ++y)
            std::memcpy(static_cast<unsigned char*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch,
                        pixels.data() + static_cast<size_t>(y) * MODEL_PREVIEW_SIZE * 4,
                        static_cast<size_t>(MODEL_PREVIEW_SIZE) * 4);
        return surface;
    }

    struct DecodeJob {
        std::string name;
        std::filesystem::path fullPath;
        std::uint64_t generation;
        bool modelPreview = false; // fullPath is a model to draw, not an image
    };

    struct DecodedImage {
        std::string name;
        std::filesystem::path fullPath;
        std::uint64_t generation;
        bool modelPreview;
        SDL_Surface* surface; // RGBA32; nullptr when decoding failed
        std::string error;    // SDL_GetError() is per thread, so it is copied here on the worker
    };

    IRenderer* textureRenderer = nullptr;

    // Main thread only. Every name asked for that finished loading; a failed
    // one has nullopt.
    std::unordered_map<std::string, std::optional<EditorTextureCache::Texture>> cache;

    // Main thread only. Every name with a load in flight, mapped to that
    // load's generation. A finished image whose generation no longer matches
    // (or whose name is gone, after Invalidate()) is stale and thrown away.
    std::unordered_map<std::string, std::uint64_t> pending;
    std::uint64_t nextGeneration = 1;

    // Main thread only. MaterialLibrary::Generation() the materials' textures are from.
    std::uint64_t materialsShown = 0;

    std::filesystem::path PicturePath(const std::string& name) {
        return ProjectManager::GetAssetsPath() / std::filesystem::path(MaterialLibrary::PictureOf(name)).lexically_normal();
    }

    // Main thread only. Decoded images waiting for their texture, carried
    // over between frames when the upload budget runs out.
    std::deque<DecodedImage> readyToUpload;

    // Since the last report: one line once nothing is waiting any more.
    size_t loadedSinceReport = 0;
    std::vector<std::string> failedSinceReport; // "path (why)"

    std::mutex jobMutex;
    std::condition_variable jobAvailable;
    std::deque<DecodeJob> jobs;
    bool stopping = false;

    std::mutex resultMutex;
    std::vector<DecodedImage> results;

    std::vector<std::thread> workers;

    void WorkerLoop() {
        while (true) {
            DecodeJob job;
            {
                std::unique_lock lock(jobMutex);
                jobAvailable.wait(lock, [] { return stopping || !jobs.empty(); });

                if (stopping) return;

                job = std::move(jobs.front());
                jobs.pop_front();
            }

            std::string error;
            SDL_Surface* surface = nullptr;

            if (job.modelPreview) surface = RenderModelPreview(ModelOfPreviewName(job.name), error);
            else {
                surface = IMG_Load(job.fullPath.string().c_str());
                if (surface == nullptr) error = SDL_GetError();
            }

            // The renderer takes RGBA8 rows.
            if (surface != nullptr && surface->format != SDL_PIXELFORMAT_RGBA32) {
                SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
                if (converted == nullptr) error = SDL_GetError();
                SDL_DestroySurface(surface);
                surface = converted;
            }

            std::lock_guard lock(resultMutex);
            results.push_back({std::move(job.name), std::move(job.fullPath), job.generation, job.modelPreview, surface, std::move(error)});
        }
    }

    void StartWorkers() {
        if (!workers.empty()) return;

        stopping = false;

        // Every hardware thread but the main thread's.
        const unsigned workerCount = CpuThreads::ForJob(CpuThreads::Count());

        workers.reserve(workerCount);
        for (unsigned i = 0; i < workerCount; ++i) workers.emplace_back(WorkerLoop);
    }
}

namespace EditorTextureCache {
    void SetRenderer(IRenderer* renderer) {
        textureRenderer = renderer;
    }

    const Texture* Get(const std::string& relativeFileName) {
        if (relativeFileName.empty() || textureRenderer == nullptr) return nullptr;

        if (const auto found = cache.find(relativeFileName); found != cache.end()) {
            if (!found->second.has_value()) return nullptr; // a previously failed load

            // The renderer re-uploads a texture whose file changed (a WAD
            // swap overwrites the template's pictures) and frees the old
            // one, so the id is read again rather than kept: a kept OpenGL
            // id could name another picture by then.
            if (IRenderer::LoadedTexture loaded; textureRenderer->FindLoadedTexture(relativeFileName, &loaded))
                *found->second = Texture{loaded.imguiID, loaded.id, loaded.width, loaded.height};
            return &*found->second;
        }

        if (pending.contains(relativeFileName)) return nullptr;

        // Already loaded by the game or the runtime editor.
        if (IRenderer::LoadedTexture loaded; textureRenderer->FindLoadedTexture(relativeFileName, &loaded)) {
            const auto [it, inserted] = cache.emplace(relativeFileName, Texture{loaded.imguiID, loaded.id, loaded.width, loaded.height});
            return &*it->second;
        }

        // A material without a picture: nothing to load until it changes.
        if (MaterialIO::IsMaterial(relativeFileName) && MaterialLibrary::PictureOf(relativeFileName).empty()) {
            cache.emplace(relativeFileName, std::nullopt);
            return nullptr;
        }

        StartWorkers();

        const std::uint64_t generation = nextGeneration++;
        pending.emplace(relativeFileName, generation);

        {
            const bool modelPreview = IsModelPreviewName(relativeFileName);
            const std::string file = modelPreview ? ModelOfPreviewName(relativeFileName) : relativeFileName;

            std::lock_guard lock(jobMutex);
            jobs.push_back({
                relativeFileName,
                PicturePath(file),
                generation,
                modelPreview
            });
        }

        jobAvailable.notify_one();
        return nullptr;
    }

    void Update() {
        ModelCache::ReleaseUnused();
        if (textureRenderer == nullptr) return;

        // Edited materials: theirs again, and another try for what had failed.
        MaterialLibrary::Poll();
        if (const std::uint64_t materials = MaterialLibrary::Generation(); materials != materialsShown) {
            materialsShown = materials;
            textureRenderer->UpdateMaterialTextures();
            std::erase_if(cache, [](const auto& entry) { return MaterialIO::IsMaterial(entry.first); });
        }

        {
            std::lock_guard lock(resultMutex);
            for (DecodedImage& image : results) readyToUpload.push_back(std::move(image));
            results.clear();
        }

        const auto start = std::chrono::steady_clock::now();
        bool uploadedAny = false;

        while (!readyToUpload.empty()) {
            if (uploadedAny && std::chrono::steady_clock::now() - start >= UPLOAD_BUDGET) break;

            DecodedImage image = std::move(readyToUpload.front());
            readyToUpload.pop_front();

            const auto pendingIt = pending.find(image.name);

            if (pendingIt == pending.end() || pendingIt->second != image.generation) {
                SDL_DestroySurface(image.surface); // safe on nullptr
                continue;
            }

            pending.erase(pendingIt);

            // The material got another picture meanwhile: ask again.
            if (MaterialIO::IsMaterial(image.name) && PicturePath(image.name) != image.fullPath) {
                SDL_DestroySurface(image.surface);
                continue;
            }

            std::optional<Texture> texture;
            IRenderer::LoadedTexture loaded;

            if (image.surface != nullptr) {
                // The game may have loaded it meanwhile; then its texture is used.
                if (!textureRenderer->FindLoadedTexture(image.name, &loaded) &&
                    !textureRenderer->AddDecodedTexture(image.name, image.modelPreview ? std::filesystem::path() : image.fullPath, image.surface->pixels, image.surface->w, image.surface->h))
                    image.error = "the renderer could not make a texture";

                SDL_DestroySurface(image.surface);
                uploadedAny = true;
            }

            if (textureRenderer->FindLoadedTexture(image.name, &loaded))
                texture = Texture{loaded.imguiID, loaded.id, loaded.width, loaded.height};

            if (!texture.has_value()) failedSinceReport.push_back(fmt::format("{} ({})", image.fullPath.string(), image.error));
            else ++loadedSinceReport;

            // Cache the result either way so a broken reference doesn't retry
            // a disk read on every single frame.
            cache.insert_or_assign(std::move(image.name), texture);
        }

        if (pending.empty() && readyToUpload.empty() && (loadedSinceReport > 0 || !failedSinceReport.empty())) {
            if (loadedSinceReport > 0) spdlog::info("EditorTextureCache: loaded {} texture(s)", loadedSinceReport);
            if (!failedSinceReport.empty())
                spdlog::error("EditorTextureCache: couldn't load {} texture(s): {}", failedSinceReport.size(),
                              fmt::join(failedSinceReport, "; "));
            loadedSinceReport = 0;
            failedSinceReport.clear();
        }
    }

    bool IsModelPreviewName(const std::string_view name) {
        return name.starts_with(MODEL_PREVIEW_PREFIX);
    }

    std::string ModelPreviewName(const std::string& modelReference) {
        if (modelReference.empty()) return {};

        const auto now = std::chrono::steady_clock::now();
        const auto found = modelPreviewNames.find(modelReference);
        if (found != modelPreviewNames.end() && now - found->second.checkedAt < MODEL_WRITE_TIME_RECHECK) return found->second.name;

        std::error_code error;
        const auto writeTime = std::filesystem::last_write_time(
            ProjectManager::GetAssetsPath() / std::filesystem::path(modelReference).lexically_normal(), error);

        std::string name = fmt::format("{}{}|{}", MODEL_PREVIEW_PREFIX, modelReference,
                                       error ? 0 : static_cast<long long>(writeTime.time_since_epoch().count()));

        modelPreviewNames.insert_or_assign(modelReference, ModelPreviewNameEntry{name, now});
        return name;
    }

    void Invalidate(const std::string& relativeFileName) {
        pending.erase(relativeFileName);
        cache.erase(relativeFileName);
    }

    void ReloadChangedFiles() {
        if (textureRenderer != nullptr) textureRenderer->ReloadChangedTextureFiles();
    }

    void Destroy() {
        {
            std::lock_guard lock(jobMutex);
            stopping = true;
            jobs.clear();
        }

        jobAvailable.notify_all();

        for (std::thread& worker : workers) worker.join();
        workers.clear();

        for (DecodedImage& image : results) SDL_DestroySurface(image.surface);
        results.clear();

        for (DecodedImage& image : readyToUpload) SDL_DestroySurface(image.surface);
        readyToUpload.clear();

        pending.clear();
        cache.clear();
        modelPreviewNames.clear();
        textureRenderer = nullptr;
    }
}
