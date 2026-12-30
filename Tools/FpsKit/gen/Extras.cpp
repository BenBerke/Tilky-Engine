// Adds the kit's Extras to a finished template: everything in Assets/Extras that goes
// further than Doom (people to talk to, arenas, a modern player, breakable things...),
// two base levels and a gallery of it all. Nothing outside Assets/Extras is changed,
// except that ProjectSettings.json gets four event variables. Run it after
// ThirdPerson.cpp, and again whenever the Player or Pistol prefab changes.
// Everything here is in Doom units. It overwrites only the files it makes; the scripts
// (Extras/Scripts) are written by hand and the art comes from extras_art.py.
//
// Build: python -I build.py <build dir> <build dir>/extras.exe Extras.cpp
// Run:   extras <template project folder> <art_manifest.json from manifest.py>
//        extras <project folder> --settings       only adds the event variables
#include "Kit.hpp"
#include "Prefabs.hpp"
#include "Layouts.hpp"
#include "Levels.hpp"

namespace {
    const Str P = "Extras/Prefabs/", S = "Extras/Scripts/", ART = "Extras/Art/", BOOKS = "Extras/Animations/";
    constexpr EventVariableID GLOBAL_BIT = 0x80000000u;

    // ── Settings ──

    // IDs never change: levels and prefabs store them.
    void AddSettings(const fs::path& file) {
        nlohmann::ordered_json data;
        Str before;
        {
            std::ifstream in(file, std::ios::binary);
            before.assign(std::istreambuf_iterator<char>(in), {});
            data = nlohmann::ordered_json::parse(before);
        }
        const std::vector<std::tuple<std::uint32_t, Str, float>> ours = {{52, "Money", 0}, {53, "Magazine", 12}, {54, "HasServicePistol", 1},
            {55, "SpareAmmo", -1}}; // the base kit's own: what a weapon with a Magazine Size has left to load
        auto& variables = data["eventVariables"];
        for (const auto& [number, name, value] : ours) {
            bool found = false;
            for (const auto& each : variables) {
                const bool sameName = each["name"] == name, sameId = each["id"] == (GLOBAL_BIT | number);
                if (sameName != sameId) { Fail("event variable " + name + " clashes with one the project has"); return; }
                found = found || sameName;
            }
            if (!found) variables.push_back({{"id", GLOBAL_BIT | number}, {"name", name}, {"value", value}});
        }
        data["nextEventVariableId"] = std::max<std::uint32_t>(data["nextEventVariableId"].get<std::uint32_t>(), 56);
        Str text = data.dump(4);
        if (before.ends_with('\n')) text += '\n';
        if (before.find("\r\n") != Str::npos) { // keep the file's own line ends
            Str windows;
            for (const char c : text) { if (c == '\n') windows += '\r'; windows += c; }
            text = windows;
        }
        std::ofstream(file, std::ios::binary) << text;
    }

    // ── Pieces ──

    ScriptValue List(std::vector<ScriptValue> values) {
        ScriptListValue list;
        for (ScriptValue& value : values) list.items.push_back({std::move(value)});
        return list;
    }
    ScriptValue Lines(const std::vector<Str>& lines) {
        std::vector<ScriptValue> values(lines.begin(), lines.end());
        return List(values);
    }
    ScriptValue Prefabs(const std::vector<Str>& names) {
        std::vector<ScriptValue> values;
        for (const Str& name : names) {
            if (!fs::exists(gAssets / ("Prefabs/" + name + ".prefab"))) Fail("no prefab " + name);
            values.push_back(PrefabRef("Prefabs/" + name + ".prefab"));
        }
        return List(values);
    }
    ScriptValue Ref(const ID id) { return EntityRefValue{id, {}}; }

    Str Make(const Str& name, const std::function<void(Level&, Entity&)>& fill) {
        return MakePrefab(P + name + ".prefab", false, [&](Level& level, Entity& e) {
            e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
            fill(level, e);
        });
    }
    ComponentCollider* Capsule(Entity& e, const float radius, const float height, const bool trigger = false) {
        auto* collider = e.AddComponent<ComponentCollider>();
        collider->type = COLLIDERTYPE_CAPSULE;
        collider->scale = {radius, height, radius};
        collider->isTrigger = trigger;
        return collider;
    }
    ComponentCollider* Box(Entity& e, const Vector3 size, const bool trigger = false) {
        auto* collider = e.AddComponent<ComponentCollider>();
        collider->type = COLLIDERTYPE_BOX;
        collider->scale = size;
        collider->isTrigger = trigger;
        return collider;
    }
    void Body(Entity& e, const bool isStatic) { e.AddComponent<ComponentRigidbody>()->isStatic = isStatic; }
    void Picture(Entity& e, const Str& picture, const bool faces = true) {
        auto* sprite = e.AddComponent<ComponentSprite>();
        sprite->sideCount = SIDECOUNT_SINGLE;
        sprite->isStatic = !faces;
        sprite->textureFileNames[0] = picture;
        if (!fs::exists(gAssets / picture)) Fail("no " + picture);
    }
    ComponentScript& Script(Entity& e, const Str& name) {
        if (!fs::exists(gAssets / (S + name + ".lua"))) Fail("no script " + name);
        return AddLua(e, S + name);
    }
    // Use on the entity calls a public function of its script.
    void OnUse(Entity& e, const Str& function) {
        PayloadReceiveRay use;
        use.rayType = RayType::INTERACT;
        use.filter = Only("Player");
        e.events.push_back(Ev(use, {Self("Use")}));
        e.dispatches.push_back(Dp("Use", PayloadDispatchEntityCallFunction{function}));
    }
    // Things that can be hurt have a Monster AI that does nothing else, as the kit's barrel has.
    ComponentMonsterAI* Health(Entity& e, const float health, const Str& deathFunction) {
        auto* ai = e.AddComponent<ComponentMonsterAI>();
        ai->health = health;
        ai->painChance = 0.0f;
        ai->sightFov = 0.0f;
        ai->sightRange = 0.01f;
        ai->nearRange = 0.0f;
        ai->hasMelee = ai->hasMissile = ai->hearing = ai->infights = ai->drivePathfinder = false;
        e.events.push_back(Ev(PayloadMonsterDied{}, {Self("Died")}));
        e.dispatches.push_back(Dp("Died", PayloadDispatchEntityCallFunction{deathFunction}));
        return ai;
    }

