#include "Headers/Runtime/RuntimeSession.hpp"
#include "EditorInternal.hpp"

#ifndef TILKY_STANDALONE
#include "Headers/Editor/MapEditor/Comments.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

#include <cstdint>
#include <fstream>
#include <nlohmann/json.hpp>

#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/AutomapSettings.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Engine/FolderWatcher.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Runtime/LevelSystem.hpp"

namespace fs = std::filesystem;

namespace {
    // Stops the editor's 3D view while the level is replaced and starts it
    // again for the new one when it goes out of scope (whichever way the
    // function returns). The exported game has no editor.
    struct RuntimeViewRestart {
#ifndef TILKY_STANDALONE
        RuntimeViewRestart() { MapEditorInternal::StopRuntimeView(); }
        ~RuntimeViewRestart() { MapEditorInternal::StartRuntimeView(); }
#else
        RuntimeViewRestart() = default;
#endif

        RuntimeViewRestart(const RuntimeViewRestart&) = delete;
        RuntimeViewRestart& operator=(const RuntimeViewRestart&) = delete;
    };

    Level& GetOrCreateCurrentLevel() {
        if (!LevelManager::HasCurrentLevel()) {
            LevelManager::loadedLevels.emplace_back();
            LevelManager::currentLevelIndex = 0;
        }

        return LevelManager::CurrentLevel();
    }

    // The auto save running in the background, if any, and the level it saves.
    std::future<bool> autoSaveTask;
    std::string autoSaveLevelName;

    nlohmann::json ProjectSettingsJson() {
        nlohmann::json settings = {
            {"formatVersion", 1},
            {"tagToId", TagRegistry::GetAll()},
            {"nextTagId", TagRegistry::GetNextId()},
            {"eventTags", TagRegistry::GetEventTagIds()}
        };

        GlobalEventVariables::WriteToProjectSettings(settings);
        AssetSets::WriteToProjectSettings(settings);
        DefaultAssets::WriteToProjectSettings(settings);
        AutomapSettings::WriteToProjectSettings(settings);
        PostShaders::WriteToProjectSettings(settings);

        return settings;
    }

    // Touches no editor state, so the auto save thread can call it.
    bool WriteProjectSettings(const fs::path& settingsPath, const nlohmann::json& settings) {
        try {
            std::ofstream file(settingsPath, std::ios::trunc);

            if (!file.is_open()) {
                spdlog::error("Failed to open project settings for writing: {}",settingsPath.string());
                return false;
            }

            file << settings.dump(4);

            if (!file.good()) {
                spdlog::error("Failed while writing project settings: {}",settingsPath.string());
                return false;
            }

            return true;
        }
        catch (const std::exception& error) {
            spdlog::error("Failed to save project settings: {}",error.what());
            return false;
        }
    }

    nlohmann::json SerializeColor(const Vector3& color) {
        return nlohmann::json::array({
            color.x,
            color.y,
            color.z
        });
    }

    nlohmann::json SerializeColor(const Vector4& color) {
        return nlohmann::json::array({
            color.x,
            color.y,
            color.z,
            color.w
        });
    }
}

namespace MapEditorInternal {
    bool LoadProjectSettings()
    {
        const fs::path settingsPath = ProjectManager::GetProjectFolder() / "ProjectSettings.json";

        const bool tagsLoaded = TagRegistry::LoadFromProjectSettings(settingsPath);
        const bool variablesLoaded = GlobalEventVariables::LoadFromProjectSettings(settingsPath);
        // A broken "assetLoading" only costs its defaults; it doesn't stop saving.
        AssetSets::LoadFromProjectSettings(settingsPath);
        DefaultAssets::LoadFromProjectSettings(settingsPath);
        AutomapSettings::LoadFromProjectSettings(settingsPath);
        PostShaders::LoadFromProjectSettings(settingsPath);

        // The Editor Panel's New Sector Properties start with the default
        // sector textures each time the project opens.
        const DefaultAssets::Settings& defaults = DefaultAssets::Current();
        wallTopTexture = defaults.sectorWallTopTexture;
        wallBottomTexture = defaults.sectorWallBottomTexture;
        ceilTexture = defaults.sectorCeilingTexture;
        floorTexture = defaults.sectorFloorTexture;

        // Only onto settings that loaded: saving after a failed load would
        // overwrite the file with an almost empty one.
        if (tagsLoaded && variablesLoaded && TagRegistry::EnsureBuiltInTags()) SaveProjectSettings();

        return tagsLoaded && variablesLoaded;
    }

    bool SaveProjectSettings() {
        return WriteProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json", ProjectSettingsJson());
    }

