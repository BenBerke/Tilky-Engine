#include "Headers/Runtime/SaveWriter.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#include <spdlog/spdlog.h>

namespace {
    namespace fs = std::filesystem;

    class Writer {
    public:
        // Writes what is left before the program ends.
        ~Writer() {
            {
                const std::lock_guard lock(mutex);
                stopping = true;
            }
            wake.notify_all();
            if (thread.joinable()) thread.join();
        }

        void Queue(const fs::path& path, std::function<void()> work) {
            {
                const std::lock_guard lock(mutex);
                const auto waiting = std::ranges::find(jobs, path, &Job::path);
                // Swapped, so the replaced job is freed after the lock is.
                if (waiting != jobs.end()) std::swap(waiting->work, work);
                else jobs.push_back({path, std::move(work)});

                // Most sessions never save: started by the first one that does.
                if (!thread.joinable()) thread = std::thread([this] { Run(); });
            }
            wake.notify_one();
        }

        void Finish() {
            std::unique_lock lock(mutex);
            done.wait(lock, [this] { return jobs.empty() && !busy; });
        }

    private:
        struct Job {
            fs::path path;
            std::function<void()> work;
        };

        void Run() {
            std::unique_lock lock(mutex);
            for (;;) {
                wake.wait(lock, [this] { return stopping || !jobs.empty(); });
                if (jobs.empty()) return; // stopping, nothing left

                Job job = std::move(jobs.front());
                jobs.pop_front();
                busy = true;
                lock.unlock();

                // An exception leaving a thread would end the program.
                try {
                    job.work();
                }
                catch (const std::exception& e) {
                    spdlog::error("Couldn't write save file '{}': {}", job.path.string(), e.what());
                }
                job.work = nullptr; // a big save takes a while to free: not under the lock

                lock.lock();
                busy = false;
                if (jobs.empty()) done.notify_all();
            }
        }

        std::mutex mutex;
        std::condition_variable wake;
        std::condition_variable done;
        std::deque<Job> jobs;
        std::thread thread;
        bool busy = false;
        bool stopping = false;
    };

    Writer writer;
}

namespace SaveWriter {
    void Queue(const fs::path& path, std::function<void()> job) {
        writer.Queue(path, std::move(job));
    }

    void Finish() {
        writer.Finish();
    }

    bool ReplaceFile(const fs::path& path, const char* bytes, const std::size_t size) {
        fs::path temporary = path;
        temporary += ".tmp";

        std::error_code ec;
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            if (out) out.write(bytes, static_cast<std::streamsize>(size));
            if (out) out.close(); // a full disk may only show here
            if (!out) {
                out.close();
                fs::remove(temporary, ec);
                return false;
            }
        }

        fs::rename(temporary, path, ec);
        if (!ec) return true;

        fs::remove(temporary, ec);
        return false;
    }
}
