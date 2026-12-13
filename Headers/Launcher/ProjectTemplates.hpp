#ifndef TILKY_ENGINE_PROJECTTEMPLATES_HPP
#define TILKY_ENGINE_PROJECTTEMPLATES_HPP

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// Project templates bundled with every engine version, offered by the
// launcher's Create Project window next to the built-in Blank project.
//
// Each engine version carries the templates made for it in
// <engine>/LauncherAssets/Templates, three files per template sharing one id:
//
//   fps-kit.zip   project.tilky + Assets/ at the ZIP root
//   fps-kit.json  { "name": "Classic FPS Kit", "description": "..." }
//   fps-kit.png   optional thumbnail
//
// The ZIPs are built from the editable folders under Templates/ in the
// repository (see the "Project templates" section of CMakeLists.txt).
// Templates are read from the engine version the new project is pinned to,
// because save formats change between versions.
//
// Templates can also come from the internet (see OnlineTemplates.hpp), so a kit
// can change without a release. DiscoverTemplates() merges both: for the same
// id, an online build that fits the engine version replaces the bundled copy.
namespace ProjectTemplates {
    struct TemplateInfo {
        std::string id;          // file stem, e.g. "fps-kit"
        std::string name;        // shown in the launcher; the id if the .json doesn't say
        std::string description;
        fs::path zipFile;        // for an online template not downloaded yet: where it will be
        fs::path thumbnailFile;  // empty if the template has no .png

        // Online templates only.
        bool online = false;
        bool needsDownload = false;      // zipFile doesn't exist yet
        std::uint64_t downloadSize = 0;  // bytes, 0 if the manifest doesn't say
    };

    // <engine>/LauncherAssets/Templates for an installed engine version. An
    // empty version means the engine copy next to the running launcher, the
    // same fallback OpenProject() uses for unpinned projects.
    fs::path GetTemplatesFolder(const std::string& engineVersion);

    // Every template in GetTemplatesFolder(engineVersion) plus the online ones
    // that fit engineVersion (an online one replaces a bundled one with the same
    // id), sorted by name. A version with no Templates folder (released before
    // templates existed) gets the templates bundled next to the running launcher.
    std::vector<TemplateInfo> DiscoverTemplates(const std::string& engineVersion);

    // Creates <parentFolder>/<projectName> from a template (an empty
    // parentFolder means the default projects folder): extracts
    // the ZIP into a work folder, checks it holds a project.tilky, sets "name"
    // and "engineVersion", drops "lastOpenLevel" and keeps every other field,
    // then moves the project into place. An existing folder is never touched.
    // Blocking and UI-free: the launcher runs it on a worker thread, since a big
    // template takes a while to extract. `progress` (may be empty) gets 0..1 as
    // the zip extracts. An online template must be downloaded first
    // (needsDownload). On failure returns false and sets `error`.
    bool CreateProjectFromTemplate(const TemplateInfo& info, const fs::path& parentFolder,
                                   const std::string& projectName, const std::string& engineVersion, fs::path& outProjectFolder,
                                   std::string& error,
                                   const std::function<void(float fraction)>& progress = {});
}

#endif //TILKY_ENGINE_PROJECTTEMPLATES_HPP