    static bool LoadUserSettingsFile(const fs::path& settingsPath) {
        try {
            std::ifstream input(settingsPath, std::ios::binary);

            if (!input) spdlog::error("Could not open user settings file {}", settingsPath.string());

            const nlohmann::json settings = nlohmann::json::from_bson(input);

            if (!settings.is_object()) {
                spdlog::error("User settings root is not an object");
                return false;
            }

            const int formatVersion = settings.value("formatVersion", 0);

            if (formatVersion != 1) {
                spdlog::error("Unsupported user settings format version: {}", formatVersion);
                return false;
            }
            // A missing or malformed colour keeps its current value, so a file
            // saved before a setting existed still loads everything else.
            static const nlohmann::json NO_COLORS = nlohmann::json::object();
            const auto colorsIt = settings.find("colors");
            const nlohmann::json &colors = colorsIt != settings.end() && colorsIt->is_object() ? *colorsIt : NO_COLORS;

            auto ReadColor = [&](const char *key, float *out, const std::size_t count) {
                const auto it = colors.find(key);
                if (it == colors.end() || !it->is_array() || it->size() < count) return;

                for (std::size_t i = 0; i < count; ++i)
                    if (!(*it)[i].is_number()) return;

                for (std::size_t i = 0; i < count; ++i) out[i] = (*it)[i].get<float>();
            };

            auto LoadColor3 = [&](const char *key, Vector3 &color) {
                float values[3] = {color.x, color.y, color.z};
                ReadColor(key, values, 3);
                color = {values[0], values[1], values[2]};
            };

            auto LoadColor4 = [&](const char *key, Vector4 &color) {
                float values[4] = {color.x, color.y, color.z, color.w};
                ReadColor(key, values, 4);
                color = {values[0], values[1], values[2], values[3]};
            };

            using namespace MapEditorInternal;
            LoadColor3("normalEntityColor", normalEntityColor);
            LoadColor3("highlightedEntityColor", highlightedEntityColor);
            LoadColor3("spriteEntityColor", spriteEntityColor);
            LoadColor3("disabledEntityColor", disabledEntityColor);
            LoadColor3("normalWallColor", normalWallColor);
            LoadColor3("portalWallColor", portalWallColor);
            LoadColor3("highlightedWallColor", highlightedWallColor);
            LoadColor3("wallTickColor", wallTickColor);
            LoadColor3("portalWallTickColor", portalWallTickColor);
            LoadColor3("linedefColor", linedefColor);
            LoadColor3("linedefEndpointColor", linedefEndpointColor);
            LoadColor3("hoveredSectorColor", hoveredSectorColor);
            LoadColor3("highlightedSectorColor", highlightedSectorColor);
            LoadColor3("snapIndicatorColor", snapIndicatorColor);
            LoadColor3("eventLinkColor", eventLinkColor);
            LoadColor3("validLineColor", kValidLineColor);
            LoadColor3("invalidLineColor", kInvalidLineColor);
            LoadColor3("anchorColor", kAnchorColor);
            LoadColor4("validFillColor", kValidFillColor);
            LoadColor4("invalidFillColor", kInvalidFillColor);
            LoadColor3("normalHandleColor", normalHandleColor);
            LoadColor3("highlightedHandleColor", highlightedHandleColor);
            LoadColor3("handleOutlineColor", handleOutlineColor);
            LoadColor3("gizmoXColor", gizmoXColor);
            LoadColor3("gizmoYColor", gizmoYColor);
            LoadColor3("gizmoZColor", gizmoZColor);
            LoadColor3("colliderOutlineColor", colliderOutlineColor);
            LoadColor3("triggerOutlineColor", triggerOutlineColor);
            LoadColor4("sceneCameraIconColor", sceneCameraIconColor);
            LoadColor3("themeTextColor", themeTextColor);
            LoadColor4("gridColor", gridColor);
            LoadColor3("backgroundColor", backgroundColor);

#ifndef TILKY_STANDALONE
            // Script editor colors as RGBA 0-255; a missing one keeps its default.
            if (const auto scriptIt = settings.find("scriptEditorColors"); scriptIt != settings.end() && scriptIt->is_object()) {
                TextEditor::Palette palette = assetBrowser.GetScriptEditorPalette();

                for (const AssetBrowser::ScriptEditorColorInfo& info : AssetBrowser::ScriptEditorColors()) {
                    const auto it = scriptIt->find(info.saveName);
                    if (it == scriptIt->end() || !it->is_array() || it->size() < 4) continue;
                    if (!std::ranges::all_of(*it, [](const nlohmann::json& value) { return value.is_number(); })) continue;

                    const ImU32 color = IM_COL32(
                        std::clamp((*it)[0].get<int>(), 0, 255),
                        std::clamp((*it)[1].get<int>(), 0, 255),
                        std::clamp((*it)[2].get<int>(), 0, 255),
                        std::clamp((*it)[3].get<int>(), 0, 255));
                    // The old editor saved every color: one still at its old default was never picked.
                    if (AssetBrowser::IsOldDefaultScriptColor(info.saveName, color)) continue;
                    palette[static_cast<std::size_t>(info.index)] = color;
                }

                assetBrowser.SetScriptEditorPalette(palette);
            }

            // The script editor's View menu; a missing option keeps its default.
            if (const auto optionsIt = settings.find("scriptEditorOptions"); optionsIt != settings.end() && optionsIt->is_object()) {
                AssetBrowser::ScriptEditorOptions options = assetBrowser.GetScriptEditorOptions();
                for (const AssetBrowser::ScriptEditorOptionInfo& info : AssetBrowser::ScriptEditorOptionList()) {
                    const auto it = optionsIt->find(info.saveName);
                    if (it != optionsIt->end() && it->is_boolean()) options.*info.member = it->get<bool>();
                }
                assetBrowser.SetScriptEditorOptions(options);
            }

            assetBrowser.SetTileSize(settings.value("assetTileSize", AssetBrowser::DEFAULT_TILE_SIZE));
            assetBrowser.SetSort(AssetBrowser::SortModeFromSaveName(settings.value("assetSort", std::string())),
                                 settings.value("assetSortDescending", false));
#endif

            cameraSpeed = settings.value("cameraSpeed", 1.0f);
            cameraStepSize = settings.value("cameraStepSize", 128.0f);
            runtimeCameraFov = std::clamp(
                settings.value("runtimeCameraFov", DEFAULT_RUNTIME_CAMERA_FOV),
                MIN_RUNTIME_CAMERA_FOV,
                MAX_RUNTIME_CAMERA_FOV
            );
            runtimeBackfaceCulling = settings.value("runtimeBackfaceCulling", true);
            middleScrollGraceMs = std::clamp(
                settings.value("middleScrollGraceMs", DEFAULT_MIDDLE_SCROLL_GRACE_MS),
                MIN_MIDDLE_SCROLL_GRACE_MS,
                MAX_MIDDLE_SCROLL_GRACE_MS
            );
            rememberCameraPosition = settings.value("rememberCameraPosition", true);
            hoverSectorsInEveryMode = settings.value("hoverSectorsInEveryMode", true);
            canvasLayerEntities = settings.value("canvasLayerEntities", true);
            canvasLayerWalls = settings.value("canvasLayerWalls", true);
            canvasLayerLinedefs = settings.value("canvasLayerLinedefs", true);
            canvasLayerSectors = settings.value("canvasLayerSectors", true);
            textureFieldSize = std::clamp(
                settings.value("textureFieldSize", DEFAULT_TEXTURE_FIELD_SIZE),
                MIN_TEXTURE_FIELD_SIZE,
                MAX_TEXTURE_FIELD_SIZE
            );
            // Files from before the compact texture fields hold the old
            // default, 200: those get the new one, a size picked by hand stays.
            if (!settings.contains("foldouts") && textureFieldSize == 200.0f) textureFieldSize = DEFAULT_TEXTURE_FIELD_SIZE;

            hierarchyVisible = settings.value("hierarchyVisible", true);
            editorPanelVisible = settings.value("editorPanelVisible", true);
            worldSettingsVisible = settings.value("worldSettingsVisible", true);
            assetBrowserVisible = settings.value("assetBrowserVisible", true);
            uiPanelVisible = settings.value("uiPanelVisible", true);
            uiPreviewSize = {
                static_cast<float>(std::clamp(settings.value("uiPreviewWidth", 1920), MIN_UI_PREVIEW_SIZE, MAX_UI_PREVIEW_SIZE)),
                static_cast<float>(std::clamp(settings.value("uiPreviewHeight", 1080), MIN_UI_PREVIEW_SIZE, MAX_UI_PREVIEW_SIZE))
            };
            uiGridStep = std::clamp(settings.value("uiGridStep", DEFAULT_UI_GRID_STEP), MIN_UI_GRID_STEP, MAX_UI_GRID_STEP);
            historyVisible = settings.value("historyVisible", false);
            tagExplorerVisible = settings.value("tagExplorerVisible", false);
            Profiler::visible = settings.value("profilerVisible", false);
#ifndef TILKY_STANDALONE
            commentsVisible = settings.value("commentsVisible", false);
            Comments::showIcons = settings.value("showCommentIcons", true);
#endif
            entityMarkerMode = static_cast<EntityMarkerMode>(std::clamp(
                settings.value("entityMarkerMode", static_cast<int>(EntityMarkerMode::Always)),
                0,
                static_cast<int>(EntityMarkerMode::Count) - 1
            ));
            gridStyle = static_cast<GridStyle>(std::clamp(
                settings.value("gridStyle", static_cast<int>(GridStyle::Dots)),
                0,
                static_cast<int>(GridStyle::Count) - 1
            ));

            collapsedComponentTypes.clear();
            if (settings.contains("collapsedComponents") && settings["collapsedComponents"].is_array())
                for (const nlohmann::json &key : settings["collapsedComponents"])
                    if (key.is_string()) collapsedComponentTypes.insert(key.get<std::string>());

            foldoutStates.clear();
            if (settings.contains("foldouts") && settings["foldouts"].is_object())
                for (const auto &[key, open] : settings["foldouts"].items())
                    if (open.is_boolean()) foldoutStates[key] = open.get<bool>();

            autoSaveInSeconds = std::max(0.0, settings.value("autoSaveInSeconds", autoSaveInSeconds));
            filteredAlpha = settings.value("filteredAlpha", 60);
            showColliderOutlines = settings.value("showColliderOutlines", true);
            gridScalesWithZoom = settings.value("gridScalesWithZoom", true);
            colliderOutlineThickness = std::clamp(
                settings.value("colliderOutlineThickness", DEFAULT_COLLIDER_OUTLINE_THICKNESS),
                MIN_COLLIDER_OUTLINE_THICKNESS,
                MAX_COLLIDER_OUTLINE_THICKNESS
            );
            entitySquareSize = std::clamp(
                settings.value("entitySquareSize", DEFAULT_ENTITY_SQUARE_SIZE),
                MIN_ENTITY_SQUARE_SIZE,
                MAX_ENTITY_SQUARE_SIZE
            );
            eventLinkThickness = std::clamp(
                settings.value("eventLinkThickness", DEFAULT_EVENT_LINK_THICKNESS),
                MIN_EVENT_LINK_THICKNESS,
                MAX_EVENT_LINK_THICKNESS
            );
            linedefThickness = std::clamp(
                settings.value("linedefThickness", DEFAULT_LINEDEF_THICKNESS),
                MIN_LINEDEF_THICKNESS,
                MAX_LINEDEF_THICKNESS
            );
            linedefEndpointSize = std::clamp(
                settings.value("linedefEndpointSize", DEFAULT_LINEDEF_ENDPOINT_SIZE),
                MIN_LINEDEF_ENDPOINT_SIZE,
                MAX_LINEDEF_ENDPOINT_SIZE
            );
            wallTickLength = std::clamp(
                settings.value("wallTickLength", DEFAULT_WALL_TICK_LENGTH),
                MIN_WALL_TICK_LENGTH,
                MAX_WALL_TICK_LENGTH
            );
            wallTickThickness = std::clamp(
                settings.value("wallTickThickness", DEFAULT_WALL_TICK_THICKNESS),
                MIN_WALL_TICK_THICKNESS,
                MAX_WALL_TICK_THICKNESS
            );

#ifndef TILKY_STANDALONE
            RuntimeSession::SetVSyncMode(settings.value("vsync", RuntimeSession::GetVSyncMode()));
#endif

            // A binding missing from the file, or a slot that isn't a valid
            // scancode, keeps its current (default) key. 0 is an empty slot.
            if (const auto keysIt = settings.find("keyBindings"); keysIt != settings.end() && keysIt->is_object()) {
                for (int bind = 0; bind < KEYBIND_COUNT; ++bind) {
                    const auto it = keysIt->find(KEY_BIND_INFO[bind].saveName);
                    if (it == keysIt->end() || !it->is_array()) continue;

                    // Older files have two slots, a primary and an alternate
                    // key: they become the last key of set A and of set B.
                    constexpr int OLD_KEYBIND_SLOTS = 2;
                    const bool oldFormat = it->size() == OLD_KEYBIND_SLOTS;
                    const int slotCount = oldFormat ? OLD_KEYBIND_SLOTS : KEYBIND_SLOTS;

                    for (int slot = 0; slot < slotCount && slot < static_cast<int>(it->size()); ++slot) {
                        const nlohmann::json& value = (*it)[slot];
                        if (!value.is_number_integer()) continue;

                        const int code = value.get<int>();
                        const int target = oldFormat ? slot * KEYBIND_SET_KEYS + KEYBIND_SET_KEYS - 1 : slot;
                        if (code >= SDL_SCANCODE_UNKNOWN && code < SDL_SCANCODE_COUNT) keyBindings[bind][target] = static_cast<SDL_Scancode>(code);
                    }
                }

                // Space used to finish shapes too; it's Hold to Pan now. A
                // file from before Hold to Pan existed gives it up there.
                if (!keysIt->contains(KEY_BIND_INFO[KEYBIND_PAN_HOLD].saveName))
                    for (SDL_Scancode& key : keyBindings[KEYBIND_FINISH_SHAPE])
                        if (key == SDL_SCANCODE_SPACE) key = SDL_SCANCODE_UNKNOWN;

                // Ignore Snapping on the UI canvas was both Alts; it's Ctrl
                // (the Map's key) or Alt now. A file from before the rename
                // key existed that still has the old default gets the new one.
                if (!keysIt->contains(KEY_BIND_INFO[KEYBIND_RENAME].saveName)) {
                    constexpr SDL_Scancode oldDefault[KEYBIND_SLOTS] = {
                        SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_LALT,
                        SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_RALT
                    };
                    if (std::ranges::equal(keyBindings[KEYBIND_UI_DISABLE_SNAP], oldDefault))
                        for (int slot = 0; slot < KEYBIND_SLOTS; ++slot)
                            keyBindings[KEYBIND_UI_DISABLE_SNAP][slot] = KeyBindDefault(KEYBIND_UI_DISABLE_SNAP, slot);
                }
            }

            // Same for the combos, six slots each. Older files have four (two
            // keys a set): each set's middle key then keeps its default, the
            // fixed Shift those combos used to have (Ctrl+Shift+P).
            if (const auto combosIt = settings.find("comboBindings"); combosIt != settings.end() && combosIt->is_object()) {
                for (int combo = 0; combo < COMBO_COUNT; ++combo) {
                    const auto it = combosIt->find(COMBO_INFO[combo].saveName);
                    if (it == combosIt->end() || !it->is_array()) continue;

                    constexpr int OLD_COMBO_SLOTS = 4;
                    constexpr int OLD_TO_NEW_SLOT[OLD_COMBO_SLOTS] = {0, 2, 3, 5};
                    const bool oldFormat = it->size() == OLD_COMBO_SLOTS;
                    const int slotCount = oldFormat ? OLD_COMBO_SLOTS : COMBO_SLOTS;

                    for (int slot = 0; slot < slotCount && slot < static_cast<int>(it->size()); ++slot) {
                        const nlohmann::json& value = (*it)[slot];
                        if (!value.is_number_integer()) continue;

                        const int code = value.get<int>();
                        const int target = oldFormat ? OLD_TO_NEW_SLOT[slot] : slot;
                        if (code >= SDL_SCANCODE_UNKNOWN && code < SDL_SCANCODE_COUNT) comboBindings[combo][target] = static_cast<SDL_Scancode>(code);
                    }
                }
            }

            // A missing or non-number step keeps its default.
            if (const auto stepsIt = settings.find("runtimeSteps"); stepsIt != settings.end() && stepsIt->is_object()) {
                for (int step = 0; step < RT_STEP_COUNT; ++step) {
                    const RuntimeStepInfo& info = RUNTIME_STEP_INFO[step];
                    const auto it = stepsIt->find(info.saveName);
                    if (it == stepsIt->end() || !it->is_number()) continue;

                    runtimeSteps[step] = std::clamp(it->get<float>(), info.min, info.max);
                }
            }

            runtimeGravityMode = settings.value("runtimeGravityMode", false);
            runtimeEyeHeight = std::clamp(
                settings.value("runtimeEyeHeight", DEFAULT_RUNTIME_EYE_HEIGHT),
                MIN_RUNTIME_EYE_HEIGHT,
                MAX_RUNTIME_EYE_HEIGHT
            );

#ifndef TILKY_STANDALONE
            // Settings files from before designs existed have none: those
            // users keep Dark. An id no design has gets the default.
            EditorStyle::Apply(settings.value("editorDesign", std::string("dark")));
#endif
        }
        catch (std::exception& e) {
            spdlog::error("Error while loading user settings {}", e.what());
            return false;
        }

        return true;
    }

