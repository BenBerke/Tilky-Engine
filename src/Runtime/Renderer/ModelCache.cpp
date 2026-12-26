#include "Headers/Runtime/Renderer/ModelCache.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Headers/Engine/CpuThreads.hpp"

namespace fs = std::filesystem;

namespace {
    using Clock = std::chrono::steady_clock;

    constexpr std::chrono::seconds UNUSED_LIFETIME{5};

    // A model's textures are decoded side by side, so a few models at a time is plenty.
    constexpr size_t MAX_WORKERS = 4;

    enum class State { Queued, Loading, Done };

    struct Entry {
        std::string fileName;
        fs::file_time_type writeTime{};
        State state = State::Queued;
        bool keep = false;
        Clock::time_point lastUsed;
        ModelCache::Result result; // once Done
    };

    struct Cache {
        std::mutex mutex;
        std::condition_variable queued;
        std::condition_variable done;
        // By full path: another project's model can have the same name.
        std::unordered_map<std::string, std::shared_ptr<Entry>> entries;
        std::deque<std::shared_ptr<Entry>> queue; // may hold ones that Get() took over
        std::vector<std::thread> workers;
        bool stopping = false;

        ~Cache() { Stop(); }

        void Stop() {
            {
                std::lock_guard lock(mutex);
                stopping = true;
                queue.clear();
                // Nobody will read these now. Get() still may.
                std::erase_if(entries, [](const auto& entry) { return entry.second->state == State::Queued; });
            }
            queued.notify_all();
            for (std::thread& worker : workers) worker.join();
            workers.clear();
            stopping = false;
        }
    };

    Cache& TheCache() {
        static Cache cache;
        return cache;
    }

    // Reads an entry this thread has set to Loading.
    void Read(Cache& cache, const std::shared_ptr<Entry>& entry) {
        ModelCache::Result result;
        try {
            if (std::optional<ModelLoader::ModelData> model = ModelLoader::Load(entry->fileName, result.error)) {
                ModelLoader::DecodeTextures(*model);
                result.model = std::make_shared<const ModelLoader::ModelData>(std::move(*model));
            }
        }
        catch (const std::exception& exception) {
            result = {nullptr, exception.what()};
        }

        {
            std::lock_guard lock(cache.mutex);
            entry->result = std::move(result);
            entry->lastUsed = Clock::now();
            entry->state = State::Done;
        }
        cache.done.notify_all();
    }

    void WorkerLoop(Cache& cache) {
        while (true) {
            std::shared_ptr<Entry> entry;
            {
                std::unique_lock lock(cache.mutex);
                cache.queued.wait(lock, [&] { return cache.stopping || !cache.queue.empty(); });
                if (cache.stopping) return;

                entry = std::move(cache.queue.front());
                cache.queue.pop_front();
                if (entry->state != State::Queued) continue;
                entry->state = State::Loading;
            }
            Read(cache, entry);
        }
    }

    // The entry for the file as it is now. Call with the mutex held.
    std::shared_ptr<Entry> EntryOf(Cache& cache, const std::string& fileName, const std::string& path, const fs::file_time_type writeTime) {
        std::shared_ptr<Entry>& entry = cache.entries[path];
        if (entry == nullptr || entry->writeTime != writeTime) {
            entry = std::make_shared<Entry>();
            entry->fileName = fileName;
            entry->writeTime = writeTime;
        }
        entry->lastUsed = Clock::now();
        return entry;
    }

    std::pair<std::string, fs::file_time_type> Locate(const std::string& fileName) {
        const fs::path path = ModelLoader::ResolveModelPath(fileName);
        std::error_code error; // in a packed game there's no time: always the same
        const fs::file_time_type time = fs::last_write_time(path, error);
        return {ModelLoader::PathToUtf8(path), error ? fs::file_time_type{} : time};
    }
}

namespace ModelCache {
    std::optional<Result> Find(const std::string& fileName) {
        const auto [path, writeTime] = Locate(fileName);
        Cache& cache = TheCache();
        {
            std::lock_guard lock(cache.mutex);
            const auto existing = cache.entries.find(path);
            const bool isNew = existing == cache.entries.end() || existing->second->writeTime != writeTime;

            const std::shared_ptr<Entry> entry = EntryOf(cache, fileName, path, writeTime);
            entry->keep = true;
            if (entry->state == State::Done) return entry->result;
            if (!isNew) return std::nullopt;

            cache.queue.push_back(entry);
            if (cache.workers.size() < CpuThreads::ForJob(std::min(cache.queue.size() + cache.workers.size(), MAX_WORKERS)))
                cache.workers.emplace_back([&cache] { WorkerLoop(cache); });
        }
        cache.queued.notify_one();
        return std::nullopt;
    }

    Result Get(const std::string& fileName, const bool keep) {
        const auto [path, writeTime] = Locate(fileName);
        Cache& cache = TheCache();

        std::unique_lock lock(cache.mutex);
        const std::shared_ptr<Entry> entry = EntryOf(cache, fileName, path, writeTime);
        entry->keep |= keep;

        // Not started yet: quicker here than waiting for a free thread.
        if (entry->state == State::Queued) {
            entry->state = State::Loading;
            lock.unlock();
            Read(cache, entry);
            lock.lock();
        }
        cache.done.wait(lock, [&] { return entry->state == State::Done; });

        if (!entry->keep)
            if (const auto found = cache.entries.find(path); found != cache.entries.end() && found->second == entry) cache.entries.erase(found);

        return entry->result;
    }

    void ReleaseUnused() {
        Cache& cache = TheCache();
        std::lock_guard lock(cache.mutex);
        const Clock::time_point now = Clock::now();
        std::erase_if(cache.entries, [&](const auto& entry) {
            return entry.second->state == State::Done && now - entry.second->lastUsed >= UNUSED_LIFETIME;
        });
    }

    void Shutdown() {
        TheCache().Stop();
        std::lock_guard lock(TheCache().mutex);
        std::erase_if(TheCache().entries, [](const auto& entry) { return entry.second->state == State::Done; });
    }
}
