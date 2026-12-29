// Adds the "Third Person Test" level to a project that has the kit's art: a
// player with every Player Controller animation filled in, its flipbooks
// (Animations/Player) and a script that switches the view with 1, 2 and 3.
// Nothing that is already there is overwritten.
//
// Build: python -I ../gen/build.py <build dir> <build dir>/tplevel.exe ThirdPersonLevel.cpp
// Run:   tplevel <project.tilky> [extra player script, e.g. Scripts/Test/ThirdPersonTest]
#include "Kit.hpp"

namespace {
    const Str LEVEL = "Third Person Test";
    const Str SCRIPT = "Scripts/Tests/Third Person Keys";

    struct Box {
        Str name;
        float x0, z0, x1, z1, floor, ceiling;
        Str wall = "Textures/Brick/BRICK1.png";
        Str flat = "Textures/Floors/FLOOR4_8.png";
    };

    SurfaceTexture Tex(const Str& path) {
        if (!fs::exists(gAssets / path)) Fail("no " + path);
        SurfaceTexture texture;
        TextureFrame frame;
        frame.texture = path;
        texture.frames.push_back(frame);
        return texture;
    }

    // `letters` are the frames of Sprites/Player/<folder>, each seen from 8 sides.
    Str MakeBook(const Str& name, const Str& folder, const Str& letters, const float seconds, const FlipbookLoopMode mode) {
        const Str reference = "Animations/Player/" + name + ".fpk";
        if (fs::exists(gAssets / reference)) { std::cout << "kept " << reference << "\n"; return reference; }

        FlipbookAsset book;
        book.loopMode = mode;
        for (const char letter : letters) {
            FlipbookFrame frame;
            frame.name = book.MakeUniqueFrameName();
            frame.duration = seconds;
            for (int side = 0; side < 8; ++side) {
                frame.textures[side] = "Sprites/Player/" + folder + "/" + letter + std::to_string(side) + ".png";
                if (!fs::exists(gAssets / frame.textures[side])) Fail("no " + frame.textures[side]);
            }
            book.frames.push_back(frame);
        }

        Str error;
        fs::create_directories((gAssets / reference).parent_path());
        if (!FlipbookIO::Save(gAssets / reference, book, &error)) Fail(error);
        return reference;
    }

    void Build(Level& level) {
        // Inner ones after the hall they are in.
        const std::vector<Box> boxes = {
            {"Hall", -512, -512, 512, 512, 0, 256},
            {"Narrow Corridor", -48, -1024, 48, -512, 0, 96, "Textures/Metal/METAL2.png"},
            {"Crouch Tunnel", 512, -32, 768, 32, 0, 40, "Textures/Metal/METAL2.png"},
            {"Side Room", 768, -192, 1152, 192, 0, 128},
            {"Step 1", -96, 192, 96, 240, 16, 256, "Textures/Steps/STEP1.png"},
            {"Step 2", -96, 240, 96, 288, 32, 256, "Textures/Steps/STEP1.png"},
            {"Step 3", -96, 288, 96, 336, 48, 256, "Textures/Steps/STEP1.png"},
            {"Ledge", -96, 336, 96, 448, 64, 256, "Textures/Brick/BRICK5.png"},
            {"Pillar", -320, -64, -256, 0, 256, 256, "Textures/Brick/BRICK5.png"},
        };
        for (const Box& box : boxes) {
            const auto result = MapTopology::ApplyDrawnGeometry(
                level, {{box.x0, box.z0}, {box.x1, box.z0}, {box.x1, box.z1}, {box.x0, box.z1}, {box.x0, box.z0}}, {});
            if (!result.success) Fail(box.name + ": " + result.message);
        }

        std::map<ID, const Box*> byID;
        for (const Box& box : boxes) {
            const int index = MapQueries::FindSectorContainingPoint(level.sectors, {box.x0 + 0.5f, box.z0 + 0.5f}, -1);
            if (index < 0) { Fail("no sector for " + box.name); continue; }
            Sector& sector = level.sectors[index];
            byID[sector.id] = &box;
            sector.name = box.name;
            sector.light = {210.0f, 210.0f, 210.0f};
            sector.floors[0].floor.height = box.floor;
            sector.floors[0].floor.texture = Tex(box.flat);
            sector.floors[0].ceiling.height = box.ceiling;
            sector.floors[0].ceiling.texture = Tex("Textures/Ceilings/CEIL5_1.png");
        }
        for (Wall& wall : level.walls) {
            const auto front = byID.find(wall.frontSector), back = byID.find(wall.backSector);
            const Box* a = front != byID.end() ? front->second : nullptr;
            const Box* b = back != byID.end() ? back->second : nullptr;
            if (a == nullptr || b == nullptr) {
                if (a != nullptr || b != nullptr) wall.top.texture = Tex((a != nullptr ? a : b)->wall);
                continue;
            }
            wall.top.texture = Tex((a->ceiling > b->ceiling ? a : b)->wall);
            wall.bottom.texture = Tex((a->floor > b->floor ? a : b)->wall);
        }
        MapQueries::RebuildSectorRuntimeLinks(level);
    }

