// Adds the kit's 3rd person starting point to a finished template: the Third
// Person Player prefab and its flipbooks, the Third Person HUD layout and the
// Third Person Blank Base Level. They are made from the template's own Player
// prefab, HUD layout and Blank Base Level, so run this last, after main.cpp's
// fpskit AND doom_units.py, and again whenever one of those three changes.
// Everything here is in Doom units. It overwrites only the files it makes.
//
// Build: python -I build.py <build dir> <build dir>/thirdperson.exe ThirdPerson.cpp
// Run:   thirdperson <template project folder>
#include "Kit.hpp"
#include "Prefabs.hpp"
#include "Layouts.hpp"

namespace {
    const Str PLAYER = "Third Person Player", HUD = "Third Person HUD", LEVEL = "Third Person Blank Base Level";
    const Str PLAYER_PREFAB = "Prefabs/Player/" + PLAYER + ".prefab";

    // Levels store layout IDs, so this one never changes.
    constexpr uint64_t HUD_ID = 3141870265917204483ull;

    Level& FreshLevel(const Str& name) {
        // Components are added through the current level, which has to be a loaded one.
        LevelManager::loadedLevels.clear();
        LevelManager::loadedLevels.emplace_back();
        LevelManager::currentLevelIndex = 0;
        LevelManager::loadedLevels[0].name = name;
        return LevelManager::loadedLevels[0];
    }

    // ── The player ──────────────────────────────────────────────────────────

    // `letters` are frames of Sprites/Player/Player: A to G from 8 sides, the rest one picture.
    Str PlayerBook(const Str& name, const std::vector<std::pair<char, float>>& letters, const FlipbookLoopMode mode) {
        std::vector<Frame> frames;
        for (const auto& [letter, tics] : letters) {
            Frame frame;
            frame.seconds = tics / 35.0f;
            for (int side = 0; side < 8; ++side) {
                frame.textures[side] = Str("Sprites/Player/Player/") + letter + (letter <= 'G' ? std::to_string(side) : Str()) + ".png";
                if (!fs::exists(gAssets / frame.textures[side])) Fail("no " + frame.textures[side]);
            }
            frames.push_back(frame);
        }
        return Book("Animations/Player/" + name + ".fpk", frames, mode);
    }

    void MakeThirdPersonPlayer() {
        Level prefab;
        Str error;
        if (!LevelSerialization::LoadPrefabFromFile(gAssets / "Prefabs/Player/Player.prefab", prefab, &error)) { Fail(error); return; }
        LevelManager::ScopedCurrentLevel scope(prefab);
        Entity& e = prefab.entities[0];
        e.name = PLAYER;

        auto* sprite = e.AddComponent<ComponentSprite>();
        sprite->isStatic = false;
        sprite->sideCount = SIDECOUNT_45;
        for (int side = 0; side < 8; ++side) // what the editor shows
            sprite->textureFileNames[side] = "Sprites/Player/Player/E" + std::to_string(side) + ".png";

        auto* flipbook = e.AddComponent<ComponentFlipbook>();
        const auto row = [&](const Str& name, const std::vector<std::pair<char, float>>& letters, const FlipbookLoopMode mode) {
            FlipbookEntry entry;
            entry.id = static_cast<std::uint32_t>(flipbook->flipbooks.size() + 1);
            entry.name = name;
            entry.fileName = PlayerBook(name, letters, mode);
            flipbook->flipbooks.push_back(entry);
            return entry.id;
        };
        // The pictures and most of the times (in tics) are Doom's own player's.
        PlayerAnimations rows;
        rows.idle = row("Idle", {{'E', 10}}, FlipbookLoopMode::Loop);
        rows.walk = row("Walk", {{'A', 7}, {'B', 7}, {'C', 7}, {'D', 7}}, FlipbookLoopMode::Loop);
        rows.run = row("Run", {{'A', 4}, {'B', 4}, {'C', 4}, {'D', 4}}, FlipbookLoopMode::Loop);
        rows.jump = row("Jump", {{'B', 7}}, FlipbookLoopMode::Once);
        rows.fall = row("Fall", {{'D', 7}}, FlipbookLoopMode::Loop);
        // Played by ThirdPersonBody.lua.
        row("Attack", {{'F', 4}, {'E', 6}}, FlipbookLoopMode::Once);
        row("Melee", {{'E', 10}}, FlipbookLoopMode::Once);
        row("Pain", {{'G', 8}}, FlipbookLoopMode::Once);
        // Doom's are 10 tics each, but the Death Screen pauses the game after 1.2 seconds.
        row("Death", {{'H', 5}, {'I', 5}, {'J', 5}, {'K', 5}, {'L', 5}, {'M', 5}}, FlipbookLoopMode::Once);
        row("Dead", {{'N', 10}}, FlipbookLoopMode::Loop);
        flipbook->startWith = rows.idle;
        flipbook->flipbookFileName = flipbook->flipbooks.front().fileName;

        auto* controller = e.GetComponent<ComponentPlayerController>();
        controller->view = PlayerView::THIRD_PERSON;
        controller->bodyFacing = PlayerBodyFacing::CAMERA; // it's a shooter: strafing keeps facing the enemy
        controller->cameraDistance = 128.0f;
        controller->cameraHeight = 20.0f;
        controller->shoulderOffset = 24.0f; // the body stands left of the crosshair, not under it
        controller->animations = rows;

        AddLua(e, "Scripts/Player/ThirdPersonBody");

        // Dying lowers a 1st person view to the floor. Here the camera stays up, to see the body.
        const size_t lowered = std::erase_if(e.dispatches, [](const Dispatch& dispatch) {
            const auto* set = std::get_if<PayloadDispatchEntitySetField>(&dispatch.payload);
            return dispatch.name == "Die" && set != nullptr && set->component == FieldComponent::PLAYER_CONTROLLER && set->field == "eyeHeight";
        });
        if (lowered != 1) Fail("the Player's Die dispatches aren't as expected");
        if (!LevelSerialization::SavePrefabToFile(gAssets / PLAYER_PREFAB, prefab, &error)) Fail(error);
        Prefab::Invalidate(PLAYER_PREFAB);
    }

