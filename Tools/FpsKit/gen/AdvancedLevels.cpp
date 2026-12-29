// "Advanced Levels": four levels, played in a row, that show what the kit's Extras can do.
// They aren't part of the template: this puts them into any project that has the Extras,
// in Assets/Levels/Advanced Levels. It writes only those four files and never the project's
// level list. Running it again overwrites them, and what was changed in them by hand.
//
// Build: python -I build.py <build dir> <build dir>/advanced.exe AdvancedLevels.cpp
// Run:   advanced <project folder> <art_manifest.json from manifest.py>
#define main ExtrasMain
#include "Extras.cpp"
#undef main

namespace {
    const Str ONE = "Advanced 1 - The Last Camp", TWO = "Advanced 2 - The Sludge Works";
    const Str THREE = "Advanced 3 - Blackout", FOUR = "Advanced 4 - Proving Ground";

    // ── Pieces ──

    // A sector that is shut: its ceiling is on its floor.
    void ShutDoor(LevelB& b, const Str& name, const float x0, const float z0, const float x1, const float z1, const Str& picture, const float floor = 0) {
        b.R(name, x0, z0, x1, z1, floor, floor, "DOORTRAK", "FLAT1", "FLAT1", 200);
        b.rooms.back().top = picture;
    }
    Event OnSignal(const Str& signal, const Str& dispatch) {
        PayloadLuaSignal payload;
        payload.name = signal;
        return Ev(payload, {Self(dispatch)}, {}, 1);
    }
    void OpenOn(LevelB& b, const Str& door, const Str& signal) {
        PayloadDispatchSectorDoor open;
        open.type = PayloadDispatchSectorDoor::OPEN_STAY;
        open.openSpeed = 140.0f;
        open.openSound = Sound("World/door open");
        SectorFloor& floor = b.Find(door)->floors.front();
        floor.events.push_back(OnSignal(signal, "Open"));
        floor.dispatches.push_back(Dp("Open", open));
    }
    void LightOn(LevelB& b, const Str& room, const Str& signal, const float light) {
        PayloadDispatchSectorSetLight on;
        on.light = {light, light, light};
        on.speed = 160.0f;
        SectorFloor& floor = b.Find(room)->floors.front();
        floor.events.push_back(OnSignal(signal, "Light On"));
        floor.dispatches.push_back(Dp("Light On", on));
    }
    void Dark(LevelB& b, const Str& room, const float light) {
        for (Room& r : b.rooms) if (r.name == room) { r.light = light; r.exactLight = true; }
    }
    ID Goal(LevelB& b, const float x, const float z, const Str& text, const bool first, const ID next = INVALID_ID, const Str& doneOn = "") {
        const ID id = Put(b, "Story/Objective", x, z);
        auto& v = Values(b, id, "Objective");
        v["text"] = text;
        v["showAtStart"] = first;
        if (next != INVALID_ID) v["next"] = Ref(next);
        if (!doneOn.empty()) DoneOn(b, id, doneOn);
        return id;
    }
    ID Talk(LevelB& b, const ID id, const std::vector<Str>& lines, const Str& speaker = "") {
        auto& v = Values(b, id, "Conversation");
        v["lines"] = Lines(lines);
        if (!speaker.empty()) v["speaker"] = speaker;
        return id;
    }
    void Pad(LevelB& b, const float x, const float z, const float yaw, const float up, const float forward) {
        auto& v = Values(b, Put(b, "World/Jump Pad", x, z, yaw), "JumpPad");
        v["up"] = up;
        v["forward"] = forward;
    }
    void Coins(LevelB& b, const float x, const float z, const float stepX, const float stepZ, const int count) {
        for (int i = 0; i < count; ++i) Put(b, "Story/Coins", x + stepX * i, z + stepZ * i);
    }
    // Rooms drawn over each other split one of them, and the piece left over has no name.
    void CheckRooms(LevelB& b) {
        for (const Sector& sector : b.level.sectors)
            if (sector.name.empty()) Fail(b.level.name + ": two rooms overlap");
    }
    void Exit(LevelB& b, const float x, const float z, const float fromX, const float fromZ, const Str& next) {
        const ID id = b.PutOnWall("Level Logic/Exit Switch", x, z, fromX, fromZ, 24);
        Values(b, id, "LevelExit")["level"] = next;
    }
    // A light of its own, no prefab: the dark rooms' lamps also light what's under them.
    void Glow(LevelB& b, const float x, const float z, const float above, const Vector3 color, const float range) {
        const ID id = Put(b, "Fights/Spawn Point", x, z, 0, above);
        Entity* e = b.level.GetEntity(id);
        e->prefabLink = {};
        e->name = "Light";
        auto* light = e->AddComponent<ComponentLight>();
        light->color = color;
        light->range = range;
    }
    void Sky(LevelB& b, const Str& picture) {
        b.level.sky.mode = SkyMode::Cylinder;
        b.level.sky.texture = TexturePath("sky", picture);
    }
    void Song(LevelB& b, const Str& song) {
        b.level.worldSettings.music.tracks = {"Music/" + song + ".mid"};
        if (!fs::exists(gAssets / ("Music/" + song + ".mid"))) Fail("no music " + song);
    }
    ScriptValue Points(LevelB& b, const std::vector<Vector2>& places) {
        std::vector<ScriptValue> values;
        for (const Vector2& at : places) values.push_back(Ref(Put(b, "Fights/Spawn Point", at.x, at.y)));
        return List(values);
    }

