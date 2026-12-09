// The Classic FPS Kit's UI layouts: HUD, pause menu, death screen, intermission,
// victory and main menu. They're laid out on Doom's own 320 x 200 screen and built
// from pictures, as Doom's are: Assets/UI/Words, Digits, Faces and Pictures.
#pragma once

#include "Kit.hpp"

struct LayoutIDs {
    uint64_t hud = 0, pause = 0, death = 0, intermission = 0, victory = 0, mainMenu = 0, textScreen = 0, loading = 0;
};

inline const Str kHudFont = "Fonts/Classic HUD.ttf";

// Doom's 320 x 200 screen, centred on a wide one: its 320 x 240 shape is 4:3, because
// Doom's pixels were taller than wide. Everything in these layouts is placed with this.
inline Vector2 D(const float x, const float y) { return {0.125f + x * 0.75f / 320.0f, y / 200.0f}; }

// A spot on the status bar, in the bar picture's pixels. The bar is the bottom 32 of those 200.
inline Vector2 Bar(const float x, const float y) { return D(x, 168.0f + y); }

inline std::pair<int, int> WordSize(const Str& word) {
    const json& size = Art("words", word);
    return size.is_array() ? std::pair<int, int>{size[0].get<int>(), size[1].get<int>()} : std::pair<int, int>{100, 19};
}
inline Str WordPicture(const Str& word) { return "UI/Words/" + word + ".png"; }

// A layout being filled in. Every Add* returns the entity's ID, because adding
// the next one can move entities in memory.
struct LayoutB {
    Level* level = nullptr;
    uint64_t id = 0;

    Entity& At(const ID entityID) { return *level->GetEntity(entityID); }

    ID Add(const Str& name, Vector2 anchorMin, Vector2 anchorMax, const std::vector<Str>& tags = {}, const bool enabled = true) {
        const ID entityID = level->CreateEntity(true);
        Entity& e = At(entityID);
        e.name = name;
        for (const Str& tag : tags) e.tagIds.push_back(Tag(tag));
        e.SetFlag(Entity::EntityFlag::ENABLED, enabled);
        auto* ui = e.GetComponent<ComponentUITransform>();
        ui->anchorMin = anchorMin;
        ui->anchorMax = anchorMax;
        ui->pivot = {0.0f, 0.0f};
        return entityID;
    }

    ID Image(const Str& name, Vector2 min, Vector2 max, const Str& texture, Vector4 color = {1, 1, 1, 1},
             const std::vector<Str>& tags = {}, const bool enabled = true) {
        const ID entityID = Add(name, min, max, tags, enabled);
        auto* sprite = At(entityID).AddComponent<ComponentUISprite>();
        sprite->texture = texture;
        sprite->color = color;
        return entityID;
    }

    ID Label(const Str& name, Vector2 at, const Str& text, const float size, Vector4 color = {1, 1, 1, 1},
             const Str& font = kHudFont, const std::vector<Str>& tags = {}, const bool enabled = true) {
        const ID entityID = Add(name, at, at, tags, enabled);
        auto* label = At(entityID).AddComponent<ComponentUIText>();
        label->text = text;
        label->fontSize = size;
        label->color = color;
        label->font = font;
        return entityID;
    }

    // A word from UI/Words at Doom's size, or `scale` times it.
    ID Word(const Str& name, const float x, const float y, const Str& word, const std::vector<Str>& tags = {},
            const bool enabled = true, const float scale = 1.0f) {
        const auto [w, h] = WordSize(word);
        return Image(name, D(x, y), D(x + w * scale, y + h * scale), WordPicture(word), {1, 1, 1, 1}, tags, enabled);
    }

    ID WordCentred(const Str& name, const float y, const Str& word, const std::vector<Str>& tags = {},
                   const bool enabled = true, const float scale = 1.0f) {
        return Word(name, (320.0f - WordSize(word).first * scale) * 0.5f, y, word, tags, enabled, scale);
    }

    // A menu row: a word that runs its dispatches named "Go" when clicked, or when
    // MenuCursor.lua picks it. It acts when the button is let go, so nothing is still
    // being held when a new level locks the mouse.
    ID Button(const Str& name, const float x, const float y, const Str& word, const std::vector<Dispatch>& go,
              std::vector<DirectCall> extraCalls = {}, const std::vector<Str>& tags = {}, const bool enabled = true) {
        return MakeButton(Word(name, x, y, word, tags, enabled), name, go, std::move(extraCalls));
    }

    // Button's clicking part, for an entity that already has its picture.
    ID MakeButton(const ID entityID, const Str& name, const std::vector<Dispatch>& go, std::vector<DirectCall> extraCalls = {}) {
        Entity& e = At(entityID);
        auto* button = e.AddComponent<ComponentUIButton>();
        button->normalColor = {1.0f, 1.0f, 1.0f, 1.0f};
        button->hoverColor = {1.3f, 1.3f, 1.3f, 1.0f};
        button->pressedColor = {0.7f, 0.7f, 0.7f, 1.0f};

        extraCalls.insert(extraCalls.begin(), Self("Go"));
        PayloadLuaSignal picked;
        picked.name = "Menu Pick " + name;
        e.events.push_back(Ev(PayloadUIButtonRelease{}, extraCalls));
        e.events.push_back(Ev(picked, extraCalls));
        e.dispatches.push_back(Dp("Go", Play("Weapons/pistol")));
        for (const Dispatch& dispatch : go) e.dispatches.push_back(dispatch);
        return entityID;
    }