    void MakeSwitch(Level& level) {
        const ID id = level.CreateEntity(false);
        Entity& e = *level.GetEntity(id);
        e.name = "Switch";
        auto* transform = e.GetComponent<ComponentTransform>();
        transform->SetPosition({200.0f, 0.0f, 511.0f});
        transform->rotation = Quaternion::FromEulerDegrees(0.0f, 180.0f, 0.0f);

        const Str off = "Sprites/Switch Plates/Panel Lever Off.png", on = "Sprites/Switch Plates/Panel Lever On.png";
        auto* sprite = e.AddComponent<ComponentSprite>();
        sprite->isStatic = true;
        sprite->offset.y = 24.0f;
        sprite->textureFileNames.fill(off);
        auto* collider = e.AddComponent<ComponentCollider>();
        collider->type = COLLIDERTYPE_BOX;
        collider->isTrigger = true;
        collider->scale = {32.0f, 72.0f, 16.0f};

        PayloadReceiveRay use;
        use.rayType = RayType::INTERACT;
        use.filter = Only("Player");
        e.events.push_back(Ev(use, {Self("Press")}));
        PayloadDispatchEntitySetSprite pressed;
        pressed.textures.fill(on);
        e.dispatches.push_back(Dp("Press", pressed));
        e.dispatches.push_back(Dp("Press", Play("World/switch on")));
    }

