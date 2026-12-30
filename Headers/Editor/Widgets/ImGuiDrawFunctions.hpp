//
// Created by berke on 6/2/2026.
//

#ifndef TILKY_ENGINE_IMGUIDRAWFUNCTIONS_HPP
#define TILKY_ENGINE_IMGUIDRAWFUNCTIONS_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <SDL3/SDL_scancode.h>

#include "Headers/Objects/Level.hpp"
#include "Headers/Objects/Entity.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Objects/Components.hpp"

struct FlipbookFrameCall;

// ImGuiDrawFunctions.hpp
// Shared inspector/menu drawing functions for Map Editor and Runtime Editor.

namespace ImGuiDrawFunctions {

    struct EntityInspectorState {
        // For inspectors that aren't the level's (the prefab editor): the
        // entity window's title (with its own "###id") and no Delete.
        std::string windowTitle;
        // Drawn into the window that's open, as a child filling what's left
        // of it, instead of one of its own (the prefab editor).
        bool embedded = false;
        bool allowDelete = true;
        // The Delete key deletes too. Off for the UI editor, which has its own key.
        bool allowDeleteKey = true;
        // A Snap to Floor toggle button, for inspectors of a level's
        // entities. The caller fills in snapToFloorOn (and snapToFloorBlocked:
        // a Height Mode other than Free wins) before drawing; a click only
        // sets snapToFloorRequested, and the caller toggles and clears it.
        // Centralise on Sector comes with it, as a plain button
        // (centreInSectorRequested).
        bool allowSnapToFloor = true;
        // Play and Stop on Particle Emitters. Only where the view can show them.
        bool allowParticlePreview = false;
        // The window's close button (off for the editor's Inspector panel,
        // which always stays open).
        bool closeButton = true;
        bool snapToFloorOn = false;
        bool snapToFloorBlocked = false;
        bool snapToFloorRequested = false;
        bool centreInSectorRequested = false;

        // Snap to Wall (Headers/Editor/WallSnap.hpp), shown with Snap to Floor.
        // The caller fills in wallSnapStatus and wallSnapGap every frame
        // before drawing; the controls only set the requests below.
        enum class WallSnapStatus { Off, Picking, Snapped };
        bool allowSnapToWall = true;
        WallSnapStatus wallSnapStatus = WallSnapStatus::Off;
        float wallSnapGap = 0.0f;
        bool wallSnapButtonRequested = false; // Snap to Wall, Cancel or Disable Snap, by status
        bool switchSidesRequested = false;
        bool wallSnapGapChanged = false;       // wallSnapGap holds the new value
        // Drawn at the top of the entity window, e.g. the prefab editor's Save row.
        std::function<void()> drawExtras;
    };

    // A key binding button: click, then press a key; Escape or a second
    // click cancels, right click clears it (SDL_SCANCODE_UNKNOWN). `id`
    // keeps the button's ImGui ID unique.
    void KeyBindButton(const char* id, SDL_Scancode* key, float width = 160.0f);

    // ── Spacing utility ───────────────────────────────────────────────────────
    void PutSpace(int n);

    // ── Rows and foldouts shared by the inspectors and the Editor panel ───────
    // Every row has its label on the left and its field in one value column,
    // the same column the property tables use, so fields line up everywhere.

    // The width labels get at the cursor's indentation.
    float LabelColumnWidth();
    // Where the value column starts, from the cursor.
    float ValueColumnOffset();
    // Draws `label` and moves to the value column; the next item fills it.
    // With nothing to show ("##x") there is no label column.
    void RowLabel(const char *label);
    // The same, returning "##label" for the widget's own (hidden) label:
    // ImGui::DragFloat(LabelRow(Get("...")).c_str(), &value).
    std::string LabelRow(const std::string &label);
    // A checkbox in the value column with its label on its right. A label too
    // long for the column starts at the left edge instead.
    bool CheckboxRow(const char *label, bool *value);
    // A small "back to default" icon button.
    bool ResetIconButton(const char *id);

    // A collapsible section. Its open state is kept in the user settings under
    // `key`, so `key` must tell sections apart that should open on their own.
    // `count` > 0 is shown after the title. A non-null `menuPressed` adds a ⋮
    // button at the right end (also on right-click). `onHeaderItem` runs right
    // after the header item, for a tooltip or a drop target on it. `sub`: a
    // section inside another one, with only a triangle (MiniHeader's look).
    bool FoldoutSection(const std::string &title, const std::string &key, int count = -1, bool defaultOpen = true,
                        bool *menuPressed = nullptr, const std::function<void()> &onHeaderItem = {}, bool sub = false);

