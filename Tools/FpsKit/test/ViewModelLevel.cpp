// Adds the "View Model Test" level to a project that has the kit's art: a
// player with a Camera Entity that holds a gun (Models/View Model Test, made
// here) with Draw As View Model on, HUD behind and in front of it, and a
// script that switches its settings with 1 to 4.
// Nothing that is already there is overwritten.
//
// Build: python -I ../gen/build.py <build dir> <build dir>/vmlevel.exe ViewModelLevel.cpp
// Run:   vmlevel <project.tilky> [extra gun script, e.g. Scripts/Test/ViewModelTest]
#include "Kit.hpp"

#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"

namespace {
    const Str LEVEL = "View Model Test";
    const Str SCRIPT = "Scripts/Tests/View Model Keys";
    const Str MODEL = "Models/View Model Test/Test Gun.obj";
    constexpr float GUN_SCALE = 0.4f; // 25.6 units long

    struct Room {
        Str name;
        float x0, z0, x1, z1, ceiling, light;
        Str wall = "Textures/Brick/BRICK1.png";
    };

    SurfaceTexture Tex(const Str& path) {
        if (!fs::exists(gAssets / path)) Fail("no " + path);
        SurfaceTexture texture;
        TextureFrame frame;
        frame.texture = path;
        texture.frames.push_back(frame);
        return texture;
    }

    void Build(Level& level) {
        const std::vector<Room> rooms = {
            {"Bright Hall", -384, -384, 384, 384, 192, 220},
            {"Narrow Corridor", -40, 384, 40, 768, 96, 150, "Textures/Metal/METAL2.png"},
            {"Dark Room", -256, 768, 256, 1152, 128, 60},
        };
        for (const Room& room : rooms) {
            const auto result = MapTopology::ApplyDrawnGeometry(
                level, {{room.x0, room.z0}, {room.x1, room.z0}, {room.x1, room.z1}, {room.x0, room.z1}, {room.x0, room.z0}}, {});
            if (!result.success) Fail(room.name + ": " + result.message);
        }

        std::map<ID, const Room*> byID;
        for (const Room& room : rooms) {
            const int index = MapQueries::FindSectorContainingPoint(level.sectors, {room.x0 + 0.5f, room.z0 + 0.5f}, -1);
            if (index < 0) { Fail("no sector for " + room.name); continue; }
            Sector& sector = level.sectors[index];
            byID[sector.id] = &room;
            sector.name = room.name;
            sector.light = {room.light, room.light, room.light};
            sector.floors[0].floor.height = 0.0f;
            sector.floors[0].floor.texture = Tex("Textures/Floors/FLOOR4_8.png");
            sector.floors[0].ceiling.height = room.ceiling;
            sector.floors[0].ceiling.texture = Tex("Textures/Ceilings/CEIL5_1.png");
        }
        for (Wall& wall : level.walls) {
            const auto front = byID.find(wall.frontSector), back = byID.find(wall.backSector);
            const Room* a = front != byID.end() ? front->second : nullptr;
            const Room* b = back != byID.end() ? back->second : nullptr;
            const Room* taller = a == nullptr ? b : b == nullptr || a->ceiling > b->ceiling ? a : b;
            if (taller != nullptr) wall.top.texture = Tex(taller->wall);
        }
        MapQueries::RebuildSectorRuntimeLinks(level);
    }

    void MakeLight(Level& level, const Str& name, const Vector3& position, const Vector3& color) {
        const ID id = level.CreateEntity(false);
        level.GetEntity(id)->name = name;
        level.GetEntity(id)->GetComponent<ComponentTransform>()->SetPosition(position);
        auto* light = level.GetEntity(id)->AddComponent<ComponentLight>();
        light->color = color;
        light->range = 200.0f;
    }