    // ── 1: people and story ──

    void LastCamp(LevelB& b) {
        b.R("Camp", -384, 0, 384, 640, 0, 256, "ROCK3", "GRASS1", "", 190).sky = true;
        b.R("Cabin Walls", -352, 416, -160, 608, 112, 112, "WOOD5", "FLAT5_2", "FLAT5_2", 190);
        b.rooms.back().top = b.rooms.back().bottom = "WOOD5";
        b.R("Cabin", -336, 432, -176, 592, 0, 96, "WOOD5", "FLAT5_2", "FLAT5_2", 170);
        b.R("Cabin Doorway", -176, 480, -160, 544, 0, 80, "WOOD5", "FLAT5_2", "FLAT5_2", 170);
        ShutDoor(b, "Mine Door", 384, 288, 400, 384, "BIGDOOR5");
        b.R("Mine", 400, 240, 880, 432, 0, 112, "BROWN1", "FLOOR7_1", "RROCK09", 90);
        b.R("Mine Bend", 784, 432, 880, 688, 0, 112, "BROWN1", "FLOOR7_1", "RROCK09", 80);
        ShutDoor(b, "Hideout Door", 880, 536, 896, 616, "BROWN1");
        b.R("Hideout", 896, 496, 1040, 656, 0, 112, "BROWN1", "FLOOR7_1", "RROCK09", 60);
        b.R("Mine Hall", 592, 688, 1072, 1072, 0, 176, "ROCK2", "FLOOR7_1", "RROCK09", 100);
        ShutDoor(b, "Camp Gate", -64, 640, 64, 656, "BIGDOOR2");
        b.R("Pass", -192, 656, 192, 1232, 0, 256, "ROCK3", "GRASS1", "", 190).sky = true;
        ShutDoor(b, "Bunker Door", -48, 1232, 48, 1248, "BIGDOOR1");
        b.R("Bunker", -160, 1248, 160, 1504, 0, 128, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 220);
        b.Pillar("Camp", 200, 500, 264, 556, "ROCK3", 72);
        b.Pillar("Mine Hall", 720, 840, 768, 888, "ROCK2");
        b.Pillar("Mine Hall", 896, 840, 944, 888, "ROCK2");
        b.Pillar("Pass", -96, 880, -40, 944, "ROCK3", 64);
        b.Lamp("Mine Hall", 800, 976, 864, 1040);
        b.Lamp("Mine", 560, 304, 624, 368);
        b.Lamp("Bunker", -32, 1344, 32, 1408);
        b.Build();
        b.LightFx("Mine Lamp", PayloadDispatchSectorLightEffect::FLICKER, 60.0f);
        OpenOn(b, "Mine Door", "Sent To The Mine");
        OpenOn(b, "Hideout Door", "Gate Code Read");

        Put(b, "Player/Modern Player", 0, 64, 0);

        const ID sergeant = Put(b, "People/Talking Marine", 0, 288, 180);
        Talk(b, sergeant, {"Another one who made it! This is the last camp. Behind that gate is the way to the works.",
            "What do you want to know?",
            "> How do I open the gate? -> gate",
            "> Who are these people? -> people",
            "# people", "Ada sells what we find. Boris got hit, but he has something for you. And Cole walks his round.",
            "> How do I open the gate? -> gate",
            "# gate", "With a code. Our engineer had it, and he went into the mine. He didn't come back.",
            "I'll open the mine for you. Be careful in there.", "! Sent To The Mine", "= waiting",
            "# waiting", "The mine is to the east. The engineer wrote everything down, so look for a note.",
            "= waiting"}, "Sergeant");
        Talk(b, Put(b, "People/Shopkeeper", 296, 160, 270), {"I'm Ada. You find the money, I find the goods.",
            "> Medikit, $25 -> medikit", "> Box of bullets, $30 -> bullets", "> Nothing.",
            "# medikit", "$ 25 -> poor", "+ Medikit", "-> thanks",
            "# bullets", "$ 30 -> poor", "+ Ammo Box", "-> thanks",
            "# thanks", "Come back any time.",
            "# poor", "That's not enough. People lose coins in the mine, you know."}, "Ada");
        Talk(b, Put(b, "People/Wounded Marine", -296, 160, 90), {"They came out of the mine... Take my shotgun. I can't hold it any more.", "+ Shotgun", "= after",
            "# after", "Two in the chest. That stops them."}, "Boris");
        const ID guard = Put(b, "People/Patrolling Marine", -96, 360, 90);
        Talk(b, guard, {"All quiet up here. It's the mine that worries me."}, "Cole");
        Values(b, guard, "Patrol")["stops"] = List({Vector3{224, 0, 0}, Vector3{224, 0, 96}, Vector3{0, 0, 96}, Vector3{0, 0, 0}});

        Talk(b, OnWall(b, "Story/Terminal", -256, 592, -256, 560, 32), {"CAMP TERMINAL. 4 MESSAGES.",
            "> How you move -> move", "> How you fight -> fight", "> Log out",
            "# move", "SPACE jumps. Press it again in the air to jump twice.", "Q dashes. C crouches. T is your flashlight.",
            "# fight", "The mouse wheel changes weapons. The blue pistol is reloaded with R.", "F kicks. G throws a grenade."});
        Coins(b, -304, 464, 32, 0, 3);
        b.Put("Pickups/Ammo/Clip", -208, 456);

        const ID leave = Goal(b, 0, 1360, "Press the exit switch", false);
        const ID gate = Goal(b, -352, 96, "Type the code at the camp gate", false, leave, "Keypad Opened");
        const ID code = Goal(b, -352, 64, "Find the gate code in the mine", false, gate, "Gate Code Read");
        Goal(b, -352, 32, "Talk to the sergeant", true, code, "Sent To The Mine");

        const ID keypad = OnWall(b, "World/Keypad", 112, 640, 112, 608, 28);
        Values(b, keypad, "Keypad")["code"] = Str("7302");
        Values(b, keypad, "Keypad")["door"] = SectorRefValue{b.Find("Camp Gate")->id};

        // The mine.
        for (const float z : {272.0f, 400.0f}) Put(b, "World/Crate", 688, z);
        Put(b, "World/Crate", 1024, 736);
        Put(b, "World/Crate", 1024, 800);
        b.Put("Enemies/Zombie", 740, 336, 270);
        b.Put("Enemies/Zombie", 832, 600, 180);
        b.Put("Enemies/Zombie", 680, 980, 180);
        b.Put("Enemies/Shotgun Zombie", 1000, 980, 180);
        b.Skills(b.Put("Enemies/Serpentipede", 832, 800, 180), {"Normal", "Hard"});
        b.Put("Decorations/Dead Player", 800, 1024);
        Talk(b, Put(b, "Story/Note", 848, 1008), {"The gate code is 7302. I changed it so that nothing gets through.", "If you hear scratching in the wall, run.", "! Gate Code Read"});
        Coins(b, 640, 736, 36, 0, 3);
        b.Put("Pickups/Health/Medikit", 640, 1024);
        b.Put("Pickups/Ammo/Shells", 1024, 1024);
        b.Put("Enemies/Serpentipede", 968, 540, 270);
        b.Put("Enemies/Zombie", 968, 612, 270);

        // The pass.
        Put(b, "World/Checkpoint", 0, 736);
        b.Put("Enemies/Shotgun Zombie", 96, 1000, 180);
        b.Put("Enemies/Zombie", -140, 1080, 180);
        b.Put("Enemies/Serpentipede", 20, 1140, 180);
        Put(b, "World/Crate", 144, 800);
        Put(b, "World/Crate", -144, 1184);
        Put(b, "World/Automatic Door", 0, 1240);
        b.Put("Pickups/Health/Stimpack", 100, 1420);
        Exit(b, 0, 1504, 0, 1470, TWO);

        b.Put("Decorations/Burning Barrel", 88, 208);
        b.Put("Decorations/Big Tree", 336, 592);
        b.Put("Decorations/Burnt Tree", -336, 352);
        b.Put("Decorations/Burnt Tree", 136, 1160);
        b.Note(0, 24, "ADVANCED LEVELS, 1 OF 4: PEOPLE AND STORY. Shows talks with answers, a shop, a gift, a patrol, notes, a terminal, "
                      "objectives, a keypad, crates and a checkpoint. All of them are prefabs from Extras/Prefabs.");
        b.Note(0, 320, "THE SERGEANT. \"! Sent To The Mine\" in his Lines sends a Lua Signal. The Mine Door sector has a Lua Signal event with that "
                       "name that opens it, and the first objective has one that completes it.");
        b.Note(900, 576, "THE HIDEOUT. Its door looks like the wall. Reading the note sends \"Gate Code Read\", which opens it behind you.");
        Song(b, "Phase 1/E1M4");
        Sky(b, "SKY2");
    }

