//
// Created by berke on 5/14/2026.
//

/// Manages everything that happens after opening a project.
/// Starts, updates, and shuts down the editor or game runtime systems.

#include "Headers/Runtime/RuntimeSession.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <memory>
#include <optional>
#include <string>

#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>
#include <tracy/Tracy.hpp>

#ifndef TILKY_STANDALONE
#include <imgui.h>
#endif

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Sound/SoundManager.hpp"
#include "Headers/Engine/BuildVariant.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Runtime/EventSystem.hpp"

#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/LevelTransfer.hpp"
#include "Headers/Runtime/SaveSystem.hpp"
#include "Headers/Runtime/ObjectStateSaves.hpp"
#include "Headers/Runtime/GameSaves.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Runtime/Sound/AudioSystem.hpp"
#include "Headers/Runtime/Sound/MusicPlayer.hpp"

#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/Renderer/RendererFactory.hpp"
#include "Headers/Runtime/Renderer/RendererBackend.hpp"
#include "Headers/Runtime/Gameplay/AutomapSystem.hpp"

#ifndef TILKY_STANDALONE
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"
#include "Headers/Runtime/RuntimeEditor/RuntimeEditor.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#endif

namespace {
#ifdef TILKY_STANDALONE
    constexpr RuntimeSession::RuntimeType activeRuntimeType = RuntimeSession::STANDALONE;
#else
    RuntimeSession::RuntimeType activeRuntimeType = RuntimeSession::EDITOR;
#endif

    std::unique_ptr<IRenderer> renderer;

    // The game's cursor (Cursor.lockState / Cursor.visible) as ApplyGameCursor
    // last put it on the window, so SDL is only called when it changes. Reset
    // whenever something else sets the window's cursor.
    struct AppliedCursor {
        InputManager::CursorLockMode mode;
        bool visible;

        bool operator==(const AppliedCursor&) const = default;
    };

    std::optional<AppliedCursor> appliedCursor;

#ifndef TILKY_STANDALONE
    std::unique_ptr<Level> editorLevelSnapshot;
    // The background is editor state rather than part of Level, so it is
    // snapshotted next to it: Game.LoadLevel changes it during Play.

    bool relativeMouseMode = true;

    float fpsTimer = 0.0f;
    int fpsFrames = 0;
    int fps = 0;

    int vsyncMode = -1; // adaptive, OpenGLInit.cpp's own default
#endif

    // Creates the renderer and its window. The engine does this once at
    // launch, hidden; the standalone game once per run, visible.
    bool CreateRenderer(const std::string& windowName, const bool startHidden) {
        ZoneScopedN("CreateRenderer");

        // The project's choice (Project > Switch Renderer, or what Export
        // Game wrote into the game's project file).
#ifdef __APPLE__
        // The OpenGL renderer needs GL 4.5 and macOS stops at 4.1, so a Mac
        // always draws with Vulkan (MoltenVK) and has nothing to fall back to.
        const RendererBackend wanted = RendererBackend::VULKAN;
        if (RendererBackendFromName(ProjectManager::GetRenderer()) != RendererBackend::VULKAN)
            spdlog::info("macOS has no OpenGL 4.5; using the Vulkan renderer (MoltenVK) for this project");
#else
        const RendererBackend wanted = RendererBackendFromName(ProjectManager::GetRenderer());
#endif
        renderer = RendererFactory::CreateRenderer(wanted);

        if (renderer && !renderer->Initialize(windowName, startHidden)) {
            spdlog::critical("Failed to initialize {} renderer: {}", renderer->GetName(), SDL_GetError());
            // Vulkan undoes what it got to (its window, device...) itself.
            if (wanted != RendererBackend::OPENGL) renderer->Shutdown();
            renderer.reset();
        }

        // Vulkan that can't start (no driver, too old a GPU) falls back to OpenGL.
        if (!renderer && wanted != RendererBackend::OPENGL) {
            spdlog::warn("The Vulkan renderer could not start; falling back to OpenGL");
            renderer = RendererFactory::CreateRenderer(RendererBackend::OPENGL);

            if (renderer && !renderer->Initialize(windowName, startHidden)) {
                spdlog::critical("Failed to initialize {} renderer: {}", renderer->GetName(), SDL_GetError());
                renderer.reset();
            }
        }

        if (!renderer) {
            spdlog::critical("Failed to create renderer");
            return false;
        }

        spdlog::info("Drawing with the {} renderer", renderer->GetName());
        IRenderer::SetCurrent(renderer.get());
        return true;
    }

#ifdef TILKY_STANDALONE
    bool StartRenderer(const std::string& windowName, const bool useEditorCamera) {
        ZoneScopedN("StartRenderer");

        if (!CreateRenderer(windowName, false)) return false;

        renderer->SetDrawMode(IRenderer::DrawMode::SOLID);
        renderer->SetUseEditorCamera(useEditorCamera);

        if (!renderer->CreateMap()) {
            spdlog::critical("Failed to create renderer map");

            renderer->Shutdown();
            IRenderer::SetCurrent(nullptr);
            renderer.reset();

            return false;
        }

        return true;
    }
#else
    // Whether CreateMap() has made the map's GPU buffers; later sessions
    // only refill them.
    bool mapCreated = false;

