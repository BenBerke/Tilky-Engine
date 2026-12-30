// Headless play test for the Classic FPS Kit: a real Play session, hidden, at a
// fixed 60 fps. Bot.lua plays the game and asks for input and screenshots by
// naming an entity "BOT:<keys>|<command>;<command>". Run it on a COPY of the
// template: it adds the bot to the copy's Player prefab and Main Menu.
//
// usage: playtest <project.tilky> <level> <outDir> [maxFrames]
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <glad/glad.h>

#include <chrono>
#include <cstdio>
#include <functional>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "src/Runtime/RuntimeSession.cpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Editor/Editor.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/CodeEditor/ScriptIntellisense.hpp"
#include "Headers/Editor/CodeEditor/ScriptTypeCheck.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Runtime/Sound/MusicPlayer.hpp"
#include "Headers/TagRegistry.hpp"

namespace fs = std::filesystem;

// Used instead of the engine's (this file is linked first): tests replace
// engine functions with their own (Game.Signal, math.random) to see the calls,
// so the engine's tables stay open, and names are looked up every time.
// Tests also get coroutines, which the engine leaves out: ExtrasTest.lua waits with them.
void luau::state::sandbox(const luau::table&) const {
    lua_pushcfunction(L, luaopen_coroutine, "");
    lua_call(L, 0, 1);
    lua_setglobal(L, LUA_COLIBNAME);
    lua_setsafeenv(L, LUA_GLOBALSINDEX, false);
}

Uint64 HarnessCounter() {
    static Uint64 counter = 0;
    return ++counter;
}

static bool harnessKeys[SDL_SCANCODE_COUNT] = {};
const bool* HarnessKeyboardState(int* numkeys) {
    if (numkeys) *numkeys = SDL_SCANCODE_COUNT;
    return harnessKeys;
}

static float mouseX = 0.0f, mouseY = 0.0f;
static SDL_MouseButtonFlags mouseButtons = 0;
SDL_MouseButtonFlags HarnessMouseState(float* x, float* y) {
    if (x) *x = mouseX;
    if (y) *y = mouseY;
    return mouseButtons;
}

// The bot turns the player itself, so the mouse only moves the camera when it
// asks for it: LOOK=x,y, mouse units every frame.
static float lookX = 0.0f, lookY = 0.0f;
SDL_MouseButtonFlags HarnessRelativeMouseState(float* x, float* y) {
    if (x) *x = lookX;
    if (y) *y = lookY;
    return mouseButtons;
}

SDL_Window* HarnessWindow() { return renderer ? renderer->GetWindow() : nullptr; }

static fs::path outDir;
static std::string pendingCapture;

void HarnessBeforeSwap(SDL_Window* window) {
    if (pendingCapture.empty()) return;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    std::vector<unsigned char> pixels(static_cast<size_t>(w) * h * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    SDL_Surface* surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    for (int y = 0; y < h; ++y)
        std::memcpy(static_cast<unsigned char*>(surface->pixels) + y * surface->pitch,
                    pixels.data() + static_cast<size_t>(h - 1 - y) * w * 4, static_cast<size_t>(w) * 4);
    // The template's thumbnail: the view without the HUD or the FPS counter, at half size.
    if (pendingCapture == "thumb") {
        SDL_Surface* small = SDL_CreateSurface(480, 270, SDL_PIXELFORMAT_RGBA32);
        const SDL_Rect from = {160, 60, 960, 540};
        SDL_BlitSurfaceScaled(surface, &from, small, nullptr, SDL_SCALEMODE_LINEAR);
        SDL_DestroySurface(surface);
        surface = small;
    }
    const fs::path path = outDir / (pendingCapture + ".png");
    if (!IMG_SavePNG(surface, path.string().c_str())) std::printf("save failed: %s\n", SDL_GetError());
    else std::printf("[shot] %s\n", path.string().c_str());
    SDL_DestroySurface(surface);
    pendingCapture.clear();
}

static SDL_Scancode KeyFor(const std::string& name) {
    if (name == "LCtrl") return SDL_SCANCODE_LCTRL;
    if (name == "LShift") return SDL_SCANCODE_LSHIFT;
    if (name == "Space") return SDL_SCANCODE_SPACE;
    if (name == "Esc") return SDL_SCANCODE_ESCAPE;
    if (name == "Left") return SDL_SCANCODE_LEFT;
    if (name == "Right") return SDL_SCANCODE_RIGHT;
    if (name == "Up") return SDL_SCANCODE_UP;
    if (name == "Down") return SDL_SCANCODE_DOWN;
    if (name == "Enter") return SDL_SCANCODE_RETURN;
    if (name == "Delete") return SDL_SCANCODE_DELETE;
    if (name == "F6") return SDL_SCANCODE_F6;
    if (name == "F9") return SDL_SCANCODE_F9;
    if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z') return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (name[0] - 'A'));
    if (name.size() == 1 && name[0] >= '1' && name[0] <= '9') return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (name[0] - '1'));
    if (name == "0") return SDL_SCANCODE_0;
    return SDL_SCANCODE_UNKNOWN;
}

