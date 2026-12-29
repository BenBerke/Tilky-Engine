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

    // Calls f(text) for script fields and Change Component Field values that hold a text
    // or an asset. They can name any asset by its path. Not for scripts,
    // whose names have no extension: those could be any text.
    template <typename F>
    void ForEachFieldText(Level& level, F&& f) {
        const auto visit = [&](ScriptAttachmentData& script) {
            for (auto& [name, value] : script.publicValues)
                ForEachScriptValue(value, [&f](ScriptValue& each) {
                    if (AssetRefValue* asset = std::get_if<AssetRefValue>(&each)) f(asset->path);
                    else if (std::string* text = std::get_if<std::string>(&each)) f(*text);
                });
        };
        for (ComponentScript& script : level.scripts.components) visit(script);
        for (Sector& sector : level.sectors) for (SectorScript& script : sector.scripts) visit(script);
        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* setField = std::get_if<PayloadDispatchEntitySetField>(&dispatch.payload)) f(setField->value.text);
        });
    }

    void RenameInFieldTexts(Level& level, const std::string& oldReference, const std::string& newReference) {
        ForEachFieldText(level, [&](std::string& text) { if (text == oldReference) text = newReference; });
    }

    void RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;
        Level& level = CurrentLevel();
        ReplaceTextureReference(level, oldReference, newReference);
        // The 2D map's own picture keeps showing the file it was given.
        if (level.backgroundImage.texture == oldReference) level.backgroundImage.texture = newReference;
    }

    int ReplaceTextureReference(Level& level, const std::string& oldReference, const std::string& newReference) {
        int replaced = 0;
        const auto replace = [&](std::string& texture) {
            if (texture != oldReference) return;
            texture = newReference;
            ++replaced;
        };
        const auto replaceInSurface = [&](SurfaceTexture& surface) {
            for (TextureFrame& frame : surface.frames) replace(frame.texture);
        };

        for (Wall& wall : level.walls)
            for (SurfaceTexture* surface : {&wall.top.texture, &wall.bottom.texture, &wall.middle.texture}) replaceInSurface(*surface);

        for (ComponentParticleEmitter& emitter : level.particleEmitters.components) {
            for (std::string& texture : emitter.textures) replace(texture);
            for (std::string& texture : emitter.stainTextures) replace(texture);
        }

        for (Sector& sector : level.sectors) {
            for (SectorFloor& floor : sector.floors) {
                replaceInSurface(floor.floor.texture);
                replaceInSurface(floor.ceiling.texture);
            }
        }

        ForEachFieldText(level, replace);

        for (ComponentSprite& sprite : level.sprites.components)
            for (std::string& fileName : sprite.textureFileNames) replace(fileName);

        for (ComponentUISprite& uiSprite : level.ui_sprites.components) replace(uiSprite.texture);

        for (ComponentUIButton& button : level.ui_buttons.components)
            for (std::string* texture : {&button.normalTexture, &button.hoverTexture, &button.pressedTexture, &button.disabledTexture}) replace(*texture);

        for (ComponentUIToggle& toggle : level.ui_toggles.components)
            for (UIToggleLooks* looks : {&toggle.off, &toggle.on})
                for (std::string* texture : {&looks->normalTexture, &looks->hoverTexture, &looks->pressedTexture, &looks->disabledTexture}) replace(*texture);

        if (level.worldSettings.messageStyleOverride) replace(level.worldSettings.messageStyleOverride->backgroundTexture);
        replace(level.sky.texture);
        for (std::string& face : level.sky.cubemapFaces) replace(face);

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* line = std::get_if<PayloadDispatchLineSetTexture>(&dispatch.payload)) replace(line->texture);
            if (auto* sector = std::get_if<PayloadDispatchSectorSetTexture>(&dispatch.payload)) replace(sector->texture);
            if (auto* sprite = std::get_if<PayloadDispatchEntitySetSprite>(&dispatch.payload))
                for (std::string& texture : sprite->textures) replace(texture);
        });
        return replaced;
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
        });

        RenameInFieldTexts(level, oldReference, newReference);

        for (std::string& track : level.worldSettings.music.tracks)
            if (track == oldReference) track = newReference;

        if (level.worldSettings.messageStyleOverride) rename(level.worldSettings.messageStyleOverride->typingSound);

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

    void RenameLevelReference(const std::string& oldName, const std::string& newName) {
        if (!HasCurrentLevel()) return;
        ForEachDispatch(CurrentLevel(), [&](Dispatch& dispatch) {
            if (auto* load = std::get_if<PayloadDispatchLoadLevel>(&dispatch.payload); load && load->levelName == oldName) load->levelName = newName;
        });
    }

    void RenameModelReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentModel& model : level.models.components)
            if (model.fileName == oldReference) model.fileName = newReference;

        for (ComponentCollider& collider : level.colliders.components)
            if (collider.meshFile == oldReference) collider.meshFile = newReference;

        RenameInFieldTexts(level, oldReference, newReference);
    }

    void RenameFontReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        Level& level = CurrentLevel();

        for (ComponentUIText& text : level.ui_texts.components)
            if (text.font == oldReference) text.font = newReference;

        if (std::optional<MessageStyle>& style = level.worldSettings.messageStyleOverride; style && style->font == oldReference)
            style->font = newReference;

        RenameInFieldTexts(level, oldReference, newReference);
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
                ForEachScriptValue(value, [&rename](ScriptValue& each) {
                    if (EntityRefValue* entityRef = std::get_if<EntityRefValue>(&each)) rename(entityRef->prefab);
                });
        };

        for (ComponentScript& script : level.scripts.components) renameInScript(script);

        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts) renameInScript(script);

        ForEachDispatch(level, [&](Dispatch& dispatch) {
            if (auto* spawn = std::get_if<PayloadDispatchSpawnPrefab>(&dispatch.payload)) rename(spawn->prefab);
            if (auto* emit = std::get_if<PayloadDispatchEmitParticles>(&dispatch.payload)) rename(emit->prefab);
        });

        ForEachFieldText(level, rename);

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

        RenameInFieldTexts(level, oldReference, newReference);
    }

    void RenameModelAnimationReference(const std::string& oldReference, const std::string& newReference) {
        if (!HasCurrentLevel()) return;

        RenameInFieldTexts(CurrentLevel(), oldReference, newReference);

        for (ComponentModelAnimation& animation : CurrentLevel().modelAnimations.components) {
            if (animation.animationFile == oldReference) animation.animationFile = newReference;
            for (ModelAnimationEntry& entry : animation.clips)
                if (entry.animationFile == oldReference) entry.animationFile = newReference;
        }
    }

    void RenameShaderReference(const std::string& oldReference, const std::string& newReference) {
        if (HasCurrentLevel()) RenameInFieldTexts(CurrentLevel(), oldReference, newReference);
    }
}
