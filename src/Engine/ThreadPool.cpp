#include "Headers/Engine/ThreadPool.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <memory>

#include "Headers/Engine/CpuThreads.hpp"

namespace {
    thread_local bool onWorker = false;

    // One ParallelFor call. Workers hold it through a shared_ptr, so one
    // that only starts after the caller has returned finds no chunk left and
    // never touches the caller's stack.
    struct ParallelJob {
        std::size_t count = 0;
        std::size_t chunkSize = 1;
        std::size_t chunkCount = 0;
        const std::function<void(std::size_t, std::size_t)>* body = nullptr;

        std::atomic<std::size_t> nextChunk{0};
        std::atomic<std::size_t> chunksDone{0};

        std::mutex doneMutex;
        std::condition_variable doneWake;
        std::exception_ptr error;

        // Takes chunks until none are left.
        void Work() {
            for (;;) {
                const std::size_t chunk = nextChunk.fetch_add(1, std::memory_order_relaxed);
                if (chunk >= chunkCount) return;

                const std::size_t begin = chunk * chunkSize;
                const std::size_t end = std::min(count, begin + chunkSize);

                try {
                    (*body)(begin, end);
                }
                catch (...) {
                    const std::lock_guard lock(doneMutex);
                    if (!error) error = std::current_exception();
                }

                if (chunksDone.fetch_add(1, std::memory_order_acq_rel) + 1 == chunkCount) {
                    const std::lock_guard lock(doneMutex);
                    doneWake.notify_all();
                }
            }
        }
    };
}

ThreadPool& ThreadPool::Shared() {
    static ThreadPool pool(CpuThreads::Count() > 1 ? CpuThreads::Count() - 1 : 0);
    return pool;
}

ThreadPool::ThreadPool(const unsigned workerCount) {
    workers.reserve(workerCount);
    for (unsigned i = 0; i < workerCount; ++i) workers.emplace_back([this] { WorkerLoop(); });
}

ThreadPool::~ThreadPool() {
    {
        const std::lock_guard lock(mutex);
        stopping = true;
    }
    wake.notify_all();

    for (std::thread& worker : workers)
        if (worker.joinable()) worker.join();
}

bool ThreadPool::OnWorkerThread() {
    return onWorker;
}

void ThreadPool::WorkerLoop() {
    onWorker = true;

    for (;;) {
        std::function<void()> task;

        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [this] { return stopping || !queue.empty(); });
            if (queue.empty()) return; // stopping, nothing left
            task = std::move(queue.front());
            queue.pop_front();
        }

        task();
    }
}

void ThreadPool::Enqueue(std::function<void()> task) {
    {
        const std::lock_guard lock(mutex);
        queue.push_back(std::move(task));
    }
    wake.notify_one();
}

void ThreadPool::ParallelFor(const std::size_t count, const std::size_t minChunk,
                             const std::function<void(std::size_t begin, std::size_t end)>& body) {
    if (count == 0) return;

    const std::size_t threads = static_cast<std::size_t>(WorkerCount()) + 1;
    const std::size_t smallest = std::max<std::size_t>(1, minChunk);

    // Inline: nothing to share, or already on a worker (waiting on the pool
    // from inside it could wait on itself).
    if (workers.empty() || onWorker || count <= smallest) {
        body(0, count);
        return;
    }

    // A few chunks per thread, so one slow chunk doesn't hold the rest up.
    const std::size_t chunkSize = std::max(smallest, (count + threads * 4 - 1) / (threads * 4));

    const auto job = std::make_shared<ParallelJob>();
    job->count = count;
    job->chunkSize = chunkSize;
    job->chunkCount = (count + chunkSize - 1) / chunkSize;
    job->body = &body;

    const std::size_t helpers = std::min<std::size_t>(WorkerCount(), job->chunkCount - 1);
    for (std::size_t i = 0; i < helpers; ++i) Enqueue([job] { job->Work(); });

    job->Work();

    {
        std::unique_lock lock(job->doneMutex);
        job->doneWake.wait(lock, [&] { return job->chunksDone.load(std::memory_order_acquire) == job->chunkCount; });
    }

    if (job->error) std::rethrow_exception(job->error);
}

std::future<void> ThreadPool::Submit(std::function<void()> task) {
    const auto packaged = std::make_shared<std::packaged_task<void()>>(std::move(task));
    std::future<void> result = packaged->get_future();

    if (workers.empty() || onWorker) (*packaged)();
    else Enqueue([packaged] { (*packaged)(); });

    return result;
}