    bool LoadUserSettings() {
        const fs::path settingsPath = ProjectManager::GetUserSettingsPath();
        if (fs::exists(settingsPath)) return LoadUserSettingsFile(settingsPath);

        // Engine versions used to have a settings file each. The first start
        // with the shared one takes one of those over and leaves it alone.
        for (const fs::path& oldPath : ProjectManager::GetPerVersionUserSettingsPaths()) {
            if (!LoadUserSettingsFile(oldPath)) continue;
            spdlog::info("No shared user settings yet, taking over {}", oldPath.string());
            return true;
        }

        spdlog::error("User settings file doesn't exist: {}. Using defaults.", settingsPath.string());
        return false;
    }

    // Every engine version writes the same file, so what a newer one put there
    // and this one doesn't know is kept. False if the file's format is newer.
    static bool KeepUnknownSettings(const fs::path& settingsPath, nlohmann::json& settings) {
        std::ifstream input(settingsPath, std::ios::binary);
        if (!input) return true;

        const nlohmann::json saved = nlohmann::json::from_bson(input, true, false);
        if (!saved.is_object()) return true; // damaged: nothing to keep

        if (const auto it = saved.find("formatVersion"); it != saved.end() && it->is_number_integer() && it->get<int>() > 1) return false;

        const auto addMissing = [](nlohmann::json& to, const nlohmann::json& from) {
            for (const auto& [key, value] : from.items())
                if (!to.contains(key)) to[key] = value;
        };

        // Only groups that always save all their entries. In the others
        // (foldouts, script editor colors) a missing one means "default".
        for (const char* group : {"colors", "keyBindings", "comboBindings", "runtimeSteps", "scriptEditorOptions"})
            if (const auto it = saved.find(group); it != saved.end() && it->is_object() && settings.contains(group)) addMissing(settings[group], *it);

#ifndef TILKY_STANDALONE
        if (const auto it = saved.find("scriptEditorColors"); it != saved.end() && it->is_object())
            for (const auto& [name, color] : it->items())
                if (std::ranges::none_of(AssetBrowser::ScriptEditorColors(), [&](const AssetBrowser::ScriptEditorColorInfo& info) { return name == info.saveName; }))
                    settings["scriptEditorColors"][name] = color;

        // A design only a newer version has is shown as the default one here.
        if (const auto it = saved.find("editorDesign"); it != saved.end() && it->is_string() &&
            EditorStyle::FindDesign(it->get<std::string>()) == nullptr && EditorStyle::ActiveDesign() == EditorStyle::DEFAULT_DESIGN)
            settings["editorDesign"] = *it;
#endif

        addMissing(settings, saved);
        return true;
    }

