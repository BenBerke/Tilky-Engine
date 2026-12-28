//
// Created by berke on 5/2/2026.
//

#ifndef TILKY_ENGINE_LEVELMANAGER_H
#define TILKY_ENGINE_LEVELMANAGER_H

#include <filesystem>
#include <string>
#include <vector>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Level.hpp"

namespace LevelManager {
    extern std::vector<Level> loadedLevels;
    extern int currentLevelIndex;

    Level& CurrentLevel();
    bool HasCurrentLevel();

    // While one exists, CurrentLevel() is `level` instead of the loaded one,
    // so code written against the current level (the entity inspector,
    // Entity::GetComponent...) can work on a level that isn't loaded, such
    // as a prefab being edited. Nests.
    class ScopedCurrentLevel {
    public:
        explicit ScopedCurrentLevel(Level& level);
        ~ScopedCurrentLevel();
        ScopedCurrentLevel(const ScopedCurrentLevel&) = delete;
        ScopedCurrentLevel& operator=(const ScopedCurrentLevel&) = delete;
    private:
        Level* previous;
    };

    // Whether a ScopedCurrentLevel is in force: CurrentLevel() is then not
    // the open level.
    bool IsCurrentLevelScoped();

    void ClearLoadedLevels();

    // `outExtraData` receives what the file stores beside the Level itself,
    // such as the background texture.
    bool LoadLevelFromFile(const std::filesystem::path& levelFile, LevelSerialization::LevelExtraData* outExtraData = nullptr);
    bool LoadLevelByName(const std::string& levelName);
    // The project's level list without levels that no longer exist. Every
    // level, for a project saved before it had a list.
    std::vector<std::string> OrderedLevelNames();
    // The same list with each level's file.
    struct OrderedLevel {
        std::string name;
        std::filesystem::path file;
    };
    std::vector<OrderedLevel> OrderedLevels();
    // The level after the current one in that order, the first level after
    // the last. Empty when the project has no levels.
    std::string NextLevelName();
    // The first level in the project's order.
    bool LoadStartLevel(LevelSerialization::LevelExtraData* outExtraData = nullptr);
    void TriangulateCurrentLevelSectors();

    void RenameTextureReference(const std::string& oldReference, const std::string& newReference);
    // The same in any level, a prefab or a UI layout. Returns how many places named it.
    int ReplaceTextureReference(Level& level, const std::string& oldReference, const std::string& newReference);
    void RenameSoundReference(const std::string& oldReference, const std::string& newReference);
    void RenameScriptReference(const std::string& oldReference, const std::string& newReference);
    // Load Level dispatches.
    void RenameLevelReference(const std::string& oldName, const std::string& newName);
    void RenameModelReference(const std::string& oldReference, const std::string& newReference);
    // Flipbook components and script fields typed FlipbookAsset.
    void RenameFlipbookReference(const std::string& oldReference, const std::string& newReference);
    // Model Animation components' .modelanim files.
    void RenameModelAnimationReference(const std::string& oldReference, const std::string& newReference);
    // Shader fields of the current level's scripts (paths with ".glsl").
    void RenameShaderReference(const std::string& oldReference, const std::string& newReference);
    // UI Text Font fields.
    void RenameFontReference(const std::string& oldReference, const std::string& newReference);
    // Prefab instances' links.
    void RenamePrefabReference(const std::string& oldReference, const std::string& newReference);
    // The same in one level (or prefab). True when it had any.
    bool RenamePrefabReference(Level& level, const std::string& oldReference, const std::string& newReference);
}

#endif // TILKY_ENGINE_LEVELMANAGER_H