    // Readies the persistent renderer for this session's level and shows it.
    bool StartRenderer(const bool useEditorCamera) {
        ZoneScopedN("StartRenderer");

        if (!renderer) {
            spdlog::critical("The game window failed to initialize at engine start; check the log above");
            return false;
        }

        renderer->MakeCurrent();

        // Play never starts untextured: the atlas the engine began building
        // in the background is finished first. The editor's 3D view doesn't
        // wait; it shows the textures once they are in.
        if (!useEditorCamera) renderer->FinishBackgroundLoad();

        renderer->SetVSync(vsyncMode);
        renderer->SetUseEditorCamera(useEditorCamera);
        renderer->SetDrawMode(IRenderer::DrawMode::SOLID);

        if (!mapCreated) {
            // The atlas built at engine start is reused if no image changed since.
            renderer->RefreshTexturesFromLevel();

            if (!renderer->CreateMap()) {
                spdlog::critical("Failed to create renderer map");
                return false;
            }

            mapCreated = true;
        }
        else renderer->ReloadMap();

        renderer->SetWindowVisible(true);
        return true;
    }

    // Ends the session without destroying the window, GL context or atlas.
    void StopRenderer() {
        if (!renderer) return;

        renderer->MakeCurrent();
        renderer->EndSession();

        InputManager::SetRelativeMouseMode(renderer->GetWindow(), false);
        SDL_SetWindowMouseGrab(renderer->GetWindow(), false);
        SDL_ShowCursor();
        appliedCursor.reset();
    }
#endif

    // The level's key for its asset set: its file's path in Assets.
    std::string LevelSetKey(const Level& level) {
        const std::filesystem::path path = LevelSerialization::FindLevelPath(level.name);
        return path.empty() ? std::string() : AssetSets::LevelKey(path);
    }

#ifdef TILKY_STANDALONE
    // An exported game's level change: the next level's images and sounds
    // decode on worker threads, while Project Settings' loading screen shows
    // (or the last frame stays) and its progress variable counts to 100.
    void PreloadLevelAssets(const std::string& levelKey) {
        if (!AssetSets::HasPackedSets() || levelKey.empty()) return;

        ZoneScopedN("PreloadLevelAssets");

        std::vector<std::string> images;
        std::vector<std::string> sounds;
        for (const std::string& file : AssetSets::PackedNeeds(levelKey)) {
            if (AssetSets::IsImageFile(file)) images.push_back(file);
            else if (AssetSets::IsSoundFile(file)) sounds.push_back(file);
        }

        renderer->BeginTexturePreload(images);
        SoundManager::BeginLevelPreload(sounds);

        const AssetSets::Settings& settings = AssetSets::Current();

        // The layout on its own: no camera, no scripts, only its UI.
        std::unique_ptr<Level> screen;
        if (settings.loadingScreenLayout != 0) {
            screen = std::make_unique<Level>();
            screen->worldSettings.uiLayouts = {settings.loadingScreenLayout};
            LevelTransfer::AddLayouts(*screen);
            screen->ApplyAllEntityEnabled();
        }

        while (true) {
            const auto [texturesDone, textureCount] = renderer->TexturePreloadProgress();
            const auto [soundsDone, soundCount] = SoundManager::LevelPreloadProgress();
            const size_t total = textureCount + soundCount;
            const bool finished = texturesDone >= textureCount && soundsDone >= soundCount;

            if (settings.loadingProgressVariable != 0)
                GlobalEventVariables::Values()[settings.loadingProgressVariable] =
                    total == 0 ? 100.0f : 100.0f * static_cast<float>(texturesDone + soundsDone) / static_cast<float>(total);

            // Kept in the queue for the frame after: the window stays responsive.
            SDL_PumpEvents();

            if (screen) {
                renderer->BeginFrame();
                renderer->DrawLoadingScreen(*screen);
                renderer->EndFrame();
            }

            if (finished) break;
            if (!screen) SDL_Delay(2);
        }

        renderer->FinishTexturePreload();
        SoundManager::FinishLevelPreload();
    }
#endif

    void PrepareRuntimeLevel(Level& level) {
        MapQueries::RebuildSectorRuntimeLinks(level);

        // The 3D editor view animates the editor's copy; Play starts fresh.
        level.RestartSurfaceAnimations();

        // Before any system starts, so a disabled entity starts out of the game.
        level.ApplyAllEntityEnabled();

        for (ComponentTransform& transform : level.transforms.components)
            transform.UpdateObjectSectorAndFloor(level.sectors);
    }

    bool StartGameSystems(Level& level) {
#ifdef TILKY_STANDALONE
        if (!SoundManager::InitializeOpenAL()) {
            spdlog::critical("Failed to initialize OpenAL");
            return false;
        }
#else
        // The device was opened at engine start and stays open between sessions.
        SoundManager::BeginSession();
#endif

        // Global event variables keep between levels (SwitchRuntimeLevel
        // leaves them alone) but every session starts from the defaults.
        GlobalEventVariables::ResetValues();

        // Same for the clock: slow motion or a pause left over from the last
        // session doesn't carry into this one.
        GameTime::ResetGameClock();

        // Saves are read from disk again, so ones changed between sessions
        // (Clear Saves, a text editor) count.
        SaveSystem::Reset();
        GameSaves::ClearRequests();

        AudioSystem::Start(level);
        LevelSystem::Start(level);
        AudioSystem::ApplyListenerSettings(level);
        MusicPlayer::OnLevelStart(level);

        return true;
    }