static std::vector<std::string> Split(const std::string& text, const char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(separator, start);
        if (end == std::string::npos) end = text.size();
        if (end > start) parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

// Reads the bot's request. False when the bot says DONE.
static bool ApplyBotRequest() {
    std::memset(harnessKeys, 0, sizeof(harnessKeys));
    mouseButtons = 0;
    lookX = lookY = 0.0f;
    static std::string lastShot;

    for (const Entity& e : LevelManager::CurrentLevel().entities) {
        if (e.name.rfind("BOT:", 0) != 0) continue;
        std::string rest = e.name.substr(4), commands;
        if (const size_t bar = rest.find('|'); bar != std::string::npos) {
            commands = rest.substr(bar + 1);
            rest = rest.substr(0, bar);
        }
        for (const std::string& key : Split(rest, ',')) {
            if (key == "Fire") mouseButtons |= SDL_BUTTON_LMASK;
            if (key == "AltFire") mouseButtons |= SDL_BUTTON_RMASK;
            const SDL_Scancode code = KeyFor(key);
            if (code != SDL_SCANCODE_UNKNOWN) harnessKeys[code] = true;
        }
        for (const std::string& command : Split(commands, ';')) {
            if (command == "DONE") return false;
            if (command.rfind("SHOT=", 0) == 0 && command != lastShot) {
                lastShot = command;
                pendingCapture = command.substr(5);
            }
            if (command.rfind("LOOK=", 0) == 0) {
                const auto parts = Split(command.substr(5), ',');
                lookX = std::stof(parts[0]);
                if (parts.size() > 1) lookY = std::stof(parts[1]);
            }
            if (command.rfind("MOUSE=", 0) == 0) { // MOUSE=x,y,down: fractions of the window
                const auto parts = Split(command.substr(6), ',');
                int w = 1280, h = 720;
                SDL_GetWindowSize(renderer->GetWindow(), &w, &h);
                mouseX = std::stof(parts[0]) * static_cast<float>(w);
                mouseY = std::stof(parts[1]) * static_cast<float>(h);
                if (parts.size() > 2 && parts[2] == "1") mouseButtons |= SDL_BUTTON_LMASK;
            }
        }
    }
    return true;
}

// Adds the bot to the copy of the project this is running on.
static void AddBot() {
    const fs::path assets = ProjectManager::GetAssetsPath();
    {
        const fs::path file = assets / "Prefabs/Player/Player.prefab";
        Level prefab;
        std::string error;
        if (!LevelSerialization::LoadPrefabFromFile(file, prefab, &error)) std::printf("prefab: %s\n", error.c_str());
        LevelManager::ScopedCurrentLevel scope(prefab);
        ComponentScript& bot = prefab.entities[0].AddScript();
        bot.fileName = "Scripts/Test/Bot";
        bot.enabled = true;
        LevelSerialization::SavePrefabToFile(file, prefab, &error);
    }
    {
        const fs::path file = assets / "Levels/Main Menu.bson";
        Level level;
        std::string error;
        if (!LevelSerialization::LoadLevelFromFile(file, level, nullptr, &error)) std::printf("menu: %s\n", error.c_str());
        LevelManager::ScopedCurrentLevel scope(level);
        ComponentScript& bot = level.entities[0].AddScript();
        bot.fileName = "Scripts/Test/Bot";
        bot.enabled = true;
        LevelSerialization::SaveLevelToFile(file, level, nullptr, &error);
    }
}

// Puts a test script (Scripts/Test/<name>.lua, copied in by the caller) on the
// Player prefab (env PT_PLAYER_PREFAB: another one, relative to Assets, such as
// Test FPS's "Doom/Prefabs/Player/Player.prefab").
static void AddPlayerTestScript(const char* name) {
    const char* other = std::getenv("PT_PLAYER_PREFAB");
    const fs::path file = ProjectManager::GetAssetsPath() / (other != nullptr && *other ? other : "Prefabs/Player/Player.prefab");
    std::string error;
    Level prefab;
    if (!LevelSerialization::LoadPrefabFromFile(file, prefab, &error)) std::printf("prefab: %s\n", error.c_str());
    LevelManager::ScopedCurrentLevel scope(prefab);
    ComponentScript& test = prefab.entities[0].AddScript();
    test.fileName = std::string("Scripts/Test/") + name;
    test.enabled = true;
    LevelSerialization::SavePrefabToFile(file, prefab, &error);
}

// --menulua <Name>: Scripts/Test/<Name>.lua on the Player prefab and on the Main
// Menu level's first entity, so one test can start in the menu and play on.
static void AddMenuTestScript(const char* name) {
    AddPlayerTestScript(name);
    const fs::path file = ProjectManager::GetAssetsPath() / "Levels/Main Menu.bson";
    Level level;
    std::string error;
    if (!LevelSerialization::LoadLevelFromFile(file, level, nullptr, &error)) std::printf("menu: %s\n", error.c_str());
    LevelManager::ScopedCurrentLevel scope(level);
    ComponentScript& test = level.entities[0].AddScript();
    test.fileName = std::string("Scripts/Test/") + name;
    test.enabled = true;
    LevelSerialization::SaveLevelToFile(file, level, nullptr, &error);
}

// --newenemies: the Prefab Gallery with NewEnemies.lua on the player, plus a Boss
// Spitter and two Boss Targets (Level Logic prefabs aren't in the gallery).
static void AddNewEnemiesTest() {
    const fs::path assets = ProjectManager::GetAssetsPath();
    std::string error;
    AddPlayerTestScript("NewEnemies");
    const fs::path file = LevelSerialization::FindLevelPath("Prefab Gallery");
    Level level;
    if (!LevelSerialization::LoadLevelFromFile(file, level, nullptr, &error)) std::printf("gallery: %s\n", error.c_str());
    LevelManager::ScopedCurrentLevel scope(level);
    const auto put = [&](const char* prefab, const float x, const float y, const float z) {
        const ID id = Prefab::Instantiate(level, prefab);
        if (id == INVALID_ID) { std::printf("[newenemies] can't place %s\n", prefab); return; }
        // The points are in the kit's old quarter-Doom units.
        level.GetEntity(id)->GetComponent<ComponentTransform>()->position = {x * 4.0f, y * 4.0f, z * 4.0f};
    };
    // A project whose gallery predates these enemies (NE_PLACE=1) gets them too.
    if (std::getenv("NE_PLACE") != nullptr) {
        put("Prefabs/Enemies/Sailor.prefab", -60.0f, 0.0f, 300.0f);
        put("Prefabs/Enemies/Necromancer.prefab", -20.0f, 0.0f, 300.0f);
        put("Prefabs/Enemies/Captive Pod.prefab", 20.0f, 0.0f, 300.0f);
        put("Prefabs/Enemies/Boss Brain.prefab", 60.0f, 0.0f, 300.0f);
    }
    put("Prefabs/Level Logic/Boss Spitter.prefab", 0.0f, 60.0f, 520.0f);
    put("Prefabs/Level Logic/Boss Target.prefab", -150.0f, 0.0f, 450.0f);
    put("Prefabs/Level Logic/Boss Target.prefab", 150.0f, 0.0f, 450.0f);
    if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) std::printf("gallery save: %s\n", error.c_str());
}

