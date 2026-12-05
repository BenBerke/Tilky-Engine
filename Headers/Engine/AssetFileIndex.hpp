#pragma once

#include <filesystem>
#include <memory>
#include <vector>

// Every regular file under the project's Assets folder, walked once and kept
// until a file or folder there is added, removed or renamed (seen from the
// folders' modified times, checked on every call).
// Walking a big project took ~0.85 s a time in a Debug build, and starting
// Play used to walk it several times.
//
// Loose files only: callers keep their own AssetFS::IsPacked() branch.
namespace AssetFileIndex {
    using FileList = std::vector<std::filesystem::path>;

    // The files under `root`, sorted, as the paths a recursive_directory_iterator
    // over `root` gives. Cached when `root` is the current project's Assets
    // folder; any other folder is walked each time. Safe from any thread; the
    // list returned never changes.
    [[nodiscard]] std::shared_ptr<const FileList> Files(const std::filesystem::path& root);

    // For one batch of work right after files changed (the Asset Browser's
    // Refresh): the first Files() call inside walks, every later one gets
    // that same list. Without it each call walks again for a few seconds
    // after a change (the folder times are too fresh to trust). Nothing in
    // the scope may add or remove files under Assets and expect to see it.
    class ScopedReuse {
    public:
        ScopedReuse();
        ~ScopedReuse();
        ScopedReuse(const ScopedReuse&) = delete;
        ScopedReuse& operator=(const ScopedReuse&) = delete;
    };
}
