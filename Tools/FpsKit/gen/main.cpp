// Generates the Classic FPS Kit's prefabs, flipbooks, UI layouts and levels with
// the engine's own code. Art and sounds come from ../extract.py first.
//
// usage: fpskit <template project folder> <art_manifest.json>
#include "Kit.hpp"
#include "Prefabs.hpp"
#include "Layouts.hpp"
#include "Levels.hpp"

namespace {
    const Str kShowcase = "Showcase Levels"; // their folder in Assets/Levels
    const std::vector<Str> kLevels = {"Level 1 - Outpost", "Level 2 - Keys", "Level 3 - Courtyard", "Level 4 - The Tripod"};

    void DefineVariables() {
        GlobalEventVariables::Clear();
        const std::vector<std::pair<const char*, float>> variables = {
            // What the player carries between levels.
            {"Health", 100}, {"Armor", 0}, {"ArmorType", 0},
            {"Bullets", 50}, {"Shells", 0}, {"Rockets", 0}, {"Cells", 0}, {"Grenades", 2},
            {"MaxBullets", 200}, {"MaxShells", 50}, {"MaxRockets", 50}, {"MaxCells", 300}, {"MaxGrenades", 20}, {"HasBackpack", 0},
            {"HasFist", 1}, {"HasPistol", 1}, {"HasChainsaw", 0}, {"HasShotgun", 0}, {"HasSuperShotgun", 0},
            {"HasMinigun", 0}, {"HasRocketLauncher", 0}, {"HasPlasmaRifle", 0}, {"HasSKAG", 0},
            // Reset at each level start.
            {"HasRedKey", 0}, {"HasBlueKey", 0}, {"HasYellowKey", 0},
            {"Berserk", 0}, {"Invulnerable", 0}, {"RadSuit", 0},
            {"Kills", 0}, {"TotalKills", 0}, {"Items", 0}, {"TotalItems", 0}, {"Secrets", 0}, {"TotalSecrets", 0}, {"Time", 0},
            // Plumbing.
            {"CurrentAmmo", 0},      // what the HUD's big ammo number shows
            {"IncomingDamage", 0},   // how much the next "Take Damage" does
            {"MenuState", 0},        // 0 playing, 1 pause menu open, 2 any other screen
            {"GoreLevel", 1},        // Options menu: 0 off, 1 normal, 2 extra
            // The screen between levels: what's shown so far, counting up.
            {"TallyKills", 0}, {"TallyItems", 0}, {"TallySecrets", 0}, {"TallyMinutes", 0}, {"TallySeconds", 0},
            {"TallyDone", 0}, {"TallySkip", 0},
            // Last, so the kit's older variables keep their IDs.
            {"PistolStart", 0},      // 1: the next level start gives a Pistol Start (Restart Level sets it)
            // Added later, after PistolStart for the same reason. Reset at each level start.
            {"Invisible", 0}, {"LightAmp", 0},
            // 1 to 5, Doom's skill levels, picked in the main menu. 3 (Normal) is what
            // pressing Play in the editor gives. See Scripts/Level Logic/SkillFilter.lua.
            {"Skill", 3},
        };
        for (const auto& [name, value] : variables) GlobalEventVariables::Create(name, value);
    }

    void WriteProjectFile(const fs::path& project) {
        json data = {
            {"assetsFolder", "Assets"},
            {"engineVersion", ""},
            {"name", "Classic FPS Kit"},
            {"uiReferenceHeight", 1080.0}
        };
        data["levels"] = json::array({"Main Menu"});
        for (const Str& level : kLevels) data["levels"].push_back(level);
        for (const char* level : {"Advanced 1 - The Last Camp", "Advanced 2 - The Sludge Works", "Advanced 3 - Blackout", "Advanced 4 - Proving Ground"})
            data["levels"].push_back(level); // made by AdvancedLevels.cpp
        data["levels"].push_back("Blank Base Level");
        data["levels"].push_back("Prefab Gallery");
    data["levels"].push_back("Gateway Showcase");
        std::ofstream(project / "project.tilky") << data.dump(4);
    }

