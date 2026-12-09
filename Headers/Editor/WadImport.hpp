#ifndef TILKY_ENGINE_WADIMPORT_HPP
#define TILKY_ENGINE_WADIMPORT_HPP

// Dropping a .wad on the Asset Browser: tells the user what the WAD is
// (commercial, free, or asks when unknown), then extracts its art, sounds and
// music to Assets/WAD/<name>/. An add-on WAD (PWAD) is read loaded over a
// game WAD (IWAD) imported before, which the user picks; only what it adds
// or changes is extracted, and each file is copyrighted when any lump it was
// made from is. In a project made from a template that ships
// WadSwap.json the dialog also offers to replace the template's own files
// with the WAD's (WadSwap). One that ships WadFolders.json gets the files
// sorted into subfolders (Walls/Metal, Sprites/Enemies/Imp...; WadFolders).
//
// Every extracted file is recorded in WadAssets: which WAD it came from and
// whether that WAD is copyrighted, so Export can keep those out of Data.pak
// later. Editor-only: nothing here runs while a game plays.

#include <filesystem>
#include <optional>
#include <string>

namespace WadAssets {
    // The registry lives next to the project's Assets folder (never inside
    // it, so the Asset Browser doesn't show it and exports don't pack it):
    // <Project>/WadAssets.json. Paths in it are relative to Assets.
    std::filesystem::path RegistryPath();

    struct Origin {
        std::string wadMd5;   // the source WAD's whole-file MD5
        std::string wadFile;  // its file name when imported, e.g. "DOOM.WAD"
        std::string lump;     // the texture / flat name in the WAD
        std::string kind;     // "wall" or "flat"
        bool copyrighted = true;
    };

    // Where an asset under Assets came from, if it came from a WAD.
    std::optional<Origin> Find(const std::filesystem::path& assetAbsolutePath);

    // Whether any asset the registry knows came from a copyrighted WAD (it
    // may have been deleted since; the exporter checks the files themselves).
    bool HasCopyrighted();

    // Keep the registry in step with the Asset Browser's own file operations.
    // Paths are absolute; a folder carries everything under it.
    void OnRenamed(const std::filesystem::path& from, const std::filesystem::path& to);
    void OnCopied(const std::filesystem::path& from, const std::filesystem::path& to);
    void OnDeleted(const std::filesystem::path& path);
}

namespace WadImport {
    [[nodiscard]] bool IsWadFile(const std::filesystem::path& path);

    // Reads and identifies the WAD and opens the import dialog in `owner`'s
    // window. Returns an error message (empty on success) when the WAD can't
    // be imported. `browseFolder` is where the dialog's file picker (locating
    // a moved game WAD) starts: the folder the Asset Browser shows.
    std::string Begin(const void* owner, const std::filesystem::path& wadPath, const std::filesystem::path& assetsRoot,
                      const std::filesystem::path& browseFolder = {});

    // Draws the dialog if `owner` opened it. Returns the folder the WAD was
    // extracted to on the frame extraction finishes.
    std::optional<std::filesystem::path> DrawModal(const void* owner);
}

#endif // TILKY_ENGINE_WADIMPORT_HPP