    // ── 2: moving ──

    void SludgeWorks(LevelB& b) {
        b.R("Start", -128, 0, 128, 256, 0, 160, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 220);
        b.R("Sludge", -256, 256, 256, 1904, -96, 288, "BROWNGRN", "NUKAGE1", "CEIL5_2", 250);
        b.R("Step 3", -128, 256, -72, 320, -24, 288, "BROWNGRN", "STEP2", "CEIL5_2", 190);
        b.R("Step 2", -184, 256, -128, 320, -48, 288, "BROWNGRN", "STEP2", "CEIL5_2", 190);
        b.R("Step 1", -240, 256, -184, 320, -72, 288, "BROWNGRN", "STEP2", "CEIL5_2", 190);
        b.R("Island 1", -96, 416, 96, 672, 0, 288, "BROWNGRN", "FLOOR4_8", "CEIL5_2", 220);
        b.R("Island 2", -96, 992, 96, 1400, 0, 288, "BROWNGRN", "FLOOR4_8", "CEIL5_2", 220);
        b.R("Landing", -256, 1904, 256, 2104, 0, 160, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 200);
        b.R("Vent", -240, 2104, -144, 2232, 0, 36, "METAL", "FLAT1", "FLAT1", 140);
        b.R("Shaft", -384, 2232, 384, 2872, 0, 704, "SILVER1", "FLOOR4_8", "CEIL5_2", 210);
        b.R("Low Ledge", -384, 2632, 0, 2872, 192, 704, "SILVER1", "FLOOR0_1", "CEIL5_2", 220);
        b.R("High Ledge", 192, 2232, 384, 2872, 384, 704, "SILVER1", "FLOOR0_1", "CEIL5_2", 230);
        b.R("Stash Vent", -400, 2344, -384, 2408, 0, 36, "METAL", "FLAT1", "FLAT1", 120);
        b.R("Stash", -560, 2312, -400, 2440, 0, 96, "METAL", "FLAT1", "FLAT1", 160);
        b.R("Window", 384, 2520, 400, 2584, 384, 448, "METAL", "FLAT1", "FLAT1", 220);
        b.R("Office", 400, 2424, 720, 2680, 384, 512, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 220);
        b.Lamp("Start", -32, 96, 32, 160);
        b.Lamp("Island 1", -24, 520, 24, 568);
        b.Lamp("Island 2", -24, 1080, 24, 1128);
        b.Lamp("Landing", -32, 1974, 32, 2034);
        b.Lamp("Office", 528, 2520, 592, 2584);
        b.Build();
        b.level.rendererSettings.distanceLightEnd = 3000.0f; // the hall is long
        b.level.rendererSettings.distanceLightDarkest = 0.4f;
        b.MakeToxic("Sludge", 5.0f);
        b.MakeLiquid("Sludge", "Nukage");
        b.AnimateFloor("Sludge", "NUKAGE", 3);

        Put(b, "Player/Modern Player", 0, 64, 0);
        Talk(b, OnWall(b, "Story/Terminal", 128, 176, 96, 176, 32), {"SLUDGE WORKS. THE FLOOR IS CLOSED.",
            "Run and jump to the first island. Press SPACE twice for the second one, or jump and dash with Q.",
            "If you fall in, there are steps back here."});
        b.Put("Pickups/Health/Stimpack", -96, 48);
        b.Put("Weapons/Pickups/Shotgun", 96, 48);

        const ID leave = Goal(b, 0, 2004, "Break the window and leave", false);
        const ID climb = Goal(b, 288, 2552, "Climb the shaft", false, leave);
        Values(b, climb, "Objective")["completeWhenReached"] = true;
        const ID cross = Goal(b, 0, 2004, "Cross the sludge", true, climb);
        Values(b, cross, "Objective")["completeWhenReached"] = true;

        Coins(b, -48, 620, 48, 0, 3);
        b.Put("Pickups/Health/Stimpack", 64, 1180);
        b.Put("Enemies/Shotgun Zombie", 0, 1370, 180);
        const ID platform = Put(b, "World/Moving Platform", 0, 1504, 0, 84);
        b.level.GetEntity(platform)->GetComponent<ComponentTransform>()->scale.z = 3.0f; // 192 long: running, you slide
        Values(b, platform, "MovingPlatform")["move"] = Vector3{0, 0, 296};
        Values(b, platform, "MovingPlatform")["seconds"] = 2.5f;

        Put(b, "World/Checkpoint", 128, 1960);
        b.Put("Enemies/Zombie", -64, 2064, 180);
        b.Put("Enemies/Zombie", 160, 2064, 180);
        Put(b, "World/Crate", 216, 2064);
        b.Put("Pickups/Ammo/Shells", 216, 2004);

        Pad(b, -192, 2382, 0, 900, 250);
        Pad(b, -58, 2752, 90, 900, 250);
        b.Put("Enemies/Serpentipede", 100, 2504, 200);
        b.Put("Enemies/Shotgun Zombie", 288, 2344, 270);
        b.Skills(b.Put("Enemies/Serpentipede", 288, 2784, 270), {"Normal", "Hard"});
        b.Put("Pickups/Ammo/Shell Box", 120, 2824);
        b.Put("Pickups/Health/Medikit", -320, 2824);
        Coins(b, -340, 2684, 0, 40, 3);
        b.Put("Pickups/Armor/Green Armor", -528, 2376);
        Coins(b, -480, 2344, 0, 32, 3);

        Put(b, "World/Glass Pane", 392, 2552, 90);
        b.Put("Enemies/Shotgun Zombie", 640, 2474, 270);
        b.Put("Pickups/Health/Stimpack", 680, 2644);
        Exit(b, 720, 2552, 690, 2552, THREE);

        b.Note(0, 24, "ADVANCED LEVELS, 2 OF 4: MOVING. Shows the Modern Player's double jump, dash and crouch, a moving platform, jump pads, a "
                      "glass pane and objectives that are done when you reach them.");
        b.Note(0, 830, "THE GAPS. The first is 160 wide: a running jump clears about 260. This one is 320: it takes a double jump or a dash. The islands are long because running, the player slides on after landing.");
        b.Note(-192, 2164, "THE VENT is 36 high. The player is 56, and 28 when crouching.");
        b.Note(-192, 2344, "JUMP PADS. Up 900 throws you 330 high. Forward 250 pushes the way the pad faces, so you land on the ledge.");
        b.Note(-420, 2376, "A STASH: another low vent, easy to miss.");
        Song(b, "Phase 2/MAP06");
    }