    // {"pan_up": [26, 0], ...} - each binding's slots as scancodes, 0 = empty.
    nlohmann::json SerializeKeyBindings() {
        nlohmann::json bindings = nlohmann::json::object();

        for (int bind = 0; bind < KEYBIND_COUNT; ++bind) {
            nlohmann::json slots = nlohmann::json::array();
            for (const SDL_Scancode key : keyBindings[bind]) slots.push_back(static_cast<int>(key));

            bindings[KEY_BIND_INFO[bind].saveName] = std::move(slots);
        }

        return bindings;
    }

    // {"undo": [224, 0, 29, 228, 0, 29], ...} - set A then set B, 0 = empty.
    nlohmann::json SerializeComboBindings() {
        nlohmann::json bindings = nlohmann::json::object();

        for (int combo = 0; combo < COMBO_COUNT; ++combo) {
            nlohmann::json slots = nlohmann::json::array();
            for (const SDL_Scancode key : comboBindings[combo]) slots.push_back(static_cast<int>(key));

            bindings[COMBO_INFO[combo].saveName] = std::move(slots);
        }

        return bindings;
    }

    // {"height": 1.0, ...}
    nlohmann::json SerializeRuntimeSteps() {
        nlohmann::json steps = nlohmann::json::object();

        for (int step = 0; step < RT_STEP_COUNT; ++step) steps[RUNTIME_STEP_INFO[step].saveName] = runtimeSteps[step];

        return steps;
    }

#ifndef TILKY_STANDALONE
    // {"keyword": [86, 156, 214, 255], ...} - RGBA 0-255. Only the colors
    // changed from the default, so a new default shows where none was picked.
    nlohmann::json SerializeScriptEditorColors() {
        nlohmann::json colors = nlohmann::json::object();
        const TextEditor::Palette& palette = assetBrowser.GetScriptEditorPalette();
        const TextEditor::Palette& defaults = AssetBrowser::DefaultScriptEditorPalette();

        for (const AssetBrowser::ScriptEditorColorInfo& info : AssetBrowser::ScriptEditorColors()) {
            const ImU32 color = palette[static_cast<std::size_t>(info.index)];
            if (color == defaults[static_cast<std::size_t>(info.index)]) continue;
            colors[info.saveName] = {
                (color >> IM_COL32_R_SHIFT) & 0xFF,
                (color >> IM_COL32_G_SHIFT) & 0xFF,
                (color >> IM_COL32_B_SHIFT) & 0xFF,
                (color >> IM_COL32_A_SHIFT) & 0xFF
            };
        }

        return colors;
    }