// PT_PLACE="<prefab>@dx,dz;<prefab>@dx,dz": puts those prefabs into the start
// level, dx/dz world units from the player, on the player's floor. For projects
// whose levels predate a prefab (Test FPS's Prefab Gallery).
static void PlacePrefabs(const char* levelName) {
    const char* list = std::getenv("PT_PLACE");
    if (list == nullptr || *list == 0) return;
    const fs::path file = LevelSerialization::FindLevelPath(levelName);
    std::string error;
    Level level;
    if (!LevelSerialization::LoadLevelFromFile(file, level, nullptr, &error)) { std::printf("[place] %s\n", error.c_str()); return; }
    LevelManager::ScopedCurrentLevel scope(level);
    Vector3 origin{0, 0, 0};
    for (Entity& e : level.entities)
        if (e.GetComponent<ComponentPlayerController>() != nullptr) { origin = e.GetComponent<ComponentTransform>()->position; break; }
    for (const std::string& item : Split(list, ';')) {
        const size_t at = item.find('@');
        if (at == std::string::npos) continue;
        const auto offset = Split(item.substr(at + 1), ',');
        const ID id = Prefab::Instantiate(level, item.substr(0, at));
        if (id == INVALID_ID || offset.size() < 2) { std::printf("[place] can't place %s\n", item.c_str()); continue; }
        level.GetEntity(id)->GetComponent<ComponentTransform>()->position = {origin.x + std::stof(offset[0]), origin.y, origin.z + std::stof(offset[1])};
        std::printf("[place] %s\n", item.c_str());
    }
    if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) std::printf("[place] save: %s\n", error.c_str());
}

// Saving and loading every level must lose nothing a beginner would notice.
static int RoundTrip(const fs::path& assets) {
    int failures = 0;
    std::vector<fs::directory_entry> files; // first, since the loop writes beside them
    for (const auto& file : fs::recursive_directory_iterator(assets / "Levels")) files.push_back(file);
    for (const auto& file : files) {
        if (file.path().extension() != ".bson") continue;
        Level before, after;
        std::string error;
        const fs::path copy = file.path().parent_path() / "RoundTrip.tmp.bson";
        bool ok = LevelSerialization::LoadLevelFromFile(file.path(), before, nullptr, &error);
        {
            LevelManager::ScopedCurrentLevel scope(before);
            ok = ok && LevelSerialization::SaveLevelToFile(copy, before, nullptr, &error);
        }
        ok = ok && LevelSerialization::LoadLevelFromFile(copy, after, nullptr, &error);
        fs::remove(copy);

        size_t shut = 0, shutAfter = 0, walls = 0;
        for (const Sector& s : before.sectors) if (s.floors.at(0).floor.height == s.floors.at(0).ceiling.height) ++shut;
        for (const Sector& s : after.sectors) if (s.floors.at(0).floor.height == s.floors.at(0).ceiling.height) ++shutAfter;
        for (const Wall& w : after.walls) walls += w.events.size();
        const bool same = ok && before.sectors.size() == after.sectors.size() && before.walls.size() == after.walls.size() &&
                          before.entities.size() == after.entities.size() && before.comments.size() == after.comments.size() && shut == shutAfter;
        for (const auto& [entityID, snap] : after.wallSnaps) {
            const ComponentTransform* transform = after.transforms.Get(entityID);
            const Wall* wall = nullptr;
            for (const Wall& each : after.walls) if (each.id == snap.wallID) wall = &each;
            std::printf("[snap] %s: entity %s wall %s at %.2f %.2f\n", after.name.c_str(), after.GetEntity(entityID) ? after.GetEntity(entityID)->name.c_str() : "MISSING",
                        wall ? "found" : "MISSING", transform ? transform->position.x : 0.0f, transform ? transform->position.z : 0.0f);
        }
        std::printf("[roundtrip] %s: %s, sectors %zu, walls %zu (%zu events), entities %zu, comments %zu, shut %zu %s\n",
                    file.path().stem().string().c_str(), same ? "same" : "DIFFERENT", after.sectors.size(), after.walls.size(), walls,
                    after.entities.size(), after.comments.size(), shutAfter, error.c_str());
        if (!same) ++failures;
    }
    std::fflush(stdout);
    return failures;
}

// The editor's 3D view for `frames` frames, as the editor runs it (game time,
// particle previews, the view into the Scene panel's texture) minus the
// editor's own ImGui, which shows that texture in its Scene panel: here it is
// copied to the window instead, so the captures see it.
static void EditorViewTick(const int frames) {
    static GLuint readFramebuffer = 0;
    if (readFramebuffer == 0) glGenFramebuffers(1, &readFramebuffer);

    for (int i = 0; i < frames; ++i) {
        InputManager::BeginFrame();
        // As the editor does each frame (Editor::SyncRuntimeViewWithEdits):
        // moved entities are in their new sector.
        Level& level = LevelManager::CurrentLevel();
        for (ComponentTransform& transform : level.transforms.components) transform.UpdateObjectSectorAndFloor(level.sectors);
        RuntimeSession::RenderEditorView();

        if (const GLuint texture = static_cast<GLuint>(renderer->GetPanelImage(IRenderer::PanelTarget::Scene).texture); texture != 0) {
            GLint textureWidth = 0, textureHeight = 0;
            glBindTexture(GL_TEXTURE_2D, texture);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &textureWidth);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &textureHeight);

            int windowWidth = 0, windowHeight = 0;
            SDL_GetWindowSizeInPixels(renderer->GetWindow(), &windowWidth, &windowHeight);

            glBindFramebuffer(GL_READ_FRAMEBUFFER, readFramebuffer);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glBlitFramebuffer(0, 0, textureWidth, textureHeight, 0, 0, windowWidth, windowHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        renderer->EndFrame();
    }
}

