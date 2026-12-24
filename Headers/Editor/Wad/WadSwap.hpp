#ifndef TILKY_ENGINE_WADSWAP_HPP
#define TILKY_ENGINE_WADSWAP_HPP

// The FPS template's art swap: when a WAD is dropped on a project made from
// a template that ships <Project>/WadSwap.json (written by
// Tools/FpsKit/wad_swap.py), the import dialog offers to overwrite the
// template's own art, sounds and music with the WAD's, in place. Prefabs,
// levels and UI layouts keep pointing at the same files.
//
// - Files the user changed since the template (or since the last swap) are
//   never overwritten; files the WAD has nothing for stay as they are.
// - A monster, item, decoration or effect whose pictures come out a different
//   size is drawn at the new size by itself (sprites are their picture's
//   size times the Transform scale); centred effects get their sprite offset
//   moved to match. A UI picture that changes size gets its UI layout rects
//   resized.
// - Every written file goes into the WadAssets registry like any other WAD
//   asset, so Export leaves copyrighted ones out and the game rebuilds them
//   from the player's WAD (WadRebuild, kind "compose" for put-together pictures).
//
// Editor-only: nothing here runs while a game plays.

#include <atomic>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "Headers/Engine/WadReader.hpp"

namespace WadSwap {
    // <Project>/WadSwap.json.
    std::filesystem::path PlanPath();

    // Whether the open project was made from a template (project.tilky's
    // "template") and has a WadSwap.json to swap its art with.
    bool Available();

    // The recipe groups ("textures", "monsters"...), in the file's order, for
    // the dialog's checkboxes. Empty when not Available.
    std::vector<std::string> Groups();

    // A file (or a set of files drawn together, such as one monster's frames)
    // whose pictures changed size.
    struct SizeChange {
        std::vector<std::string> files; // relative to Assets, '/' separators
        int oldWidth = 0, oldHeight = 0;
        int newWidth = 0, newHeight = 0;
        bool actor = false; // a world sprite drawn by prefabs, else a UI picture
    };

    struct Result {
        int written = 0;
        std::vector<std::string> notInWad;   // the WAD has nothing for these: left as they are
        std::vector<std::string> edited;     // changed, moved or deleted since the template: left alone
        std::vector<std::string> otherPhase; // kept for the other Doom (Doom 1 vs Doom 2 music, Phase 1 looks)
        std::vector<std::string> failed;     // couldn't be made or written (the log says why)
        std::vector<SizeChange> sizes;
        std::string error; // the recipe file can't be read: nothing was done
    };

    // Where the swapped files come from, for their registry entries.
    struct Origin {
        std::string wadMd5;             // the registry's "wad": the WAD dropped
        std::vector<std::string> stack; // an add-on WAD over a game WAD: their MD5s, game WAD first; else empty
        std::uint32_t copyrightedSources = 0; // Wad::SourceBit of each file of `wad` that is copyrighted
    };

    // Overwrites the template's files in the chosen groups with `wad`'s
    // versions and adds their entries to `registry` (WadAssets.json's
    // content; the caller saves it). Runs on the import's worker thread.
    // `identity` is the game WAD's. A file is copyrighted when any lump it
    // was made from is. `total` is set once the work is known; `done` counts up.
    Result Run(const Wad::File& wad, const Wad::Identity& identity, const Origin& origin,
               const std::set<std::string>& groups, nlohmann::json& registry, std::atomic<int>& done, std::atomic<int>& total);

    // Resizes prefabs and UI layout pictures for `result.sizes`, and brings
    // the open level's prefab instances up to date. Main thread, after Run.
    // Appends a line per thing it couldn't do to `problems`.
    void ApplySizeChanges(const Result& result, int& prefabsChanged, int& layoutsChanged, std::vector<std::string>& problems);
}

#endif // TILKY_ENGINE_WADSWAP_HPP