    // Project Settings > Asset Loading: strip on, and the Loading layout as the
    // loading screen once MakeLayouts has made it (0 before).
    uint64_t gLoadingLayoutID = 0;

    void WriteSettings(const fs::path& project) {
        json settings = {
            {"formatVersion", 1},
            {"tagToId", TagRegistry::GetAll()},
            {"nextTagId", TagRegistry::GetNextId()},
            {"eventTags", TagRegistry::GetEventTagIds()}
        };
        GlobalEventVariables::WriteToProjectSettings(settings);
        AutomapSettings::WriteToProjectSettings(settings); // Doom's automap on Tab

        // Every level's messages: Doom's, in the top left corner.
        MessageStyle& messages = MessageTemplates::Find(DEFAULT_MESSAGE_TEMPLATE_ID)->style;
        messages.font = "Fonts/Classic HUD.ttf";
        messages.fontSize = 34.0f;
        messages.shadow = true;
        messages.anchor = MessageAnchor::TOP_LEFT;
        messages.align = MessageTextAlign::LEFT;
        messages.offset = {12.0f, 28.0f}; // below the FPS counter of the editor's Play mode

        // What people say: a box above the status bar, typed out letter by letter. A fixed ID, for the prefabs.
        MessageTemplate& dialogue = *MessageTemplates::Find(MessageTemplates::Create("Dialogue"));
        dialogue.id = kDialogueTemplate;
        dialogue.duration = 4.0f;
        dialogue.style.font = "Fonts/Classic Dialogue.ttf";
        dialogue.style.anchor = MessageAnchor::BOTTOM_CENTER;
        dialogue.style.offset = {0.0f, -290.0f};
        dialogue.style.wrapWidth = 1100.0f;
        dialogue.style.background = true;
        dialogue.style.backgroundColor = {0.0f, 0.0f, 0.0f, 0.75f};
        dialogue.style.padding = {28.0f, 20.0f};
        dialogue.style.fadeIn = 0.1f;
        dialogue.style.fadeOut = 0.25f;
        dialogue.style.typewriter = true;
        dialogue.style.letterDelay = 0.035f;
        dialogue.style.typingSound = Sound("FX/typing");
        dialogue.style.typingSoundVolume = 0.5f;
        MessageTemplates::WriteToProjectSettings(settings);

        // The spectre fuzz runs on every level (Stealth Worms are drawn only by it).
        // The shaders are hand-written files in the template's Assets/Shaders.
        settings["postShaders"] = {{"defaultStack", {"Shaders/Fuzz.glsl"}}};
        settings["assetLoading"] = {
            {"alwaysLoaded", json::array()},
            {"stripUnusedOnExport", true},
            {"loadingScreenLayout", gLoadingLayoutID},
            {"loadingProgressVariable", 0},
        };
        // Project Settings > Default Assets: what the editor fills into new doors,
        // lifts, teleports, buttons, texts, sectors and Make Door. Doom's own picks:
        // menu move/select sounds as in MenuCursor, Make Door as Doom Builder's.
        settings["defaultAssets"] = {
            {"doorOpenSound", Sound("World/door open")},
            {"doorCloseSound", Sound("World/door close")},
            {"lockedSound", Sound("Player/no way")},
            {"liftStartSound", Sound("World/lift start")},
            {"liftStopSound", Sound("World/lift stop")},
            {"teleportSound", Sound("World/teleport")},
            {"buttonHoverSound", Sound("World/lift stop")},
            {"buttonClickSound", Sound("Weapons/pistol")},
            {"uiTextFont", kHudFont},
            {"sectorWallTopTexture", TexturePath("wall", "STARTAN2")},
            {"sectorWallBottomTexture", TexturePath("wall", "STARTAN2")},
            {"sectorCeilingTexture", TexturePath("flat", "CEIL1_1")},
            {"sectorFloorTexture", TexturePath("flat", "FLOOR0_1")},
            {"doorTexture", TexturePath("wall", "BIGDOOR2")},
            {"doorTrackTexture", TexturePath("wall", "DOORTRAK")},
            {"doorCeilingTexture", TexturePath("flat", "FLAT20")},
            {"doorFloorTexture", TexturePath("flat", "FLAT20")},
        };
        std::ofstream(project / "ProjectSettings.json") << settings.dump(4);
    }