    // ── People ──

    Str PersonBook(const Str& name, const Str& letters, const float tics, const FlipbookLoopMode mode) {
        std::vector<Frame> frames;
        for (const char letter : letters) {
            Frame frame;
            frame.seconds = tics / 35.0f;
            for (int side = 0; side < 8; ++side)
                frame.textures[side] = Str("Sprites/Player/Player/") + letter + (letter <= 'G' ? std::to_string(side) : Str()) + ".png";
            frames.push_back(frame);
        }
        return Book(BOOKS + name + ".fpk", frames, mode);
    }

    void Person(Entity& e, const Vector4 color) {
        auto* sprite = e.AddComponent<ComponentSprite>();
        sprite->isStatic = false;
        sprite->sideCount = SIDECOUNT_45;
        sprite->color = color;
        for (int side = 0; side < 8; ++side) sprite->textureFileNames[side] = "Sprites/Player/Player/E" + std::to_string(side) + ".png";
        Capsule(e, 16, 56);
        // Only Use notices this one: in 3rd person the crosshair passes over a head.
        Capsule(e, 32, 96, true);
        e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
    }

    void MakePeople() {
        const Str stand = PersonBook("Stand", "E", 10, FlipbookLoopMode::Loop), walk = PersonBook("Walk", "ABCD", 6, FlipbookLoopMode::Loop);
        const Str shoot = PersonBook("Shoot", "FE", 5, FlipbookLoopMode::Once), die = PersonBook("Die", "HIJKLMN", 5, FlipbookLoopMode::Once);

        Make("People/Talking Marine", [&](Level&, Entity& e) {
            Person(e, {0.75f, 0.9f, 1.0f, 1.0f});
            OnUse(e, "Talk");
            auto& v = Script(e, "Story/Conversation").publicValues;
            v["speaker"] = Str("Marine");
            v["portrait"] = AssetRef("UI/Faces/STFST01.png");
            v["lines"] = Lines({"You made it! I didn't expect to see anyone else alive down here.",
                                "What do you need?",
                                "> What happened here? -> story",
                                "> Anything I should know? -> hint",
                                "> Never mind.",
                                "# story", "The gate opened, and things came out of it. That was three days ago.", "We are all that is left.",
                                "= short",
                                "# hint", "Shoot the crates. Somebody packed them with ammo.", "= short",
                                "# short", "Still here? Watch your step out there."});
        });

        Make("People/Shopkeeper", [&](Level&, Entity& e) {
            Person(e, {1.0f, 0.8f, 0.45f, 1.0f});
            OnUse(e, "Talk");
            auto& v = Script(e, "Story/Conversation").publicValues;
            v["speaker"] = Str("Shopkeeper");
            v["portrait"] = AssetRef("UI/Faces/STFEVL0.png");
            v["showMoney"] = true;
            v["items"] = Prefabs({"Pickups/Health/Medikit", "Pickups/Ammo/Ammo Box", "Weapons/Pickups/Shotgun"});
            v["lines"] = Lines({"Everything has a price. What will it be?",
                                "> Medikit, $25 -> medikit", "> Box of bullets, $30 -> bullets", "> Shotgun, $100 -> shotgun", "> Nothing.",
                                "# medikit", "$ 25 -> poor", "+ Medikit", "-> thanks",
                                "# bullets", "$ 30 -> poor", "+ Ammo Box", "-> thanks",
                                "# shotgun", "$ 100 -> poor", "+ Shotgun", "-> thanks",
                                "# thanks", "A pleasure. Come back alive.",
                                "# poor", "You can't pay for that. Come back with more money."});
        });

        Make("People/Wounded Marine", [&](Level&, Entity& e) {
            Person(e, {1.0f, 0.62f, 0.58f, 1.0f});
            OnUse(e, "Talk");
            auto& v = Script(e, "Story/Conversation").publicValues;
            v["speaker"] = Str("Wounded Marine");
            v["portrait"] = AssetRef("UI/Faces/STFST41.png");
            v["items"] = Prefabs({"Weapons/Pickups/Shotgun"});
            v["lines"] = Lines({"I'm not going anywhere... Take my shotgun. You need it more than I do.", "+ Shotgun", "= after",
                                "# after", "Make them pay for this."});
        });

        Make("People/Patrolling Marine", [&](Level&, Entity& e) {
            Person(e, {0.65f, 1.0f, 0.7f, 1.0f});
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FREE;
            Body(e, false);
            e.AddComponent<ComponentFlipbook>()->flipbookFileName = stand;
            auto* pathfinder = e.AddComponent<ComponentPathfinder>();
            pathfinder->speed = 90.0f;
            OnUse(e, "Talk");
            auto& patrol = Script(e, "Story/Patrol").publicValues;
            patrol["stops"] = List({Vector3{160, 0, 0}, Vector3{0, 0, 0}});
            patrol["walkFlipbook"] = AssetRef(walk);
            patrol["standFlipbook"] = AssetRef(stand);
            auto& v = Script(e, "Story/Conversation").publicValues;
            v["speaker"] = Str("Guard");
            v["portrait"] = AssetRef("UI/Faces/STFTL00.png");
            v["lines"] = Lines({"All quiet on my round. Keep moving."});
        });

        Make("People/Companion", [&](Level&, Entity& e) {
            Person(e, {0.6f, 0.75f, 1.0f, 1.0f});
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FREE;
            e.tagIds = {Tag("Bleeds")};
            Body(e, false);
            e.AddComponent<ComponentFlipbook>()->flipbookFileName = stand;
            auto* pathfinder = e.AddComponent<ComponentPathfinder>();
            pathfinder->input = PathfinderInput::ENTITY;
            pathfinder->speed = 260.0f;
            pathfinder->range = 112.0f;
            pathfinder->SetFlag(ComponentPathfinder::IS_RANGED_ENTITY, true);
            pathfinder->SetFlag(ComponentPathfinder::KEEP_MOVING_IN_RANGE, false);
            pathfinder->SetFlag(ComponentPathfinder::CAN_DROP_OFF, true);
            Health(e, 200.0f, "Die");
            OnUse(e, "ToggleWait");
            auto& v = Script(e, "Fights/Companion").publicValues;
            v["standFlipbook"] = AssetRef(stand);
            v["walkFlipbook"] = AssetRef(walk);
            v["shootFlipbook"] = AssetRef(shoot);
            v["dieFlipbook"] = AssetRef(die);
        });
    }

