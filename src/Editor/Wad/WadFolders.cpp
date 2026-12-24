#include "Headers/Editor/Wad/WadFolders.hpp"

#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>

#include <nlohmann/json.hpp>

#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace WadFolders {
    namespace {
        char Upper(const char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }

        // A relative folder made of plain names: nothing that climbs out or
        // that Windows refuses in a file name.
        bool IsSafeFolder(const std::string& folder) {
            if (folder.empty() || folder.front() == '/' || folder.back() == '/') return false;
            std::size_t start = 0;
            while (start <= folder.size()) {
                const std::size_t end = std::min(folder.find('/', start), folder.size());
                const std::string_view part(folder.data() + start, end - start);
                if (part.empty() || part == "." || part == ".." || part.back() == ' ' || part.back() == '.') return false;
                for (const char c : part)
                    if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"\\|?*").find(c) != std::string_view::npos) return false;
                start = end + 1;
            }
            return true;
        }
    }

    fs::path RulesPath() {
        const fs::path project = ProjectManager::GetProjectFolder();
        return project.empty() ? fs::path() : project / "WadFolders.json";
    }

    bool Available() {
        // Shipped only with a template; older launchers leave out the stamp.
        std::error_code ec;
        const fs::path file = RulesPath();
        return !file.empty() && fs::is_regular_file(file, ec);
    }

    bool Matches(const std::string& pattern, const std::string& name) {
        // Iterative glob with one backtrack point for the last '*'.
        std::size_t p = 0, n = 0, starP = std::string::npos, starN = 0;
        while (n < name.size()) {
            if (p < pattern.size() && (pattern[p] == '?' || Upper(pattern[p]) == Upper(name[n]))) {
                ++p;
                ++n;
            }
            else if (p < pattern.size() && pattern[p] == '*') {
                starP = p++;
                starN = n;
            }
            else if (starP != std::string::npos) {
                p = starP + 1;
                n = ++starN;
            }
            else return false;
        }
        while (p < pattern.size() && pattern[p] == '*') ++p;
        return p == pattern.size();
    }

    std::string Rules::Folder(const std::string& kind, const std::string& name, const bool doomNames) const {
        const auto found = kinds.find(kind);
        if (found == kinds.end() || found->second.empty()) return {};
        for (const Rule& rule : found->second)
            for (const std::string& pattern : rule.patterns)
                if (Matches(pattern, name)) return doomNames && !rule.doomFolder.empty() ? rule.doomFolder : rule.folder;
        return other;
    }

    std::optional<Rules> Parse(const std::string& text, std::string& error) {
        const json root = json::parse(text, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            error = "not valid JSON";
            return std::nullopt;
        }

        Rules rules;
        if (root.contains("other")) {
            if (!root["other"].is_string() || !IsSafeFolder(root["other"].get<std::string>())) {
                error = "\"other\" must be a folder name";
                return std::nullopt;
            }
            rules.other = root["other"].get<std::string>();
        }

        if (!root.contains("kinds") || !root["kinds"].is_object()) {
            error = "\"kinds\" is missing";
            return std::nullopt;
        }
        for (auto kind = root["kinds"].begin(); kind != root["kinds"].end(); ++kind) {
            if (!kind.value().is_array()) {
                error = "\"" + kind.key() + "\" must be a list of rules";
                return std::nullopt;
            }
            std::vector<Rules::Rule>& list = rules.kinds[kind.key()];
            for (const json& entry : kind.value()) {
                const std::string where = "a \"" + kind.key() + "\" rule";
                if (!entry.is_object() || !entry.contains("folder") || !entry["folder"].is_string() ||
                    !entry.contains("match") || !entry["match"].is_array()) {
                    error = where + " needs \"match\" (a list) and \"folder\"";
                    return std::nullopt;
                }
                Rules::Rule rule;
                rule.folder = entry["folder"].get<std::string>();
                if (entry.contains("doom")) {
                    if (!entry["doom"].is_string()) {
                        error = where + ": \"doom\" must be a folder";
                        return std::nullopt;
                    }
                    rule.doomFolder = entry["doom"].get<std::string>();
                }
                for (const std::string* folder : {&rule.folder, &rule.doomFolder}) {
                    if (folder == &rule.doomFolder && folder->empty()) continue; // optional
                    if (!IsSafeFolder(*folder)) {
                        error = where + ": \"" + *folder + "\" isn't a plain relative folder";
                        return std::nullopt;
                    }
                }
                for (const json& pattern : entry["match"]) {
                    if (!pattern.is_string()) {
                        error = where + " (" + rule.folder + "): patterns must be text";
                        return std::nullopt;
                    }
                    rule.patterns.push_back(pattern.get<std::string>());
                }
                list.push_back(std::move(rule));
            }
        }
        return rules;
    }

    std::optional<Rules> Load(std::string& error) {
        if (!Available()) return std::nullopt;
        std::ifstream in(RulesPath(), std::ios::binary);
        if (!in) {
            error = "could not read " + RulesPath().filename().string();
            return std::nullopt;
        }
        std::stringstream text;
        text << in.rdbuf();
        std::optional<Rules> rules = Parse(text.str(), error);
        if (!rules) error = RulesPath().filename().string() + ": " + error;
        return rules;
    }
}