    // The blinking skull. It moves itself next to the selected button of `tag`.
    ID Cursor(const Str& tag, const bool enabled = true, const int startItem = 1) {
        const ID entityID = Image(tag + " Cursor", D(0, 0), D(20, 19), "UI/Pictures/M_SKULL1.png", {1, 1, 1, 1}, {tag}, enabled);
        ComponentScript& script = AddLua(At(entityID), "Scripts/UI/MenuCursor");
        script.publicValues["menuTag"] = tag;
        if (startItem != 1) script.publicValues["startItem"] = startItem;
        return entityID;
    }

    // One number shown with pictures: a holder running PictureNumber.lua, plus one
    // image per digit. `right` is the x where the ones digit ends.
    void PictureNumber(const Str& name, const Str& variable, const Str& pictures, const float right, const float y,
                       const float digitWidth, const float digitHeight, const int digitCount,
                       const std::vector<Str>& tags = {}, const bool enabled = true, const int minimumDigits = 1,
                       std::vector<ID>* created = nullptr) {
        for (int place = 1; place <= digitCount; ++place) {
            const float x = right - digitWidth * place;
            const ID digit = Image(name + " Digit " + std::to_string(place), D(x, y), D(x + digitWidth, y + digitHeight),
                                   pictures + "0.png", {1, 1, 1, 1}, tags, enabled);
            if (created) created->push_back(digit);
        }
        const ID holder = Add(name + " Number", {0, 0}, {0, 0}, tags, enabled);
        ComponentScript& script = AddLua(At(holder), "Scripts/UI/PictureNumber");
        script.publicValues["variable"] = variable;
        script.publicValues["digitPictures"] = pictures;
        script.publicValues["digitName"] = name + " Digit";
        script.publicValues["digitCount"] = digitCount;
        script.publicValues["minimumDigits"] = minimumDigits;
        if (created) created->push_back(holder);
    }

    // The dispatches that let tagged menu entities be shown and hidden together.
    void Showable(const ID entityID) {
        Entity& e = At(entityID);
        e.dispatches.push_back(Dp("Show", PayloadDispatchEntityEnable{}));
        e.dispatches.push_back(Dp("Hide", PayloadDispatchEntityDisable{}));
    }
};

// The IDs the layouts had before this run, by file name (main.cpp reads them before
// clearing the folder). Levels store layout IDs, so keeping them means projects made
// from an older kit still find the new kit's layouts.
inline std::map<Str, uint64_t> gKeptLayoutIDs;

inline void ReadKeptLayoutIDs() {
    const fs::path folder = gAssets / "UI Layouts";
    if (!fs::is_directory(folder)) return;
    for (const auto& file : fs::directory_iterator(folder)) {
        if (file.path().extension() != ".uilayout") continue;
        std::ifstream in(file.path(), std::ios::binary);
        const json data = json::from_bson(in, true, false);
        if (data.is_object() && data.contains("layoutId")) gKeptLayoutIDs[file.path().stem().string()] = data["layoutId"].get<uint64_t>();
    }
}

inline void BuildLayout(const Str& fileName, uint64_t& outID, const std::function<void(LayoutB&)>& fill) {
    const fs::path file = gAssets / "UI Layouts" / (fileName + ".uilayout");
    fs::create_directories(file.parent_path());
    Str error;
    if (!UILayouts::Create(file, &outID, &error)) Fail("layout " + fileName + ": " + error);
    if (const auto kept = gKeptLayoutIDs.find(fileName); kept != gKeptLayoutIDs.end()) {
        std::ifstream in(file, std::ios::binary);
        json data = json::from_bson(in);
        in.close();
        data["layoutId"] = kept->second;
        const std::vector<std::uint8_t> bytes = json::to_bson(data);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        outID = kept->second;
    }
    UILayouts::Rescan();
    Level* level = UILayouts::Get(outID);
    if (level == nullptr) { Fail("layout " + fileName + " didn't load"); return; }
    {
        LevelManager::ScopedCurrentLevel scope(*level);
        LayoutB layout{level, outID};
        fill(layout);
    }
    if (!UILayouts::Save(outID, &error)) Fail("layout " + fileName + ": " + error);
}

// ── HUD ─────────────────────────────────────────────────────────────────────

// The one picture of the weapon in the player's hands: Doom's whole 320x200 screen,
// so the status bar hides the bottom of the gun. Empty until a weapon gives it a
// flipbook. Below 0 puts it under the rest of the HUD, the screen flashes and the menus.
inline void AddWeaponView(LayoutB& h) {
    const ID entityID = h.Image("Weapon View", {0.125f, 0.0f}, {0.875f, 1.0f}, "");
    Entity& e = h.At(entityID);
    e.GetComponent<ComponentUITransform>()->pivot = {0.5f, 0.5f};

    auto* sprite = e.GetComponent<ComponentUISprite>();
    sprite->fillWhenEmpty = false;
    sprite->drawOrder = -1;
    // The invulnerability shader turns the gun grey too, as in Doom.
    e.SetFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS, true);

    e.AddComponent<ComponentFlipbook>();
    AddLua(e, "Scripts/Weapons/WeaponView");
}

// The boot or the throwing hand, while the weapon hides: same place, same empty start.
inline void AddActionView(LayoutB& h) {
    const ID entityID = h.Image("Action View", {0.125f, 0.0f}, {0.875f, 0.84f}, "");
    Entity& e = h.At(entityID);
    e.GetComponent<ComponentUITransform>()->pivot = {0.5f, 0.5f};

    auto* sprite = e.GetComponent<ComponentUISprite>();
    sprite->fillWhenEmpty = false;
    sprite->drawOrder = -1;
    e.SetFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS, true);

    e.AddComponent<ComponentFlipbook>();
    AddLua(e, "Scripts/UI/ActionView");
}

