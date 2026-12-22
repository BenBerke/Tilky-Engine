//
// Created by berke on 5/3/2026.
//

#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>
#include <SDL3/SDL_log.h>

#include "../../../Headers/Engine/Local/Local.hpp"
#include "Headers/Engine/AssetFS.hpp"

#include <spdlog/spdlog.h>

#include "Headers/Project/ProjectManager.hpp"

using json = nlohmann::json;
namespace fs = std::filesystem;

#ifndef TILKY_CONTENT_ROOT
#define TILKY_CONTENT_ROOT "."
#endif

namespace {
    std::unordered_map<std::string, std::string> strings;
    std::unordered_map<std::string, std::string> englishStrings;

    // Keys already reported as missing for the current language. Get() runs
    // every frame for every label, so logging each miss each time (the log
    // flushes on every line) made non-English languages very slow.
    std::unordered_set<std::string> reportedMissingKeys;

    std::string currentLanguage = "en";
    const std::string missingString = "<missing>";

    fs::path GetContentRootPath() {
        return fs::path(TILKY_CONTENT_ROOT);
    }

    fs::path GetEngineAssetsPath() {
        return GetContentRootPath() / "EngineAssets";
    }

    fs::path BuildLanguagePath(const std::string& languageCode) {
        return ProjectManager::FindAssetPath(fs::path("EngineAssets") / "Local" / (languageCode + ".json"));
    }

    bool LoadLanguageFile(const std::string& languageCode, std::unordered_map<std::string, std::string>& destination) {
        const fs::path path = BuildLanguagePath(languageCode);
        std::string text;

        if (!AssetFS::ReadFile(path, text)) {
            spdlog::critical("Failed to open localisation file: %s", path.string().c_str());
            return false;
        }

        json data;

        try {
            data = json::parse(text);
        }
        catch (const std::exception& e) {
            spdlog::critical("Failed to parse localisation file %s: %s",path.string().c_str(), e.what());
            return false;
        }

        std::unordered_map<std::string, std::string> loadedStrings;

        for (const auto& [key, value] : data.items()) if (value.is_string()) loadedStrings[key] = value.get<std::string>();

        destination = std::move(loadedStrings);
        return true;
    }
}

//todo: Localisation doesn't work in the editor for the first time (It gets fixed after a restart)

// Refer to Local.hpp for comments
namespace Localisation {
    bool LoadLanguage(const std::string& languageCode) {
        spdlog::info("Requested language: {}", languageCode);
        spdlog::info("Current working directory: {}",fs::current_path().string());
        spdlog::info("Engine base path: {}",ProjectManager::GetEngineBasePath().string());

        // Always keep English loaded as the fallback language.
        if (!LoadLanguageFile("en", englishStrings)) {
            spdlog::critical("Failed to load the English fallback language");
            return false;
        }

        if (languageCode == "en") strings = englishStrings;

        else if (!LoadLanguageFile(languageCode, strings)) return false;


        currentLanguage = languageCode;
        reportedMissingKeys.clear();
        return true;
    }

    const std::string& Get(const std::string& key) {
        const auto translatedIt = strings.find(key);

        if (translatedIt != strings.end()) return translatedIt->second;


        const bool firstReport = reportedMissingKeys.insert(key).second;
        const auto englishIt = englishStrings.find(key);

        if (englishIt != englishStrings.end()) {
            if (firstReport) spdlog::error("Localisation key '{}' is missing from language '{}'. Using English.", key,currentLanguage);
            return englishIt->second;
        }

        // Critical because missing localization key means the ImGUI button will not function
        if (firstReport) spdlog::critical("Localisation key '{}' is also missing from English.",key);

        return missingString;
    }

    const std::string* Find(const std::string& key) {
        if (const auto translated = strings.find(key); translated != strings.end()) return &translated->second;
        if (const auto english = englishStrings.find(key); english != englishStrings.end()) return &english->second;
        return nullptr;
    }

    const std::string& CurrentLanguage() {
        return currentLanguage;
    }
}