    // Tags get the next free ID when first made, and levels and prefabs store
    // IDs, so a tag added to the kit later is given a fixed ID past every older
    // tag: the older ones keep theirs. FinishReservedTags checks nothing else
    // took that ID and moves the counter past it.
    constexpr TagId kSecretTagId = 41;
    // Skill levels: which placed things each skill keeps (SkillFilter.lua), and the
    // main menu's skill list and Nightmare question.
    constexpr TagId kEasyTagId = 42, kNormalTagId = 43, kHardTagId = 44, kSkillMenuTagId = 45, kNightmareQuestionTagId = 46;
    // The main menu's one-level-at-a-time level picker (LevelSelect.lua) and its arrows.
    constexpr TagId kLevelArrowsTagId = 47, kLevelPickerTagId = 48;
    // Damage floors only hurt while their floor has "Hurts" (AddHurtFloor), so a
    // Doom sector type change is an Add/Remove Tag.
    constexpr TagId kHurtsTagId = 49;
    // The Text Screen layout's picture and text (TextScreen.lua finds them by these).
    constexpr TagId kTextScreenBackgroundTagId = 50, kTextScreenTextTagId = 51;
    // The pause and main menus' Save Game and Load Game lists and the overwrite
    // question (SaveSlot.lua, SaveGames.lua). 55 is No Bullet Decal, made in the template by hand.
    constexpr TagId kSaveMenuTagId = 52, kLoadMenuTagId = 53, kOverwriteQuestionTagId = 54;
    // The Use key goes through these (QuickActions.lua). The next new kit tag reserves 57.
    constexpr TagId kRayIgnoreTagId = 56;

    std::vector<TagId> gReservedTags;

    void ReserveTag(const Str& name, const TagId id) {
        TagRegistry::TagMap tags = TagRegistry::GetAll();
        tags.emplace(name, id);
        TagRegistry::Load(tags, TagRegistry::GetNextId(), TagRegistry::GetEventTagIds());
        gReservedTags.push_back(id);
    }

    void FinishReservedTags() {
        uint32_t next = TagRegistry::GetNextId();
        for (const TagId reserved : gReservedTags) {
            int holders = 0;
            for (const auto& [name, id] : TagRegistry::GetAll())
                if (id == reserved) ++holders;
            if (holders != 1 || TagRegistry::GetNextId() > reserved)
                Fail("tag ID " + std::to_string(reserved) + " is reserved but a newer tag reached it: raise the reserved ID");
            next = std::max(next, static_cast<uint32_t>(reserved) + 1);
        }
        TagRegistry::Load(TagRegistry::GetAll(), next, TagRegistry::GetEventTagIds());
    }

    // Removes everything this tool writes, so a rename leaves nothing behind.
    void ClearGenerated(const fs::path& assets) {
        for (const char* folder : {"Prefabs", "Animations", "UI Layouts", "Levels", "Presets"}) fs::remove_all(assets / folder);
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cout << "usage: fpskit <template project folder> <art_manifest.json>\n";
        return 1;
    }
    const fs::path project = fs::absolute(argv[1]);
    gAssets = project / "Assets";
    std::ifstream(argv[2]) >> gManifest;