    void MakePlayer(Level& level, const Str& extraScript) {
        const ID id = level.CreateEntity(false);
        level.GetEntity(id)->name = "Player";
        level.GetEntity(id)->tagIds = {Tag("Player")};
        level.GetEntity(id)->GetComponent<ComponentTransform>()->SetPosition({0.0f, 0.0f, -300.0f});

        Entity& e = *level.GetEntity(id);
        level.ActivateCamera(*e.AddComponent<ComponentCamera>());
        AddCapsule(level, e, 16.0f, 56.0f)->stepSize = 24.0f;
        e.AddComponent<ComponentRigidbody>();
        auto* sprite = e.AddComponent<ComponentSprite>();
        sprite->sideCount = SIDECOUNT_45;
        for (int side = 0; side < 8; ++side) // what the editor shows
            sprite->textureFileNames[side] = "Sprites/Player/Player/E" + std::to_string(side) + ".png";

        // Attack isn't one of the controller's: it's for a script (or a
        // dispatch) to play, and the controller lets it finish.
        auto* flipbook = e.AddComponent<ComponentFlipbook>();
        const auto row = [&](const Str& name, const Str& folder, const Str& letters, const float seconds, const FlipbookLoopMode mode) {
            FlipbookEntry entry;
            entry.id = static_cast<std::uint32_t>(flipbook->flipbooks.size() + 1);
            entry.name = name;
            entry.fileName = MakeBook(name, folder, letters, seconds, mode);
            flipbook->flipbooks.push_back(entry);
            return entry.id;
        };
        const Str standing = "Player", crouching = "Player Crouching";
        PlayerAnimations rows;
        rows.idle = row("Idle", standing, "E", 0.2f, FlipbookLoopMode::Loop);
        rows.walk = row("Walk", standing, "ABCD", 0.2f, FlipbookLoopMode::Loop);
        rows.run = row("Run", standing, "ABCD", 0.114f, FlipbookLoopMode::Loop); // Doom's 4 tics
        rows.crouch = row("Crouch", crouching, "E", 0.2f, FlipbookLoopMode::Loop);
        rows.crouchWalk = row("Crouch Walk", crouching, "ABCD", 0.2f, FlipbookLoopMode::Loop);
        rows.jump = row("Jump", standing, "B", 0.2f, FlipbookLoopMode::Once);
        rows.fall = row("Fall", standing, "D", 0.2f, FlipbookLoopMode::Loop);
        rows.interact = row("Interact", standing, "GEG", 0.15f, FlipbookLoopMode::Once);
        row("Attack", standing, "EFEFE", 0.1f, FlipbookLoopMode::Once);
        flipbook->startWith = rows.idle;
        flipbook->flipbookFileName = flipbook->flipbooks.front().fileName;

        auto* controller = e.AddComponent<ComponentPlayerController>();
        level.ActivatePlayerController(*controller);
        controller->view = PlayerView::THIRD_PERSON;
        controller->canCrouch = true;
        controller->animations = rows;

        AddLua(e, SCRIPT);
        if (!extraScript.empty()) AddLua(e, extraScript);

        PayloadDispatchShowMessage message;
        message.text = "1: 1st person   2: 3rd person, faces the camera   3: 3rd person, faces its movement\n"
                       "WASD move, Shift walks, Space jumps, Ctrl crouches, E uses the switch, left mouse attacks";
        message.duration = 12.0f;
        message.overrideDuration = true;
        level.GetEntity(id)->events.push_back(Ev(PayloadOnStart{}, {Self("Help")}));
        level.GetEntity(id)->dispatches.push_back(Dp("Help", message));
    }
}

int main(const int argc, char** argv) {
    if (argc < 2 || !ProjectManager::LoadProjectMetaData(argv[1])) return 2;
    gAssets = ProjectManager::GetAssetsPath();
    const fs::path settings = fs::path(argv[1]).parent_path() / "ProjectSettings.json";
    TagRegistry::LoadFromProjectSettings(settings);
    GlobalEventVariables::LoadFromProjectSettings(settings);

    const fs::path file = gAssets / "Levels" / (LEVEL + ".bson");
    const fs::path script = gAssets / (SCRIPT + ".lua");
    if (fs::exists(file) || fs::exists(script)) { std::cout << LEVEL << " is already there\n"; return 1; }

    // Components are added through the current level, which has to be a loaded one.
    LevelManager::loadedLevels.clear();
    LevelManager::loadedLevels.emplace_back();
    LevelManager::currentLevelIndex = 0;
    Level& level = LevelManager::CurrentLevel();
    level.name = LEVEL;
    Build(level);
    MakeSwitch(level);
    MakePlayer(level, argc > 2 ? argv[2] : "");
    if (gErrors > 0) return 3;

    fs::create_directories(script.parent_path());
    std::ofstream(script) << R"(-- Switches the Player Controller's view while playing.
-- 1: 1st person. 2: 3rd person, the body faces the camera. 3: 3rd person, it faces where it walks.
-- Left mouse plays the Attack flipbook, which the controller lets finish.

function Update()
    local player = entity.playerController

    if Input.GetKeyDown(Key.Alpha1) then
        player.view = PlayerView.FirstPerson
    elseif Input.GetKeyDown(Key.Alpha2) then
        player.view = PlayerView.ThirdPerson
        player.bodyFacing = PlayerBodyFacing.Camera
    elseif Input.GetKeyDown(Key.Alpha3) then
        player.view = PlayerView.ThirdPerson
        player.bodyFacing = PlayerBodyFacing.Movement
    end

    if Input.GetMouseButtonDown(0) then entity.flipbook:Play("Attack", true) end
end
)";

    Str error;
    if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) { std::cout << error << "\n"; return 4; }
    std::cout << "OK " << file.string() << "\n";
    return 0;
}
