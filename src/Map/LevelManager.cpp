//
// Created by berke on 5/2/2026.
//

#include "Headers/Map/LevelManager.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;

namespace LevelManager {
    std::vector<Level> loadedLevels;
    int currentLevelIndex = -1;

    namespace {
        Level* currentLevelOverride = nullptr;
    }

    bool HasCurrentLevel() {
        return currentLevelOverride != nullptr ||
               (currentLevelIndex >= 0 && currentLevelIndex < static_cast<int>(loadedLevels.size()));
    }

    Level& CurrentLevel() { return currentLevelOverride != nullptr ? *currentLevelOverride : loadedLevels[currentLevelIndex]; }

    ScopedCurrentLevel::ScopedCurrentLevel(Level& level) : previous(currentLevelOverride) { currentLevelOverride = &level; }
    ScopedCurrentLevel::~ScopedCurrentLevel() { currentLevelOverride = previous; }

    bool IsCurrentLevelScoped() { return currentLevelOverride != nullptr; }

    void ClearLoadedLevels() {
        loadedLevels.clear();
        currentLevelIndex = -1;
    }

    bool LoadLevelFromFile(const fs::path& levelFile, LevelSerialization::LevelExtraData* outExtraData) {
        Level loadedLevel;
        std::string errorMessage;

        if (!LevelSerialization::LoadLevelFromFile(levelFile, loadedLevel, outExtraData, &errorMessage)) {
            std::cerr << errorMessage << "\n";
            return false;
        }

        ClearLoadedLevels();

        loadedLevels.push_back(std::move(loadedLevel));
        currentLevelIndex = 0;

        return true;
    }

    bool LoadLevelByName(const std::string& levelName) {
        std::string errorMessage;
        const fs::path levelPath = LevelSerialization::FindLevelPath(levelName, &errorMessage);

        if (levelPath.empty()) {
            std::cerr << errorMessage << "\n";
            return false;
        }

        return LoadLevelFromFile(levelPath);
    }

    std::vector<OrderedLevel> OrderedLevels() {
        std::vector<OrderedLevel> onDisk;
        for (const fs::path& levelFile : LevelSerialization::ListLevelFiles()) {
            std::string name = levelFile.stem().string();
            if (std::ranges::find(onDisk, name, &OrderedLevel::name) == onDisk.end())
                onDisk.push_back({std::move(name), levelFile});
        }

        if (!ProjectManager::HasLevelOrder()) return onDisk;

        std::vector<OrderedLevel> ordered;
        ordered.reserve(onDisk.size());

        for (const std::string& name : ProjectManager::GetLevelOrder()) {
            const auto found = std::ranges::find(onDisk, name, &OrderedLevel::name);
            if (found != onDisk.end() && std::ranges::find(ordered, name, &OrderedLevel::name) == ordered.end())
                ordered.push_back(*found);
        }

        return ordered;
    }

    std::vector<std::string> OrderedLevelNames() {
        std::vector<std::string> names;
        for (OrderedLevel& level : OrderedLevels()) names.push_back(std::move(level.name));
        return names;
    }

    std::string NextLevelName() {
        const std::vector<std::string> levels = OrderedLevelNames();
        if (levels.empty()) return {};

        // A level that isn't in the list starts from the top.
        const auto current = HasCurrentLevel() ? std::ranges::find(levels, CurrentLevel().name) : levels.end();
        if (current == levels.end() || current + 1 == levels.end()) return levels.front();

        return *(current + 1);
    }

    bool LoadStartLevel(LevelSerialization::LevelExtraData* outExtraData) {
        const std::vector<std::string> levels = OrderedLevelNames();

        if (levels.empty()) {
            std::cerr << "The project's level list has no level in it. Assets folder: "
                      << ProjectManager::GetAssetsPath().string()
                      << "\n";
            return false;
        }

        std::string errorMessage;
        const fs::path levelPath = LevelSerialization::FindLevelPath(levels.front(), &errorMessage);

        if (levelPath.empty()) {
            std::cerr << errorMessage << "\n";
            return false;
        }

        return LoadLevelFromFile(levelPath, outExtraData);
    }

    // The reason its here is for legacy reasons
    // todo TILKY_TODO put this in a place it makes sense
    void TriangulateCurrentLevelSectors() {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (Sector& sector : level.sectors) {
            sector.triangles.clear();

            if (sector.vertices.size() < 3) continue;

            sector.triangles = Geometry::Triangulate(sector.vertices, sector.innerLoops);
        }
    }

