#ifndef TILKY_ENGINE_FILEDIALOGS_HPP
#define TILKY_ENGINE_FILEDIALOGS_HPP

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

struct SDL_Window;

// The system's folder and save dialogs, shared by the launcher and the editor.
// On Windows these are the Explorer-style dialogs (IFileOpenDialog /
// IFileSaveDialog), not the small "Browse For Folder" tree SDL3 opens there;
// on other platforms they are SDL's dialogs.
//
// Both open without blocking the caller. onDone runs on another thread with
// the chosen path, or with nullopt when the user cancels or the dialog fails.
namespace FileDialogs {
    using Callback = std::function<void(std::optional<std::filesystem::path>)>;

    // startFolder is where it opens when that folder exists.
    void PickFolderAsync(SDL_Window* parent, const std::filesystem::path& startFolder, Callback onDone);

    // defaultPath is the folder and file name it opens with. filterName is
    // what the file type list shows, extension its extension without a dot;
    // a name typed without it gets it added.
    void SaveFileAsync(SDL_Window* parent, const std::filesystem::path& defaultPath,
                       const std::string& filterName, const std::string& extension, Callback onDone);

    // Opens the system's file manager on the folder `path` is in, with it
    // selected (Windows and macOS; elsewhere just the folder). False when it
    // couldn't be opened.
    bool ShowInFileManager(const std::filesystem::path& path);
}

#endif //TILKY_ENGINE_FILEDIALOGS_HPP