    // ── Story ──

    void Flat(Entity& e, const Str& picture, const Vector3 box) { // on a wall: Snap to Wall in the inspector
        Picture(e, picture, false);
        Box(e, box, true);
    }

    void MakeStory() {
        const auto reading = [](Entity& e, const Str& title, const std::vector<Str>& lines) {
            OnUse(e, "Talk");
            auto& v = Script(e, "Story/Conversation").publicValues;
            v["speaker"] = title;
            v["lines"] = Lines(lines);
            return &v;
        };
        Make("Story/Note", [&](Level&, Entity& e) {
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
            Picture(e, ART + "Note.png");
            Capsule(e, 20, 48, true);
            auto& v = *reading(e, "Note", {"The vault is locked again. I keep forgetting the code, so here it is: 1234.", "If you find this, please don't tell anyone."});
            v["textColor"] = Vector4{0.96f, 0.9f, 0.72f, 1.0f};
        });
        Make("Story/Terminal", [&](Level&, Entity& e) {
            Flat(e, ART + "Terminal.png", {40, 34, 12});
            auto& v = *reading(e, "Terminal", {"WELCOME. LAST LOGIN: 3 DAYS AGO.", "> Read the log -> log", "> Send the all-clear -> clear", "> Log out",
                                               "# log", "DAY 14: The gate is stable.", "DAY 15: The gate is not stable.",
                                               "# clear", "! Terminal Used", "SIGNAL SENT."});
            v["textColor"] = Vector4{0.45f, 1.0f, 0.55f, 1.0f};
            v["openSound"] = Str("Sounds/World/radio.wav");
        });
        Make("Story/Objective", [&](Level&, Entity& e) {
            Capsule(e, 64, 96, true);
            Body(e, true);
            Script(e, "Story/Objective");
            e.dispatches.push_back(Dp("Show Objective", PayloadDispatchEntityCallFunction{"ShowObjective"}));
            e.dispatches.push_back(Dp("Complete Objective", PayloadDispatchEntityCallFunction{"CompleteObjective"}));
        });
        Make("Story/Coins", [&](Level&, Entity& e) {
            e.tagIds = {Tag("Pickup")};
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
            Picture(e, ART + "Coins.png");
            Capsule(e, 20, 48, true);
            PayloadEntityCollide touch;
            touch.filter = Only("Player");
            e.events.push_back(Ev(touch, {Self("Pick Up"), Tagged("HUD", "Pickup Flash")}, {}, 1));
            e.dispatches.push_back(Dp("Pick Up", AddVar("Money", 10)));
            e.dispatches.push_back(Dp("Pick Up", Play("Items/item pickup")));
            e.dispatches.push_back(Dp("Pick Up", Msg("Picked up $10.")));
            e.dispatches.push_back(Dp("Pick Up", PayloadDispatchEntityDestroy{}, 0.05f));
        });
    }

    // ── Fights ──