    // Game.LoadLevel, after the frame that asked for it. The new level is read
    // from its saved file first, so a level that fails to load leaves the
    // current one running. The Lua state is kept, and with it Global.
    // Persistent entities and the UI layouts both levels use go on into the
    // new level with their scripts still running (see LevelTransfer).
    void SwitchRuntimeLevel(Level& level, const std::string& levelName) {
        ZoneScopedN("SwitchRuntimeLevel");

        Level loadedLevel;
        LevelSerialization::LevelExtraData extraData;
        std::string errorMessage;

        const std::filesystem::path levelPath = LevelSerialization::FindLevelPath(levelName, &errorMessage);

        if (levelPath.empty() || !LevelSerialization::LoadLevelFromFile(levelPath, loadedLevel, &extraData, &errorMessage)) {
            spdlog::error("Game.LoadLevel(\"{}\") failed: {}", levelName, errorMessage);
            return;
        }

        loadedLevel.name = levelName;

        const std::string levelKey = AssetSets::LevelKey(levelPath);
#ifdef TILKY_STANDALONE
        // While the old level is still on screen.
        PreloadLevelAssets(levelKey);
#endif

        const std::vector<ID> carried = LevelTransfer::CarriedEntities(level, loadedLevel.worldSettings.uiLayouts);
        const std::unordered_set<ID> carriedSet(carried.begin(), carried.end());

        LevelSystem::StopLevel(level, carriedSet);

        // Carried entities' sounds keep playing.
        for (ComponentAudioSource& audio : level.audioSources.components)
            if (!carriedSet.contains(audio.ownerID)) AudioSystem::DestroySource(audio);

        // A script's OnDestroy may have asked for another level; the switch
        // already under way wins.
        LevelSystem::TakeRequestedLevel();

        // From here on, handles scripts made in the old level can't reach
        // anything new.
        ++LevelEpoch::current;

        // After the OnDestroy callbacks, which may still change the carried entities.
        const LevelTransfer::Result transfer = LevelTransfer::Merge(level, carried, loadedLevel);

        // A hidden layout that carries on stays hidden.
        for (const std::uint64_t layoutID : level.hiddenUILayouts)
            if (std::ranges::find(loadedLevel.worldSettings.uiLayouts, layoutID) != loadedLevel.worldSettings.uiLayouts.end())
                loadedLevel.hiddenUILayouts.push_back(layoutID);

        level = std::move(loadedLevel);
        level.geometryEpoch = LevelEpoch::current;

        PrepareRuntimeLevel(level);

        // The new level's set: the atlas rebuild in ReloadMap keeps only it
        // (and what the level itself names), and the sounds follow.
        AssetSets::BeginLevel(levelKey, !BuildVariant::IsStandalone());
        renderer->ReloadMap();
        SoundManager::PrepareForLevel(level);

        // Only the new ones: the carried keep theirs.
        AudioSystem::Start(level);
        LevelSystem::ContinueLevel(level, transfer);
        AudioSystem::ApplyListenerSettings(level);
        // The same music list keeps playing through the switch.
        MusicPlayer::OnLevelStart(level);

        // The load time shouldn't show up as one huge frame.
        GameTime::Update();

        spdlog::info("Switched to level {}", levelName);
    }

    // Game.SaveGame, after the frame that asked for it: the frame is done,
    // so what is written is one whole frame of the game.
    void SaveRequestedGame(Level& level) {
        const std::optional<GameSaves::PendingSave> request = GameSaves::TakeRequestedSave();
        if (!request) return;

        ZoneScopedN("SaveGame");
        const nlohmann::json save = GameSaves::Capture(level, request->slot, request->title);
        if (GameSaves::Write(request->slot, save)) spdlog::info("Saved the game to \"{}\"", request->slot);
    }

    // Game.LoadGame, after the frame that asked for it. The save is read
    // first, so one that fails to load leaves the game running. The Lua state
    // stays, but Global and every script get the save's values.
    void LoadRequestedGame(Level& level, const std::string& slot) {
        ZoneScopedN("LoadGame");

        nlohmann::json save;
        std::string errorMessage;
        Level loadedLevel;
        if (!GameSaves::Read(slot, save, &errorMessage) ||
            !LevelSerialization::LevelFromJson(save["level"], loadedLevel, &errorMessage)) {
            spdlog::error("Game.LoadGame(\"{}\") failed: {}", slot, errorMessage);
            return;
        }
        // Reading a level numbers new entities from its highest ID, but IDs of
        // entities destroyed before the save must stay unused: a script may still
        // hold a handle to one, and it has to stay gone rather than come back
        // as whatever is spawned next.
        if (const auto saved = save["level"].find("nextEntityID"); saved != save["level"].end() && saved->is_number_integer())
            loadedLevel.nextEntityID = std::max(loadedLevel.nextEntityID, saved->get<ID>());

        // The asset set is the saved level's file's; a level since deleted
        // still loads, with the project's assets.
        std::string levelKey;
        if (const std::filesystem::path levelPath = LevelSerialization::FindLevelPath(loadedLevel.name, nullptr); !levelPath.empty())
            levelKey = AssetSets::LevelKey(levelPath);

#ifdef TILKY_STANDALONE
        if (!levelKey.empty()) PreloadLevelAssets(levelKey);
#endif

        // Nothing carries over: the save has every entity it needs.
        LevelSystem::StopLevel(level, {});
        for (ComponentAudioSource& audio : level.audioSources.components) AudioSystem::DestroySource(audio);

        // Whatever the old level's OnDestroy asked for, the load wins.
        LevelSystem::TakeRequestedLevel();
        GameSaves::ClearRequests();

        ++LevelEpoch::current;

        level = std::move(loadedLevel);
        level.geometryEpoch = LevelEpoch::current;

        PrepareRuntimeLevel(level);
        UILayouts::SortUIDrawOrder(level);

        // The clock and the project's variables as they were.
        GlobalEventVariables::ResetValues();
        if (const auto it = save.find("globalVariables"); it != save.end() && it->is_object())
            for (const auto& [id, value] : it->items())
                if (value.is_number()) GlobalEventVariables::Values()[static_cast<EventVariableID>(std::stoull(id))] = value.get<float>();

        if (const auto it = save.find("time"); it != save.end() && it->is_object()) {
            GameTime::time = it->value("time", GameTime::time);
            GameTime::unscaledTime = it->value("unscaledTime", GameTime::unscaledTime);
            GameTime::frameCount = it->value("frameCount", GameTime::frameCount);
            GameTime::timeScale = it->value("timeScale", 1.0f);
        }

        AssetSets::BeginLevel(levelKey, !BuildVariant::IsStandalone());
        renderer->ReloadMap();
        SoundManager::PrepareForLevel(level);

        AudioSystem::Start(level);
        LevelSystem::StartFromSave(level, save.value("levelRuntime", nlohmann::json::object()),
                                   save.value("systems", nlohmann::json::object()));
        AudioSystem::ApplyListenerSettings(level);
        MusicPlayer::OnLevelStart(level);

        GameTime::Update();

        spdlog::info("Loaded the saved game \"{}\" (level {})", slot, level.name);
    }