    // Grey header colours, for component headers and texture frames; sections
    // keep the theme's accent, as in World Settings.
    void PushQuietHeaderStyle();
    void PopQuietHeaderStyle();

    // ── Inspector windows ─────────────────────────────────────────────────────
    // Returns true when the caller should delete the object.
    // `open`      – pointer to the bool controlling window visibility (may be null)
    // `draggable` – use DragFloat widgets instead of InputFloat
    // The header shows the object's own stable ID (sector.id / wall.id) -
    // the same number the hierarchy shows - never its vector index.

    // A non-null copyRequested adds a Copy button to the header; it is set to
    // true on the frame the button is pressed.
    // Make Door, picked on one of the sector's floors with its settings.
    // The caller makes the door (MapEditorInternal::MakeDoor).
    // Make Door's textures (texture field form). Empty: that part keeps
    // what it has. Door: walls with a sector behind them (their Top);
    // track: one-sided walls (their Top); ceiling / floor: the door floor's.
    struct MakeDoorTextures {
        std::string door;
        std::string track;
        std::string ceiling;
        std::string floor;
    };

    struct MakeDoorRequest {
        int floorIndex = -1; // -1: nothing picked
        float lip = 4.0f;
        float wait = 3.0f;
        MakeDoorTextures textures;

        // Make Teleporter, on the same inspector. Its destination is picked
        // on the 2D map, so only an inspector there sets teleporterAllowed.
        bool teleporterAllowed = false;
        int teleporterFloorIndex = -1; // -1: not pressed

        // Make Lift, with MapEditorInternal::makeLiftSettings.
        int liftFloorIndex = -1; // -1: not pressed

        // Sector presets (SectorPreset.hpp). The inspector only asks; the
        // caller runs the action as its own undo step, since most of them
        // change other sectors too (MapEditorInternal::RunSectorPresetAction).
        enum class PresetAction { None, Apply, SaveAs, RevertUnit, ApplyUnit, RevertAll, ApplyAll, Unlink };
        PresetAction presetAction = PresetAction::None;
        std::string presetReference; // Apply, SaveAs: the file
        std::string presetUnit;      // RevertUnit, ApplyUnit
        std::uint32_t presetParts = 0; // SaveAs
        int presetFloor = -1;          // which link: -1 the sector's own (SectorPreset::kWholeSector), else a floor's
    };

    // A non-null windowId puts the window under that ImGui ID ("Title###id"),
    // so inspectors of different kinds can share one window - the Map
    // Editor's single inspector. Null keeps each kind in its own window.
    // Asks the next sector/wall inspectors drawn for this object to open the
    // clicked part: a floor's section with its Floor or Ceiling tab, or the
    // wall's Textures section with its Top/Bottom/Middle tab, scrolled into
    // view. Used by the 3D view's right-click. Dropped once used, or after a
    // few frames if that object's inspector isn't drawn.
    void FocusSectorSurface(ID sectorID, int floorIndex, bool ceiling);
    void FocusWallSurface(ID wallID, WallSurfaceSlot slot);

    bool DrawSectorEditor   (Sector &sector, bool *open, bool draggable, bool *copyRequested = nullptr,
                             MakeDoorRequest *makeDoorRequest = nullptr, const char *windowId = nullptr);
    // The wall inspector's Gateway section. The inspector never changes the
    // link itself (two-way changes the other wall too, which the inspector's
    // own undo step wouldn't hold): the caller applies a set request with
    // MapEditorInternal::SetGatewayLink.
    struct GatewayRequest {
        bool set = false; // out: link `target` (INVALID_ID: remove it)
        ID target = INVALID_ID;
        bool twoWay = true;
    };