    void MakeFights() {
        Make("Fights/Arena", [&](Level&, Entity& e) {
            Capsule(e, 160, 128, true);
            Body(e, true);
            auto& v = Script(e, "Fights/Arena").publicValues;
            v["wave1"] = Prefabs({"Enemies/Zombie", "Enemies/Zombie", "Enemies/Zombie"});
            v["wave2"] = Prefabs({"Enemies/Zombie", "Enemies/Zombie", "Enemies/Serpentipede", "Enemies/Serpentipede"});
            v["fog"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
            Script(e, "Fights/BossBar").publicValues["findWithin"] = 0.0f; // only for Last Wave Is Boss
            e.dispatches.push_back(Dp("Start Arena", PayloadDispatchEntityCallFunction{"StartArena"}));
        });
        Make("Fights/Spawn Point", [&](Level&, Entity&) {});
        Make("Fights/Boss Health Bar", [&](Level&, Entity& e) { Script(e, "Fights/BossBar"); });
    }

    // ── World ──

    void Debris(const Str& name, const Str& picture, const float size, const int count) {
        Make("World/" + name, [&](Level&, Entity& e) {
            auto* emitter = e.AddComponent<ComponentParticleEmitter>();
            emitter->textures = {picture};
            emitter->burstMin = count;
            emitter->burstMax = count + 6;
            emitter->spread = 80.0f;
            emitter->speedMin = 90.0f;
            emitter->speedMax = 280.0f;
            emitter->lifetimeMin = 0.6f;
            emitter->lifetimeMax = 1.4f;
            emitter->sizeMin = size;
            emitter->sizeMax = size * 2.0f;
            emitter->collision = ParticleCollision::BOUNCE;
        });
    }
    void Model(Entity& e, const Str& name, const Vector3 scale) {
        e.GetComponent<ComponentTransform>()->scale = scale;
        e.AddComponent<ComponentModel>()->fileName = "Extras/Models/" + name + ".obj";
        if (!fs::exists(gAssets / ("Extras/Models/" + name + ".obj"))) Fail("no model " + name);
    }

    void MakeWorld() {
        Debris("Wood Debris", ART + "Splinter.png", 5.0f, 14);
        Debris("Glass Debris", ART + "Shard.png", 5.0f, 22);

        Make("World/Crate", [&](Level&, Entity& e) { // 48 units a side, so a level shot hits it. A model is 64 long at scale 1
            Model(e, "Crate", {0.75f, 0.75f, 0.75f});
            Box(e, {64, 64, 64});
            Body(e, true);
            Health(e, 20.0f, "Break");
            auto& v = Script(e, "World/Breakable").publicValues;
            v["drops"] = Prefabs({"Pickups/Ammo/Clip", "Pickups/Health/Stimpack", "Pickups/Ammo/Shells"});
            v["dropChance"] = 60.0f;
            v["debris"] = PrefabRef(P + "World/Wood Debris.prefab");
        });
        Make("World/Glass Pane", [&](Level&, Entity& e) {
            Picture(e, ART + "Glass.png", false);
            Box(e, {64, 64, 6});
            Body(e, true);
            Health(e, 5.0f, "Break");
            auto& v = Script(e, "World/Breakable").publicValues;
            v["debris"] = PrefabRef(P + "World/Glass Debris.prefab");
            v["debrisHeight"] = 32.0f;
            v["sound"] = Str("Sounds/World/tink.wav");
        });
        Make("World/Keypad", [&](Level&, Entity& e) {
            Flat(e, ART + "Keypad.png", {24, 34, 12});
            OnUse(e, "Open");
            Script(e, "World/Keypad").publicValues["openPicture"] = AssetRef(ART + "Keypad Open.png");
        });
        Make("World/Automatic Door", [&](Level&, Entity& e) {
            Capsule(e, 96, 128, true);
            Body(e, true);
            Script(e, "World/AutomaticDoor");
        });
        Make("World/Checkpoint", [&](Level&, Entity& e) {
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
            Picture(e, ART + "Checkpoint.png");
            Capsule(e, 64, 96, true);
            Body(e, true);
            auto* light = e.AddComponent<ComponentLight>();
            light->isActive = false;
            light->color = {0.35f, 0.8f, 1.0f};
            light->range = 200.0f;
            light->offset = {0.0f, 48.0f, 0.0f};
            Script(e, "World/Checkpoint").publicValues["usedPicture"] = AssetRef(ART + "Checkpoint Used.png");
        });
        Make("World/Jump Pad", [&](Level&, Entity& e) {
            Model(e, "Jump Pad", {1, 1, 1});
            Box(e, {56, 20, 56}, true);
            Body(e, true);
            Script(e, "World/JumpPad");
        });
        Make("World/Moving Platform", [&](Level&, Entity& e) { // 128 x 12 x 128
            Model(e, "Platform", {2, 2, 2});
            Box(e, {64, 6, 64});
            Body(e, true);
            Script(e, "World/MovingPlatform");
            e.dispatches.push_back(Dp("Start Platform", PayloadDispatchEntityCallFunction{"StartPlatform"}));
            e.dispatches.push_back(Dp("Stop Platform", PayloadDispatchEntityCallFunction{"StopPlatform"}));
        });
        Make("World/Security Camera", [&](Level&, Entity& e) {
            Picture(e, ART + "Security Camera.png");
            auto* camera = e.AddComponent<ComponentCamera>();
            camera->isActive = false;
            camera->pitch = -25.0f;
            camera->positionOffset = {0.0f, 4.0f, 0.0f};
            Script(e, "World/SecurityCamera");
        });
        Make("World/Security Monitor", [&](Level&, Entity& e) {
            Flat(e, ART + "Security Monitor.png", {48, 36, 12});
            OnUse(e, "Watch");
            Script(e, "World/SecurityMonitor");
        });
    }

    // ── The Modern Player ──

    // A copy of one of the kit's own prefabs, changed.
    void From(const Str& source, const Str& name, const std::function<void(Level&, Entity&)>& change) {
        Level prefab;
        Str error;
        if (!LevelSerialization::LoadPrefabFromFile(gAssets / ("Prefabs/" + source + ".prefab"), prefab, &error)) { Fail(error); return; }
        LevelManager::ScopedCurrentLevel scope(prefab);
        Entity& e = prefab.entities[0];
        e.name = fs::path(name).filename().string();
        change(prefab, e);
        const fs::path file = gAssets / (P + name + ".prefab");
        fs::create_directories(file.parent_path());
        if (!LevelSerialization::SavePrefabToFile(file, prefab, &error)) Fail(error);
        Prefab::Invalidate(P + name + ".prefab");
    }

    void MakeModernPlayer() {
        From("Weapons/In Hand/Pistol", "Player/Service Pistol", [&](Level&, Entity& e) {
            for (ComponentScript* script : e.GetScripts()) {
                auto& v = script->publicValues;
                v["ownedVariable"] = Str("HasServicePistol");
                v["magazineSize"] = 12;
                v["iconPicture"] = ART + "Service Pistol.png";
                v["damageMin"] = 10;
                v["damageMax"] = 20;
            }
        });
        Make("Player/Flashlight", [&](Level&, Entity& e) {
            auto* light = e.AddComponent<ComponentLight>();
            light->type = LightType::SPOT;
            light->color = {1.0f, 0.95f, 0.82f};
            light->intensity = 1.6f;
            light->range = 1000.0f;
            light->innerAngle = 24.0f;
            light->outerAngle = 48.0f;
            light->offset = {0.0f, 0.0f, 0.0f};
        });
        From("Player/Player", "Player/Modern Player", [&](Level&, Entity& e) {
            auto* controller = e.GetComponent<ComponentPlayerController>();
            controller->airJumps = 1;
            controller->airJumpPower = controller->jumpPower;
            controller->canCrouch = true;
            controller->crouch = SDL_SCANCODE_C; // Left Ctrl fires

            std::vector<ScriptValue> weapons;
            ScriptInstanceID oldHolder = {};
            for (const ComponentScript* script : e.GetScripts()) {
                if (!script->fileName.ends_with("WeaponHolder")) continue;
                oldHolder = script->instanceID;
                for (int i = 1; i <= 12; ++i) {
                    const auto value = script->publicValues.find("weapon" + std::to_string(i));
                    if (value == script->publicValues.end()) continue;
                    weapons.push_back(value->second);
                    if (std::get<EntityRefValue>(value->second).prefab.ends_with("/Pistol.prefab"))
                        weapons.push_back(PrefabRef(P + "Player/Service Pistol.prefab"));
                }
            }
            if (weapons.size() != 10) Fail("the Player's weapons aren't as expected");
            if (!e.RemoveScript(oldHolder)) Fail("can't take the WeaponHolder off");
            Script(e, "Player/ModernWeaponHolder").publicValues["weapons"] = List(weapons);
            Script(e, "Player/Dash");
            Script(e, "Player/Flashlight").publicValues["lightPrefab"] = PrefabRef(P + "Player/Flashlight.prefab");
            e.dispatches.push_back(Dp("Pistol Start", SetVar("HasServicePistol", 1)));
            e.dispatches.push_back(Dp("Pistol Start", SetVar("Magazine", 12)));
            e.dispatches.push_back(Dp("Pistol Start", SetVar("Money", 0)));
        });
    }

    // ── Levels ──

    json ReadBson(const fs::path& path) { std::ifstream in(path, std::ios::binary); return json::from_bson(in); }

    void BuildExtraLevel(const Str& name, const std::function<void(LevelB&)>& fill, const Str& folder = "Extras/Levels") {
        const LayoutIDs none;
        Level blank;
        Str error;
        if (!LevelSerialization::LoadLevelFromFile(gAssets / "Levels/Blank Base Level.bson", blank, nullptr, &error)) { Fail(error); return; }
        LevelManager::loadedLevels.clear();
        LevelManager::loadedLevels.emplace_back();
        LevelManager::currentLevelIndex = 0;
        Level& level = LevelManager::loadedLevels[0];
        level.name = name;
        level.worldSettings = blank.worldSettings;
        level.listenerSettings = blank.listenerSettings;
        level.rendererSettings = blank.rendererSettings;
        LevelB b{level, none};
        fill(b);

        MapQueries::ApplyHeightModes(level);
        // What hangs above its floor (a keypad, a camera, a platform) has Snap to Floor off, or the
        // editor puts it on the floor as soon as the level is opened.
        for (const ComponentTransform& transform : level.transforms.components) {
            if (!MapQueries::FloorSnapApplies(level, transform)) continue;
            ComponentTransform snapped = transform;
            if (MapQueries::SnapToFloor(level, snapped) && std::abs(snapped.position.y - transform.position.y) > 0.01f)
                level.floorSnapOff.insert(transform.ownerID);
        }
        const std::vector<ComponentTransform> placed = level.transforms.components;
        MapQueries::ApplyEditorFloorSnaps(level); // what opening it in the editor does
        for (std::size_t i = 0; i < placed.size(); i++)
            if (std::abs(level.transforms.components[i].position.y - placed[i].position.y) > 0.01f)
                Fail(name + ": the editor would move entity " + std::to_string(placed[i].ownerID));
        for (Entity& entity : level.entities) {
            if (entity.prefabLink.prefab.empty()) continue;
            if (const Level* prefab = Prefab::Get(entity.prefabLink.prefab)) Prefab::RefreshOverrides(level, entity, *prefab);
        }
        const fs::path file = gAssets / folder / (name + ".bson");
        fs::create_directories(file.parent_path());
        if (!LevelSerialization::SaveLevelToFile(file, level, nullptr, &error)) { Fail(error); return; }
        // The world settings as the file has them, for the same reason as in ThirdPerson.cpp.
        json data = ReadBson(file);
        const json music = data["levelStats"]["worldSettings"]["music"];
        data["levelStats"]["worldSettings"] = ReadBson(gAssets / "Levels/Blank Base Level.bson")["levelStats"]["worldSettings"];
        data["levelStats"]["worldSettings"]["music"] = music;
        const std::vector<std::uint8_t> bytes = json::to_bson(data);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        std::cout << name << ": " << level.sectors.size() << " sectors, " << level.entities.size() << " entities\n";
    }

    // Prefabs outside Assets/Prefabs, which LevelB::Put can't name.
    ID Put(LevelB& b, const Str& prefab, const float x, const float z, const float yaw = 0.0f, const float above = 0.0f) {
        const ID id = Prefab::Instantiate(b.level, P + prefab + ".prefab");
        if (id == INVALID_ID) { Fail("can't place " + prefab); return id; }
        auto* transform = b.level.GetEntity(id)->GetComponent<ComponentTransform>();
        transform->position = {x, b.FloorAt(x, z) + above, z};
        transform->rotation = Quaternion::FromEulerDegrees(0.0f, yaw, 0.0f);
        return id;
    }
    // On the wall at (x, z), seen from the side (fromX, fromZ) is on.
    ID OnWall(LevelB& b, const Str& prefab, const float x, const float z, const float fromX, const float fromZ, const float above) {
        const Wall* wall = b.WallAt(x, z);
        const ID id = Put(b, prefab, fromX, fromZ, 0.0f, above);
        if (id == INVALID_ID || wall == nullptr) return id;
        const float dx = wall->end.x - wall->start.x, dz = wall->end.y - wall->start.y;
        const float length = std::sqrt(dx * dx + dz * dz);
        const Vector2 normal = {-dz / length, dx / length};
        WallSnapData snap;
        snap.wallID = wall->id;
        snap.side = (fromX - x) * normal.x + (fromZ - z) * normal.y < 0.0f ? -1.0f : 1.0f;
        b.level.wallSnaps[id] = snap;
        auto* transform = b.level.GetEntity(id)->GetComponent<ComponentTransform>();
        transform->position.x = x + normal.x * snap.side * snap.gap;
        transform->position.z = z + normal.y * snap.side * snap.gap;
        transform->rotation = Quaternion::FromAxisAngle(0.0f, 1.0f, 0.0f, std::atan2(normal.x * snap.side, normal.y * snap.side));
        return id;
    }
    std::unordered_map<Str, ScriptValue>& Values(LevelB& b, const ID id, const Str& script) {
        for (ComponentScript* each : b.level.GetEntity(id)->GetScripts())
            if (each->fileName.ends_with("/" + script)) return each->publicValues;
        Fail("no script " + script);
        static std::unordered_map<Str, ScriptValue> none;
        return none;
    }
    ScriptValue SectorList(LevelB& b, const std::vector<Str>& names) {
        std::vector<ScriptValue> values;
        for (const Str& name : names) if (const Sector* sector = b.Find(name)) values.push_back(SectorRefValue{sector->id});
        return List(values);
    }
    // "When the Lua Signal comes, this Objective is done."
    void DoneOn(LevelB& b, const ID objective, const Str& signal) {
        PayloadLuaSignal payload;
        payload.name = signal;
        b.level.GetEntity(objective)->events.push_back(Ev(payload, {Self("Complete Objective")}));
    }

    void StoryLevel(LevelB& b) {
        b.R("Camp", -256, 0, 256, 512, 0, 128, "STARTAN3", "FLOOR0_1", "CEIL3_1", 230);
        b.R("Vault Door", -48, 512, 48, 528, 0, 0, "BIGDOOR2", "FLAT1", "FLAT1", 200);
        b.rooms.back().top = "BIGDOOR2";
        b.R("Vault", -256, 528, 256, 912, 0, 128, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 200);
        b.Build();
        b.Put("Player/Player", 0, 64, 0);
        const ID marine = Put(b, "People/Talking Marine", 96, 256, 215);
        Values(b, marine, "Conversation")["lines"] = Lines({"There you are. The way out is through the vault, but it's locked.",
            "Somebody wrote the code down and dropped it over there.", "! Marine Met", "= again", "# again", "The code is on that note. It opens the keypad beside the door."});
        const ID note = Put(b, "Story/Note", -176, 352);
        Values(b, note, "Conversation")["lines"] = Lines({"Vault code: 4827. Don't lose it this time!", "! Note Read"});
        const ID keypad = OnWall(b, "World/Keypad", 96, 512, 96, 480, 28);
        Values(b, keypad, "Keypad")["code"] = Str("4827");
        Values(b, keypad, "Keypad")["door"] = SectorRefValue{b.Find("Vault Door")->id};
        b.PutOnWall("Level Logic/Exit Switch", 0, 912, 0, 880, 24);

        const ID talk = Put(b, "Story/Objective", -224, 32), code = Put(b, "Story/Objective", -224, 64);
        const ID vault = Put(b, "Story/Objective", -224, 96), leave = Put(b, "Story/Objective", 0, 720);
        const auto objective = [&](const ID id, const Str& text, const bool first, const ID next) {
            auto& v = Values(b, id, "Objective");
            v["text"] = text;
            v["showAtStart"] = first;
            if (next != INVALID_ID) v["next"] = Ref(next);
        };
        objective(talk, "Talk to the marine", true, code);
        objective(code, "Find the vault code", false, vault);
        objective(vault, "Open the vault", false, leave);
        objective(leave, "Press the exit switch", false, INVALID_ID);
        DoneOn(b, talk, "Marine Met");
        DoneOn(b, code, "Note Read");
        DoneOn(b, vault, "Keypad Opened");
        Put(b, "World/Checkpoint", 160, 576);

        b.Note(0, 24, "STORY BASE LEVEL. A small story that works: talk to the marine, read the note, type the code, leave. Make a copy of "
                      "this level in the Asset Browser and change it. What people say is in the Lines of their Conversation script.");
        b.Note(-224, 128, "THE OBJECTIVES. Each one shows the Next one when it's done. A Lua Signal event on it says when: the marine, the "
                          "note and the keypad send those signals.");
    }

    void ArenaLevel(LevelB& b) {
        b.R("Start", -160, 0, 160, 256, 0, 128, "BROWN1", "FLOOR4_8", "CEIL3_5", 220);
        b.R("Arena Door", -64, 256, 64, 272, 0, 112, "METAL2", "FLAT1", "FLAT1", 200);
        b.R("Arena", -512, 272, 512, 1296, 0, 224, "STONE2", "FLAT5_4", "CEIL5_1", 230);
        b.R("Arena Exit", -64, 1296, 64, 1312, 0, 112, "METAL2", "FLAT1", "FLAT1", 200);
        b.R("End", -160, 1312, 160, 1536, 0, 128, "BROWN1", "FLOOR4_8", "CEIL3_5", 220);
        for (const float x : {-256.0f, 192.0f}) for (const float z : {512.0f, 992.0f})
            b.Pillar("Arena", x, z, x + 64, z + 64, "STONE2");
        b.Build();
        Put(b, "Player/Modern Player", 0, 64, 0);
        b.Put("Weapons/Pickups/Shotgun", -64, 160);
        b.Put("Pickups/Ammo/Shell Box", 64, 160);
        const ID arena = Put(b, "Fights/Arena", 0, 784);
        auto& v = Values(b, arena, "Arena");
        v["doors"] = SectorList(b, {"Arena Door", "Arena Exit"});
        v["spawnRadius"] = 400.0f;
        v["wave3"] = Prefabs({"Enemies/Pain Bringer"});
        v["lastWaveIsBoss"] = true;
        for (const float x : {-440.0f, 440.0f}) for (const float z : {352.0f, 1216.0f}) Put(b, "World/Crate", x, z);
        for (const float x : {-440.0f, 440.0f}) b.Put("Pickups/Health/Medikit", x, 784);
        Put(b, "World/Checkpoint", 0, 208);
        b.PutOnWall("Level Logic/Exit Switch", 0, 1536, 0, 1500, 24);
        b.Note(0, 24, "ARENA BASE LEVEL. Walk to the middle: the doors lock, three waves come, and the last one is a boss. Make a copy of this "
                      "level in the Asset Browser and change it. It has the Modern Player: double jump, C crouches, Q dashes, T is the "
                      "flashlight, R reloads, the mouse wheel changes weapons.");
        b.Note(0, 760, "THE ARENA. Its script has the waves (drag enemies in), the doors and how the last wave behaves.");
    }

    void GalleryLevel(LevelB& b) {
        b.R("Hall", -768, 0, 768, 1024, 0, 256, "STARTAN3", "FLOOR4_8", "CEIL5_1", 230);
        b.R("Vault Door", -608, 1024, -512, 1040, 0, 0, "BIGDOOR2", "FLAT1", "FLAT1", 200);
        b.rooms.back().top = "BIGDOOR2";
        b.R("Vault", -704, 1040, -416, 1232, 0, 128, "TEKWALL4", "FLOOR0_1", "CEIL5_1", 200);
        b.R("Arena Door", -64, 1024, 64, 1040, 0, 112, "METAL2", "FLAT1", "FLAT1", 200);
        b.R("Arena", -336, 1040, 336, 1712, 0, 192, "STONE2", "FLAT5_4", "CEIL5_1", 230);
        b.R("Yard Door", 512, 1024, 608, 1040, 0, 0, "BIGDOOR2", "FLAT1", "FLAT1", 200);
        b.rooms.back().top = "BIGDOOR2";
        b.R("Yard", 416, 1040, 736, 1360, 0, 192, "BRICK7", "GRASS1", "CEIL5_1", 230);
        // The live picture: a small window that leads, one way, into the Yard's west wall.
        b.R("Window", 768, 640, 784, 736, 40, 104, "SILVER2", "FLAT1", "FLAT1", 200);
        b.R("Yard Lens", 400, 1152, 416, 1248, 40, 104, "SILVER2", "FLAT1", "FLAT1", 200);
        // A dark room for the flashlight.
        b.R("Dark Room Door", -784, 128, -768, 224, 0, 112, "METAL2", "FLAT1", "FLAT1", 60);
        b.R("Dark Room", -1104, 32, -784, 352, 0, 128, "STONE2", "FLAT5_4", "CEIL5_1", 6);
        for (Room& room : b.rooms) if (room.name == "Dark Room") room.exactLight = true;
        // A ledge for the jump pad.
        b.R("Ledge", 640, 32, 768, 288, 160, 256, "STONE2", "FLAT5_4", "CEIL5_1", 230);
        b.Build();

        Put(b, "Player/Modern Player", 0, 64, 0);
        const auto pin = [&](const float x, const float z, const Str& text) { b.Note(x, z, text); };
        pin(0, 24, "THE EXTRAS. Everything here is optional and lives in Assets/Extras: a level that uses none of it still plays like Doom, and "
                   "you can delete the folder. You are the Modern Player here: double jump, C crouches, Q dashes, T is the flashlight, R reloads "
                   "the blue pistol, the mouse wheel changes weapons. Each has its own tick box on the player.");

        // People, along the west side.
        Put(b, "People/Talking Marine", -640, 448, 90);
        pin(-700, 448, "TALKING MARINE. Press E. Everything he says, the answers and where they lead are the Lines of his Conversation script. "
                       "The top of that script explains the signs.");
        Put(b, "People/Shopkeeper", -640, 576, 90);
        for (int i = 0; i < 4; ++i) Put(b, "Story/Coins", -560.0f + 40.0f * i, 640);
        pin(-700, 576, "SHOPKEEPER. Sells for Money, which Coins give. \"$ 25 -> poor\" in the Lines is a price.");
        Put(b, "People/Wounded Marine", -640, 704, 90);
        pin(-700, 704, "WOUNDED MARINE. Gives his shotgun once: \"= after\" makes the next talk start somewhere else.");
        Put(b, "People/Patrolling Marine", -640, 832, 90);
        pin(-700, 832, "PATROLLING MARINE. Walks to every Stop of his Patrol script, counted from where you put him.");
        Put(b, "People/Companion", -96, 96, 0);
        pin(-96, 128, "COMPANION. Follows you and shoots at what is awake. E makes him wait. He has 200 Health on his Monster AI.");

        // Story, by the vault.
        Put(b, "Story/Note", -384, 960);
        pin(-384, 928, "NOTE. A Conversation without a picture. It has the vault's code.");
        const ID keypad = OnWall(b, "World/Keypad", -464, 1024, -464, 992, 28);
        Values(b, keypad, "Keypad")["door"] = SectorRefValue{b.Find("Vault Door")->id};
        pin(-464, 990, "KEYPAD. Its Code is 1234 and its Door is the sector behind it, a closed one: the ceiling is on the floor.");
        for (int i = 0; i < 6; ++i) Put(b, "Story/Coins", -640.0f + 36.0f * i, 1136);
        OnWall(b, "Story/Terminal", -320, 1024, -320, 992, 32);
        pin(-320, 990, "TERMINAL. \"! Terminal Used\" in its Lines sends that Lua Signal, which completes the objective in the corner.");
        const ID objective = Put(b, "Story/Objective", -256, 960);
        Values(b, objective, "Objective")["text"] = Str("Send the all-clear from the terminal");
        DoneOn(b, objective, "Terminal Used");
        pin(-256, 930, "OBJECTIVE. A line in the corner. Its events decide when it's done.");

        // World, along the east side.
        for (int i = 0; i < 3; ++i) Put(b, "World/Crate", 160.0f + 72.0f * i, 160);
        pin(232, 120, "CRATES. Shoot or kick them. Drops is what may fall out.");
        Put(b, "World/Glass Pane", 416, 160);
        pin(416, 120, "GLASS PANE. One shot breaks it.");
        Put(b, "World/Jump Pad", 576, 160, 90);
        pin(576, 120, "JUMP PAD. Up is how hard it throws. Forward pushes the way it faces.");
        Put(b, "World/Checkpoint", 256, 320);
        pin(256, 280, "CHECKPOINT. Saves once, into the Autosave slot of the Load Game menu.");
        const ID platform = Put(b, "World/Moving Platform", 448, 448);
        Values(b, platform, "MovingPlatform")["move"] = Vector3{0, 96, 320};
        pin(448, 370, "MOVING PLATFORM. Move is where it goes, counted from here, up included.");
        OnWall(b, "World/Security Monitor", 768, 512, 740, 512, 32);
        Put(b, "World/Automatic Door", 560, 1032);
        pin(560, 990, "AUTOMATIC DOOR. Opens when you come near. The door is a closed sector with this prefab inside it.");
        Put(b, "World/Security Camera", 700, 1330, 215, 150);
        Put(b, "World/Security Camera", -300, 1680, 145, 150);
        pin(720, 512, "SECURITY MONITOR. E looks through the Security Cameras of the level, A and D change them, E leaves.");
        pin(720, 688, "A LIVE PICTURE. No prefab: this window is a Gateway in the wall inspector, that leads one way to the "
                      "small window in the Yard. Jump in and you come out there, next to the monster. Its door opens from the inside.");
        b.Put("Enemies/Pain Bringer", 576, 1200, 180);
        // Into the window from its front comes out of the target into the target's back, so both
        // have to face the same way: from the Hall, into the Yard.
        const Wall *window = b.WallAt(768, 688);
        if (Wall* lens = b.WallAt(416, 1200); window != nullptr && lens != nullptr &&
            (window->frontSector == b.Find("Hall")->id) != (lens->backSector == b.Find("Yard")->id)) {
            std::swap(lens->start, lens->end);
            std::swap(lens->frontSector, lens->backSector);
            MapQueries::RebuildSectorRuntimeLinks(b.level);
        }
        b.Gateway(768, 688, 416, 1200, false);

        // The arena.
        const ID arena = Put(b, "Fights/Arena", 0, 1376);
        auto& v = Values(b, arena, "Arena");
        v["doors"] = SectorList(b, {"Arena Door"});
        v["lastWaveIsBoss"] = false;
        pin(0, 990, "ARENA. Walk in: the door locks, the waves come, and it opens when all are dead.");
        Put(b, "Fights/Boss Health Bar", 640, 1200);
        pin(640, 1160, "BOSS HEALTH BAR. Put it next to a monster: it takes the nearest one, and shows when that wakes up. "
                       "You can watch this one on the Security Monitor before you open the door.");
        pin(-800, 176, "DARK ROOM. Press T for the flashlight.");
    }
}

int main(const int argc, char** argv) {
    if (argc < 3) { std::cout << "usage: extras <project folder> <art_manifest.json | --settings>\n"; return 1; }
    const fs::path project = fs::absolute(argv[1]);
    AddSettings(project / "ProjectSettings.json");
    if (gErrors > 0 || Str(argv[2]) == "--settings") { std::cout << (gErrors == 0 ? "OK\n" : "FAILED\n"); return gErrors == 0 ? 0 : 3; }

    if (!ProjectManager::LoadProjectMetaData(project / "project.tilky")) return 2;
    gAssets = project / "Assets";
    std::ifstream(argv[2]) >> gManifest;
    TagRegistry::LoadFromProjectSettings(project / "ProjectSettings.json");
    GlobalEventVariables::LoadFromProjectSettings(project / "ProjectSettings.json");
    UILayouts::Rescan();
    LevelManager::loadedLevels.clear();
    LevelManager::loadedLevels.emplace_back();
    LevelManager::currentLevelIndex = 0;

    // The engine saves the settings itself when something makes a new tag, and leaves out what
    // this run didn't load. Nothing here may make one.
    const auto read = [&] { std::ifstream in(project / "ProjectSettings.json", std::ios::binary); return Str(std::istreambuf_iterator<char>(in), {}); };
    const Str settings = read();

    MakePeople();
    MakeStory();
    MakeWorld();
    MakeFights();
    MakeModernPlayer();
    if (gErrors == 0) BuildExtraLevel("Story Base Level", StoryLevel);
    if (gErrors == 0) BuildExtraLevel("Arena Base Level", ArenaLevel);
    if (gErrors == 0) BuildExtraLevel("Extras Gallery", GalleryLevel);
    if (read() != settings) {
        std::ofstream(project / "ProjectSettings.json", std::ios::binary) << settings;
        Fail("something made a new tag, so ProjectSettings.json was changed. It's put back, but the prefabs may use the tag");
    }
    std::cout << (gErrors == 0 ? "OK\n" : "FAILED\n");
    return gErrors == 0 ? 0 : 3;
}