    // ── 3: the dark ──

    void Blackout(LevelB& b) {
        b.R("Airlock", -160, 0, 160, 256, 0, 128, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 170);
        ShutDoor(b, "Hub Door", -48, 256, 48, 272, "BIGDOOR1");
        b.R("Hub", -320, 272, 320, 784, 0, 176, "STARTAN3", "FLOOR4_8", "CEIL5_1");
        ShutDoor(b, "Guard Door", -336, 480, -320, 576, "BIGDOOR1");
        b.R("Guard Post", -624, 400, -336, 656, 0, 128, "TEKWALL4", "FLOOR0_1", "CEIL5_1", 120);
        ShutDoor(b, "Archive Door", 320, 480, 336, 576, "BIGDOOR1");
        b.R("Archive", 336, 336, 784, 720, 0, 144, "STONE2", "FLAT5_4", "CEIL5_1");
        ShutDoor(b, "West Panel", -336, 688, -320, 752, "STARTAN3");
        b.R("West Closet", -480, 672, -336, 768, 0, 112, "METAL", "FLAT1", "FLAT1", 60);
        ShutDoor(b, "East Panel", 320, 736, 336, 776, "STARTAN3");
        b.R("East Closet", 336, 728, 480, 784, 0, 112, "METAL", "FLAT1", "FLAT1", 60);
        ShutDoor(b, "Generator Door", -48, 784, 48, 800, "BIGDOOR2");
        b.R("Generator Room", -224, 800, 224, 1120, 0, 192, "COMPSPAN", "FLOOR4_8", "CEIL5_1");
        ShutDoor(b, "Lift Door", 160, 80, 176, 176, "BIGDOOR2");
        b.R("Lift", 176, 48, 400, 208, 0, 128, "SILVER1", "FLOOR4_8", "CEIL5_1", 220);
        const std::vector<Str> dark = {"Hub", "Archive", "Generator Room"};
        for (const Str& room : dark) Dark(b, room, 6);
        b.Pillar("Hub", -176, 440, -128, 488, "COMPSPAN");
        b.Pillar("Hub", 128, 440, 176, 488, "COMPSPAN");
        b.Pillar("Archive", 480, 400, 512, 592, "WOOD5");
        b.Pillar("Archive", 608, 464, 640, 656, "WOOD5");
        b.Lamp("Archive", 696, 496, 760, 560, "TLITE6_1", 180);
        b.Lamp("Generator Room", -32, 1040, 32, 1104, "TLITE6_1", 180);
        b.Lamp("Airlock", -32, 96, 32, 160);
        b.Build();
        b.LightFx("Guard Post", PayloadDispatchSectorLightEffect::FLICKER, 25.0f);
        b.LightFx("Generator Room Lamp", PayloadDispatchSectorLightEffect::FLICKER, 30.0f);
        for (const Str& room : dark) LightOn(b, room, "Power On", 175);
        for (const Str& door : {"West Panel", "East Panel", "Lift Door"}) OpenOn(b, door, "Power On");

        Put(b, "Player/Modern Player", 0, 48, 0);
        Put(b, "People/Companion", -80, 96, 0);
        Talk(b, OnWall(b, "Story/Terminal", -160, 176, -128, 176, 32), {"MAIN POWER: OFF. LIFT: LOCKED.",
            "Restart the generator to unlock the lift. It's north of the hub.", "The lights are out. Press T for your flashlight."});
        b.Put("Weapons/Pickups/Shotgun", 100, 48);
        b.Put("Pickups/Ammo/Shells", 100, 100);
        Put(b, "World/Automatic Door", 0, 264);
        Put(b, "World/Automatic Door", -328, 528);
        Put(b, "World/Automatic Door", 328, 528);

        const ID leave = Goal(b, 288, 180, "Get back to the lift", false);
        const ID power = Goal(b, -128, 960, "Restart the generator", false, leave, "Power On");
        const ID open = Goal(b, -128, 720, "Open the generator room", false, power, "Keypad Opened");
        Goal(b, -128, 32, "Find the generator code", true, open, "Generator Code Read");

        Glow(b, 728, 528, 110, {1.0f, 0.85f, 0.6f}, 300);
        Glow(b, 0, 1060, 130, {1.0f, 0.85f, 0.6f}, 320);
        Glow(b, 0, 540, 130, {1.0f, 0.2f, 0.12f}, 320);

        // The guard post.
        const ID archive = Put(b, "World/Security Camera", 712, 350, 0, 112);
        const ID generator = Put(b, "World/Security Camera", -192, 832, 39, 128);
        const ID hub = Put(b, "World/Security Camera", 0, 752, 180, 128);
        auto& monitor = Values(b, OnWall(b, "World/Security Monitor", -624, 528, -590, 528, 32), "SecurityMonitor");
        monitor["cameras"] = List({Ref(archive), Ref(generator), Ref(hub)});
        monitor["names"] = Lines({"Archive", "Generator room", "Hub"});
        Talk(b, Put(b, "Story/Note", -480, 624), {"I put the generator code away in the archive, under the lamp. You can see it on the cameras.", "We're not alone in there."});
        b.Put("Decorations/Dead Player", -440, 440);
        b.Put("Pickups/Ammo/Clip", -580, 440);
        b.Put("Pickups/Health/Medikit", -580, 620);

        // The hub and the archive.
        b.Put("Enemies/Zombie", 220, 700, 200);
        b.Put("Enemies/Zombie", -240, 340, 90);
        b.Put("Enemies/Serpentipede", 560, 640, 180);
        b.Put("Enemies/Shotgun Zombie", 560, 380, 270);
        b.Skills(b.Put("Enemies/Stealth Worm", 700, 660, 180), {"Hard"});
        Talk(b, Put(b, "Story/Note", 728, 528), {"GENERATOR ROOM: 3190.", "! Generator Code Read"});
        Put(b, "World/Crate", 744, 380);
        Put(b, "World/Crate", 400, 680);
        Coins(b, 680, 380, 0, 36, 3);
        const ID keypad = OnWall(b, "World/Keypad", 96, 784, 96, 750, 28);
        Values(b, keypad, "Keypad")["code"] = Str("3190");
        Values(b, keypad, "Keypad")["door"] = SectorRefValue{b.Find("Generator Door")->id};
        Put(b, "World/Checkpoint", -100, 744);

        // The generator, and what the light brings.
        Talk(b, OnWall(b, "Story/Terminal", 0, 1120, 0, 1090, 32), {"GENERATOR STOPPED.", "> Restart it -> start", "> Leave it off",
            "# start", "RESTARTING...", "! Power On", "= on", "POWER IS ON. LIFT UNLOCKED. MOVEMENT IN THE HUB.",
            "# on", "GENERATOR RUNNING."});
        b.Put("Enemies/Zombie", 160, 1060, 200);
        b.Put("Pickups/Ammo/Shell Box", -180, 1080);
        b.Put("Pickups/Health/Medikit", 180, 850);
        b.Put("Enemies/Serpentipede", -410, 720, 90);
        b.Put("Enemies/Serpentipede", 400, 756, 270);
        b.Skills(b.Put("Enemies/Flesh Worm", -440, 700, 90), {"Normal", "Hard"});
        Exit(b, 400, 128, 370, 128, FOUR);

        b.Note(0, 24, "ADVANCED LEVELS, 3 OF 4: THE DARK. Shows the flashlight, a companion, automatic doors, a security monitor with three cameras, "
                      "and one signal that changes the whole level.");
        b.Note(-600, 560, "THE MONITOR. Its Cameras and Names lists say what it shows. The first camera looks at the note with the code.");
        b.Note(0, 1060, "POWER ON. The terminal sends that Lua Signal. The dark rooms have an event on it with a Set Light dispatch, and the lift "
                        "door and the two hidden panels in the hub open on it.");
        Song(b, "Phase 2/MAP11");
    }