inline void BuildHud(LayoutB& h) {
    AddWeaponView(h);
    AddActionView(h);

    // Blood on the visor. ScreenBlood.lua shows and fades these. They stop at the bar.
    for (int i = 1; i <= 4; ++i) {
        const Str name = "Screen Blood " + std::to_string(i);
        const ID blood = h.Image(name, {0.0f, 0.0f}, {1.0f, 0.84f}, "UI/Actions/" + name + ".png", {1, 1, 1, 0});
        h.At(blood).GetComponent<ComponentUISprite>()->isActive = false;
    }
    AddLua(h.At(h.Add("Screen Blood Control", {0, 0}, {0, 0})), "Scripts/UI/ScreenBlood");

    h.Image("Crosshair", {0.5f, 0.5f}, {0.5f, 0.5f}, "", {1, 1, 1, 0.7f});
    {
        auto* ui = h.At(h.level->entities.back().id).GetComponent<ComponentUITransform>();
        ui->pivot = {0.5f, 0.5f};
        ui->scale = {3.0f, 3.0f};
    }

    // ── Screen flashes. See-through until something calls them ──
    const auto flash = [&](const Str& name, const Vector4 color, const float seconds, const float fadeSpeed) {
        const ID entityID = h.Image(name, {0, 0}, {1, 1}, "", {color.x, color.y, color.z, 0.0f}, {"HUD"});
        auto set = SetF(FieldComponent::UI_SPRITE, "color", Vec(color.x, color.y, color.z, color.w));
        set.revert = true;
        set.revertAfter = seconds;
        set.overTime = true; // without this, speed is ignored and the flash just pops on and off
        set.speed = fadeSpeed;
        h.At(entityID).dispatches.push_back(Dp(name, set));
        return entityID;
    };
    const ID hurt = flash("Hurt Flash", {0.8f, 0.05f, 0.0f, 0.14f}, 0.05f, 0.8f);
    PayloadLuaSignal hurtSignal;
    hurtSignal.name = "PlayerHurt";
    h.At(hurt).events.push_back(Ev(hurtSignal, {Self("Hurt Flash")}));
    flash("Pickup Flash", {1.0f, 0.85f, 0.4f, 0.06f}, 0.03f, 0.5f);

    const ID suit = h.Image("Radiation Suit Tint", {0, 0}, {1, 1}, "", {0.1f, 1.0f, 0.2f, 0.0f});
    h.At(suit).events.push_back(Ev(PayloadConditionMet{}, {Self("Suit On")}, If("RadSuit", EQ, 1)));
    h.At(suit).events.push_back(Ev(PayloadConditionMet{}, {Self("Suit Off")}, If("RadSuit", EQ, 0)));
    h.At(suit).dispatches.push_back(Dp("Suit On", SetF(FieldComponent::UI_SPRITE, "color", Vec(0.1f, 0.8f, 0.2f, 0.06f))));
    h.At(suit).dispatches.push_back(Dp("Suit Off", SetF(FieldComponent::UI_SPRITE, "color", Vec(0.1f, 1.0f, 0.2f, 0.0f))));

    // Vision Goggles: green over everything, like the Hurt Flash's red. Fullbright is Powerups.lua.
    const ID goggles = h.Image("Vision Goggles Tint", {0, 0}, {1, 1}, "", {0.2f, 1.0f, 0.2f, 0.0f});
    h.At(goggles).events.push_back(Ev(PayloadConditionMet{}, {Self("Goggles On")}, If("LightAmp", EQ, 1)));
    h.At(goggles).events.push_back(Ev(PayloadConditionMet{}, {Self("Goggles Off")}, If("LightAmp", EQ, 0)));
    h.At(goggles).dispatches.push_back(Dp("Goggles On", SetF(FieldComponent::UI_SPRITE, "color", Vec(0.2f, 1.0f, 0.2f, 0.14f))));
    h.At(goggles).dispatches.push_back(Dp("Goggles Off", SetF(FieldComponent::UI_SPRITE, "color", Vec(0.2f, 1.0f, 0.2f, 0.0f))));

    // ── The bar itself, with Doom's border flat beside it on a wide screen ──
    h.Image("Bar Side Left", {0.0f, 0.84f}, {0.125f, 1.0f}, "UI/Pictures/BARSIDE.png");
    h.Image("Bar Side Right", {0.875f, 0.84f}, {1.0f, 1.0f}, "UI/Pictures/BARSIDE.png");
    h.Image("Status Bar", Bar(0, 0), Bar(320, 32), "UI/Pictures/STBAR.png");
    h.Image("Arms Panel", Bar(104, 0), Bar(142, 32), "UI/Pictures/STARMS.png");

    // ── The big numbers, where Doom puts them ──
    h.PictureNumber("Ammo", "CurrentAmmo", "UI/Digits/Big ", 44, 171, 14, 16, 3);
    h.PictureNumber("Health", "Health", "UI/Digits/Big ", 90, 171, 14, 16, 3);
    h.Image("Health Percent", Bar(90, 3), Bar(104, 19), "UI/Digits/Big percent.png");
    h.PictureNumber("Armor", "Armor", "UI/Digits/Big ", 221, 171, 14, 16, 3);
    h.Image("Armor Percent", Bar(221, 3), Bar(235, 19), "UI/Digits/Big percent.png");

    // ── Which weapon slots the player owns: grey numbers turn yellow ──
    const std::vector<std::tuple<Str, Str, float, float>> arms = {
        {"2", "HasPistol", 111, 4}, {"3", "HasShotgun", 123, 4}, {"4", "HasMinigun", 135, 4},
        {"5", "HasRocketLauncher", 111, 14}, {"6", "HasPlasmaRifle", 123, 14}, {"7", "HasSKAG", 135, 14}};
    for (const auto& [digit, variable, x, y] : arms) {
        const Str startPicture = variable == "HasPistol" ? "Yellow " : "Gray ";
        const ID entityID = h.Image("Arm " + digit, Bar(x, y), Bar(x + 4, y + 6), "UI/Digits/" + startPicture + digit + ".png");
        Entity& e = h.At(entityID);
        e.events.push_back(Ev(PayloadConditionMet{}, {Self("Own")}, If(variable, EQ, 1)));
        if (digit == "3") e.events.push_back(Ev(PayloadConditionMet{}, {Self("Own")}, If("HasSuperShotgun", EQ, 1)));
        e.events.push_back(Ev(PayloadConditionMet{}, {Self("Lost")}, If(variable, EQ, 0)));
        e.dispatches.push_back(Dp("Own", SetF(FieldComponent::UI_SPRITE, "texture", Text("UI/Digits/Yellow " + digit + ".png"))));
        e.dispatches.push_back(Dp("Lost", SetF(FieldComponent::UI_SPRITE, "texture", Text("UI/Digits/Gray " + digit + ".png"))));
    }

    // ── Grenades: how many, just above the bar's right end ──
    h.Image("Grenade Icon", D(290, 155), D(300, 165), "UI/Actions/Grenade Icon.png");
    h.PictureNumber("Grenades", "Grenades", "UI/Digits/Yellow ", 316, 156, 7, 9, 2);

    // ── The face: Face.lua picks the picture ──
    {
        const ID entityID = h.Image("Face", Bar(143, 0), Bar(176, 32), "UI/Faces/STFST00.png");
        AddLua(h.At(entityID), "Scripts/UI/Face");
    }

    // ── Keys, in Doom's order ──
    const std::vector<std::tuple<Str, Str, Str, float>> keys = {
        {"Blue", "HasBlueKey", "STKEYS0", 3}, {"Yellow", "HasYellowKey", "STKEYS1", 13}, {"Red", "HasRedKey", "STKEYS2", 23}};
    for (const auto& [color, variable, picture, y] : keys) {
        const ID entityID = h.Image(color + " Key Icon", Bar(239, y), Bar(246, y + 5), "UI/Pictures/" + picture + ".png");
        Entity& e = h.At(entityID);
        e.GetComponent<ComponentUISprite>()->isActive = false;
        e.events.push_back(Ev(PayloadConditionMet{}, {Self("Got")}, If(variable, EQ, 1)));
        e.events.push_back(Ev(PayloadConditionMet{}, {Self("Lost")}, If(variable, EQ, 0)));
        e.dispatches.push_back(Dp("Got", SetF(FieldComponent::UI_SPRITE, "isActive", Flag(true))));
        e.dispatches.push_back(Dp("Lost", SetF(FieldComponent::UI_SPRITE, "isActive", Flag(false))));
    }

    // ── The small ammo table: how many, out of how many ──
    const std::vector<std::tuple<Str, float>> table = {{"Bullets", 173}, {"Shells", 179}, {"Rockets", 185}, {"Cells", 191}};
    for (const auto& [variable, y] : table) {
        h.PictureNumber(variable + " Count", variable, "UI/Digits/Yellow ", 288, y, 4, 6, 3);
        h.PictureNumber(variable + " Max", "Max" + variable, "UI/Digits/Yellow ", 314, y, 4, 6, 3);
    }
}