    void ShutdownGameSystems(Level& level) {
        if (renderer) AutomapSystem::Stop(*renderer);
        LevelSystem::Shutdown(level);
        ObjectStateSaves::Sync(level);
        ObjectStateSaves::Stop();
        SaveSystem::Flush();
        SaveSystem::Reset();
        GameSaves::ClearRequests();
        // Stopping always leaves time running normally again.
        GameTime::ResetGameClock();
        InputManager::ResetCursor();
        MusicPlayer::Shutdown();
        AudioSystem::Shutdown(level);
        AssetSets::EndSession();
#ifdef TILKY_STANDALONE
        SoundManager::DestroyOpenAL();
#else
        SoundManager::EndSession();
#endif
    }

    void ShutdownRenderer() {
        if (!renderer) return;

        renderer->Shutdown();
        IRenderer::SetCurrent(nullptr);
        renderer.reset();
    }

    void FinishStartup() {
        InputManager::SetRelativeMouseMode(renderer->GetWindow(), true);

        SDL_HideCursor();
        appliedCursor.reset();

        spdlog::info("Runtime started using {} renderer", renderer->GetName());
    }

    // Where each shown message's box is drawn (its top), easing toward its
    // place in the stack so the others slide when one goes. By Message::id.
    std::unordered_map<uint64_t, float> messageBoxTops;

    // `text` split into the lines it's drawn as: at its '\n's, and between
    // words wherever a line would get wider than `wrapWidth` (0 = never).
    std::vector<std::string> WrapMessageLines(const std::string& text, const std::string& font, const float pixelSize,
                                              const float wrapWidth) {
        std::vector<std::string> lines;

        size_t start = 0;
        while (true) {
            const size_t end = text.find('\n', start);
            const std::string paragraph = text.substr(start, end == std::string::npos ? std::string::npos : end - start);

            if (wrapWidth <= 0.0f) lines.push_back(paragraph);
            else {
                std::string line;
                size_t wordStart = 0;
                while (wordStart <= paragraph.size()) {
                    const size_t wordEnd = std::min(paragraph.find(' ', wordStart), paragraph.size());
                    const std::string word = paragraph.substr(wordStart, wordEnd - wordStart);
                    wordStart = wordEnd + 1;

                    // A single word wider than the wrap width keeps a line to itself.
                    const std::string longer = line.empty() ? word : line + " " + word;
                    if (line.empty() || renderer->MeasureTextLine(font, pixelSize, longer) <= wrapWidth) line = longer;
                    else {
                        lines.push_back(line);
                        line = word;
                    }
                }
                lines.push_back(line);
            }

            if (end == std::string::npos) break;
            start = end + 1;
        }

        return lines;
    }

    // The Show Message dispatches' text, styled by the level's MessageStyle.
    void RenderEventMessages(const Level& level) {
        const std::vector<EventSystem::Message> messages = EventSystem::CurrentMessages();
        if (messages.empty() || renderer->screenHeight <= 0) {
            messageBoxTops.clear();
            return;
        }

        const MessageStyle& style = level.worldSettings.messageStyle;

        // Style sizes are pixels at the UI Reference Height, like UI Text.
        const float scale = static_cast<float>(renderer->screenHeight) / std::max(1.0f, ProjectManager::GetUIReferenceHeight());
        const float pixelSize = style.fontSize * scale;
        if (pixelSize <= 0.0f) return;

        const IRenderer::FontMetrics metrics = renderer->GetFontMetrics(style.font, pixelSize);
        const Vector2 padding = style.background ? style.padding * scale : Vector2{0.0f, 0.0f};

        struct Laid {
            const EventSystem::Message* message;
            std::vector<std::string> lines;
            std::vector<float> lineWidths;
            float textWidth = 0.0f;
            Vector2 boxSize;
        };

        // Newest first: the newest is at the top of the stack.
        std::vector<Laid> laid;
        float stackHeight = 0.0f;
        for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
            Laid entry{&*it, WrapMessageLines(it->text, style.font, pixelSize, style.wrapWidth * scale)};
            for (const std::string& line : entry.lines) {
                entry.lineWidths.push_back(renderer->MeasureTextLine(style.font, pixelSize, line));
                entry.textWidth = std::max(entry.textWidth, entry.lineWidths.back());
            }
            entry.boxSize = {
                entry.textWidth + padding.x * 2.0f,
                static_cast<float>(entry.lines.size()) * metrics.lineHeight + padding.y * 2.0f
            };

            if (!laid.empty()) stackHeight += style.spacing * scale;
            stackHeight += entry.boxSize.y;
            laid.push_back(std::move(entry));
        }

