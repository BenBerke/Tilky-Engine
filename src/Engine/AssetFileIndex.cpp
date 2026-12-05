#include "Headers/Engine/AssetFileIndex.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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
#ifdef _WIN32
        // FILETIME: 100 ns ticks.
        using Stamp = std::uint64_t;
        constexpr Stamp UNREADABLE = 0;
#else
        using Stamp = fs::file_time_type;
        constexpr Stamp UNREADABLE = fs::file_time_type::min();
#endif

        struct Folder {
            fs::path path;
            Stamp modified;
        };

        // A folder's time moves in clock ticks (up to 2 s on FAT drives), so
        // two changes in one tick leave it the same. A folder changed this
        // close to the walk doesn't vouch for the list: the next call walks
        // again (git's "racy" check).
#ifdef _WIN32
        constexpr Stamp TICK_MARGIN = 3ull * 10'000'000ull;
#else
        constexpr auto TICK_MARGIN = std::chrono::seconds(3);
#endif

        struct Index {
            fs::path root;
            std::vector<Folder> folders;
            bool racy = false;
            std::shared_ptr<const FileList> files;
        };

        std::mutex mutex;
        Index cached;

        // Refresh scopes open (ScopedReuse); while any is, the cached list
        // is handed out without checking the folders.
        int reuseDepth = 0;

        // Read from the folder itself: the time a listing of its parent
        // gives can lag behind.
        bool ModifiedTime(const fs::path& folder, Stamp& out) {
#ifdef _WIN32
            WIN32_FILE_ATTRIBUTE_DATA data;
            if (!GetFileAttributesExW(folder.c_str(), GetFileExInfoStandard, &data)) return false;
            out = (static_cast<Stamp>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
            return true;
#else
            std::error_code ec;
            out = fs::last_write_time(folder, ec);
            return !ec;
#endif
        }

        Stamp Now() {
#ifdef _WIN32
            FILETIME now;
            GetSystemTimeAsFileTime(&now);
            return (static_cast<Stamp>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
#else
            return fs::file_time_type::clock::now();
#endif
        }

        // Each folder's time is read before its contents are listed, so a
        // change made during the walk shows up at the next check.
        void AddFolder(Index& index, const fs::path& folder) {
            Stamp modified;
            // One that can't be read is never taken as unchanged.
            index.folders.push_back({folder, ModifiedTime(folder, modified) ? modified : UNREADABLE});
        }

#ifdef _WIN32
        // MinGW's std::filesystem asks Windows about every entry again for
        // its type (~1.8 s for 8,400 files); the listing already says, so
        // this takes ~50 ms. Same paths as a recursive_directory_iterator:
        // folder / name, linked folders (reparse points) not followed.
        void WalkFolder(Index& index, FileList& files, const fs::path& folder) {
            AddFolder(index, folder);

            WIN32_FIND_DATAW data;
            const HANDLE find = FindFirstFileExW((folder / L"*").c_str(), FindExInfoBasic, &data,
                                                 FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (find == INVALID_HANDLE_VALUE) return; // unreadable: skipped, like skip_permission_denied

            std::vector<fs::path> subfolders;
            do {
                const wchar_t* name = data.cFileName;
                if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) continue;

                const bool isFolder = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                const bool isLink = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;

                if (isFolder) {
                    if (!isLink) subfolders.push_back(folder / name);
                }
                else if ((data.dwFileAttributes & FILE_ATTRIBUTE_DEVICE) == 0) files.push_back(folder / name);
            } while (FindNextFileW(find, &data));

            FindClose(find);

            for (const fs::path& subfolder : subfolders) WalkFolder(index, files, subfolder);
        }
#endif

        Index Walk(const fs::path& root) {
            Index index;
            index.root = root;
            auto files = std::make_shared<FileList>();
            const Stamp started = Now();

#ifdef _WIN32
            std::error_code ec;
            if (fs::is_directory(root, ec)) WalkFolder(index, *files, root);
#else
            AddFolder(index, root);

            std::error_code ec;
            for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code typeError;
                if (it->is_directory(typeError)) AddFolder(index, it->path());
                else if (it->is_regular_file(typeError)) files->push_back(it->path());
            }
#endif

            std::ranges::sort(*files);
            index.files = std::move(files);
            index.racy = std::ranges::any_of(index.folders, [&](const Folder& folder) { return folder.modified > started - TICK_MARGIN; });
            return index;
        }

        bool Unchanged(const Index& index, const fs::path& root) {
            if (!index.files || index.root != root || index.folders.empty()) return false;
            if (reuseDepth > 0) return true;
            if (index.racy) return false;

            return std::ranges::all_of(index.folders, [](const Folder& folder) {
                Stamp modified;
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

    ScopedReuse::ScopedReuse() {
        const std::scoped_lock lock(mutex);
        // The first call inside the scope walks if anything changed before it.
        if (reuseDepth++ == 0) cached.files.reset();
    }

    ScopedReuse::~ScopedReuse() {
        const std::scoped_lock lock(mutex);
        --reuseDepth;
    }
}