// ── Menus shown over the game ───────────────────────────────────────────────

inline constexpr float kMenuX = 97.0f;   // Doom's own column
inline float MenuY(const float top, const int row) { return top + static_cast<float>(row) * 20.0f; }

// The Options list, in a menu that has `backTag` as its main list. It replaces that
// list while it's open, as the level list does. Three pictures show the Gore setting.
inline std::vector<ID> AddOptions(LayoutB& m, const float x, const float top, const Str& backTag, const std::vector<ID>& alsoShown = {}) {
    const std::vector<Str> tags = {"Options Menu"};
    std::vector<ID> shown = alsoShown;

    // Enabled all the time: a hidden menu's entities don't run.
    const ID control = m.Add("Gore Setting", {0, 0}, {0, 0}, {"Gore Setting"});
    AddLua(m.At(control), "Scripts/UI/GoreSetting");
    m.At(control).dispatches.push_back(Dp("Change Gore", PayloadDispatchEntityCallFunction{"CycleGore"}));

    shown.push_back(m.Word("Options Title", x, MenuY(top, -1), "Options", tags, false));
    shown.push_back(m.Button("Gore Row", x, MenuY(top, 0), "Gore", {}, {Tagged("Gore Setting", "Change Gore")}, tags, false));
    const float valueX = x + static_cast<float>(WordSize("Gore").first) + 14.0f;
    for (const Str& word : {Str("Off"), Str("Normal"), Str("Extra")})
        shown.push_back(m.Word("Gore " + word, valueX, MenuY(top, 0), word, tags, false));
    shown.push_back(m.Button("Options Back", x, MenuY(top, 1), "Back", {},
                             {Tagged("Options Menu", "Hide"), Tagged(backTag, "Show")}, tags, false));
    shown.push_back(m.Cursor("Options Menu", false));

    for (const ID entityID : shown) m.Showable(entityID);
    return shown;
}