// The Scene view's post shader preview, and a shader edited while in use: a broken
// save keeps the last working version, a good one replaces it.
// usage: playtest <project.tilky> <level> <outDir> 0 --postpreview
// Shots: pp_none (normal), pp_shader (inverted grey), pp_default (normal: the kit
// has no default stack), pp_broken (still grey), pp_fixed (at least 255 51 51: the new
// version with its "= value" start value).
static void CheckPostPreview() {
    auto editorView = renderer->GetEditorCameraTransform();
    auto editorCamera = renderer->GetEditorCamera();
    // At the player's eyes, looking the way the game starts.
    Level& level = LevelManager::CurrentLevel();
    for (const Entity& entity : level.entities)
        if (entity.name == "Player")
            if (const auto* transform = level.transforms.Get(entity.id)) editorView->position = transform->position + Vector3{0.0f, 41.0f, 0.0f};
    editorCamera->yaw = 0.0f;
    editorCamera->pitch = 0.0f;
    editorView->UpdateObjectSectorAndFloor(level.sectors);
    std::printf("[postpreview] camera at %.1f %.1f %.1f, %zu entities\n", editorView->position.x, editorView->position.y, editorView->position.z, level.entities.size());

    const std::string shader = "Shaders/Invulnerability.glsl";
    const fs::path file = ProjectManager::GetAssetsPath() / shader;
    const auto shot = [](const char* name) {
        EditorViewTick(3);
        pendingCapture = name;
        EditorViewTick(1);
    };
    const auto save = [&](const char* text) {
        std::ofstream(file, std::ios::binary) << text;
        PostShaders::NotifySourceSaved(shader);
    };

    EditorViewTick(150); // the texture atlas loads in the background
    shot("pp_none");
    PostShaders::SetPreview(PostShaders::PreviewMode::Shader, shader);
    shot("pp_shader");
    PostShaders::SetPreview(PostShaders::PreviewMode::ProjectDefault);
    shot("pp_default");
    PostShaders::SetPreview(PostShaders::PreviewMode::Shader, shader);
    save("void main() {\n    FragColor = vec4(1.0, 0.0, 0.0, 1.0)\n}\n"); // missing ';'
    shot("pp_broken");
    save("uniform vec3 tint = vec3(1.0, 0.2, 0.2);\nvoid main() {\n    FragColor = vec4(max(texture(uScene, vUV).rgb, tint), 1.0);\n}\n");
    shot("pp_fixed");
    PostShaders::SetPreview(PostShaders::PreviewMode::None);
    std::printf("[postpreview] done\n");
    std::fflush(stdout);
}