    // Calls f(dispatch) for every dispatch in the level: walls, linedefs,
    // sectors, entities and the level's own.
    template <typename F>
    void ForEachDispatch(Level& level, F&& f) {
        for (Wall& wall : level.walls) for (Dispatch& dispatch : wall.dispatches) f(dispatch);
        for (Linedef& linedef : level.linedefs) for (Dispatch& dispatch : linedef.dispatches) f(dispatch);
        for (Sector& sector : level.sectors)
            for (SectorFloor& floor : sector.floors) for (Dispatch& dispatch : floor.dispatches) f(dispatch);
        for (Entity& entity : level.entities) for (Dispatch& dispatch : entity.dispatches) f(dispatch);
        for (Dispatch& dispatch : level.worldSettings.dispatches) f(dispatch);
    }

    void RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (Wall& wall : level.walls) {
            wall.top.texture.ReplaceTexture(oldReference, newReference);
            wall.bottom.texture.ReplaceTexture(oldReference, newReference);
            wall.middle.texture.ReplaceTexture(oldReference, newReference);
        }

        for (ComponentParticleEmitter& emitter : level.particleEmitters.components) {
            for (std::string& texture : emitter.textures) if (texture == oldReference) texture = newReference;
            for (std::string& texture : emitter.stainTextures) if (texture == oldReference) texture = newReference;
        }

        for (Sector& sector : level.sectors)
            for (SectorFloor& floor : sector.floors) {
                floor.floor.texture.ReplaceTexture(oldReference, newReference);
                floor.ceiling.texture.ReplaceTexture(oldReference, newReference);
            }

        for (ComponentSprite& sprite : level.sprites.components)
            for (std::string& fileName : sprite.textureFileNames)
                if (fileName == oldReference) fileName = newReference;

        for (ComponentUISprite& uiSprite : level.ui_sprites.components)
            if (uiSprite.texture == oldReference) uiSprite.texture = newReference;

        for (ComponentUIButton& button : level.ui_buttons.components)
            for (std::string* texture : {&button.normalTexture, &button.hoverTexture, &button.pressedTexture, &button.disabledTexture})
                if (*texture == oldReference) *texture = newReference;

        for (ComponentUIToggle& toggle : level.ui_toggles.components)
            for (UIToggleLooks* looks : {&toggle.off, &toggle.on})
                for (std::string* texture : {&looks->normalTexture, &looks->hoverTexture, &looks->pressedTexture, &looks->disabledTexture})
                    if (*texture == oldReference) *texture = newReference;