inline void BuildPause(LayoutB& p) {
    const std::vector<Str> tags = {"Pause Menu"};
    std::vector<ID> shown;

    // Esc: opens when nothing is open, closes when this menu is open. MenuState
    // changes a frame later, so one key press can't do both.
    const ID control = p.Add("Pause Control", {0, 0}, {0, 0});
    {
        Entity& e = p.At(control);
        PayloadKeyPress esc;
        esc.input = KeyEventInput::KEY;
        esc.key = SDL_SCANCODE_ESCAPE;
        e.events.push_back(Ev(esc, {Self("Open"), Tagged("Pause Menu", "Show")}, If("MenuState", EQ, 0)));
        e.events.push_back(Ev(esc, {Self("Close"), Tagged("Pause Menu", "Hide"), Tagged("Options Menu", "Hide")}, If("MenuState", EQ, 1)));
        e.dispatches.push_back(Dp("Open", PayloadDispatchPause{}, 0.0f, {Then(Self("Mark Open"))}));
        e.dispatches.push_back(Dp("Open", Play("World/fast door open")));
        e.dispatches.push_back(Dp("Mark Open", SetVar("MenuState", 1)));
        e.dispatches.push_back(Dp("Close", PayloadDispatchResume{}, 0.0f, {Then(Self("Mark Closed"))}));
        e.dispatches.push_back(Dp("Close", Play("World/fast door close")));
        e.dispatches.push_back(Dp("Mark Closed", SetVar("MenuState", 0)));
    }

    shown.push_back(p.Image("Dim", {0, 0}, {1, 0.84f}, "", {0, 0, 0, 0.45f}, tags, false));
    {
        const json& logo = Art("pictures", "M_DOOM");
        const float w = logo.is_array() ? logo[0].get<float>() : 159.0f, h = logo.is_array() ? logo[1].get<float>() : 37.0f;
        shown.push_back(p.Image("Logo", D((320 - w) * 0.5f, 10), D((320 + w) * 0.5f, 10 + h), "UI/Pictures/M_DOOM.png", {1, 1, 1, 1}, tags, false));
    }

    shown.push_back(p.Button("Resume", kMenuX, MenuY(64, 0), "Resume",
        {Dp("Go", PayloadDispatchResume{}), Dp("Go", SetVar("MenuState", 0))}, {Tagged("Pause Menu", "Hide")}, tags, false));

    shown.push_back(p.Button("Restart Level", kMenuX, MenuY(64, 1), "Restart Level",
        {Dp("Go", PayloadDispatchResume{}), Dp("Go", SetVar("PistolStart", 1)), Dp("Go", PayloadDispatchEntityCallFunction{"RestartThisLevel"})}, {Tagged("Pause Menu", "Hide")}, tags, false));
    AddLua(p.At(shown.back()), "Scripts/UI/RestartLevel");

    shown.push_back(p.Button("Options", kMenuX, MenuY(64, 2), "Options", {},
        {Tagged("Pause Menu", "Hide"), Tagged("Options Menu", "Show")}, tags, false));

    {
        PayloadDispatchLoadLevel menu;
        menu.levelName = "Main Menu";
        shown.push_back(p.Button("Main Menu", kMenuX, MenuY(64, 3), "Main Menu",
            {Dp("Go", PayloadDispatchResume{}), Dp("Go", menu)}, {Tagged("Pause Menu", "Hide")}, tags, false));
    }
    shown.push_back(p.Button("Quit", kMenuX, MenuY(64, 4), "Quit Game", {Dp("Go", PayloadDispatchQuit{})}, {}, tags, false));
    shown.push_back(p.Cursor("Pause Menu", false));
    AddOptions(p, kMenuX, 84.0f, "Pause Menu", {p.Image("Options Dim", {0, 0}, {1, 0.84f}, "", {0, 0, 0, 0.45f}, {"Options Menu"}, false)});

    for (const ID entityID : shown) p.Showable(entityID);
}

inline void BuildDeath(LayoutB& d) {
    const std::vector<Str> tags = {"Death Screen"};
    std::vector<ID> shown;

    // Stays enabled: a disabled entity only runs its Enable dispatch.
    // A moment to watch yourself fall, then stop the game and give back the cursor.
    const ID control = d.Add("Death Control", {0, 0}, {0, 0}, tags);
    d.At(control).dispatches.push_back(Dp("Show", PayloadDispatchPause{}, 1.2f));

    shown.push_back(d.Image("Dim", {0, 0}, {1, 0.84f}, "", {0.2f, 0, 0, 0.35f}, tags, false));
    shown.push_back(d.WordCentred("Title", 30, "You Died", tags, false, 2.0f));

    shown.push_back(d.Button("Try Again", 110, MenuY(90, 0), "Try Again",
        {Dp("Go", PayloadDispatchResume{}), Dp("Go", PayloadDispatchEntityCallFunction{"RestartThisLevel"})}, {Tagged("Death Screen", "Hide")}, tags, false));
    AddLua(d.At(shown.back()), "Scripts/UI/RestartLevel");

    PayloadDispatchLoadLevel menu;
    menu.levelName = "Main Menu";
    shown.push_back(d.Button("Main Menu", 110, MenuY(90, 1), "Main Menu",
        {Dp("Go", PayloadDispatchResume{}), Dp("Go", menu)}, {Tagged("Death Screen", "Hide")}, tags, false));
    shown.push_back(d.Cursor("Death Screen", false));

    for (const ID entityID : shown) d.Showable(entityID);
}