    // Boxes: a barrel, a body, a grip, a sight and two fists.
    void WriteGun() {
        struct Box { const char* material; Vector3 low, high; };
        const Box boxes[] = {
            {"steel", {-0.05f, 0.18f, 0.10f}, {0.05f, 0.28f, 1.00f}},
            {"wood", {-0.07f, 0.10f, -0.35f}, {0.07f, 0.30f, 0.25f}},
            {"wood", {-0.05f, -0.25f, -0.30f}, {0.05f, 0.12f, -0.12f}},
            {"sight", {-0.015f, 0.28f, 0.90f}, {0.015f, 0.34f, 0.96f}},
            {"skin", {-0.10f, -0.22f, -0.33f}, {0.10f, 0.02f, -0.09f}},
            {"skin", {-0.10f, 0.05f, 0.35f}, {0.10f, 0.17f, 0.55f}},
        };
        // Corner c of a box takes `high` for x, y, z by its bits 1, 2, 4.
        constexpr int FACES[6][4] = {{4, 5, 7, 6}, {1, 0, 2, 3}, {5, 1, 3, 7}, {0, 4, 6, 2}, {6, 7, 3, 2}, {0, 1, 5, 4}};

        const fs::path file = gAssets / MODEL;
        fs::create_directories(file.parent_path());
        std::ofstream obj(file), mtl(fs::path(file).replace_extension(".mtl"));
        mtl << "newmtl steel\nKd 0.45 0.5 0.6\nnewmtl wood\nKd 0.5 0.27 0.1\nnewmtl sight\nKd 1 0.9 0.1\nnewmtl skin\nKd 0.9 0.65 0.5\n";
        obj << "mtllib Test Gun.mtl\n"
               "vn 0 0 1\nvn 0 0 -1\nvn 1 0 0\nvn -1 0 0\nvn 0 1 0\nvn 0 -1 0\n";
        int first = 1;
        for (const Box& box : boxes) {
            for (int c = 0; c < 8; ++c)
                obj << "v " << (c & 1 ? box.high.x : box.low.x) << " " << (c & 2 ? box.high.y : box.low.y) << " "
                    << (c & 4 ? box.high.z : box.low.z) << "\n";
            obj << "usemtl " << box.material << "\n";
            for (int face = 0; face < 6; ++face) {
                obj << "f";
                for (const int corner : FACES[face]) obj << " " << first + corner << "//" << face + 1;
                obj << "\n";
            }
            first += 8;
        }
    }

    ID MakeUI(Level& level, const Str& name, const Vector2 low, const Vector2 high) {
        const ID id = level.CreateEntity(true);
        level.GetEntity(id)->name = name;
        auto* transform = level.ui_transforms.Get(id);
        transform->anchorMin = low;
        transform->anchorMax = high;
        transform->position = {0.0f, 0.0f};
        transform->scale = {0.0f, 0.0f}; // exactly between the anchors
        return id;
    }

    void MakeHud(Level& level) {
        const auto bar = [&](const Str& name, const Str& words, const float top, const Vector4& color, const int order) {
            const ID back = MakeUI(level, name, {0.0f, top}, {1.0f, top + 0.08f});
            auto* sprite = level.GetEntity(back)->AddComponent<ComponentUISprite>();
            sprite->color = color;
            sprite->drawOrder = order;
            auto* text = level.GetEntity(back)->AddComponent<ComponentUIText>();
            text->text = words;
            text->fontSize = 28.0f;
            text->drawOrder = order;
        };
        bar("HUD Behind", "Draw Order 0: behind the gun", 0.92f, {0.6f, 0.1f, 0.1f, 1.0f}, 0);
        bar("HUD In Front", "Draw Order 10: in front of the gun", 0.72f, {0.1f, 0.4f, 0.15f, 0.7f}, 10);

        const ID dot = MakeUI(level, "Crosshair", {0.4985f, 0.4975f}, {0.5015f, 0.5025f});
        level.GetEntity(dot)->AddComponent<ComponentUISprite>()->drawOrder = 10;
    }