    // ── 4: fights ──

    void ProvingGround(LevelB& b) {
        b.R("Lobby", -256, 0, 256, 384, 0, 144, "STARTAN3", "FLOOR4_8", "CEIL5_1", 230);
        b.R("Pit Door", -272, 144, -256, 240, 0, 112, "METAL2", "FLAT1", "FLAT1", 200);
        b.R("Pit", -912, -256, -272, 384, 0, 192, "BROWN1", "FLAT5_4", "CEIL5_1", 220);
        ShutDoor(b, "Reward Door", 256, 144, 272, 240, "BIGDOOR2");
        b.R("Reward Room", 272, 80, 480, 304, 0, 128, "TEKWALL4", "FLOOR0_1", "CEIL5_1", 230);
        ShutDoor(b, "Ground Gate", -64, 384, 64, 400, "BIGDOOR2");
        b.R("Proving Ground", -640, 400, 640, 1552, 0, 320, "ROCK3", "RROCK13", "", 220).sky = true;
        b.R("West Ledge", -640, 832, -512, 1088, 128, 320, "ROCK3", "FLOOR0_1", "", 220).sky = true;
        b.R("East Ledge", 512, 832, 640, 1088, 128, 320, "ROCK3", "FLOOR0_1", "", 220).sky = true;
        ShutDoor(b, "Way Out", -64, 1552, 64, 1568, "BIGDOOR2");
        b.R("End", -160, 1568, 160, 1760, 0, 128, "TEKWALL4", "FLOOR4_8", "CEIL5_1", 230);
        for (const float z : {656.0f, 1264.0f}) for (const float x : {-320.0f, 256.0f}) b.Pillar("Proving Ground", x, z, x + 64, z + 64, "STONE2", 96);
        b.Pillar("Pit", -752, 208, -704, 256, "STONE2");
        b.Pillar("Pit", -480, -144, -432, -96, "STONE2");
        b.Lamp("Pit", -624, 32, -560, 96);
        b.Lamp("Lobby", -32, 160, 32, 224);
        b.Build();
        OpenOn(b, "Reward Door", "Pit Cleared");
        OpenOn(b, "Ground Gate", "Pit Cleared");
        OpenOn(b, "Way Out", "Proving Ground Cleared");

        Put(b, "Player/Modern Player", 0, 48, 0);
        Put(b, "People/Companion", 80, 96, 0);
        b.Put("Weapons/Pickups/Shotgun", -96, 96);
        b.Put("Pickups/Ammo/Shell Box", -96, 144);
        b.Put("Pickups/Armor/Green Armor", -160, 48);
        Coins(b, 144, 48, 32, 0, 3);
        Put(b, "World/Checkpoint", 0, 304);
        const ID shop = Put(b, "People/Shopkeeper", 200, 320, 215);
        Talk(b, shop, {"Ada again! I followed the money, and it leads right here. What will it be?",
            "> Medikit, $25 -> medikit", "> Minigun, $60 -> minigun", "> Blue armor, $50 -> armor", "> Nothing.",
            "# medikit", "$ 25 -> poor", "+ Medikit", "-> thanks",
            "# minigun", "$ 60 -> poor", "+ Minigun", "-> thanks",
            "# armor", "$ 50 -> poor", "+ Blue Armor", "-> thanks",
            "# thanks", "Good choice. Go and make some noise.",
            "# poor", "Not enough. Clear the pit, and they'll pay you."}, "Ada");
        Values(b, shop, "Conversation")["items"] = Prefabs({"Pickups/Health/Medikit", "Weapons/Pickups/Minigun", "Pickups/Armor/Blue Armor"});
        Talk(b, OnWall(b, "Story/Terminal", -128, 384, -128, 350, 32), {"PROVING GROUND RULES.", "First the pit, west of here. Then the gate opens.",
            "Take your prize money from the east room and spend it. The last one out there is big."});

        const ID leave = Goal(b, -224, 128, "Leave through the north door", false);
        const ID ground = Goal(b, -224, 96, "Survive the proving ground", false, leave, "Proving Ground Cleared");
        Goal(b, -224, 64, "Clear the pit", true, ground, "Pit Cleared");

        // The pit: three small waves.
        const ID pit = Put(b, "Fights/Arena", -480, 192);
        const ScriptValue pitPoints = Points(b, {{-848, -192}, {-336, 320}, {-848, 320}, {-336, -192}});
        auto& p = Values(b, pit, "Arena");
        p["doors"] = SectorList(b, {"Pit Door"});
        p["spawnPoints"] = pitPoints;
        p["wave1"] = Prefabs({"Enemies/Zombie", "Enemies/Zombie", "Enemies/Zombie", "Enemies/Zombie"});
        p["wave2"] = Prefabs({"Enemies/Serpentipede", "Enemies/Zombie", "Enemies/Serpentipede"});
        p["wave3"] = Prefabs({"Enemies/Shotgun Zombie", "Enemies/Shotgun Zombie", "Enemies/Flesh Worm"});
        p["finishedSignal"] = Str("Pit Cleared");
        Put(b, "World/Crate", -864, 64);
        Put(b, "World/Crate", -592, 336);
        Put(b, "World/Crate", -592, -208);
        b.Put("Pickups/Health/Medikit", -864, 128);

        for (int row = 0; row < 3; ++row) Coins(b, 330, 128.0f + 56.0f * row, 36, 0, 4);
        b.Put("Pickups/Health/Medikit", 304, 272);
        b.Put("Pickups/Ammo/Shell Box", 448, 272);

        // The proving ground: five waves, and the last is a boss.
        const ID arena = Put(b, "Fights/Arena", 0, 620);
        const ScriptValue groundPoints = Points(b, {{0, 1440}, {-520, 1400}, {520, 520}, {520, 1400}, {-520, 520}, {0, 1200}});
        auto& v = Values(b, arena, "Arena");
        v["doors"] = SectorList(b, {"Ground Gate"});
        v["spawnPoints"] = groundPoints;
        v["wave1"] = Prefabs({"Enemies/Zombie", "Enemies/Zombie", "Enemies/Zombie", "Enemies/Shotgun Zombie", "Enemies/Shotgun Zombie"});
        v["wave2"] = Prefabs({"Enemies/Serpentipede", "Enemies/Serpentipede", "Enemies/Serpentipede", "Enemies/Flesh Worm"});
        v["wave3"] = Prefabs({"Enemies/Deadflare", "Enemies/Deadflare", "Enemies/Minigun Zombie"});
        v["wave4"] = Prefabs({"Enemies/Trilobite", "Enemies/Flesh Worm", "Enemies/Flesh Worm", "Enemies/Serpentipede"});
        v["wave5"] = Prefabs({"Enemies/Pain Lord"});
        v["lastWaveIsBoss"] = true;
        v["finishedSignal"] = Str("Proving Ground Cleared");
        Pad(b, -302, 880, 270, 750, 250);
        Pad(b, 302, 880, 90, 750, 250);
        b.Put("Weapons/Pickups/Rocket Launcher", -592, 960);
        b.Put("Pickups/Ammo/Rocket Box", -592, 1040);
        b.Put("Pickups/Ammo/Rocket Box", 592, 960);
        b.Put("Pickups/Health/Soul Sphere", 592, 1040);
        const ID bridge = Put(b, "World/Moving Platform", -440, 1024, 0, 116);
        Values(b, bridge, "MovingPlatform")["move"] = Vector3{880, 0, 0};
        Values(b, bridge, "MovingPlatform")["seconds"] = 5.0f;
        for (const float x : {-600.0f, 600.0f}) for (const float z : {440.0f, 1512.0f}) Put(b, "World/Crate", x, z);
        b.Put("Pickups/Ammo/Shell Box", -160, 440);
        b.Put("Pickups/Ammo/Ammo Box", 160, 440);
        b.Put("Pickups/Ammo/Shell Box", 160, 1500);
        b.Put("Pickups/Health/Medikit", -160, 1500);
        b.Put("Pickups/Health/Medikit", 0, 1300);
        b.PutOnWall("Level Logic/End Game Switch", 0, 1760, 0, 1730, 24);

        b.Note(0, 24, "ADVANCED LEVELS, 4 OF 4: FIGHTS. Shows two arenas, a boss with a health bar, a shop that matters, a companion, jump pads and a "
                      "bridge that moves over the fight.");
        b.Note(-480, 160, "THE PIT. When its Arena is done it sends \"Pit Cleared\". That opens the reward room and the gate.");
        b.Note(0, 580, "THE PROVING GROUND. Five waves from six Spawn Points. Last Wave Is Boss gives the Pain Lord his health bar.");
        Song(b, "Phase 1/E1M8");
        Sky(b, "SKY3");
    }
}

