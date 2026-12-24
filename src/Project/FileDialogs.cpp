#include "Headers/Project/FileDialogs.hpp"

#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <thread>
#else
#include <SDL3/SDL_dialog.h>
#endif

namespace fs = std::filesystem;

namespace FileDialogs {
#ifdef _WIN32
    namespace {
        HWND OwnerWindow(SDL_Window* parent) {
            if (parent == nullptr) return nullptr;
            return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(parent),
                                                            SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        }

        // Localised text is UTF-8; fs::path would read it as the ANSI code page.
        std::wstring Utf8ToWide(const std::string& text) {
            if (text.empty()) return {};
            const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            std::wstring wide(static_cast<size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
            return wide;
        }

        void SetStartFolder(IFileDialog* dialog, const fs::path& folder) {
            std::error_code ec;
            if (folder.empty() || !fs::is_directory(folder, ec)) return;

            IShellItem* item = nullptr;
            const std::wstring text = folder.lexically_normal().make_preferred().wstring();
            if (SUCCEEDED(SHCreateItemFromParsingName(text.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dialog->SetFolder(item);
                item->Release();
            }
        }

        // Shows the dialog and returns the chosen file-system path.
        std::optional<fs::path> ShowAndGetResult(IFileDialog* dialog, const HWND owner) {
            std::optional<fs::path> picked;
            const HRESULT hr = dialog->Show(owner);
            if (SUCCEEDED(hr)) {
                IShellItem* result = nullptr;
                if (SUCCEEDED(dialog->GetResult(&result))) {
                    PWSTR resultPath = nullptr;
                    if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &resultPath))) {
                        picked = fs::path(resultPath);
                        CoTaskMemFree(resultPath);
                    }
                    result->Release();
                }
            } else if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
                spdlog::error("The file dialog failed (HRESULT 0x{:08x})", static_cast<unsigned>(hr));
            }
            return picked;
        }

        // The dialogs run their own message loop, so each gets a thread of its
        // own and the window behind keeps drawing (SDL does the same).
        template <typename Show>
        void RunOnDialogThread(Show show, Callback onDone) {
            std::thread([show = std::move(show), onDone = std::move(onDone)] {
                const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                std::optional<fs::path> picked = show();
                if (SUCCEEDED(init)) CoUninitialize();
                onDone(std::move(picked));
            }).detach();
        }
    }

    void PickFolderAsync(SDL_Window* parent, const fs::path& startFolder, Callback onDone) {
        const HWND owner = OwnerWindow(parent);

        RunOnDialogThread([owner, startFolder]() -> std::optional<fs::path> {
            IFileOpenDialog* dialog = nullptr;
            const HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
            if (FAILED(hr)) {
                spdlog::error("Couldn't create the folder picker (HRESULT 0x{:08x})", static_cast<unsigned>(hr));
                return std::nullopt;
            }

            DWORD options = 0;
            if (SUCCEEDED(dialog->GetOptions(&options))) {
                dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            }
            SetStartFolder(dialog, startFolder);

            std::optional<fs::path> picked = ShowAndGetResult(dialog, owner);
            dialog->Release();
            return picked;
        }, std::move(onDone));
    }

    void SaveFileAsync(SDL_Window* parent, const fs::path& defaultPath, const std::string& filterName,
                       const std::string& extension, Callback onDone) {
        const HWND owner = OwnerWindow(parent);
        const std::wstring wideFilterName = Utf8ToWide(filterName);
        const std::wstring wideExtension = Utf8ToWide(extension);

        RunOnDialogThread([owner, defaultPath, wideFilterName, wideExtension]() -> std::optional<fs::path> {
            IFileSaveDialog* dialog = nullptr;
            const HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
            if (FAILED(hr)) {
                spdlog::error("Couldn't create the save dialog (HRESULT 0x{:08x})", static_cast<unsigned>(hr));
                return std::nullopt;
            }

            DWORD options = 0;
            if (SUCCEEDED(dialog->GetOptions(&options))) {
                dialog->SetOptions(options | FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            }

            if (!wideExtension.empty()) {
                const std::wstring pattern = L"*." + wideExtension;
                const COMDLG_FILTERSPEC filter = {wideFilterName.c_str(), pattern.c_str()};
                dialog->SetFileTypes(1, &filter);
                dialog->SetDefaultExtension(wideExtension.c_str());
            }

            SetStartFolder(dialog, defaultPath.parent_path());
            if (defaultPath.has_filename()) dialog->SetFileName(defaultPath.filename().wstring().c_str());

            std::optional<fs::path> picked = ShowAndGetResult(dialog, owner);
            dialog->Release();
            return picked;
        }, std::move(onDone));
    }

    bool ShowInFileManager(const fs::path& path) {
        // Explorer only understands backslashes here.
        const std::wstring arguments = L"/select,\"" + fs::path(path).make_preferred().wstring() + L"\"";
        const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(result) > 32;
    }
#else
    bool ShowInFileManager(const fs::path& path) {
#ifdef __APPLE__
        const std::string file = path.string();
        const char* const arguments[] = {"open", "-R", file.c_str(), nullptr};
        SDL_Process* process = SDL_CreateProcess(arguments, false);
        if (process == nullptr) return false;
        SDL_DestroyProcess(process); // only the handle: `open` runs on
        return true;
#else
        return SDL_OpenURL(("file://" + path.parent_path().string()).c_str());
#endif
    }

    namespace {
        // Lives until SDL answers: SDL reads the filter until then.
        struct Request {
            Callback onDone;
            std::string filterName;
            std::string extension;
            SDL_DialogFileFilter filter{};
        };

        void SDLCALL Picked(void* userdata, const char* const* filelist, int) {
            auto* request = static_cast<Request*>(userdata);

            std::optional<fs::path> picked;
            if (filelist == nullptr) spdlog::error("File dialog error: {}", SDL_GetError());
            else if (filelist[0] != nullptr) picked = fs::path(filelist[0]);

            request->onDone(std::move(picked));
            delete request;
        }
    }

    void PickFolderAsync(SDL_Window* parent, const fs::path& startFolder, Callback onDone) {
        auto* request = new Request{std::move(onDone)};
        const std::string start = startFolder.string();
        SDL_ShowOpenFolderDialog(Picked, request, parent, start.empty() ? nullptr : start.c_str(), false);
    }

    void SaveFileAsync(SDL_Window* parent, const fs::path& defaultPath, const std::string& filterName,
                       const std::string& extension, Callback onDone) {
        auto* request = new Request{std::move(onDone), filterName, extension};
        request->filter = {request->filterName.c_str(), request->extension.c_str()};
        const bool hasFilter = !request->extension.empty();
        const std::string start = defaultPath.string();
        SDL_ShowSaveFileDialog(Picked, request, parent, hasFilter ? &request->filter : nullptr,
                               hasFilter ? 1 : 0, start.empty() ? nullptr : start.c_str());
    }
#endif
}
