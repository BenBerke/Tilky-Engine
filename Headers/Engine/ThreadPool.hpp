#ifndef TILKY_ENGINE_THREADPOOL_HPP
#define TILKY_ENGINE_THREADPOOL_HPP

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

// Worker threads that stay alive for the whole run, so a job split across
// cores every frame doesn't pay for starting threads each time.
//
//   ThreadPool::Shared().ParallelFor(walls.size(), 64, [&](size_t begin, size_t end) {
//       for (size_t i = begin; i < end; ++i) Work(walls[i]);
//   });
//
// ParallelFor splits [0, count) into chunks and the calling thread works
// on them too, so it returns once every chunk is done. Called from inside a
// pool task it runs on the calling thread alone, which can never deadlock.
class ThreadPool {
public:
    // The engine's pool: one worker per hardware thread except the caller's.
    static ThreadPool& Shared();

    explicit ThreadPool(unsigned workerCount);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    [[nodiscard]] unsigned WorkerCount() const { return static_cast<unsigned>(workers.size()); }

    // Calls body(begin, end) over [0, count) in chunks of at least `minChunk`
    // items, on the workers and the calling thread. The first exception a
    // chunk throws is rethrown here once every chunk has finished.
    void ParallelFor(std::size_t count, std::size_t minChunk, const std::function<void(std::size_t begin, std::size_t end)>& body);

    // Runs `task` on a worker. Inside a pool task it runs right away instead.
    std::future<void> Submit(std::function<void()> task);

    // True on one of any pool's worker threads.
    [[nodiscard]] static bool OnWorkerThread();

private:
    void WorkerLoop();
    void Enqueue(std::function<void()> task);

    std::vector<std::thread> workers;
    std::deque<std::function<void()>> queue;
    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
};

#endif //TILKY_ENGINE_THREADPOOL_HPP