    // {"lineFolding": true, ...}
    nlohmann::json SerializeScriptEditorOptions() {
        nlohmann::json options = nlohmann::json::object();
        const AssetBrowser::ScriptEditorOptions& current = assetBrowser.GetScriptEditorOptions();
        for (const AssetBrowser::ScriptEditorOptionInfo& info : AssetBrowser::ScriptEditorOptionList())
            options[info.saveName] = current.*info.member;
        return options;
    }
#endif

    bool SaveUserSettings() {
        const fs::path settingsPath = ProjectManager::GetUserSettingsPath();

        try {
            nlohmann::json settings = {
                // When changing this, dont forget to change it in Editor.cpp LoadUserSettings() as well
                {"formatVersion", 1},
                {"colors", {
                    {"normalEntityColor",
                     SerializeColor(normalEntityColor)},

                    {"highlightedEntityColor",
                     SerializeColor(highlightedEntityColor)},

                    {"spriteEntityColor",
                     SerializeColor(spriteEntityColor)},

                    {"disabledEntityColor",
                     SerializeColor(disabledEntityColor)},

                    {"normalWallColor",
                     SerializeColor(normalWallColor)},

                    {"portalWallColor",
                        SerializeColor(portalWallColor)
                       },

                    {"highlightedWallColor",
                     SerializeColor(highlightedWallColor)},

                    {"wallTickColor",
                     SerializeColor(wallTickColor)},

                    {"portalWallTickColor",
                     SerializeColor(portalWallTickColor)},

                    {"linedefColor",
                     SerializeColor(linedefColor)},

                    {"linedefEndpointColor",
                     SerializeColor(linedefEndpointColor)},

                    {"hoveredSectorColor",
                     SerializeColor(hoveredSectorColor)},

                    {"highlightedSectorColor",
                     SerializeColor(highlightedSectorColor)},

                    {"snapIndicatorColor",
                     SerializeColor(snapIndicatorColor)},

                    {"eventLinkColor",
                     SerializeColor(eventLinkColor)},

                    {"validLineColor",
                     SerializeColor(kValidLineColor)},

                    {"invalidLineColor",
                     SerializeColor(kInvalidLineColor)},

                    {"anchorColor",
                     SerializeColor(kAnchorColor)},

                    {"validFillColor",
                     SerializeColor(kValidFillColor)},

                    {"invalidFillColor",
                     SerializeColor(kInvalidFillColor)},

                    {"normalHandleColor",
                     SerializeColor(normalHandleColor)},

                    {"highlightedHandleColor",
                     SerializeColor(highlightedHandleColor)},

                    {"handleOutlineColor",
                     SerializeColor(handleOutlineColor)},

                    {"gizmoXColor",
                     SerializeColor(gizmoXColor)},

                    {"gizmoYColor",
                     SerializeColor(gizmoYColor)},

                    {"gizmoZColor",
                     SerializeColor(gizmoZColor)},

                    {"colliderOutlineColor",
                     SerializeColor(colliderOutlineColor)},

                    {"triggerOutlineColor",
                     SerializeColor(triggerOutlineColor)},

                    {"sceneCameraIconColor",
                     SerializeColor(sceneCameraIconColor)},

                    {"themeTextColor",
                     SerializeColor(themeTextColor)},

                    {"gridColor",
                     SerializeColor(gridColor)},

                    {"backgroundColor",
                     SerializeColor(backgroundColor)}
                }},
                   {"cameraSpeed", cameraSpeed},
                {"cameraStepSize", cameraStepSize},
                {"runtimeCameraFov", runtimeCameraFov},
                {"runtimeBackfaceCulling", runtimeBackfaceCulling},
                {"middleScrollGraceMs", middleScrollGraceMs},
                {"rememberCameraPosition", rememberCameraPosition},
                {"hoverSectorsInEveryMode", hoverSectorsInEveryMode},
                {"canvasLayerEntities", canvasLayerEntities},
                {"canvasLayerWalls", canvasLayerWalls},
                {"canvasLayerLinedefs", canvasLayerLinedefs},
                {"canvasLayerSectors", canvasLayerSectors},
                {"textureFieldSize", textureFieldSize},
                {"editorDesign", EditorStyle::ActiveDesign()},
                {"hierarchyVisible", hierarchyVisible},
                {"editorPanelVisible", editorPanelVisible},
                {"worldSettingsVisible", worldSettingsVisible},
                {"assetBrowserVisible", assetBrowserVisible},
                {"uiPanelVisible", uiPanelVisible},
                {"uiPreviewWidth", static_cast<int>(uiPreviewSize.x)},
                {"uiPreviewHeight", static_cast<int>(uiPreviewSize.y)},
                {"uiGridStep", uiGridStep},
                {"historyVisible", historyVisible},
                {"tagExplorerVisible", tagExplorerVisible},
                {"profilerVisible", Profiler::visible},
#ifndef TILKY_STANDALONE
                {"commentsVisible", commentsVisible},
                {"showCommentIcons", Comments::showIcons},
#endif
                {"entityMarkerMode", static_cast<int>(entityMarkerMode)},
                {"gridStyle", static_cast<int>(gridStyle)},
                {"collapsedComponents", collapsedComponentTypes},
                {"foldouts", foldoutStates},
                {"keyBindings", SerializeKeyBindings()},
                {"comboBindings", SerializeComboBindings()},
                {"runtimeSteps", SerializeRuntimeSteps()},
                {"runtimeGravityMode", runtimeGravityMode},
                {"runtimeEyeHeight", runtimeEyeHeight},
                {"autoSaveInSeconds", autoSaveInSeconds},
                {"filteredAlpha", filteredAlpha},
                {"eventLinkThickness", eventLinkThickness},
                {"showColliderOutlines", showColliderOutlines},
                {"gridScalesWithZoom", gridScalesWithZoom},
                {"colliderOutlineThickness", colliderOutlineThickness},
                {"entitySquareSize", entitySquareSize},
                {"linedefThickness", linedefThickness},
                {"linedefEndpointSize", linedefEndpointSize},
                {"wallTickLength", wallTickLength},
                {"wallTickThickness", wallTickThickness}
            };

#ifndef TILKY_STANDALONE
            settings["vsync"] = RuntimeSession::GetVSyncMode();
            settings["scriptEditorColors"] = SerializeScriptEditorColors();
            settings["scriptEditorOptions"] = SerializeScriptEditorOptions();
            settings["assetTileSize"] = assetBrowser.GetTileSize();
            settings["assetSort"] = AssetBrowser::SortModeSaveName(assetBrowser.GetSortMode());
            settings["assetSortDescending"] = assetBrowser.IsSortDescending();
#endif

            if (!KeepUnknownSettings(settingsPath, settings)) {
                spdlog::warn("Not saving user settings: {} was written by a newer engine version", settingsPath.string());
                return false;
            }

            spdlog::info("Saving user settings to: '{}'", settingsPath.string());
            spdlog::info("Absolute settings path: '{}'", fs::absolute(settingsPath).string());

            fs::create_directories(settingsPath.parent_path());

            const std::vector<std::uint8_t> bson = nlohmann::json::to_bson(settings);

            // Written beside it first, so a crash can't leave half a file.
            fs::path tempPath = settingsPath;
            tempPath += ".tmp";
            std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);

            if (!output) {
                spdlog::error("Could not open user settings file for writing: {}", settingsPath.string());
                return false;
            }

            output.write(reinterpret_cast<const char*>(bson.data()), static_cast<std::streamsize>(bson.size()));

            output.close();
            if (!output) {
                spdlog::error("Failed while writing user settings: {}",settingsPath.string());
                return false;
            }
            fs::rename(tempPath, settingsPath);

            spdlog::info("User settings saved successfully: {}",settingsPath.string());

            return true;
        }
        catch (const std::exception& error) {
            spdlog::error(
                "Failed to save user settings: {}",
                error.what()
            );
            return false;
        }
    }

    // Counts level files under Assets being added, removed, renamed or
    // written, so UpdateLevelsIfChanged() can skip the walk while none were.
    // Walking Assets twice here took ~0.7 s on a 2,300-file project, on
    // every return to the editor.
    FolderWatcher levelWatcher({".bson"});
    std::uint64_t listedLevelGeneration = 0;

    void UpdateLevelsIfChanged() {
        if (!ProjectManager::HasProject() || levelWatcher.Generation(ProjectManager::GetAssetsPath()) != listedLevelGeneration)
            UpdateLevels();
    }

    void UpdateLevels() {
        // Read before the walk: a change made during it moves the generation
        // on, so the next UpdateLevelsIfChanged() walks again.
        if (ProjectManager::HasProject()) listedLevelGeneration = levelWatcher.Generation(ProjectManager::GetAssetsPath());

        std::vector<std::string> seen;

        for (const fs::path& levelFile : LevelSerialization::ListLevelFiles()) {
            std::string levelName = levelFile.stem().string();

            if (std::ranges::find(seen, levelName) != seen.end())
                spdlog::error("More than one level is called \"{}\" (one is {}); rename all but one", levelName, levelFile.string());
            else seen.push_back(std::move(levelName));
        }

        Editor::maps = std::move(seen);

        if (!ProjectManager::HasProject()) return;

        // Deleted levels leave the list. A project from before the list gets
        // one with all its levels, so its game keeps working the same.
        const std::vector<std::string> levelOrder = LevelManager::OrderedLevelNames();
        if (!ProjectManager::HasLevelOrder() || levelOrder != ProjectManager::GetLevelOrder())
            ProjectManager::SetLevelOrder(levelOrder);
    }

    bool Save(const std::string& saveTo) {
        Editor::WaitForAutoSave();

        // The level, even while the UI editor has a UI layout as the current one.
        std::optional<LevelManager::ScopedCurrentLevel> openLevel;
        if (LevelManager::HasCurrentLevel() && UILayouts::IdOf(&LevelManager::CurrentLevel()) != 0 &&
            LevelManager::currentLevelIndex >= 0 && LevelManager::currentLevelIndex < static_cast<int>(LevelManager::loadedLevels.size()))
            openLevel.emplace(LevelManager::loadedLevels[LevelManager::currentLevelIndex]);

        Level& level = GetOrCreateCurrentLevel();

        const std::string cleanName = LevelSerialization::CleanLevelName(saveTo);

        if (cleanName.empty()) {
            spdlog::warn("Can not save with an empty name");
            return false;
        }

        level.name = cleanName;

        // Saved override lists must match what the instances hold now.
        Prefab::RefreshAllOverrides(level);
        SectorPreset::RefreshAll(level);

        LevelSerialization::LevelExtraData extraData;

        std::string errorMessage;
        const fs::path path = LevelSerialization::ResolveLevelSavePath(cleanName, &errorMessage);

        if (path.empty() || !LevelSerialization::SaveLevelToFile(path, level, &extraData, &errorMessage)) {
            spdlog::critical("Failed to save level to file {}", errorMessage);
            return false;
        }

        if (!SaveProjectSettings()) {
            spdlog::critical("Failed to save project settings {}", errorMessage);
            return false;
        }

        // UI layouts edited since they were last saved go with it.
        for (const std::uint64_t layoutID : UILayouts::DirtyLayouts()) {
            if (Level* layout = UILayouts::Get(layoutID)) Prefab::RefreshAllOverrides(*layout);

            if (std::string layoutError; !UILayouts::Save(layoutID, &layoutError)) {
                spdlog::critical("Failed to save UI layout: {}", layoutError);
                return false;
            }
        }

        spdlog::info("Level saved successfully {}", path.string());

        UpdateLevels();

        return true;
    }

    // Save(), split in two: what reads or changes editor state runs here, the
    // serializing and writing on a copy of the level, on another thread.
    bool StartAutoSave(const std::string& saveTo) {
        if (autoSaveTask.valid()) return false;

        const std::string cleanName = LevelSerialization::CleanLevelName(saveTo);
        if (cleanName.empty()) return false;

        Level& level = GetOrCreateCurrentLevel();
        level.name = cleanName;
        Prefab::RefreshAllOverrides(level);
        SectorPreset::RefreshAll(level);

        autoSaveLevelName = cleanName;
        autoSaveTask = std::async(std::launch::async, [
            snapshot = level,
            projectSettingsPath = ProjectManager::GetProjectFolder() / "ProjectSettings.json",
            projectSettings = ProjectSettingsJson()
        ]() -> bool {
            try {
                LevelSerialization::LevelExtraData extraData;

                std::string errorMessage;
                const fs::path path = LevelSerialization::ResolveLevelSavePath(snapshot.name, &errorMessage);

                if (path.empty() || !LevelSerialization::SaveLevelToFile(path, snapshot, &extraData, &errorMessage)) {
                    spdlog::critical("Failed to auto save level to file {}", errorMessage);
                    return false;
                }

                if (!WriteProjectSettings(projectSettingsPath, projectSettings)) {
                    spdlog::critical("Failed to save project settings during auto save");
                    return false;
                }

                spdlog::info("Level auto saved {}", path.string());
                return true;
            }
            catch (const std::exception& e) {
                spdlog::critical("Auto save failed: {}", e.what());
                return false;
            }
        });

        return true;
    }

    AutoSaveStatus PollAutoSave() {
        if (!autoSaveTask.valid()) return AutoSaveStatus::Idle;
        if (autoSaveTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return AutoSaveStatus::Running;

        if (!autoSaveTask.get()) return AutoSaveStatus::Failed;

        // A level saved for the first time isn't in the list yet.
        if (std::ranges::find(Editor::maps, autoSaveLevelName) == Editor::maps.end()) UpdateLevels();

        return AutoSaveStatus::Saved;
    }

}