    // ── The HUD ─────────────────────────────────────────────────────────────

    void MakeHud() {
        const fs::path file = gAssets / "UI Layouts" / (HUD + ".uilayout");
        {
            std::ifstream in(gAssets / "UI Layouts/HUD.uilayout", std::ios::binary);
            json data = json::from_bson(in);
            data["layoutId"] = HUD_ID;
            const std::vector<std::uint8_t> bytes = json::to_bson(data);
            std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        UILayouts::Rescan();
        Level* level = UILayouts::Get(HUD_ID);
        if (level == nullptr) { Fail(HUD + " didn't load"); return; }
        LevelManager::ScopedCurrentLevel scope(*level);
        LayoutB hud{level, HUD_ID};
        const auto named = [&](const Str& name) {
            for (const Entity& e : level->entities) if (e.name == name) return e.id;
            Fail("the HUD has no " + name);
            return INVALID_ID;
        };

        // No hands on the screen. The weapon's flipbook still runs, without a
        // size, because its frames play sounds (the Super Shotgun's reload).
        const ID view = named("Weapon View"), action = named("Action View"), crosshair = named("Crosshair");
        if (gErrors > 0) return;
        level->DestroyEntity(action);
        {
            Entity& e = hud.At(view);
            e.name = "Weapon Sounds (No Picture)";
            auto* ui = e.GetComponent<ComponentUITransform>();
            ui->anchorMin = ui->anchorMax = {0.0f, 0.0f};
            ui->scale = {0.0f, 0.0f};
        }

        // Bigger, and outlined in black: it's over the room, not over a gun.
        {
            Entity& e = hud.At(crosshair);
            auto* sprite = e.GetComponent<ComponentUISprite>();
            sprite->texture = "UI/Pictures/Third Person Crosshair.png";
            sprite->color = {1.0f, 1.0f, 1.0f, 0.9f};
            if (!fs::exists(gAssets / sprite->texture)) Fail("no " + sprite->texture);
            e.GetComponent<ComponentUITransform>()->scale = {34.0f, 34.0f};
        }

        // Which weapon is up, left of the grenades.
        const ID icon = hud.Image("Weapon Icon", D(222, 149), D(280, 166), "");
        auto* sprite = hud.At(icon).GetComponent<ComponentUISprite>();
        sprite->keepAspect = true;
        sprite->fillWhenEmpty = false;
        AddLua(hud.At(icon), "Scripts/UI/WeaponIcon");

        Str error;
        if (!UILayouts::Save(HUD_ID, &error)) Fail(error);
    }

    // ── The level ───────────────────────────────────────────────────────────

    void MakeLevel() {
        Level blank;
        Str error;
        if (!LevelSerialization::LoadLevelFromFile(gAssets / "Levels/Blank Base Level.bson", blank, nullptr, &error)) { Fail(error); return; }
        const UILayouts::Info* oldHud = UILayouts::FindByName("HUD");
        if (oldHud == nullptr || blank.sectors.empty() || blank.walls.empty()) { Fail("Blank Base Level isn't as expected"); return; }

        // The same world settings, music, light and textures.
        Level& level = FreshLevel(LEVEL);
        level.worldSettings = blank.worldSettings;
        level.listenerSettings = blank.listenerSettings;
        level.rendererSettings = blank.rendererSettings;
        level.sky = blank.sky;
        int swapped = 0;
        for (auto& id : level.worldSettings.uiLayouts) if (id == oldHud->id) { id = HUD_ID; ++swapped; }
        if (swapped != 1) Fail("Blank Base Level doesn't use the HUD layout");

        // Twice as wide and deep, so the camera has room behind the player.
        constexpr float SIDE = 512.0f, DEPTH = 1024.0f;
        const auto drawn = MapTopology::ApplyDrawnGeometry(level, {{-SIDE, 0}, {SIDE, 0}, {SIDE, DEPTH}, {-SIDE, DEPTH}, {-SIDE, 0}}, {});
        if (!drawn.success || level.sectors.size() != 1) { Fail("room: " + drawn.message); return; }
        Sector& room = level.sectors[0];
        room.name = blank.sectors[0].name;
        room.light = blank.sectors[0].light;
        room.floors[0].floor = blank.sectors[0].floors[0].floor;
        room.floors[0].ceiling = blank.sectors[0].floors[0].ceiling;
        room.floors[0].ceiling.height = 256.0f;
        for (Wall& wall : level.walls) {
            wall.color = {1, 1, 1, 1};
            wall.top.texture = blank.walls[0].top.texture;
        }
        MapQueries::RebuildSectorRuntimeLinks(level);

        const ID player = Prefab::Instantiate(level, PLAYER_PREFAB);
        if (player == INVALID_ID) { Fail("can't place " + PLAYER); return; }
        level.GetEntity(player)->GetComponent<ComponentTransform>()->position = {0.0f, 0.0f, 256.0f};

        EditorComment comment;
        comment.id = level.nextCommentID++;
        comment.target = EditorCommentTarget::PIN;
        comment.position = {0.0f, 96.0f};
        comment.text = "A CLEAN START IN 3RD PERSON. It already has the Third Person Player and its own interface (the Third Person HUD layout). "
                       "Make a copy of this level in the Asset Browser, draw more sectors from this room and drag in prefabs. Keep rooms at least "
                       "128 high and doorways 96 wide or more: the camera is behind the player and comes closer when a wall is in the way. "
                       "The example levels use the 1st person player, so take them out of Project Settings > Levels before you share your game.";
        level.comments.push_back(std::move(comment));

        if (const Level* prefab = Prefab::Get(PLAYER_PREFAB)) Prefab::RefreshOverrides(level, *level.GetEntity(player), *prefab);
        const fs::path file = gAssets / "Levels" / (LEVEL + ".bson");
        if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) { Fail(error); return; }

        // The world settings as Blank Base Level's file has them. Loading it turned its message
        // style into a project message template, which only this run knows.
        const auto read = [](const fs::path& path) { std::ifstream in(path, std::ios::binary); return json::from_bson(in); };
        json data = read(file);
        json world = read(gAssets / "Levels/Blank Base Level.bson")["levelStats"]["worldSettings"];
        world["uiLayouts"] = data["levelStats"]["worldSettings"]["uiLayouts"];
        data["levelStats"]["worldSettings"] = world;
        const std::vector<std::uint8_t> bytes = json::to_bson(data);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    // After Blank Base Level in Project Settings > Levels. The order of keys in the file stays.
    void ListLevel(const fs::path& projectFile) {
        nlohmann::ordered_json data;
        std::ifstream(projectFile) >> data;
        auto& levels = data["levels"];
        if (std::find(levels.begin(), levels.end(), nlohmann::ordered_json(LEVEL)) != levels.end()) return;
        const auto blank = std::find(levels.begin(), levels.end(), nlohmann::ordered_json("Blank Base Level"));
        levels.insert(blank == levels.end() ? blank : blank + 1, LEVEL);
        std::ofstream(projectFile) << data.dump(4);
    }
}

int main(const int argc, char** argv) {
    if (argc < 2) { std::cout << "usage: thirdperson <template project folder>\n"; return 1; }
    const fs::path project = fs::absolute(argv[1]);
    if (!ProjectManager::LoadProjectMetaData(project / "project.tilky")) return 2;
    gAssets = project / "Assets";
    TagRegistry::LoadFromProjectSettings(project / "ProjectSettings.json");
    GlobalEventVariables::LoadFromProjectSettings(project / "ProjectSettings.json");
    UILayouts::Rescan();

    FreshLevel("Scratch");
    MakeThirdPersonPlayer();
    if (gErrors == 0) MakeHud();
    if (gErrors == 0) MakeLevel();
    if (gErrors == 0) ListLevel(project / "project.tilky");
    std::cout << (gErrors == 0 ? "OK\n" : "FAILED\n");
    return gErrors == 0 ? 0 : 3;
}