// The runtime editor's Play and Stop, and looping in the game's own update.
// usage: playtest <project.tilky> <level> <outDir> 0 --preview
static void CheckEmitters() {
    Level& level = LevelManager::CurrentLevel();
    const ID hostID = level.CreateEntity(false);
    Entity& host = *level.GetEntity(hostID);
    host.name = "Emitter Test";
    auto* hostTransform = level.transforms.Get(hostID);

    // The editor's 3D view, where the previews play.
    const auto tick = EditorViewTick;
    const auto ownedBy = [](const ComponentInstanceID id) {
        size_t count = 0;
        for (const auto& particle : ParticleSystem::Particles()) if (particle.style->previewOwner == id) ++count;
        return count;
    };

    auto editorView = renderer->GetEditorCameraTransform();
    auto editorCamera = renderer->GetEditorCamera();
    editorView->position = {0.0f, 120.0f, 1600.0f};
    editorCamera->yaw = 0.0f;
    editorCamera->pitch = -15.0f;
    hostTransform->position = {0.0f, 120.0f, 1800.0f};

    auto* looping = host.AddComponent<ComponentParticleEmitter>();
    looping->textures = {"Sprites/FX/Debris/Spark.png"};
    looping->burstMin = looping->burstMax = 5;
    looping->speedMin = looping->speedMax = 12.0f;
    looping->spread = 180.0f;
    looping->gravity = 0.0f;
    looping->lifetimeMin = looping->lifetimeMax = 30.0f;
    looping->sizeMin = looping->sizeMax = 2.0f;
    looping->loop = true;
    looping->duration = 0.5f;
    const ComponentInstanceID loopID = looping->instanceID;

    ParticleSystem::PreviewPlay(*looping);
    tick(126);
    std::printf("[preview] loop: %zu particles after 2.1 s, want 25 (5 bursts of 5)\n", ownedBy(loopID));
    pendingCapture = "preview_loop";
    tick(2);

    auto* oneShot = host.AddComponent<ComponentParticleEmitter>();
    oneShot->textures = {"Sprites/FX/Blood/Drop 1.png"};
    oneShot->burstMin = oneShot->burstMax = 3;
    oneShot->rate = 20.0f;
    oneShot->duration = 1.0f;
    oneShot->speedMin = oneShot->speedMax = 8.0f;
    oneShot->gravity = 300.0f;
    oneShot->lifetimeMin = oneShot->lifetimeMax = 30.0f;
    oneShot->collision = ParticleCollision::DIE;
    oneShot->stainTextures = {"Sprites/FX/Blood/Small Stain 1.png"};
    oneShot->stainSizeMin = oneShot->stainSizeMax = 4.0f;
    const ComponentInstanceID shotID = oneShot->instanceID;
    looping = host.GetComponentInstance<ComponentParticleEmitter>(loopID);

    ParticleSystem::PreviewPlay(*oneShot);
    tick(180);
    pendingCapture = "preview_stains";
    tick(2);
    const size_t stainsSeen = ParticleSystem::Stains().size();
    std::printf("[preview] one shot: %zu stains, want 23 (3 + 20), %zu of its particles still flying, previewing %d\n",
                stainsSeen, ownedBy(shotID), ParticleSystem::IsPreviewing(shotID));
    const size_t loopBefore = ownedBy(loopID);
    ParticleSystem::PreviewStop(shotID);
    std::printf("[preview] stop one shot: stains %zu, want 0; loop's particles %zu -> %zu, want no drop\n",
                ParticleSystem::Stains().size(), loopBefore, ownedBy(loopID));
    ParticleSystem::PreviewStop(loopID);
    std::printf("[preview] stop loop: particles %zu, want 0, previewing %d\n", ParticleSystem::Particles().size(), ParticleSystem::IsPreviewing(loopID));
    std::printf("[preview] level untouched: clocks playing %d %d, want 0 0\n",
                host.GetComponentInstance<ComponentParticleEmitter>(loopID)->clock.playing,
                host.GetComponentInstance<ComponentParticleEmitter>(shotID)->clock.playing);

    // The game's update: Play On Start, then a loop and a one-shot.
    constexpr float DT = 1.0f / 60.0f;
    looping = host.GetComponentInstance<ComponentParticleEmitter>(loopID);
    oneShot = host.GetComponentInstance<ComponentParticleEmitter>(shotID);
    oneShot->isActive = false;
    looping->playOnStart = true;
    looping->started = false;
    for (int i = 0; i < 126; ++i) ParticleSystem::Update(level, DT);
    std::printf("[game] loop with Play On Start: %zu particles, want 25\n", ParticleSystem::Particles().size());
    ParticleSystem::StopEmitter(*looping);
    const size_t afterStop = ParticleSystem::Particles().size();
    for (int i = 0; i < 60; ++i) ParticleSystem::Update(level, DT);
    std::printf("[game] after Stop: %zu -> %zu, want no change, playing %d\n", afterStop, ParticleSystem::Particles().size(), looping->clock.playing);
    ParticleSystem::Start();

    looping->isActive = false;
    oneShot->isActive = true;
    oneShot->collision = ParticleCollision::NONE;
    ParticleSystem::PlayEmitter(*oneShot);
    for (int i = 0; i < 62; ++i) ParticleSystem::Update(level, DT);
    const bool playingAtEnd = oneShot->clock.playing;
    const size_t atEnd = ParticleSystem::Particles().size();
    for (int i = 0; i < 60; ++i) ParticleSystem::Update(level, DT);
    std::printf("[game] one cycle: %zu made, want 23, playing %d want 0, then %zu, want the same\n", atEnd, playingAtEnd, ParticleSystem::Particles().size());
    ParticleSystem::Start();

    // The inspector itself: the buttons, drawn and clicked for real. Click at
    // PREVIEW_CLICK=x,y in window pixels.
    looping->isActive = true;
    ImGuiDrawFunctions::EntityInspectorState state;
    state.allowParticlePreview = true;
    bool open = true;
    float clickX = -1.0f, clickY = -1.0f;
    if (const char* click = std::getenv("PREVIEW_CLICK")) std::sscanf(click, "%f,%f", &clickX, &clickY);
    for (int frame = 0; frame < 12; ++frame) {
        renderer->BeginFrame();
        renderer->Update(false, false);
        renderer->BeginImGuiFrame();
        ImGuiIO& io = ImGui::GetIO();
        if (clickX >= 0.0f) {
            io.AddMousePosEvent(clickX, clickY);
            if (frame == 6) io.AddMouseButtonEvent(0, true);
            if (frame == 8) io.AddMouseButtonEvent(0, false);
        }
        ImGuiDrawFunctions::DrawEntityEditor(host, state, &open, true);
        renderer->EndImGuiFrame();
        if (frame == 11) pendingCapture = "preview_inspector";
        renderer->EndFrame();
    }
    // Scrolled down to the second emitter's tag picker.
    oneShot->collision = ParticleCollision::DIE;
    if (auto id = TagRegistry::Find("Liquid")) oneShot->noStainTag = *id;
    for (int frame = 0; frame < 8; ++frame) {
        renderer->BeginFrame();
        renderer->Update(false, false);
        renderer->BeginImGuiFrame();
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(230.0f, 400.0f);
        if (frame == 3) io.AddMouseWheelEvent(0.0f, -500.0f);
        ImGuiDrawFunctions::DrawEntityEditor(host, state, &open, true);
        renderer->EndImGuiFrame();
        if (frame == 7) pendingCapture = "preview_tag";
        renderer->EndFrame();
    }
    std::printf("[preview] inspector: clicked %.0f,%.0f, first emitter previewing %d\n", clickX, clickY, ParticleSystem::IsPreviewing(loopID));
    std::fflush(stdout);
}

// What a level or a Play session leaves behind must not reach the next one.
// usage: playtest <project.tilky> "Level 1 - Outpost" <outDir> 0 --carry
static const char* const NO_CAMERA_LEVEL = "No Camera";

static void MakeNoCameraLevel(const fs::path& assets) {
    Level level;
    std::string error;
    if (!LevelSerialization::LoadLevelFromFile(assets / "Levels/Blank Base Level.bson", level, nullptr, &error)) std::printf("no camera: %s\n", error.c_str());
    LevelManager::ScopedCurrentLevel scope(level);
    std::vector<ID> owners;
    for (const ComponentCamera& camera : level.cameras.components) owners.push_back(camera.ownerID);
    for (const ID owner : owners) level.DestroyEntity(owner);
    LevelSerialization::SaveLevelToFile(assets / "Levels" / (std::string(NO_CAMERA_LEVEL) + ".bson"), level, nullptr, &error);
}