namespace Editor {
    void WaitForAutoSave() {
        if (autoSaveTask.valid()) autoSaveTask.wait();
    }

    bool LoadLevel(const std::string& levelName) {
        using namespace MapEditorInternal;

        WaitForAutoSave();

        const std::string cleanName = LevelSerialization::CleanLevelName(levelName);
        Level loadedLevel;
        LevelSerialization::LevelExtraData extraData;
        std::string errorMessage;

        const fs::path path = LevelSerialization::FindLevelPath(cleanName, &errorMessage);

        if (path.empty() || !LevelSerialization::LoadLevelFromFile(path, loadedLevel, &extraData, &errorMessage)) {
            spdlog::critical("{}", errorMessage);
            return false;
        }

        currentMap = cleanName;

        // Dots are editor-session data scoped to whatever level is on
        // screen = they don't carry over to a different level file, so they get cleared rather than rebuilt.
        dots.clear();
        dotIDToIndex.clear();
        nextDotID = 0;

        sectorBeingCreated.clear();
        pendingSectorParams = PendingSectorParams{};

        editingSector = false;
        selectedSectorID = INVALID_ID;

        ClearUndoHistory();

        const RuntimeViewRestart restartRuntimeView;

        if (LevelManager::loadedLevels.empty()) {
            LevelManager::loadedLevels.push_back(std::move(loadedLevel));
            LevelManager::currentLevelIndex = 0;
        }
        else if (!LevelManager::HasCurrentLevel()) {
            LevelManager::loadedLevels.push_back(std::move(loadedLevel));
            LevelManager::currentLevelIndex =
                static_cast<int>(LevelManager::loadedLevels.size()) - 1;
        }
        else LevelManager::loadedLevels[LevelManager::currentLevelIndex] = std::move(loadedLevel);

        //todo TILKYTODO check if works in actual game
        LevelSystem::RefreshScriptAssets(LevelManager::CurrentLevel());

        spdlog::info("Level loaded successfully {}", path.string());

        // Remembered so the next launch reopens this level.
        if (ProjectManager::GetLastOpenLevelName() != cleanName) ProjectManager::SetLastOpenLevelName(cleanName);

        return true;
    }

