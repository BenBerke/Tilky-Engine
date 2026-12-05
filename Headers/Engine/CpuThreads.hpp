#ifndef TILKY_ENGINE_CPUTHREADS_HPP
#define TILKY_ENGINE_CPUTHREADS_HPP

#include <algorithm>
#include <cstddef>
#include <thread>

// How many threads a parallel job (decoding images or sounds, importing a
// WAD) uses: the computer's hardware threads, so a bigger CPU loads faster.
namespace CpuThreads {
    // The hardware threads (logical cores), at least 1. hardware_concurrency()
    // reports 0 when it can't tell.
    [[nodiscard]] inline unsigned Count() {
        static const unsigned count = std::max(1u, std::thread::hardware_concurrency());
        return count;
    }

    // Threads for a job of `jobs` items, the calling thread included. Leaves
    // `reserved` hardware threads for the rest of the engine (the main thread
    // by default), and splits the remainder between `sharedWith` jobs that run
    // at the same time (the editor's startup sound and texture loads). At
    // least 1, never more than there are items.
    [[nodiscard]] inline unsigned ForJob(const std::size_t jobs, const unsigned reserved = 1, const unsigned sharedWith = 1) {
        const unsigned available = Count() > reserved ? Count() - reserved : 1u;
        const unsigned share = std::max(1u, available / std::max(1u, sharedWith));
        return static_cast<unsigned>(std::clamp<std::size_t>(jobs, 1, share));
    }
}

#endif //TILKY_ENGINE_CPUTHREADS_HPP