        if (level.worldSettings.messageStyle.backgroundTexture == oldReference)
            level.worldSettings.messageStyle.backgroundTexture = newReference;

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* line = std::get_if<PayloadDispatchLineSetTexture>(&dispatch.payload); line && line->texture == oldReference)
                line->texture = newReference;
            if (auto* sector = std::get_if<PayloadDispatchSectorSetTexture>(&dispatch.payload); sector && sector->texture == oldReference)
                sector->texture = newReference;
            if (auto* sprite = std::get_if<PayloadDispatchEntitySetSprite>(&dispatch.payload))
                for (std::string& texture : sprite->textures)
                    if (texture == oldReference) texture = newReference;
        });
    }

    void RenameSoundReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentAudioSource& audioSource : level.audioSources.components)
            if (audioSource.soundFileName == oldReference) audioSource.soundFileName = newReference;

        const auto rename = [&](std::string& sound) { if (sound == oldReference) sound = newReference; };

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* play = std::get_if<PayloadDispatchPlaySound>(&dispatch.payload)) rename(play->sound);

            if (auto* door = std::get_if<PayloadDispatchSectorDoor>(&dispatch.payload)) {
                rename(door->openSound);
                rename(door->closeSound);
                rename(door->lockedSound);
            }

            if (auto* teleport = std::get_if<PayloadDispatchEntityTeleport>(&dispatch.payload)) rename(teleport->sound);
            if (auto* teleport = std::get_if<PayloadDispatchSectorTeleportInside>(&dispatch.payload)) rename(teleport->sound);
            if (auto* teleport = std::get_if<PayloadDispatchLineTeleportEntity>(&dispatch.payload)) rename(teleport->sound);

            if (auto* lift = std::get_if<PayloadDispatchSectorLift>(&dispatch.payload)) {
                rename(lift->startSound);
                rename(lift->stopSound);
                rename(lift->lockedSound);
            }

            // Only an Audio Source's sound field holds a sound (EventFields.hpp).
            if (auto* setField = std::get_if<PayloadDispatchEntitySetField>(&dispatch.payload);
                setField && setField->component == FieldComponent::AUDIO_SOURCE && setField->field == "sound")
                rename(setField->value.text);
        });

        for (std::string& track : level.worldSettings.music.tracks)
            if (track == oldReference) track = newReference;

        for (ComponentUIButton& button : level.ui_buttons.components) {
            rename(button.hoverSound);
            rename(button.clickSound);
        }

        for (ComponentUIToggle& toggle : level.ui_toggles.components) {
            rename(toggle.hoverSound);
            rename(toggle.clickSound);
        }
    }

    void RenameScriptReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentScript& script : level.scripts.components)
            if (script.fileName == oldReference) script.fileName = newReference;

        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts)
                if (script.fileName == oldReference) script.fileName = newReference;

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* call = std::get_if<PayloadDispatchCallLuaFunction>(&dispatch.payload); call && call->script == oldReference)
                call->script = newReference;
        });
    }

    void RenameModelReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentModel& model : level.models.components)
            if (model.fileName == oldReference) model.fileName = newReference;
    }

    void RenameFontReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentUIText& text : level.ui_texts.components)
            if (text.font == oldReference) text.font = newReference;

        if (level.worldSettings.messageStyle.font == oldReference) level.worldSettings.messageStyle.font = newReference;
    }

    void RenamePrefabReference(const std::string& oldReference, const std::string& newReference) {
        if (HasCurrentLevel()) RenamePrefabReference(CurrentLevel(), oldReference, newReference);
    }

    bool RenamePrefabReference(Level& level, const std::string& oldReference, const std::string& newReference) {
        bool renamed = false;
        const auto rename = [&](std::string& reference) {
            if (reference != oldReference) return;
            reference = newReference;
            renamed = true;
        };

        for (Entity& entity : level.entities) rename(entity.prefabLink.prefab);

        // Entity fields holding the prefab.
        const auto renameInScript = [&](ScriptAttachmentData& script) {
            for (auto& [name, value] : script.publicValues)
                if (EntityRefValue* entityRef = std::get_if<EntityRefValue>(&value); entityRef != nullptr)
                    rename(entityRef->prefab);
        };

        for (ComponentScript& script : level.scripts.components) renameInScript(script);

        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts) renameInScript(script);

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* spawn = std::get_if<PayloadDispatchSpawnPrefab>(&dispatch.payload)) rename(spawn->prefab);
            if (auto* emit = std::get_if<PayloadDispatchEmitParticles>(&dispatch.payload)) rename(emit->prefab);
        });

        return renamed;
    }

    void RenameFlipbookReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentFlipbook& flipbook : level.flipbooks.components) {
            if (flipbook.flipbookFileName == oldReference) flipbook.flipbookFileName = newReference;
            for (FlipbookEntry& entry : flipbook.flipbooks)
                if (entry.fileName == oldReference) entry.fileName = newReference;
        }

        for (ComponentMonsterAI& ai : level.monsterAIs.components)
            for (std::string* reference : {&ai.walkFlipbook, &ai.attackFlipbook, &ai.dieFlipbook})
                if (*reference == oldReference) *reference = newReference;

        // Scripts hold flipbooks in FlipbookAsset fields. Only a path ending
        // in .fpk can be one, so a texture field with the same text can't match.
        const auto renameInScript = [&](ScriptAttachmentData& script) {
            for (auto& [name, value] : script.publicValues)
                if (AssetRefValue* asset = std::get_if<AssetRefValue>(&value); asset != nullptr && asset->path == oldReference)
                    asset->path = newReference;
        };

        for (ComponentScript& script : level.scripts.components) renameInScript(script);

        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts) renameInScript(script);
    }

    void RenameModelAnimationReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        for (ComponentModelAnimation& animation : CurrentLevel().modelAnimations.components) {
            if (animation.animationFile == oldReference) animation.animationFile = newReference;
            for (ModelAnimationEntry& entry : animation.clips)
                if (entry.animationFile == oldReference) entry.animationFile = newReference;
        }
    }

    void RenameShaderReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        // Only a path ending in .glsl can be a Shader field's value.
        const auto renameInScript = [&](ScriptAttachmentData& script) {
            for (auto& [name, value] : script.publicValues)
                if (AssetRefValue* asset = std::get_if<AssetRefValue>(&value); asset != nullptr && asset->path == oldReference)
                    asset->path = newReference;
        };

        for (ComponentScript& script : level.scripts.components) renameInScript(script);

        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts) renameInScript(script);
    }
}