static int CheckCarry() {
    int failures = 0;
    const auto tick = [](const int frames) {
        for (int i = 0; i < frames; ++i) {
            InputManager::BeginFrame();
            RuntimeSession::Update();
        }
    };
    // Long-lived particles and a stain under the player, or the camera without one.
    const auto spray = [] {
        Level& level = LevelManager::CurrentLevel();
        Vector3 at = {0.0f, 0.0f, 0.0f};
        for (const ComponentTransform& transform : level.transforms.components)
            if (transform.sectorIndex >= 0 && level.playerControllers.Get(transform.ownerID) != nullptr) at = transform.position;

        ComponentParticleEmitter emitter;
        emitter.textures = {"Sprites/FX/Debris/Spark.png"};
        emitter.speedMin = emitter.speedMax = 0.1f;
        emitter.gravity = 0.0f;
        emitter.lifetimeMin = emitter.lifetimeMax = 1000.0f;
        ParticleSystem::Emit(level, emitter, at + Vector3{0.0f, 20.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 40);
        ParticleSystem::StainSurface(level, at + Vector3{0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 200.0f,
                                     "Sprites/FX/Blood/Small Stain 1.png", 4.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        std::printf("[carry] sprayed: particles %zu, stains %zu\n", ParticleSystem::Particles().size(), ParticleSystem::Stains().size());
    };
    const auto expectEmpty = [&failures](const char* when) {
        const size_t particles = ParticleSystem::Particles().size(), stains = ParticleSystem::Stains().size();
        std::printf("[carry] %s: particles %zu, stains %zu, want 0 0 %s\n", when, particles, stains, particles + stains == 0 ? "ok" : "FAIL");
        if (particles + stains != 0) ++failures;
    };
    tick(90);
    spray();
    LevelSystem::RequestLevelLoad("Level 2 - Keys");
    tick(1);
    expectEmpty("after a level load");

    tick(30);
    spray();
    LevelSystem::RequestLevelLoad(NO_CAMERA_LEVEL);
    tick(1);
    expectEmpty("after loading a level with no camera");
    tick(10);
    expectEmpty("10 frames into that level");

    LevelSystem::RequestLevelLoad("Level 1 - Outpost");
    tick(120);
    spray();
    RuntimeSession::Shutdown();
    expectEmpty("after stopping Play");

    if (!RuntimeSession::Start(RuntimeSession::EDITOR)) return failures + 1;
    EditorViewTick(5);
    expectEmpty("in the runtime editor after Play");
    RuntimeSession::Shutdown();

    if (!RuntimeSession::Start(RuntimeSession::PLAY)) return failures + 1;
    expectEmpty("at the start of the next Play");
    RuntimeSession::Shutdown();
    expectEmpty("after the second Play");

    std::printf("[carry] %d failed\n", failures);
    std::fflush(stdout);
    return failures;
}

// --check-scripts: what the script editor's checks say about every script of
// the project, one line each. The kit's scripts have to come out clean.
static int CheckScripts(const fs::path& assets, const fs::path& definitions) {
    LevelSystem::EnsureScriptingInitialized();
    std::ofstream(definitions) << ScriptTypeCheck::EngineDefinitions();

    std::vector<std::pair<std::string, ScriptIntellisense::Analysis>> scripts;
    std::vector<std::string> classes;
    for (const auto& entry : fs::recursive_directory_iterator(assets)) {
        if (entry.path().extension() != ".lua") continue;
        std::ifstream file(entry.path(), std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)), {});
        std::erase(text, '\r');
        scripts.emplace_back(fs::relative(entry.path(), assets).generic_string(), ScriptIntellisense::Analyze(std::move(text)));
        for (const auto& info : scripts.back().second.compiled.classes) classes.push_back(info.name);
    }

    int problems = 0;
    double slowest = 0, total = 0;
    for (const auto& [name, analysis] : scripts) {
        const auto errors = ScriptIntellisense::CheckSyntax(analysis);
        for (const auto& error : errors) std::printf("CHECK %s:%d: error: %s\n", name.c_str(), error.line, error.message.c_str());
        problems += static_cast<int>(errors.size());
        if (!errors.empty()) continue;

        const auto start = std::chrono::steady_clock::now();
        const auto found = ScriptTypeCheck::Check(analysis.compiled, classes);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        slowest = std::max(slowest, ms);
        total += ms;
        for (const auto& problem : found) std::printf("CHECK %s:%d: %s\n", name.c_str(), problem.line, problem.message.c_str());
        problems += static_cast<int>(found.size());
    }
    std::printf("CHECK done: %zu scripts, %d problems, %.0f ms on average, %.0f ms at most\n", scripts.size(), problems,
                total / std::max<std::size_t>(1, scripts.size()), slowest);
    return problems == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[2], "--check-scripts") == 0) {
        if (!ProjectManager::LoadProjectMetaData(argv[1])) return 2;
        return CheckScripts(ProjectManager::GetAssetsPath(), argv[3]);
    }
    if (argc == 3 && std::strcmp(argv[2], "--roundtrip") == 0) {
        if (!ProjectManager::LoadProjectMetaData(argv[1])) return 2;
        const fs::path settings = fs::path(argv[1]).parent_path() / "ProjectSettings.json";
        TagRegistry::LoadFromProjectSettings(settings);
        GlobalEventVariables::LoadFromProjectSettings(settings);
        MessageTemplates::LoadFromProjectSettings(settings);
        return RoundTrip(ProjectManager::GetAssetsPath());
    }
    if (argc < 4) {
        std::printf("usage: playtest <project.tilky> <level> <outDir> [maxFrames]\n");
        return 1;
    }
    outDir = argv[3];
    fs::create_directories(outDir);
    const int maxFrames = argc > 4 ? std::atoi(argv[4]) : 40000;

    if (!ProjectManager::LoadProjectMetaData(argv[1])) return 2;
    const fs::path settings = fs::path(argv[1]).parent_path() / "ProjectSettings.json";
    TagRegistry::LoadFromProjectSettings(settings);
    GlobalEventVariables::LoadFromProjectSettings(settings);
    MessageTemplates::LoadFromProjectSettings(settings);
    GlobalEventVariables::ResetValues();
    const bool checkCarry = argc > 5 && std::strcmp(argv[5], "--carry") == 0;
    const bool newEnemies = argc > 5 && std::strcmp(argv[5], "--newenemies") == 0;
    if (checkCarry) MakeNoCameraLevel(ProjectManager::GetAssetsPath());
    else if (newEnemies) AddNewEnemiesTest();
    // --cheats: CheatsTest.lua on the player types every cheat and checks it.
    else if (argc > 5 && std::strcmp(argv[5], "--cheats") == 0) AddPlayerTestScript("CheatsTest");
    // --rocketwall: RocketWallTest.lua fires a rocket pressed against a wall.
    else if (argc > 5 && std::strcmp(argv[5], "--rocketwall") == 0) AddPlayerTestScript("RocketWallTest");
    // --skag: SkagTest.lua fires the SKAG 1337 at frozen monsters in the Prefab Gallery.
    else if (argc > 5 && std::strcmp(argv[5], "--skag") == 0) AddPlayerTestScript("SkagTest");
    // --weaponswitch: WeaponSwitchTest.lua times lowering and raising against Doom's.
    else if (argc > 5 && std::strcmp(argv[5], "--weaponswitch") == 0) AddPlayerTestScript("WeaponSwitchTest");
    // --doommonsters: DoomMonsterTest.lua checks the kit's Doom monster brain in the Prefab Gallery.
    else if (argc > 5 && std::strcmp(argv[5], "--doommonsters") == 0) AddPlayerTestScript("DoomMonsterTest");
    // --lua <Name>: any Scripts/Test/<Name>.lua on the player (copied in by the caller).
    else if (argc > 6 && std::strcmp(argv[5], "--lua") == 0) AddPlayerTestScript(argv[6]);
    else if (argc > 6 && std::strcmp(argv[5], "--menulua") == 0) AddMenuTestScript(argv[6]);
    else AddBot();
    PlacePrefabs(argv[2]);
    if (!Localisation::LoadLanguage("en")) return 3;
    if (!Editor::LoadLevel(argv[2])) return 4;
    // The editor draws in the renderer's window, so that comes first.
    if (!RuntimeSession::Initialize("playtest")) return 6;
    if (!Editor::Initialize()) return 5;
    Editor::PrepareLevelForRuntime();
    InputManager::Initialize(Editor::GetWindow());

    const bool checkEmitters = argc > 5 && std::strcmp(argv[5], "--preview") == 0;
    const bool checkPostPreview = argc > 5 && std::strcmp(argv[5], "--postpreview") == 0;
    if (!RuntimeSession::Start(checkEmitters || checkPostPreview ? RuntimeSession::EDITOR : RuntimeSession::PLAY)) return 7;
    SDL_SetWindowSize(renderer->GetWindow(), 1280, 720);
    SDL_SyncWindow(renderer->GetWindow());

    if (checkCarry) {
        const int failures = CheckCarry();
        // The editor first: it draws in the runtime's window.
        Editor::Destroy();
        RuntimeSession::Destroy();
        return failures;
    }

    if (checkPostPreview) {
        CheckPostPreview();
        RuntimeSession::Shutdown();
        Editor::Destroy();
        RuntimeSession::Destroy();
        return 0;
    }

    if (checkEmitters) {
        CheckEmitters();
        RuntimeSession::Shutdown();
        std::printf("[preview] after leaving: particles %zu, stains %zu, want 0 0\n", ParticleSystem::Particles().size(), ParticleSystem::Stains().size());
        std::fflush(stdout);
        // The editor first: it draws in the runtime's window.
        Editor::Destroy();
        RuntimeSession::Destroy();
        return 0;
    }

    int frame = 0;
    for (; frame < maxFrames; ++frame) {
        InputManager::BeginFrame();
        if (!ApplyBotRequest()) break;
        const auto frameStart = std::chrono::steady_clock::now();
        RuntimeSession::Update();
        const float frameMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - frameStart).count();

        // PT_SAVECHECK: the game as a saved game loaded it, written straight
        // after the load to Saves/afterload.tsave, to diff against the save.
        if (std::getenv("PT_SAVECHECK") != nullptr) {
            static std::uint64_t seenEpoch = LevelEpoch::current;
            if (LevelEpoch::current != seenEpoch) {
                seenEpoch = LevelEpoch::current;
                GameSaves::Write(GameSaves::Capture(LevelManager::CurrentLevel(), "afterload", ""));
            }
        }

        // PT_SAVESTRESS=<frames>: every so often the game is saved and loaded at
        // once; what loaded must equal what was saved (flipbooks re-apply their frame).
        if (const char* every = std::getenv("PT_SAVESTRESS")) {
            // Equal, with floats allowed to differ in their last digits (quaternions
            // are renormalised on load).
            const std::function<bool(const nlohmann::json&, const nlohmann::json&)> near = [&](const nlohmann::json& a, const nlohmann::json& b) {
                if (a.is_number() && b.is_number()) return std::abs(a.get<double>() - b.get<double>()) <= 1e-5 * std::max(1.0, std::abs(a.get<double>()));
                if (a.type() != b.type() || a.size() != b.size()) return false;
                if (a.is_array()) {
                    for (std::size_t i = 0; i < a.size(); ++i) if (!near(a[i], b[i])) return false;
                    return true;
                }
                if (a.is_object()) {
                    for (auto it = a.begin(); it != a.end(); ++it) if (!b.contains(it.key()) || !near(*it, b[it.key()])) return false;
                    return true;
                }
                return a == b;
            };
            static int stressPhase = 0;
            static nlohmann::json stressSaved;
            const int period = std::max(60, std::atoi(every));
            if (stressPhase == 0 && frame % period == period - 1 && LevelManager::CurrentLevel().name != "Main Menu") {
                GameSaves::RequestSave("stress", "");
                stressPhase = 1;
            } else if (stressPhase == 1) {
                std::string error;
                if (GameSaves::Read("stress", stressSaved, &error)) {
                    GameSaves::RequestLoad("stress");
                    stressPhase = 2;
                } else {
                    std::printf("[stress] read failed: %s\n", error.c_str());
                    stressPhase = 0;
                }
            } else if (stressPhase == 2) {
                Level& now = LevelManager::CurrentLevel();
                nlohmann::json level = LevelSerialization::LevelToJson(now);
                nlohmann::json runtime = GameSaves::CaptureLevelRuntime(now);
                if (runtime.contains("components") && runtime["components"].contains("flipbooks"))
                    for (auto& [id, f] : runtime["components"]["flipbooks"].items()) f["applyPending"] = false;
                nlohmann::json savedRuntime = stressSaved["levelRuntime"];
                if (savedRuntime.contains("components") && savedRuntime["components"].contains("flipbooks"))
                    for (auto& [id, f] : savedRuntime["components"]["flipbooks"].items()) f["applyPending"] = false;
                const bool sameLevel = near(level, stressSaved["level"]);
                const bool sameRuntime = near(runtime, savedRuntime);
                static int loads = 0, bad = 0;
                ++loads;
                if (!sameLevel || !sameRuntime) ++bad;
                std::printf("[stress] load %d in %s: level %s, runtime %s (%d bad so far)\n", loads, now.name.c_str(),
                            sameLevel ? "same" : "DIFFERENT", sameRuntime ? "same" : "DIFFERENT", bad);
                if (!sameLevel && bad == 1) {
                    std::ofstream(std::string(std::getenv("TEMP")) + "/stress_saved.json") << stressSaved.dump(1);
                    std::ofstream(std::string(std::getenv("TEMP")) + "/stress_after.json") << level.dump(1);
                }
                if (!sameLevel) {
                    const nlohmann::json patch = nlohmann::json::diff(stressSaved["level"], level);
                    std::printf("[stress]   level diff: %.600s\n", patch.dump().c_str());
                }
                if (!sameRuntime) {
                    const nlohmann::json patch = nlohmann::json::diff(savedRuntime, runtime);
                    std::printf("[stress]   runtime diff: %.600s\n", patch.dump().c_str());
                }
                std::fflush(stdout);
                stressPhase = 0;
            }
        }

        // How many particles and stains, and the slowest frame, twice a second.
        static float slowestMs = 0.0f;
        static size_t mostParticles = 0;
        slowestMs = std::max(slowestMs, frameMs);
        mostParticles = std::max(mostParticles, ParticleSystem::Particles().size());
        if (frame % 30 == 29) {
            if (mostParticles > 0 || !ParticleSystem::Stains().empty())
                std::printf("[fx] particles %zu stains %zu slowest frame %.1f ms\n", mostParticles, ParticleSystem::Stains().size(), slowestMs);
            slowestMs = 0.0f;
            mostParticles = 0;
        }

        // A corpse has to stay on its floor. Checked twice a second.
        if (frame % 30 == 0) {
            Level& corpseLevel = LevelManager::CurrentLevel();
            for (const ComponentMonsterAI& ai : corpseLevel.monsterAIs.components) {
                if (ai.state != MonsterAIState::DEAD) continue;
                const auto* transform = corpseLevel.transforms.Get(ai.ownerID);
                if (transform == nullptr) continue;
                const int index = MapQueries::FindSectorContainingPoint(corpseLevel.sectors, {transform->position.x, transform->position.z}, -1);
                if (index < 0) { std::printf("[corpse] outside the map: entity %d\n", static_cast<int>(ai.ownerID)); continue; }
                const float floorHeight = corpseLevel.sectors[index].floors[0].floor.height;
                if (transform->position.y < floorHeight - 4.0f)
                    std::printf("[corpse] BELOW FLOOR: entity %d at y %.1f, floor %.1f, in %s\n", static_cast<int>(ai.ownerID),
                                transform->position.y, floorHeight, corpseLevel.name.c_str());
                static std::map<ID, int> corpseAge;
                if (++corpseAge[ai.ownerID] > 12 && transform->position.y > floorHeight + 4.0f)
                    std::printf("[corpse] FLOATING: entity %d at y %.1f, floor %.1f, in %s\n", static_cast<int>(ai.ownerID),
                                transform->position.y, floorHeight, corpseLevel.name.c_str());
                static int corpseReports = 0;
                if (++corpseReports <= 5)
                    std::printf("[corpse] entity %d at y %.1f, floor %.1f\n", static_cast<int>(ai.ownerID), transform->position.y, floorHeight);
            }
            std::fflush(stdout);
        }

        // Says what music each level ended up with, a moment after it starts.
        static std::string musicLevel;
        static int musicFrame = 0;
        const Level& musicCurrent = LevelManager::CurrentLevel();
        if (musicCurrent.name != musicLevel) {
            musicLevel = musicCurrent.name;
            musicFrame = frame + 150;
        }
        if (frame == musicFrame) {
            const int index = MusicPlayer::CurrentIndex();
            const auto& tracks = musicCurrent.worldSettings.music.tracks;
            std::printf("[music] %s: list %d, index %d, %s, volume %.2f\n", musicCurrent.name.c_str(), MusicPlayer::TrackCount(), index,
                        index >= 0 && index < static_cast<int>(tracks.size()) ? tracks[index].c_str() : "(none)",
                        musicCurrent.worldSettings.music.volume);
            std::fflush(stdout);
        }
    }
    std::printf("[harness] stopped after %d frames (%.1f s), level %s\n", frame, frame / 60.0, LevelManager::CurrentLevel().name.c_str());
    std::fflush(stdout);

    RuntimeSession::Shutdown();
    Editor::Destroy();
    RuntimeSession::Destroy();
    return 0;
}
