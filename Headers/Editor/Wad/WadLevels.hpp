#ifndef TILKY_ENGINE_WADLEVELS_HPP
#define TILKY_ENGINE_WADLEVELS_HPP

// Doom maps to Tilky levels, at import time: the WAD import dialog offers it
// in a project made from a template that ships <Project>/WadLevels.json (the
// FPS kit's, written by Tools/FpsKit/wad_levels.py).
//
// Geometry comes straight from the map (linedefs become walls, or linedefs
// when both sides are the same sector, Doom's sectors become Tilky sectors).
// Everything with gameplay meaning goes through the recipe JSON:
//   - "things": Doom thing number -> prefab (or the player start, or skipped)
//   - "sectorTypes": Doom sector type -> sector preset and/or light effect
//   - "lineSpecials": Doom line special -> trigger (W1, SR, ...) + action
//     ("door", "floor", "lift", ...), each action a kind the converter knows
//   - "maps": per map name: music, sky, next and secret-next level, boss deaths
// A special, sector type or thing the recipe has no entry for is skipped and
// listed in the report; the map is still converted.
//
// The levels are ordinary editable levels: nothing here runs while a game
// plays (the WAD importer's rule). Editor-only.

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Wad { class File; }

namespace WadLevels {
    // <Project>/WadLevels.json.
    std::filesystem::path RecipePath();

    // Whether the open project ships WadLevels.json.
    bool Available();

    // The map names in the WAD (E1M1..., MAP01...), in WAD order. UDMF and
    // Hexen maps are listed too; ConvertMap reports them as unsupported.
    std::vector<std::string> MapNames(const Wad::File& wad);

    struct Options {
        // Assets-relative folder the WAD's art was extracted to ("WAD/DOOM"):
        // walls are under <wadFolder>/Walls (Walls/Metal/<NAME>.png when sorted,
        // see WadFolders), flats under <wadFolder>/Flats.
        std::string wadFolder;
        // Assets-relative folder the levels are written to ("Levels/DOOM").
        std::string levelsFolder;
        // Level names are "<prefix> <map>" ("DOOM2 MAP01"), so maps of two
        // WADs never share a name. Empty: just the map name.
        std::string levelPrefix;

        // An add-on WAD (PWAD) loaded over a game WAD (the converter is then
        // given the two as one Wad::File, see File::AddOnTop):
        // - art the add-on doesn't change is in the game WAD's folder,
        //   searched after `wadFolder` ("WAD/DOOM2");
        // - `ownMaps` are the add-on's maps. An exit to a map it doesn't have
        //   leads to the game WAD's level of that map, as in Doom
        //   ("<baseLevelPrefix> MAP03" in `baseLevelsFolder`).
        // Empty for a game WAD of its own.
        std::vector<std::string> fallbackWadFolders;
        std::vector<std::string> ownMaps;
        std::string baseLevelsFolder;
        std::string baseLevelPrefix;
    };

    struct MapResult {
        std::string map;        // "E1M1"
        std::string levelFile;  // Assets-relative, empty when nothing was written
        int sectors = 0, walls = 0, linedefs = 0, entities = 0;
        // Each kind of thing skipped, once with a count: "line special 85 (x3)".
        std::vector<std::string> skipped;
        // Things that went wrong but didn't stop the map.
        std::vector<std::string> warnings;
        std::string error; // the map couldn't be converted at all
    };

    // Converts one map and saves it as <levelsFolder>/<level name>.bson. Works
    // on a level of its own (LevelManager::ScopedCurrentLevel), so the open
    // level is left alone. Main thread: it uses the tag registry and prefabs.
    MapResult ConvertMap(const Wad::File& wad, const nlohmann::json& recipe, const std::string& map, const Options& options);

    // Reads WadLevels.json. Empty (null) with `error` set when it can't.
    nlohmann::json LoadRecipe(const std::filesystem::path& path, std::string& error);

    // The report as text, one map per paragraph.
    std::string Report(const std::vector<MapResult>& results);
}

#endif // TILKY_ENGINE_WADLEVELS_HPP
