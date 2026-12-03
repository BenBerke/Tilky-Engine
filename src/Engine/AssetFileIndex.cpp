#include "Headers/Engine/AssetFileIndex.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <system_error>
#include <utility>

#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;

namespace AssetFileIndex {
    namespace {
        // A folder's modified time moves, at once, whenever a file or folder
        // directly in it is added, removed or renamed (not when a file's
        // contents are written). So the list is still right while every
        // folder's time is what it was at the walk: one check per folder
        // instead of per file. (A FolderWatcher was tried first: its reports
        // can arrive after the call that made the change has returned, so a
        // file the editor had just written was sometimes missed.)
        struct Folder {
            fs::path path;
            fs::file_time_type modified;
        };

        // A folder's time moves in clock ticks (up to 2 s on FAT drives), so
        // two changes in one tick leave it the same. A folder changed this
        // close to the walk doesn't vouch for the list: the next call walks
        // again (git's "racy" check).
        constexpr auto TICK_MARGIN = std::chrono::seconds(3);

        struct Index {
            fs::path root;
            std::vector<Folder> folders;
            bool racy = false;
            std::shared_ptr<const FileList> files;
        };

        std::mutex mutex;
        Index cached;

        // Read from the folder itself: the time a listing of its parent
        // gives can lag behind.
        bool ModifiedTime(const fs::path& folder, fs::file_time_type& out) {
            std::error_code ec;
            out = fs::last_write_time(folder, ec);
            return !ec;
        }

        Index Walk(const fs::path& root) {
            Index index;
            index.root = root;
            auto files = std::make_shared<FileList>();
            const fs::file_time_type started = fs::file_time_type::clock::now();

            // Each folder's time is read before its contents are listed, so
            // a change made during the walk shows up at the next check.
            if (fs::file_time_type modified; ModifiedTime(root, modified)) index.folders.push_back({root, modified});

            std::error_code ec;
            for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code typeError;
                if (it->is_directory(typeError)) {
                    if (fs::file_time_type modified; ModifiedTime(it->path(), modified)) index.folders.push_back({it->path(), modified});
                    // One that can't be read is never taken as unchanged.
                    else index.folders.push_back({it->path(), fs::file_time_type::min()});
                }
                else if (it->is_regular_file(typeError)) files->push_back(it->path());
            }

            std::ranges::sort(*files);
            index.files = std::move(files);
            index.racy = std::ranges::any_of(index.folders, [&](const Folder& folder) { return folder.modified > started - TICK_MARGIN; });
            return index;
        }

        bool Unchanged(const Index& index, const fs::path& root) {
            if (!index.files || index.racy || index.root != root || index.folders.empty()) return false;

            return std::ranges::all_of(index.folders, [](const Folder& folder) {
                fs::file_time_type modified;
                return ModifiedTime(folder.path, modified) && modified == folder.modified;
            });
        }
    }

    std::shared_ptr<const FileList> Files(const fs::path& root) {
        if (!ProjectManager::HasProject() || root != ProjectManager::GetAssetsPath()) return Walk(root).files;

        const std::scoped_lock lock(mutex);

        if (!Unchanged(cached, root)) cached = Walk(root);
        return cached.files;
    }
}