        const int anchor = static_cast<int>(style.anchor);
        const int column = anchor % 3; // left, centre, right
        const int row = anchor / 3;    // top, middle, bottom

        const float screenWidth = static_cast<float>(renderer->screenWidth);
        const float screenHeight = static_cast<float>(renderer->screenHeight);
        const Vector2 anchorPoint = Vector2{screenWidth * 0.5f * column, screenHeight * 0.5f * row} + style.offset * scale;
        const float stackTop = anchorPoint.y - stackHeight * 0.5f * row;

        // Exponential ease: about 95% of the way in a quarter second.
        const float ease = 1.0f - std::exp(-12.0f * GameTime::unscaledDeltaTime);

        std::unordered_map<uint64_t, float> boxTops;
        float targetTop = stackTop;

        for (const Laid& entry : laid) {
            const EventSystem::Message& message = *entry.message;

            float top = targetTop;
            if (const auto previous = messageBoxTops.find(message.id); previous != messageBoxTops.end())
                top = previous->second + (targetTop - previous->second) * ease;
            boxTops[message.id] = top;
            targetTop += entry.boxSize.y + style.spacing * scale;

            const float left = anchorPoint.x - entry.boxSize.x * 0.5f * column;
            const float alpha = message.alpha;

            if (style.background) {
                const Vector4& color = style.backgroundColor;
                renderer->DrawScreenRectangle({left, top}, entry.boxSize, {color.x, color.y, color.z, color.w * alpha},
                                              style.backgroundTexture);
            }

            const Vector4 textColor = {message.color.x / 255.0f, message.color.y / 255.0f, message.color.z / 255.0f, alpha};
            const Vector4 shadowColor = {style.shadowColor.x, style.shadowColor.y, style.shadowColor.z, style.shadowColor.w * alpha};
            const Vector4 outlineColor = {style.outlineColor.x, style.outlineColor.y, style.outlineColor.z, style.outlineColor.w * alpha};
            const float outline = style.outlineThickness * scale;

            for (size_t i = 0; i < entry.lines.size(); ++i) {
                const float slack = entry.textWidth - entry.lineWidths[i];
                const float alignShift = style.align == MessageTextAlign::LEFT ? 0.0f
                                       : style.align == MessageTextAlign::CENTER ? slack * 0.5f
                                       : slack;
                const Vector2 baseline = {
                    left + padding.x + alignShift,
                    top + padding.y + metrics.ascender + metrics.lineHeight * static_cast<float>(i)
                };
                const std::string& line = entry.lines[i];

                if (style.shadow)
                    renderer->DrawTextLine(style.font, pixelSize, line, baseline + style.shadowOffset * scale, shadowColor);

                // The text drawn around a circle of the thickness, with
                // enough copies that thick outlines stay round.
                if (style.outline && outline > 0.0f) {
                    const int copies = std::clamp(static_cast<int>(std::ceil(outline * 3.0f)), 8, 32);
                    for (int k = 0; k < copies; ++k) {
                        const float angle = 6.2831853f * static_cast<float>(k) / static_cast<float>(copies);
                        renderer->DrawTextLine(style.font, pixelSize, line,
                                               baseline + Vector2{std::cos(angle), std::sin(angle)} * outline, outlineColor);
                    }
                }

                renderer->DrawTextLine(style.font, pixelSize, line, baseline, textColor);
            }
        }

        messageBoxTops = std::move(boxTops);
    }

    // Puts the game's cursor on the window. Only while the game has the
    // mouse: in the editor's Play mode, Tab takes it back for the editor.
    void ApplyGameCursor() {
        const AppliedCursor wanted{InputManager::GetCursorLockMode(), InputManager::IsCursorVisible()};
        if (appliedCursor == wanted) return;
        appliedCursor = wanted;

        SDL_Window* window = renderer->GetWindow();
        const bool locked = wanted.mode == InputManager::CursorLockMode::Locked;

        InputManager::SetRelativeMouseMode(window, locked);
        SDL_SetWindowMouseGrab(window, wanted.mode == InputManager::CursorLockMode::Confined);

        if (locked || !wanted.visible) SDL_HideCursor();
        else SDL_ShowCursor();
    }

#ifdef TILKY_STANDALONE

    bool StartStandalone(Level& level, const std::string& windowName) {
        LevelTransfer::AddLayouts(level);
        PrepareRuntimeLevel(level);

        // Before the atlas and the sounds: they keep only the level's set.
        AssetSets::BeginLevel(LevelSetKey(level), false);

        if (!StartRenderer(windowName, false)) return false;

        if (!StartGameSystems(level)) {
            ShutdownRenderer();
            return false;
        }

        FinishStartup();
        return true;
    }

    void UpdateStandalone(Level& level) {
        {
            ZoneScopedN("Level");
            LevelSystem::Update(level);
        }

        ApplyGameCursor();

        AutomapSystem::Update(level, *renderer, true);

        {
            ZoneScopedN("Renderer");

            renderer->BeginFrame();

            // TODO: Add a proper debug-view setting.
            constexpr bool RENDER_DEBUG = false;
            constexpr bool RENDER_UI = true;
            renderer->Update(RENDER_DEBUG, RENDER_UI);
            RenderEventMessages(level);

            renderer->EndFrame();
        }

        {
            ZoneScopedN("Audio");
            AudioSystem::Update(level);
            MusicPlayer::Update(GameTime::unscaledDeltaTime);
        }
    }

    void ShutdownStandalone(Level& level) {
        ShutdownGameSystems(level);
    }