    ReadKeptLayoutIDs();
    ClearGenerated(gAssets);
    WriteProjectFile(project);
    if (!ProjectManager::LoadProjectMetaData(project / "project.tilky")) {
        std::cout << "couldn't load the project\n";
        return 2;
    }

    TagRegistry::Clear();
    TagRegistry::EnsureBuiltInTags();
    DefineVariables();
    WriteSettings(project);
    UILayouts::Rescan();

    // Tags used by name in several places.
    for (const char* tag : {"Player", "Enemy", "Pickup", "Bleeds", "RedKey", "BlueKey", "YellowKey",
                            "HUD", "Pause Menu", "Death Screen", "Intermission", "Victory", "Level List",
                            "Options Menu", "Gore Setting", "Kickable", "Liquid", "Water", "Nukage", "Lava"}) Tag(tag);
    ReserveTag("Secret", kSecretTagId);
    ReserveTag("Easy", kEasyTagId);
    ReserveTag("Normal", kNormalTagId);
    ReserveTag("Hard", kHardTagId);
    ReserveTag("Skill Menu", kSkillMenuTagId);
    ReserveTag("Nightmare Question", kNightmareQuestionTagId);
    ReserveTag("Level Arrows", kLevelArrowsTagId);
    ReserveTag("Level Picker", kLevelPickerTagId);
    ReserveTag("Hurts", kHurtsTagId);
    ReserveTag("Text Screen Background", kTextScreenBackgroundTagId);
    ReserveTag("Text Screen Text", kTextScreenTextTagId);
    ReserveTag("Save Menu", kSaveMenuTagId);
    ReserveTag("Load Menu", kLoadMenuTagId);
    ReserveTag("Overwrite Question", kOverwriteQuestionTagId);
    ReserveTag("Ray Ignore", kRayIgnoreTagId);

    MakeEffects();
    MakeParticleEffects();
    MakeProjectiles();
    MakePickups();    // before enemies: they drop some
    MakeEnemies();
    MakeDecorations();
    MakeLevelLogic();
    MakeNpc();
    MakePlayer(MakeWeaponViews());

    const LayoutIDs layouts = MakeLayouts();
    gLoadingLayoutID = layouts.loading;

    BuildLevel("Main Menu", layouts, LevelMainMenu);
    BuildLevel(kLevels[0], layouts, Level1, kShowcase);
    BuildLevel(kLevels[1], layouts, Level2, kShowcase);
    BuildLevel(kLevels[2], layouts, Level3, kShowcase);
    BuildLevel(kLevels[3], layouts, Level4, kShowcase);
    BuildLevel("Blank Base Level", layouts, LevelBlank);
    // Made here, not with the other enemies: tags get the next free ID when first
    // used, and levels store IDs, so new tags go after every tag the levels above make.
    MakeSpecialEnemies();
    MakeCrusherPreset(); // before the Prefab Gallery, which has a crusher
    MakeDoomSectorPresets();
    BuildLevel("Prefab Gallery", layouts, LevelGallery, kShowcase);
    BuildLevel("Gateway Showcase", layouts, LevelGateways, kShowcase);

    FinishReservedTags();
    WriteSettings(project);

    // The kit is still built in its old quarter-Doom units (4 texels per unit);
    // Tools/FpsKit/doom_units.py turns the result into Doom units afterwards.
    // After that, ThirdPerson.cpp adds the 3rd person player, HUD and blank level.
    std::cout << (gErrors == 0 ? "OK. Now run: python -I Tools/FpsKit/doom_units.py <template project folder>\n"
                                 "Then: thirdperson.exe <template project folder> (gen/ThirdPerson.cpp)\n"
                                 "Then: extras.exe <template project folder> <art_manifest.json> (gen/Extras.cpp)\n"
                                 "Then: advanced.exe <template project folder> <art_manifest.json> (gen/AdvancedLevels.cpp)\n"
                               : "FAILED: " + std::to_string(gErrors) + " errors\n");
    return gErrors == 0 ? 0 : 3;
}