    void MakePlayer(Level& level, const Str& extraScript) {
        const ID id = level.CreateEntity(false);
        level.GetEntity(id)->name = "Player";
        level.GetEntity(id)->tagIds = {Tag("Player")};
        level.GetEntity(id)->GetComponent<ComponentTransform>()->SetPosition({0.0f, 0.0f, -200.0f});

        Entity& player = *level.GetEntity(id);
        AddCapsule(level, player, 16.0f, 56.0f)->stepSize = 24.0f;
        player.AddComponent<ComponentRigidbody>();
        auto* controller = player.AddComponent<ComponentPlayerController>();
        level.ActivatePlayerController(*controller);

        const ID cameraID = PlayerCamera::CreateCameraEntity(level, id, controller->instanceID, "Camera");
        if (cameraID == INVALID_ENTITY_ID) { Fail("no camera entity"); return; }
        ComponentCamera& camera = *level.cameras.Get(cameraID);
        camera.viewModelFov = 55.0f;
        level.ActivateCamera(camera);

        // The player faces +z, so its right is -x.
        const Vector3 eye = level.transforms.Get(cameraID)->position;
        const ID gunID = level.CreateEntity(false);
        level.GetEntity(gunID)->name = "Gun";
        auto* gun = level.transforms.Get(gunID);
        gun->SetPosition(eye + Vector3{-9.0f, -14.0f, 24.0f});
        gun->scale = {GUN_SCALE, GUN_SCALE, GUN_SCALE};
        auto* model = level.GetEntity(gunID)->AddComponent<ComponentModel>();
        model->fileName = MODEL;
        model->drawAsViewModel = true;
        level.floorSnapOff.insert(gunID);
        level.SetEntityParent(gunID, cameraID, true);

        // The end of the barrel, in the model fitted to 64 units.
        const ID muzzleID = level.CreateEntity(false);
        level.GetEntity(muzzleID)->name = "Muzzle";
        level.transforms.Get(muzzleID)->SetPosition(level.transforms.Get(gunID)->position + Vector3{0.0f, 22.8f, 32.0f} * GUN_SCALE);
        level.floorSnapOff.insert(muzzleID);
        level.SetEntityParent(muzzleID, gunID, true);

        AddLua(*level.GetEntity(gunID), SCRIPT);
        if (!extraScript.empty()) AddLua(*level.GetEntity(gunID), extraScript);

        const ID shotID = level.CreateEntity(false);
        level.GetEntity(shotID)->name = "Shot";
        level.transforms.Get(shotID)->SetPosition({0.0f, 40.0f, 0.0f});
        level.transforms.Get(shotID)->scale = {0.05f, 0.05f, 0.05f};
        level.floorSnapOff.insert(shotID);
        level.GetEntity(shotID)->AddComponent<ComponentModel>()->fileName = MODEL;

        PayloadDispatchShowMessage message;
        message.text = "1: Draw As View Model on and off (walk into a wall to compare)   2: View Model FOV\n"
                       "3: View Model Draw Order   4: post shader   Left mouse: shoot from the muzzle";
        message.duration = 15.0f;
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
    for (const fs::path& made : {file, script, gAssets / MODEL})
        if (fs::exists(made)) { std::cout << made.string() << " is already there\n"; return 1; }

    // Components are added through the current level, which has to be a loaded one.
    LevelManager::loadedLevels.clear();
    LevelManager::loadedLevels.emplace_back();
    LevelManager::currentLevelIndex = 0;
    Level& level = LevelManager::CurrentLevel();
    level.name = LEVEL;
    Build(level);
    MakeLight(level, "Red Light", {-250.0f, 60.0f, 150.0f}, {1.0f, 0.15f, 0.1f});
    MakeLight(level, "Blue Light", {0.0f, 60.0f, 1000.0f}, {0.2f, 0.4f, 1.0f});
    MakeHud(level);
    MakePlayer(level, argc > 2 ? argv[2] : "");
    if (gErrors > 0) return 3;

    WriteGun();
    fs::create_directories(script.parent_path());
    std::ofstream(script) << R"(-- Tries the view model settings while playing. This script is on the gun.
-- 1: Draw As View Model on and off. 2: View Model FOV. 3: in front of or behind the red bar.
-- 4: a post shader on and off. Left mouse: a shot that starts at the muzzle.

local SHADER = "Shaders/Invulnerability.glsl"
local SPEED = 1200

local camera, muzzle, shot
local shaderOn = false
local target = nil

function Start()
    camera = entity:GetParent().camera
    muzzle = entity:GetChildren()[1]
    shot = Game.FindEntity("Shot")
    shot.enabled = false
end

function Update()
    if Input.GetKeyDown(Key.Alpha1) then
        entity.model.drawAsViewModel = not entity.model.drawAsViewModel
    elseif Input.GetKeyDown(Key.Alpha2) then
        -- 40, 55, 90, 40...
        local fov = camera.viewModelFov
        camera.viewModelFov = fov < 50 and 55 or fov < 80 and 90 or 40
    elseif Input.GetKeyDown(Key.Alpha3) then
        camera.viewModelDrawOrder = camera.viewModelDrawOrder > 0 and -1 or 1
    elseif Input.GetKeyDown(Key.Alpha4) then
        shaderOn = not shaderOn
        if shaderOn then Renderer.AddPostShader(SHADER) else Renderer.RemovePostShader(SHADER) end
    end

    if Input.GetMouseButtonDown(0) then
        local from = muzzle.transform.position
        -- Where the muzzle shows on screen, as a place in the world.
        if entity.model.drawAsViewModel then from = camera:ViewModelToWorld(from) end

        local hit = camera:Raycast(4000, true)
        target = hit and hit.position or nil
        shot.enabled = target ~= nil
        shot.transform.position = from
        if target then shot.transform:LookAt(target) end
    end

    if target then
        local place = shot.transform.position
        local left = mathT.Vector3Distance(place, target)
        local step = SPEED * GameTime.deltaTime
        if left <= step then
            shot.enabled = false
            target = nil
        else
            shot.transform.position = place + (target - place) * (step / left)
        end
    end
end
)";

    Str error;
    if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) { std::cout << error << "\n"; return 4; }
    std::cout << "OK " << file.string() << "\n";
    return 0;
}