    // A non-null openSectorRequest adds buttons for the wall's sectors under
    // the header; it is set to the pressed one's ID on that frame. A
    // non-null gatewayRequest adds the Gateway section.
    bool DrawWallEditor     (Wall   &wall,   bool *open, bool draggable, const char *windowId = nullptr,
                             ID *openSectorRequest = nullptr, GatewayRequest *gatewayRequest = nullptr);
    bool DrawLinedefEditor  (Linedef &linedef, bool *open, bool draggable, const char *windowId = nullptr);
    // The .sectorpreset editor window (opened from the Asset Browser or a
    // linked sector's Open), drawn every frame; it does nothing while closed.
    void OpenSectorPresetEditor(const std::string& reference);
    void DrawSectorPresetEditor();
    // The editor follows its file when the Asset Browser moves it.
    void SectorPresetFileMoved(const std::string& oldReference, const std::string& newReference);
    // Its file is getting the same change: the open copy follows. `edit` gets a level with only its sector.
    void EditOpenSectorPreset(const std::function<void(Level&)>& edit);

    // A dropdown over the project's message templates. `levelOption` adds
    // "Level Default" (LEVEL_MESSAGE_TEMPLATE) at the top. True when changed.
    bool DrawMessageTemplateCombo(const char *id, MessageTemplateID &messageTemplate, bool levelOption);

    // The ⋮ menu button the component cards use, `size` pixels square, at the
    // cursor. True when clicked.
    bool MenuDotsButton(const char *id, float size);

    // A menu item with a tooltip, and the same in red for Delete / Remove.
    bool MenuAction(const std::string &label, const char *tooltipKey = nullptr, bool enabled = true);
    bool DangerMenuAction(const std::string &label, const char *tooltipKey = nullptr, bool enabled = true);

    // A collapsible row inside a component: only the triangle, the caller draws
    // the title over it. Open = ImGui::TreePop() is needed.
    bool MiniHeader(const char *id);

    // The field for a script value of any type, lists and dictionaries too.
    // True if it changed.
    bool DrawScriptValue(const ScriptFieldType &type, const std::string &label, ScriptValue &value);

    // The level's own Events and Dispatches sections (World Settings).
    void DrawLevelEventSections(Level &level, bool draggable);
    // An entity's Events and Dispatches sections, each list one prefab
    // field. Call between BeginPrefabFields(entity, -1, 0) and EndPrefabFields.
    void DrawEntityEventSections(Entity &entity, bool draggable);
    // The entity window: every component is a foldout section in it. UI
    // entities (with a UI Transform) use it too, without the world-only parts:
    // the snap buttons, Height Mode, Parent.
    bool DrawEntityEditor(Entity &entity, EntityInspectorState &state, bool *open, bool draggable);

    // The fields of one component (`instanceID` is a ScriptInstanceID for
    // scripts), without a header - what a foldout shows when open. Call
    // between BeginPrefabFields/EndPrefabFields for that component.
    void DrawComponentFields(Entity &entity, int componentType, std::uint64_t instanceID, bool draggable);

    // One component's foldout header, Unity style: the arrow, an Enabled
    // checkbox when `enabled` is set, the label, and a menu button (also on
    // right-click) with Move Up / Move Down, the prefab Revert / Apply items
    // and Remove. Open or closed is remembered per component type in the
    // user settings. The caller acts on what the result asks for.
    struct ComponentHeader {
        std::string label;
        int componentType = -1;        // CMP_*
        std::uint64_t instanceID = 0;
        bool *enabled = nullptr;
        const char *enabledTooltip = nullptr;
        bool canMoveUp = false;
        bool canMoveDown = false;
        bool canRemove = true;
        // Runs right after the header item, for drag and drop onto it.
        std::function<void()> onHeaderItem;
        // Adds items to the menu, above Remove.
        std::function<void()> drawMenuItems;
    };

    struct ComponentHeaderResult {
        bool open = false;
        bool enabledChanged = false;
        bool removeRequested = false;
        bool moveUpRequested = false;
        bool moveDownRequested = false;
    };

    ComponentHeaderResult DrawComponentHeader(const Entity &entity, const ComponentHeader &header);

    // The Persist Between Levels checkbox and, while it's ticked, the
    // persistence key. Call between BeginPrefabFields(entity,
    // -1, 0) and the components.
    void DrawPersistenceFields(Entity &entity);
    void SmallMetaText(const char* fmt, ...);
    void Tooltip(const char *text);
    // Also on a greyed out item, to say why it is.
    void TooltipEvenDisabled(const char *text);
    void BeginSection(const char *label);
    void FieldWidth(float width = 200.0f);
    void EndSection();
    bool DangerButton(const char *label);
    void DrawInspectorHeader(const char *kind, const char *detail = nullptr);

