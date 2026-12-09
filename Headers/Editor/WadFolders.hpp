#ifndef TILKY_ENGINE_WADFOLDERS_HPP
#define TILKY_ENGINE_WADFOLDERS_HPP

// Which subfolder a WAD import puts each picture and sound in, in a project
// made from a template that ships <Project>/WadFolders.json (the FPS kit's,
// written by Tools/FpsKit/wad_folders.py): WAD/DOOM2/Walls/Metal/METAL1.png
// instead of WAD/DOOM2/Walls/METAL1.png. Other projects get plain folders.
//
// The JSON: {"other": "Other", "kinds": {"wall": [{"match": ["METAL*"],
// "folder": "Metal", "doom": "..."}], "flat": [...], "sprite", "graphic",
// "sound"}}. Rules are tried in order, first match wins; patterns use * and ?
// and ignore case. "doom" (optional) is the folder for id's WADs. A kind with
// no rules stays plain; a name no rule matches goes in "other".
//
// Editor-only, import time.

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace WadFolders {
    // <Project>/WadFolders.json.
    std::filesystem::path RulesPath();

    // Whether the open project was made from a template and ships WadFolders.json.
    bool Available();

    // Whether `name` matches `pattern` (* any run, ? one character, case ignored).
    bool Matches(const std::string& pattern, const std::string& name);

    class Rules {
    public:
        // The subfolder for `name` of `kind` ("wall", "flat", "sprite",
        // "graphic", "sound"): "Metal", "Enemies/Imp"... Empty when the kind
        // has no rules (keep it plain). `doomNames`: the WAD is one of id's.
        [[nodiscard]] std::string Folder(const std::string& kind, const std::string& name, bool doomNames) const;

    private:
        friend std::optional<Rules> Parse(const std::string& text, std::string& error);
        struct Rule {
            std::vector<std::string> patterns;
            std::string folder;
            std::string doomFolder; // empty: same as folder
        };
        std::unordered_map<std::string, std::vector<Rule>> kinds;
        std::string other = "Other";
    };

    // Reads JSON text. Empty with `error` set when it isn't valid. A folder
    // that would leave the kind's folder ("..", absolute, bad characters) is
    // an error too.
    std::optional<Rules> Parse(const std::string& text, std::string& error);

    // The open project's rules; empty when not Available() or with `error`
    // set when the file can't be read.
    std::optional<Rules> Load(std::string& error);
}

#endif // TILKY_ENGINE_WADFOLDERS_HPP