#else

    // ImGui's SDL backend shows the OS cursor every frame unless told not to,
    // which would undo a hidden, unlocked game cursor (a locked one stays
    // hidden anyway). So while the game has the mouse in Play, the cursor is
    // the game's alone.
    void SetImGuiControlsCursor(const bool controls) {
        ImGuiIO& io = ImGui::GetIO();
        if (controls) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    }

    // Whether the game (or the runtime editor's fly camera) has the mouse.
    // In Play, the game's own cursor then goes on top - see ApplyGameCursor.
    void SetRelativeMouseMode(const bool enabled) {
        relativeMouseMode = enabled;

        InputManager::SetRelativeMouseMode(renderer->GetWindow(), enabled);
        SDL_SetWindowMouseGrab(renderer->GetWindow(), false);

        if (enabled) SDL_HideCursor();
        else SDL_ShowCursor();

        appliedCursor.reset();
    }

    // Play hands the mouse back with Shift+F2, so the game keeps Tab (the
    // automap's Doom key); the runtime editor's view still lets go on Tab.
    void UpdateMouseCapture(const bool mouseBlockedByImGui, const bool ignoreImGuiMouseBlocking, const bool playReleaseKey) {
        const bool releasePressed = playReleaseKey
            ? (InputManager::GetKey(SDL_SCANCODE_LSHIFT) || InputManager::GetKey(SDL_SCANCODE_RSHIFT)) && InputManager::GetKeyDown(SDL_SCANCODE_F2)
            : InputManager::GetKeyDown(SDL_SCANCODE_TAB);

        if (releasePressed && relativeMouseMode) [[unlikely]] {
            SetRelativeMouseMode(false);
        }

        const bool mouseClickAllowed = ignoreImGuiMouseBlocking || !mouseBlockedByImGui;

        if (InputManager::GetMouseButtonDown(InputManager::MouseButton::LEFT) &&
            !relativeMouseMode &&
            mouseClickAllowed) [[unlikely]] {
            SetRelativeMouseMode(true);
        }
    }

    void UpdateFpsCounter() {
        fpsTimer += GameTime::unscaledDeltaTime;
        ++fpsFrames;

        if (fpsTimer < 1.3f) return;

        // Average over the whole window, so the number is right after one refresh.
        fps = static_cast<int>(static_cast<float>(fpsFrames) / fpsTimer + 0.5f);
        fpsTimer = 0.0f;
        fpsFrames = 0;
    }

    void RenderDebugText() {
        renderer->RenderTextRaw(
            "FPS: " + std::to_string(fps),
            {0.0f, 20.0f},
            {0.5f, 0.5f},
            Vector3{255.0f, 0.0f, 255.0f}
        );
    }

    bool StartEditor(Level& level) {
        relativeMouseMode = true;
        editorLevelSnapshot.reset();

        MapQueries::RebuildSectorRuntimeLinks(level);

        for (ComponentTransform& transform : level.transforms.components)
            transform.UpdateObjectSectorAndFloor(level.sectors);

        if (!StartRenderer(true)) return false;

        RuntimeEditor::Start(level, *renderer);

        FinishStartup();

        // The 3D view is a panel of the 2D editor, which keeps the mouse: it
        // is only locked while looking around or dragging a texture
        // (RuntimeEditor's SetCursorLocked).
        InputManager::SetRelativeMouseMode(renderer->GetWindow(), false);
        SDL_ShowCursor();
        return true;
    }

    bool StartPlay(Level& level) {
        relativeMouseMode = true;

        editorLevelSnapshot = std::make_unique<Level>(level);

        spdlog::info("Runtime level snapshot created");

        // On the copy that runs: the snapshot keeps the editor's level as it was.
        LevelTransfer::AddLayouts(level);
        PrepareRuntimeLevel(level);

        // The level's set, as an export would keep it; uses outside it load
        // on demand and are reported.
        AssetSets::BeginLevel(LevelSetKey(level), true);

        // What Save & Play decoded in the background (MapEditorUI's PlayPreload).
        if (renderer) renderer->FinishTexturePreload();
        SoundManager::FinishLevelPreload();

        if (!StartRenderer(false)) {
            editorLevelSnapshot.reset();
            return false;
        }

        if (!StartGameSystems(level)) {
            editorLevelSnapshot.reset();
            StopRenderer();
            renderer->SetWindowVisible(false);
            return false;
        }

        FinishStartup();

        Profiler::Reset();
        GameTime::Update();

        return true;
    }

    // The runtime editor runs inside the 2D editor's frame and ImGui
    // context (Editor::Update): RenderEditorView before its ImGui frame,
    // DrawEditorUI inside it, FinishEditorFrame after it was drawn.

    // Whether the Scene panel lacked the mouse as of the last ImGui frame,
    // read before this frame's: what the runtime editor's input acts on.
    bool editorMouseBlocked = true;

    // A runtime editor session is running (Start(EDITOR) until Shutdown()).
    bool editorSessionRunning = false;

    void RenderEditorViewOf(Level& level) {
        // The editor camera dims disabled entities' sprites, which reads
        // ownerEnabled, and the inspector checkbox writes enabled directly.
        level.SyncEntityEnabledStates();

        // The 3D view is an ImGui panel (Scene), so ImGui always wants the
        // mouse over it; whether the view itself has the mouse is asked there.
        editorMouseBlocked = !RuntimeEditor::SceneMouseFree();
        UpdateMouseCapture(editorMouseBlocked, false, false);
        SetImGuiControlsCursor(true);

        // Texture animations play in the 3D editor view too (game time is
        // stopped here, so real time drives them).
        level.UpdateSurfaceAnimations(GameTime::unscaledDeltaTime);
        ParticleSystem::UpdatePreview(level, GameTime::unscaledDeltaTime);

        ZoneScopedN("Renderer");

        // Into the Scene panel's texture, at the size it was last drawn
        // (the window's before the first frame); ImGui shows it after.
        int sceneWidth = 0;
        int sceneHeight = 0;
        RuntimeEditor::ScenePixelSize(sceneWidth, sceneHeight);
        renderer->BeginPanelTarget(IRenderer::PanelTarget::Scene, sceneWidth, sceneHeight);

        renderer->BeginFrame();

        // TODO: Add a proper debug-view setting.
        constexpr bool RENDER_DEBUG = true;
        constexpr bool RENDER_UI = false;
        renderer->Update(RENDER_DEBUG, RENDER_UI);

        renderer->EndPanelTarget();
    }

    void DrawEditorPanels(Level& level) {
        // The runtime editor writes sector values from its inspector, the
        // scroll wheel, UV nudges and texture drops. Diffing around it
        // passes any of those on to child sectors without hooking each one.
        const auto parentsBeforeDraw = level.SnapshotParentSectorValues();
        RuntimeEditor::Draw(level);
        level.PropagateSnapshottedSectorChanges(parentsBeforeDraw);
    }

    void FinishEditorFrameOf(Level& level, const bool keyboardElsewhere) {
        // No FPS text here: the runtime editor's toolbar has a
        // Statistics menu for it. The editor swaps the window after this.
        EditorFunctions::RenderConsole(renderer.get());

        const auto parentsBeforeUpdate = level.SnapshotParentSectorValues();

        RuntimeEditor::Update(
            level,
            *renderer,
            relativeMouseMode,
            editorMouseBlocked,
            // Only a text field being typed into blocks the shortcuts.
            // WantCaptureKeyboard is true whenever any ImGui window has focus
            // (keyboard nav is on), and the panels that reappear after a
            // middle-mouse look take focus - locking the 1/2 tool keys.
            // The keys go to one of the editor's two panels at a time.
            ImGui::GetIO().WantTextInput || keyboardElsewhere,
            renderer->screenWidth,
            renderer->screenHeight
        );

        level.PropagateSnapshottedSectorChanges(parentsBeforeUpdate);

        EditorFunctions::UpdateConsole(GameTime::unscaledDeltaTime);
        EditorFunctions::ClearConsole();
    }

    void UpdatePlay(Level& level) {
        const ImGuiIO& io = ImGui::GetIO();

        // With the mouse let go, a click on the profiler is the profiler's.
        UpdateMouseCapture(io.WantCaptureMouse, !Profiler::visible, true);
        SetImGuiControlsCursor(!relativeMouseMode);

        // Not while paused: the profiler holds the last times to be read.
        if (relativeMouseMode) Profiler::BeginFrame();

        if (relativeMouseMode) {
            ZoneScopedN("Level");
            LevelSystem::Update(level);

            // A script unlocking the cursor doesn't hand the mouse back to
            // the editor: the game keeps running, as in the exported game.
            ApplyGameCursor();
        }

        {
            // Its key only while the game has the mouse; the map stays up while paused.
            ProfileZone("automap");
            AutomapSystem::Update(level, *renderer, relativeMouseMode);
        }

        {
            ZoneScopedN("Renderer");
            // What the zones inside, one per kind of thing drawn, leave over.
            ProfileZone("render_setup");

            renderer->BeginFrame();

            // TODO: Add a proper debug-view setting.
            constexpr bool RENDER_DEBUG = false;
            constexpr bool RENDER_UI = true;
            renderer->Update(RENDER_DEBUG, RENDER_UI);

            {
                ProfileZone("profiler");
                renderer->BeginImGuiFrame();
                // Only shown while the game has the mouse and the keys.
                Profiler::DrawMenu(relativeMouseMode ? ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing : 0);
                renderer->EndImGuiFrame();
            }

            {
                ProfileZone("messages");
                RenderEventMessages(level);
                RenderDebugText();
                EditorFunctions::RenderConsole(renderer.get());
            }

            renderer->EndFrame();
        }

        EditorFunctions::UpdateConsole(GameTime::unscaledDeltaTime);

        {
            ZoneScopedN("Audio");
            ProfileZone("audio");
            AudioSystem::Update(level);
            MusicPlayer::Update(GameTime::unscaledDeltaTime);
        }

        Profiler::EndFrame();

        UpdateFpsCounter();
    }

    void ShutdownEditor(Level& level) {
        ParticleSystem::Stop();
        RuntimeEditor::Shutdown(level);
    }

    void ShutdownPlay(Level& level) {
        ShutdownGameSystems(level);

        if (!editorLevelSnapshot) {
            spdlog::error("Could not find editor level snapshot");

            return;
        }

        LevelManager::CurrentLevel() = *editorLevelSnapshot;

        editorLevelSnapshot.reset();

        spdlog::info("Runtime ended. Level restored to editor snapshot");
    }

