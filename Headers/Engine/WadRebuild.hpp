#ifndef TILKY_ENGINE_WADREBUILD_HPP
#define TILKY_ENGINE_WADREBUILD_HPP

// Art from a copyrighted WAD is never shipped in an exported game's
// Data.pak. The export lists it instead (LIST_FILE, inside the pack), and the
// game rebuilds it from the player's own WAD, found next to the executable,
// once at startup, before anything is loaded. Any version of the WAD works
// as long as the art itself matches (Wad::PixelHash).
//
// Startup only: nothing here runs while the game plays.

#include <filesystem>
#include <string>
#include <vector>

namespace WadRebuild {
    // In the pack's root, written by the exporter:
    // {"wads": [{"file", "game"}...],
    //  "files": [{"path" (from the pack root), "wad" (index), "lump",
    //             "kind" ("wall"/"flat"/"sprite"/"graphic"/"sound"/"music"),
    //             "pixels" (Wad::PixelHash; pictures) or "data" (Wad::DataHash; sounds, music)}...],
    //  "freedoom": true when players may use another WAD by name}
    inline constexpr const char* LIST_FILE = "WadAssets.json";

    struct MissingWad {
        std::string file; // e.g. "DOOM.WAD"
        std::string game; // e.g. "The Ultimate Doom"; may be empty
        int missingFiles = 0;
    };

    // Rebuilds everything the export listed and hands it to AssetFS. Does
    // nothing for a game that isn't packed or needs no WAD. False when some
    // art couldn't be rebuilt: `missing` says from which WADs.
    // When the export allowed it ("freedoom": true in the list; reported in
    // `freedoomAllowed`), art no WAD matches exactly is taken by name from a
    // Freedoom WAD the player has instead.
    bool RebuildFromPlayerWads(const std::filesystem::path& dataRoot, std::vector<MissingWad>& missing,
                               bool* freedoomAllowed = nullptr);

    // Where the game looks for WADs: its data folder, and on macOS the folder
    // the .app is in.
    std::vector<std::filesystem::path> SearchFolders(const std::filesystem::path& dataRoot);
}

#endif // TILKY_ENGINE_WADREBUILD_HPP