    // What LoadLevelFromFile and LoadLevel do after reading the file. The
    // editor state LoadLevel also resets is reset by Editor::Start() on the
    // way back.
    void PrepareLevelForRuntime() {
        if (!LevelManager::HasCurrentLevel()) return;

        Level& level = LevelManager::CurrentLevel();

        MapQueries::RebuildSectorRuntimeLinks(level);
        Prefab::SyncAllInstances(level);
        // Only worked out, not synced: the level already holds the presets'
        // values, and edits made since the last refresh must stay.
        SectorPreset::RefreshAll(level);
        LevelSystem::RefreshScriptAssets(level);
    }

    void LevelFileRenamed(const std::string& oldName, const std::string& newName) {
        if (oldName == newName) return;

        if (currentMap == oldName) {
            currentMap = newName;
            if (LevelManager::HasCurrentLevel()) LevelManager::CurrentLevel().name = newName;
        }

        if (ProjectManager::GetLastOpenLevelName() == oldName) ProjectManager::SetLastOpenLevelName(newName);

        // Keeps its place in the project's order.
        std::vector<std::string> levelOrder = ProjectManager::GetLevelOrder();
        std::ranges::replace(levelOrder, oldName, newName);
        if (levelOrder != ProjectManager::GetLevelOrder()) ProjectManager::SetLevelOrder(levelOrder);

        MapEditorInternal::UpdateLevels();
    }