#endif
}

namespace RuntimeSession {
#ifdef TILKY_STANDALONE

    bool Start(const std::string& windowName) {
        if (!LevelManager::HasCurrentLevel()) {
            spdlog::critical("No current level loaded");
            return false;
        }

        return StartStandalone(LevelManager::CurrentLevel(), windowName);
    }

#else

    void SetVSyncMode(const int mode) {
        vsyncMode = std::clamp(mode, -1, 1);

        // The editor draws in the game window too, so it follows at once.
        if (renderer) renderer->SetVSync(vsyncMode);
    }

    int GetVSyncMode() {
        return vsyncMode;
    }

    bool Initialize(const std::string& windowName) {
        // Hidden until a session shows it.
        if (!CreateRenderer(windowName, true)) return false;

        if (!SoundManager::InitializeOpenAL()) {
            spdlog::critical("Failed to initialize OpenAL");
            return false;
        }

        return true;
    }

    void Destroy() {
        ShutdownRenderer();
        mapCreated = false;
        SoundManager::DestroyOpenAL();
    }

    bool Start(const RuntimeType runtimeType) {
        if (!LevelManager::HasCurrentLevel()) {
            spdlog::critical("No current level loaded");
            return false;
        }

        Level& level = LevelManager::CurrentLevel();

        switch (runtimeType) {
            case EDITOR:
                activeRuntimeType = EDITOR;
                editorSessionRunning = StartEditor(level);
                return editorSessionRunning;

            case PLAY:
                activeRuntimeType = PLAY;
                return StartPlay(level);

            case STANDALONE:
                spdlog::critical("STANDALONE cannot be selected at runtime. Build the Tilky_Standalone target instead.");
                return false;
        }

        spdlog::critical("Unknown runtime type");
        return false;
    }

#endif

#ifndef TILKY_STANDALONE
    bool EditorViewRunning() {
        return renderer && editorSessionRunning && activeRuntimeType == EDITOR;
    }