    // The 8 directional texture slots, laid out as a compass for 90/45-degree
    // sprites. Shared by the Sprite inspector and the flipbook editor.
    void DrawDirectionalTextureSlots(std::array<std::string, 8>& textures, SideCount sideCount);

    // The dispatches a flipbook frame calls, for the flipbook editor. The
    // names offered are those of the level's entities playing `flipbookFile`
    // (or having the tag). True when something changed.
    bool DrawFlipbookFrameCalls(std::vector<FlipbookFrameCall>& calls, const std::string& flipbookFile);

    // ── Prefab instance marks ─────────────────────────────────────────────────
    // Between BeginPrefabFields and EndPrefabFields, each PrefabField scope
    // wraps one field's widgets. When the entity is a prefab instance and
    // overrides that field, the field is tinted with a bar in the margin;
    // right-clicking it offers Revert / Apply to Prefab. Does nothing for
    // other entities. componentType -1 = the entity's own fields (enabled,
    // tags); field names are level.bson's keys ("color", "publicValues/speed").
    void BeginPrefabFields(Entity &entity, int componentType, std::uint64_t instanceID);
    void EndPrefabFields();

    class PrefabField {
    public:
        explicit PrefabField(std::string fieldName);
        ~PrefabField();
        PrefabField(const PrefabField&) = delete;
        PrefabField& operator=(const PrefabField&) = delete;
    private:
        std::string field;
        bool active = false;
        bool overridden = false;
        float startY = 0.0f;
    };

    // The "Prefab: <file>" bar with Open / Apply All / Revert All / Unpack
    // and the removed components, at the top of an instance's entity window.
    void DrawPrefabInstanceBar(Entity &entity);

    // Component headers on an instance: "+ " before added components'
    // labels and a margin bar on headers with overrides (DrawPrefabCardMarks
    // goes right after the header item). Their Revert / Apply items are in
    // the header's menu.
    std::string PrefabCardLabel(const Entity &entity, int componentType, std::uint64_t instanceID, const std::string &label);
    void DrawPrefabCardMarks(const Entity &entity, int componentType, std::uint64_t instanceID);

    // A Revert, Apply, Restore or Unpack picked in the entity window. After
    // DrawEntityEditor its caller runs it, and keeps an undo step for it: it
    // can add and remove entities, so references to any end there.
    [[nodiscard]] bool HasPrefabAction();
    void RunPrefabAction();
    // What the picked action is called in the undo history.
    [[nodiscard]] const char* PrefabActionLabelKey();

    // ── Runtime-only HUD overlay ──────────────────────────────────────────────
    // Compact keybind hint shown only in Runtime Editor.
    // Call once per frame after all other ImGui windows.
    void DrawRuntimeHUD();

    // ── Toast notification ────────────────────────────────────────────────────
    // One short message at the bottom centre of the window for `duration`
    // seconds; a new one replaces it. Call DrawNotification once per frame,
    // after the other windows.
    void ShowNotification(const char *msg, bool isError = false, float duration = 3.0f);

    // A dropdown of the current level's event variables and the project's
    // global ones, starting with "(none)" (0).
    bool DrawEventVariablePicker(const char *label, EventVariableID &id, float width);
    void DrawNotification(float dt);
    // Same, but centred horizontally with its top edge at `topY` (screen
    // pixels) instead of at the bottom of the window.
    void DrawNotificationBelow(float dt, float topY);

    // An undo history: `undoLabels` oldest first, `redoLabels` in the order
    // they would be redone, `initialLabel` for the state before them all.
    // Newest at the top, the current state highlighted and the redo steps
    // greyed. Returns how many undo steps the clicked row has done
    // (0 for the initial state), or -1 when nothing was clicked.
    int DrawHistoryList(const std::vector<std::string>& undoLabels,
                        const std::vector<std::string>& redoLabels,
                        const std::string& initialLabel);

    // ── Mouse/keyboard focus control ──────────────────────────────────────────
    // focus=true  → allow mouse input into ImGui
    // focus=false → disable mouse from ImGui (game has it)
    void SetImGuiFocus(bool focus);

} // namespace ImGuiDrawFunctions

#endif //TILKY_ENGINE_IMGUIDRAWFUNCTIONS_HPP