// Doom's screen between levels: its background, the score counting up, and a click or
// key to go on. IntermissionTally.lua does the counting; Scripts/UI has the rest.
inline void BuildIntermission(LayoutB& i) {
    const std::vector<Str> tags = {"Intermission"};
    std::vector<ID> shown;

    // Stays enabled: a disabled entity only runs its Enable dispatch.
    const ID control = i.Add("Intermission Control", {0, 0}, {0, 0}, tags);
    i.At(control).dispatches.push_back(Dp("Show", PayloadDispatchPause{}));
    i.At(control).dispatches.push_back(Dp("Show", SetVar("MenuState", 2)));
    // Lua ends a level with Game.Signal("Exit Level") (Boss Death, Exit Damage Floor).
    {
        PayloadLuaSignal exitLevel;
        exitLevel.name = "Exit Level";
        i.At(control).events.push_back(Ev(exitLevel, {Tagged("Intermission", "Show")}, {}, 1));
    }

    shown.push_back(i.Image("Black", {0, 0}, {1, 1}, "", {0, 0, 0, 1}, tags, false));
    shown.push_back(i.Image("Background", D(0, 0), D(320, 200), "UI/Pictures/INTERPIC.png", {1, 1, 1, 1}, tags, false));

    shown.push_back(i.Label("Level Title", D(50, 3), "", 72, {0.92f, 0.92f, 0.92f, 1}, kHudFont, tags, false));
    shown.push_back(i.Word("Finished", 50, 22, "Finished", tags, false));

    const float digitW = static_cast<float>(WordSize("Tally Digit").first), digitH = static_cast<float>(WordSize("Tally Digit").second);
    const auto stat = [&](const Str& word, const float y, const Str& variable) {
        shown.push_back(i.Word(word, 50, y, word, tags, false));
        i.PictureNumber(word + " Tally", variable, "UI/Digits/Tally ", 255, y, digitW, digitH, 3, tags, false, 1, &shown);
        shown.push_back(i.Image(word + " Percent", D(255, y), D(255 + digitW, y + digitH), "UI/Digits/Tally percent.png", {1, 1, 1, 1}, tags, false));
    };
    stat("Kills", 56, "TallyKills");
    stat("Items", 80, "TallyItems");
    stat("Secret", 104, "TallySecrets");

    shown.push_back(i.Word("Time", 50, 138, "Time", tags, false));
    const float secondsRight = 255.0f + digitW, colonRight = secondsRight - digitW * 2.0f;
    i.PictureNumber("Minutes Tally", "TallyMinutes", "UI/Digits/Tally ", colonRight - digitW, 138, digitW, digitH, 2, tags, false, 1, &shown);
    shown.push_back(i.Image("Clock Colon", D(colonRight - digitW, 138), D(colonRight, 138 + digitH), "UI/Digits/Tally colon.png", {1, 1, 1, 1}, tags, false));
    i.PictureNumber("Seconds Tally", "TallySeconds", "UI/Digits/Tally ", secondsRight, 138, digitW, digitH, 2, tags, false, 2, &shown);

    {
        const ID prompt = i.WordCentred("Continue Prompt", 172, "Continue", tags, false);
        i.At(prompt).GetComponent<ComponentUISprite>()->isActive = false;
        shown.push_back(prompt);
    }

    const ID tally = i.Add("Tally", {0, 0}, {0, 0}, tags, false);
    AddLua(i.At(tally), "Scripts/UI/IntermissionTally");
    shown.push_back(tally);

    // The whole screen is the button. See-through, and on top of the rest.
    {
        const ID entityID = i.Image("Next Level", {0, 0}, {1, 1}, "", {1, 1, 1, 0}, tags, false);
        Entity& e = i.At(entityID);
        auto* button = e.AddComponent<ComponentUIButton>();
        button->hoverColor = button->normalColor;
        button->pressedColor = button->normalColor;

        const std::vector<DirectCall> goCalls = {Self("Go"), Tagged("Intermission", "Hide")};
        PayloadLuaSignal picked;
        picked.name = "Menu Pick Next Level";
        e.events.push_back(Ev(PayloadUIButtonRelease{}, goCalls, If("TallyDone", EQ, 1)));
        e.events.push_back(Ev(PayloadUIButtonRelease{}, {Self("Skip")}, If("TallyDone", EQ, 0)));
        e.events.push_back(Ev(picked, goCalls));
        e.dispatches.push_back(Dp("Go", PayloadDispatchResume{}));
        // The level the exit asked for (LevelExit.lua), else the next listed one.
        AddLua(e, "Scripts/UI/IntermissionNext");
        e.dispatches.push_back(Dp("Go", PayloadDispatchEntityCallFunction{"GoOn"}));
        e.dispatches.push_back(Dp("Skip", SetVar("TallySkip", 1)));
        shown.push_back(entityID);
    }

    for (const ID entityID : shown) i.Showable(entityID);
}

// Doom's story text: a picture and letters typed over it. Scripts/UI/TextScreen.lua,
// on the Text Screen prefab in the level, fills both in and moves on.
inline void BuildTextScreen(LayoutB& t) {
    t.Image("Black", {0, 0}, {1, 1}, "", {0, 0, 0, 1});
    t.Image("Background", D(0, 0), D(320, 200), "UI/Pictures/BOSSBACK.png", {1, 1, 1, 1}, {"Text Screen Background"});
    // Doom's text starts 10 pixels in from the top left.
    t.Label("Text", D(10, 10), "", 43.2f, {0.92f, 0.92f, 0.92f, 1}, kHudFont, {"Text Screen Text"});
}

// Shown by the exported game while the next level's pictures and sounds load
// (Project Settings > Asset Loading). Only drawn, no scripts run: black and one word.
inline void BuildLoading(LayoutB& l) {
    l.Image("Black", {0, 0}, {1, 1}, "", {0, 0, 0, 1});
    l.WordCentred("Loading", (200.0f - WordSize("Loading").second) * 0.5f, "Loading");
}