int main(const int argc, char** argv) {
    if (argc < 3) { std::cout << "usage: advanced <project folder> <art_manifest.json>\n"; return 1; }
    const fs::path project = fs::absolute(argv[1]);
    if (!ProjectManager::LoadProjectMetaData(project / "project.tilky")) return 2;
    gAssets = project / "Assets";
    std::ifstream(argv[2]) >> gManifest;
    TagRegistry::LoadFromProjectSettings(project / "ProjectSettings.json");
    GlobalEventVariables::LoadFromProjectSettings(project / "ProjectSettings.json");
    UILayouts::Rescan();
    LevelManager::loadedLevels.clear();
    LevelManager::loadedLevels.emplace_back();
    LevelManager::currentLevelIndex = 0;

    // See Extras.cpp: nothing here may make a new tag.
    const auto read = [&] { std::ifstream in(project / "ProjectSettings.json", std::ios::binary); return Str(std::istreambuf_iterator<char>(in), {}); };
    const Str settings = read();
    const std::vector<std::pair<Str, void (*)(LevelB&)>> levels = {{ONE, LastCamp}, {TWO, SludgeWorks}, {THREE, Blackout}, {FOUR, ProvingGround}};
    for (const auto& [name, fill] : levels) BuildExtraLevel(name, [&](LevelB& b) { fill(b); CheckRooms(b); }, "Levels/Advanced Levels");
    if (read() != settings) {
        std::ofstream(project / "ProjectSettings.json", std::ios::binary) << settings;
        Fail("something made a new tag, so ProjectSettings.json was changed. It's put back, but the levels may use the tag");
    }
    std::cout << (gErrors == 0 ? "OK\n" : "FAILED\n");
    return gErrors == 0 ? 0 : 3;
}