    // Creates a brand-new, empty level named levelName, saves it to disk, and
    // makes it the current level - the "start from scratch" counterpart to
    // LoadLevel() above. Unlike MapEditorInternal::Save(), which persists
    // whatever level is already current, this always replaces the current level
    // with a fresh one first, so it can't accidentally overwrite an existing
    // level's contents under a new name.
    bool NewLevel(const std::string& levelName) {
        using namespace MapEditorInternal;

        WaitForAutoSave();

        const std::string cleanName = LevelSerialization::CleanLevelName(levelName);

        if (cleanName.empty()) {
            spdlog::warn("Can not create a new level with an empty name");
            return false;
        }

        const RuntimeViewRestart restartRuntimeView;

        LevelManager::loadedLevels.assign(1, Level{});
        LevelManager::currentLevelIndex = 0;

        Level& level = LevelManager::CurrentLevel();
        level.name = cleanName;

        LevelSerialization::LevelExtraData extraData;

        std::string errorMessage;
        const fs::path path = LevelSerialization::ResolveLevelSavePath(cleanName, &errorMessage);

        if (path.empty() || !LevelSerialization::SaveLevelToFile(path, level, &extraData, &errorMessage)) {
            spdlog::critical("{}", errorMessage);
            return false;
        }

        currentMap = cleanName;

        // Same editor-session reset as LoadLevel(): a brand-new level starts with
        // a clean session too, not whatever was left over from the previous one.
        dots.clear();
        dotIDToIndex.clear();
        nextDotID = 0;

        sectorBeingCreated.clear();
        pendingSectorParams = PendingSectorParams{};

        editingSector = false;
        selectedSectorID = INVALID_ID;

        ClearUndoHistory();

        LevelSystem::RefreshScriptAssets(level);

        spdlog::info("New level created and saved successfully {}", path.string());

        UpdateLevels();

        if (ProjectManager::GetLastOpenLevelName() != cleanName) ProjectManager::SetLastOpenLevelName(cleanName);

        return true;
    }
}