inline void BuildVictory(LayoutB& v) {
    const std::vector<Str> tags = {"Victory"};
    std::vector<ID> shown;

    // Stays enabled: a disabled entity only runs its Enable dispatch.
    const ID control = v.Add("Victory Control", {0, 0}, {0, 0}, tags);
    v.At(control).dispatches.push_back(Dp("Show", PayloadDispatchPause{}));
    v.At(control).dispatches.push_back(Dp("Show", SetVar("MenuState", 2)));

    shown.push_back(v.Image("Black", {0, 0}, {1, 1}, "", {0, 0, 0, 1}, tags, false));
    shown.push_back(v.Image("Background", D(0, 0), D(320, 200), "UI/Pictures/BOSSBACK.png", {1, 1, 1, 1}, tags, false));
    shown.push_back(v.WordCentred("Title", 18, "You Win", tags, false, 2.0f));
    shown.push_back(v.Label("Text", D(40, 76), "The invasion is over. For now.", 44, {1, 0.85f, 0.2f, 1}, kHudFont, tags, false));
    shown.push_back(v.Label("Text 2", D(40, 100), "Change this text in the", 44, {1, 0.85f, 0.2f, 1}, kHudFont, tags, false));
    shown.push_back(v.Label("Text 3", D(40, 112), "Victory UI layout.", 44, {1, 0.85f, 0.2f, 1}, kHudFont, tags, false));

    PayloadDispatchLoadLevel menu;
    menu.levelName = "Main Menu";
    shown.push_back(v.Button("Main Menu", 110, 170, "Main Menu",
        {Dp("Go", PayloadDispatchResume{}), Dp("Go", menu)}, {Tagged("Victory", "Hide")}, tags, false));
    shown.push_back(v.Cursor("Victory", false));

    for (const ID entityID : shown) v.Showable(entityID);
}

// How wide `text` is in Fonts/Classic HUD.ttf at font size 43.2 (one font pixel per
// Doom pixel of height), in Doom's 320 x 200 pixels. Glyph widths are
// Tools/FpsKit/letters.py's; ttf.py puts 2 pixels after each glyph and makes a space 5.
// Doom's pixels are 1.2 times taller than wide, so a square font pixel is 1.2 of them across.
inline float HudTextWidth(const Str& text) {
    float width = 0.0f;
    for (const char c : text) {
        const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        int w = 6;
        if (u == ' ') { width += 5.0f; continue; }
        if (u == 'I' || u == '1' || u == '-') w = 4;
        else if (u == 'M' || u == 'N' || u == 'W' || u == '%') w = 7;
        else if (u == '.' || u == ',' || u == '!' || u == '\'' || u == ':') w = 2;
        else if (u == '(' || u == ')') w = 3;
        width += static_cast<float>(w + 2);
    }
    return (width - 2.0f) * 1.2f;
}

// New Game -> Choose Skill Level, as Doom's: Freedoom's five skill names, the skull
// starting on the third, and Nightmare asking first. Scripts/UI/NewGame.lua starts the
// game; Select Level leads here too, remembering which level was picked. Laid out like
// the kit's other menus (under the logo) rather than at Doom's spots, which cover it.
inline void BuildSkillMenu(LayoutB& m, const std::vector<Str>& fromMain, const std::vector<Str>& fromLevels) {
    const std::vector<Str> skills = {"Skill Menu"};
    const std::vector<Str> question = {"Nightmare Question"};
    constexpr float x = 28.0f, top = 76.0f;

    // Stays enabled: shows and hides the rest when NewGame.lua fires its signals.
    {
        Entity& control = m.At(m.Add("Skill Control", {0, 0}, {0, 0}));
        const auto on = [&](const Str& signal, std::vector<DirectCall> calls) {
            PayloadLuaSignal payload;
            payload.name = signal;
            control.events.push_back(Ev(payload, std::move(calls)));
        };
        const auto backTo = [&](const std::vector<Str>& shownTags) {
            std::vector<DirectCall> calls = {Tagged("Skill Menu", "Hide")};
            for (const Str& tag : shownTags) calls.push_back(Tagged(tag, "Show"));
            return calls;
        };
        on("Nightmare Ask", {Tagged("Skill Menu", "Hide"), Tagged("Nightmare Question", "Show")});
        on("Nightmare Cancel", {Tagged("Nightmare Question", "Hide"), Tagged("Skill Menu", "Show")});
        on("Skill Back To Main", backTo(fromMain));
        on("Skill Back To Levels", backTo(fromLevels));
    }

    m.Showable(m.Word("Choose Skill Title", x, MenuY(top, -1), "Choose Skill Level", skills, false));
    for (int skill = 1; skill <= 5; ++skill) {
        const Str word = "Skill " + std::to_string(skill);
        const ID button = m.Button(word, x, MenuY(top, skill - 1), word, {Dp("Go", PayloadDispatchEntityCallFunction{"ChooseSkill"})}, {}, skills, false);
        ComponentScript& script = AddLua(m.At(button), "Scripts/UI/NewGame");
        script.publicValues["skill"] = skill;
        if (skill == 5) script.publicValues["askFirst"] = true;
        m.Showable(button);
    }
    {
        const ID back = m.Button("Skill Back", x, MenuY(top, 5), "Back", {Dp("Go", PayloadDispatchEntityCallFunction{"GoBack"})}, {}, skills, false);
        AddLua(m.At(back), "Scripts/UI/NewGame").publicValues["escapeGoesBack"] = true;
        m.Showable(back);
    }
    m.Showable(m.Cursor("Skill Menu", false, 3));

    // Doom's question, word for word. Y starts at skill 5; N, Space or Escape go back.
    m.Showable(m.Image("Nightmare Dim", {0, 0}, {1, 1}, "", {0, 0, 0, 0.45f}, question, false));
    const std::vector<Str> lines = {"Are you sure? This skill level", "isn't even remotely fair.", "", "Press Y or N."};
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const float y = 100.0f - static_cast<float>(lines.size()) * 5.0f + static_cast<float>(i) * 10.0f;
        const ID line = m.Label("Nightmare Line " + std::to_string(i + 1), D((320.0f - HudTextWidth(lines[i])) * 0.5f, y), lines[i], 43.2f,
                                {0.9f, 0.1f, 0.1f, 1}, kHudFont, question, false);
        if (i == 0) {
            ComponentScript& script = AddLua(m.At(line), "Scripts/UI/NewGame");
            script.publicValues["isQuestion"] = true;
            script.publicValues["skill"] = 5;
        }
        m.Showable(line);
    }
}