    void RenderEditorView() {
        if (!EditorViewRunning() || !LevelManager::HasCurrentLevel()) return;

        GameTime::Update();
        RenderEditorViewOf(LevelManager::CurrentLevel());
    }

    void DrawEditorUI() {
        if (!EditorViewRunning() || !LevelManager::HasCurrentLevel()) return;

        DrawEditorPanels(LevelManager::CurrentLevel());
    }

    void FinishEditorFrame(const bool keyboardElsewhere) {
        if (!EditorViewRunning() || !LevelManager::HasCurrentLevel()) return;

        Level& level = LevelManager::CurrentLevel();
        FinishEditorFrameOf(level, keyboardElsewhere);

        // As Update() does for Play: every save made this frame written once.
        SaveSystem::Flush();
    }
#endif

    void Update() {
        if (!renderer || !LevelManager::HasCurrentLevel()) return;

        ZoneScoped;

#ifndef TILKY_STANDALONE
        renderer->MakeCurrent();
#endif

        GameTime::Update();

        Level& level = LevelManager::CurrentLevel();

#ifdef TILKY_STANDALONE
        UpdateStandalone(level);
#else
        switch (activeRuntimeType) {
            // Run by the 2D editor: RenderEditorView, DrawEditorUI, FinishEditorFrame.
            case EDITOR: spdlog::error("RuntimeSession::Update() is for Play; the editor runs the runtime editor"); break;
            case PLAY: UpdatePlay(level);break;
            case STANDALONE: spdlog::critical("Invalid runtime type in Tilky_Engine"); break;
        }
#endif

        // Saved Object States changed this frame, before the level goes.
        ObjectStateSaves::Sync(level);

        // A save asked for this frame is of this frame, before any load.
        SaveRequestedGame(level);

        if (const std::optional<std::string> requestedSave = GameSaves::TakeRequestedLoad()) {
            LevelSystem::TakeRequestedLevel(); // the saved game wins
            LoadRequestedGame(level, *requestedSave);
        } else if (const std::optional<std::string> requestedLevel = LevelSystem::TakeRequestedLevel()) {
            SwitchRuntimeLevel(level, *requestedLevel);
        }

        // Last, so every save made this frame - callbacks, Invoke, dispatches,
        // a level switch's OnDestroy - is written once.
        SaveSystem::Flush();
    } // Update

    void Shutdown() {
        if (!LevelManager::HasCurrentLevel()) {
#ifdef TILKY_STANDALONE
            ShutdownRenderer();
#else
            editorSessionRunning = false;
            StopRenderer();
#endif
            return;
        }

        Level& level = LevelManager::CurrentLevel();

#ifdef TILKY_STANDALONE
        ShutdownStandalone(level);
        ShutdownRenderer();
#else
        switch (activeRuntimeType) {
            case EDITOR:
                if (editorSessionRunning) ShutdownEditor(level);
                editorSessionRunning = false;
                break;
            case PLAY: ShutdownPlay(level); break;
            case STANDALONE: spdlog::critical("Invalid runtime type in Tilky_Engine");break;
        }

        StopRenderer();
#endif
    } // Shutdown

#ifndef TILKY_STANDALONE
    void HideWindow() {
        if (renderer) renderer->SetWindowVisible(false);
    }

    IRenderer* GetRenderer() {
        return renderer.get();
    }
#endif
}