inline void BuildMainMenu(LayoutB& m) {
    m.Image("Black", {0, 0}, {1, 1}, "", {0, 0, 0, 1});
    m.Image("Background", D(0, 0), D(320, 200), "UI/Pictures/TITLEPIC.png");

    constexpr float x = 28.0f, top = 92.0f;
    const std::vector<Str> items = {"Main Items"};
    const std::vector<Str> list = {"Level List"};
    // The arrows have their own tag, so the skull's Up and Down skip them.
    const std::vector<Str> arrows = {"Level Arrows"};

    // New Game leads to the skill list; NewGame.lua starts the first level after this menu.
    {
        const ID button = m.Button("New Game", x, MenuY(top, 0), "New Game", {Dp("Go", PayloadDispatchEntityCallFunction{"ChooseLevel"})},
                                   {Tagged("Main Items", "Hide"), Tagged("Skill Menu", "Show")}, items);
        AddLua(m.At(button), "Scripts/UI/NewGame");
        m.Showable(button);
    }
    m.Showable(m.Button("Select Level", x, MenuY(top, 1), "Select Level", {},
                        {Tagged("Main Items", "Hide"), Tagged("Level List", "Show"), Tagged("Level Arrows", "Show")}, items));
    m.Showable(m.Button("Options", x, MenuY(top, 2), "Options", {},
                        {Tagged("Main Items", "Hide"), Tagged("Options Menu", "Show")}, items));
    m.Showable(m.Button("Quit", x, MenuY(top, 3), "Quit Game", {Dp("Go", PayloadDispatchQuit{})}, {}, items));
    AddOptions(m, x, top, "Main Items");
    m.Showable(m.Cursor("Main Items"));

    // Choosing a level replaces the main list, as Doom's episode menu does. One level
    // at a time, from Project Settings > Levels: Scripts/UI/LevelSelect.lua.
    m.Showable(m.Word("Choose Level", x, MenuY(top, -1), "Choose Level", list, false));
    {
        const float rowY = MenuY(top, 0), right = 320.0f - x;
        const auto [arrowW, arrowH] = WordSize("Arrow Left");
        const float arrowSpace = static_cast<float>(arrowW) + 6.0f;

        // The name and "2 / 4" under it: LevelSelect.lua writes, centres and colours them.
        m.Showable(m.Label("Level Name", D(x + arrowSpace, rowY), "", 64.8f, {0.86f, 0.1f, 0.1f, 1}, kHudFont, list, false));
        m.Showable(m.Label("Level Count", D(150, rowY + 22), "", 43.2f, {0.7f, 0.7f, 0.7f, 1}, kHudFont, list, false));

        // Clicking the name picks it. See-through, across the whole row so the skull sits
        // left of the arrows; the arrows come later, so they win the clicks on them.
        const ID choice = m.Image("Level Choice", D(x, rowY), D(right, rowY + static_cast<float>(arrowH)), "",
                                  {1, 1, 1, 0}, {"Level List", "Level Picker"}, false);
        m.MakeButton(choice, "Level Choice", {Dp("Go", PayloadDispatchEntityCallFunction{"ChooseLevel"})},
                     {Tagged("Level List", "Hide"), Tagged("Level Arrows", "Hide"), Tagged("Skill Menu", "Show")});
        m.At(choice).dispatches.push_back(Dp("Previous", PayloadDispatchEntityCallFunction{"PreviousLevel"}));
        m.At(choice).dispatches.push_back(Dp("Next", PayloadDispatchEntityCallFunction{"NextLevel"}));
        AddLua(m.At(choice), "Scripts/UI/LevelSelect").publicValues["arrowSpace"] = arrowSpace * 0.75f / 320.0f;
        m.Showable(choice);

        m.Showable(m.Button("Previous Level", x, rowY, "Arrow Left", {}, {Tagged("Level Picker", "Previous")}, arrows, false));
        m.Showable(m.Button("Next Level", right - static_cast<float>(arrowW), rowY, "Arrow Right", {},
                            {Tagged("Level Picker", "Next")}, arrows, false));
    }
    m.Showable(m.Button("Back", x, MenuY(top, 2), "Back", {},
                        {Tagged("Level List", "Hide"), Tagged("Level Arrows", "Hide"), Tagged("Main Items", "Show")}, list, false));
    m.Showable(m.Cursor("Level List", false));

    BuildSkillMenu(m, {"Main Items"}, {"Level List", "Level Arrows"});
}

inline LayoutIDs MakeLayouts() {
    LayoutIDs ids;
    BuildLayout("HUD", ids.hud, BuildHud);
    BuildLayout("Pause Menu", ids.pause, BuildPause);
    BuildLayout("Death Screen", ids.death, BuildDeath);
    BuildLayout("Intermission", ids.intermission, BuildIntermission);
    BuildLayout("Victory", ids.victory, BuildVictory);
    BuildLayout("Main Menu", ids.mainMenu, BuildMainMenu);
    BuildLayout("Text Screen", ids.textScreen, BuildTextScreen);
    BuildLayout("Loading", ids.loading, BuildLoading);
    return ids;
}
