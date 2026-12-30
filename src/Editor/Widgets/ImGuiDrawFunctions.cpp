// ImGuiDrawFunctions.cpp  –  Revamped inspector UI
// Created by berke on 6/2/2026.  Revamped for cleaner tool-style inspector.
//
// Changes vs original
// ───────────────────
// • Local helpers: DrawInspectorHeader, BeginSection/EndSection,
//   DangerButton, SmallMetaText, Tooltip, FieldWidth, ResetDragFloat3
// • Sector  : Heights / Textures / Colors / Lighting groups + validation warning
// • Wall    : Sector Links / Appearance / Texture Offset groups
// • Entity  : Summary card, component rows as cards, compact Add-Component panel
// • Component: field groups per component type (Movement, Jumping, Attenuation…)
// • Danger (Delete) buttons are red; Close is plain; both live at the bottom
// • IDs shown as small disabled metadata text
// • Input widths are consistent (FieldWidth helper)
// • ImGui focus flags: inspector windows use ImGuiWindowFlags_NoNav so they
//   do not hijack keyboard during runtime – WASD/Space/CTRL stay functional
// • DrawRuntimeHUD: compact transparent overlay with keybind hints

#include "Headers/Editor/Widgets/ComponentClipboard.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include <array>
#include <bit>
#include <span>
#include <tuple>
#include <optional>
#include <cctype>
#include <cfloat>
#include <map>
#include <cstring>
#include <string>
#include <algorithm>
#include <climits>
#include <filesystem>
#include <Headers/Runtime/LevelSystem.hpp>

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/Gateways.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"
#include "Headers/Runtime/Sound/SoundManager.hpp"
#include "Headers/Objects/FlipbookAsset.hpp"
#include "Headers/Objects/ModelAnimationAsset.hpp"
#include "Headers/Runtime/Gameplay/ModelAnimationSystem.hpp"
#include "Headers/Runtime/Renderer/ModelRig.hpp"
#include "Headers/Runtime/Gameplay/FlipbookSystem.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/EventFields.hpp"
#include "Headers/Runtime/EventSystem.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"
// #include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

// ─────────────────────────────────────────────────────────────────────────────
//  Internal helpers (anonymous namespace)
// ─────────────────────────────────────────────────────────────────────────────
namespace {

    // ── Component label lookup ────────────────────────────────────────────────

    static const char *GetComponentLabelKey(const int componentType) {
        switch (componentType) {
    #define COMPONENT_LABEL_CASE(Type, Bit, Storage, LabelKey) \
    case Bit: return LabelKey;
            TILKY_COMPONENTS(COMPONENT_LABEL_CASE)
    #undef COMPONENT_LABEL_CASE
            default: return "bug.unknown";
        }
    }

    static std::string GetComponentDisplayName(const int componentType) {
        return Localisation::Get(GetComponentLabelKey(componentType));
    }

    // ── AddEditorComponent (unchanged logic, just moved inside anon ns) ───────

    // Every component except Transform can be added again; each add makes a
    // new instance after the existing ones.
    template<typename T>
    static void AddEditorComponent(Entity &entity) {
        Level &level = LevelManager::CurrentLevel();

        if constexpr (std::is_same_v<T, ComponentPlayerController>) {
            const ComponentInstanceID controllerID = entity.AddComponent<ComponentPlayerController>()->instanceID;
            if (!entity.HasComponent<ComponentRigidbody>())  entity.AddComponent<ComponentRigidbody>();
            if (!entity.HasComponent<ComponentCollider>())    entity.AddComponent<ComponentCollider>();
            if (!entity.HasComponent<ComponentCamera>())      entity.AddComponent<ComponentCamera>();
            // A player added in the editor takes over, camera and all.
            level.ActivatePlayerController(*level.playerControllers.GetInstance(controllerID));
            level.ActivateCamera(*entity.GetComponent<ComponentCamera>());
        }
        else if constexpr (std::is_same_v<T, ComponentCamera>) {
            // A camera added in the editor takes over.
            level.ActivateCamera(*entity.AddComponent<ComponentCamera>());
        }
        else if constexpr (std::is_same_v<T, ComponentScript>) {
            // Deliberately unconditional: ScriptComponentStorage already
            // supports several scripts per Entity (each AddScript() call
            // gets its own fresh instance ID), so "Add Component -> Script"
            // always appends a new instance rather than being a no-op after
            // the first one - see the per-instance row list in
            // DrawEntityEditor.
            ComponentScript &script = entity.AddScript();
            script.enabled = true;
            script.fileName.clear();
            script.publicValues.clear();
            script.schemaHash = 0;
        }
        else if constexpr (std::is_same_v<T, ComponentUIText> || std::is_same_v<T, ComponentUIButton> || std::is_same_v<T, ComponentUIToggle>) {
            if (T *component = entity.AddComponent<T>()) DefaultAssets::ApplyTo(*component);
        }
        else if (!IsSingleComponent<T> || !entity.HasComponent<T>()) entity.AddComponent<T>();
    }

    // Moves a component to `newIndex` among its entity's components of the
    // same type (the inspector's drag-to-reorder). Index 0 is the "first" one
    // that entity.<component> returns in Lua.
    template<typename Storage>
    static bool MoveInStorage(Storage &storage, const std::uint64_t instanceID, const size_t newIndex) {
        return storage.MoveOnOwner(instanceID, newIndex);
    }

    // Set from EntityInspectorState each time the entity inspector draws.
    static bool particlePreviewAllowed = false;

    static void MoveComponentInstance(const int componentType, const std::uint64_t instanceID, const size_t newIndex) {
        Level &level = LevelManager::CurrentLevel();

        switch (componentType) {
    #define MOVE_COMPONENT_CASE(Type, Bit, Storage, LabelKey) \
    case Bit: MoveInStorage(level.Storage, instanceID, newIndex); break;
            TILKY_COMPONENTS(MOVE_COMPONENT_CASE)
    #undef MOVE_COMPONENT_CASE
            default: break;
        }
    }

    // The instance IDs of the entity's components of one type, in order.
    // Scripts use their ScriptInstanceIDs.
    template<typename T>
    static std::vector<std::uint64_t> ComponentInstancesOf(Entity &entity) {
        std::vector<std::uint64_t> result;
        for (const T *component : entity.GetComponents<T>()) result.push_back(component->instanceID);
        return result;
    }

    template<typename T>
    static void RemoveEditorComponent(Entity &entity, const std::uint64_t instanceID) {
        if constexpr (std::is_same_v<T, ComponentScript>) entity.RemoveScript(instanceID);
        else if constexpr (IsSingleComponent<T>) entity.RemoveComponent<T>();
        else entity.RemoveComponentInstance<T>(instanceID);
    }

    static void RemoveEditorComponentByType(Entity &entity, const int componentType, const std::uint64_t instanceID) {
        switch (componentType) {
    #define REMOVE_EDITOR_COMPONENT_CASE(Type, Bit, Storage, LabelKey) \
    case Bit: RemoveEditorComponent<Type>(entity, instanceID); break;
            TILKY_COMPONENTS(REMOVE_EDITOR_COMPONENT_CASE)
    #undef REMOVE_EDITOR_COMPONENT_CASE
            default: break;
        }
    }

    static void AddEditorComponentByType(Entity &entity, const int componentType) {
        switch (componentType) {
    #define ADD_EDITOR_COMPONENT_CASE(Type, Bit, Storage, LabelKey) \
    case Bit: AddEditorComponent<Type>(entity); break;
            TILKY_COMPONENTS(ADD_EDITOR_COMPONENT_CASE)
    #undef ADD_EDITOR_COMPONENT_CASE
            default: break;
        }
    }

    // ── Input helpers (unchanged signatures) ─────────────────────────────────

    bool InputID(const char *label, ID &value) {
        int displayValue = (value == INVALID_ID) ? -1 : static_cast<int>(value);
        if (!ImGui::DragInt(label, &displayValue, 0.1f, -1, INT_MAX)) return false;
        value = (displayValue < 0) ? INVALID_ID : static_cast<ID>(displayValue);
        return true;
    }

    // Every number field drags (a plain click still types, see io.ConfigDragClickToInputText);
    // the draggable flag is kept only so the many call sites stay unchanged.
    template<typename T>
    bool InputOrDrag(const char *label, T *value, [[maybe_unused]] bool draggable, float speed = 1.0f) {
        if constexpr (std::is_same_v<T, float>)
            return ImGui::DragFloat(label, value, speed);
        else if constexpr (std::is_same_v<T, int>)
            return ImGui::DragInt(label, value, std::max(speed, 0.1f));
        else if constexpr (std::is_same_v<T, unsigned int>)
            return ImGui::DragScalar(label, ImGuiDataType_U32, value, std::max(speed, 0.1f));
        else static_assert(!sizeof(T), "InputOrDrag has no field for this type");
    }

    bool InputOrDrag2(const char *label, float *v, [[maybe_unused]] bool drag, float speed = 1.0f) {
        return ImGui::DragFloat2(label, v, speed);
    }
    bool InputOrDrag3(const char *label, float *v, [[maybe_unused]] bool drag, float speed = 1.0f) {
        return ImGui::DragFloat3(label, v, speed, 0.0f, 0.0f, "%.3f", ImGuiSliderFlags_ColorMarkers);
    }
    bool InputOrDrag4(const char *label, float *v, [[maybe_unused]] bool drag, float speed = 1.0f) {
        return ImGui::DragFloat4(label, v, speed);
    }

    // ─────────────────────────────────────────────────────────────────────────
    // UI primitive helpers
    // ─────────────────────────────────────────────────────────────────────────

    // One X/Y/Z row: the label, the three fields and a reset button.
    // `changed` and `reset` say which of them was used.
    struct Float3RowResult { bool changed = false; bool reset = false; };

    Float3RowResult Float3Row(const std::string &label, const char *id, float *v, const bool draggable, const float speed = 1.0f,
                              const char *tooltip = nullptr) {
        Float3RowResult result;
        ImGuiDrawFunctions::RowLabel(label.c_str());

        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x));
        result.changed = InputOrDrag3(id, v, draggable, speed);
        if (tooltip != nullptr) ImGuiDrawFunctions::Tooltip(tooltip);

        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        result.reset = ImGuiDrawFunctions::ResetIconButton(id);
        return result;
    }

    // ── Reference-field pickers (Entity / Wall / Sector / Component / Behaviour)
    //
    // Each has a combo box for picking by hand and a Pick button for clicking
    // the object on the 2D map or in the Scene view (ObjectPickButton). Asset fields (textures, etc.) get drag-and-drop
    // by reusing MapEditorInternal::DrawAssetField below, same as every other
    // texture/sound/script field in the inspector.

    std::string DescribeEntity(const Entity &entity) {
        char buf[160];
        snprintf(buf, sizeof(buf), "%s (#%u)", entity.name.empty() ? "unnamed" : entity.name.c_str(), entity.id);
        return buf;
    }

    std::string DescribeWall(const Wall &wall) {
        char buf[160];
        if (wall.name.empty()) snprintf(buf, sizeof(buf), "Wall #%u", wall.id);
        else snprintf(buf, sizeof(buf), "%s (#%u)", wall.name.c_str(), wall.id);
        return buf;
    }

    std::string DescribeLinedef(const Linedef &linedef) {
        char buf[160];
        if (linedef.name.empty()) snprintf(buf, sizeof(buf), "Linedef #%u", linedef.id);
        else snprintf(buf, sizeof(buf), "%s (#%u)", linedef.name.c_str(), linedef.id);
        return buf;
    }

    std::string DescribeSector(const Sector &sector) {
        char buf[160];
        if (sector.name.empty()) snprintf(buf, sizeof(buf), "Sector #%u", sector.id);
        else snprintf(buf, sizeof(buf), "%s (#%u)", sector.name.c_str(), sector.id);
        return buf;
    }

    // The Pick button beside an object field: pressed, the next click on
    // an object of `kind` in the 2D map (or right-click in the Scene view)
    // fills the field (MapEditorInternal::BeginObjectPick); pressed again it
    // cancels. Returns the picked object on the frame it comes back. Not
    // drawn while the inspector works on something other than the open
    // level (a prefab, a sector preset), whose objects the map doesn't show.
    std::optional<ID> ObjectPickButton(const MapEditorInternal::ObjectPickKind kind, std::function<bool(ID)> accept = {},
                                       const char *rejectKey = nullptr) {
        if (LevelManager::IsCurrentLevelScoped()) return std::nullopt;

        const ImGuiID field = ImGui::GetID("##objectPick");
        const std::optional<ID> result = MapEditorInternal::TakeObjectPickResult(field);
        const bool waiting = MapEditorInternal::IsObjectPickWaitingFor(field);

        if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        const bool pressed = ImGui::Button((Localisation::Get(waiting ? "editor.object_pick.cancel" : "editor.object_pick.pick") +
                                            "###objectPick").c_str());
        if (waiting) ImGui::PopStyleColor();

        ImGuiDrawFunctions::Tooltip(Localisation::Get(waiting ? "editor.tooltip.object_pick.cancel"
                                                              : "editor.tooltip.object_pick.pick").c_str());

        if (pressed) {
            if (waiting) MapEditorInternal::CancelObjectPick();
            else MapEditorInternal::BeginObjectPick(kind, field, std::move(accept), rejectKey);
        }

        return result;
    }

    // Room ObjectPickButton takes after the field before it on the line.
    float ObjectPickButtonWidth() {
        if (LevelManager::IsCurrentLevelScoped()) return 0.0f;

        const ImGuiStyle &style = ImGui::GetStyle();
        const float text = std::max(ImGui::CalcTextSize(Localisation::Get("editor.object_pick.pick").c_str()).x,
                                    ImGui::CalcTextSize(Localisation::Get("editor.object_pick.cancel").c_str()).x);
        return text + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
    }

    // Shared body of the Entity/Wall/Sector fields: label, a combo with
    // "(None)" plus whatever drawOptions lists, and a Pick button for
    // clicking a `kind` object on the map that `accept` takes.
    template<typename DrawOptions>
    bool DrawLevelObjectRefField(const char *label, ID &id, const std::string &preview,
                                 const MapEditorInternal::ObjectPickKind kind, const char *tooltipKey,
                                 DrawOptions &&drawOptions, std::function<bool(ID)> accept = {},
                                 const char *rejectKey = nullptr) {
        bool changed = false;

        ImGui::PushID(label);
        ImGuiDrawFunctions::RowLabel(label);
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - ObjectPickButtonWidth()));

        if (SearchCombo::Begin("##refPicker", preview.c_str())) {
            if (SearchCombo::Item("(None)", id == INVALID_ID)) {
                id = INVALID_ID;
                changed = true;
            }

            drawOptions(id, changed);

            SearchCombo::End();
        }

        ImGuiDrawFunctions::Tooltip(Localisation::Get(tooltipKey).c_str());

        ImGui::SameLine();
        if (const std::optional<ID> picked = ObjectPickButton(kind, std::move(accept), rejectKey);
            picked.has_value() && *picked != id) {
            id = *picked;
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    bool DrawEntityField(const char *label, EntityRefValue &ref) {
        Level &level = LevelManager::CurrentLevel();

        const Entity *current = ref.entityId == INVALID_ID ? nullptr : level.GetEntity(ref.entityId);
        const std::string preview = !ref.prefab.empty() ? "Prefab: " + std::filesystem::path(ref.prefab).stem().string()
                                  : current != nullptr ? DescribeEntity(*current) : "(None)";

        // Picking a level entity (or None) replaces a prefab.
        bool changed = DrawLevelObjectRefField(
            label, ref.entityId, preview,
            MapEditorInternal::ObjectPickKind::ENTITY, "editor.ref_field.tooltip.entity",
            [&level](ID &id, bool &changed) {
                for (const Entity &candidate : level.entities) {
                    const bool isSelected = candidate.id == id;

                    if (SearchCombo::Item(DescribeEntity(candidate).c_str(), isSelected)) {
                        id = candidate.id;
                        changed = true;
                    }
                }
            }
        );
        if (changed) ref.prefab.clear();

        // A .prefab dragged from the Asset Browser onto the same combo.
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Prefab))) {
                ref.prefab = AssetBrowser::ToAssetReference(static_cast<const char *>(payload->Data), AssetKind::Prefab);
                ref.entityId = INVALID_ID;
                changed = true;
            }
            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    bool DrawWallField(const char *label, WallRefValue &ref) {
        Level &level = LevelManager::CurrentLevel();

        const auto currentIt = level.wallIDToIndex.find(ref.wallId);
        const std::string preview = currentIt != level.wallIDToIndex.end()
                                        ? DescribeWall(level.walls[currentIt->second])
                                        : "(None)";

        return DrawLevelObjectRefField(
            label, ref.wallId, preview,
            MapEditorInternal::ObjectPickKind::WALL, "editor.ref_field.tooltip.wall",
            [&level](ID &id, bool &changed) {
                for (const Wall &candidate : level.walls) {
                    const bool isSelected = candidate.id == id;

                    if (SearchCombo::Item(DescribeWall(candidate).c_str(), isSelected)) {
                        id = candidate.id;
                        changed = true;
                    }
                }
            }
        );
    }

    bool DrawSectorField(const char *label, SectorRefValue &ref) {
        Level &level = LevelManager::CurrentLevel();

        const auto currentIt = level.sectorIDToIndex.find(ref.sectorId);
        const std::string preview = currentIt != level.sectorIDToIndex.end()
                                        ? DescribeSector(level.sectors[currentIt->second])
                                        : "(None)";

        return DrawLevelObjectRefField(
            label, ref.sectorId, preview,
            MapEditorInternal::ObjectPickKind::SECTOR, "editor.ref_field.tooltip.sector",
            [&level](ID &id, bool &changed) {
                for (const Sector &candidate : level.sectors) {
                    const bool isSelected = candidate.id == id;

                    if (SearchCombo::Item(DescribeSector(candidate).c_str(), isSelected)) {
                        id = candidate.id;
                        changed = true;
                    }
                }
            }
        );
    }

    // The entity's components of one type, in order.
    std::vector<std::uint64_t> ComponentInstancesByType(Entity &entity, const int componentType) {
        switch (componentType) {
#define INSTANCES_CASE(Type, Bit, Storage, LabelKey) case Bit: return ComponentInstancesOf<Type>(entity);
            TILKY_NORMAL_COMPONENTS(INSTANCES_CASE)
#undef INSTANCES_CASE
            default: return {};
        }
    }

    // "Door (#4)", or "Door (#4) / Audio Source 2" when the entity has several.
    std::string DescribeComponent(Entity &entity, const int componentType, const std::uint64_t instanceID) {
        const std::vector<std::uint64_t> instances = ComponentInstancesByType(entity, componentType);
        if (instances.size() < 2) return DescribeEntity(entity);

        const auto it = std::ranges::find(instances, instanceID);
        if (it == instances.end()) return DescribeEntity(entity);

        return DescribeEntity(entity) + " / " + GetComponentDisplayName(componentType) + " " +
               std::to_string(it - instances.begin() + 1);
    }

    // Picks one component (entity + instance): an entity can have several of a type.
    bool DrawComponentField(const char *label, ComponentRefValue &ref, const int componentType) {
        Level &level = LevelManager::CurrentLevel();
        ref.componentType = componentType;

        Entity *current = ref.entityId == INVALID_ID ? nullptr : level.GetEntity(ref.entityId);
        const std::string preview = current != nullptr ? DescribeComponent(*current, componentType, ref.instanceId) : "(None)";

        bool changed = false;

        ImGui::PushID(label);
        ImGuiDrawFunctions::RowLabel(label);
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - ObjectPickButtonWidth()));

        if (SearchCombo::Begin("##componentPicker", preview.c_str())) {
            if (SearchCombo::Item("(None)", ref.entityId == INVALID_ID)) {
                ref.entityId = INVALID_ID;
                ref.instanceId = INVALID_COMPONENT_INSTANCE_ID;
                changed = true;
            }

            for (Entity &candidate : level.entities) {
                for (const std::uint64_t instanceID : ComponentInstancesByType(candidate, componentType)) {
                    const bool isSelected = candidate.id == ref.entityId && instanceID == ref.instanceId;

                    ImGui::PushID(std::to_string(instanceID).c_str());
                    if (SearchCombo::Item(DescribeComponent(candidate, componentType, instanceID).c_str(), isSelected)) {
                        ref.entityId = candidate.id;
                        ref.instanceId = instanceID;
                        changed = true;
                    }
                    ImGui::PopID();

                }
            }

            SearchCombo::End();
        }

        ImGuiDrawFunctions::Tooltip(Localisation::Get("editor.ref_field.tooltip.component").c_str());

        // A picked entity gives its first component of this type; entities
        // without one aren't taken.
        ImGui::SameLine();
        const std::optional<ID> picked = ObjectPickButton(
            MapEditorInternal::ObjectPickKind::ENTITY,
            [componentType](const ID entityID) {
                Entity *candidate = LevelManager::CurrentLevel().GetEntity(entityID);
                return candidate != nullptr && !ComponentInstancesByType(*candidate, componentType).empty();
            },
            "editor.object_pick.no_component");

        if (picked.has_value()) {
            if (Entity *candidate = level.GetEntity(*picked)) {
                const std::vector<std::uint64_t> instances = ComponentInstancesByType(*candidate, componentType);
                if (!instances.empty() && (ref.entityId != *picked || ref.instanceId != instances.front())) {
                    ref.entityId = *picked;
                    ref.instanceId = instances.front();
                    changed = true;
                }
            }
        }

        ImGui::PopID();
        return changed;
    }

    bool DrawBehaviourField(const char *label, BehaviourRefValue &ref) {
        Level &level = LevelManager::CurrentLevel();

        const Entity *currentEntity = ref.entityId == INVALID_ID ? nullptr : level.GetEntity(ref.entityId);
        const ComponentScript *currentScript = currentEntity == nullptr ? nullptr : level.scripts.GetByID(ref.instanceId);

        std::string preview = "(None)";
        if (currentEntity != nullptr && currentScript != nullptr) {
            const std::string scriptName = currentScript->fileName.empty()
                ? std::string("(unassigned)")
                : std::filesystem::path(currentScript->fileName).filename().string();
            preview = DescribeEntity(*currentEntity) + " / " + scriptName;
        }

        bool changed = false;

        ImGui::PushID(label);
        ImGuiDrawFunctions::RowLabel(label);
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - ObjectPickButtonWidth()));

        if (SearchCombo::Begin("##behaviourPicker", preview.c_str())) {
            if (SearchCombo::Item("(None)", ref.entityId == INVALID_ID)) {
                ref = BehaviourRefValue{};
                changed = true;
            }

            for (Entity &candidate : level.entities) {
                for (ComponentScript *script : candidate.GetScripts()) {
                    const std::string scriptName = script->fileName.empty()
                        ? std::string("(unassigned)")
                        : std::filesystem::path(script->fileName).filename().string();
                    const std::string entry = DescribeEntity(candidate) + " / " + scriptName;

                    const bool isSelected = candidate.id == ref.entityId && script->instanceID == ref.instanceId;

                    if (SearchCombo::Item(entry.c_str(), isSelected)) {
                        ref.entityId = candidate.id;
                        ref.instanceId = script->instanceID;
                        changed = true;
                    }

                }
            }

            SearchCombo::End();
        }

        // A picked entity gives its first script.
        ImGui::SameLine();
        const std::optional<ID> picked = ObjectPickButton(
            MapEditorInternal::ObjectPickKind::ENTITY,
            [](const ID entityID) {
                Entity *candidate = LevelManager::CurrentLevel().GetEntity(entityID);
                return candidate != nullptr && !candidate->GetScripts().empty();
            },
            "editor.object_pick.no_script");

        if (picked.has_value()) {
            if (Entity *candidate = level.GetEntity(*picked); candidate != nullptr && !candidate->GetScripts().empty()) {
                const ComponentScript *script = candidate->GetScripts().front();
                if (ref.entityId != *picked || ref.instanceId != script->instanceID) {
                    ref.entityId = *picked;
                    ref.instanceId = script->instanceID;
                    changed = true;
                }
            }
        }

        ImGui::PopID();
        return changed;
    }

    void DrawScriptListEditor(const ScriptFieldType &type, const std::string &label, ScriptValue &value, const ScriptValue *original,
                              const std::string &tooltip);

    // Script public-field editor. Dispatches on the field's schema type
    // (from the script's `public` declarations - see LuaScriptCompiler) to
    // the matching typed control. `original`: what a list starts as in the
    // script, for a button that brings that back. `tooltip`: shown on the name
    // of a list; DrawScriptField shows the other fields'.
    void DrawScriptValueEditor(const ScriptFieldType &field, const std::string &label, ScriptValue &value, const ScriptValue *original = nullptr,
                               const std::string &tooltip = {}) {
        switch (field.type) {
            case ScriptValueType::Int: {
                int *iv = std::get_if<int>(&value);
                if (!iv) return;
                ImGui::DragInt(ImGuiDrawFunctions::LabelRow(label).c_str(), iv);
                break;
            }
            case ScriptValueType::Float: {
                float *fv = std::get_if<float>(&value);
                if (!fv) return;
                ImGui::DragFloat(ImGuiDrawFunctions::LabelRow(label).c_str(), fv, 0.1f);
                break;
            }
            case ScriptValueType::Bool: {
                bool *bv = std::get_if<bool>(&value);
                if (!bv) return;
                ImGuiDrawFunctions::CheckboxRow(label.c_str(), bv);
                break;
            }
            case ScriptValueType::String: {
                std::string *sv = std::get_if<std::string>(&value);
                if (!sv) return;
                ImGui::InputText(ImGuiDrawFunctions::LabelRow(label).c_str(), sv);
                break;
            }
            case ScriptValueType::Vector2: {
                Vector2 *vv = std::get_if<Vector2>(&value);
                if (!vv) return;
                ImGui::DragFloat2(ImGuiDrawFunctions::LabelRow(label).c_str(), &vv->x, 0.1f);
                break;
            }
            case ScriptValueType::Vector3: {
                Vector3 *vv = std::get_if<Vector3>(&value);
                if (!vv) return;
                ImGui::DragFloat3(ImGuiDrawFunctions::LabelRow(label).c_str(), &vv->x, 0.1f, 0.0f, 0.0f, "%.3f", ImGuiSliderFlags_ColorMarkers);
                break;
            }
            case ScriptValueType::Vector4: {
                Vector4 *vv = std::get_if<Vector4>(&value);
                if (!vv) return;
                ImGui::DragFloat4(ImGuiDrawFunctions::LabelRow(label).c_str(), &vv->x, 0.1f);
                break;
            }
            case ScriptValueType::Enum: {
                int *iv = std::get_if<int>(&value);
                if (!iv || field.enumOptions.empty()) return;

                std::size_t currentIndex = 0;
                for (std::size_t i = 0; i < field.enumOptions.size(); ++i)
                    if (field.enumOptions[i].value == *iv) { currentIndex = i; break; }

                if (SearchCombo::Begin(ImGuiDrawFunctions::LabelRow(label).c_str(), field.enumOptions[currentIndex].name.c_str())) {
                    for (std::size_t i = 0; i < field.enumOptions.size(); ++i) {
                        const bool isSelected = i == currentIndex;

                        if (SearchCombo::Item(field.enumOptions[i].name.c_str(), isSelected))
                            *iv = field.enumOptions[i].value;

                    }

                    SearchCombo::End();
                }

                break;
            }
            case ScriptValueType::Entity: {
                EntityRefValue *ev = std::get_if<EntityRefValue>(&value);
                if (!ev) return;
                DrawEntityField(label.c_str(), *ev);
                break;
            }
            case ScriptValueType::Component: {
                ComponentRefValue *cv = std::get_if<ComponentRefValue>(&value);
                if (!cv) return;
                DrawComponentField(label.c_str(), *cv, field.componentType);
                break;
            }
            case ScriptValueType::Behaviour: {
                BehaviourRefValue *bv = std::get_if<BehaviourRefValue>(&value);
                if (!bv) return;
                DrawBehaviourField(label.c_str(), *bv);
                break;
            }
            case ScriptValueType::Asset: {
                AssetRefValue *av = std::get_if<AssetRefValue>(&value);
                if (!av) return;
                if (field.assetKind == ScriptAssetKind::Flipbook)
                    MapEditorInternal::DrawAssetField(label.c_str(), av->path, AssetKind::Flipbook);
                else if (field.assetKind == ScriptAssetKind::Shader)
                    MapEditorInternal::DrawAssetField(label.c_str(), av->path, AssetKind::Shader);
                else
                    MapEditorInternal::DrawAssetField(label.c_str(), av->path, AssetKind::Texture, 48.0f);
                break;
            }
            case ScriptValueType::Wall: {
                WallRefValue *wv = std::get_if<WallRefValue>(&value);
                if (!wv) return;
                DrawWallField(label.c_str(), *wv);
                break;
            }
            case ScriptValueType::Sector: {
                SectorRefValue *sv = std::get_if<SectorRefValue>(&value);
                if (!sv) return;
                DrawSectorField(label.c_str(), *sv);
                break;
            }
            case ScriptValueType::List:
            case ScriptValueType::Dictionary:
                DrawScriptListEditor(field, label, value, original, tooltip);
                break;
        }
    }

    // A script's field in the Inspector, with its @tooltip on the whole row.
    void DrawScriptField(const ScriptPublicField &field, ScriptValue &value) {
        const bool list = field.type == ScriptValueType::List || field.type == ScriptValueType::Dictionary;
        if (field.tooltip.empty() || list) {
            DrawScriptValueEditor(field, field.displayName, value, &field.defaultValue, field.tooltip);
            return;
        }

        const float valueX = ImGui::GetCursorScreenPos().x + ImGuiDrawFunctions::ValueColumnOffset();
        ImGui::BeginGroup();
        DrawScriptValueEditor(field, field.displayName, value, &field.defaultValue);
        ImGui::EndGroup();

        // A button in the row that explains itself goes first. A name too
        // long for its column shows in full above the tooltip.
        const ImGuiWindow *shown = ImGui::FindWindowByName("##Tooltip_00");
        const bool explained = shown != nullptr && shown->LastFrameActive == ImGui::GetFrameCount();
        if (!explained || ImGui::GetMousePos().x < valueX) ImGuiDrawFunctions::TooltipEvenDisabled(field.tooltip.c_str());
    }

    // The row whose drag started in one list can only be dropped in it.
    struct ScriptRowPayload {
        ImGuiID list;
        std::size_t index;
    };

    // A short text for a row that is a list itself, or a key: "ammo", "3".
    std::string DescribeScriptKey(const ScriptFieldType &type, const ScriptValue &key) {
        if (const std::string *text = std::get_if<std::string>(&key)) return "\"" + *text + "\"";
        const int number = std::get_if<int>(&key) != nullptr ? std::get<int>(key) : 0;
        const auto option = std::ranges::find(type.enumOptions, number, &ScriptEnumOption::value);
        return option != type.enumOptions.end() ? option->name : std::to_string(number);
    }

    // A key no entry has yet, for a new one. nullopt: an enum's options are all used.
    std::optional<ScriptValue> UnusedScriptKey(const ScriptFieldType &type, const ScriptDictionaryValue &dictionary) {
        const auto unused = [&](const ScriptValue &key) {
            return std::ranges::find(dictionary.entries, key, &ScriptDictionaryEntry::key) == dictionary.entries.end();
        };
        if (type.type == ScriptValueType::Enum) {
            for (const ScriptEnumOption &option : type.enumOptions) if (unused(option.value)) return ScriptValue{option.value};
            return std::nullopt;
        }
        if (type.type == ScriptValueType::Int) {
            for (int number = 1;; ++number) if (unused(number)) return ScriptValue{number};
        }
        std::string name = "key";
        for (int number = 2; !unused(name); ++number) name = "key" + std::to_string(number);
        return ScriptValue{name};
    }

    // What a value holds in a few words, for a folded list: `1, 2, 3` or `apple = 5`.
    std::string DescribeScriptValue(const ScriptFieldType &type, const ScriptValue &value, const bool inside = false) {
        constexpr std::size_t ENOUGH = 80;
        const auto numbers = [](const std::initializer_list<float> values) {
            std::string text;
            for (const float number : values) {
                char buffer[32];
                snprintf(buffer, sizeof(buffer), "%g", number);
                text += (text.empty() ? "" : ", ") + std::string(buffer);
            }
            return text;
        };
        const std::string none = "(None)";

        if (const float *number = std::get_if<float>(&value)) return numbers({*number});
        if (const bool *yes = std::get_if<bool>(&value)) return Localisation::Get(*yes ? "editor.vs.ui.true" : "editor.vs.ui.false");
        if (std::holds_alternative<int>(value) || std::holds_alternative<std::string>(value)) return DescribeScriptKey(type, value);
        if (const Vector2 *v = std::get_if<Vector2>(&value)) return "(" + numbers({v->x, v->y}) + ")";
        if (const Vector3 *v = std::get_if<Vector3>(&value)) return "(" + numbers({v->x, v->y, v->z}) + ")";
        if (const Vector4 *v = std::get_if<Vector4>(&value)) return "(" + numbers({v->x, v->y, v->z, v->w}) + ")";
        if (const AssetRefValue *asset = std::get_if<AssetRefValue>(&value)) return asset->path.empty() ? none : std::filesystem::path(asset->path).stem().string();
        if (const EntityRefValue *ref = std::get_if<EntityRefValue>(&value); ref != nullptr && !ref->prefab.empty())
            return std::filesystem::path(ref->prefab).stem().string();

        ID entityID = INVALID_ID;
        if (const EntityRefValue *ref = std::get_if<EntityRefValue>(&value)) entityID = ref->entityId;
        if (const ComponentRefValue *ref = std::get_if<ComponentRefValue>(&value)) entityID = ref->entityId;
        if (const BehaviourRefValue *ref = std::get_if<BehaviourRefValue>(&value)) entityID = ref->entityId;
        if (entityID != INVALID_ID)
            if (const Entity *entity = LevelManager::CurrentLevel().GetEntity(entityID)) return DescribeEntity(*entity);
        if (const WallRefValue *ref = std::get_if<WallRefValue>(&value); ref != nullptr && ref->wallId != INVALID_ID) return type.typeName + " " + std::to_string(ref->wallId);
        if (const SectorRefValue *ref = std::get_if<SectorRefValue>(&value); ref != nullptr && ref->sectorId != INVALID_ID) return type.typeName + " " + std::to_string(ref->sectorId);

        std::string text;
        const auto add = [&](const std::string &part) {
            if (text.size() > ENOUGH) return false;
            text += (text.empty() ? "" : ", ") + part;
            if (text.size() > ENOUGH) text += "...";
            return true;
        };
        if (const ScriptListValue *list = std::get_if<ScriptListValue>(&value)) {
            for (const ScriptListItem &item : list->items) if (!add(DescribeScriptValue(type.arguments[0], item.value, true))) break;
        }
        else if (const ScriptDictionaryValue *dictionary = std::get_if<ScriptDictionaryValue>(&value)) {
            for (const ScriptDictionaryEntry &entry : dictionary->entries)
                if (!add(DescribeScriptKey(type.arguments[0], entry.key) + " = " + DescribeScriptValue(type.arguments[1], entry.value, true))) break;
        }
        else return none;
        return inside ? "{" + text + "}" : text;
    }

    bool IsScriptList(const ScriptFieldType &type) { return type.type == ScriptValueType::List || type.type == ScriptValueType::Dictionary; }

    void AddScriptListItem(const ScriptFieldType &type, ScriptValue &value) {
        if (ScriptListValue *list = std::get_if<ScriptListValue>(&value)) list->items.push_back({EmptyScriptValue(type.arguments[0])});
        else if (ScriptDictionaryValue *dictionary = std::get_if<ScriptDictionaryValue>(&value))
            if (std::optional<ScriptValue> key = UnusedScriptKey(type.arguments[0], *dictionary))
                dictionary->entries.push_back({std::move(*key), EmptyScriptValue(type.arguments[1])});
    }

    // A list's or dictionary's own line: a triangle, its name if it has one,
    // what is in it while it is folded, and its size. One in another list has
    // no name, and a + here. True when it is open.
    bool DrawScriptListHeader(const ScriptFieldType &type, const std::string &label, ScriptValue &value, const ScriptValue *original = nullptr,
                              const std::string &tooltip = {}) {
        const ScriptListValue *list = std::get_if<ScriptListValue>(&value);
        const ScriptDictionaryValue *dictionary = std::get_if<ScriptDictionaryValue>(&value);
        const std::size_t count = list != nullptr ? list->items.size() : dictionary != nullptr ? dictionary->entries.size() : 0;

        const std::string shown(label.c_str(), ImGui::FindRenderedTextEnd(label.c_str())); // what is after a ## isn't
        const float valueX = ImGui::GetCursorScreenPos().x + ImGuiDrawFunctions::ValueColumnOffset();
        const ImGuiID openID = ImGui::GetID("##list");
        const bool open = ImGuiDrawFunctions::MiniHeader("##list");
        if (open) ImGui::TreePop();

        if (!tooltip.empty()) ImGuiDrawFunctions::Tooltip(tooltip.c_str());

        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float textY = min.y + (max.y - min.y - ImGui::GetTextLineHeight()) * 0.5f;
        const float labelX = min.x + ImGui::GetTreeNodeToLabelSpacing();
        const std::string size = std::to_string(count);
        const float sizeX = max.x - ImGui::CalcTextSize(size.c_str()).x - ImGui::GetStyle().FramePadding.x;

        // The button left of the size.
        const float buttonSize = ImGui::GetFrameHeight();
        const bool canReset = original != nullptr && !(value == *original);
        const bool hasButton = shown.empty() || canReset;
        const float textEnd = sizeX - gap - (hasButton ? buttonSize : 0.0f);
        bool add = false, reset = false;
        if (hasButton) {
            ImGui::SameLine();
            ImGui::SetCursorScreenPos(ImVec2(textEnd, min.y));
            if (canReset) reset = ImGuiDrawFunctions::ResetIconButton("reset");
            else {
                add = ImGui::Button("+##add", ImVec2(buttonSize, buttonSize));
                ImGuiDrawFunctions::Tooltip(Localisation::Get("editor.script_list.add").c_str());
            }
        }

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        const auto text = [&](const float x, const float end, const std::string &content, const ImGuiCol color) {
            if (end <= x) return;
            drawList->PushClipRect(ImVec2(x, min.y), ImVec2(end, max.y), true);
            drawList->AddText(ImVec2(x, textY), ImGui::GetColorU32(color), content.c_str());
            drawList->PopClipRect();
        };
        const bool summary = !open && count > 0;
        text(labelX, summary && !shown.empty() ? std::min(valueX, textEnd) - gap : textEnd, shown, ImGuiCol_Text);
        if (summary) text(shown.empty() ? labelX : std::max(valueX, labelX), textEnd - gap, DescribeScriptValue(type, value), ImGuiCol_TextDisabled);
        drawList->AddText(ImVec2(sizeX, textY), ImGui::GetColorU32(ImGuiCol_TextDisabled), size.c_str());

        if (add) {
            AddScriptListItem(type, value);
            ImGui::GetStateStorage()->SetInt(openID, 1);
        }
        if (reset) value = *original;
        return open;
    }

    void DrawScriptListRows(const ScriptFieldType &type, const std::string &name, ScriptValue &value, bool addButton);

    void DrawScriptListEditor(const ScriptFieldType &type, const std::string &label, ScriptValue &value, const ScriptValue *original,
                              const std::string &tooltip) {
        if (!ScriptValueFits(value, type)) return;
        ImGui::PushID(ImGui::GetID(label.c_str()));
        if (DrawScriptListHeader(type, label, value, original, tooltip)) {
            const float indent = ImGui::GetStyle().IndentSpacing * 0.5f;
            ImGui::Indent(indent);
            const std::string shown(label.c_str(), ImGui::FindRenderedTextEnd(label.c_str()));
            DrawScriptListRows(type, shown, value, !shown.empty());
            ImGui::Unindent(indent);
        }
        ImGui::PopID();
    }

    // A list in a list: open from the start, so what is in it can be seen, unless that is a lot.
    void OpenShortScriptList(const ScriptValue &value) {
        constexpr std::size_t SHORT = 8;
        const ScriptListValue *list = std::get_if<ScriptListValue>(&value);
        const ScriptDictionaryValue *dictionary = std::get_if<ScriptDictionaryValue>(&value);
        const std::size_t count = list != nullptr ? list->items.size() : dictionary != nullptr ? dictionary->entries.size() : 0;
        ImGui::SetNextItemOpen(count <= SHORT, ImGuiCond_FirstUseEver);
    }

    // A dictionary's key and value, side by side. Vectors get more of the line.
    bool BeginScriptPair(const ScriptFieldType &valueType) {
        if (!ImGui::BeginTable("##pair", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingStretchProp)) return false;
        const bool wide = valueType.type == ScriptValueType::Vector3 || valueType.type == ScriptValueType::Vector4;
        ImGui::TableSetupColumn("key", ImGuiTableColumnFlags_WidthStretch, wide ? 0.3f : 0.42f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, wide ? 0.7f : 0.58f);
        return true;
    }

    // One row per value, with a menu to move, duplicate or delete it. Rows can be
    // dragged by their number. What is in a row can be a list again.
    void DrawScriptListRows(const ScriptFieldType &type, const std::string &name, ScriptValue &value, const bool addButton) {
        ScriptListValue *list = std::get_if<ScriptListValue>(&value);
        ScriptDictionaryValue *dictionary = std::get_if<ScriptDictionaryValue>(&value);
        const ScriptFieldType &itemType = type.arguments.back();
        const std::size_t count = list != nullptr ? list->items.size() : dictionary->entries.size();
        const ImGuiID listID = ImGui::GetID("##rows");
        ImDrawList *drawList = ImGui::GetWindowDrawList();
        const float numberWidth = ImGui::CalcTextSize("000").x;

        // Applied after the rows are drawn.
        std::optional<std::size_t> moved, duplicated, removed;
        std::size_t target = 0;
        const float menuSize = ImGui::GetFrameHeight();
        const auto fieldsWidth = [&] { return std::max(60.0f, ImGui::GetContentRegionAvail().x - menuSize - ImGui::GetStyle().ItemSpacing.x); };
        constexpr ImGuiTableFlags fieldsFlags = ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingStretchSame;

        // What the two columns are.
        if (dictionary != nullptr && count > 0) {
            ImGui::Dummy(ImVec2(numberWidth, ImGui::GetTextLineHeight()));
            ImGui::SameLine();
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0.0f));
            if (ImGui::BeginTable("##titles", 1, fieldsFlags, ImVec2(fieldsWidth(), 0.0f))) {
                ImGui::TableNextColumn();
                if (BeginScriptPair(itemType)) {
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", Localisation::Get("editor.script_list.key").c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", Localisation::Get("editor.script_list.value").c_str());
                    ImGui::EndTable();
                }
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        }

        for (std::size_t i = 0; i < count; ++i) {
            ImGui::PushID(static_cast<int>(i));
            ScriptValue &item = list != nullptr ? list->items[i].value : dictionary->entries[i].value;

            // The number, as scripts count, is what a row is dragged by.
            const std::string number = std::to_string(i + 1);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##number", ImVec2(numberWidth, menuSize));
            const bool numberHovered = ImGui::IsItemHovered();
            bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);
            drawList->AddText(ImVec2(at.x, at.y + ImGui::GetStyle().FramePadding.y), ImGui::GetColorU32(numberHovered ? ImGuiCol_Text : ImGuiCol_TextDisabled), number.c_str());
            ImGuiDrawFunctions::Tooltip(Localisation::Get("editor.tooltip.script_list.row").c_str());

            if (ImGui::BeginDragDropSource()) {
                const ScriptRowPayload payload{listID, i};
                ImGui::SetDragDropPayload("TILKY_SCRIPT_LIST_ROW", &payload, sizeof(payload));
                ImGui::Text("%s %s", name.c_str(), number.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload("TILKY_SCRIPT_LIST_ROW"))
                    if (const auto *payload = static_cast<const ScriptRowPayload *>(dropped->Data); payload->list == listID) {
                        moved = payload->index;
                        target = i;
                    }
                ImGui::EndDragDropTarget();
            }
            ImGui::SameLine();

            // A table, so that the fields end where the menu button begins.
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0.0f)); // in line with the number
            if (ImGui::BeginTable("##fields", 1, fieldsFlags, ImVec2(fieldsWidth(), 0.0f))) {
                ImGui::TableNextColumn();
                if (dictionary == nullptr) {
                    if (IsScriptList(itemType)) OpenShortScriptList(item);
                    DrawScriptValueEditor(itemType, "##value", item);
                }
                else {
                    ScriptValue &key = dictionary->entries[i].key;
                    const bool taken = std::ranges::find(dictionary->entries, key, &ScriptDictionaryEntry::key) - dictionary->entries.begin() < static_cast<std::ptrdiff_t>(i);
                    bool open = false;
                    if (BeginScriptPair(itemType)) {
                        ImGui::TableNextColumn();
                        DrawScriptValueEditor(type.arguments[0], "##key", key);
                        ImGui::TableNextColumn();
                        if (IsScriptList(itemType)) {
                            OpenShortScriptList(item);
                            open = DrawScriptListHeader(itemType, "", item);
                        }
                        else DrawScriptValueEditor(itemType, "##value", item);
                        ImGui::EndTable();
                    }
                    if (taken) {
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.65f, 0.3f, 1.0f));
                        ImGui::TextWrapped("%s", Localisation::Get("editor.script_list.key_taken").c_str());
                        ImGui::PopStyleColor();
                    }
                    // Under both, or there would be no room for them.
                    if (open) {
                        ImGui::PushID("value");
                        DrawScriptListRows(itemType, DescribeScriptKey(type.arguments[0], key), item, false);
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();

            ImGui::SameLine();
            if (ImGuiDrawFunctions::MenuDotsButton("##row_menu", menuSize) || openMenu) ImGui::OpenPopup("row_menu");
            if (ImGui::BeginPopup("row_menu")) {
                if (ImGuiDrawFunctions::MenuAction(Localisation::Get("entity.component_menu.move_up"), nullptr, i > 0)) { moved = i; target = i - 1; }
                if (ImGuiDrawFunctions::MenuAction(Localisation::Get("entity.component_menu.move_down"), nullptr, i + 1 < count)) { moved = i; target = i + 1; }
                const bool canDuplicate = dictionary == nullptr || UnusedScriptKey(type.arguments[0], *dictionary).has_value();
                if (ImGuiDrawFunctions::MenuAction(Localisation::Get("flipbook_editor.duplicate"), nullptr, canDuplicate)) duplicated = i;
                ImGui::Separator();
                if (ImGuiDrawFunctions::DangerMenuAction(Localisation::Get("common.delete"))) removed = i;
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }

        const std::optional<ScriptValue> newKey = dictionary != nullptr ? UnusedScriptKey(type.arguments[0], *dictionary) : std::nullopt;
        bool added = false;
        if (addButton) {
            ImGui::BeginDisabled(dictionary != nullptr && !newKey);
            added = ImGui::Button(("+ " + Localisation::Get("editor.script_list.add")).c_str(), ImVec2(-FLT_MIN, 0.0f));
            ImGui::EndDisabled();
        }

        const auto apply = [&](auto &rows) {
            const auto row = [&](const std::size_t index) { return rows.begin() + static_cast<std::ptrdiff_t>(index); };
            if (moved && *moved < rows.size() && target < rows.size() && *moved != target) {
                auto taken = std::move(rows[*moved]);
                rows.erase(row(*moved));
                rows.insert(row(target), std::move(taken));
            }
            else if (duplicated) {
                auto copy = rows[*duplicated];
                if constexpr (std::is_same_v<decltype(copy), ScriptDictionaryEntry>) copy.key = *newKey;
                rows.insert(row(*duplicated + 1), std::move(copy));
            }
            else if (removed) rows.erase(row(*removed));
        };
        if (list != nullptr) apply(list->items);
        else apply(dictionary->entries);
        if (added) AddScriptListItem(type, value);
    }

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
//  ImGuiDrawFunctions implementation
// ─────────────────────────────────────────────────────────────────────────────
namespace ImGuiDrawFunctions {
    using namespace Localisation;

    bool DrawScriptValue(const ScriptFieldType &type, const std::string &label, ScriptValue &value) {
        const ScriptValue before = value;
        DrawScriptValueEditor(type, label, value);
        return !(value == before);
    }

    // Selection summary bar – compact coloured header line
    // e.g.  DrawInspectorHeader("Sector", "#3")
    void DrawInspectorHeader(const char *kind, const char *detail) {
        ImGuiStyle &style = ImGui::GetStyle();
        // Slightly tinted background strip
        ImVec2 pos  = ImGui::GetCursorScreenPos();
        ImVec2 size = ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeightWithSpacing() + style.FramePadding.y * 2.0f);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y),
                          ImGui::GetColorU32(ImGuiCol_Header), 4.0f);
        ImGui::Indent(style.FramePadding.x);
        ImGui::Spacing();
        if (detail && detail[0] != '\0')
            ImGui::Text("Selected: %s  %s", kind, detail);
        else
            ImGui::Text("Selected: %s", kind);
        ImGui::Unindent(style.FramePadding.x);
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }

    // Red "danger" delete button
    // The 8 directional texture slots, laid out as a compass for 90/45-degree
    // sprites. Shared by the Sprite inspector and the flipbook editor.
    void DrawDirectionalTextureSlots(std::array<std::string, 8>& textures, const SideCount sideCount) {
        constexpr float BOX_SIZE = 48.0f;
        // A filled slot: box, side label, Clear button. Empty cells reserve
        // the same so rows don't jump when a slot is cleared.
        const float SLOT_HEIGHT = BOX_SIZE + ImGui::GetStyle().ItemSpacing.y + 2.0f * ImGui::GetTextLineHeightWithSpacing();

        auto DrawSpriteSlot = [&](const int slotIndex, const char *label) {
            ImGui::PushID(slotIndex);
            MapEditorInternal::DrawAssetField(label, textures[slotIndex], AssetKind::Texture, BOX_SIZE);
            ImGui::PopID();
        };

        auto DrawEmptySlot = [&]() {ImGui::Dummy(ImVec2(BOX_SIZE, SLOT_HEIGHT));};

        constexpr float CELL_PADDING = 4.0f;
        constexpr float COLUMN_WIDTH = BOX_SIZE + CELL_PADDING;

        if (sideCount == SIDECOUNT_SINGLE) {
            ImGui::PushID("sprite_single");
            DrawSpriteSlot(0, "Default");
            ImGui::PopID();
        } else if (sideCount == SIDECOUNT_90) {
            ImGui::PushID("sprite_90");

            if (ImGui::BeginTable(
                "##sprite_90_table",
                3,
                ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX,
                ImVec2(0.0f, 0.0f)
            )) {
                ImGui::TableSetupColumn("C0", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);
                ImGui::TableSetupColumn("C1", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);
                ImGui::TableSetupColumn("C2", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawEmptySlot();
                ImGui::TableNextColumn();
                DrawSpriteSlot(0, "N");
                ImGui::TableNextColumn();
                DrawEmptySlot();

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawSpriteSlot(6, "W");
                ImGui::TableNextColumn();
                DrawEmptySlot();
                ImGui::TableNextColumn();
                DrawSpriteSlot(2, "E");

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawEmptySlot();
                ImGui::TableNextColumn();
                DrawSpriteSlot(4, "S");
                ImGui::TableNextColumn();
                DrawEmptySlot();

                ImGui::EndTable();
            }

            ImGui::PopID();
        }
        else if (sideCount == SIDECOUNT_45) {
            ImGui::PushID("sprite_45");

            if (ImGui::BeginTable(
                "##sprite_45_table",
                3,
                ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX,
                ImVec2(0.0f, 0.0f)
            )) {
                ImGui::TableSetupColumn("C0", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);
                ImGui::TableSetupColumn("C1", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);
                ImGui::TableSetupColumn("C2", ImGuiTableColumnFlags_WidthFixed, COLUMN_WIDTH);

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawSpriteSlot(7, "NW");
                ImGui::TableNextColumn();
                DrawSpriteSlot(0, "N");
                ImGui::TableNextColumn();
                DrawSpriteSlot(1, "NE");

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawSpriteSlot(6, "W");
                ImGui::TableNextColumn();
                DrawEmptySlot();
                ImGui::TableNextColumn();
                DrawSpriteSlot(2, "E");

                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawSpriteSlot(5, "SW");
                ImGui::TableNextColumn();
                DrawSpriteSlot(4, "S");
                ImGui::TableNextColumn();
                DrawSpriteSlot(3, "SE");

                ImGui::EndTable();
            }

            ImGui::PopID();
        }
    }

    bool DangerButton(const char *label) {
        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.65f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.50f, 0.08f, 0.08f, 1.0f));
        bool pressed = ImGui::Button(label);
        ImGui::PopStyleColor(3);
        return pressed;
    }

    // (No-op closer kept for readability parity)
    void EndSection() { ImGui::Spacing(); }

    // Standard field input width – call before the next widget
    void FieldWidth(const float width) { ImGui::SetNextItemWidth(width); }

    // Section header with SeparatorText (falls back gracefully)
    void BeginSection(const char *label) {
        ImGui::Spacing();
        ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextPadding, ImVec2(0.0f, 2.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::SeparatorText(label);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    // Small grey metadata text (IDs, read-only info)
    void SmallMetaText(const char *fmt, ...) {
        va_list args;
        va_start(args, fmt);
        char buf[256];
        vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        ImGui::TextDisabled("%s", buf);
    }

    // Tooltip on last item
    // Wrapped, so a long one isn't cut off at the screen's edge.
    static void ShowWrappedTooltip(const char *text) {
        if (!ImGui::BeginTooltip()) return;
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    void Tooltip(const char *text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ShowWrappedTooltip(text);
    }

    void TooltipEvenDisabled(const char *text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ShowWrappedTooltip(text);
    }

    // Runtime-safe inspector window flags:
    // NoNav prevents the window from stealing keyboard focus (WASD stays functional).
    static constexpr ImGuiWindowFlags kInspectorFlags =
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse;

    // "Title" or, drawn into the editor's one Inspector panel (a shared
    // window ID), "Inspector###id": the panel keeps its name whatever it shows.
    static std::string InspectorWindowTitle(const std::string &title, const char *windowId) {
        return windowId == nullptr ? title : Get("editor.inspector") + "###" + windowId;
    }

    void PutSpace(const int n) {
        for (int i = 0; i < n; i++) ImGui::Spacing();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Inspector layout — shared by the Sector / Wall / Entity inspectors
    // ─────────────────────────────────────────────────────────────────────────
    // Fields sit in a two-column property table: labels on the left in one
    // column, every field filling the rest. Groups are collapsible sections.

    float LabelColumnWidth() {
        return std::clamp(ImGui::GetContentRegionAvail().x * 0.38f, 80.0f, 165.0f);
    }

    // Where the value column starts, from the label's left edge: a table
    // pads both sides of the line between its columns.
    float ValueColumnOffset() { return LabelColumnWidth() + ImGui::GetStyle().CellPadding.x * 2.0f; }

    void RowLabel(const char *label) {
        if (std::string_view(label).starts_with("##")) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            return;
        }

        const float labelWidth = LabelColumnWidth();
        const float valueX = ImGui::GetCursorPosX() + ValueColumnOffset();

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const char *labelEnd = ImGui::FindRenderedTextEnd(label);
        const bool clipped = ImGui::CalcTextSize(label, labelEnd).x > labelWidth;

        ImGui::AlignTextToFramePadding();
        ImGui::PushClipRect(start, ImVec2(start.x + labelWidth, start.y + ImGui::GetFrameHeight()), true);
        ImGui::TextUnformatted(label, labelEnd);
        ImGui::PopClipRect();
        if (clipped) Tooltip(std::string(label, labelEnd).c_str());

        // Not SameLine(valueX): that counts from the group or table cell.
        ImGui::SameLine();
        ImGui::SetCursorPosX(valueX);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    std::string LabelRow(const std::string &label) {
        RowLabel(label.c_str());
        return "##" + label;
    }

    bool CheckboxRow(const char *label, bool *value) {
        if (std::string_view(label).starts_with("##")) return ImGui::Checkbox(label, value);

        const float width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
        const float offset = ValueColumnOffset();
        if (offset + width <= ImGui::GetContentRegionAvail().x) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset);
        return ImGui::Checkbox(label, value);
    }

    bool ResetIconButton(const char *id) {
        ImGui::PushID(id);

        const float size = ImGui::GetFrameHeight();
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton("##reset", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList *drawList = ImGui::GetWindowDrawList();

        if (hovered)
            drawList->AddRectFilled(min, ImVec2(min.x + size, min.y + size), ImGui::GetColorU32(ImGuiCol_ButtonHovered), ImGui::GetStyle().FrameRounding);

        // Without the icon font, an "R".
        ImFont *font = MapEditorInternal::editorIconFont != nullptr ? MapEditorInternal::editorIconFont : ImGui::GetFont();
        const char *icon = MapEditorInternal::editorIconFont != nullptr ? ICON_FA_ROTATE_LEFT : "R";
        const float fontSize = ImGui::GetFontSize() * 0.75f;
        const ImVec2 iconSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, icon);
        drawList->AddText(font, fontSize, ImVec2(min.x + (size - iconSize.x) * 0.5f, min.y + (size - iconSize.y) * 0.5f),
                          ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled), icon);

        Tooltip(Get("common.reset").c_str());
        ImGui::PopID();
        return pressed;
    }

    void PushQuietHeaderStyle() {
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
    }

    void PopQuietHeaderStyle() { ImGui::PopStyleColor(3); }

    // A collapsible row inside a component (a flipbook, a texture frame): only
    // the triangle, no background, so it doesn't read as a component header.
    // The caller draws the title over it. Open = ImGui::TreePop() is needed.
    bool MiniHeader(const char *id) {
        constexpr ImVec4 none{0.0f, 0.0f, 0.0f, 0.0f};
        ImGui::PushStyleColor(ImGuiCol_Header, none);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, none);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, none);
        const bool open = ImGui::TreeNodeEx(id, ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
                                                ImGuiTreeNodeFlags_FramePadding);
        ImGui::PopStyleColor(3);
        return open;
    }

    bool FoldoutSection(const std::string &title, const std::string &key, const int count, const bool defaultOpen,
                        bool *menuPressed, const std::function<void()> &onHeaderItem, const bool sub) {
        // A skipped window draws no header, which would read as "closed".
        if (ImGui::GetCurrentWindow()->SkipItems) return false;

        std::map<std::string, bool> &states = MapEditorInternal::foldoutStates;
        const auto stored = states.find(key);
        bool open = stored != states.end() ? stored->second : defaultOpen;

        // A caller's SetNextItemOpen (the 3D view's right-click) wins and sticks.
        if (ImGuiNextItemData &next = GImGui->NextItemData; next.HasFlags & ImGuiNextItemDataFlags_HasOpen) {
            open = next.OpenVal;
            if (open == defaultOpen) states.erase(key);
            else states[key] = open;
        }

        // Closed sections stack close together; an open one's content gets
        // some room before the next header.
        static float closedHeaderEnd = 0.0f;
        if (std::abs(ImGui::GetCursorScreenPos().y - closedHeaderEnd) > 0.5f) ImGui::Spacing();

        std::string label = title;
        if (count > 0) label += " (" + std::to_string(count) + ")";
        label += "###" + key;

        ImGui::SetNextItemOpen(open, ImGuiCond_Always);
        bool shown;
        if (sub) {
            shown = MiniHeader(label.c_str());
            if (shown) ImGui::TreePop();
        } else {
            shown = ImGui::CollapsingHeader(label.c_str(), menuPressed != nullptr ? ImGuiTreeNodeFlags_AllowOverlap : 0);
        }

        if (shown != open) {
            if (shown == defaultOpen) states.erase(key);
            else states[key] = shown;
            MapEditorInternal::SaveUserSettings();
        }

        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        const bool rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        if (onHeaderItem) onHeaderItem();

        if (menuPressed != nullptr) {
            const float size = headerMax.y - headerMin.y;
            ImGui::SetCursorScreenPos(ImVec2(headerMax.x - size, headerMin.y));
            *menuPressed = MenuDotsButton(("##menu_" + key).c_str(), size) || rightClicked;
            Tooltip(Get("editor.tooltip.inspector.menu").c_str());
            ImGui::SetCursorScreenPos(afterHeader);
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }

        closedHeaderEnd = shown ? -FLT_MAX : ImGui::GetCursorScreenPos().y;
        return shown;
    }

    // Starts a property table; call EndProperties only when this returns true.
    static bool BeginProperties(const char *id) {
        if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings)) return false;

        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, LabelColumnWidth());
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    static void EndProperties() { ImGui::EndTable(); }

    // A new row: the label, then the value column with the next item filling it.
    static void Property(const char *label) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        // Long labels are clipped by the column; the full text on hover.
        if (ImGui::CalcTextSize(label).x > ImGui::GetColumnWidth()) Tooltip(label);

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // Color fields too narrow for their number inputs show the swatch only;
    // clicking it opens the picker with the numbers.
    static ImGuiColorEditFlags CompactColorFlags(const float width, const int channels) {
        return width < 52.0f * static_cast<float>(channels) ? ImGuiColorEditFlags_NoInputs : 0;
    }

    // The width left for a field followed by `buttons` small buttons on the same line.
    static float WidthBeforeButtons(std::initializer_list<const char *> buttons) {
        const ImGuiStyle &style = ImGui::GetStyle();
        float width = ImGui::GetContentRegionAvail().x;
        for (const char *button: buttons)
            width -= ImGui::CalcTextSize(button, nullptr, true).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
        return std::max(40.0f, width);
    }

    // The width left for a field with a ResetIconButton after it.
    static float WidthBeforeReset() {
        return std::max(40.0f, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
    }

    // Which inspector is being drawn. Sections of different inspectors (a
    // wall's Events, a sector's) are opened and closed separately.
    static std::string inspectorScope = "inspector";

    struct InspectorScope {
        explicit InspectorScope(std::string name) : previous(std::move(inspectorScope)) { inspectorScope = std::move(name); }
        ~InspectorScope() { inspectorScope = std::move(previous); }
        InspectorScope(const InspectorScope&) = delete;
        InspectorScope& operator=(const InspectorScope&) = delete;
    private:
        std::string previous;
    };

    // One of the current inspector's foldouts. `id` keeps the open state while
    // the title changes; `count` > 0 is shown after the title.
    static bool InspectorSection(const std::string &title, const char *id, const int count = -1,
                                 const bool defaultOpen = true, bool *menuPressed = nullptr,
                                 const std::function<void()> &onHeaderItem = {}) {
        return FoldoutSection(title, inspectorScope + "/" + id, count, defaultOpen, menuPressed, onHeaderItem);
    }

    // A section inside another section (a floor's Events): a triangle without a
    // bar, and its content indented under it. Draws `content` while open.
    static void InspectorSubSection(const std::string &title, const char *id, const int count,
                                    const std::function<void()> &onHeaderItem, const std::function<void()> &content) {
        if (!FoldoutSection(title, inspectorScope + "/" + id, count, false, nullptr, onHeaderItem, true)) return;

        const float indent = ImGui::GetStyle().IndentSpacing * 0.5f;
        ImGui::Indent(indent);
        content();
        ImGui::Unindent(indent);
    }

    // Orange wrapped text for problems the user should fix.
    static void WarningText(const char *text) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.6f, 0.1f, 1.0f));
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    }

    // The top row of an inspector: the name field filling the row, the
    // object's ID and, with `hasMenu`, a ⋮ button. True when that is pressed.
    static bool InspectorNameRow(std::string &name, const ID id, const bool hasMenu, const char *tooltipKey) {
        char idText[24];
        snprintf(idText, sizeof(idText), "#%u", id);

        const ImGuiStyle &style = ImGui::GetStyle();
        const float menuSize = ImGui::GetFrameHeight();
        const float idWidth = ImGui::CalcTextSize(idText).x + style.ItemSpacing.x;

        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - idWidth -
                                                (hasMenu ? menuSize + style.ItemInnerSpacing.x : 0.0f)));
        ImGui::InputTextWithHint("##Name", Get("inspector.name_hint").c_str(), &name);
        Tooltip(Get(tooltipKey).c_str());

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", idText);
        Tooltip(Get("editor.tooltip.inspector.id").c_str());

        if (!hasMenu) return false;

        ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
        const bool pressed = MenuDotsButton("##inspector_menu", menuSize);
        Tooltip(Get("editor.tooltip.inspector.menu").c_str());
        return pressed;
    }

    // A menu item with its tooltip.
    bool MenuAction(const std::string &label, const char *tooltipKey, const bool enabled) {
        const bool pressed = ImGui::MenuItem(label.c_str(), nullptr, false, enabled);
        if (tooltipKey != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
            ShowWrappedTooltip(Get(tooltipKey).c_str());
        return pressed;
    }

    // The same in red, for Delete / Remove.
    bool DangerMenuAction(const std::string &label, const char *tooltipKey, const bool enabled) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.90f, 0.30f, 0.30f, 1.0f));
        const bool pressed = ImGui::MenuItem(label.c_str(), nullptr, false, enabled);
        ImGui::PopStyleColor();
        if (tooltipKey != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
            ShowWrappedTooltip(Get(tooltipKey).c_str());
        return pressed;
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Flipbook component: its list
    // ─────────────────────────────────────────────────────────────────────────

    static const char *FlipbookLoopModeKey(const FlipbookLoopMode mode) {
        switch (mode) {
            case FlipbookLoopMode::Once: return "flipbook_editor.loop_mode.once";
            case FlipbookLoopMode::Loop: return "flipbook_editor.loop_mode.loop";
            case FlipbookLoopMode::PingPong: return "flipbook_editor.loop_mode.ping_pong";
        }
        return "flipbook_editor.loop_mode.loop";
    }

    static const FlipbookAsset *FlipbookAssetOf(const std::string &fileName) {
        return fileName.empty() ? nullptr : FlipbookLibrary::Get(fileName);
    }

    // How the row plays, or nothing when that's up to a file that can't be read.
    static std::optional<FlipbookLoopMode> FlipbookRowLoopMode(const FlipbookEntry &entry) {
        if (entry.loopMode != FLIPBOOK_LOOP_SAME_AS_FILE) return static_cast<FlipbookLoopMode>(entry.loopMode);
        if (const FlipbookAsset *asset = FlipbookAssetOf(entry.fileName)) return asset->loopMode;
        return std::nullopt;
    }

    // `name`, or "name 2", "name 3"... when another row has it.
    static std::string UniqueFlipbookName(const ComponentFlipbook &c, const std::string &name, const std::uint32_t ownID) {
        if (name.empty()) return name;
        std::string unique = name;
        for (int number = 2;; ++number) {
            const FlipbookEntry *taken = nullptr;
            for (const FlipbookEntry &entry : c.flipbooks) if (entry.id != ownID && entry.name == unique) taken = &entry;
            if (taken == nullptr) return unique;
            unique = name + " " + std::to_string(number);
        }
    }

    static FlipbookEntry &AddFlipbookRow(ComponentFlipbook &c, const std::string &fileName) {
        FlipbookEntry entry;
        for (const FlipbookEntry &other : c.flipbooks) entry.id = std::max(entry.id, other.id);
        ++entry.id;
        entry.fileName = fileName;
        entry.name = UniqueFlipbookName(c, FlipbookSystem::NameOfFile(fileName), entry.id);
        c.flipbooks.push_back(std::move(entry));
        return c.flipbooks.back();
    }

    // The component's one flipbook as the first row of a list.
    static void MakeFlipbookList(ComponentFlipbook &c) {
        if (c.flipbooks.empty()) c.startWith = AddFlipbookRow(c, c.flipbookFileName).id;
    }

    static void SetFlipbookRowFile(ComponentFlipbook &c, FlipbookEntry &entry, const std::string &fileName) {
        // A name nobody typed follows the file.
        const std::string oldName = FlipbookSystem::NameOfFile(entry.fileName);
        const bool followsFile = entry.name.empty() ||
                                 (!oldName.empty() && entry.name == UniqueFlipbookName(c, oldName, entry.id));
        entry.fileName = fileName;
        if (followsFile) entry.name = UniqueFlipbookName(c, FlipbookSystem::NameOfFile(fileName), entry.id);
    }

    static void RemoveFlipbookRow(ComponentFlipbook &c, const size_t index) {
        const std::uint32_t id = c.flipbooks[index].id;
        c.flipbooks.erase(c.flipbooks.begin() + static_cast<std::ptrdiff_t>(index));
        for (FlipbookEntry &entry : c.flipbooks) if (entry.thenPlay == id) entry.thenPlay = 0;
        if (c.startWith == id) c.startWith = c.flipbooks.empty() ? 0 : c.flipbooks.front().id;
        if (c.flipbooks.empty()) c.flipbookFileName.clear();
    }

    // Editing only: the file field names the starting row's file, and a list
    // that says nothing more than that file isn't kept.
    static void TidyFlipbookList(ComponentFlipbook &c) {
        if (c.started || c.flipbooks.empty()) return;

        if (const FlipbookEntry *start = FlipbookSystem::StartEntry(c)) c.flipbookFileName = start->fileName;

        const FlipbookEntry &first = c.flipbooks.front();
        if (c.flipbooks.size() == 1 && first.name == FlipbookSystem::NameOfFile(first.fileName) &&
            first.loopMode == FLIPBOOK_LOOP_SAME_AS_FILE && first.speed == 1.0f) {
            c.flipbooks.clear();
            c.startWith = 0;
            c.usePriority = false;
        }
    }

    // Loop: the file's own mode, or one that replaces it here.
    static bool FlipbookLoopCombo(int &loopMode, const std::string &fileName) {
        const auto label = [&](const int mode) {
            if (mode != FLIPBOOK_LOOP_SAME_AS_FILE) return Get(FlipbookLoopModeKey(static_cast<FlipbookLoopMode>(mode)));
            std::string text = Get("component.flipbook.loop.same_as_file");
            if (const FlipbookAsset *asset = FlipbookAssetOf(fileName)) text += " (" + Get(FlipbookLoopModeKey(asset->loopMode)) + ")";
            return text;
        };

        bool changed = false;
        if (SearchCombo::Begin(LabelRow(Get("component.flipbook.loop")).c_str(), label(loopMode).c_str())) {
            for (int mode = FLIPBOOK_LOOP_SAME_AS_FILE; mode <= static_cast<int>(FlipbookLoopMode::PingPong); ++mode) {
                if (!SearchCombo::Item(label(mode).c_str(), loopMode == mode)) continue;
                loopMode = mode;
                changed = true;
            }
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.component.flipbook.loop").c_str());
        return changed;
    }

    struct FlipbookRowPayload {
        ComponentInstanceID instanceID;
        size_t index;
    };

    // What a row's header asked for; applied after the rows are drawn.
    struct FlipbookRowAction {
        enum class Kind { None, Move, Duplicate, Remove } kind = Kind::None;
        size_t index = 0;
        size_t target = 0;
    };

    // "Attack    Once -> Idle": a collapsible header, dragged to reorder,
    // with a ⋮ menu.
    static bool FlipbookRowHeader(const ComponentFlipbook &c, const size_t index, const bool problem, FlipbookRowAction &action) {
        const FlipbookEntry &entry = c.flipbooks[index];
        const ImGuiStyle &style = ImGui::GetStyle();

        const bool open = MiniHeader("##flipbook_row");

        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        const float height = headerMax.y - headerMin.y;
        const bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        const std::string title = !entry.name.empty() ? entry.name : Get("component.flipbook.unnamed");
        Tooltip(Get(c.usePriority ? "editor.tooltip.component.flipbook.row_priority" : "editor.tooltip.component.flipbook.row").c_str());

        if (ImGui::BeginDragDropSource()) {
            const FlipbookRowPayload payload{c.instanceID, index};
            ImGui::SetDragDropPayload("TILKY_FLIPBOOK_ROW", &payload, sizeof(payload));
            ImGui::TextUnformatted(title.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload("TILKY_FLIPBOOK_ROW")) {
                const auto *payload = static_cast<const FlipbookRowPayload *>(dropped->Data);
                if (payload->instanceID == c.instanceID) action = {FlipbookRowAction::Kind::Move, payload->index, index};
            }
            ImGui::EndDragDropTarget();
        }

        std::string detail;
        if (const std::optional<FlipbookLoopMode> mode = FlipbookRowLoopMode(entry)) {
            detail = Get(FlipbookLoopModeKey(*mode));
            if (*mode == FlipbookLoopMode::Once)
                if (const FlipbookEntry *next = FlipbookSystem::FindEntry(c, entry.thenPlay)) detail += " -> " + next->name;
        }

        // The one showing right now (Play) has its name in the accent colour.
        const bool showing = c.started && c.currentEntryID == entry.id;
        const ImU32 titleColor = problem ? IM_COL32(242, 166, 76, 255) : ImGui::GetColorU32(showing ? ImGuiCol_CheckMark : ImGuiCol_Text);

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        const float x = headerMin.x + ImGui::GetTreeNodeToLabelSpacing();
        const float right = headerMax.x - height;
        const float textY = headerMin.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
        const float titleEnd = x + ImGui::CalcTextSize(title.c_str()).x + style.ItemSpacing.x * 2.0f;

        drawList->PushClipRect(ImVec2(x, headerMin.y), ImVec2(right, headerMax.y), true);
        drawList->AddText(ImVec2(x, textY), titleColor, title.c_str());
        drawList->AddText(ImVec2(std::max(titleEnd, right - ImGui::CalcTextSize(detail.c_str()).x - style.ItemSpacing.x), textY),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled), detail.c_str());
        drawList->PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(right, headerMin.y));
        if (MenuDotsButton("##row_menu", height) || openMenu) ImGui::OpenPopup("row_menu");

        if (ImGui::BeginPopup("row_menu")) {
            if (MenuAction(Get("entity.component_menu.move_up"), nullptr, index > 0))
                action = {FlipbookRowAction::Kind::Move, index, index - 1};
            if (MenuAction(Get("entity.component_menu.move_down"), nullptr, index + 1 < c.flipbooks.size()))
                action = {FlipbookRowAction::Kind::Move, index, index + 1};
            if (MenuAction(Get("flipbook_editor.duplicate"))) action = {FlipbookRowAction::Kind::Duplicate, index};
            ImGui::Separator();
            if (DangerMenuAction(Get("common.delete"))) action = {FlipbookRowAction::Kind::Remove, index};
            ImGui::EndPopup();
        }

        ImGui::SetCursorScreenPos(afterHeader);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return open;
    }

    static void ApplyFlipbookRowAction(ComponentFlipbook &c, const FlipbookRowAction &action) {
        if (action.kind == FlipbookRowAction::Kind::None || action.index >= c.flipbooks.size()) return;
        const auto at = [&](const size_t index) { return c.flipbooks.begin() + static_cast<std::ptrdiff_t>(index); };

        switch (action.kind) {
            case FlipbookRowAction::Kind::None: break;
            case FlipbookRowAction::Kind::Move: {
                if (action.target >= c.flipbooks.size() || action.target == action.index) break;
                FlipbookEntry moved = std::move(c.flipbooks[action.index]);
                c.flipbooks.erase(at(action.index));
                c.flipbooks.insert(at(action.target), std::move(moved));
                break;
            }
            case FlipbookRowAction::Kind::Duplicate: {
                FlipbookEntry copy = c.flipbooks[action.index];
                AddFlipbookRow(c, copy.fileName);
                copy.id = c.flipbooks.back().id;
                c.flipbooks.pop_back();
                copy.name = UniqueFlipbookName(c, copy.name, copy.id);
                c.flipbooks.insert(at(action.index + 1), std::move(copy));
                break;
            }
            case FlipbookRowAction::Kind::Remove: RemoveFlipbookRow(c, action.index); break;
        }
    }

    // Problems that would show up in game as a blank sprite: a file that
    // can't be read, frames with no texture on a side the sprite shows.
    static std::vector<std::string> FlipbookFileProblems(const std::string &fileName, const std::span<const int> usedSlots) {
        if (fileName.empty()) return {};
        const FlipbookAsset *asset = FlipbookLibrary::Get(fileName);
        if (asset == nullptr) return {Get("component.flipbook.missing_file")};

        static constexpr const char *SIDE_NAMES[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        std::vector<std::string> problems;
        for (const FlipbookFrame &frame : asset->frames) {
            std::string missing;
            for (const int slot : usedSlots)
                if (frame.textures[slot].empty()) missing += std::string(missing.empty() ? "" : ", ") + SIDE_NAMES[slot];
            if (!missing.empty()) problems.push_back(Get("component.flipbook.missing_sides") + " '" + frame.name + "': " + missing);
        }
        return problems;
    }

    static void FlipbookOpenEditorButton(const std::string &fileName) {
        if (!fileName.empty() && ImGui::SmallButton(Get("component.flipbook.open_editor").c_str()))
            MapEditorInternal::assetBrowser.RequestOpenFlipbook(ProjectManager::GetAssetsPath() / fileName);
    }

    static void DrawFlipbookInspector(Entity &entity, ComponentFlipbook &c, const bool draggable) {
        // On a UI entity it drives a UI Sprite, which only ever shows slot 0.
        const bool uiEntity = entity.HasComponent<ComponentUITransform>();

        std::vector<ComponentInstanceID> sprites;
        if (uiEntity) for (const ComponentUISprite *sprite : entity.GetComponents<ComponentUISprite>()) sprites.push_back(sprite->instanceID);
        else for (const ComponentSprite *sprite : entity.GetComponents<ComponentSprite>()) sprites.push_back(sprite->instanceID);

        // Which of the entity's sprites it drives. "First sprite" follows
        // whichever sprite is first, even after reordering.
        int selectedSprite = -1;
        for (int i = 0; i < static_cast<int>(sprites.size()); ++i)
            if (sprites[i] == c.spriteInstanceID) selectedSprite = i;

        // The slots the driven sprite actually draws: a UI Sprite only slot
        // 0, a Sprite whatever its side count uses.
        static constexpr int SINGLE_SLOTS[] = {0};
        static constexpr int SIDE_90_SLOTS[] = {0, 2, 4, 6};
        static constexpr int SIDE_45_SLOTS[] = {0, 1, 2, 3, 4, 5, 6, 7};
        std::span<const int> usedSlots = SINGLE_SLOTS;
        if (sprites.empty()) usedSlots = {};
        else if (!uiEntity) {
            const ComponentSprite *target = entity.GetComponentInstance<ComponentSprite>(sprites[std::max(selectedSprite, 0)]);
            if (target != nullptr && target->sideCount == SIDECOUNT_90) usedSlots = SIDE_90_SLOTS;
            else if (target != nullptr && target->sideCount == SIDECOUNT_45) usedSlots = SIDE_45_SLOTS;
        }

        const bool list = c.flipbooks.size() > 1;

        BeginSection(Get("component.flipbook.section").c_str());

        if (sprites.empty()) WarningText(Get("component.flipbook.no_sprite").c_str());

        if (!list) {
            // One flipbook: just its fields. It becomes a list row when it
            // needs more than a file.
            PrefabField prefabField(c.flipbooks.empty() ? "flipbookFileName" : "flipbooks");

            // The last row left of a list keeps the name scripts may use.
            if (!c.flipbooks.empty() && c.flipbooks.front().name != FlipbookSystem::NameOfFile(c.flipbooks.front().fileName)) {
                RowLabel(Get("component.flipbook.name").c_str());
                ImGui::InputText("##name", &c.flipbooks.front().name);
                Tooltip(Get("editor.tooltip.component.flipbook.name").c_str());
            }

            std::string fileName = c.flipbooks.empty() ? c.flipbookFileName : c.flipbooks.front().fileName;
            if (MapEditorInternal::DrawAssetField(Get("component.flipbook.file_name").c_str(), fileName, AssetKind::Flipbook)) {
                if (c.flipbooks.empty()) c.flipbookFileName = fileName;
                else SetFlipbookRowFile(c, c.flipbooks.front(), fileName);
            }
            Tooltip(Get("editor.tooltip.component.flipbook.file_name").c_str());

            FlipbookOpenEditorButton(fileName);

            int loopMode = c.flipbooks.empty() ? FLIPBOOK_LOOP_SAME_AS_FILE : c.flipbooks.front().loopMode;
            if (!fileName.empty() && FlipbookLoopCombo(loopMode, fileName)) {
                MakeFlipbookList(c);
                c.flipbooks.front().loopMode = loopMode;
            }
        }

        {
            PrefabField prefabField("speed");
            InputOrDrag(LabelRow(Get("component.flipbook.speed")).c_str(), &c.speed, draggable, 0.01f);
            Tooltip(Get("editor.tooltip.component.flipbook.speed").c_str());
        }

        // Only a question when there are several.
        if (sprites.size() > 1) {
            PrefabField prefabField("spriteInstanceID");
            const auto spriteLabel = [&](const int index) {
                return index < 0
                    ? Get("component.flipbook.first_sprite")
                    : Get(uiEntity ? "component.ui_sprite" : "component.sprite") + " " + std::to_string(index + 1);
            };

            if (SearchCombo::Begin(LabelRow(Get("component.flipbook.sprite")).c_str(), spriteLabel(selectedSprite).c_str())) {
                if (SearchCombo::Item(spriteLabel(-1).c_str(), selectedSprite == -1))
                    c.spriteInstanceID = INVALID_COMPONENT_INSTANCE_ID;

                for (int i = 0; i < static_cast<int>(sprites.size()); ++i) {
                    ImGui::PushID(i);
                    if (SearchCombo::Item(spriteLabel(i).c_str(), selectedSprite == i))
                        c.spriteInstanceID = sprites[i];
                    ImGui::PopID();
                }

                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.component.flipbook.sprite").c_str());
        }

        if (list) {
            PrefabField prefabField("startWith");
            const FlipbookEntry *start = FlipbookSystem::StartEntry(c);
            const auto rowLabel = [](const FlipbookEntry &entry) {
                return (entry.name.empty() ? Get("component.flipbook.unnamed") : entry.name) + "##" + std::to_string(entry.id);
            };

            if (SearchCombo::Begin(LabelRow(Get("component.flipbook.start_with")).c_str(),
                                   start->name.empty() ? Get("component.flipbook.unnamed").c_str() : start->name.c_str())) {
                for (const FlipbookEntry &entry : c.flipbooks)
                    if (SearchCombo::Item(rowLabel(entry).c_str(), &entry == start)) c.startWith = entry.id;
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.component.flipbook.start_with").c_str());
        }

        {
            // Follows the file until it's clicked.
            PrefabField prefabField("playOnStart");
            const FlipbookEntry *start = FlipbookSystem::StartEntry(c);
            const FlipbookAsset *asset = FlipbookAssetOf(start != nullptr ? start->fileName : c.flipbookFileName);
            bool playOnStart = c.playOnStart == FlipbookPlayOnStart::SAME_AS_FILE ? asset == nullptr || asset->playOnStart
                                                                                 : c.playOnStart == FlipbookPlayOnStart::YES;
            if (CheckboxRow(Get("component.flipbook.play_on_start").c_str(), &playOnStart))
                c.playOnStart = playOnStart ? FlipbookPlayOnStart::YES : FlipbookPlayOnStart::NO;
            Tooltip(Get("editor.tooltip.component.flipbook.play_on_start").c_str());
        }

        if (list) {
            PrefabField prefabField("usePriority");
            CheckboxRow(Get("component.flipbook.use_priority").c_str(), &c.usePriority);
            Tooltip(Get("editor.tooltip.component.flipbook.use_priority").c_str());
        }

        if (!list) {
            for (const std::string &problem : FlipbookFileProblems(c.flipbooks.empty() ? c.flipbookFileName : c.flipbooks.front().fileName, usedSlots))
                WarningText(problem.c_str());
        }

        ImGui::Spacing();

        {
            PrefabField prefabField("flipbooks");
            FlipbookRowAction action;

            // The row + Add Flipbook just made: it opens by itself, to be filled in.
            static ComponentInstanceID addedTo = INVALID_COMPONENT_INSTANCE_ID;
            static std::uint32_t addedRow = 0;

            for (size_t i = 0; list && i < c.flipbooks.size(); ++i) {
                FlipbookEntry &entry = c.flipbooks[i];
                ImGui::PushID(static_cast<int>(entry.id));

                const std::vector<std::string> problems = FlipbookFileProblems(entry.fileName, usedSlots);

                if (addedTo == c.instanceID && addedRow == entry.id) {
                    ImGui::SetNextItemOpen(true);
                    addedRow = 0;
                }

                if (FlipbookRowHeader(c, i, !problems.empty(), action)) {
                    RowLabel(Get("component.flipbook.name").c_str());
                    ImGui::InputText("##name", &entry.name);
                    Tooltip(Get("editor.tooltip.component.flipbook.name").c_str());

                    const bool nameTaken = std::ranges::any_of(c.flipbooks, [&](const FlipbookEntry &other) {
                        return other.id != entry.id && !entry.name.empty() && other.name == entry.name;
                    });
                    if (nameTaken) WarningText(Get("component.flipbook.name_taken").c_str());

                    std::string fileName = entry.fileName;
                    if (MapEditorInternal::DrawAssetField(Get("component.flipbook.file_name").c_str(), fileName, AssetKind::Flipbook))
                        SetFlipbookRowFile(c, entry, fileName);
                    FlipbookOpenEditorButton(entry.fileName);

                    FlipbookLoopCombo(entry.loopMode, entry.fileName);

                    InputOrDrag(LabelRow(Get("component.flipbook.speed")).c_str(), &entry.speed, draggable, 0.01f);
                    Tooltip(Get("editor.tooltip.component.flipbook.row_speed").c_str());

                    // Greyed out for one that never finishes.
                    const bool finishes = FlipbookRowLoopMode(entry) == FlipbookLoopMode::Once;
                    ImGui::BeginDisabled(!finishes);
                    const FlipbookEntry *next = FlipbookSystem::FindEntry(c, entry.thenPlay);
                    const std::string nothing = Get("component.flipbook.then_play.nothing");
                    if (SearchCombo::Begin(LabelRow(Get("component.flipbook.then_play")).c_str(), next != nullptr ? next->name.c_str() : nothing.c_str())) {
                        if (SearchCombo::Item(nothing.c_str(), next == nullptr)) entry.thenPlay = 0;
                        for (const FlipbookEntry &other : c.flipbooks) {
                            if (other.id == entry.id) continue;
                            const std::string label = (other.name.empty() ? Get("component.flipbook.unnamed") : other.name) + "##" + std::to_string(other.id);
                            if (SearchCombo::Item(label.c_str(), next == &other)) entry.thenPlay = other.id;
                        }
                        SearchCombo::End();
                    }
                    ImGui::EndDisabled();
                    TooltipEvenDisabled(Get(finishes ? "editor.tooltip.component.flipbook.then_play" : "editor.tooltip.component.flipbook.then_play_loops").c_str());

                    for (const std::string &problem : problems) WarningText(problem.c_str());
                    ImGui::TreePop();
                }

                ImGui::PopID();
            }

            ApplyFlipbookRowAction(c, action);

            const auto addRow = [&](const std::string &fileName) {
                MakeFlipbookList(c);
                addedRow = AddFlipbookRow(c, fileName).id;
                addedTo = c.instanceID;
            };

            if (list || !c.flipbookFileName.empty()) {
                if (ImGui::Button(("+ " + Get("component.flipbook.add")).c_str(), ImVec2(-FLT_MIN, 0.0f))) addRow({});
                Tooltip(Get("editor.tooltip.component.flipbook.add").c_str());

                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Flipbook)))
                        addRow(AssetBrowser::ToAssetReference(static_cast<const char *>(dropped->Data), AssetKind::Flipbook));
                    ImGui::EndDragDropTarget();
                }
            }
        }

        TidyFlipbookList(c);
        EndSection();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Model Animation component: the same list, of a model's clips
    // ─────────────────────────────────────────────────────────────────────────

    // A row's name, or what stands in for it.
    static std::string ModelClipLabel(const ModelAnimationEntry &entry) {
        return entry.name.empty() ? Get("component.flipbook.unnamed") : entry.name;
    }

    // `clip`, or the model's first for an unset one.
    static std::string ModelClipOrFirst(const std::string &clip, const ModelRig *rig) {
        return clip.empty() && rig != nullptr && !rig->clips.empty() ? rig->clips.front().name : clip;
    }

    // What people see for it: Mixamo calls every clip "mixamo.com".
    static std::string ModelClipShownName(const std::string &clip, const ModelRig *rig) {
        const std::string name = ModelClipOrFirst(clip, rig);
        const int index = rig != nullptr ? rig->FindClip(name) : -1;
        return index != -1 ? rig->clips[index].label : name;
    }

    // A .modelanim a component or a row uses, with what's wrong with it.
    struct ModelClipSource {
        const ModelAnimationAsset *asset = nullptr;
        const ModelRig *rig = nullptr;
        bool loading = false;
        bool otherBones = false; // `driven` can't play its clips
        std::string problem;
    };

    static ModelClipSource FindModelClipSource(const std::string &file, const ComponentModel *driven) {
        ModelClipSource source;
        if (file.empty()) return source;

        source.asset = ModelAnimationLibrary::Get(file);
        if (source.asset == nullptr) {
            source.problem = Get("component.model_animation.missing_file");
            return source;
        }
        source.rig = ModelRigs::Find(source.asset->model, source.loading);
        if (source.rig == nullptr) {
            if (!source.loading) source.problem = Get("component.model_animation.missing_model");
            return source;
        }
        if (source.rig->clips.empty()) source.problem = Get("component.model_animation.no_clips");
        else if (driven != nullptr && !driven->fileName.empty() && driven->fileName != source.asset->model) {
            bool drivenLoading = false;
            if (ModelRigs::Find(driven->fileName, drivenLoading) == nullptr) return source;
            const ModelRetarget *retarget = ModelRigs::Retarget(source.asset->model, driven->fileName);
            source.otherBones = retarget != nullptr && !retarget->fits;
            if (source.otherBones) source.problem = Get("component.model_animation.other_bones") + " " + source.asset->model;
        }
        return source;
    }

    static FlipbookLoopMode ModelClipLoopMode(const ComponentModelAnimation &c, const ModelAnimationEntry &entry) {
        if (entry.loopMode != FLIPBOOK_LOOP_SAME_AS_FILE) return static_cast<FlipbookLoopMode>(entry.loopMode);
        const ModelAnimationAsset *asset = ModelAnimationLibrary::Get(ModelAnimationSystem::FileOf(c, &entry));
        bool loading = false;
        return asset != nullptr ? asset->SettingsOf(ModelClipOrFirst(entry.clip, ModelRigs::Find(asset->model, loading))).loopMode : FlipbookLoopMode::Loop;
    }

    static std::string UniqueModelClipName(const ComponentModelAnimation &c, const std::string &name, const std::uint32_t ownID) {
        std::string unique = name;
        const auto taken = [&](const ModelAnimationEntry &entry) { return entry.id != ownID && entry.name == unique; };
        for (int number = 2; !name.empty() && std::ranges::any_of(c.clips, taken); ++number) unique = name + " " + std::to_string(number);
        return unique;
    }

    static ModelAnimationEntry &AddModelClipRow(ComponentModelAnimation &c, const std::string &file, const std::string &clip, const ModelRig *rig) {
        ModelAnimationEntry entry;
        for (const ModelAnimationEntry &other : c.clips) entry.id = std::max(entry.id, other.id);
        ++entry.id;
        entry.animationFile = file;
        entry.clip = clip;
        entry.name = UniqueModelClipName(c, ModelClipShownName(clip, rig), entry.id);
        c.clips.push_back(std::move(entry));
        return c.clips.back();
    }

    // A name nobody typed: it's the clip's, or the row's file's.
    static bool ModelClipNameFollows(const ComponentModelAnimation &c, const ModelAnimationEntry &entry, const ModelRig *rig) {
        const std::string file = std::filesystem::path(entry.animationFile).stem().string();
        return entry.name.empty() || entry.name == UniqueModelClipName(c, ModelClipShownName(entry.clip, rig), entry.id) ||
               entry.name == UniqueModelClipName(c, entry.clip, entry.id) || (!file.empty() && entry.name == UniqueModelClipName(c, file, entry.id));
    }

    static void SetModelClipOfRow(ComponentModelAnimation &c, ModelAnimationEntry &entry, const std::string &clip, const ModelRig *rig) {
        const bool follows = ModelClipNameFollows(c, entry, rig);
        entry.clip = clip;
        if (follows) entry.name = UniqueModelClipName(c, ModelClipShownName(clip, rig), entry.id);
    }

    // Goes to the new file's first clip, unless it has the same one.
    static void SetModelClipFileOfRow(ComponentModelAnimation &c, ModelAnimationEntry &entry, const std::string &file, const ModelRig *oldRig) {
        const bool follows = ModelClipNameFollows(c, entry, oldRig);
        entry.animationFile = file;

        const ModelClipSource source = FindModelClipSource(file, nullptr);
        if (source.rig == nullptr || source.rig->FindClip(entry.clip) == -1) entry.clip.clear();
        if (!follows) return;
        // Not read yet: the file's own name will do.
        const std::string name = file.empty() || (source.rig != nullptr && source.rig->clips.size() > 1)
                                     ? ModelClipShownName(entry.clip, source.rig)
                                     : std::filesystem::path(file).stem().string();
        if (!name.empty()) entry.name = UniqueModelClipName(c, name, entry.id);
    }

    // The .modelanim and what's wrong with it. True when another was picked.
    static bool ModelClipFileField(std::string &file, const ModelClipSource &source, ComponentModel *driven, const bool offerCreate) {
        const std::string before = file;
        MapEditorInternal::DrawAssetField(Get("component.model_animation.file_name").c_str(), file, AssetKind::ModelAnimation);
        Tooltip(Get("editor.tooltip.component.model_animation.file_name").c_str());

        if (!file.empty()) {
            if (ImGui::SmallButton(Get("component.model_animation.open_editor").c_str()))
                MapEditorInternal::assetBrowser.RequestOpenModelAnimation(ProjectManager::GetAssetsPath() / file);
        }
        else if (offerCreate && driven != nullptr && !driven->fileName.empty()) {
            if (ImGui::SmallButton(Get("component.model_animation.create").c_str()))
                file = MapEditorInternal::assetBrowser.CreateModelAnimationFor(driven->fileName);
            Tooltip(Get("editor.tooltip.component.model_animation.create").c_str());
        }

        if (source.loading) ImGui::TextDisabled("%s", Get("component.model_animation.loading").c_str());
        if (!source.problem.empty()) WarningText(source.problem.c_str());
        if (driven != nullptr && source.rig != nullptr && (source.otherBones || driven->fileName.empty()))
            if (ImGui::SmallButton(Get("component.model_animation.use_model").c_str())) driven->fileName = source.asset->model;
        return file != before;
    }

    // The model's clips to pick from. True when another was picked.
    static bool ModelClipCombo(std::string &clip, const ModelRig *rig) {
        const std::string shown = ModelClipOrFirst(clip, rig);
        const bool missing = rig != nullptr && !shown.empty() && rig->FindClip(shown) == -1;
        bool changed = false;
        if (SearchCombo::Begin(LabelRow(Get("component.model_animation.clip")).c_str(),
                               (missing ? shown + " " + Get("events.field.missing") : ModelClipShownName(clip, rig)).c_str())) {
            for (size_t i = 0; rig != nullptr && i < rig->clips.size(); ++i) {
                char length[24];
                snprintf(length, sizeof(length), "  (%.2f s)##", rig->clips[i].length);
                if (!SearchCombo::Item((rig->clips[i].label + length + std::to_string(i)).c_str(), rig->clips[i].name == shown)) continue;
                clip = rig->clips[i].name;
                changed = true;
            }
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.component.model_animation.clip").c_str());
        return changed;
    }

    static bool ModelClipLoopCombo(int &loopMode, const std::string &clip, const ModelAnimationAsset *asset) {
        const auto label = [&](const int mode) {
            if (mode != FLIPBOOK_LOOP_SAME_AS_FILE) return Get(FlipbookLoopModeKey(static_cast<FlipbookLoopMode>(mode)));
            return Get("component.flipbook.loop.same_as_file") +
                   (asset != nullptr ? " (" + Get(FlipbookLoopModeKey(asset->SettingsOf(clip).loopMode)) + ")" : "");
        };

        bool changed = false;
        if (SearchCombo::Begin(LabelRow(Get("component.flipbook.loop")).c_str(), label(loopMode).c_str())) {
            for (int mode = FLIPBOOK_LOOP_SAME_AS_FILE; mode <= static_cast<int>(FlipbookLoopMode::PingPong); ++mode) {
                if (!SearchCombo::Item(label(mode).c_str(), loopMode == mode)) continue;
                loopMode = mode;
                changed = true;
            }
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.component.model_animation.loop").c_str());
        return changed;
    }

    static bool ModelClipRowHeader(const ComponentModelAnimation &c, const size_t index, const bool problem, FlipbookRowAction &action) {
        const ModelAnimationEntry &entry = c.clips[index];
        const ImGuiStyle &style = ImGui::GetStyle();
        const bool open = MiniHeader("##clip_row");

        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        const float height = headerMax.y - headerMin.y;
        const bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        const std::string title = ModelClipLabel(entry);
        Tooltip(Get(c.usePriority ? "editor.tooltip.component.flipbook.row_priority" : "editor.tooltip.component.flipbook.row").c_str());

        if (ImGui::BeginDragDropSource()) {
            const FlipbookRowPayload payload{c.instanceID, index};
            ImGui::SetDragDropPayload("TILKY_MODEL_CLIP_ROW", &payload, sizeof(payload));
            ImGui::TextUnformatted(title.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload("TILKY_MODEL_CLIP_ROW")) {
                const auto *payload = static_cast<const FlipbookRowPayload *>(dropped->Data);
                if (payload->instanceID == c.instanceID) action = {FlipbookRowAction::Kind::Move, payload->index, index};
            }
            ImGui::EndDragDropTarget();
        }

        const FlipbookLoopMode mode = ModelClipLoopMode(c, entry);
        std::string detail = Get(FlipbookLoopModeKey(mode));
        if (mode == FlipbookLoopMode::Once)
            if (const ModelAnimationEntry *next = ModelAnimationSystem::FindEntry(c, entry.thenPlay)) detail += " -> " + next->name;

        // The one showing right now (Play) has its name in the accent colour.
        const bool showing = c.started && c.currentEntryID == entry.id;
        const ImU32 titleColor = problem ? IM_COL32(242, 166, 76, 255) : ImGui::GetColorU32(showing ? ImGuiCol_CheckMark : ImGuiCol_Text);

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        const float x = headerMin.x + ImGui::GetTreeNodeToLabelSpacing();
        const float right = headerMax.x - height;
        const float textY = headerMin.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
        const float titleEnd = x + ImGui::CalcTextSize(title.c_str()).x + style.ItemSpacing.x * 2.0f;

        drawList->PushClipRect(ImVec2(x, headerMin.y), ImVec2(right, headerMax.y), true);
        drawList->AddText(ImVec2(x, textY), titleColor, title.c_str());
        drawList->AddText(ImVec2(std::max(titleEnd, right - ImGui::CalcTextSize(detail.c_str()).x - style.ItemSpacing.x), textY),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled), detail.c_str());
        drawList->PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(right, headerMin.y));
        if (MenuDotsButton("##row_menu", height) || openMenu) ImGui::OpenPopup("row_menu");

        if (ImGui::BeginPopup("row_menu")) {
            if (MenuAction(Get("entity.component_menu.move_up"), nullptr, index > 0))
                action = {FlipbookRowAction::Kind::Move, index, index - 1};
            if (MenuAction(Get("entity.component_menu.move_down"), nullptr, index + 1 < c.clips.size()))
                action = {FlipbookRowAction::Kind::Move, index, index + 1};
            if (MenuAction(Get("flipbook_editor.duplicate"))) action = {FlipbookRowAction::Kind::Duplicate, index};
            ImGui::Separator();
            if (DangerMenuAction(Get("common.delete"))) action = {FlipbookRowAction::Kind::Remove, index};
            ImGui::EndPopup();
        }

        ImGui::SetCursorScreenPos(afterHeader);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return open;
    }

    static void ApplyModelClipRowAction(ComponentModelAnimation &c, const FlipbookRowAction &action) {
        if (action.kind == FlipbookRowAction::Kind::None || action.index >= c.clips.size()) return;
        const auto at = [&](const size_t index) { return c.clips.begin() + static_cast<std::ptrdiff_t>(index); };

        if (action.kind == FlipbookRowAction::Kind::Move) {
            if (action.target >= c.clips.size() || action.target == action.index) return;
            ModelAnimationEntry moved = std::move(c.clips[action.index]);
            c.clips.erase(at(action.index));
            c.clips.insert(at(action.target), std::move(moved));
        }
        else if (action.kind == FlipbookRowAction::Kind::Duplicate) {
            ModelAnimationEntry copy = c.clips[action.index];
            copy.id = AddModelClipRow(c, copy.animationFile, copy.clip, nullptr).id;
            c.clips.pop_back();
            copy.name = UniqueModelClipName(c, copy.name, copy.id);
            c.clips.insert(at(action.index + 1), std::move(copy));
        }
        else {
            const std::uint32_t id = c.clips[action.index].id;
            c.clips.erase(at(action.index));
            for (ModelAnimationEntry &entry : c.clips) if (entry.thenPlay == id) entry.thenPlay = 0;
            if (c.startWith == id) c.startWith = c.clips.empty() ? 0 : c.clips.front().id;
            if (c.clips.empty()) c.clip.clear();
        }
    }

    // As TidyFlipbookList: a list that says nothing more than its one clip isn't kept.
    static void TidyModelClipList(ComponentModelAnimation &c) {
        if (c.started || c.clips.empty()) return;
        if (const ModelAnimationEntry *start = ModelAnimationSystem::StartEntry(c)) {
            c.animationFile = start->animationFile;
            c.clip = start->clip;
        }

        const ModelAnimationEntry &first = c.clips.front();
        if (c.clips.size() > 1 || first.loopMode != FLIPBOOK_LOOP_SAME_AS_FILE || first.speed != 1.0f) return;
        if (first.name != first.clip && first.name != ModelClipShownName(first.clip, FindModelClipSource(first.animationFile, nullptr).rig)) return;
        c.clips.clear();
        c.startWith = 0;
        c.usePriority = false;
    }

    static void DrawModelAnimationInspector(Entity &entity, ComponentModelAnimation &c, const bool draggable) {
        const std::vector<ComponentModel *> models = entity.GetComponents<ComponentModel>();
        int selectedModel = -1;
        for (int i = 0; i < static_cast<int>(models.size()); ++i)
            if (models[i]->instanceID == c.modelInstanceID) selectedModel = i;
        ComponentModel *driven = models.empty() ? nullptr : models[std::max(selectedModel, 0)];

        BeginSection(Get("component.model_animation").c_str());
        if (driven == nullptr) WarningText(Get("component.model_animation.no_model").c_str());

        const bool list = c.clips.size() > 1;

        if (!list) {
            PrefabField prefabField(c.clips.empty() ? "animationFile" : "clips");
            std::string file = c.clips.empty() ? c.animationFile : c.clips.front().animationFile;
            const ModelClipSource source = FindModelClipSource(file, driven);
            if (ModelClipFileField(file, source, driven, true)) {
                if (c.clips.empty()) c.animationFile = file;
                else SetModelClipFileOfRow(c, c.clips.front(), file, source.rig);
            }
        }

        // The one file's. With a list, the last row's: what + Add Clip goes on with.
        const std::string lastFile = c.clips.empty() ? c.animationFile : c.clips.back().animationFile;
        const ModelClipSource last = FindModelClipSource(lastFile, driven);
        const ModelRig *rig = last.rig;

        if (!list && rig != nullptr && !rig->clips.empty()) {
            // One clip: just its fields. It becomes a list row when it needs more.
            PrefabField prefabField(c.clips.empty() ? "clip" : "clips");

            // The last row left of a list keeps the name scripts may use.
            if (!c.clips.empty() && c.clips.front().name != c.clips.front().clip && c.clips.front().name != ModelClipShownName(c.clips.front().clip, rig)) {
                RowLabel(Get("component.flipbook.name").c_str());
                ImGui::InputText("##name", &c.clips.front().name);
                Tooltip(Get("editor.tooltip.component.model_animation.name").c_str());
            }

            std::string clip = c.clips.empty() ? c.clip : c.clips.front().clip;
            if (ModelClipCombo(clip, rig)) {
                if (c.clips.empty()) c.clip = clip;
                else SetModelClipOfRow(c, c.clips.front(), clip, rig);
            }

            int loopMode = c.clips.empty() ? FLIPBOOK_LOOP_SAME_AS_FILE : c.clips.front().loopMode;
            if (ModelClipLoopCombo(loopMode, ModelClipOrFirst(clip, rig), last.asset)) {
                if (c.clips.empty()) c.startWith = AddModelClipRow(c, lastFile, ModelClipOrFirst(clip, rig), rig).id;
                c.clips.front().loopMode = loopMode;
            }
        }

        {
            PrefabField prefabField("speed");
            InputOrDrag(LabelRow(Get("component.flipbook.speed")).c_str(), &c.speed, draggable, 0.01f);
            Tooltip(Get("editor.tooltip.component.model_animation.speed").c_str());
        }

        // Only a question when there are several.
        if (models.size() > 1) {
            PrefabField prefabField("modelInstanceID");
            const auto label = [&](const int index) {
                return index < 0 ? Get("component.model_animation.first_model") : Get("component.model") + " " + std::to_string(index + 1);
            };
            if (SearchCombo::Begin(LabelRow(Get("component.model")).c_str(), label(selectedModel).c_str())) {
                for (int i = -1; i < static_cast<int>(models.size()); ++i)
                    if (SearchCombo::Item(label(i).c_str(), i == selectedModel))
                        c.modelInstanceID = i < 0 ? INVALID_COMPONENT_INSTANCE_ID : models[i]->instanceID;
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.component.model_animation.model").c_str());
        }

        if (list) {
            PrefabField prefabField("startWith");
            const ModelAnimationEntry *start = ModelAnimationSystem::StartEntry(c);
            if (SearchCombo::Begin(LabelRow(Get("component.flipbook.start_with")).c_str(), ModelClipLabel(*start).c_str())) {
                for (const ModelAnimationEntry &entry : c.clips)
                    if (SearchCombo::Item((ModelClipLabel(entry) + "##" + std::to_string(entry.id)).c_str(), &entry == start)) c.startWith = entry.id;
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.component.model_animation.start_with").c_str());
        }

        {
            PrefabField prefabField("playOnStart");
            CheckboxRow(Get("component.flipbook.play_on_start").c_str(), &c.playOnStart);
            Tooltip(Get("editor.tooltip.component.model_animation.play_on_start").c_str());
        }

        if (list) {
            PrefabField prefabField("usePriority");
            CheckboxRow(Get("component.flipbook.use_priority").c_str(), &c.usePriority);
            Tooltip(Get("editor.tooltip.component.model_animation.use_priority").c_str());
        }

        ImGui::Spacing();

        {
            PrefabField prefabField("clips");
            FlipbookRowAction action;

            // The row + Add Clip just made: it opens by itself, to be filled in.
            static ComponentInstanceID addedTo = INVALID_COMPONENT_INSTANCE_ID;
            static std::uint32_t addedRow = 0;

            for (size_t i = 0; list && i < c.clips.size(); ++i) {
                ModelAnimationEntry &entry = c.clips[i];
                ImGui::PushID(static_cast<int>(entry.id));

                if (addedTo == c.instanceID && addedRow == entry.id) {
                    ImGui::SetNextItemOpen(true);
                    addedRow = 0;
                }

                const ModelClipSource source = FindModelClipSource(entry.animationFile, driven);
                const bool missing = source.rig != nullptr && !entry.clip.empty() && source.rig->FindClip(entry.clip) == -1;
                if (ModelClipRowHeader(c, i, missing || entry.animationFile.empty() || !source.problem.empty(), action)) {
                    RowLabel(Get("component.flipbook.name").c_str());
                    ImGui::InputText("##name", &entry.name);
                    Tooltip(Get("editor.tooltip.component.model_animation.name").c_str());

                    if (std::ranges::any_of(c.clips, [&](const ModelAnimationEntry &other) {
                            return other.id != entry.id && !entry.name.empty() && other.name == entry.name;
                        }))
                        WarningText(Get("component.model_animation.name_taken").c_str());

                    std::string file = entry.animationFile;
                    if (ModelClipFileField(file, source, driven, false)) SetModelClipFileOfRow(c, entry, file, source.rig);

                    std::string clip = entry.clip;
                    if (ModelClipCombo(clip, source.rig)) SetModelClipOfRow(c, entry, clip, source.rig);
                    ModelClipLoopCombo(entry.loopMode, ModelClipOrFirst(entry.clip, source.rig), source.asset);

                    InputOrDrag(LabelRow(Get("component.flipbook.speed")).c_str(), &entry.speed, draggable, 0.01f);
                    Tooltip(Get("editor.tooltip.component.model_animation.row_speed").c_str());

                    // Greyed out for one that never finishes.
                    const bool finishes = ModelClipLoopMode(c, entry) == FlipbookLoopMode::Once;
                    ImGui::BeginDisabled(!finishes);
                    const ModelAnimationEntry *next = ModelAnimationSystem::FindEntry(c, entry.thenPlay);
                    const std::string nothing = Get("component.flipbook.then_play.nothing");
                    if (SearchCombo::Begin(LabelRow(Get("component.flipbook.then_play")).c_str(), next != nullptr ? next->name.c_str() : nothing.c_str())) {
                        if (SearchCombo::Item(nothing.c_str(), next == nullptr)) entry.thenPlay = 0;
                        for (const ModelAnimationEntry &other : c.clips)
                            if (other.id != entry.id &&
                                SearchCombo::Item((ModelClipLabel(other) + "##" + std::to_string(other.id)).c_str(), next == &other))
                                entry.thenPlay = other.id;
                        SearchCombo::End();
                    }
                    ImGui::EndDisabled();
                    TooltipEvenDisabled(Get(finishes ? "editor.tooltip.component.model_animation.then_play" : "editor.tooltip.component.model_animation.then_play_loops").c_str());

                    if (missing) WarningText(Get("component.model_animation.missing_clip").c_str());
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }

            ApplyModelClipRowAction(c, action);

            const auto addRow = [&](const std::string &file, const std::string &clip, const ModelRig *clipRig) {
                if (c.clips.empty()) c.startWith = AddModelClipRow(c, lastFile, ModelClipOrFirst(c.clip, rig), rig).id;
                ModelAnimationEntry &added = AddModelClipRow(c, file, clip, clipRig);
                addedRow = added.id;
                addedTo = c.instanceID;
                return &added;
            };

            if (list || (rig != nullptr && !rig->clips.empty())) {
                if (ImGui::Button(("+ " + Get("component.model_animation.add")).c_str(), ImVec2(-FLT_MIN, 0.0f))) {
                    // From the same file: its next clip that isn't in the list yet.
                    const auto listed = [&](const std::string &clip) {
                        if (c.clips.empty()) return clip == ModelClipOrFirst(c.clip, rig);
                        return std::ranges::any_of(c.clips, [&](const ModelAnimationEntry &entry) {
                            return entry.animationFile == lastFile && ModelClipOrFirst(entry.clip, rig) == clip;
                        });
                    };
                    std::string next = ModelClipOrFirst({}, rig);
                    if (rig != nullptr)
                        for (const ModelRig::Clip &clip : rig->clips)
                            if (!listed(clip.name)) { next = clip.name; break; }
                    addRow(lastFile, next, rig);
                }
                Tooltip(Get("editor.tooltip.component.model_animation.add").c_str());

                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::ModelAnimation))) {
                        const std::string file = AssetBrowser::ToAssetReference(static_cast<const char *>(dropped->Data), AssetKind::ModelAnimation);
                        SetModelClipFileOfRow(c, *addRow({}, {}, nullptr), file, nullptr);
                    }
                    ImGui::EndDragDropTarget();
                }
            }
        }

        TidyModelClipList(c);
        EndSection();
    }

    // A small red button, for the header row and card corners.
    static bool SmallDangerButton(const char *label) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.08f, 0.08f, 1.0f));
        const bool pressed = ImGui::SmallButton(label);
        ImGui::PopStyleColor(3);
        return pressed;
    }

    // Offset, scale and flips - the settings every floor, ceiling and wall
    // surface has. `prefix` picks the sector or wall translation keys.
    static void TextureTransformRows(const char *prefix, Vector2 &offset, Vector2 &scale, bool &flipX, bool &flipY,
                                     const bool draggable) {
        const std::string p = prefix;

        Property(Get("inspector.texture_offset").c_str());
        InputOrDrag2("##Offset", &offset.x, draggable);
        Tooltip(Get("editor.tooltip." + p + ".texture_offset").c_str());

        Property(Get("inspector.texture_scale").c_str());
        InputOrDrag2("##Scale", &scale.x, draggable);
        Tooltip(Get("editor.tooltip." + p + ".texture_scale").c_str());

        Property(Get("inspector.texture_flip").c_str());
        ImGui::Checkbox("X##FlipX", &flipX);
        ImGui::SameLine();
        ImGui::Checkbox("Y##FlipY", &flipY);
    }

    // What a frame's ⋮ menu asked for this frame; applied after the frames
    // are drawn so the list never changes under the loop.
    struct FrameAction {
        enum class Kind { None, MoveUp, MoveDown, Duplicate, PlacementToAll, ColorToAll, Remove } kind = Kind::None;
        size_t index = 0;
    };

    // "Frame 2   brick_wall   0.50 s": a collapsible mini header with the
    // frame's thumbnail, and a ⋮ menu at its right end that works while it is
    // collapsed.
    static bool FrameHeader(const SurfaceTexture &texture, const size_t index, FrameAction &action) {
        const TextureFrame &frame = texture.frames[index];
        const size_t count = texture.frames.size();
        const ImGuiStyle &style = ImGui::GetStyle();

        // All start closed, so the list reads at a glance.
        const bool open = MiniHeader("##frame");

        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        const float height = headerMax.y - headerMin.y;
        const bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        float x = headerMin.x + ImGui::GetTreeNodeToLabelSpacing();

        const float thumb = height - 4.0f;
        if (const ImTextureID preview = MapEditorInternal::GetPreviewTextureID(frame.texture); preview != ImTextureID{})
            drawList->AddImage(preview, ImVec2(x, headerMin.y + 2.0f), ImVec2(x + thumb, headerMin.y + 2.0f + thumb));
        else
            drawList->AddRect(ImVec2(x, headerMin.y + 2.0f), ImVec2(x + thumb, headerMin.y + 2.0f + thumb),
                              ImGui::GetColorU32(ImGuiCol_TextDisabled), 2.0f);
        x += thumb + style.ItemInnerSpacing.x * 2.0f;

        char title[64];
        std::snprintf(title, sizeof(title), Get("texture.frame.label").c_str(), static_cast<int>(index) + 1);

        const std::string name = frame.texture.empty()
            ? Get("texture.frame.empty")
            : std::filesystem::path(frame.texture).stem().string();

        char duration[32] = "";
        if (count > 1) std::snprintf(duration, sizeof(duration), "%.2f s", frame.duration);

        const float textY = headerMin.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
        const float right = headerMax.x - height;

        // The frame showing right now (Play, 3D view) has its title in the
        // accent colour.
        const bool showing = count > 1 && static_cast<size_t>(texture.CurrentFrameIndex()) == index;

        drawList->PushClipRect(ImVec2(x, headerMin.y), ImVec2(right, headerMax.y), true);
        drawList->AddText(ImVec2(x, textY), ImGui::GetColorU32(showing ? ImGuiCol_CheckMark : ImGuiCol_Text), title);
        x += ImGui::CalcTextSize(title).x + style.ItemSpacing.x * 2.0f;
        drawList->AddText(ImVec2(x, textY), ImGui::GetColorU32(ImGuiCol_TextDisabled), name.c_str());

        if (duration[0] != '\0') {
            const float durationX = right - ImGui::CalcTextSize(duration).x - style.ItemSpacing.x;
            drawList->AddText(ImVec2(std::max(durationX, x + ImGui::CalcTextSize(name.c_str()).x + style.ItemSpacing.x), textY),
                              ImGui::GetColorU32(ImGuiCol_TextDisabled), duration);
        }
        drawList->PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(headerMax.x - height, headerMin.y));
        if (MenuDotsButton("##frame_menu", height) || openMenu) ImGui::OpenPopup("frame_menu");
        Tooltip(Get("editor.tooltip.texture.frame.menu").c_str());

        if (ImGui::BeginPopup("frame_menu")) {
            ImGui::TextDisabled("%s", title);
            ImGui::Separator();

            if (ImGui::MenuItem(Get("texture.frame.move_up").c_str(), nullptr, false, index > 0))
                action = {FrameAction::Kind::MoveUp, index};
            if (ImGui::MenuItem(Get("texture.frame.move_down").c_str(), nullptr, false, index + 1 < count))
                action = {FrameAction::Kind::MoveDown, index};
            if (ImGui::MenuItem(Get("texture.frame.duplicate").c_str()))
                action = {FrameAction::Kind::Duplicate, index};
            if (ImGui::MenuItem(Get("texture.frame.placement_to_all").c_str(), nullptr, false, count > 1))
                action = {FrameAction::Kind::PlacementToAll, index};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get("editor.tooltip.texture.frame.placement_to_all").c_str());
            if (ImGui::MenuItem(Get("texture.frame.color_to_all").c_str(), nullptr, false, count > 1))
                action = {FrameAction::Kind::ColorToAll, index};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get("editor.tooltip.texture.frame.color_to_all").c_str());

            ImGui::Separator();
            if (ImGui::MenuItem(Get("texture.frame.remove").c_str()))
                action = {FrameAction::Kind::Remove, index};
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get("editor.tooltip.texture.frame.remove").c_str());

            ImGui::EndPopup();
        }

        ImGui::SetCursorScreenPos(afterHeader);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return open;
    }

    // Duration with its unit, a drag like every other number field.
    static bool DurationField(const char *id, float &seconds, [[maybe_unused]] const bool draggable) {
        const bool changed =
            ImGui::DragFloat(id, &seconds, 0.01f, 0.0f, FLT_MAX, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
        if (changed) seconds = std::max(seconds, 0.0f);
        return changed;
    }

    // A frame's color row: RGBA, not clamped, with Reset. On a wall piece
    // it multiplies the wall's color.
    static bool FrameColorRow(const bool wallPiece, Vector4 &color) {

        Property(Get("inspector.color").c_str());
        const float colorWidth = WidthBeforeReset();
        FieldWidth(colorWidth);
        bool changed = ImGui::ColorEdit4("##FrameColor", &color.x,
                                         ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf |
                                         ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float | CompactColorFlags(colorWidth, 4));
        Tooltip(Get(wallPiece ? "editor.tooltip.wall.piece_color" : "editor.tooltip.texture.frame.color").c_str());
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        if (ResetIconButton("##ResetFrameColor")) {
            color = {1.0f, 1.0f, 1.0f, 1.0f};
            changed = true;
        }
        return changed;
    }

    // One frame's fields, as rows of the open property table: the texture,
    // how long it shows (`animated`), then placement and color.
    static void FrameRows(TextureFrame &frame, const char *placementPrefix, const char *tooltipKey, const bool animated,
                          const bool draggable, const std::function<void()> &textureButtons = {}) {
        Property(Get("inspector.texture").c_str());
        MapEditorInternal::DrawTextureThumbnailField(frame.texture, MapEditorInternal::textureFieldSize, Get(tooltipKey).c_str(), textureButtons);

        if (animated) {
            Property(Get("texture.frame.duration").c_str());
            DurationField("##Duration", frame.duration, draggable);
            Tooltip(Get("editor.tooltip.texture.frame.duration").c_str());
        }

        TextureTransformRows(placementPrefix, frame.textureOffset, frame.textureScale,
                             frame.flipTextureX, frame.flipTextureY, draggable);

        Property(Get("texture.offset_per_second").c_str());
        InputOrDrag2("##OffsetPerSecond", &frame.offsetPerSecond.x, draggable, 0.1f);
        Tooltip(Get("editor.tooltip.texture.offset_per_second").c_str());

        FrameColorRow(std::strcmp(placementPrefix, "wall") == 0, frame.color);
    }

    // A surface's texture. With one frame, its fields directly; the Animation
    // mode, durations and a collapsible section per frame come with a second
    // one. `drawSettings` adds the surface's own property rows (anchor, sky,
    // slope) below. The thumbnail is the Texture Field Size user setting.
    template<typename DrawSettings>
    static void TextureBlock(const char *id, SurfaceTexture &texture, const char *tooltipKey, const bool draggable,
                             DrawSettings &&drawSettings) {
        ImGui::PushID(id);

        const char *placementPrefix = std::strcmp(id, "floor") == 0 || std::strcmp(id, "ceiling") == 0 ? "sector" : "wall";
        const bool wallPiece = std::strcmp(placementPrefix, "wall") == 0;

        std::vector<TextureFrame> &frames = texture.frames;
        const bool animated = frames.size() > 1;

        // Shifts frames and scroll along the level's shared clock, so one
        // scrolling frame has it too.
        const auto phaseOffsetRow = [&texture] {
            Property(Get("texture.phase_offset").c_str());
            ImGui::DragFloat("##PhaseOffset", &texture.phaseOffset, 0.01f, 0.0f, 0.0f, "%.2f s");
            Tooltip(Get("editor.tooltip.texture.phase_offset").c_str());
        };

        // A new frame starts as a copy of the last one, open for editing.
        bool addFrame = false;

        if (!animated) {
            if (BeginProperties("##SingleFrame")) {
                if (frames.empty()) {
                    // No frames yet: one texture field to drop onto makes the first.
                    Property(Get("inspector.texture").c_str());
                    std::string first;
                    if (MapEditorInternal::DrawTextureThumbnailField(first, MapEditorInternal::textureFieldSize, Get(tooltipKey).c_str()) && !first.empty())
                        texture.AddFrame(std::move(first));

                    // An untextured surface still has a color: setting one makes
                    // an empty frame to hold it.
                    Vector4 color = texture.ShownColor();
                    if (FrameColorRow(wallPiece, color)) texture.SetColor(color);
                }
                else {
                    TextureFrame &frame = frames.front();

                    FrameRows(frame, placementPrefix, tooltipKey, false, draggable, [&addFrame] {
                        // On a line of its own where it doesn't fit after Clear.
                        const std::string addLabel = Get("texture.frame.add");
                        if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(addLabel.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f) ImGui::NewLine();
                        if (ImGui::SmallButton(addLabel.c_str())) addFrame = true;
                        Tooltip(Get("editor.tooltip.texture.frame.add").c_str());
                    });

                    if (frame.offsetPerSecond.x != 0.0f || frame.offsetPerSecond.y != 0.0f || texture.phaseOffset != 0.0f) phaseOffsetRow();
                }

                drawSettings();
                EndProperties();
            }
        }
        else {
            // ── Animation ────────────────────────────────────────────────
            if (BeginProperties("##Animation")) {
                const TextureAnimationModeInfo *selected = FindTextureAnimationMode(texture.animation);
                if (selected == nullptr) selected = &TEXTURE_ANIMATION_MODES[0];

                Property(Get("texture.animation").c_str());
                if (SearchCombo::Begin("##Animation", Get(selected->labelKey).c_str())) {
                    for (const TextureAnimationModeInfo &mode: TEXTURE_ANIMATION_MODES) {
                        const bool isSelected = mode.mode == texture.animation;

                        if (SearchCombo::Item(Get(mode.labelKey).c_str(), isSelected)) {
                            texture.animation = mode.mode;
                            texture.ResetTiming();
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get(mode.tooltipKey).c_str());
                    }

                    SearchCombo::End();
                }
                Tooltip(Get(selected->tooltipKey).c_str());

                phaseOffsetRow();
                EndProperties();
            }

            // ── Frames ───────────────────────────────────────────────────
            FrameAction action;

            for (size_t frameIndex = 0; frameIndex < frames.size(); ++frameIndex) {
                ImGui::PushID(static_cast<int>(frameIndex));

                if (FrameHeader(texture, frameIndex, action)) {
                    if (BeginProperties("##Frame")) {
                        FrameRows(frames[frameIndex], placementPrefix, tooltipKey, true, draggable);
                        EndProperties();
                    }

                    ImGui::Spacing();
                    ImGui::TreePop();
                }

                ImGui::PopID();
            }

            const auto at = [&frames](const size_t index) { return frames.begin() + static_cast<std::ptrdiff_t>(index); };

            switch (action.kind) {
                case FrameAction::Kind::MoveUp: std::swap(frames[action.index], frames[action.index - 1]); break;
                case FrameAction::Kind::MoveDown: std::swap(frames[action.index], frames[action.index + 1]); break;
                case FrameAction::Kind::Duplicate: frames.insert(at(action.index + 1), frames[action.index]); break;
                case FrameAction::Kind::PlacementToAll:
                    for (TextureFrame &frame: frames) frame.CopyPlacement(frames[action.index]);
                    break;
                case FrameAction::Kind::ColorToAll:
                    for (TextureFrame &frame: frames) frame.color = frames[action.index].color;
                    break;
                case FrameAction::Kind::Remove:
                    frames.erase(at(action.index));
                    texture.ResetTiming();
                    break;
                case FrameAction::Kind::None: break;
            }

            if (ImGui::Button(Get("texture.frame.add").c_str(), ImVec2(-FLT_MIN, 0.0f))) addFrame = true;
            Tooltip(Get("editor.tooltip.texture.frame.add").c_str());

            // ── The surface's own settings ───────────────────────────────
            if (BeginProperties("##SurfaceSettings")) {
                drawSettings();
                EndProperties();
            }
        }

        if (addFrame && !frames.empty()) {
            frames.push_back(frames.back());
            ImGui::PushID(static_cast<int>(frames.size() - 1));
            ImGui::GetStateStorage()->SetInt(ImGui::GetID("##frame"), 1);
            ImGui::PopID();
        }

        ImGui::PopID();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Tags — shared assignment editor for Sector / Wall / Entity inspectors
    // ─────────────────────────────────────────────────────────────────────────
    // Assignment only: tags are picked from TagRegistry and never created
    // here - creating, renaming or deleting a project tag happens in the
    // Project Settings Tags panel, not from an inspector.
    // Draws every currently-assigned tag (name looked up from its ID) with a
    // compact red per-row Delete (removes only this object's assignment, not
    // the tag itself) plus a dropdown at the bottom listing the project tags
    // this object doesn't have yet.
    // A removable tag chip ("Player  x"), wrapping onto the next line when the
    // row is full. `rowRight` is the screen x where the row ends.
    static bool TagChip(const std::string &name, const bool first, const float rowRight, const char *tooltipKey) {
        const std::string chip = name + "  x";

        if (!first) {
            const float chipWidth = ImGui::CalcTextSize(chip.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
            if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + chipWidth <= rowRight) ImGui::SameLine();
        }

        const bool pressed = ImGui::SmallButton(chip.c_str());
        Tooltip(Get(tooltipKey).c_str());
        return pressed;
    }

    // A checkbox for one bit of an object's flags (Entity, Wall, SectorFloor:
    // SetFlag/HasFlag), as a row by default. Returns true when it was clicked,
    // like ImGui::Checkbox.
    template <typename Owner, typename Flag>
    static bool FlagCheckbox(const char *label, Owner &owner, const Flag flag, const bool inValueColumn = true) {
        bool value = owner.HasFlag(flag);
        if (!(inValueColumn ? CheckboxRow(label, &value) : ImGui::Checkbox(label, &value))) return false;
        owner.SetFlag(flag, value);
        return true;
    }

    // The Object State row under the tags in an Information section: a whole
    // number (int32) that Set Variable's Object State / Instigator State
    // and conditions read and change.
    // Save Permanently, under it, keeps what play changes it to.
    static void DrawObjectStateField(ObjectState &state, bool &saveState) {
        constexpr ImS32 step = 1;
        ImGui::InputScalar(LabelRow(Get("object_state.label")).c_str(), ImGuiDataType_S32, &state, &step, nullptr, "%d");
        Tooltip(Get("editor.tooltip.object_state").c_str());

        CheckboxRow(Get("object_state.save_permanently").c_str(), &saveState);
        Tooltip(Get("editor.tooltip.object_state.save_permanently").c_str());
    }

    // The same row for an object whose Save Permanently is a bit in its flags.
    template <typename Owner, typename Flag>
    static void DrawObjectStateField(Owner &owner, const Flag saveStateFlag) {
        bool saveState = owner.HasFlag(saveStateFlag);
        DrawObjectStateField(owner.state, saveState);
        owner.SetFlag(saveStateFlag, saveState);
    }

    // The Shader Mask row under Object State: 0-255 written for each of the
    // object's pixels into the mask post shaders read (SurfaceMask), and Draw
    // Only To Mask under it. `active` false (UI not drawn under the
    // post shaders) shows it greyed, as it does nothing there.
    template <typename Owner, typename Flag>
    static void DrawShaderMaskField(Owner &owner, const Flag maskOnlyFlag, const bool active = true) {
        ImGui::BeginDisabled(!active);

        int mask = owner.shaderMask;
        if (ImGui::InputInt(LabelRow(Get("shader_mask.label")).c_str(), &mask, 1, 10)) owner.shaderMask = static_cast<uint8_t>(std::clamp(mask, 0, 255));
        Tooltip(Get(active ? "editor.tooltip.shader_mask" : "editor.tooltip.shader_mask.inactive").c_str());

        FlagCheckbox(Get("shader_mask.mask_only").c_str(), owner, maskOnlyFlag);
        Tooltip(Get("editor.tooltip.shader_mask.mask_only").c_str());

        ImGui::EndDisabled();
    }

    static void DrawTagsEditor(std::vector<uint16_t> &tagIds) {
        int tagIndexToRemove = -1;
        const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

        for (size_t tagIndex = 0; tagIndex < tagIds.size(); ++tagIndex) {
            ImGui::PushID(static_cast<int>(tagIndex));

            const auto name = TagRegistry::GetName(tagIds[tagIndex]);
            if (TagChip(name ? *name : Get("tags.missing"), tagIndex == 0, rowRight, "editor.tooltip.tag_delete"))
                tagIndexToRemove = static_cast<int>(tagIndex);

            ImGui::PopID();
        }

        if (tagIndexToRemove >= 0) tagIds.erase(tagIds.begin() + tagIndexToRemove);

        // Normal project tags not assigned yet, in ID (creation) order like
        // the Project Settings list. Event tags only link events.
        std::vector<std::pair<std::string, TagId> > availableTags;
        for (const auto &[name, id]: TagRegistry::GetAllOfKind(TagRegistry::TagKind::NORMAL))
            if (std::ranges::find(tagIds, id) == tagIds.end()) availableTags.emplace_back(name, id);

        // Always-available dropdown for assigning another tag.
        FieldWidth(-FLT_MIN);
        ImGui::BeginDisabled(availableTags.empty());

        const std::string preview = Get(availableTags.empty() ? "tags.none_available" : "tags.add_placeholder");
        if (SearchCombo::Begin("##NewTag", preview.c_str())) {
            for (const auto &[name, id]: availableTags) {
                if (SearchCombo::Item(name.c_str())) tagIds.push_back(id);
            }

            SearchCombo::End();
        }

        ImGui::EndDisabled();
    }

    // Wall and linedef collision filter: Ignore / Only these tags, then the
    // tags. Its own section, collapsed by default like Tags.
    static void DrawCollisionFilter(CollisionFilter &filter) {
        BeginSection(Get("collision_filter.title").c_str());
        ImGui::PushID("CollisionFilter");

        const char *modeKeys[] = {"collision_filter.mode.ignore", "collision_filter.mode.only"};
        int mode = filter.mode == CollisionFilterMode::ONLY_TAGS ? 1 : 0;

        FieldWidth(-FLT_MIN);
        if (SearchCombo::Begin("##Mode", Get(modeKeys[mode]).c_str())) {
            for (int option = 0; option < 2; ++option) {
                if (SearchCombo::Item(Get(modeKeys[option]).c_str(), option == mode))
                    filter.mode = option == 1 ? CollisionFilterMode::ONLY_TAGS : CollisionFilterMode::IGNORE_TAGS;
                Tooltip(Get(option == 1 ? "editor.tooltip.collision_filter.only" : "editor.tooltip.collision_filter.ignore").c_str());
            }
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.collision_filter.mode").c_str());

        DrawTagsEditor(filter.tags);

        ImGui::TextDisabled("%s", Get(filter.BlocksEverything() ? "collision_filter.summary.everything"
                                      : filter.BlocksNothing() ? "collision_filter.summary.nothing"
                                      : filter.mode == CollisionFilterMode::ONLY_TAGS ? "collision_filter.summary.only"
                                      : "collision_filter.summary.ignore").c_str());

        ImGui::PopID();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Events / Dispatches — shared by the Sector / Wall / Entity inspectors
    // ─────────────────────────────────────────────────────────────────────────
    // An event reaches every dispatch with the same tag. Those link tags are
    // the project's event tags; the payloads' tag filters test normal tags.

    // The last entry of an event menu tag dropdown: opens the New Tag popup.
    // Call inside the combo; true when clicked.
    static bool NewTagEntry(const bool afterTags) {
        if (afterTags) SearchCombo::Separator();
        return SearchCombo::FixedItem(Get("tags.new_entry").c_str());
    }

    static std::string newTagName;

    // Opens the New Tag popup; call after EndCombo, at the same ID level as
    // DrawNewTagPopup.
    static void OpenNewTagPopup() {
        newTagName.clear();
        ImGui::OpenPopup("##NewTagPopup");
    }

    // Asks for a name and creates a project tag of `kind` with it, saving the
    // project settings like the Project Settings list does. Returns the new
    // tag once created.
    static std::optional<TagId> DrawNewTagPopup(const TagRegistry::TagKind kind) {
        std::optional<TagId> created;
        if (!ImGui::BeginPopup("##NewTagPopup")) return created;

        ImGui::TextUnformatted(Get(kind == TagRegistry::TagKind::EVENT ? "tags.new_event_tag_title" : "tags.new_tag_title").c_str());

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(220.0f);
        const bool entered = ImGui::InputText("##Name", &newTagName, ImGuiInputTextFlags_EnterReturnsTrue);

        const bool empty = newTagName.empty();
        const bool taken = !empty && TagRegistry::Exists(newTagName);
        if (taken) ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", Get("tags.notification.duplicate_name").c_str());

        ImGui::BeginDisabled(empty || taken);
        const bool create = ImGui::Button(Get("tags.create").c_str()) || (entered && !empty && !taken);
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();

        if (create && !empty && !taken) {
            created = TagRegistry::Create(newTagName, kind);
            if (created && !MapEditorInternal::SaveProjectSettings())
                ShowNotification(Get("tags.notification.save_failed").c_str(), /*isError=*/true);
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
        return created;
    }

    // A dropdown of the project tags of one kind, ending with "New tag...".
    // A tag that no longer exists shows as deleted (or as "no tags" while
    // there are none). With `useTag`, it starts with "(no tag)", which turns
    // it off; picking a tag turns it back on.
    static bool DrawTagCombo(const char *label, TagId &tag, const TagRegistry::TagKind kind, bool *useTag = nullptr) {
        const std::vector<std::pair<std::string, TagId> > tags = TagRegistry::GetAllOfKind(kind);

        const auto name = TagRegistry::GetName(tag);
        const char *noTagsKey = kind == TagRegistry::TagKind::EVENT ? "events.no_event_tags" : "events.no_tags";
        const std::string preview = useTag && !*useTag ? Get("events.no_link_tag")
                                    : name ? *name : Get(tags.empty() ? noTagsKey : "tags.missing");

        ImGui::PushID(label);

        bool changed = false;
        bool openNewTag = false;
        if (SearchCombo::Begin(label, preview.c_str())) {
            if (useTag && SearchCombo::Item(Get("events.no_link_tag").c_str(), !*useTag)) {
                *useTag = false;
                changed = true;
            }

            for (const auto &[tagName, id]: tags) {
                const bool selected = id == tag && (!useTag || *useTag);
                if (SearchCombo::Item(tagName.c_str(), selected)) {
                    tag = id;
                    if (useTag) *useTag = true;
                    changed = true;
                }
            }

            openNewTag = NewTagEntry(!tags.empty());
            SearchCombo::End();
        }

        if (openNewTag) OpenNewTagPopup();
        if (const std::optional<TagId> created = DrawNewTagPopup(kind)) {
            tag = *created;
            if (useTag) *useTag = true;
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    // For the item just drawn in a dropdown (an option, or an event or
    // dispatch type): the tooltip written as "editor.tooltip.<its key>" in
    // the language file. Nothing when there is none.
    static void OptionTooltip(const std::string &key) {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) return;
        if (const std::string *text = Localisation::Find("editor.tooltip." + key)) ImGui::SetTooltip("%s", text->c_str());
    }

    // A dropdown over {value, translation key} options.
    template<typename Enum, size_t N>
    static bool DrawEnumCombo(const char *label, Enum &value, const std::pair<Enum, const char *> (&options)[N]) {
        const char *previewKey = options[0].second;
        for (const auto &[optionValue, key]: options)
            if (optionValue == value) previewKey = key;

        bool changed = false;
        if (SearchCombo::Begin(label, Get(previewKey).c_str())) {
            for (const auto &[optionValue, key]: options) {
                const bool selected = optionValue == value;
                if (SearchCombo::Item(Get(key).c_str(), selected)) {
                    value = optionValue;
                    changed = true;
                }
                OptionTooltip(key);
            }
            SearchCombo::End();
        }

        return changed;
    }

    constexpr std::pair<TagType, const char *> kTagTypeOptions[] = {
        {TagType::INCLUDE, "event.payload.tag_type.include"},
        {TagType::EXCLUDE, "event.payload.tag_type.exclude"},
        {TagType::ALL, "event.payload.tag_type.all"}
    };

    constexpr std::pair<PayloadLineEntityCross::EntityCrossDirection, const char *> kCrossDirectionOptions[] = {
        {PayloadLineEntityCross::EITHER, "events.direction.either"},
        {PayloadLineEntityCross::FORWARD, "events.direction.forward"},
        {PayloadLineEntityCross::BACKWARD, "events.direction.backward"}
    };

    constexpr std::pair<SectorCollision, const char *> kSectorCollisionOptions[] = {
        {SECTOR_FORCE_MOVE, "events.collision.force_move"},
        {SECTOR_STOP, "events.collision.stop"},
        {SECTOR_RETRACT, "events.collision.retract"},
        {SECTOR_DONT_MOVE, "events.collision.dont_move"}
    };

    constexpr std::pair<Condition::ConditionType, const char *> kConditionTypeOptions[] = {
        {Condition::NONE, "event.condition.none"},
        {Condition::EQUAL, "event.condition.equal"},
        {Condition::LESS_THAN, "event.condition.less_than"},
        {Condition::GREATER_THAN, "event.condition.greater_than"},
        {Condition::LESS_THAN_OR_EQUAL, "event.condition.less_than_or_equal"},
        {Condition::GREATER_THAN_OR_EQUAL, "event.condition.greater_than_or_equal"}
    };

    constexpr std::pair<PayloadDispatchChangeVariable::Operation, const char *> kVariableOperationOptions[] = {
        {PayloadDispatchChangeVariable::SET, "events.operation.set"},
        {PayloadDispatchChangeVariable::ADD, "events.operation.add"},
        {PayloadDispatchChangeVariable::SUBTRACT, "events.operation.subtract"},
        {PayloadDispatchChangeVariable::MULTIPLY, "events.operation.multiply"},
        {PayloadDispatchChangeVariable::DIVIDE, "events.operation.divide"}
    };

    constexpr std::pair<LineSide, const char *> kLineSideOptions[] = {
        {LineSide::EITHER, "events.side.either"},
        {LineSide::FRONT, "events.side.front"},
        {LineSide::BACK, "events.side.back"}
    };

    // Click, then press a key; Escape or a second click cancels, right click
    // clears it (no key). `id` keeps the button's ImGui ID unique.
    static void DrawKeyBindButton(const char* id, SDL_Scancode* key, const float width = 160.0f) {
        const bool listening = MapEditorInternal::keyBindBeingListened == key;

        if (listening) {
            MapEditorInternal::componentKeyBindDrawnFrame = ImGui::GetFrameCount();
            const SDL_Scancode pressed = InputManager::GetAnyKeyDown();

            if (pressed == SDL_SCANCODE_ESCAPE) MapEditorInternal::keyBindBeingListened = nullptr;
            else if (pressed != SDL_SCANCODE_UNKNOWN) {
                *key = pressed;
                MapEditorInternal::keyBindBeingListened = nullptr;
            }
        }

        const std::string keyLabel = (listening
            ? Get("editor.user_settings.key_listening")
            : *key == SDL_SCANCODE_UNKNOWN
                ? Get("editor.user_settings.key_none")
                : InputManager::ScancodeToString(*key)) + "##" + id;

        if (ImGui::Button(keyLabel.c_str(), ImVec2(width, 0.0f))) {
            MapEditorInternal::keyBindBeingListened = listening ? nullptr : key;
            MapEditorInternal::componentKeyBindDrawnFrame = ImGui::GetFrameCount();
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            *key = SDL_SCANCODE_UNKNOWN;
            if (listening) MapEditorInternal::keyBindBeingListened = nullptr;
        }
    }

    void KeyBindButton(const char* id, SDL_Scancode* key, const float width) {
        DrawKeyBindButton(id, key, width);
    }

    constexpr std::pair<MapEditorInternal::MakeLiftSettings::Motion, const char *> kMakeLiftMotionOptions[] = {
        {MapEditorInternal::MakeLiftSettings::DOWN_WAIT_UP, "sector.make_lift.motion.down_wait_up"},
        {MapEditorInternal::MakeLiftSettings::UP_WAIT_DOWN, "sector.make_lift.motion.up_wait_down"},
        {MapEditorInternal::MakeLiftSettings::BACK_AND_FORTH, "sector.make_lift.motion.back_and_forth"},
        {MapEditorInternal::MakeLiftSettings::DOWN_STAY, "sector.make_lift.motion.down_stay"},
        {MapEditorInternal::MakeLiftSettings::UP_STAY, "sector.make_lift.motion.up_stay"}
    };

    constexpr std::pair<TeleportTarget, const char *> kTeleportTargetOptions[] = {
        {TeleportTarget::COORDINATES, "events.teleport.to.coordinates"},
        {TeleportTarget::ENTITY, "events.teleport.to.entity"},
        {TeleportTarget::SECTOR, "events.teleport.to.sector"}
    };

    constexpr std::pair<TeleportFacing, const char *> kTeleportFacingOptions[] = {
        {TeleportFacing::SET, "events.teleport.facing.set"},
        {TeleportFacing::KEEP, "events.teleport.facing.keep"},
        {TeleportFacing::TARGET, "events.teleport.facing.target"}
    };

    // The translation key of `value` in an option table.
    template<typename Enum, size_t N>
    static const char *EnumOptionKey(const Enum value, const std::pair<Enum, const char *> (&options)[N]) {
        for (const auto &[option, key]: options) if (option == value) return key;
        return options[0].second;
    }

    constexpr std::pair<KeyEventInput, const char *> kKeyEventInputOptions[] = {
        {KeyEventInput::KEY, "events.key_input.key"},
        {KeyEventInput::MOUSE_LEFT, "events.key_input.mouse_left"},
        {KeyEventInput::MOUSE_RIGHT, "events.key_input.mouse_right"},
        {KeyEventInput::MOUSE_MIDDLE, "events.key_input.mouse_middle"},
        {KeyEventInput::MOUSE_BACK, "events.key_input.mouse_back"},
        {KeyEventInput::MOUSE_FORWARD, "events.key_input.mouse_forward"}
    };

    constexpr std::pair<RayType, const char *> kRayTypeOptions[] = {
        {RayType::INTERACT, "events.ray_type.interact"},
        {RayType::LINE_OF_SIGHT, "events.ray_type.line_of_sight"},
        {RayType::BULLET, "events.ray_type.bullet"},
        {RayType::CUSTOM, "events.ray_type.custom"}
    };

    // The PlayerController can also cast General rays (which fire nothing).
    constexpr std::pair<RayType, const char *> kRayTypeOptionsWithGeneral[] = {
        {RayType::GENERAL, "events.ray_type.general"},
        {RayType::INTERACT, "events.ray_type.interact"},
        {RayType::LINE_OF_SIGHT, "events.ray_type.line_of_sight"},
        {RayType::BULLET, "events.ray_type.bullet"},
        {RayType::CUSTOM, "events.ray_type.custom"}
    };

    constexpr std::pair<PlayerView, const char *> kPlayerViewOptions[] = {
        {PlayerView::FIRST_PERSON, "component.player_controller.view.first"},
        {PlayerView::THIRD_PERSON, "component.player_controller.view.third"}
    };

    constexpr std::pair<PlayerBodyFacing, const char *> kPlayerBodyFacingOptions[] = {
        {PlayerBodyFacing::CAMERA, "component.player_controller.body_facing.camera"},
        {PlayerBodyFacing::MOVEMENT, "component.player_controller.body_facing.movement"}
    };

    constexpr std::pair<SectorSurfacePick, const char *> kSurfaceOptions[] = {
        {SectorSurfacePick::FLOOR, "events.surface.floor"},
        {SectorSurfacePick::CEILING, "events.surface.ceiling"},
        {SectorSurfacePick::BOTH, "events.surface.both"}
    };

    // Sector Move Finished: BOTH means either surface.
    constexpr std::pair<SectorSurfacePick, const char *> kSurfaceFilterOptions[] = {
        {SectorSurfacePick::BOTH, "events.surface.either"},
        {SectorSurfacePick::FLOOR, "events.surface.floor"},
        {SectorSurfacePick::CEILING, "events.surface.ceiling"}
    };

    constexpr std::pair<PayloadSectorMoveFinished::Reason, const char *> kMoveEndReasonOptions[] = {
        {PayloadSectorMoveFinished::ANY, "events.move_end.any"},
        {PayloadSectorMoveFinished::REACHED, "events.move_end.reached"},
        {PayloadSectorMoveFinished::STOPPED, "events.move_end.stopped"},
        {PayloadSectorMoveFinished::RETRACTED, "events.move_end.retracted"}
    };

    constexpr std::pair<ToggleMode, const char *> kToggleModeOptions[] = {
        {ToggleMode::ON, "events.toggle.on"},
        {ToggleMode::OFF, "events.toggle.off"},
        {ToggleMode::TOGGLE, "events.toggle.toggle"}
    };

    constexpr std::pair<WallPiece, const char *> kWallPieceOptions[] = {
        {WallPiece::TOP, "events.wall_piece.top"},
        {WallPiece::MIDDLE, "events.wall_piece.middle"},
        {WallPiece::BOTTOM, "events.wall_piece.bottom"}
    };

    constexpr std::pair<SectorHeightMode, const char *> kHeightModeOptions[] = {
        {SectorHeightMode::ABSOLUTE_HEIGHT, "events.height_mode.absolute"},
        {SectorHeightMode::RELATIVE_OFFSET, "events.height_mode.relative"},
        {SectorHeightMode::LOWEST_NEIGHBOR_FLOOR, "events.height_mode.lowest_neighbor_floor"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR, "events.height_mode.highest_neighbor_floor"},
        {SectorHeightMode::LOWEST_NEIGHBOR_CEILING, "events.height_mode.lowest_neighbor_ceiling"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_CEILING, "events.height_mode.highest_neighbor_ceiling"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_FLOOR, "events.height_mode.next_higher_neighbor_floor"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_FLOOR, "events.height_mode.next_lower_neighbor_floor"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_CEILING, "events.height_mode.next_higher_neighbor_ceiling"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_CEILING, "events.height_mode.next_lower_neighbor_ceiling"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::Type, const char *> kLiftTypeOptions[] = {
        {PayloadDispatchSectorLift::DOWN_WAIT_UP, "events.lift.type.down_wait_up"},
        {PayloadDispatchSectorLift::UP_WAIT_DOWN, "events.lift.type.up_wait_down"},
        {PayloadDispatchSectorLift::PERPETUAL, "events.lift.type.perpetual"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::LowMode, const char *> kLiftLowModeOptions[] = {
        {PayloadDispatchSectorLift::LOWEST_NEIGHBOR_FLOOR, "events.lift.low_mode.lowest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_LOW, "events.door.open_mode.fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::HighMode, const char *> kLiftHighModeOptions[] = {
        {PayloadDispatchSectorLift::HIGHEST_NEIGHBOR_FLOOR, "events.lift.high_mode.highest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_HIGH, "events.door.open_mode.fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Retrigger, const char *> kLiftRetriggerOptions[] = {
        {PayloadDispatchSectorDoor::RESTART, "events.lift.retrigger.restart"},
        {PayloadDispatchSectorDoor::TOGGLE, "events.door.retrigger.toggle"},
        {PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN, "events.door.retrigger.ignore"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::Type, const char *> kLightEffectTypeOptions[] = {
        {PayloadDispatchSectorLightEffect::FLICKER, "events.light_effect.type.flicker"},
        {PayloadDispatchSectorLightEffect::STROBE, "events.light_effect.type.strobe"},
        {PayloadDispatchSectorLightEffect::GLOW, "events.light_effect.type.glow"},
        {PayloadDispatchSectorLightEffect::FIRE_FLICKER, "events.light_effect.type.fire_flicker"},
        {PayloadDispatchSectorLightEffect::NONE, "events.light_effect.type.none"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::DimMode, const char *> kLightDimModeOptions[] = {
        {PayloadDispatchSectorLightEffect::COLOR, "events.light_effect.dim_mode.color"},
        {PayloadDispatchSectorLightEffect::LOWEST_NEIGHBOR, "events.light_effect.dim_mode.lowest_neighbor"}
    };

    constexpr std::pair<PayloadDispatchSectorSetLight::Mode, const char *> kSetLightModeOptions[] = {
        {PayloadDispatchSectorSetLight::COLOR, "events.set_light.mode.color"},
        {PayloadDispatchSectorSetLight::BRIGHTEST_NEIGHBOR, "events.set_light.mode.brightest_neighbor"},
        {PayloadDispatchSectorSetLight::DARKEST_NEIGHBOR, "events.set_light.mode.darkest_neighbor"}
    };

    constexpr std::pair<FieldComponent, const char *> kFieldComponentOptions[] = {
        {FieldComponent::TRANSFORM, "component.transform"},
        {FieldComponent::SPRITE, "component.sprite"},
        {FieldComponent::AUDIO_SOURCE, "component.audio_source"},
        {FieldComponent::SCRIPT, "component.script"},
        {FieldComponent::PLAYER_CONTROLLER, "component.player_controller"},
        {FieldComponent::CAMERA, "component.camera"},
        {FieldComponent::COLLIDER, "component.collider"},
        {FieldComponent::RIGIDBODY, "component.rigidbody"},
        {FieldComponent::MODEL, "component.model"},
        {FieldComponent::FLIPBOOK, "component.flipbook"},
        {FieldComponent::MODEL_ANIMATION, "component.model_animation"},
        {FieldComponent::LIGHT, "component.light"},
        {FieldComponent::UI_TRANSFORM, "component.ui_transform"},
        {FieldComponent::UI_SPRITE, "component.ui_sprite"},
        {FieldComponent::UI_TEXT, "component.ui_text"},
        {FieldComponent::UI_BUTTON, "component.ui_button"},
        {FieldComponent::UI_TOGGLE, "component.ui_toggle"},
        {FieldComponent::PATHFINDER, "component.pathfinder"},
        {FieldComponent::MONSTER_AI, "component.monster_ai"},
        {FieldComponent::PARTICLE_EMITTER, "component.particle_emitter"},
        {FieldComponent::WALL, "component.wall"}
    };

    constexpr std::pair<PayloadDispatchEntitySetField::Operation, const char *> kSetFieldNumberOperations[] = {
        {PayloadDispatchEntitySetField::SET, "events.operation.set"},
        {PayloadDispatchEntitySetField::ADD, "events.operation.add"},
        {PayloadDispatchEntitySetField::SUBTRACT, "events.operation.subtract"},
        {PayloadDispatchEntitySetField::MULTIPLY, "events.operation.multiply"},
        {PayloadDispatchEntitySetField::DIVIDE, "events.operation.divide"}
    };

    constexpr std::pair<PayloadDispatchEntitySetField::Operation, const char *> kSetFieldBoolOperations[] = {
        {PayloadDispatchEntitySetField::SET, "events.operation.set"},
        {PayloadDispatchEntitySetField::TOGGLE, "events.toggle.toggle"}
    };

    constexpr std::pair<bool, const char *> kFieldValueSourceOptions[] = {
        {false, "events.value_source.fixed"},
        {true, "events.value_source.variable"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Type, const char *> kDoorTypeOptions[] = {
        {PayloadDispatchSectorDoor::OPEN_WAIT_CLOSE, "events.door.type.open_wait_close"},
        {PayloadDispatchSectorDoor::OPEN_STAY, "events.door.type.open_stay"},
        {PayloadDispatchSectorDoor::CLOSE_WAIT_OPEN, "events.door.type.close_wait_open"},
        {PayloadDispatchSectorDoor::CLOSE_STAY, "events.door.type.close_stay"},
        {PayloadDispatchSectorDoor::OPEN_CLOSE_TOGGLE, "events.door.type.toggle"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::OpenMode, const char *> kDoorOpenModeOptions[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_CEILING, "events.door.open_mode.lowest_neighbor_ceiling"},
        {PayloadDispatchSectorDoor::FIXED_HEIGHT, "events.door.open_mode.fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::FloorOpenMode, const char *> kDoorFloorOpenModeOptions[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_FLOOR, "events.door.floor_open_mode.lowest_neighbor_floor"},
        {PayloadDispatchSectorDoor::FIXED_FLOOR_HEIGHT, "events.door.open_mode.fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Retrigger, const char *> kDoorRetriggerOptions[] = {
        {PayloadDispatchSectorDoor::RESTART, "events.door.retrigger.restart"},
        {PayloadDispatchSectorDoor::TOGGLE, "events.door.retrigger.toggle"},
        {PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN, "events.door.retrigger.ignore"}
    };

    // The same for a Close, Wait, Open door, which closes first.
    constexpr std::pair<PayloadDispatchSectorDoor::Retrigger, const char *> kDoorCloseFirstRetriggerOptions[] = {
        {PayloadDispatchSectorDoor::RESTART, "events.door.retrigger.restart_close"},
        {PayloadDispatchSectorDoor::TOGGLE, "events.door.retrigger.toggle"},
        {PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN, "events.door.retrigger.ignore"}
    };

    constexpr std::pair<ToggleableComponent, const char *> kToggleableComponentOptions[] = {
        {ToggleableComponent::COLLIDER, "component.collider"},
        {ToggleableComponent::SPRITE, "component.sprite"},
        {ToggleableComponent::SCRIPT, "component.script"},
        {ToggleableComponent::CAMERA, "component.camera"},
        {ToggleableComponent::PLAYER_CONTROLLER, "component.player_controller"},
        {ToggleableComponent::UI_SPRITE, "component.ui_sprite"},
        {ToggleableComponent::PATHFINDER, "component.pathfinder"},
        {ToggleableComponent::MONSTER_AI, "component.monster_ai"},
        {ToggleableComponent::PARTICLE_EMITTER, "component.particle_emitter"},
        {ToggleableComponent::LIGHT, "component.light"}
    };

    constexpr std::pair<PathfinderAction, const char *> kPathfinderActionOptions[] = {
        {PathfinderAction::GO_TO_COORDINATES, "events.pathfinder.action.go_to_coordinates"},
        {PathfinderAction::GO_TO_SECTOR, "events.pathfinder.action.go_to_sector"},
        {PathfinderAction::FOLLOW_ENTITY, "events.pathfinder.action.follow_entity"},
        {PathfinderAction::FOLLOW_INSTIGATOR, "events.pathfinder.action.follow_instigator"},
        {PathfinderAction::STOP, "events.pathfinder.action.stop"},
        {PathfinderAction::RESUME, "events.pathfinder.action.resume"},
        {PathfinderAction::PAUSE, "events.pathfinder.action.pause"},
        {PathfinderAction::PICK_NEW_DIRECTION, "events.pathfinder.action.pick_new_direction"}
    };

    constexpr std::pair<MonsterAIAction, const char *> kMonsterAIActionOptions[] = {
        {MonsterAIAction::WAKE_ON_PLAYER, "events.monster_ai.action.wake_on_player"},
        {MonsterAIAction::WAKE_ON_INSTIGATOR, "events.monster_ai.action.wake_on_instigator"},
        {MonsterAIAction::WAKE_ON_ENTITY, "events.monster_ai.action.wake_on_entity"},
        {MonsterAIAction::SLEEP, "events.monster_ai.action.sleep"},
        {MonsterAIAction::HURT, "events.monster_ai.action.hurt"}
    };

    constexpr std::pair<NoiseTarget, const char *> kNoiseTargetOptions[] = {
        {NoiseTarget::PLAYER, "events.noise.target.player"},
        {NoiseTarget::INSTIGATOR, "events.noise.target.instigator"},
        {NoiseTarget::SELF, "events.noise.target.self"}
    };

    constexpr std::pair<bool, const char *> kFlowTagWhoOptions[] = {
        {false, "events.flow.has_tag.who.self"},
        {true, "events.flow.has_tag.who.instigator"}
    };

    constexpr std::pair<bool, const char *> kFlowTagHasOptions[] = {
        {true, "events.flow.has_tag.has.yes"},
        {false, "events.flow.has_tag.has.no"}
    };

    constexpr std::pair<bool, const char *> kTagOperationOptions[] = {
        {false, "events.tag_operation.add"},
        {true, "events.tag_operation.remove"}
    };

    constexpr std::pair<bool, const char *> kVelocityModeOptions[] = {
        {false, "events.velocity_mode.add"},
        {true, "events.velocity_mode.set"}
    };

    constexpr std::pair<bool, const char *> kMoveTimingOptions[] = {
        {false, "events.move_timing.speed"},
        {true, "events.move_timing.duration"}
    };

    constexpr std::pair<bool, const char *> kSurfaceSingleOptions[] = {
        {false, "events.surface.floor"},
        {true, "events.surface.ceiling"}
    };

    // What a variable reference shows: its name (global ones marked), or
    // none / missing.
    static std::string EventVariableLabel(const Level &level, const EventVariableID id) {
        if (id == 0) return Get("events.variable.none");
        if (id == OBJECT_STATE_VARIABLE) return Get("events.variable.object_state");
        if (id == INSTIGATOR_STATE_VARIABLE) return Get("events.variable.instigator_state");

        const auto name = level.GetEventVariableName(id);
        if (!name) return Get("events.variable.missing");

        return IsGlobalEventVariable(id) ? *name + "  (" + Get("events.variable.global") + ")" : *name;
    }

    // A dropdown of the current level's variables, then the project's global
    // ones, each in ID order.
    // `allowNone` starts the list with "(none)", which sets 0. `allowStates`
    // puts Object State and Instigator State at the top (Set Variable and
    // conditions only: they aren't variables a UI Text or Change Component Field can use).
    static bool DrawEventVariableCombo(const char *label, EventVariableID &id, const float width, const bool allowNone = false,
                                       const bool allowStates = false) {
        const Level &level = LevelManager::CurrentLevel();
        bool changed = false;

        FieldWidth(width);
        if (!SearchCombo::Begin(label, EventVariableLabel(level, id).c_str())) return false;

        if (allowNone && SearchCombo::Item(Get("events.variable.none").c_str(), id == 0)) {
            id = 0;
            changed = true;
        }

        if (allowStates) {
            SearchCombo::SeparatorText(Get("events.variable.state_header").c_str());
            for (const auto &[stateID, key, tooltipKey]: {
                     std::tuple{OBJECT_STATE_VARIABLE, "events.variable.object_state", "editor.tooltip.events.variable.object_state"},
                     std::tuple{INSTIGATOR_STATE_VARIABLE, "events.variable.instigator_state", "editor.tooltip.events.variable.instigator_state"}
                 }) {
                const bool selected = stateID == id;
                if (SearchCombo::Item(Get(key).c_str(), selected)) {
                    id = stateID;
                    changed = true;
                }
                Tooltip(Get(tooltipKey).c_str());
            }
        }

        std::vector<std::pair<EventVariableID, std::string> > levelVariables(
            level.worldSettings.eventVariableNames.begin(), level.worldSettings.eventVariableNames.end());
        std::ranges::sort(levelVariables, {}, [](const auto &entry) { return entry.first; });

        std::vector<std::pair<EventVariableID, std::string> > globalVariables;
        for (const auto &[globalID, definition]: GlobalEventVariables::GetAll())
            globalVariables.emplace_back(globalID, definition.name);
        std::ranges::sort(globalVariables, {}, [](const auto &entry) { return entry.first; });

        const auto drawGroup = [&](const char *headerKey, const auto &variables) {
            if (variables.empty()) return;

            SearchCombo::SeparatorText(Get(headerKey).c_str());
            for (const auto &[variableID, name]: variables) {
                ImGui::PushID(static_cast<int>(variableID));
                const bool selected = variableID == id;
                if (SearchCombo::Item(name.c_str(), selected)) {
                    id = variableID;
                    changed = true;
                }
                ImGui::PopID();
            }
        };

        drawGroup("events.variable.level_header", levelVariables);
        drawGroup("events.variable.global_header", globalVariables);

        if (levelVariables.empty() && globalVariables.empty() && !allowStates)
            ImGui::TextDisabled("%s", Get("events.variable.none_available").c_str());

        SearchCombo::End();
        return changed;
    }

    // Property rows: the comparison, then (unless None) the variable on the
    // left and what it is compared to - a number, or another variable.
    static void DrawConditionFields(Condition &condition) {
        Property(Get("events.condition").c_str());
        DrawEnumCombo("##ConditionType", condition.type, kConditionTypeOptions);
        Tooltip(Get("editor.tooltip.events.condition").c_str());

        if (condition.type == Condition::NONE) return;

        ImGui::PushID("Condition");

        // The left side is always a variable.
        if (!std::holds_alternative<EventVariableID>(condition.left)) condition.left = EventVariableID{0};

        Property(Get("events.condition.left").c_str());
        DrawEventVariableCombo("##Left", std::get<EventVariableID>(condition.left), -FLT_MIN, false, true);

        const bool rightIsNumber = std::holds_alternative<float>(condition.right);
        const std::string toggleLabel = Get(rightIsNumber ? "events.condition.to_variable" : "events.condition.to_number");

        Property(Get("events.condition.right").c_str());
        const float rightWidth = WidthBeforeButtons({toggleLabel.c_str()});

        if (rightIsNumber) {
            FieldWidth(rightWidth);
            ImGui::DragFloat("##Right", &std::get<float>(condition.right), 0.01f, 0.0f, 0.0f, "%.2f");
        }
        else DrawEventVariableCombo("##Right", std::get<EventVariableID>(condition.right), rightWidth, false, true);

        ImGui::SameLine();
        if (ImGui::Button(toggleLabel.c_str())) {
            if (rightIsNumber) condition.right = EventVariableID{0};
            else condition.right = 0.0f;
        }
        Tooltip(Get(rightIsNumber ? "editor.tooltip.events.condition_to_variable"
                                  : "editor.tooltip.events.condition_to_number").c_str());

        ImGui::PopID();
    }

    // Calls f(std::type_identity<Payload>{}) for every alternative of the variant.
    template<typename Variant, typename F>
    static void ForEachPayloadType(F &&f) {
        [&]<size_t... I>(std::index_sequence<I...>) {
            (f(std::type_identity<std::variant_alternative_t<I, Variant> >{}), ...);
        }(std::make_index_sequence<std::variant_size_v<Variant> >{});
    }

    template<typename Payload>
    static const TagFilter *FilterOf(const Payload &payload) {
        if constexpr (requires { payload.filter; }) return &payload.filter;
        else return nullptr;
    }

    // Kept out of DrawPayloadTypeCombo's per-type lambda: a std::visit in there
    // instantiates a whole visit table for every payload type, and that many
    // functions made GCC 16.1's LTO write one of them twice ("two or more
    // sections for ...__visit_invoke...") and fail the Release link.
    template<typename Variant>
    static const TagFilter *FilterOfVariant(const Variant &payload) {
        return std::visit([](const auto &p) { return FilterOf(p); }, payload);
    }

    // Whether the owner can have a `Payload`: the owner kind fits, the UI
    // Button events only go on an entity with a UI Button or UI Toggle, Toggle
    // events on one with a UI Toggle, and the Pathfinder
    // event and dispatch only on one with a Pathfinder.
    template<typename Payload>
    static bool PayloadAllowedOn(const EventOwnerKind kind, const ID ownerID) {
        if ((Payload::owners & OwnerBit(kind)) == 0) return false;

        if constexpr (NeedsUIButton<Payload>)
            return kind == EventOwnerKind::ENTITY && (LevelManager::CurrentLevel().ui_buttons.Has(ownerID) ||
                                                      LevelManager::CurrentLevel().ui_toggles.Has(ownerID));

        if constexpr (NeedsUIToggle<Payload>)
            return kind == EventOwnerKind::ENTITY && LevelManager::CurrentLevel().ui_toggles.Has(ownerID);

        if constexpr (NeedsPathfinder<Payload>)
            return kind == EventOwnerKind::ENTITY && LevelManager::CurrentLevel().pathfinders.Has(ownerID);

        if constexpr (NeedsMonsterAI<Payload>)
            return kind == EventOwnerKind::ENTITY && LevelManager::CurrentLevel().monsterAIs.Has(ownerID);

        if constexpr (NeedsModelAnimation<Payload>)
            return kind == EventOwnerKind::ENTITY && LevelManager::CurrentLevel().modelAnimations.Has(ownerID);
        if constexpr (NeedsFlipbook<Payload>)
            return kind == EventOwnerKind::ENTITY && LevelManager::CurrentLevel().flipbooks.Has(ownerID);

        return true;
    }

    // A new event or dispatch: Project Settings > Default Assets, where it has them.
    template<typename Payload>
    static void ApplyDefaultAssets(Payload &payload) {
        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor> || std::is_same_v<Payload, PayloadDispatchSectorLift> ||
                      std::is_base_of_v<TeleportSettings, Payload>)
            DefaultAssets::ApplyTo(payload);
    }

    // The types an object of `kind` can have. Picking another type resets the
    // fields, except a tag filter both types have.
    template<typename Variant>
    static void DrawPayloadTypeCombo(Variant &payload, const EventOwnerKind kind, const ID ownerID) {
        if (!SearchCombo::Begin("##Type", Get(GetTranslationKey(payload)).c_str())) return;

        ForEachPayloadType<Variant>([&]<typename Payload>(std::type_identity<Payload>) {
            if (!PayloadAllowedOn<Payload>(kind, ownerID)) return;

            const bool selected = std::holds_alternative<Payload>(payload);
            const bool picked = SearchCombo::Item(Get(Payload::translationKey).c_str(), selected);
            OptionTooltip(Payload::translationKey);
            if (picked && !selected) {
                const TagFilter *oldFilter = FilterOfVariant(payload);
                const std::optional<TagFilter> keptFilter = oldFilter ? std::optional(*oldFilter) : std::nullopt;

                Payload replacement{};
                if constexpr (requires { replacement.filter; })
                    if (keptFilter) replacement.filter = *keptFilter;
                ApplyDefaultAssets(replacement);

                payload = std::move(replacement);
            }
        });

        SearchCombo::End();
    }

    // "Add event..." / "Add dispatch..." listing the types valid for `kind`.
    template<typename Entry>
    static void DrawAddEntryCombo(const char *placeholderKey, std::vector<Entry> &entries, const EventOwnerKind kind,
                                  const ID ownerID) {
        FieldWidth(ImGui::GetContentRegionAvail().x);
        if (!SearchCombo::Begin("##Add", Get(placeholderKey).c_str())) return;

        using Variant = decltype(Entry::payload);
        ForEachPayloadType<Variant>([&]<typename Payload>(std::type_identity<Payload>) {
            if (!PayloadAllowedOn<Payload>(kind, ownerID)) return;
            const bool picked = SearchCombo::Item(Get(Payload::translationKey).c_str());
            OptionTooltip(Payload::translationKey);
            if (!picked) return;

            Entry entry;
            Payload payload{};
            ApplyDefaultAssets(payload);
            entry.payload = std::move(payload);

            // The first event tag, so a new entry starts on a real link.
            const auto eventTags = TagRegistry::GetAllOfKind(TagRegistry::TagKind::EVENT);
            if (!eventTags.empty()) entry.tagId = eventTags.front().second;

            // A new dispatch listens on nothing until a tag is picked.
            // It starts named after its type, so direct calls can pick it right away.
            if constexpr (std::is_same_v<Entry, Dispatch>) {
                entry.useTag = false;
                entry.name = Get(Payload::translationKey);
            }

            entries.push_back(std::move(entry));
        });

        SearchCombo::End();
    }

    // Something in an event or dispatch that won't work as it is.
    static constexpr ImVec4 ENTRY_PROBLEM_COLOR{1.0f, 0.78f, 0.25f, 1.0f};

    // Property rows: the filter type, then the filter's tags as removable
    // chips with a dropdown of the project tags it doesn't have yet.
    static void DrawTagFilterFields(TagFilter &filter) {
        Property(Get("event.payload.tag_type").c_str());
        DrawEnumCombo("##TagType", filter.tagType, kTagTypeOptions);
        Tooltip(Get("editor.tooltip.events.filter").c_str());

        Property(Get("events.filter_tags").c_str());
        ImGui::BeginDisabled(filter.tagType == TagType::ALL);
        ImGui::PushID("FilterTags");

        int tagToRemove = -1;
        const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

        for (size_t i = 0; i < filter.tags.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));

            const auto name = TagRegistry::GetName(filter.tags[i]);
            if (TagChip(name ? *name : Get("tags.missing"), i == 0, rowRight, "editor.tooltip.events.filter_tag_remove"))
                tagToRemove = static_cast<int>(i);

            ImGui::PopID();
        }

        if (tagToRemove >= 0) filter.tags.erase(filter.tags.begin() + tagToRemove);

        std::vector<std::pair<std::string, TagId> > availableTags;
        for (const auto &[name, id]: TagRegistry::GetAllOfKind(TagRegistry::TagKind::NORMAL))
            if (std::ranges::find(filter.tags, id) == filter.tags.end()) availableTags.emplace_back(name, id);

        FieldWidth(-FLT_MIN);
        bool openNewTag = false;
        if (SearchCombo::Begin("##AddFilterTag", Get("events.filter_tag_add").c_str())) {
            for (const auto &[name, id]: availableTags)
                if (SearchCombo::Item(name.c_str())) filter.tags.push_back(id);

            openNewTag = NewTagEntry(!availableTags.empty());
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.events.filter_tags").c_str());

        if (openNewTag) OpenNewTagPopup();
        if (const std::optional<TagId> created = DrawNewTagPopup(TagRegistry::TagKind::NORMAL))
            filter.tags.push_back(*created);

        ImGui::PopID();
        ImGui::EndDisabled();
    }

    // Which rows of a list (event cards, an event's calls, a dispatch's next
    // steps) are open, by position. Kept here instead of by ImGui so a row
    // can start open or closed and removing one doesn't open its neighbour.
    // Make it where the list is drawn: the states belong to that ID scope.
    class RowFolds {
    public:
        RowFolds() : storage(ImGui::GetStateStorage()), seed(ImGui::GetID("##row_folds")) {}

        // `defaultOpen` only counts the first time the row is seen.
        [[nodiscard]] bool IsOpen(const size_t index, const bool defaultOpen) const {
            return *storage->GetBoolRef(IDOf(index), defaultOpen);
        }
        void Set(const size_t index, const bool open) const { storage->SetBool(IDOf(index), open); }

        // Moves the states after a removed row up; `count` is the size before.
        void Removed(const size_t index, const size_t count) const {
            for (size_t i = index; i + 1 < count; ++i) Set(i, IsOpen(i + 1, false));
            Set(count - 1, false);
        }

    private:
        ImGuiStorage *storage;
        ImGuiID seed;

        [[nodiscard]] ImGuiID IDOf(const size_t index) const { return ImHashData(&index, sizeof(index), seed); }
    };

    // The caption of one part of an entry's card ("When", "Run", "Then").
    static void EntryGroup(const char *labelKey, const char *tooltipKey = nullptr) {
        ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextPadding, ImVec2(0.0f, 3.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleColor(ImGuiCol_Separator, ImGui::GetStyleColorVec4(ImGuiCol_Border));
        ImGui::SeparatorText(Get(labelKey).c_str());
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
        if (tooltipKey) Tooltip(Get(tooltipKey).c_str());
    }

    // One row of a card's list as a line of text that opens to its fields,
    // with an x at its right end. `detail` joins the text in the tooltip;
    // a `problem` colours the row. True = open: draw the fields, then TreePop.
    static bool EntryRow(const std::string &title, const std::string &detail, const bool problem, const RowFolds &folds,
                         const size_t index, const char *removeTooltipKey, bool &remove) {
        ImGui::SetNextItemOpen(folds.IsOpen(index, false), ImGuiCond_Always);
        const bool open = MiniHeader("##row");
        folds.Set(index, open);

        const ImVec2 rowMin = ImGui::GetItemRectMin();
        const ImVec2 rowMax = ImGui::GetItemRectMax();
        const ImVec2 afterRow = ImGui::GetCursorScreenPos();
        const float height = rowMax.y - rowMin.y;
        Tooltip((detail.empty() ? title : title + "\n" + detail).c_str());

        const float textY = rowMin.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
        const float right = rowMax.x - height;
        if (problem) ImGui::PushStyleColor(ImGuiCol_Text, ENTRY_PROBLEM_COLOR);
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(rowMin.x + ImGui::GetTreeNodeToLabelSpacing(), textY),
                                  ImVec2(right, rowMax.y), right, title.c_str(), nullptr, nullptr);
        if (problem) ImGui::PopStyleColor();

        // Quiet until it is pointed at: a list of red buttons drowns the text.
        ImGui::SetCursorScreenPos(ImVec2(right, rowMin.y));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.20f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.08f, 0.08f, 1.0f));
        if (ImGui::Button("x##remove", ImVec2(height, height))) remove = true;
        ImGui::PopStyleColor(3);
        Tooltip(Get(removeTooltipKey).c_str());

        // The Dummy brings its own item spacing.
        ImGui::SetCursorScreenPos(ImVec2(afterRow.x, afterRow.y - ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return open;
    }

    // Rarely changed settings as one closed row, "Limits    once, 50% chance":
    // what is set reads in the row, so nothing hides. `summary` empty = all at
    // their defaults, shown as `defaultKey`. True = open, as EntryRow.
    static bool EntrySummaryRow(const char *labelKey, const std::string &summary, const char *defaultKey, const char *tooltipKey) {
        const float valueX = ImGui::GetCursorScreenPos().x + ValueColumnOffset();

        const bool open = MiniHeader(Get(labelKey).c_str());
        const ImVec2 rowMin = ImGui::GetItemRectMin();
        const ImVec2 rowMax = ImGui::GetItemRectMax();
        const std::string text = summary.empty() ? Get(defaultKey) : summary;
        Tooltip((summary.empty() ? Get(tooltipKey) : summary + "\n\n" + Get(tooltipKey)).c_str());

        if (!open) {
            const float textY = rowMin.y + (rowMax.y - rowMin.y - ImGui::GetTextLineHeight()) * 0.5f;
            const float textX = valueX + ImGui::GetStyle().FramePadding.x;
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(summary.empty() ? ImGuiCol_TextDisabled : ImGuiCol_Text));
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(textX, textY), rowMax, rowMax.x,
                                      text.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
        }
        return open;
    }

    // Between two property tables that read as one: takes back the item
    // spacing. Only when another table follows.
    static void JoinNextProperties() {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
    }

    // "a, b, c": adds one part to a summary.
    static void AddSummaryPart(std::string &summary, const std::string &part) {
        if (!summary.empty()) summary += ", ";
        summary += part;
    }

    // Starts an entry's card: a framed child that grows to fit its contents.
    static bool BeginEntryCard(const char *id) {
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));

        const bool visible = ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
                                               ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);

        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // The card is drawn in the frame colour, which would hide the
        // checkboxes, text fields and dropdowns on it, so inside it they take
        // the panel's background instead.
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
        return visible;
    }

    static void EndEntryCard() {
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
    }

    // The card's collapsible header with a small Delete at its right end,
    // usable while collapsed too. Returns whether the card is open.
    // A `problem` inside is marked with a "!" before Delete.
    static bool EntryCardHeader(const std::string &header, bool &deleteClicked, const bool problem = false) {
        const ImGuiStyle &style = ImGui::GetStyle();
        const std::string deleteLabel = Get("common.delete");
        const float deleteWidth = ImGui::CalcTextSize(deleteLabel.c_str()).x + style.FramePadding.x * 2.0f;
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;

        const bool open = ImGui::CollapsingHeader(header.c_str(),
                                                  ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);

        if (problem) {
            const float markWidth = ImGui::CalcTextSize("!").x;
            ImGui::SameLine(right - deleteWidth - style.FramePadding.x - style.ItemSpacing.x - markWidth);
            ImGui::TextColored(ENTRY_PROBLEM_COLOR, "!");
            Tooltip(Get("editor.tooltip.events.card_problem").c_str());
        }

        ImGui::SameLine(right - deleteWidth - style.FramePadding.x);
        if (SmallDangerButton(deleteLabel.c_str())) deleteClicked = true;

        return open;
    }

    // EntryCardHeader for a card in a list whose open cards `folds` keeps.
    static bool ListCardHeader(const std::string &header, const RowFolds &folds, const size_t index, const bool defaultOpen,
                               const bool problem, bool &deleteClicked) {
        ImGui::SetNextItemOpen(folds.IsOpen(index, defaultOpen), ImGuiCond_Always);
        const bool open = EntryCardHeader(header, deleteClicked, problem);
        folds.Set(index, open);
        return open;
    }

    // "Type  ->  Tag" (no arrow when the tag is off), then " + 2 calls".
    static std::string EntryHeader(const char *translationKey, const bool useTag, const TagId tag, const size_t calls,
                                   const char *idSuffix) {
        std::string header = Get(translationKey);

        if (useTag) {
            const auto tagName = TagRegistry::GetName(tag);
            header += "  ->  " + (tagName ? *tagName : Get("tags.missing"));
        }

        if (calls == 1) header += "  +  " + Get("events.header.one_call");
        else if (calls > 1) header += "  +  " + std::to_string(calls) + " " + Get("events.header.calls");

        return header + idSuffix;
    }

    // "Name  (Type)  ->  Tag" for a named dispatch, then "  ->  2 next" for its flow.
    static std::string DispatchHeader(const Dispatch &dispatch, const char *idSuffix) {
        const std::string type = EntryHeader(GetTranslationKey(dispatch.payload), dispatch.useTag, dispatch.tagId, 0, "");
        // A name still equal to the type (the default) isn't repeated.
        const bool plainName = dispatch.name.empty() || dispatch.name == Get(GetTranslationKey(dispatch.payload));
        std::string header = plainName ? type : dispatch.name + "  (" + type + ")";
        if (!dispatch.flows.empty())
            header += "  ->  " + std::to_string(dispatch.flows.size()) + " " + Get("events.header.next");
        return header + idSuffix;
    }

    // Property row: which of the sector's floors, numbered from 1 as in the
    // sector inspector. `allowAny` adds "Any floor" for -1.
    static void DrawFloorIndexRow(int &floorIndex, const ID sectorID, const bool allowAny,
                                  const char *labelKey = "events.floor") {
        const Sector *sector = LevelManager::CurrentLevel().GetSector(sectorID);
        const int floorCount = sector ? static_cast<int>(sector->floors.size()) : 0;

        const auto floorLabel = [](const int index) {
            return index < 0 ? Get("events.floor_any") : Get("events.floor") + " " + std::to_string(index + 1);
        };

        Property(Get(labelKey).c_str());
        if (SearchCombo::Begin("##Floor", floorLabel(floorIndex).c_str())) {
            if (allowAny && SearchCombo::Item(floorLabel(-1).c_str(), floorIndex < 0)) floorIndex = -1;

            for (int floor = 0; floor < floorCount; ++floor)
                if (SearchCombo::Item(floorLabel(floor).c_str(), floor == floorIndex)) floorIndex = floor;
            SearchCombo::End();
        }
    }

    // A sector dispatch acts on the floor it is on, so there is nothing to
    // pick. Only one from an older level that moves another floor of the
    // sector shows which, until it is set back to its own.
    static void DrawOtherFloorRow(int &floorIndex, const ID floorOwnerID) {
        const int ownFloor = floorOwnerID == INVALID_ID ? 0 : FloorOwnerIndex(floorOwnerID);
        if (floorIndex == OWN_FLOOR || floorIndex == ownFloor) return;

        const std::string label = Get("events.floor") + " " + std::to_string(floorIndex + 1);

        Property(Get("events.floor").c_str());
        if (SearchCombo::Begin("##Floor", label.c_str())) {
            if (SearchCombo::Item(Get("events.floor_own").c_str(), false)) floorIndex = OWN_FLOOR;
            else SearchCombo::Item(label.c_str(), true);
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.other_floor").c_str());
    }

    // Property row: an asset reference picked or dropped from the asset browser.
    static void DrawAssetRow(const char *labelKey, std::string &value, const AssetKind kind, const char *tooltipKey) {
        Property(Get(labelKey).c_str());
        ImGui::PushID(labelKey);
        MapEditorInternal::DrawAssetField("", value, kind);
        ImGui::PopID();
        Tooltip(Get(tooltipKey).c_str());
    }

    // Property row: the next level in the project's order, or one by name.
    static void DrawLevelNameRow(std::string &levelName, bool &nextLevel) {
        Property(Get("events.level").c_str());

        const std::string preview = nextLevel ? Get("events.level_next") : levelName.empty() ? Get("events.level_none") : levelName;
        if (SearchCombo::Begin("##Level", preview.c_str())) {
            if (SearchCombo::Item(Get("events.level_next").c_str(), nextLevel)) nextLevel = true;

            std::vector<std::string> names;
            for (const std::filesystem::path &file: LevelSerialization::ListLevelFiles())
                names.push_back(file.stem().string());
            std::ranges::sort(names);
            names.erase(std::unique(names.begin(), names.end()), names.end());

            for (const std::string &name: names)
                if (SearchCombo::Item(name.c_str(), !nextLevel && name == levelName)) {
                    levelName = name;
                    nextLevel = false;
                }

            if (names.empty()) ImGui::TextDisabled("%s", Get("events.level_none_available").c_str());
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.level").c_str());
    }

    // ── Direct calls ───────────────────────────────────────────────────────

    constexpr std::pair<PayloadDispatchSetUIText::Part, const char *> kUITextPartOptions[] = {
        {PayloadDispatchSetUIText::TEXT, "events.ui_text_part.text"},
        {PayloadDispatchSetUIText::PREFIX, "events.ui_text_part.prefix"},
        {PayloadDispatchSetUIText::SUFFIX, "events.ui_text_part.suffix"}
    };

    constexpr std::pair<PayloadDispatchMusic::Action, const char *> kMusicActionOptions[] = {
        {PayloadDispatchMusic::PLAY, "events.music.action.play"},
        {PayloadDispatchMusic::STOP, "events.music.action.stop"},
        {PayloadDispatchMusic::PAUSE, "events.music.action.pause"},
        {PayloadDispatchMusic::SWITCH_TO_TRACK, "events.music.action.switch"},
        {PayloadDispatchMusic::SET_VOLUME, "events.music.action.volume"}
    };

    constexpr std::pair<bool, const char *> kRelayModeOptions[] = {
        {false, "events.relay_mode.tag"},
        {true, "events.relay_mode.direct"}
    };

    // A prefab can't point at the objects of a level.
    static bool EditingPrefab() {
        const Level *current = &LevelManager::CurrentLevel();
        return std::ranges::none_of(LevelManager::loadedLevels, [&](const Level &level) { return &level == current; });
    }

    // How the event's instigator reads in the call target dropdown, nullptr
    // for events that have none.
    static const char *InstigatorLabelKey(const EventPayload &payload) {
        return std::visit([]<typename Payload>(const Payload &) -> const char * {
            if constexpr (std::is_same_v<Payload, PayloadSectorEntityEnter>) return "events.call.instigator.entered";
            else if constexpr (std::is_same_v<Payload, PayloadSectorEntityExit>) return "events.call.instigator.left";
            else if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay> ||
                               std::is_same_v<Payload, PayloadSectorEntityGrounded>) return "events.call.instigator.inside";
            else if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>) return "events.call.instigator.crossed";
            else if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide> ||
                               std::is_same_v<Payload, PayloadEntityCollide>) return "events.call.instigator.touched";
            else if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) return "events.call.instigator.ray";
            else if constexpr (std::is_same_v<Payload, PayloadLuaSignal>) return "events.call.instigator.signal";
            else if constexpr (std::is_same_v<Payload, PayloadPathfinderArrived>) return "events.call.instigator.followed";
            else if constexpr (std::is_same_v<Payload, PayloadMonsterTargetSpotted> || std::is_same_v<Payload, PayloadMonsterMeleeReady> ||
                               std::is_same_v<Payload, PayloadMonsterMissileReady> || std::is_same_v<Payload, PayloadMonsterActive>) return "events.call.instigator.monster_target";
            else if constexpr (std::is_same_v<Payload, PayloadMonsterPain> || std::is_same_v<Payload, PayloadMonsterDied>) return "events.call.instigator.attacker";
            else if constexpr (std::is_same_v<Payload, PayloadPathfinderBlocked> || std::is_same_v<Payload, PayloadPathfinderStuck> ||
                               std::is_same_v<Payload, PayloadPathfinderStartedMoving> || std::is_same_v<Payload, PayloadPathfinderStoppedMoving> ||
                               std::is_same_v<Payload, PayloadMonsterTargetLost>) return nullptr;
            else if constexpr (std::is_same_v<Payload, PayloadUIButtonClick> || std::is_same_v<Payload, PayloadUIButtonRelease> ||
                               std::is_same_v<Payload, PayloadUIButtonHoverEnter> ||
                               std::is_same_v<Payload, PayloadUIButtonHoverExit> ||
                               std::is_same_v<Payload, PayloadUIToggleSetTrue> ||
                               std::is_same_v<Payload, PayloadUIToggleSetFalse>) return "events.call.instigator.player";
            else if constexpr (std::is_same_v<Payload, PayloadTimer> || std::is_same_v<Payload, PayloadConditionMet> ||
                               std::is_same_v<Payload, PayloadOnStart> ||
                               std::is_same_v<Payload, PayloadKeyPress> || std::is_same_v<Payload, PayloadKeyRelease> ||
                               std::is_same_v<Payload, PayloadSectorMoveFinished>) return nullptr;
            else return "events.call.instigator.relay"; // the entity itself (enable, destroyed, ...)
        }, payload);
    }

    static const char *SelfLabelKey(const EventOwnerKind kind) {
        switch (kind) {
            case EventOwnerKind::LINE: return "events.call.self.wall";
            case EventOwnerKind::SECTOR: return "events.call.self.sector";
            case EventOwnerKind::ENTITY: return "events.call.self.entity";
            case EventOwnerKind::LINEDEF: return "events.call.self.linedef";
            case EventOwnerKind::LEVEL: return "events.call.self.level";
            case EventOwnerKind::FLOOR: return "events.call.self.floor";
        }
        return "events.call.self.entity";
    }

    static std::string CallTargetLabel(const CallTarget target, const EventOwnerKind callerKind, const char *instigatorKey) {
        switch (target) {
            case CallTarget::SELF: return Get(SelfLabelKey(callerKind));
            case CallTarget::INSTIGATOR: return Get(instigatorKey ? instigatorKey : "events.call.instigator.relay");
            case CallTarget::ENTITY: return Get("events.call.entity");
            case CallTarget::SECTOR: return Get("events.call.sector");
            case CallTarget::WALL: return Get("events.call.wall");
            case CallTarget::LINEDEF: return Get("events.call.linedef");
            case CallTarget::TAGGED: return Get("events.call.tagged");
        }
        return {};
    }

    // "events.call_target.<kind>": the tooltip of a call target, whatever its
    // label says for this event.
    static std::string CallTargetTooltipKey(const CallTarget target) {
        switch (target) {
            case CallTarget::SELF: return "events.call_target.self";
            case CallTarget::INSTIGATOR: return "events.call_target.instigator";
            case CallTarget::ENTITY: return "events.call_target.entity";
            case CallTarget::SECTOR: return "events.call_target.sector";
            case CallTarget::WALL: return "events.call_target.wall";
            case CallTarget::LINEDEF: return "events.call_target.linedef";
            case CallTarget::TAGGED: return "events.call_target.tagged";
        }
        return {};
    }

    static bool IsPickedTarget(const CallTarget target) {
        return target == CallTarget::ENTITY || target == CallTarget::SECTOR || target == CallTarget::WALL ||
               target == CallTarget::LINEDEF;
    }

    // The objects the call reaches that the editor can know: Self, a picked
    // one, or everything with the tag. Empty for the instigator.
    static std::vector<std::pair<EventOwnerKind, ID> > EditorCallTargets(const Level &level, const DirectCall &call,
                                                                         const EventOwnerKind callerKind, const ID callerID) {
        std::vector<std::pair<EventOwnerKind, ID> > targets;
        // A sector's floors, for calls that reach them too.
        const auto addFloors = [&](const ID sectorID) {
            if (const Sector *sector = level.GetSector(sectorID))
                for (size_t i = 0; i < sector->floors.size(); ++i)
                    targets.emplace_back(EventOwnerKind::FLOOR, FloorOwnerID(sectorID, static_cast<int>(i)));
        };

        switch (call.target) {
            case CallTarget::SELF: targets.emplace_back(callerKind, callerID); break;
            case CallTarget::ENTITY: targets.emplace_back(EventOwnerKind::ENTITY, call.targetID); break;
            case CallTarget::SECTOR: addFloors(call.targetID); break; // a sector's dispatches are its floors'
            case CallTarget::WALL: targets.emplace_back(EventOwnerKind::LINE, call.targetID); break;
            case CallTarget::LINEDEF: targets.emplace_back(EventOwnerKind::LINEDEF, call.targetID); break;
            case CallTarget::TAGGED: {
                const auto has = [&](const std::vector<TagId> &tags) { return std::ranges::find(tags, call.targetTag) != tags.end(); };
                for (const Entity &entity: level.entities) if (has(entity.tagIds)) targets.emplace_back(EventOwnerKind::ENTITY, entity.id);
                for (const Sector &sector: level.sectors) {
                    for (size_t i = 0; i < sector.floors.size(); ++i)
                        if (has(sector.floors[i].tagIds))
                            targets.emplace_back(EventOwnerKind::FLOOR, FloorOwnerID(sector.id, static_cast<int>(i)));
                }
                for (const Wall &wall: level.walls) if (has(wall.tagIds)) targets.emplace_back(EventOwnerKind::LINE, wall.id);
                break;
            }
            case CallTarget::INSTIGATOR:
                break;
        }
        return targets;
    }

    static const std::vector<Dispatch> *DispatchesOf(const Level &level, const EventOwnerKind kind, const ID id) {
        switch (kind) {
            case EventOwnerKind::FLOOR: {
                const Sector *sector = level.GetSector(FloorOwnerSector(id));
                const size_t floor = static_cast<size_t>(FloorOwnerIndex(id));
                return sector && floor < sector->floors.size() ? &sector->floors[floor].dispatches : nullptr;
            }
            case EventOwnerKind::LINE: {
                const auto it = level.wallIDToIndex.find(id);
                return it != level.wallIDToIndex.end() ? &level.walls[it->second].dispatches : nullptr;
            }
            case EventOwnerKind::SECTOR: return nullptr; // on its floors
            case EventOwnerKind::ENTITY: {
                const Entity *entity = level.GetEntity(id);
                return entity ? &entity->dispatches : nullptr;
            }
            case EventOwnerKind::LINEDEF: {
                const Linedef *linedef = level.GetLinedef(id);
                return linedef ? &linedef->dispatches : nullptr;
            }
            case EventOwnerKind::LEVEL: return &level.worldSettings.dispatches;
        }
        return nullptr;
    }

    // Dispatch name -> how many dispatches have it, over the given objects
    // (or, for the instigator, over every entity of the level).
    static std::map<std::string, int> CallableNames(const Level &level, const std::vector<std::pair<EventOwnerKind, ID> > &targets,
                                                    const bool everyEntity) {
        std::map<std::string, int> names;
        const auto count = [&](const std::vector<Dispatch> &dispatches) {
            for (const Dispatch &dispatch: dispatches) if (!dispatch.name.empty()) ++names[dispatch.name];
        };

        if (everyEntity) for (const Entity &entity: level.entities) count(entity.dispatches);
        else for (const auto &[kind, id]: targets) if (const std::vector<Dispatch> *dispatches = DispatchesOf(level, kind, id)) count(*dispatches);

        return names;
    }

    // A searchable dropdown of the level's objects of `kind` (an entity,
    // sector, wall or linedef), with a Pick button for clicking one on the
    // map. The caller puts the Property label first. `tooltipKey` goes on the
    // dropdown; `excludeID` can't be picked on the map (the owner itself).
    static void DrawLevelObjectPicker(const char *imguiID, const EventOwnerKind kind, ID &targetID,
                                      const char *tooltipKey = nullptr, const ID excludeID = INVALID_ID) {
        Level &level = LevelManager::CurrentLevel();

        std::string preview = Get("events.call.pick_object");
        MapEditorInternal::ObjectPickKind pickKind = MapEditorInternal::ObjectPickKind::ENTITY;
        std::vector<std::pair<ID, std::string> > options;

        switch (kind) {
            case EventOwnerKind::ENTITY:
                for (const Entity &entity: level.entities) options.emplace_back(entity.id, DescribeEntity(entity));
                break;
            case EventOwnerKind::SECTOR:
                pickKind = MapEditorInternal::ObjectPickKind::SECTOR;
                for (const Sector &sector: level.sectors) options.emplace_back(sector.id, DescribeSector(sector));
                break;
            case EventOwnerKind::LINE:
                pickKind = MapEditorInternal::ObjectPickKind::WALL;
                for (const Wall &wall: level.walls) options.emplace_back(wall.id, DescribeWall(wall));
                break;
            case EventOwnerKind::LINEDEF:
                pickKind = MapEditorInternal::ObjectPickKind::LINEDEF;
                for (const Linedef &linedef: level.linedefs) options.emplace_back(linedef.id, DescribeLinedef(linedef));
                break;
            default:
                return;
        }

        if (targetID != INVALID_ID) {
            const auto it = std::ranges::find(options, targetID, &std::pair<ID, std::string>::first);
            preview = it != options.end() ? it->second : Get("events.call.missing_object");
        }

        ImGui::SetNextItemWidth(-std::max(ObjectPickButtonWidth(), FLT_MIN));
        if (SearchCombo::Begin(imguiID, preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            for (const auto &[id, label]: options) {
                ImGui::PushID(static_cast<int>(id));
                if (SearchCombo::Item(label.c_str(), id == targetID)) targetID = id;
                ImGui::PopID();
            }

            if (options.empty()) ImGui::TextDisabled("%s", Get("events.call.no_objects").c_str());
            SearchCombo::End();
        }
        if (tooltipKey != nullptr) Tooltip(Get(tooltipKey).c_str());

        std::function<bool(ID)> accept;
        if (excludeID != INVALID_ID) accept = [excludeID](const ID id) { return id != excludeID; };

        ImGui::SameLine();
        ImGui::PushID(imguiID);
        if (const std::optional<ID> picked = ObjectPickButton(pickKind, std::move(accept), "editor.object_pick.not_itself"))
            targetID = *picked;
        ImGui::PopID();
    }

    // The object a picked call target (ENTITY, SECTOR, WALL, LINEDEF) names.
    static void DrawCallObjectPicker(DirectCall &call) {
        EventOwnerKind kind;
        switch (call.target) {
            case CallTarget::ENTITY: kind = EventOwnerKind::ENTITY; break;
            case CallTarget::SECTOR: kind = EventOwnerKind::SECTOR; break;
            case CallTarget::WALL: kind = EventOwnerKind::LINE; break;
            case CallTarget::LINEDEF: kind = EventOwnerKind::LINEDEF; break;
            default: return;
        }

        Property("");
        DrawLevelObjectPicker("##Object", kind, call.targetID, "editor.tooltip.events.call_object");
    }

    static const char *ComparisonSymbol(const Condition::ConditionType type) {
        switch (type) {
            case Condition::EQUAL: return "=";
            case Condition::LESS_THAN: return "<";
            case Condition::GREATER_THAN: return ">";
            case Condition::LESS_THAN_OR_EQUAL: return "<=";
            case Condition::GREATER_THAN_OR_EQUAL: return ">=";
            default: return "";
        }
    }

    // "Keys >= 3"; empty for no condition.
    static std::string ConditionText(const Level &level, const Condition &condition) {
        if (condition.type == Condition::NONE) return {};

        const auto side = [&](const Condition::InputField &field) {
            if (const float *number = std::get_if<float>(&field)) return FormatEventNumber(*number);
            return EventVariableLabel(level, std::get<EventVariableID>(field));
        };
        return side(condition.left) + " " + ComparisonSymbol(condition.type) + " " + side(condition.right);
    }

    // Who the call reaches, as it reads in a row or sentence.
    static std::string CallTargetText(const Level &level, const DirectCall &call, const EventOwnerKind callerKind,
                                      const char *instigatorKey) {
        const auto picked = [&](const std::optional<std::string> &label) {
            if (call.targetID == INVALID_ID) return Get("events.call.pick_object");
            return label ? *label : Get("events.call.missing_object");
        };

        switch (call.target) {
            case CallTarget::SELF: return Get(SelfLabelKey(callerKind));
            case CallTarget::INSTIGATOR: return Get(instigatorKey ? instigatorKey : "events.call.instigator.relay");
            case CallTarget::ENTITY: {
                const Entity *entity = level.GetEntity(call.targetID);
                return picked(entity ? std::optional(DescribeEntity(*entity)) : std::nullopt);
            }
            case CallTarget::SECTOR: {
                const Sector *sector = level.GetSector(call.targetID);
                return picked(sector ? std::optional(DescribeSector(*sector)) : std::nullopt);
            }
            case CallTarget::WALL: {
                const auto it = level.wallIDToIndex.find(call.targetID);
                return picked(it != level.wallIDToIndex.end() ? std::optional(DescribeWall(level.walls[it->second])) : std::nullopt);
            }
            case CallTarget::LINEDEF: {
                const Linedef *linedef = level.GetLinedef(call.targetID);
                return picked(linedef ? std::optional(DescribeLinedef(*linedef)) : std::nullopt);
            }
            case CallTarget::TAGGED: {
                const auto tag = TagRegistry::GetName(call.targetTag);
                return Get("events.flow.sentence.tagged") + " " + (tag ? *tag : Get("tags.missing"));
            }
        }
        return {};
    }

    // "Sector #1 . Open"
    static std::string CallText(const Level &level, const DirectCall &call, const EventOwnerKind callerKind,
                                const char *instigatorKey) {
        return CallTargetText(level, call, callerKind, instigatorKey) + " . " +
               (call.dispatch.empty() ? Get("events.call.pick_dispatch") : call.dispatch);
    }

    // What will answer a call: "1 dispatch will run", or why nothing will.
    struct CallAnswer {
        std::string text; // empty while no dispatch is picked
        bool problem = false;
    };

    static CallAnswer AnswerTo(const Level &level, const DirectCall &call, const EventOwnerKind callerKind, const ID callerID) {
        if (call.dispatch.empty()) return {{}, true};

        // Only known while playing, so every entity that has the name.
        if (call.target == CallTarget::INSTIGATOR) {
            std::vector<std::string> answering;
            for (const Entity &entity: level.entities)
                if (std::ranges::any_of(entity.dispatches, [&](const Dispatch &d) { return d.name == call.dispatch; }))
                    answering.push_back(DescribeEntity(entity));

            if (answering.empty()) return {Get("events.call.hint.no_entity_answers"), true};

            std::string list;
            for (size_t i = 0; i < answering.size() && i < 3; ++i) list += (i ? ", " : "") + answering[i];
            if (answering.size() > 3) list += ", +" + std::to_string(answering.size() - 3);
            return {Get("events.call.hint.answered_by") + " " + list, false};
        }

        int count = 0;
        for (const auto &[kind, id]: EditorCallTargets(level, call, callerKind, callerID))
            if (const std::vector<Dispatch> *dispatches = DispatchesOf(level, kind, id))
                count += static_cast<int>(std::ranges::count(*dispatches, call.dispatch, &Dispatch::name));

        if (count == 0) {
            const bool missing = IsPickedTarget(call.target) || call.target == CallTarget::SELF;
            return {Get(missing ? "events.call.hint.missing" : "events.call.hint.nothing_answers"), true};
        }
        if (count == 1) return {Get("events.call.hint.one_runs"), false};
        return {std::to_string(count) + " " + Get("events.call.hint.many_run"), false};
    }

    // Property rows: the target, its object or tag, the dispatch name, and a
    // warning when nothing will answer. `instigatorKey` is how the event's
    // instigator reads, nullptr if it has none.
    static void DrawDirectCallRows(DirectCall &call, const EventOwnerKind callerKind, const ID callerID,
                                   const char *instigatorKey) {
        Level &level = LevelManager::CurrentLevel();
        const bool inPrefab = EditingPrefab();

        // Target.
        Property(Get("events.call").c_str());
        if (SearchCombo::Begin("##Target", CallTargetLabel(call.target, callerKind, instigatorKey).c_str())) {
            for (const CallTarget target: {CallTarget::SELF, CallTarget::INSTIGATOR, CallTarget::ENTITY, CallTarget::SECTOR,
                                           CallTarget::WALL, CallTarget::LINEDEF, CallTarget::TAGGED}) {
                if (target == CallTarget::INSTIGATOR && !instigatorKey) continue;
                if (inPrefab && IsPickedTarget(target)) continue;

                if (SearchCombo::Item(CallTargetLabel(target, callerKind, instigatorKey).c_str(), target == call.target) &&
                    target != call.target) {
                    call.target = target;
                    call.targetID = INVALID_ID;
                }
                OptionTooltip(CallTargetTooltipKey(target));
            }
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.events.call_target").c_str());

        // Which object, or which tag.
        if (IsPickedTarget(call.target)) DrawCallObjectPicker(call);
        else if (call.target == CallTarget::TAGGED) {
            Property("");
            DrawTagCombo("##TargetTag", call.targetTag, TagRegistry::TagKind::NORMAL);
            Tooltip(Get("editor.tooltip.events.call_tag").c_str());
        }

        // Which dispatch: the names the target has, or (for the instigator)
        // the names entities in the level have; any name can be typed.
        const bool runtime = call.target == CallTarget::INSTIGATOR;
        const std::vector<std::pair<EventOwnerKind, ID> > targets = EditorCallTargets(level, call, callerKind, callerID);
        const std::map<std::string, int> names = CallableNames(level, targets, runtime);

        Property(Get("events.call_dispatch").c_str());
        const std::string preview = call.dispatch.empty() ? Get("events.call.pick_dispatch") : call.dispatch;
        // The search box doubles as the name box: typing filters the names,
        // Enter takes the highlighted one (Up/Down) or else the typed text.
        if (SearchCombo::Begin("##Dispatch", preview.c_str(), 0, SearchCombo::Flags_AlwaysSearch | SearchCombo::Flags_TypedText,
                               Get("events.call.type_name").c_str())) {
            if (SearchCombo::SubmittedText() && !SearchCombo::Text().empty()) call.dispatch = SearchCombo::Text();

            for (const auto &[name, count]: names) {
                const std::string label = count > 1 ? name + "  (x" + std::to_string(count) + ")" : name;
                if (SearchCombo::Item(label.c_str(), name == call.dispatch)) call.dispatch = name;
            }

            if (names.empty()) ImGui::TextDisabled("%s", Get("events.call.no_names").c_str());
            SearchCombo::End();
        }
        const CallAnswer answer = AnswerTo(level, call, callerKind, callerID);
        const std::string tooltip = Get("editor.tooltip.events.call_dispatch");
        Tooltip((answer.text.empty() || answer.problem ? tooltip : answer.text + "\n\n" + tooltip).c_str());

        if (answer.problem && !answer.text.empty()) {
            Property("");
            ImGui::PushStyleColor(ImGuiCol_Text, ENTRY_PROBLEM_COLOR);
            ImGui::TextWrapped("%s", answer.text.c_str());
            ImGui::PopStyleColor();
        }
    }

    // The event's direct calls, a line each that opens to its fields, and the
    // button adding one.
    static void DrawEventCalls(Event &event, const EventOwnerKind kind, const ID ownerID) {
        const Level &level = LevelManager::CurrentLevel();
        const char *instigatorKey = InstigatorLabelKey(event.payload);
        int toRemove = -1;

        ImGui::PushID("Calls");
        const RowFolds folds;

        for (size_t i = 0; i < event.calls.size(); ++i) {
            DirectCall &call = event.calls[i];
            ImGui::PushID(static_cast<int>(i));

            bool remove = false;
            const CallAnswer answer = AnswerTo(level, call, kind, ownerID);
            if (EntryRow(CallText(level, call, kind, instigatorKey), answer.text, answer.problem, folds, i,
                         "editor.tooltip.events.call_remove", remove)) {
                if (BeginProperties("##Call")) {
                    DrawDirectCallRows(call, kind, ownerID, instigatorKey);
                    EndProperties();
                }
                ImGui::TreePop();
            }
            if (remove) toRemove = static_cast<int>(i);

            ImGui::PopID();
        }

        if (toRemove >= 0) {
            folds.Removed(static_cast<size_t>(toRemove), event.calls.size());
            event.calls.erase(event.calls.begin() + toRemove);
        }

        if (ImGui::Button(Get("events.call.add").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
            event.calls.emplace_back();
            folds.Set(event.calls.size() - 1, true);
        }
        Tooltip(Get("editor.tooltip.events.call_add").c_str());
        ImGui::PopID();
    }

    // "once, 50% chance, if Keys >= 3"; empty when the event has no limits.
    static std::string EventLimitsText(const Level &level, const Event &event) {
        std::string text;
        if (event.maxTriggers == 1) AddSummaryPart(text, Get("events.limits.once"));
        else if (event.maxTriggers > 1) AddSummaryPart(text, std::to_string(event.maxTriggers) + " " + Get("events.limits.times"));

        if (event.chance < 100.0f)
            AddSummaryPart(text, FormatEventNumber(event.chance) + "% " + Get("events.flow.sentence.chance"));

        if (const std::string condition = ConditionText(level, event.condition); !condition.empty())
            AddSummaryPart(text, Get("events.flow.sentence.if") + " " + condition);
        return text;
    }

    // When the event may fire: max triggers, chance and condition.
    static void DrawEventLimits(Event &event) {
        if (!EntrySummaryRow("events.limits", EventLimitsText(LevelManager::CurrentLevel(), event), "events.limits.none",
                             "editor.tooltip.events.limits")) return;

        if (BeginProperties("##Limits")) {
            int maxTriggers = static_cast<int>(event.maxTriggers);
            Property(Get("events.max_triggers").c_str());
            if (ImGui::DragInt("##MaxTriggers", &maxTriggers))
                event.maxTriggers = static_cast<uint32_t>(std::max(0, maxTriggers));
            Tooltip(Get("editor.tooltip.events.max_triggers").c_str());

            Property(Get("events.chance").c_str());
            ImGui::SliderFloat("##Chance", &event.chance, 0.0f, 100.0f, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
            Tooltip(Get("editor.tooltip.events.chance").c_str());

            DrawConditionFields(event.condition);
            EndProperties();
        }
        ImGui::TreePop();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Sector preset marks
    // ─────────────────────────────────────────────────────────────────────────
    // While a sector linked to a .sectorpreset is drawn, each preset unit
    // (an event row, a dispatch, a surface, the tags...) is wrapped in a
    // SectorPresetMark: blue text and a margin bar when it differs from the
    // preset, and a right-click menu with Revert / Apply to Preset. The
    // picked action goes to DrawSectorEditor's caller as a MakeDoorRequest.
    namespace {
        constexpr ImU32 PRESET_OVERRIDE_BAR = IM_COL32(60, 150, 255, 255);

        struct SectorPresetMarkContext {
            bool active = false;
            int floor = SectorPreset::kWholeSector; // whose link: the sector's or a floor's
            std::vector<std::string> overrides;
            std::vector<std::string> added;
            std::vector<std::string> dispatchKeys; // the drawn sector's, by row
            std::uint32_t parts = 0;               // the preset's SectorPresetPart bits
        };

        SectorPresetMarkContext presetMarks;

        MakeDoorRequest::PresetAction pendingPresetMarkAction = MakeDoorRequest::PresetAction::None;
        std::string pendingPresetMarkUnit;
        int pendingPresetMarkFloor = SectorPreset::kWholeSector;

        // The marks of the sector's own link, or of floor `floor`'s.
        SectorPresetMarkContext MarkContextFor(const Sector &sector, const int floor) {
            SectorPresetMarkContext context;
            const SectorPresetLink &link = SectorPreset::LinkOf(sector, floor);
            if (!link.IsLinked()) return context;

            context.active = true;
            context.floor = floor;
            context.overrides = link.overrides;
            context.added = link.added;
            // The whole sector's events are floor 1's.
            if (!sector.floors.empty())
                context.dispatchKeys = SectorPreset::DispatchKeys(sector.floors[floor == SectorPreset::kWholeSector
                                                                                    ? 0 : static_cast<size_t>(floor)].dispatches);
            if (const SectorPreset::Data *preset = SectorPreset::Get(link.preset))
                context.parts = SectorPreset::PartsFor(floor, preset->parts);
            return context;
        }

        // Draws with another link's marks, then puts the old ones back.
        class PresetMarkScope {
        public:
            explicit PresetMarkScope(SectorPresetMarkContext context) : saved(std::move(presetMarks)) {
                presetMarks = std::move(context);
            }
            ~PresetMarkScope() { presetMarks = std::move(saved); }

            PresetMarkScope(const PresetMarkScope &) = delete;
            PresetMarkScope &operator=(const PresetMarkScope &) = delete;

        private:
            SectorPresetMarkContext saved;
        };

        // "events/3" -> "Event 4", "dispatches/Hurt#0" -> "Dispatch 'Hurt'".
        std::string DescribePresetUnit(const std::string &unit) {
            const auto number = [&unit](const size_t prefix) {
                try { return std::to_string(std::stoi(unit.substr(prefix)) + 1); } catch (...) { return std::string("?"); }
            };

            if (unit == "tags") return Get("sector_preset.unit.tags");
            if (unit == "light") return Get("sector_preset.unit.light");
            if (unit == "scripts") return Get("sector_preset.unit.scripts");
            if (unit.starts_with("floor/")) return Get("sector_preset.unit.floor") + " " + number(6);
            if (unit.starts_with("ceiling/")) return Get("sector_preset.unit.ceiling") + " " + number(8);
            if (unit.starts_with("events/")) return Get("sector_preset.unit.event") + " " + number(7);

            if (unit.starts_with("dispatches/")) {
                const std::string key = unit.substr(11);
                const size_t hash = key.rfind('#');
                const std::string name = key.substr(0, hash);
                int nth = 0;
                if (hash != std::string::npos) {
                    try { nth = std::stoi(key.substr(hash + 1)); } catch (...) {}
                }

                std::string text = name.empty() ? Get("sector_preset.unit.unnamed_dispatch")
                                                : Get("sector_preset.unit.dispatch") + " '" + name + "'";
                if (nth > 0) text += " (" + std::to_string(nth + 1) + ")";
                return text;
            }

            return unit;
        }

        class SectorPresetMark {
        public:
            SectorPresetMark(std::string unitName, const std::uint32_t part) : unit(std::move(unitName)) {
                active = presetMarks.active && (presetMarks.parts & part) != 0;
                if (!active) return;
                floor = presetMarks.floor;

                added = std::ranges::find(presetMarks.added, unit) != presetMarks.added.end();
                overridden = added || std::ranges::find(presetMarks.overrides, unit) != presetMarks.overrides.end();
                startY = ImGui::GetCursorScreenPos().y;
                if (overridden) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::OverrideText());
            }

            ~SectorPresetMark() {
                if (!active) return;
                if (overridden) ImGui::PopStyleColor();

                const float endY = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
                if (endY <= startY) return;

                const ImVec2 windowPos = ImGui::GetWindowPos();
                const float windowWidth = ImGui::GetWindowWidth();

                if (overridden)
                    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(windowPos.x + 2.0f, startY),
                                                              ImVec2(windowPos.x + 5.0f, endY), PRESET_OVERRIDE_BAR);

                const std::string popupID = "sector_preset_mark_" + std::to_string(floor) + "_" + unit;

                if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                    ImGui::IsMouseHoveringRect(ImVec2(windowPos.x, startY), ImVec2(windowPos.x + windowWidth, endY)) &&
                    ImGui::IsMouseReleased(ImGuiMouseButton_Right))
                    ImGui::OpenPopup(popupID.c_str());

                if (ImGui::BeginPopup(popupID.c_str())) {
                    ImGui::TextDisabled("%s", DescribePresetUnit(unit).c_str());
                    using Action = MakeDoorRequest::PresetAction;

                    if (ImGui::MenuItem(Get(added ? "sector_preset.remove_added" : "sector_preset.revert").c_str(), nullptr, false, overridden)) {
                        pendingPresetMarkAction = Action::RevertUnit;
                        pendingPresetMarkUnit = unit;
                        pendingPresetMarkFloor = floor;
                    }
                    if (ImGui::MenuItem(Get(added ? "sector_preset.add_to_preset" : "sector_preset.apply_to_preset").c_str(), nullptr, false, overridden)) {
                        pendingPresetMarkAction = Action::ApplyUnit;
                        pendingPresetMarkUnit = unit;
                        pendingPresetMarkFloor = floor;
                    }
                    ImGui::EndPopup();
                }
            }

            SectorPresetMark(const SectorPresetMark&) = delete;
            SectorPresetMark& operator=(const SectorPresetMark&) = delete;

        private:
            std::string unit;
            int floor = SectorPreset::kWholeSector;
            bool active = false;
            bool overridden = false;
            bool added = false;
            float startY = 0.0f;
        };
    }

    static void DrawFlipbookFinishedSettings(PayloadFlipbookFinished &finished, ID ownerID);

    // Whether a flipbook event or dispatch has anything to pick: several
    // Flipbooks, a list, or something picked before that's gone.
    static bool HasFlipbookChoice(const int componentIndex, const std::uint32_t entryID, const ID ownerID) {
        const auto flipbooks = LevelManager::CurrentLevel().flipbooks.GetAll(ownerID);
        return flipbooks.size() != 1 || componentIndex > 0 || entryID != 0 || !flipbooks.front()->flipbooks.empty();
    }

    static void DrawModelAnimationFinishedSettings(PayloadModelAnimationFinished &finished, ID ownerID);

    static bool HasModelAnimationChoice(const int componentIndex, const std::uint32_t entryID, const ID ownerID) {
        const auto animations = LevelManager::CurrentLevel().modelAnimations.GetAll(ownerID);
        return animations.size() != 1 || componentIndex > 0 || entryID != 0 || !animations.front()->clips.empty();
    }

    static void DrawEventsEditor(std::vector<Event> &events, const EventOwnerKind kind, const ID ownerID) {
        int eventToRemove = -1;

        // Each object keeps its own open cards.
        ImGui::PushID(static_cast<int>(kind));
        ImGui::PushID(static_cast<int>(ownerID));
        const RowFolds folds;
        const bool onlyOne = events.size() == 1;

        for (size_t i = 0; i < events.size(); ++i) {
            Event &event = events[i];
            ImGui::PushID(static_cast<int>(i));

            std::optional<SectorPresetMark> presetMark;
            if (presetMarks.active) presetMark.emplace("events/" + std::to_string(i), SECTOR_PRESET_EVENTS);

            // "###event" keeps the header's open state while its text changes.
            const std::string header = EntryHeader(GetTranslationKey(event.payload), event.useTag, event.tagId,
                                                   event.calls.size(), "###event");

            bool deleteClicked = false;
            // Seen from the closed card too.
            const bool problem = std::ranges::any_of(event.calls, [&](const DirectCall &call) {
                return AnswerTo(LevelManager::CurrentLevel(), call, kind, ownerID).problem;
            });
            if (BeginEntryCard("##EventCard") && ListCardHeader(header, folds, i, onlyOne, problem, deleteClicked)) {
                // What happens...
                EntryGroup("events.group.when");
                if (BeginProperties("##Type")) {
                    Property(Get("events.type").c_str());
                    DrawPayloadTypeCombo(event.payload, kind, ownerID);
                    EndProperties();
                }

                // ...then what only this type has.
                const bool hasSettings = std::visit([]<typename Payload>(const Payload &) {
                    return !std::is_same_v<Payload, PayloadEntityEnable> &&
                           !std::is_same_v<Payload, PayloadEntityDisable> &&
                           !std::is_same_v<Payload, PayloadEntityDestroyed> &&
                           !std::is_same_v<Payload, PayloadConditionMet> &&
                           !std::is_same_v<Payload, PayloadOnStart>;
                }, event.payload) && (!std::holds_alternative<PayloadFlipbookFinished>(event.payload) ||
                                      HasFlipbookChoice(std::get<PayloadFlipbookFinished>(event.payload).componentIndex,
                                                        std::get<PayloadFlipbookFinished>(event.payload).entryID, ownerID)) &&
                                     (!std::holds_alternative<PayloadModelAnimationFinished>(event.payload) ||
                                      HasModelAnimationChoice(std::get<PayloadModelAnimationFinished>(event.payload).componentIndex,
                                                              std::get<PayloadModelAnimationFinished>(event.payload).entryID, ownerID));

                if (hasSettings) {
                    JoinNextProperties();
                    if (BeginProperties("##Settings")) {
                        std::visit([&]<typename Payload>(Payload &payload) {
                            if constexpr (requires { payload.filter; }) DrawTagFilterFields(payload.filter);

                            if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>) {
                                Property(Get("events.direction").c_str());
                                DrawEnumCombo("##Direction", payload.direction, kCrossDirectionOptions);
                                Tooltip(Get("editor.tooltip.events.direction").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide>) {
                                Property(Get("events.side").c_str());
                                DrawEnumCombo("##Side", payload.side, kLineSideOptions);
                                Tooltip(Get("editor.tooltip.events.collide_side").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay>) {
                                Property(Get("events.interval").c_str());
                                if (ImGui::DragFloat("##Interval", &payload.interval, 0.01f, 0.0f, 0.0f, "%.2f s"))
                                    payload.interval = std::max(0.01f, payload.interval);
                                Tooltip(Get("editor.tooltip.events.stay_interval").c_str());

                                Property(Get("events.level_clock").c_str());
                                ImGui::Checkbox("##LevelClock", &payload.levelClock);
                                Tooltip(Get("editor.tooltip.events.stay_level_clock").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadSectorMoveFinished>) {
                                Property(Get("events.surface").c_str());
                                DrawEnumCombo("##Surface", payload.surface, kSurfaceFilterOptions);

                                DrawFloorIndexRow(payload.floorIndex, ownerID, true);

                                Property(Get("events.move_end").c_str());
                                DrawEnumCombo("##Reason", payload.reason, kMoveEndReasonOptions);
                                Tooltip(Get("editor.tooltip.events.move_end").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) {
                                Property(Get("events.ray_type").c_str());
                                DrawEnumCombo("##RayType", payload.rayType, kRayTypeOptions);
                                Tooltip(Get("editor.tooltip.events.ray_type").c_str());

                                Property(Get("events.first_hit_only").c_str());
                                ImGui::Checkbox("##FirstHitOnly", &payload.firstHitOnly);
                                Tooltip(Get("editor.tooltip.events.first_hit_only").c_str());

                                if (kind == EventOwnerKind::LINE || kind == EventOwnerKind::LINEDEF) {
                                    Property(Get("events.side").c_str());
                                    DrawEnumCombo("##Side", payload.side, kLineSideOptions);
                                    Tooltip(Get("editor.tooltip.events.ray_side").c_str());
                                }
                                if (kind == EventOwnerKind::LINE) {
                                    Property(Get("events.through_openings").c_str());
                                    ImGui::Checkbox("##ThroughOpenings", &payload.throughOpenings);
                                    Tooltip(Get("editor.tooltip.events.through_openings").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadTimer>) {
                                Property(Get("events.interval").c_str());
                                if (ImGui::DragFloat("##Interval", &payload.interval, 0.01f, 0.0f, 0.0f, "%.2f s"))
                                    payload.interval = std::max(0.01f, payload.interval);
                                Tooltip(Get("editor.tooltip.events.timer_interval").c_str());

                                Property(Get("events.first_delay").c_str());
                                if (ImGui::DragFloat("##FirstDelay", &payload.firstDelay, 0.01f, 0.0f, 0.0f, "%.2f s"))
                                    payload.firstDelay = std::max(0.0f, payload.firstDelay);
                                Tooltip(Get("editor.tooltip.events.first_delay").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadModelAnimationFinished>) {
                                DrawModelAnimationFinishedSettings(payload, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadFlipbookFinished>) {
                                DrawFlipbookFinishedSettings(payload, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadLuaSignal>) {
                                Property(Get("events.signal_name").c_str());
                                ImGui::InputText("##SignalName", &payload.name);
                                Tooltip(Get("editor.tooltip.events.signal_name").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadKeyPress> ||
                                               std::is_same_v<Payload, PayloadKeyRelease>) {
                                Property(Get("events.key_input").c_str());
                                DrawEnumCombo("##KeyInput", payload.input, kKeyEventInputOptions);
                                Tooltip(Get("editor.tooltip.events.key_input").c_str());

                                if (payload.input == KeyEventInput::KEY) {
                                    Property(Get("events.key").c_str());
                                    DrawKeyBindButton("KeyEventKey", &payload.key, -FLT_MIN);
                                    Tooltip(Get("editor.tooltip.events.key").c_str());
                                }
                            }
                        }, event.payload);

                        EndProperties();
                    }
                }

                // ...what it runs, and how often.
                EntryGroup("events.group.run");
                if (BeginProperties("##Tag")) {
                    Property(Get("events.link_tag").c_str());
                    DrawTagCombo("##LinkTag", event.tagId, TagRegistry::TagKind::EVENT, &event.useTag);
                    Tooltip(Get("editor.tooltip.events.link_tag").c_str());
                    EndProperties();
                }
                DrawEventCalls(event, kind, ownerID);
                DrawEventLimits(event);
            }
            EndEntryCard();
            presetMark.reset();

            if (deleteClicked) eventToRemove = static_cast<int>(i);

            ImGui::PopID();
        }

        if (eventToRemove >= 0) {
            folds.Removed(static_cast<size_t>(eventToRemove), events.size());
            events.erase(events.begin() + eventToRemove);
        }

        const size_t countBefore = events.size();
        DrawAddEntryCombo("events.add_placeholder", events, kind, ownerID);
        if (events.size() > countBefore) folds.Set(events.size() - 1, true);

        ImGui::PopID();
        ImGui::PopID();
    }

    // ── Change Component Field (Set Field in the code) ──────────────────────────────────────────────────────────

    // How many components of the type the entity has.
    static int FieldComponentCount(Level &level, const ID owner, const FieldComponent component) {
        switch (component) {
            case FieldComponent::TRANSFORM: return static_cast<int>(level.transforms.InstancesOf(owner).size());
            case FieldComponent::SPRITE: return static_cast<int>(level.sprites.InstancesOf(owner).size());
            case FieldComponent::AUDIO_SOURCE: return static_cast<int>(level.audioSources.InstancesOf(owner).size());
            case FieldComponent::SCRIPT: return static_cast<int>(level.scripts.GetAll(owner).size());
            case FieldComponent::PLAYER_CONTROLLER: return static_cast<int>(level.playerControllers.InstancesOf(owner).size());
            case FieldComponent::CAMERA: return static_cast<int>(level.cameras.InstancesOf(owner).size());
            case FieldComponent::COLLIDER: return static_cast<int>(level.colliders.InstancesOf(owner).size());
            case FieldComponent::RIGIDBODY: return static_cast<int>(level.rigidbodies.InstancesOf(owner).size());
            case FieldComponent::MODEL: return static_cast<int>(level.models.InstancesOf(owner).size());
            case FieldComponent::FLIPBOOK: return static_cast<int>(level.flipbooks.InstancesOf(owner).size());
            case FieldComponent::MODEL_ANIMATION: return static_cast<int>(level.modelAnimations.InstancesOf(owner).size());
            case FieldComponent::UI_TRANSFORM: return static_cast<int>(level.ui_transforms.InstancesOf(owner).size());
            case FieldComponent::UI_SPRITE: return static_cast<int>(level.ui_sprites.InstancesOf(owner).size());
            case FieldComponent::UI_TEXT: return static_cast<int>(level.ui_texts.InstancesOf(owner).size());
            case FieldComponent::UI_BUTTON: return static_cast<int>(level.ui_buttons.InstancesOf(owner).size());
            case FieldComponent::UI_TOGGLE: return static_cast<int>(level.ui_toggles.InstancesOf(owner).size());
            case FieldComponent::PATHFINDER: return static_cast<int>(level.pathfinders.InstancesOf(owner).size());
            case FieldComponent::MONSTER_AI: return static_cast<int>(level.monsterAIs.InstancesOf(owner).size());
            case FieldComponent::PARTICLE_EMITTER: return static_cast<int>(level.particleEmitters.InstancesOf(owner).size());
            case FieldComponent::LIGHT: return static_cast<int>(level.lights.InstancesOf(owner).size());
            case FieldComponent::WALL: return 0; // only on a wall, which DrawSetFieldSettings handles itself
        }
        return 0;
    }

    // Whether Add Component offers it on such an entity.
    static bool FieldComponentFits(const FieldComponent component, const bool uiEntity) {
        switch (component) {
            case FieldComponent::SCRIPT:
            case FieldComponent::FLIPBOOK: return true;
            case FieldComponent::UI_TRANSFORM:
            case FieldComponent::UI_SPRITE:
            case FieldComponent::UI_TEXT:
            case FieldComponent::UI_BUTTON:
            case FieldComponent::UI_TOGGLE: return uiEntity;
            case FieldComponent::WALL: return false;
            default: return !uiEntity;
        }
    }

    static const char *FieldComponentKey(const FieldComponent component) {
        for (const auto &[value, key]: kFieldComponentOptions)
            if (value == component) return key;
        return "component.script";
    }

    // "Sprite 2", or for scripts "2: Scripts/Door".
    static std::string FieldComponentLabel(Level &level, const ID owner, const FieldComponent component, const int index) {
        const std::string number = std::to_string(index + 1);

        if (component == FieldComponent::SCRIPT) {
            const std::vector<ComponentScript *> scripts = level.scripts.GetAll(owner);
            if (index >= 0 && index < static_cast<int>(scripts.size()))
                return number + ": " + (scripts[index]->fileName.empty() ? Get("events.field.no_script") : scripts[index]->fileName);
        }

        return Get(FieldComponentKey(component)) + " " + number;
    }

    // One field the Field dropdown offers.
    struct FieldChoice {
        std::string key;
        std::string label;
        FieldValueKind kind;
        const ScriptPublicField *script = nullptr; // script fields only
        std::span<const EventFieldOption> options = {}; // an engine field's dropdown
    };

    static std::vector<FieldChoice> FieldChoices(Level &level, const ID owner, const FieldComponent component, const int index) {
        std::vector<FieldChoice> choices;

        if (component != FieldComponent::SCRIPT) {
            for (const EventFieldInfo &info: EVENT_FIELDS)
                if (info.component == component) choices.push_back({info.key, Get(info.translationKey), info.kind, nullptr, info.options});
            return choices;
        }

        const std::vector<ComponentScript *> scripts = level.scripts.GetAll(owner);
        if (index < 0 || index >= static_cast<int>(scripts.size())) return choices;

        const std::vector<ScriptPublicField> *fields = LevelSystem::GetPublicFieldsForScript(scripts[index]->fileName);
        if (!fields) return choices;

        for (const ScriptPublicField &field: *fields) {
            const std::optional<FieldValueKind> fieldKind = ScriptFieldKindOf(field);
            if (!fieldKind) continue;
            choices.push_back({field.name, field.displayName.empty() ? field.name : field.displayName, *fieldKind, &field});
        }

        return choices;
    }

    // A script value as a Change Component Field value.
    static FieldValue ScriptValueToField(const ScriptValue &value) {
        FieldValue field;
        std::visit([&]<typename T>(const T &v) {
            if constexpr (std::is_same_v<T, int>) field.number.x = static_cast<float>(v);
            else if constexpr (std::is_same_v<T, float>) field.number.x = v;
            else if constexpr (std::is_same_v<T, bool>) field.flag = v;
            else if constexpr (std::is_same_v<T, std::string>) field.text = v;
            else if constexpr (std::is_same_v<T, Vector2>) field.number = {v.x, v.y, 0.0f, 0.0f};
            else if constexpr (std::is_same_v<T, Vector3>) field.number = {v.x, v.y, v.z, 0.0f};
            else if constexpr (std::is_same_v<T, Vector4>) field.number = v;
            else if constexpr (std::is_same_v<T, AssetRefValue>) field.text = v.path;
        }, value);
        return field;
    }

    // What the picked field holds on the owner now: a new Set starts there.
    static FieldValue CurrentFieldValue(Level &level, const ID owner, const PayloadDispatchEntitySetField &set,
                                        const FieldChoice &choice) {
        if (!choice.script)
            return EventSystem::ReadEntityField(level, owner, set.component, set.componentIndex, set.field).value_or(FieldValue{});

        const std::vector<ComponentScript *> scripts = level.scripts.GetAll(owner);
        if (set.componentIndex >= 0 && set.componentIndex < static_cast<int>(scripts.size())) {
            const auto it = scripts[set.componentIndex]->publicValues.find(choice.key);
            if (it != scripts[set.componentIndex]->publicValues.end()) return ScriptValueToField(it->second);
        }

        return ScriptValueToField(choice.script->defaultValue);
    }

    // "X", or "R" for a colour.
    static const char *FieldChannelName(const FieldValueKind kind, const int channel) {
        constexpr const char *AXES[] = {"X", "Y", "Z", "W"};
        constexpr const char *COLORS[] = {"R", "G", "B", "A"};
        return (kind == FieldValueKind::COLOR || kind == FieldValueKind::COLOR_RGB ? COLORS : AXES)[channel];
    }

    // Property row: a tick per channel of a vector or colour. One always stays ticked.
    static void DrawFieldChannelsRow(uint8_t &channels, const FieldValueKind kind) {
        const int count = FieldChannelCount(kind);
        if (count <= 1) return;

        Property(Get("events.channels").c_str());
        for (int i = 0; i < count; ++i) {
            if (i > 0) ImGui::SameLine();
            const auto bit = static_cast<uint8_t>(1 << i);
            bool on = (channels & bit) != 0;
            if (ImGui::Checkbox(FieldChannelName(kind, i), &on)) {
                const auto changed = static_cast<uint8_t>(channels ^ bit);
                if (UsedFieldChannels(kind, changed) != 0) channels = changed;
            }
            Tooltip(Get("editor.tooltip.dispatches.set_field_channels").c_str());
        }
    }

    // The value row(s) for a fixed value of `choice`'s kind.
    static void DrawFieldValueEditor(FieldValue &value, const FieldChoice &choice, const uint8_t channels, const bool draggable) {
        Property(Get("events.value").c_str());

        // Only some channels: a field for each of those.
        if (const uint8_t used = UsedFieldChannels(choice.kind, channels);
            used != UsedFieldChannels(choice.kind, ALL_FIELD_CHANNELS)) {
            float *numbers[] = {&value.number.x, &value.number.y, &value.number.z, &value.number.w};
            const bool color = choice.kind == FieldValueKind::COLOR || choice.kind == FieldValueKind::COLOR_RGB;

            ImGui::PushMultiItemsWidths(std::popcount(used), ImGui::GetContentRegionAvail().x);
            bool first = true;
            for (int i = 0; i < 4; ++i) {
                if (!(used & (1 << i))) continue;
                if (!first) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
                first = false;

                ImGui::PushID(i);
                const std::string format = std::string(FieldChannelName(choice.kind, i)) + ": %.3f";
                ImGui::DragFloat("##Channel", numbers[i], color ? 0.005f : 0.1f, 0.0f, color ? 1.0f : 0.0f, format.c_str());
                ImGui::PopID();
                ImGui::PopItemWidth();
            }
            return;
        }

        switch (choice.kind) {
            case FieldValueKind::FLOAT:
                InputOrDrag("##Value", &value.number.x, draggable, 0.1f);
                break;
            case FieldValueKind::INT: {
                int number = static_cast<int>(std::round(value.number.x));
                if (InputOrDrag("##Value", &number, draggable, 1.0f)) value.number.x = static_cast<float>(number);
                break;
            }
            case FieldValueKind::BOOL:
                ImGui::Checkbox("##Value", &value.flag);
                break;
            case FieldValueKind::STRING:
                ImGui::InputText("##Value", &value.text);
                break;
            case FieldValueKind::VECTOR2:
                InputOrDrag2("##Value", &value.number.x, draggable, 0.1f);
                break;
            case FieldValueKind::VECTOR3:
                InputOrDrag3("##Value", &value.number.x, draggable, 0.1f);
                break;
            case FieldValueKind::VECTOR4:
                InputOrDrag4("##Value", &value.number.x, draggable, 0.1f);
                break;
            case FieldValueKind::COLOR:
                ImGui::ColorEdit4("##Value", &value.number.x, CompactColorFlags(ImGui::GetContentRegionAvail().x, 4));
                break;
            case FieldValueKind::COLOR_RGB:
                ImGui::ColorEdit3("##Value", &value.number.x, CompactColorFlags(ImGui::GetContentRegionAvail().x, 3));
                break;
            case FieldValueKind::TEXTURE:
            case FieldValueKind::SOUND:
            case FieldValueKind::MODEL:
            case FieldValueKind::FLIPBOOK:
            case FieldValueKind::MODEL_ANIMATION:
            case FieldValueKind::FONT: {
                const AssetKind asset = choice.kind == FieldValueKind::SOUND ? AssetKind::Sound
                                      : choice.kind == FieldValueKind::MODEL ? AssetKind::Model
                                      : choice.kind == FieldValueKind::FLIPBOOK ? AssetKind::Flipbook
                                      : choice.kind == FieldValueKind::MODEL_ANIMATION ? AssetKind::ModelAnimation
                                      : choice.kind == FieldValueKind::FONT ? AssetKind::Font : AssetKind::Texture;
                ImGui::PushID("ValueAsset");
                MapEditorInternal::DrawAssetField("", value.text, asset);
                ImGui::PopID();
                break;
            }
            case FieldValueKind::ENUM: {
                const int current = static_cast<int>(std::round(value.number.x));
                std::string preview = std::to_string(current);
                for (const EventFieldOption &option: choice.options)
                    if (option.value == current) preview = Get(option.translationKey);
                if (choice.script)
                    for (const ScriptEnumOption &option: choice.script->enumOptions)
                        if (option.value == current) preview = option.name;

                if (SearchCombo::Begin("##Value", preview.c_str())) {
                    for (const EventFieldOption &option: choice.options)
                        if (SearchCombo::Item(Get(option.translationKey).c_str(), option.value == current))
                            value.number.x = static_cast<float>(option.value);
                    if (choice.script)
                        for (const ScriptEnumOption &option: choice.script->enumOptions)
                            if (SearchCombo::Item(option.name.c_str(), option.value == current))
                                value.number.x = static_cast<float>(option.value);
                    SearchCombo::End();
                }
                break;
            }
        }
    }

    // Which of the owner's Flipbooks, only asked when it has several (or the
    // picked one is gone). With `anyKey`, -1 is an option. Returns the one
    // picked, nullptr for any or a missing one.
    static const ComponentFlipbook *DrawFlipbookWhichRow(int &componentIndex, const ID ownerID, const char *anyKey) {
        const auto flipbooks = LevelManager::CurrentLevel().flipbooks.GetAll(ownerID);
        const int count = static_cast<int>(flipbooks.size());

        if (count > 1 || componentIndex >= count) {
            // Numbered as in the inspector, with what it plays.
            const auto label = [&](const int index) {
                if (index < 0 && anyKey != nullptr) return Get(anyKey);
                if (index < 0 || index >= count) return Get("events.field.missing_component");
                const std::string name = FlipbookSystem::CurrentName(*flipbooks[index]);
                return Get("component.flipbook") + " " + std::to_string(index + 1) + (name.empty() ? "" : " (" + name + ")");
            };

            Property(Get("events.field.which").c_str());
            if (SearchCombo::Begin("##WhichFlipbook", label(componentIndex).c_str())) {
                for (int i = anyKey != nullptr ? -1 : 0; i < count; ++i)
                    if (SearchCombo::Item(label(i).c_str(), i == componentIndex)) componentIndex = i;
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.events.flipbook_which").c_str());
        }

        // "Any" of one is that one.
        if (componentIndex < 0) return count == 1 ? flipbooks[0] : nullptr;
        return componentIndex < count ? flipbooks[componentIndex] : nullptr;
    }

    // A row of the Flipbook's list, `noneKey` for 0. Left out when there's no
    // list to pick from, unless a row that's gone is still picked.
    static void DrawFlipbookEntryRow(std::uint32_t &entryID, const ComponentFlipbook *flipbook, const char *noneKey, const char *tooltipKey) {
        const FlipbookEntry *picked = flipbook != nullptr ? FlipbookSystem::FindEntry(*flipbook, entryID) : nullptr;
        if ((flipbook == nullptr || flipbook->flipbooks.empty()) && entryID == 0) return;

        const auto label = [](const FlipbookEntry &entry) { return entry.name.empty() ? Get("component.flipbook.unnamed") : entry.name; };

        Property(Get("component.flipbook").c_str());
        const std::string preview = picked != nullptr ? label(*picked) : Get(entryID == 0 ? noneKey : "events.field.missing");
        if (SearchCombo::Begin("##FlipbookEntry", preview.c_str())) {
            if (SearchCombo::Item(Get(noneKey).c_str(), entryID == 0)) entryID = 0;
            if (flipbook != nullptr)
                for (const FlipbookEntry &entry : flipbook->flipbooks)
                    if (SearchCombo::Item((label(entry) + "##" + std::to_string(entry.id)).c_str(), entry.id == entryID)) entryID = entry.id;
            SearchCombo::End();
        }
        Tooltip(Get(tooltipKey).c_str());
    }

    // One of the Player Controller's animations: a row of the player's Flipbook.
    static void DrawPlayerAnimationRow(std::uint32_t &entryID, const ComponentFlipbook &flipbook, const std::string &key) {
        const auto label = [](const FlipbookEntry &entry) { return entry.name.empty() ? Get("component.flipbook.unnamed") : entry.name; };
        const FlipbookEntry *picked = FlipbookSystem::FindEntry(flipbook, entryID);
        const std::string preview = picked != nullptr ? label(*picked) : Get(entryID == 0 ? "component.player_controller.animation.none" : "events.field.missing");

        if (SearchCombo::Begin(LabelRow(Get("component.player_controller.animation." + key)).c_str(), preview.c_str())) {
            if (SearchCombo::Item(Get("component.player_controller.animation.none").c_str(), entryID == 0)) entryID = 0;
            for (const FlipbookEntry &entry : flipbook.flipbooks)
                if (SearchCombo::Item((label(entry) + "##" + std::to_string(entry.id)).c_str(), entry.id == entryID)) entryID = entry.id;
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.component.player_controller.animation." + key).c_str());
    }

    static void DrawFlipbookFinishedSettings(PayloadFlipbookFinished &finished, const ID ownerID) {
        const int oldIndex = finished.componentIndex;
        const ComponentFlipbook *flipbook = DrawFlipbookWhichRow(finished.componentIndex, ownerID, "events.flipbook.any");
        if (finished.componentIndex != oldIndex) finished.entryID = 0; // another list's rows
        DrawFlipbookEntryRow(finished.entryID, flipbook, "events.flipbook.any", "editor.tooltip.events.flipbook_finished_entry");

        // It would never fire.
        const FlipbookEntry *entry = flipbook != nullptr ? FlipbookSystem::FindEntry(*flipbook, finished.entryID) : nullptr;
        if (entry != nullptr && FlipbookRowLoopMode(*entry).value_or(FlipbookLoopMode::Once) != FlipbookLoopMode::Once) {
            Property("");
            WarningText(Get("events.flipbook.warning.loops").c_str());
        }
    }

    static void DrawPlayFlipbookSettings(PayloadDispatchEntityPlayFlipbook &play, const ID ownerID) {
        const int oldIndex = play.componentIndex;
        const ComponentFlipbook *flipbook = DrawFlipbookWhichRow(play.componentIndex, ownerID, nullptr);
        if (play.componentIndex != oldIndex) play.entryID = 0;
        DrawFlipbookEntryRow(play.entryID, flipbook, "events.flipbook.current", "editor.tooltip.dispatches.flipbook_entry");

        Property(Get("events.flipbook.restart").c_str());
        ImGui::Checkbox("##Restart", &play.restart);
        Tooltip(Get("editor.tooltip.dispatches.flipbook_restart").c_str());

        // Only means something with priorities to ignore.
        if ((flipbook != nullptr && flipbook->usePriority) || play.force) {
            Property(Get("events.flipbook.force").c_str());
            ImGui::Checkbox("##Force", &play.force);
            Tooltip(Get("editor.tooltip.dispatches.flipbook_force").c_str());
        }
    }

    // The same rows for a Model Animation and its clips.
    static const ComponentModelAnimation *DrawModelAnimationWhichRow(int &componentIndex, const ID ownerID, const char *anyKey) {
        const auto animations = LevelManager::CurrentLevel().modelAnimations.GetAll(ownerID);
        const int count = static_cast<int>(animations.size());

        if (count > 1 || componentIndex >= count) {
            const auto label = [&](const int index) {
                if (index < 0 && anyKey != nullptr) return Get(anyKey);
                if (index < 0 || index >= count) return Get("events.field.missing_component");
                const std::string name = ModelAnimationSystem::CurrentName(*animations[index]);
                return Get("component.model_animation") + " " + std::to_string(index + 1) + (name.empty() ? "" : " (" + name + ")");
            };

            Property(Get("events.field.which").c_str());
            if (SearchCombo::Begin("##WhichModelAnimation", label(componentIndex).c_str())) {
                for (int i = anyKey != nullptr ? -1 : 0; i < count; ++i)
                    if (SearchCombo::Item(label(i).c_str(), i == componentIndex)) componentIndex = i;
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.events.model_animation_which").c_str());
        }

        if (componentIndex < 0) return count == 1 ? animations[0] : nullptr;
        return componentIndex < count ? animations[componentIndex] : nullptr;
    }

    static void DrawModelClipEntryRow(std::uint32_t &entryID, const ComponentModelAnimation *animation, const char *noneKey, const char *tooltipKey) {
        if ((animation == nullptr || animation->clips.empty()) && entryID == 0) return;
        const ModelAnimationEntry *picked = animation != nullptr ? ModelAnimationSystem::FindEntry(*animation, entryID) : nullptr;

        Property(Get("component.model_animation.clip").c_str());
        const std::string preview = picked != nullptr ? ModelClipLabel(*picked) : Get(entryID == 0 ? noneKey : "events.field.missing");
        if (SearchCombo::Begin("##ModelClipEntry", preview.c_str())) {
            if (SearchCombo::Item(Get(noneKey).c_str(), entryID == 0)) entryID = 0;
            if (animation != nullptr)
                for (const ModelAnimationEntry &entry : animation->clips)
                    if (SearchCombo::Item((ModelClipLabel(entry) + "##" + std::to_string(entry.id)).c_str(), entry.id == entryID)) entryID = entry.id;
            SearchCombo::End();
        }
        Tooltip(Get(tooltipKey).c_str());
    }

    static void DrawModelAnimationFinishedSettings(PayloadModelAnimationFinished &finished, const ID ownerID) {
        const int oldIndex = finished.componentIndex;
        const ComponentModelAnimation *animation = DrawModelAnimationWhichRow(finished.componentIndex, ownerID, "events.flipbook.any");
        if (finished.componentIndex != oldIndex) finished.entryID = 0; // another list's rows
        DrawModelClipEntryRow(finished.entryID, animation, "events.flipbook.any", "editor.tooltip.events.flipbook_finished_entry");

        // It would never fire.
        const ModelAnimationEntry *entry = animation != nullptr ? ModelAnimationSystem::FindEntry(*animation, finished.entryID) : nullptr;
        if (entry != nullptr && ModelClipLoopMode(*animation, *entry) != FlipbookLoopMode::Once) {
            Property("");
            WarningText(Get("events.flipbook.warning.loops").c_str());
        }
    }

    static void DrawPlayModelAnimationSettings(PayloadDispatchEntityPlayModelAnimation &play, const ID ownerID) {
        const int oldIndex = play.componentIndex;
        const ComponentModelAnimation *animation = DrawModelAnimationWhichRow(play.componentIndex, ownerID, nullptr);
        if (play.componentIndex != oldIndex) play.entryID = 0;
        DrawModelClipEntryRow(play.entryID, animation, "events.flipbook.current", "editor.tooltip.dispatches.model_animation_entry");

        Property(Get("events.flipbook.restart").c_str());
        ImGui::Checkbox("##Restart", &play.restart);
        Tooltip(Get("editor.tooltip.dispatches.model_animation_restart").c_str());

        // Only means something with priorities to ignore.
        if ((animation != nullptr && animation->usePriority) || play.force) {
            Property(Get("events.flipbook.force").c_str());
            ImGui::Checkbox("##Force", &play.force);
            Tooltip(Get("editor.tooltip.dispatches.model_animation_force").c_str());
        }
    }

    constexpr std::pair<FlipbookCallTarget, const char *> kFlipbookCallTargetOptions[] = {
        {FlipbookCallTarget::SELF, "flipbook_editor.call_target.self"},
        {FlipbookCallTarget::TAGGED, "flipbook_editor.call_target.tagged"},
        {FlipbookCallTarget::EVENT_TAG, "flipbook_editor.call_target.event_tag"}
    };

    bool DrawFlipbookFrameCalls(std::vector<FlipbookFrameCall> &calls, const std::string &flipbookFile) {
        const std::vector<FlipbookFrameCall> before = calls;
        const Level &level = LevelManager::CurrentLevel();
        int toRemove = -1;

        // The entities here that play this file: what "this entity" can be.
        std::vector<std::pair<EventOwnerKind, ID> > players;
        for (const ComponentFlipbook &flipbook : level.flipbooks.components)
            if (flipbook.flipbookFileName == flipbookFile || FlipbookSystem::FindEntryByFile(flipbook, flipbookFile) != nullptr)
                players.emplace_back(EventOwnerKind::ENTITY, flipbook.ownerID);
        for (const ComponentModelAnimation &animation : level.modelAnimations.components)
            if (animation.animationFile == flipbookFile) players.emplace_back(EventOwnerKind::ENTITY, animation.ownerID);

        for (size_t i = 0; i < calls.size(); ++i) {
            FlipbookFrameCall &call = calls[i];
            ImGui::PushID(static_cast<int>(i));

            if (BeginProperties("##FrameCall")) {
                Property(Get("events.call").c_str());
                FieldWidth(WidthBeforeButtons({"x"}));
                const FlipbookCallTarget oldTarget = call.target;
                // A tag and an event tag are different lists.
                if (DrawEnumCombo("##Target", call.target, kFlipbookCallTargetOptions) && call.target != oldTarget) call.tag = NO_TAG;
                Tooltip(Get("editor.tooltip.flipbook_editor.call_target").c_str());

                ImGui::SameLine();
                if (SmallDangerButton("x")) toRemove = static_cast<int>(i);
                Tooltip(Get("editor.tooltip.events.call_remove").c_str());

                if (call.target != FlipbookCallTarget::SELF) {
                    const bool eventTag = call.target == FlipbookCallTarget::EVENT_TAG;
                    Property(Get(eventTag ? "events.link_tag" : "flipbook_editor.call_tag").c_str());
                    bool useTag = call.tag != NO_TAG;
                    if (DrawTagCombo("##Tag", call.tag, eventTag ? TagRegistry::TagKind::EVENT : TagRegistry::TagKind::NORMAL, &useTag) && !useTag)
                        call.tag = NO_TAG;
                }

                if (call.target != FlipbookCallTarget::EVENT_TAG) {
                    std::vector<std::pair<EventOwnerKind, ID> > targets = players;
                    if (call.target == FlipbookCallTarget::TAGGED) {
                        DirectCall tagged;
                        tagged.target = CallTarget::TAGGED;
                        tagged.targetTag = call.tag;
                        targets = EditorCallTargets(level, tagged, EventOwnerKind::ENTITY, INVALID_ID);
                    }
                    const std::map<std::string, int> names = CallableNames(level, targets, false);

                    Property(Get("events.call_dispatch").c_str());
                    const std::string preview = call.dispatch.empty() ? Get("events.call.pick_dispatch") : call.dispatch;
                    if (SearchCombo::Begin("##Dispatch", preview.c_str(), 0, SearchCombo::Flags_AlwaysSearch | SearchCombo::Flags_TypedText,
                                           Get("events.call.type_name").c_str())) {
                        if (SearchCombo::SubmittedText() && !SearchCombo::Text().empty()) call.dispatch = SearchCombo::Text();
                        for (const auto &[name, count] : names)
                            if (SearchCombo::Item(name.c_str(), name == call.dispatch)) call.dispatch = name;
                        if (names.empty()) ImGui::TextDisabled("%s", Get("events.call.no_names").c_str());
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.flipbook_editor.call_dispatch").c_str());

                    // Only what this level can tell; others may answer elsewhere.
                    if (!call.dispatch.empty() && !targets.empty() && !names.contains(call.dispatch)) {
                        Property("");
                        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        ImGui::TextWrapped("%s", Get("flipbook_editor.call_unanswered").c_str());
                        ImGui::PopStyleColor();
                    }
                }
                EndProperties();
            }

            ImGui::PopID();
        }

        if (toRemove >= 0) calls.erase(calls.begin() + toRemove);

        if (ImGui::Button(Get("flipbook_editor.call_add").c_str(), ImVec2(-FLT_MIN, 0.0f))) calls.emplace_back();
        Tooltip(Get("editor.tooltip.flipbook_editor.call_add").c_str());

        return calls != before;
    }

    // The Call Lua Function card: the owner's scripts (a floor's are its
    // sector's), then the function's name with a pick list of the script's
    // public functions. Problems show here; the game reports them as errors.
    static void DrawCallLuaFunctionSettings(PayloadDispatchCallLuaFunction &call, const EventOwnerKind kind, const ID ownerID) {
        Level &level = LevelManager::CurrentLevel();

        // Each attached script once, in inspector order.
        std::vector<std::string> scripts;
        const auto add = [&](const std::string &fileName) {
            if (!fileName.empty() && std::ranges::find(scripts, fileName) == scripts.end()) scripts.push_back(fileName);
        };
        if (kind == EventOwnerKind::ENTITY) {
            for (const ComponentScript *script: level.scripts.GetAll(ownerID)) add(script->fileName);
        }
        else if (const Sector *sector = level.GetSector(kind == EventOwnerKind::FLOOR ? FloorOwnerSector(ownerID) : ownerID)) {
            for (const SectorScript &script: sector->scripts) add(script.fileName);
        }

        const bool attached = std::ranges::find(scripts, call.script) != scripts.end();

        Property(Get("events.call_lua.script").c_str());
        const std::string preview = call.script.empty() ? Get("events.call_lua.no_script")
                                    : attached ? call.script : call.script + " " + Get("events.field.missing");
        if (SearchCombo::Begin("##Script", preview.c_str())) {
            for (const std::string &script: scripts)
                if (SearchCombo::Item(script.c_str(), script == call.script)) call.script = script;
            if (scripts.empty())
                ImGui::TextDisabled("%s", Get(kind == EventOwnerKind::ENTITY ? "events.call_lua.no_scripts_entity"
                                                                             : "events.call_lua.no_scripts_sector").c_str());
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.call_lua_script").c_str());

        const std::vector<std::string> *functions = call.script.empty() ? nullptr : LevelSystem::GetPublicFunctionsForScript(call.script);

        // Typed, or picked from the script's public functions.
        Property(Get("events.function_name").c_str());
        const float pickWidth = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - pickWidth - ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::InputText("##Function", &call.functionName);
        Tooltip(Get("editor.tooltip.dispatches.call_lua_function").c_str());
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        if (SearchCombo::Begin("##PickFunction", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
            if (functions != nullptr)
                for (const std::string &function: *functions)
                    if (SearchCombo::Item(function.c_str(), function == call.functionName)) call.functionName = function;
            if (functions == nullptr || functions->empty())
                ImGui::TextDisabled("%s", Get("events.call_lua.no_public_functions").c_str());
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.call_lua_pick").c_str());

        // What would go wrong in the game.
        const char *problem = nullptr;
        if (call.script.empty()) problem = "events.call_lua.warning.no_script";
        else if (!attached) problem = "events.call_lua.warning.not_attached";
        else if (call.functionName.empty()) problem = "events.call_lua.warning.no_function";
        else if (functions != nullptr && std::ranges::find(*functions, call.functionName) == functions->end())
            problem = "events.call_lua.warning.not_public";

        if (problem != nullptr) {
            Property("");
            WarningText(Get(problem).c_str());
        }
    }

    static void DrawSetFieldSettings(PayloadDispatchEntitySetField &set, const EventOwnerKind kind, const ID ownerID,
                                     const bool draggable) {
        using Set = PayloadDispatchEntitySetField;
        Level &level = LevelManager::CurrentLevel();

        // On a wall there is nothing to pick: it changes the wall's own fields.
        const bool onWall = kind == EventOwnerKind::LINE;
        if (onWall && set.component != FieldComponent::WALL) {
            set.component = FieldComponent::WALL;
            set.componentIndex = 0;
            set.field.clear();
        }

        // Nothing picked yet: start on a component the owner has (a UI entity has no Transform).
        if (!onWall && set.field.empty() && FieldComponentCount(level, ownerID, set.component) == 0) {
            for (const auto &[component, key]: kFieldComponentOptions) {
                if (FieldComponentCount(level, ownerID, component) == 0) continue;
                set.component = component;
                set.componentIndex = 0;
                break;
            }
        }

        // Component: the types the owner has, then greyed out the ones it could have.
        if (!onWall) Property(Get("events.component").c_str());
        if (!onWall && SearchCombo::Begin("##Component", Get(FieldComponentKey(set.component)).c_str())) {
            for (const auto &[component, key]: kFieldComponentOptions) {
                if (FieldComponentCount(level, ownerID, component) == 0 && component != set.component) continue;
                if (SearchCombo::Item(Get(key).c_str(), component == set.component) && component != set.component) {
                    set.component = component;
                    set.componentIndex = 0;
                    set.field.clear();
                }
                OptionTooltip(key);
            }

            const bool uiEntity = FieldComponentCount(level, ownerID, FieldComponent::UI_TRANSFORM) > 0;
            bool titled = false;
            for (const auto &[component, key]: kFieldComponentOptions) {
                if (component == set.component || !FieldComponentFits(component, uiEntity) ||
                    FieldComponentCount(level, ownerID, component) > 0) continue;
                if (!titled) SearchCombo::SeparatorText(Get("events.field.not_on_entity").c_str());
                titled = true;

                // Never picks: Enter in the search box can still press it.
                SearchCombo::Item(Get(key).c_str(), false, ImGuiSelectableFlags_Disabled);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", Get("editor.tooltip.dispatches.set_field_not_on_entity").c_str());
            }
            SearchCombo::End();
        }
        if (!onWall) Tooltip(Get("editor.tooltip.dispatches.set_field_component").c_str());

        const int count = onWall ? 1 : FieldComponentCount(level, ownerID, set.component);

        // Which one, when there is a choice (scripts: always, by file).
        if (count > 1 || set.component == FieldComponent::SCRIPT || set.componentIndex >= count) {
            Property(Get("events.field.which").c_str());
            const std::string preview = set.componentIndex < count
                ? FieldComponentLabel(level, ownerID, set.component, set.componentIndex)
                : Get("events.field.missing_component");

            if (SearchCombo::Begin("##Which", preview.c_str())) {
                for (int i = 0; i < count; ++i)
                    if (SearchCombo::Item(FieldComponentLabel(level, ownerID, set.component, i).c_str(), i == set.componentIndex) &&
                        i != set.componentIndex) {
                        set.componentIndex = i;
                        if (set.component == FieldComponent::SCRIPT) set.field.clear();
                    }
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.dispatches.set_field_which").c_str());
        }

        // Field.
        const std::vector<FieldChoice> choices = FieldChoices(level, ownerID, set.component, set.componentIndex);
        const auto picked = std::ranges::find(choices, set.field, &FieldChoice::key);

        Property(Get("events.field").c_str());
        const std::string fieldPreview = picked != choices.end() ? picked->label
                                         : set.field.empty() ? Get("events.field.none") : set.field + " " + Get("events.field.missing");
        if (SearchCombo::Begin("##Field", fieldPreview.c_str())) {
            for (const FieldChoice &choice: choices) {
                if (!SearchCombo::Item(choice.label.c_str(), choice.key == set.field) || choice.key == set.field) continue;

                set.field = choice.key;
                set.value = CurrentFieldValue(level, ownerID, set, choice);
                set.channels = ALL_FIELD_CHANNELS;

                // Keep the operation only where the new kind allows it.
                const bool numeric = IsNumericFieldKind(choice.kind);
                const bool keeps = set.operation == Set::SET ||
                                   (numeric && set.operation != Set::TOGGLE) ||
                                   (choice.kind == FieldValueKind::BOOL && set.operation == Set::TOGGLE);
                if (!keeps) set.operation = Set::SET;
            }
            if (choices.empty()) ImGui::TextDisabled("%s", Get("events.field.none_available").c_str());
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.set_field_field").c_str());

        if (picked == choices.end()) return;

        const FieldChoice &choice = *picked;
        const bool numeric = IsNumericFieldKind(choice.kind);

        // Operation.
        if (numeric || choice.kind == FieldValueKind::BOOL) {
            Property(Get("events.operation").c_str());
            if (numeric) DrawEnumCombo("##Operation", set.operation, kSetFieldNumberOperations);
            else DrawEnumCombo("##Operation", set.operation, kSetFieldBoolOperations);
            Tooltip(Get("editor.tooltip.dispatches.set_field_operation").c_str());
        }
        else set.operation = Set::SET;

        DrawFieldChannelsRow(set.channels, choice.kind);

        // Value: fixed or a variable (not for asset paths, nor Toggle).
        if (set.operation != Set::TOGGLE) {
            const bool variableAllowed = !IsAssetFieldKind(choice.kind);
            if (!variableAllowed) set.fromVariable = false;

            if (variableAllowed) {
                Property(Get("events.value_source").c_str());
                DrawEnumCombo("##Source", set.fromVariable, kFieldValueSourceOptions);
                Tooltip(Get("editor.tooltip.dispatches.set_field_source").c_str());
            }

            if (set.fromVariable) {
                Property(Get("events.variable").c_str());
                DrawEventVariableCombo("##Variable", set.variable, -FLT_MIN);
            }
            else DrawFieldValueEditor(set.value, choice, set.channels, draggable);
        }

        // Over time.
        if (numeric) {
            Property(Get("events.over_time").c_str());
            ImGui::Checkbox("##OverTime", &set.overTime);
            Tooltip(Get("editor.tooltip.dispatches.set_field_over_time").c_str());

            if (set.overTime) {
                Property(Get("events.speed").c_str());
                if (InputOrDrag("##Speed", &set.speed, draggable, 0.05f)) set.speed = std::max(0.0f, set.speed);
                Tooltip(Get("editor.tooltip.dispatches.set_field_speed").c_str());
            }
        }

        // Revert.
        Property(Get("events.revert").c_str());
        ImGui::Checkbox("##Revert", &set.revert);
        Tooltip(Get("editor.tooltip.dispatches.set_field_revert").c_str());

        if (set.revert) {
            Property(Get("events.revert_after").c_str());
            if (InputOrDrag("##RevertAfter", &set.revertAfter, draggable, 0.05f)) set.revertAfter = std::max(0.0f, set.revertAfter);
            Tooltip(Get("editor.tooltip.dispatches.set_field_revert_after").c_str());
        }
    }

    // ── Flow ───────────────────────────────────────────────────────────────

    // "After 2 s, if Keys >= 3  ->  call Door A . Open"
    static std::string FlowSentence(const Level &level, const DispatchFlow &flow, const EventOwnerKind callerKind) {
        std::string sentence = flow.wait > 0.0f
            ? Get("events.flow.sentence.after") + " " + FormatEventNumber(flow.wait) + " s"
            : Get("events.flow.sentence.next_frame");

        std::visit([&]<typename Kind>(const Kind &kind) {
            if constexpr (std::is_same_v<Kind, FlowVariable>) {
                const std::string condition = ConditionText(level, kind.condition);
                if (!condition.empty()) sentence += ", " + Get("events.flow.sentence.if") + " " + condition;
            }
            else if constexpr (std::is_same_v<Kind, FlowChance>) {
                sentence += ", " + FormatEventNumber(kind.chance) + "% " + Get("events.flow.sentence.chance");
            }
            else if constexpr (std::is_same_v<Kind, FlowHasTag>) {
                sentence += ", " + Get("events.flow.sentence.if") + " " +
                        Get(kind.instigator ? "events.flow.has_tag.who.instigator" : "events.flow.has_tag.who.self") + " " +
                        Get(kind.has ? "events.flow.sentence.has_tag" : "events.flow.sentence.lacks_tag") + " " +
                        TagRegistry::GetName(kind.tag).value_or("?");
            }
        }, flow.condition);

        sentence += "  ->  " + Get("events.flow.sentence.call") + " " + CallText(level, flow.call, callerKind, "events.call.instigator.relay");
        return sentence;
    }

    // Property rows of one flow step.
    static void DrawFlowStepRows(DispatchFlow &flow, const EventOwnerKind kind, const ID ownerID) {
        Property(Get("events.flow.wait").c_str());
        if (ImGui::DragFloat("##Wait", &flow.wait, 0.01f, 0.0f, 0.0f, "%.2f s")) flow.wait = std::max(0.0f, flow.wait);
        Tooltip(Get("editor.tooltip.dispatches.flow_wait").c_str());

        Property(Get("events.flow.condition").c_str());
        if (SearchCombo::Begin("##FlowCondition", Get(std::visit([](const auto &c) {
            return std::decay_t<decltype(c)>::translationKey;
        }, flow.condition)).c_str())) {
            ForEachPayloadType<FlowCondition>([&]<typename Kind>(std::type_identity<Kind>) {
                const bool selected = std::holds_alternative<Kind>(flow.condition);
                if (SearchCombo::Item(Get(Kind::translationKey).c_str(), selected) && !selected) flow.condition = Kind{};
                OptionTooltip(Kind::translationKey);
            });
            SearchCombo::End();
        }
        Tooltip(Get("editor.tooltip.dispatches.flow_condition").c_str());

        if (auto *variable = std::get_if<FlowVariable>(&flow.condition)) DrawConditionFields(variable->condition);
        else if (auto *chance = std::get_if<FlowChance>(&flow.condition)) {
            Property(Get("events.chance").c_str());
            ImGui::SliderFloat("##FlowChance", &chance->chance, 0.0f, 100.0f, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
            Tooltip(Get("editor.tooltip.dispatches.flow_chance").c_str());
        }
        else if (auto *hasTag = std::get_if<FlowHasTag>(&flow.condition)) {
            Property(Get("events.flow.has_tag.who").c_str());
            DrawEnumCombo("##FlowTagWho", hasTag->instigator, kFlowTagWhoOptions);
            Tooltip(Get("editor.tooltip.dispatches.flow_has_tag_who").c_str());

            Property(Get("events.flow.has_tag.has").c_str());
            DrawEnumCombo("##FlowTagHas", hasTag->has, kFlowTagHasOptions);

            Property(Get("events.tag").c_str());
            DrawTagCombo("##FlowTag", hasTag->tag, TagRegistry::TagKind::NORMAL);
            Tooltip(Get("editor.tooltip.dispatches.flow_has_tag").c_str());
        }

        DrawDirectCallRows(flow.call, kind, ownerID, "events.call.instigator.relay");
    }

    // "after 2 s, cooldown 3 s every 2 calls"; empty when it runs right away.
    static std::string DispatchTimingText(const Dispatch &dispatch) {
        std::string text;
        if (dispatch.delay > 0.0f)
            AddSummaryPart(text, Get("dispatches.timing.after") + " " + FormatEventNumber(dispatch.delay) + " s");

        if (dispatch.cooldown > 0.0f) {
            std::string cooldown = Get("dispatches.timing.cooldown") + " " + FormatEventNumber(dispatch.cooldown) + " s";
            if (dispatch.cooldownTriggers > 1)
                cooldown += " " + Get("dispatches.timing.every") + " " + std::to_string(dispatch.cooldownTriggers) + " " +
                            Get("events.header.calls");
            AddSummaryPart(text, cooldown);
        }
        return text;
    }

    // Delay and cooldown.
    static void DrawDispatchTiming(Dispatch &dispatch) {
        if (!EntrySummaryRow("dispatches.timing", DispatchTimingText(dispatch), "dispatches.timing.none",
                             "editor.tooltip.dispatches.timing")) return;

        if (BeginProperties("##Timing")) {
            Property(Get("events.delay").c_str());
            if (ImGui::DragFloat("##Delay", &dispatch.delay, 0.01f, 0.0f, 0.0f, "%.2f s"))
                dispatch.delay = std::max(0.0f, dispatch.delay);
            Tooltip(Get("editor.tooltip.dispatches.delay").c_str());

            Property(Get("events.cooldown").c_str());
            if (ImGui::DragFloat("##Cooldown", &dispatch.cooldown, 0.01f, 0.0f, 0.0f, "%.2f s"))
                dispatch.cooldown = std::max(0.0f, dispatch.cooldown);
            Tooltip(Get("editor.tooltip.dispatches.cooldown").c_str());

            Property(Get("events.cooldown_triggers").c_str());
            ImGui::BeginDisabled(dispatch.cooldown <= 0.0f);
            if (ImGui::DragInt("##CooldownTriggers", &dispatch.cooldownTriggers))
                dispatch.cooldownTriggers = std::max(1, dispatch.cooldownTriggers);
            ImGui::EndDisabled();
            Tooltip(Get("editor.tooltip.dispatches.cooldown_triggers").c_str());
            EndProperties();
        }
        ImGui::TreePop();
    }

    // The dispatch's flow ("Then"): each step as a sentence that opens to its
    // wait, condition and call.
    static void DrawDispatchFlows(Dispatch &dispatch, const EventOwnerKind kind, const ID ownerID) {
        const Level &level = LevelManager::CurrentLevel();

        EntryGroup("dispatches.group.then", "editor.tooltip.dispatches.flow");

        ImGui::PushID("Flow");
        const RowFolds folds;
        int toRemove = -1;

        for (size_t i = 0; i < dispatch.flows.size(); ++i) {
            DispatchFlow &flow = dispatch.flows[i];
            ImGui::PushID(static_cast<int>(i));

            bool remove = false;
            const CallAnswer answer = AnswerTo(level, flow.call, kind, ownerID);
            const bool open = EntryRow(FlowSentence(level, flow, kind), answer.text, answer.problem, folds, i,
                                       "editor.tooltip.dispatches.flow_remove", remove);
            if (remove) toRemove = static_cast<int>(i);

            if (open && BeginProperties("##Step")) {
                DrawFlowStepRows(flow, kind, ownerID);
                EndProperties();
            }
            if (open) ImGui::TreePop();

            ImGui::PopID();
        }

        if (toRemove >= 0) {
            folds.Removed(static_cast<size_t>(toRemove), dispatch.flows.size());
            dispatch.flows.erase(dispatch.flows.begin() + toRemove);
        }

        if (ImGui::Button(Get("events.flow.add").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
            dispatch.flows.emplace_back();
            folds.Set(dispatch.flows.size() - 1, true);
        }
        Tooltip(Get("editor.tooltip.dispatches.flow_add").c_str());
        ImGui::PopID();
    }

    bool DrawMessageTemplateCombo(const char *id, MessageTemplateID &messageTemplate, const bool levelOption) {
        const bool level = levelOption && messageTemplate == LEVEL_MESSAGE_TEMPLATE;
        const MessageTemplate *current = MessageTemplates::Find(messageTemplate);
        const std::string preview = level ? Get("events.message_template.level")
                                    : current != nullptr ? current->name : Get("events.message_template.missing");

        bool changed = false;
        const auto item = [&](const std::string &name, const MessageTemplateID value) {
            ImGui::PushID(static_cast<int>(value));
            if (SearchCombo::Item(name.c_str(), value == messageTemplate)) {
                messageTemplate = value;
                changed = true;
            }
            ImGui::PopID();
        };

        if (SearchCombo::Begin(id, preview.c_str())) {
            if (levelOption) item(Get("events.message_template.level"), LEVEL_MESSAGE_TEMPLATE);
            for (const MessageTemplate &entry: MessageTemplates::All()) item(entry.name, entry.id);
            SearchCombo::End();
        }
        return changed;
    }

    // The template a message uses, and its own duration and colour when they
    // are ticked: Show Message and the locked message of doors and lifts.
    static void DrawMessageLookRows(MessageTemplateID &messageTemplate, bool &overrideDuration, float &duration,
                                    bool &overrideColor, Vector3 &color, const bool draggable) {
        Property(Get("events.message_template").c_str());
        DrawMessageTemplateCombo("##MessageTemplate", messageTemplate, true);
        Tooltip(Get("editor.tooltip.dispatches.message_template").c_str());

        const auto overrideBox = [](const char *id, bool &on, const char *tooltipKey) {
            ImGui::Checkbox(id, &on);
            Tooltip(Get(tooltipKey).c_str());
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            if (!on) ImGui::TextDisabled("%s", Get("events.message_template.from_template").c_str());
            else ImGui::SetNextItemWidth(-FLT_MIN);
            return on;
        };

        Property(Get("events.duration").c_str());
        if (overrideBox("##OverrideDuration", overrideDuration, "editor.tooltip.dispatches.message_override_duration") &&
            InputOrDrag("##MessageDuration", &duration, draggable, 0.05f))
            duration = std::max(0.0f, duration);

        Property(Get("events.color").c_str());
        if (overrideBox("##OverrideColor", overrideColor, "editor.tooltip.dispatches.message_override_color"))
            ImGui::ColorEdit3("##MessageColor", &color.x, CompactColorFlags(ImGui::GetContentRegionAvail().x, 3));
    }

    static void DrawDispatchesEditor(std::vector<Dispatch> &dispatches, const EventOwnerKind kind, const ID ownerID,
                                     const bool draggable) {
        Level &level = LevelManager::CurrentLevel();
        int dispatchToRemove = -1;

        // Each object keeps its own open cards.
        ImGui::PushID(static_cast<int>(kind));
        ImGui::PushID(static_cast<int>(ownerID));
        const RowFolds folds;
        const bool onlyOne = dispatches.size() == 1;

        for (size_t i = 0; i < dispatches.size(); ++i) {
            Dispatch &dispatch = dispatches[i];
            ImGui::PushID(static_cast<int>(i));

            std::optional<SectorPresetMark> presetMark;
            if (presetMarks.active && i < presetMarks.dispatchKeys.size())
                presetMark.emplace("dispatches/" + presetMarks.dispatchKeys[i], SECTOR_PRESET_EVENTS);

            const std::string header = DispatchHeader(dispatch, "###dispatch");

            bool deleteClicked = false;
            // Seen from the closed card too.
            const bool problem = std::ranges::any_of(dispatch.flows, [&](const DispatchFlow &flow) {
                return AnswerTo(level, flow.call, kind, ownerID).problem;
            });
            if (BeginEntryCard("##DispatchCard") && ListCardHeader(header, folds, i, onlyOne, problem, deleteClicked)) {
                // What it does...
                EntryGroup("dispatches.group.do");
                if (BeginProperties("##Type")) {
                    Property(Get("events.type").c_str());
                    DrawPayloadTypeCombo(dispatch.payload, kind, ownerID);
                    EndProperties();
                }

                // ...then what only this type has.
                const bool hasSettings = std::visit([]<typename Payload>(const Payload &) {
                    return !std::is_same_v<Payload, PayloadDispatchEntityDestroy> &&
                           !std::is_same_v<Payload, PayloadDispatchEntityDisable> &&
                           !std::is_same_v<Payload, PayloadDispatchEntityEnable> &&
                           !std::is_same_v<Payload, PayloadDispatchPause> &&
                           !std::is_same_v<Payload, PayloadDispatchResume> &&
                           !std::is_same_v<Payload, PayloadDispatchQuit> &&
                           !std::is_same_v<Payload, PayloadDispatchClearSavedStates>;
                }, dispatch.payload) && (!std::holds_alternative<PayloadDispatchEntityStopFlipbook>(dispatch.payload) ||
                                         HasFlipbookChoice(std::get<PayloadDispatchEntityStopFlipbook>(dispatch.payload).componentIndex, 0, ownerID)) &&
                                        (!std::holds_alternative<PayloadDispatchEntityStopModelAnimation>(dispatch.payload) ||
                                         HasModelAnimationChoice(std::get<PayloadDispatchEntityStopModelAnimation>(dispatch.payload).componentIndex, 0, ownerID));

                if (hasSettings) {
                    JoinNextProperties();
                    if (BeginProperties("##Settings")) {
                        std::visit([&]<typename Payload>(Payload &payload) {
                            if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetColor>) {
                                Property(Get("events.color").c_str());
                                ImGui::ColorEdit3("##Color", &payload.color.x,
                                                  CompactColorFlags(ImGui::GetContentRegionAvail().x, 3));

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 0.05f))
                                    payload.speed = std::max(0.0f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.color_speed").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveFloorToCeiling> ||
                                               std::is_same_v<Payload, PayloadDispatchSectorMoveCeilingToFloor>) {
                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                Property(Get("events.gap").c_str());
                                if (InputOrDrag("##Gap", &payload.gap, draggable, 0.1f))
                                    payload.gap = std::max(0.0f, payload.gap);
                                Tooltip(Get("editor.tooltip.dispatches.gap").c_str());

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 0.1f))
                                    payload.speed = std::max(0.01f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.move_speed").c_str());

                                Property(Get("events.collision").c_str());
                                DrawEnumCombo("##Collision", payload.collisionType, kSectorCollisionOptions);
                                Tooltip(Get("editor.tooltip.dispatches.collision").c_str());
                            }
                            else if constexpr (std::is_base_of_v<TeleportSettings, Payload>) {
                                // Who: the entities standing in this sector.
                                if constexpr (std::is_same_v<Payload, PayloadDispatchSectorTeleportInside>) {
                                    DrawTagFilterFields(payload.filter);
                                    DrawFloorIndexRow(payload.insideFloor, ownerID, true, "events.teleport.inside_floor");
                                    Tooltip(Get("editor.tooltip.dispatches.teleport_inside_floor").c_str());
                                }

                                // Where to. A prefab has no level objects to pick.
                                const bool inPrefab = EditingPrefab();
                                Property(Get("events.teleport.to").c_str());
                                if (SearchCombo::Begin("##TeleportTo", Get(EnumOptionKey(payload.target, kTeleportTargetOptions)).c_str())) {
                                    for (const auto &[option, key]: kTeleportTargetOptions) {
                                        if (inPrefab && option != TeleportTarget::COORDINATES) continue;
                                        if (SearchCombo::Item(Get(key).c_str(), option == payload.target) && option != payload.target) {
                                            payload.target = option;
                                            payload.targetID = INVALID_ID;
                                            payload.floorIndex = 0;
                                            if (option != TeleportTarget::ENTITY && payload.facing == TeleportFacing::TARGET)
                                                payload.facing = TeleportFacing::KEEP;
                                        }
                                        OptionTooltip(key);
                                    }
                                    SearchCombo::End();
                                }
                                Tooltip(Get("editor.tooltip.dispatches.teleport_to").c_str());

                                if (payload.target == TeleportTarget::COORDINATES) {
                                    Property(Get("events.position").c_str());
                                    InputOrDrag3("##Position", &payload.position.x, draggable);
                                } else if (payload.target == TeleportTarget::ENTITY) {
                                    Property(Get("events.teleport.entity").c_str());
                                    DrawLevelObjectPicker("##TeleportEntity", EventOwnerKind::ENTITY, payload.targetID,
                                                          "editor.tooltip.dispatches.teleport_entity");
                                } else {
                                    Property(Get("events.teleport.sector").c_str());
                                    DrawLevelObjectPicker("##TeleportSector", EventOwnerKind::SECTOR, payload.targetID,
                                                          "editor.tooltip.dispatches.teleport_sector");

                                    // Its floors, bottom first.
                                    const Sector *sector = level.GetSector(payload.targetID);
                                    const int floorCount = sector ? static_cast<int>(sector->floors.size()) : 1;
                                    payload.floorIndex = std::clamp(payload.floorIndex, 0, std::max(0, floorCount - 1));

                                    const auto floorLabel = [](const int index) {
                                        return Get("events.floor") + " " + std::to_string(index + 1);
                                    };

                                    Property(Get("events.teleport.floor").c_str());
                                    ImGui::BeginDisabled(floorCount <= 1);
                                    if (SearchCombo::Begin("##TeleportFloor", floorLabel(payload.floorIndex).c_str())) {
                                        for (int f = 0; f < floorCount; ++f) {
                                            ImGui::PushID(f);
                                            if (SearchCombo::Item(floorLabel(f).c_str(), f == payload.floorIndex)) payload.floorIndex = f;
                                            ImGui::PopID();
                                        }
                                        SearchCombo::End();
                                    }
                                    ImGui::EndDisabled();
                                    Tooltip(Get("editor.tooltip.dispatches.teleport_floor").c_str());
                                }

                                // Which way it faces after.
                                Property(Get("events.teleport.facing").c_str());
                                if (SearchCombo::Begin("##TeleportFacing", Get(EnumOptionKey(payload.facing, kTeleportFacingOptions)).c_str())) {
                                    for (const auto &[option, key]: kTeleportFacingOptions) {
                                        if (option == TeleportFacing::TARGET && payload.target != TeleportTarget::ENTITY) continue;
                                        if (SearchCombo::Item(Get(key).c_str(), option == payload.facing)) payload.facing = option;
                                        OptionTooltip(key);
                                    }
                                    SearchCombo::End();
                                }
                                Tooltip(Get("editor.tooltip.dispatches.teleport_facing").c_str());

                                if (payload.facing == TeleportFacing::SET) {
                                    // Euler angles kept between frames, re-read when the
                                    // quaternion was changed elsewhere (as in the
                                    // Transform inspector), so dragging doesn't jump.
                                    static std::pair<ID, size_t> eulerOwner = {INVALID_ID, 0};
                                    static Vector3 euler = {0.0f, 0.0f, 0.0f};

                                    const Quaternion shown = Quaternion::FromEulerDegrees(euler.x, euler.y, euler.z);
                                    const Quaternion actual = payload.rotation.Normalized();
                                    const float dot = shown.x * actual.x + shown.y * actual.y + shown.z * actual.z + shown.w * actual.w;

                                    if (eulerOwner != std::pair{ownerID, i} || std::abs(dot) < 0.99999f) {
                                        eulerOwner = {ownerID, i};
                                        euler = actual.ToEulerDegrees();
                                    }

                                    Property(Get("events.rotation").c_str());
                                    if (InputOrDrag3("##Rotation", &euler.x, draggable))
                                        payload.rotation = Quaternion::FromEulerDegrees(euler.x, euler.y, euler.z);
                                }

                                Property(Get("events.teleport.stop_velocity").c_str());
                                ImGui::Checkbox("##StopVelocity", &payload.stopVelocity);
                                Tooltip(Get("editor.tooltip.dispatches.teleport_stop_velocity").c_str());

                                DrawAssetRow("events.teleport.sound", payload.sound, AssetKind::Sound, "editor.tooltip.dispatches.teleport_sound");

                                // Fills what Coordinates / Set use from the entity as it stands now.
                                if (kind == EventOwnerKind::ENTITY &&
                                    (payload.target == TeleportTarget::COORDINATES || payload.facing == TeleportFacing::SET)) {
                                    const ComponentTransform *transform = level.transforms.Get(ownerID);
                                    Property("");
                                    ImGui::BeginDisabled(transform == nullptr);
                                    if (ImGui::Button(Get("events.use_entity").c_str(), ImVec2(-FLT_MIN, 0.0f)) && transform != nullptr) {
                                        if (payload.target == TeleportTarget::COORDINATES) payload.position = transform->position;
                                        if (payload.facing == TeleportFacing::SET) payload.rotation = transform->rotation.Normalized();
                                    }
                                    ImGui::EndDisabled();
                                    Tooltip(Get("editor.tooltip.dispatches.use_entity").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityCallFunction>) {
                                Property(Get("events.function_name").c_str());
                                ImGui::InputText("##Function", &payload.functionName);
                                Tooltip(Get("editor.tooltip.dispatches.function_name").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchCallLuaFunction>) {
                                DrawCallLuaFunctionSettings(payload, kind, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPathfinder>) {
                                // A prefab has no level objects to pick.
                                const bool inPrefab = EditingPrefab();
                                Property(Get("events.pathfinder.action").c_str());
                                if (SearchCombo::Begin("##PathfinderAction", Get(EnumOptionKey(payload.action, kPathfinderActionOptions)).c_str())) {
                                    for (const auto &[option, key]: kPathfinderActionOptions) {
                                        if (inPrefab && (option == PathfinderAction::GO_TO_SECTOR || option == PathfinderAction::FOLLOW_ENTITY)) continue;
                                        if (SearchCombo::Item(Get(key).c_str(), option == payload.action) && option != payload.action) {
                                            payload.action = option;
                                            payload.targetID = INVALID_ID;
                                            payload.floorIndex = 0;
                                        }
                                        OptionTooltip(key);
                                    }
                                    SearchCombo::End();
                                }
                                Tooltip(Get("editor.tooltip.dispatches.pathfinder_action").c_str());

                                switch (payload.action) {
                                    case PathfinderAction::GO_TO_COORDINATES: {
                                        Property(Get("events.position").c_str());
                                        InputOrDrag3("##Position", &payload.position.x, draggable);

                                        const ComponentTransform *transform = level.transforms.Get(ownerID);
                                        Property("");
                                        ImGui::BeginDisabled(transform == nullptr);
                                        if (ImGui::Button(Get("events.use_entity").c_str(), ImVec2(-FLT_MIN, 0.0f)) && transform != nullptr)
                                            payload.position = transform->position;
                                        ImGui::EndDisabled();
                                        Tooltip(Get("editor.tooltip.dispatches.pathfinder_use_entity").c_str());
                                        break;
                                    }
                                    case PathfinderAction::GO_TO_SECTOR: {
                                        Property(Get("events.teleport.sector").c_str());
                                        DrawLevelObjectPicker("##PathfinderSector", EventOwnerKind::SECTOR, payload.targetID,
                                                              "editor.tooltip.dispatches.pathfinder_sector");

                                        const Sector *sector = level.GetSector(payload.targetID);
                                        const int floorCount = sector ? static_cast<int>(sector->floors.size()) : 1;
                                        payload.floorIndex = std::clamp(payload.floorIndex, 0, std::max(0, floorCount - 1));
                                        ImGui::BeginDisabled(floorCount <= 1);
                                        DrawFloorIndexRow(payload.floorIndex, payload.targetID, false);
                                        ImGui::EndDisabled();
                                        break;
                                    }
                                    case PathfinderAction::FOLLOW_ENTITY:
                                    case PathfinderAction::FOLLOW_INSTIGATOR:
                                        if (payload.action == PathfinderAction::FOLLOW_ENTITY) {
                                            Property(Get("events.teleport.entity").c_str());
                                            DrawLevelObjectPicker("##PathfinderEntity", EventOwnerKind::ENTITY, payload.targetID,
                                                                  "editor.tooltip.dispatches.pathfinder_entity", ownerID);
                                            if (payload.targetID == ownerID) payload.targetID = INVALID_ID; // can't follow itself
                                        }

                                        Property(Get("events.offset").c_str());
                                        InputOrDrag3("##Offset", &payload.offset.x, draggable);
                                        Tooltip(Get("editor.tooltip.dispatches.pathfinder_offset").c_str());
                                        break;
                                    case PathfinderAction::PAUSE:
                                        Property(Get("events.pathfinder.seconds").c_str());
                                        if (InputOrDrag("##Seconds", &payload.seconds, draggable, 0.05f))
                                            payload.seconds = std::max(0.0f, payload.seconds);
                                        break;
                                    case PathfinderAction::STOP:
                                    case PathfinderAction::RESUME:
                                    case PathfinderAction::PICK_NEW_DIRECTION:
                                        break;
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMonsterAI>) {
                                const bool inPrefab = EditingPrefab();
                                Property(Get("events.pathfinder.action").c_str());
                                if (SearchCombo::Begin("##MonsterAction", Get(EnumOptionKey(payload.action, kMonsterAIActionOptions)).c_str())) {
                                    for (const auto &[option, key]: kMonsterAIActionOptions) {
                                        if (inPrefab && option == MonsterAIAction::WAKE_ON_ENTITY) continue;
                                        if (SearchCombo::Item(Get(key).c_str(), option == payload.action) && option != payload.action) {
                                            payload.action = option;
                                            payload.targetID = INVALID_ID;
                                        }
                                        OptionTooltip(key);
                                    }
                                    SearchCombo::End();
                                }
                                Tooltip(Get("editor.tooltip.dispatches.monster_ai_action").c_str());

                                if (payload.action == MonsterAIAction::WAKE_ON_ENTITY) {
                                    Property(Get("events.teleport.entity").c_str());
                                    DrawLevelObjectPicker("##MonsterEntity", EventOwnerKind::ENTITY, payload.targetID, nullptr, ownerID);
                                    if (payload.targetID == ownerID) payload.targetID = INVALID_ID; // can't chase itself
                                }
                                else if (payload.action == MonsterAIAction::HURT) {
                                    Property(Get("events.monster_ai.damage").c_str());
                                    InputOrDrag("##MonsterDamage", &payload.damage, draggable);
                                    payload.damage = std::max(payload.damage, 0.0f);
                                    Tooltip(Get("editor.tooltip.dispatches.monster_ai_damage").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPlayModelAnimation>) {
                                DrawPlayModelAnimationSettings(payload, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityStopModelAnimation>) {
                                DrawModelAnimationWhichRow(payload.componentIndex, ownerID, nullptr);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPlayFlipbook>) {
                                DrawPlayFlipbookSettings(payload, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityStopFlipbook>) {
                                DrawFlipbookWhichRow(payload.componentIndex, ownerID, nullptr);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchNoiseAlert>) {
                                Property(Get("events.noise.target").c_str());
                                DrawEnumCombo("##NoiseTarget", payload.target, kNoiseTargetOptions);
                                Tooltip(Get("editor.tooltip.dispatches.noise_target").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchChangeVariable>) {
                                Property(Get("events.variable").c_str());
                                DrawEventVariableCombo("##Variable", payload.variable, -FLT_MIN, false, true);
                                Tooltip(Get("editor.tooltip.dispatches.variable").c_str());

                                Property(Get("events.operation").c_str());
                                DrawEnumCombo("##Operation", payload.operation, kVariableOperationOptions);
                                Tooltip(Get("editor.tooltip.dispatches.operation").c_str());

                                Property(Get("events.value").c_str());
                                InputOrDrag("##Value", &payload.value, draggable, 0.1f);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetTexture>) {
                                Property(Get("events.wall_piece").c_str());
                                DrawEnumCombo("##Piece", payload.piece, kWallPieceOptions);

                                DrawAssetRow("events.texture", payload.texture, AssetKind::Texture, "editor.tooltip.dispatches.line_texture");
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetCollision>) {
                                Property(Get("events.toggle").c_str());
                                DrawEnumCombo("##Mode", payload.mode, kToggleModeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.line_collision").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchLinedefSetEnabled>) {
                                Property(Get("events.toggle").c_str());
                                DrawEnumCombo("##Mode", payload.mode, kToggleModeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.linedef_enabled").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveToHeight>) {
                                Property(Get("events.surface").c_str());
                                DrawEnumCombo("##Surface", payload.ceiling, kSurfaceSingleOptions);

                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                Property(Get("events.height_mode").c_str());
                                DrawEnumCombo("##Mode", payload.mode, kHeightModeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.height_mode").c_str());

                                Property(Get(payload.mode == SectorHeightMode::ABSOLUTE_HEIGHT ? "events.height" : "events.offset").c_str());
                                InputOrDrag("##Height", &payload.height, draggable, 0.1f);

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 0.1f))
                                    payload.speed = std::max(0.01f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.move_speed").c_str());

                                Property(Get("events.collision").c_str());
                                DrawEnumCombo("##Collision", payload.collisionType, kSectorCollisionOptions);
                                Tooltip(Get("editor.tooltip.dispatches.collision").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor>) {
                                using Door = PayloadDispatchSectorDoor;

                                // Close types reopen to where they started, so
                                // only these use the open heights.
                                const bool usesOpenHeights = payload.type != Door::CLOSE_WAIT_OPEN && payload.type != Door::CLOSE_STAY;
                                const bool opens = payload.type != Door::CLOSE_STAY;
                                const bool closes = payload.type != Door::OPEN_STAY;
                                const bool cycles = payload.type == Door::OPEN_WAIT_CLOSE || payload.type == Door::CLOSE_WAIT_OPEN;

                                Property(Get("events.door.type").c_str());
                                DrawEnumCombo("##Type", payload.type, kDoorTypeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.door_type").c_str());

                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                if (usesOpenHeights) {
                                    Property(Get("events.door.open_mode").c_str());
                                    DrawEnumCombo("##OpenMode", payload.openMode, kDoorOpenModeOptions);

                                    if (payload.openMode == Door::FIXED_HEIGHT) {
                                        Property(Get("events.door.open_height").c_str());
                                        InputOrDrag("##OpenHeight", &payload.openHeight, draggable, 0.1f);
                                    }
                                    else {
                                        Property(Get("events.door.lip").c_str());
                                        InputOrDrag("##Lip", &payload.lip, draggable, 0.1f);
                                        Tooltip(Get("editor.tooltip.dispatches.door_lip").c_str());
                                    }
                                }

                                Property(Get("events.door.split").c_str());
                                ImGui::Checkbox("##Split", &payload.split);
                                Tooltip(Get("editor.tooltip.dispatches.door_split").c_str());

                                if (payload.split && usesOpenHeights) {
                                    Property(Get("events.door.floor_open_mode").c_str());
                                    DrawEnumCombo("##FloorOpenMode", payload.floorOpenMode, kDoorFloorOpenModeOptions);

                                    if (payload.floorOpenMode == Door::FIXED_FLOOR_HEIGHT) {
                                        Property(Get("events.door.floor_open_height").c_str());
                                        InputOrDrag("##FloorOpenHeight", &payload.floorOpenHeight, draggable, 0.1f);
                                    }
                                    else {
                                        Property(Get("events.door.floor_lip").c_str());
                                        InputOrDrag("##FloorLip", &payload.floorLip, draggable, 0.1f);
                                        Tooltip(Get("editor.tooltip.dispatches.door_floor_lip").c_str());
                                    }
                                }

                                if (opens) {
                                    Property(Get("events.door.open_speed").c_str());
                                    if (InputOrDrag("##OpenSpeed", &payload.openSpeed, draggable, 0.1f))
                                        payload.openSpeed = std::max(0.01f, payload.openSpeed);
                                }

                                if (closes) {
                                    Property(Get("events.door.close_speed").c_str());
                                    if (InputOrDrag("##CloseSpeed", &payload.closeSpeed, draggable, 0.1f))
                                        payload.closeSpeed = std::max(0.01f, payload.closeSpeed);
                                }

                                if (cycles) {
                                    Property(Get("events.door.wait").c_str());
                                    if (InputOrDrag("##Wait", &payload.wait, draggable, 0.1f))
                                        payload.wait = std::max(0.0f, payload.wait);
                                    Tooltip(Get("editor.tooltip.dispatches.door_wait").c_str());
                                }

                                if (closes) {
                                    Property(Get("events.door.close_collision").c_str());
                                    DrawEnumCombo("##Collision", payload.closeCollision, kSectorCollisionOptions);
                                    Tooltip(Get("editor.tooltip.dispatches.door_collision").c_str());
                                }

                                if (cycles) {
                                    Property(Get("events.door.retrigger").c_str());
                                    if (payload.type == Door::CLOSE_WAIT_OPEN)
                                        DrawEnumCombo("##Retrigger", payload.retrigger, kDoorCloseFirstRetriggerOptions);
                                    else
                                        DrawEnumCombo("##Retrigger", payload.retrigger, kDoorRetriggerOptions);
                                    Tooltip(Get("editor.tooltip.dispatches.door_retrigger").c_str());
                                }

                                if (opens)
                                    DrawAssetRow("events.door.open_sound", payload.openSound, AssetKind::Sound, "editor.tooltip.dispatches.door_open_sound");

                                if (closes)
                                    DrawAssetRow("events.door.close_sound", payload.closeSound, AssetKind::Sound, "editor.tooltip.dispatches.door_close_sound");

                                Property(Get("events.gain").c_str());
                                if (InputOrDrag("##Gain", &payload.soundGain, draggable, 0.01f))
                                    payload.soundGain = std::max(0.0f, payload.soundGain);

                                Property(Get("events.pitch").c_str());
                                if (InputOrDrag("##Pitch", &payload.soundPitch, draggable, 0.01f))
                                    payload.soundPitch = std::max(0.01f, payload.soundPitch);

                                Property(Get("events.door.locked").c_str());
                                ImGui::Checkbox("##Locked", &payload.locked);
                                Tooltip(Get("editor.tooltip.dispatches.door_locked").c_str());

                                if (payload.locked) {
                                    Property(Get("events.door.required_tag").c_str());
                                    DrawTagCombo("##RequiredTag", payload.requiredTag, TagRegistry::TagKind::NORMAL);
                                    Tooltip(Get("editor.tooltip.dispatches.door_required_tag").c_str());
                                }

                                Property(Get("events.door.locked_by_state").c_str());
                                ImGui::Checkbox("##LockedByState", &payload.lockedByState);
                                Tooltip(Get("editor.tooltip.dispatches.door_locked_by_state").c_str());

                                // What a locked-out try plays, for either kind of lock.
                                if (payload.locked || payload.lockedByState) {
                                    DrawAssetRow("events.door.locked_sound", payload.lockedSound, AssetKind::Sound, "editor.tooltip.dispatches.door_locked_sound");

                                    Property(Get("events.door.locked_message").c_str());
                                    ImGui::InputText("##LockedMessage", &payload.lockedMessage);
                                    Tooltip(Get("editor.tooltip.dispatches.door_locked_message").c_str());

                                    DrawMessageLookRows(payload.lockedMessageTemplate, payload.overrideLockedDuration, payload.lockedMessageDuration,
                                                        payload.overrideLockedColor, payload.lockedMessageColor, draggable);
                                }

                                Property(Get("events.door.pathfinders_can_open").c_str());
                                ImGui::Checkbox("##PathfindersCanOpen", &payload.pathfindersCanOpen);
                                Tooltip(Get("editor.tooltip.dispatches.door_pathfinders_can_open").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLift>) {
                                using Lift = PayloadDispatchSectorLift;

                                const bool usesLow = payload.type != Lift::UP_WAIT_DOWN;
                                const bool usesHigh = payload.type != Lift::DOWN_WAIT_UP;

                                Property(Get("events.lift.type").c_str());
                                DrawEnumCombo("##Type", payload.type, kLiftTypeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.lift_type").c_str());

                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                if (usesLow) {
                                    Property(Get("events.lift.low_mode").c_str());
                                    DrawEnumCombo("##LowMode", payload.lowMode, kLiftLowModeOptions);

                                    if (payload.lowMode == Lift::FIXED_LOW) {
                                        Property(Get("events.lift.low_height").c_str());
                                        InputOrDrag("##LowHeight", &payload.lowHeight, draggable, 0.1f);
                                    }
                                    else {
                                        Property(Get("events.lift.low_lip").c_str());
                                        InputOrDrag("##LowLip", &payload.lowLip, draggable, 0.1f);
                                        Tooltip(Get("editor.tooltip.dispatches.lift_low_lip").c_str());
                                    }
                                }

                                if (usesHigh) {
                                    Property(Get("events.lift.high_mode").c_str());
                                    DrawEnumCombo("##HighMode", payload.highMode, kLiftHighModeOptions);

                                    if (payload.highMode == Lift::FIXED_HIGH) {
                                        Property(Get("events.lift.high_height").c_str());
                                        InputOrDrag("##HighHeight", &payload.highHeight, draggable, 0.1f);
                                    }
                                    else {
                                        Property(Get("events.lift.high_lip").c_str());
                                        InputOrDrag("##HighLip", &payload.highLip, draggable, 0.1f);
                                        Tooltip(Get("editor.tooltip.dispatches.lift_high_lip").c_str());
                                    }
                                }

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 0.1f))
                                    payload.speed = std::max(0.01f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.move_speed").c_str());

                                Property(Get("events.door.wait").c_str());
                                if (InputOrDrag("##Wait", &payload.wait, draggable, 0.1f))
                                    payload.wait = std::max(0.0f, payload.wait);
                                Tooltip(Get("editor.tooltip.dispatches.lift_wait").c_str());

                                Property(Get("events.lift.collision").c_str());
                                DrawEnumCombo("##Collision", payload.collision, kSectorCollisionOptions);
                                Tooltip(Get("editor.tooltip.dispatches.lift_collision").c_str());

                                if (payload.type != Lift::PERPETUAL) {
                                    Property(Get("events.door.retrigger").c_str());
                                    DrawEnumCombo("##Retrigger", payload.retrigger, kLiftRetriggerOptions);
                                    Tooltip(Get("editor.tooltip.dispatches.lift_retrigger").c_str());
                                }

                                DrawAssetRow("events.lift.start_sound", payload.startSound, AssetKind::Sound, "editor.tooltip.dispatches.lift_start_sound");
                                DrawAssetRow("events.lift.stop_sound", payload.stopSound, AssetKind::Sound, "editor.tooltip.dispatches.lift_stop_sound");

                                Property(Get("events.gain").c_str());
                                if (InputOrDrag("##Gain", &payload.soundGain, draggable, 0.01f))
                                    payload.soundGain = std::max(0.0f, payload.soundGain);

                                Property(Get("events.pitch").c_str());
                                if (InputOrDrag("##Pitch", &payload.soundPitch, draggable, 0.01f))
                                    payload.soundPitch = std::max(0.01f, payload.soundPitch);

                                Property(Get("events.door.locked").c_str());
                                ImGui::Checkbox("##Locked", &payload.locked);
                                Tooltip(Get("editor.tooltip.dispatches.lift_locked").c_str());

                                if (payload.locked) {
                                    Property(Get("events.door.required_tag").c_str());
                                    DrawTagCombo("##RequiredTag", payload.requiredTag, TagRegistry::TagKind::NORMAL);
                                    Tooltip(Get("editor.tooltip.dispatches.door_required_tag").c_str());

                                    DrawAssetRow("events.door.locked_sound", payload.lockedSound, AssetKind::Sound, "editor.tooltip.dispatches.door_locked_sound");

                                    Property(Get("events.door.locked_message").c_str());
                                    ImGui::InputText("##LockedMessage", &payload.lockedMessage);
                                    Tooltip(Get("editor.tooltip.dispatches.door_locked_message").c_str());

                                    DrawMessageLookRows(payload.lockedMessageTemplate, payload.overrideLockedDuration, payload.lockedMessageDuration,
                                                        payload.overrideLockedColor, payload.lockedMessageColor, draggable);
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorRaiseStairs>) {
                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                Property(Get("events.stairs.step_height").c_str());
                                InputOrDrag("##StepHeight", &payload.stepHeight, draggable, 0.1f);
                                Tooltip(Get("editor.tooltip.dispatches.stairs_step_height").c_str());

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 0.1f))
                                    payload.speed = std::max(0.01f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.move_speed").c_str());

                                Property(Get("events.stairs.ignore_texture").c_str());
                                ImGui::Checkbox("##IgnoreTexture", &payload.ignoreTexture);
                                Tooltip(Get("editor.tooltip.dispatches.stairs_ignore_texture").c_str());

                                Property(Get("events.collision").c_str());
                                DrawEnumCombo("##Collision", payload.collision, kSectorCollisionOptions);
                                Tooltip(Get("editor.tooltip.dispatches.collision").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLightEffect>) {
                                using Effect = PayloadDispatchSectorLightEffect;

                                Property(Get("events.light_effect.type").c_str());
                                DrawEnumCombo("##Type", payload.type, kLightEffectTypeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.light_effect_type").c_str());

                                if (payload.type != Effect::NONE) {
                                    Property(Get("events.light_effect.dim_mode").c_str());
                                    DrawEnumCombo("##DimMode", payload.dimMode, kLightDimModeOptions);
                                    Tooltip(Get("editor.tooltip.dispatches.light_effect_dim_mode").c_str());

                                    if (payload.dimMode == Effect::COLOR) {
                                        // 0-255 like the sector inspector's light.
                                        float color[3] = {payload.dimLight.x / 255.0f, payload.dimLight.y / 255.0f, payload.dimLight.z / 255.0f};
                                        Property(Get("events.light_effect.dim_light").c_str());
                                        if (ImGui::ColorEdit3("##DimLight", color, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float |
                                                              CompactColorFlags(ImGui::GetContentRegionAvail().x, 3)))
                                            payload.dimLight = {color[0] * 255.0f, color[1] * 255.0f, color[2] * 255.0f};
                                    }

                                    if (payload.type == Effect::STROBE || payload.type == Effect::FLICKER) {
                                        const bool flicker = payload.type == Effect::FLICKER;

                                        Property(Get(flicker ? "events.light_effect.bright_time_max" : "events.light_effect.bright_time").c_str());
                                        if (InputOrDrag("##BrightTime", &payload.brightTime, draggable, 0.01f))
                                            payload.brightTime = std::max(0.01f, payload.brightTime);

                                        Property(Get(flicker ? "events.light_effect.dim_time_max" : "events.light_effect.dim_time").c_str());
                                        if (InputOrDrag("##DimTime", &payload.dimTime, draggable, 0.01f))
                                            payload.dimTime = std::max(0.01f, payload.dimTime);
                                    }

                                    if (payload.type == Effect::GLOW) {
                                        Property(Get("events.speed").c_str());
                                        if (InputOrDrag("##Speed", &payload.speed, draggable, 1.0f))
                                            payload.speed = std::max(0.01f, payload.speed);
                                        Tooltip(Get("editor.tooltip.dispatches.light_speed").c_str());
                                    }

                                    if (payload.type == Effect::FIRE_FLICKER) {
                                        Property(Get("events.light_effect.interval").c_str());
                                        if (InputOrDrag("##Interval", &payload.interval, draggable, 0.01f))
                                            payload.interval = std::max(0.01f, payload.interval);
                                    }

                                    Property(Get("events.light_effect.sync").c_str());
                                    ImGui::Checkbox("##Sync", &payload.sync);
                                    Tooltip(Get("editor.tooltip.dispatches.light_effect_sync").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetField>) {
                                DrawSetFieldSettings(payload, kind, ownerID, draggable);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorStopMovement>) {
                                Property(Get("events.surface").c_str());
                                DrawEnumCombo("##Surface", payload.surface, kSurfaceOptions);

                                DrawOtherFloorRow(payload.floorIndex, ownerID);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetLight>) {
                                Property(Get("events.set_light.mode").c_str());
                                DrawEnumCombo("##LightMode", payload.mode, kSetLightModeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.set_light_mode").c_str());

                                if (payload.mode == PayloadDispatchSectorSetLight::COLOR) {
                                    // 0-255 like the sector inspector's light.
                                    float color[3] = {payload.light.x / 255.0f, payload.light.y / 255.0f, payload.light.z / 255.0f};
                                    Property(Get("events.light").c_str());
                                    if (ImGui::ColorEdit3("##Light", color, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float |
                                                       CompactColorFlags(ImGui::GetContentRegionAvail().x, 3)))
                                        payload.light = {color[0] * 255.0f, color[1] * 255.0f, color[2] * 255.0f};
                                }

                                Property(Get("events.speed").c_str());
                                if (InputOrDrag("##Speed", &payload.speed, draggable, 1.0f))
                                    payload.speed = std::max(0.0f, payload.speed);
                                Tooltip(Get("editor.tooltip.dispatches.light_speed").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetTexture>) {
                                Property(Get("events.surface").c_str());
                                DrawEnumCombo("##Surface", payload.surface, kSurfaceOptions);

                                DrawOtherFloorRow(payload.floorIndex, ownerID);

                                DrawAssetRow("events.texture", payload.texture, AssetKind::Texture, "editor.tooltip.dispatches.sector_texture");
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchChangeTag>) {
                                Property(Get("events.operation").c_str());
                                DrawEnumCombo("##Operation", payload.remove, kTagOperationOptions);

                                Property(Get("events.tag").c_str());
                                DrawTagCombo("##Tag", payload.tag, TagRegistry::TagKind::NORMAL);
                                Tooltip(Get("editor.tooltip.dispatches.change_tag").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityChangeVelocity>) {
                                Property(Get("events.velocity_mode").c_str());
                                DrawEnumCombo("##Mode", payload.set, kVelocityModeOptions);

                                Property(Get("events.velocity").c_str());
                                InputOrDrag3("##Velocity", &payload.velocity.x, draggable);
                                Tooltip(Get("editor.tooltip.dispatches.velocity").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMoveTo>) {
                                Property(Get("events.position").c_str());
                                InputOrDrag3("##Position", &payload.position.x, draggable);

                                Property(Get("events.relative").c_str());
                                ImGui::Checkbox("##Relative", &payload.relative);
                                Tooltip(Get("editor.tooltip.dispatches.move_relative").c_str());

                                Property(Get("events.move_timing").c_str());
                                DrawEnumCombo("##Timing", payload.useDuration, kMoveTimingOptions);

                                if (payload.useDuration) {
                                    Property(Get("events.duration").c_str());
                                    if (InputOrDrag("##Duration", &payload.duration, draggable, 0.05f))
                                        payload.duration = std::max(0.0f, payload.duration);
                                }
                                else {
                                    Property(Get("events.speed").c_str());
                                    if (InputOrDrag("##Speed", &payload.speed, draggable, 0.1f))
                                        payload.speed = std::max(0.01f, payload.speed);
                                }

                                Property(Get("events.rotate").c_str());
                                ImGui::Checkbox("##Rotate", &payload.rotate);

                                if (payload.rotate) {
                                    Property(Get("events.rotation").c_str());
                                    InputOrDrag3("##Rotation", &payload.rotation.x, draggable);
                                }

                                const ComponentTransform *transform = level.transforms.Get(ownerID);
                                Property("");
                                ImGui::BeginDisabled(transform == nullptr);
                                if (ImGui::Button(Get("events.use_entity").c_str(), ImVec2(-FLT_MIN, 0.0f)) && transform != nullptr) {
                                    payload.position = transform->position;
                                    payload.relative = false;
                                    payload.rotation = transform->rotation.Normalized().ToEulerDegrees();
                                }
                                ImGui::EndDisabled();
                                Tooltip(Get("editor.tooltip.dispatches.use_entity").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetComponent>) {
                                Property(Get("events.component").c_str());
                                DrawEnumCombo("##Component", payload.component, kToggleableComponentOptions);
                                Tooltip(Get("editor.tooltip.dispatches.component").c_str());

                                Property(Get("events.toggle").c_str());
                                DrawEnumCombo("##Mode", payload.mode, kToggleModeOptions);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchEmitParticles>) {
                                DrawAssetRow("events.prefab", payload.prefab, AssetKind::Prefab, "editor.tooltip.dispatches.emit_prefab");

                                Property(Get("events.emit_count").c_str());
                                ImGui::DragInt("##EmitCount", &payload.count);
                                payload.count = std::max(payload.count, 0);
                                Tooltip(Get("editor.tooltip.dispatches.emit_count").c_str());

                                Property(Get("events.offset").c_str());
                                InputOrDrag3("##Offset", &payload.offset.x, draggable);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSpawnPrefab>) {
                                DrawAssetRow("events.prefab", payload.prefab, AssetKind::Prefab, "editor.tooltip.dispatches.prefab");

                                Property(Get("events.world_position").c_str());
                                ImGui::Checkbox("##WorldPosition", &payload.worldPosition);
                                Tooltip(Get("editor.tooltip.dispatches.world_position").c_str());

                                Property(Get(payload.worldPosition ? "events.position" : "events.offset").c_str());
                                InputOrDrag3("##Offset", &payload.offset.x, draggable);

                                Property(Get("events.rotation").c_str());
                                InputOrDrag3("##Rotation", &payload.rotation.x, draggable);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchPlaySound>) {
                                DrawAssetRow("events.sound", payload.sound, AssetKind::Sound, "editor.tooltip.dispatches.sound");

                                Property(Get("events.gain").c_str());
                                if (InputOrDrag("##Gain", &payload.gain, draggable, 0.01f))
                                    payload.gain = std::max(0.0f, payload.gain);

                                Property(Get("events.pitch").c_str());
                                if (InputOrDrag("##Pitch", &payload.pitch, draggable, 0.01f))
                                    payload.pitch = std::max(0.01f, payload.pitch);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchShowMessage>) {
                                Property(Get("events.text").c_str());
                                ImGui::InputText("##Text", &payload.text);

                                DrawMessageLookRows(payload.messageTemplate, payload.overrideDuration, payload.duration,
                                                    payload.overrideColor, payload.color, draggable);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchRelay>) {
                                Property(Get("events.relay_mode").c_str());
                                DrawEnumCombo("##RelayMode", payload.direct, kRelayModeOptions);
                                Tooltip(Get("editor.tooltip.dispatches.relay_mode").c_str());

                                if (payload.direct) DrawDirectCallRows(payload.call, kind, ownerID, "events.call.instigator.relay");
                                else {
                                    Property(Get("events.target_tag").c_str());
                                    DrawTagCombo("##Target", payload.target, TagRegistry::TagKind::EVENT);
                                    Tooltip(Get("editor.tooltip.dispatches.relay").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchResetEvent>) {
                                Property(Get("events.target_tag").c_str());
                                DrawTagCombo("##Target", payload.target, TagRegistry::TagKind::EVENT);
                                Tooltip(Get("editor.tooltip.dispatches.reset_event").c_str());
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchLoadLevel>) {
                                DrawLevelNameRow(payload.levelName, payload.nextLevel);
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSaveGame> ||
                                               std::is_same_v<Payload, PayloadDispatchLoadGame>) {
                                Property(Get("events.save_slot").c_str());
                                ImGui::InputText("##Slot", &payload.slot);
                                Tooltip(Get("editor.tooltip.dispatches.save_slot").c_str());

                                if constexpr (std::is_same_v<Payload, PayloadDispatchSaveGame>) {
                                    Property(Get("events.save_title").c_str());
                                    ImGui::InputText("##Title", &payload.title);
                                    Tooltip(Get("editor.tooltip.dispatches.save_title").c_str());
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchMusic>) {
                                Property(Get("events.music.action").c_str());
                                DrawEnumCombo("##Action", payload.action, kMusicActionOptions);
                                Tooltip(Get("editor.tooltip.dispatches.music_action").c_str());

                                if (payload.action == PayloadDispatchMusic::SWITCH_TO_TRACK) {
                                    // The tracks of the level this card is in (World Settings > Music).
                                    const std::vector<std::string> &tracks = level.worldSettings.music.tracks;
                                    const auto trackLabel = [&](const int index) {
                                        const std::string number = std::to_string(index + 1);
                                        if (index < 0 || index >= static_cast<int>(tracks.size()))
                                            return number + ": " + Get("events.music.no_track");
                                        return number + ": " + std::filesystem::path(tracks[index]).stem().string();
                                    };

                                    Property(Get("events.music.track").c_str());
                                    if (SearchCombo::Begin("##Track", trackLabel(payload.track).c_str())) {
                                        for (int t = 0; t < static_cast<int>(tracks.size()); ++t)
                                            if (SearchCombo::Item(trackLabel(t).c_str(), t == payload.track)) payload.track = t;
                                        if (tracks.empty()) ImGui::TextDisabled("%s", Get("events.music.no_tracks").c_str());
                                        SearchCombo::End();
                                    }
                                    Tooltip(Get("editor.tooltip.dispatches.music_track").c_str());
                                }

                                if (payload.action == PayloadDispatchMusic::SET_VOLUME) {
                                    Property(Get("events.music.volume").c_str());
                                    if (InputOrDrag("##Volume", &payload.volume, draggable, 0.01f))
                                        payload.volume = std::max(0.0f, payload.volume);
                                }
                            }
                            else if constexpr (std::is_same_v<Payload, PayloadDispatchSetUIText>) {
                                Property(Get("events.ui_text_part").c_str());
                                DrawEnumCombo("##Part", payload.part, kUITextPartOptions);
                                Tooltip(Get("editor.tooltip.dispatches.ui_text_part").c_str());

                                Property(Get("events.text").c_str());
                                ImGui::InputTextMultiline("##Text", &payload.text,
                                                          ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 3.0f));
                                Tooltip(Get("editor.tooltip.dispatches.set_ui_text").c_str());
                            }
                        }, dispatch.payload);

                        EndProperties();
                    }

                    // Too wide for the value column, so under the table.
                    if (auto *setSprite = std::get_if<PayloadDispatchEntitySetSprite>(&dispatch.payload)) {
                        ImGui::TextUnformatted(Get("events.sprite_textures").c_str());
                        Tooltip(Get("editor.tooltip.dispatches.sprite_textures").c_str());
                        DrawDirectionalTextureSlots(setSprite->textures, SIDECOUNT_45);
                    }
                }

                // ...what runs it, when, and what follows.
                EntryGroup("dispatches.group.called_by");
                if (BeginProperties("##CalledBy")) {
                    Property(Get("events.dispatch_name").c_str());
                    ImGui::InputTextWithHint("##Name", Get("events.dispatch_name.hint").c_str(), &dispatch.name);
                    Tooltip(Get("editor.tooltip.dispatches.name").c_str());

                    Property(Get("events.link_tag").c_str());
                    DrawTagCombo("##LinkTag", dispatch.tagId, TagRegistry::TagKind::EVENT, &dispatch.useTag);
                    Tooltip(Get("editor.tooltip.dispatches.link_tag").c_str());
                    EndProperties();
                }
                DrawDispatchTiming(dispatch);
                DrawDispatchFlows(dispatch, kind, ownerID);
            }
            EndEntryCard();
            presetMark.reset();

            if (deleteClicked) dispatchToRemove = static_cast<int>(i);

            ImGui::PopID();
        }

        if (dispatchToRemove >= 0) {
            folds.Removed(static_cast<size_t>(dispatchToRemove), dispatches.size());
            dispatches.erase(dispatches.begin() + dispatchToRemove);
        }

        const size_t countBefore = dispatches.size();
        DrawAddEntryCombo("dispatches.add_placeholder", dispatches, kind, ownerID);
        if (dispatches.size() > countBefore) folds.Set(dispatches.size() - 1, true);

        ImGui::PopID();
        ImGui::PopID();
    }

    // The Events and Dispatches sections, placed right under Tags. An entity
    // wraps each in its prefab field instead (see the entity inspector).
    static void DrawEventSections(std::vector<Event> &events, std::vector<Dispatch> &dispatches,
                                  const EventOwnerKind kind, const ID ownerID, const bool draggable) {
        if (InspectorSection(Get("events.title"), "Events", static_cast<int>(events.size()), false)) {
            ImGui::PushID("Events");
            DrawEventsEditor(events, kind, ownerID);
            ImGui::PopID();
        }

        if (InspectorSection(Get("dispatches.title"), "Dispatches", static_cast<int>(dispatches.size()), false)) {
            ImGui::PushID("Dispatches");
            DrawDispatchesEditor(dispatches, kind, ownerID, draggable);
            ImGui::PopID();
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Script attachment body — shared by the entity Script panel and the
    //  sector inspector's Scripts section
    // ─────────────────────────────────────────────────────────────────────────
    // Everything about one attached script except removing it (each caller
    // owns that): file picker, enabled flag, compile error and public
    // variables. Takes the owner-agnostic
    // ScriptAttachmentData so entity and sector scripts get the exact same
    // controls. `ownerLabel` ("entity 4", "sector 2") only shows up in log
    // messages. Callers must have pushed an ID unique to this attachment.
    // `showEnabled` is off where the component header already has the
    // Enabled checkbox (the entity inspector).
    static void DrawScriptAttachmentFields(ScriptAttachmentData &script, const std::string &ownerLabel,
                                           const bool showEnabled = true) {
        {
            PrefabField prefabField("fileName");
            if (MapEditorInternal::DrawAssetField(Get("component.script.file_name").c_str(), script.fileName, AssetKind::Script)) {
                LevelSystem::ReconcileScriptPublicValues(script, ownerLabel);
            }
            Tooltip(Get("editor.tooltip.component.script.file").c_str());
        }

        if (showEnabled) {
            PrefabField prefabField("enabled");
            CheckboxRow(Get("component.script.enabled").c_str(), &script.enabled);
        }

        RowLabel("");
        if (ImGui::SmallButton(Get("component.script.refresh_fields").c_str())) {
            LevelSystem::ReconcileScriptPublicValues(script, ownerLabel);
        }

        if (!script.fileName.empty()) {
            ImGui::SameLine();

            // fileName is the Assets-relative path without its extension.
            if (ImGui::SmallButton(Get("component.script.open_file").c_str()))
                MapEditorInternal::assetBrowser.RequestOpenScript(AssetBrowser::FromAssetReference(script.fileName, AssetKind::Script));
            Tooltip(Get("editor.tooltip.component.script.open_file").c_str());
        }

        // Syntax/compile error in the file itself (never runs the script).
        // Runtime errors still go to the in-game console.
        if (const std::string *loadError = LevelSystem::GetScriptLoadError(script.fileName)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.35f, 1.0f));
            ImGui::TextWrapped("Script error: %s", loadError->c_str());
            ImGui::PopStyleColor();
        }

        const std::vector<ScriptPublicField> *fields =
                LevelSystem::GetPublicFieldsForScript(script.fileName);

        if (fields == nullptr) {
            if (!script.fileName.empty()) {
                ImGui::TextDisabled("Script not found or has no public fields.");
            }
            return;
        }

        if (!fields->empty()) BeginSection(Get("component.script.public_variables").c_str());

        // Drop values for fields the script no longer declares (e.g. after
        // editing it while this inspector is open).
        std::erase_if(script.publicValues, [fields](const auto &entry) {
            return std::ranges::none_of(*fields, [&entry](const ScriptPublicField &field) {
                return field.name == entry.first;
            });
        });

        for (const ScriptPublicField &field: *fields) {
            auto valueIt = script.publicValues.find(field.name);

            if (valueIt == script.publicValues.end()) {
                script.publicValues[field.name] = field.defaultValue;
                valueIt = script.publicValues.find(field.name);
            }

            PrefabField prefabField("publicValues/" + field.name);
            DrawScriptField(field, valueIt->second);
        }

        EndSection();
    }

    // A surface's Sky tick and, while it's on, the projection beneath it.
    static void DrawSurfaceSkyRows(SurfaceSky &sky) {
        Property("");
        ImGui::Checkbox(Get("surface.sky").c_str(), &sky.enabled);
        Tooltip(Get("editor.tooltip.surface.sky").c_str());

        if (!sky.enabled) return;

        const SurfaceSkyProjectionInfo *selected = FindSurfaceSkyProjection(sky.projection);
        if (selected == nullptr) selected = &SURFACE_SKY_PROJECTIONS[0];

        Property(Get("surface.sky_projection").c_str());
        FieldWidth(ImGui::GetContentRegionAvail().x);

        if (SearchCombo::Begin("##SkyProjection", Get(selected->labelKey).c_str())) {
            for (const SurfaceSkyProjectionInfo &projection : SURFACE_SKY_PROJECTIONS) {
                if (SearchCombo::Item(Get(projection.labelKey).c_str(), projection.projection == sky.projection))
                    sky.projection = projection.projection;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get(projection.tooltipKey).c_str());
            }

            SearchCombo::End();
        }

        Tooltip(Get(selected->tooltipKey).c_str());
    }

    // One floor or ceiling of a sector floor: its frames (each with its own
    // offset, scale, flips and color), then sky and slope.
    static void DrawSectorSurface(const char *id, const char *textureTooltipKey, SectorSurface &surface,
                                  const bool draggable, const bool showSlope = true) {
        TextureBlock(id, surface.texture, textureTooltipKey, draggable, [&] {
            DrawSurfaceSkyRows(surface.sky);

            if (!showSlope) return;

            // Direction, strength, Reset on one row.
            const char *slopeDirections[] = {"+X", "-X", "+Z", "-Z"};
            int slopeDirection = static_cast<int>(surface.slopeDirection);

            Property(Get("inspector.slope").c_str());
            FieldWidth(64.0f);
            if (SearchCombo::Combo("##SlopeDirection", &slopeDirection, slopeDirections, IM_ARRAYSIZE(slopeDirections)))
                surface.slopeDirection = static_cast<SlopeDirection>(slopeDirection);
            Tooltip(Get("sector.slope_direction").c_str());

            ImGui::SameLine();
            FieldWidth(WidthBeforeReset());
            InputOrDrag("##SlopeStrength", &surface.slopeStrength, draggable, .1f);
            Tooltip(Get("sector.slope_strength").c_str());

            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            if (ResetIconButton("##slope")) {
                surface.slopeDirection = PLUS_X;
                surface.slopeStrength = 0.0f;
            }
        });
    }

    // A sector's scripts: one card per script, then Add Script. Shared by
    // the sector inspector and the sector preset editor.
    static void DrawSectorScriptsBody(Sector &sector, const std::string &scriptOwnerLabel) {
        ScriptInstanceID scriptToRemove = INVALID_SCRIPT_INSTANCE_ID;

        for (SectorScript &script: sector.scripts) {
            // std::to_string, not a truncating cast - instance IDs are 64-bit.
            ImGui::PushID(std::to_string(script.instanceID).c_str());

            const std::string displayName = script.fileName.empty()
                ? std::string("Script (unassigned)")
                : std::filesystem::path(script.fileName).filename().string();

            // "###script" keeps the header's ID (and open/closed state)
            // stable while the visible text changes with the file name.
            const std::string headerLabel = (script.enabled ? displayName : displayName + " (disabled)") + "###script";

            bool removeClicked = false;
            if (BeginEntryCard("##ScriptCard") && EntryCardHeader(headerLabel, removeClicked))
                DrawScriptAttachmentFields(script, scriptOwnerLabel);
            EndEntryCard();

            if (removeClicked) scriptToRemove = script.instanceID;

            ImGui::PopID();
        }

        if (scriptToRemove != INVALID_SCRIPT_INSTANCE_ID) sector.RemoveScript(scriptToRemove);

        if (sector.scripts.empty()) ImGui::TextDisabled("%s", Get("sector.no_scripts").c_str());

        // Same as entities: adds an unassigned script; the file is picked
        // from the row it creates.
        if (ImGui::Button(Get("sector.add_script").c_str(), ImVec2(-FLT_MIN, 0.0f))) sector.AddScript();

        Tooltip(Get("editor.tooltip.sector.add_script").c_str());
    }

    // Every .sectorpreset under Assets, as references, sorted.
    static std::vector<std::string> ScanSectorPresets() {
        std::vector<std::string> found;
        const std::filesystem::path root = ProjectManager::GetAssetsPath();
        for (const std::filesystem::path& file : *AssetFileIndex::Files(root)) {
            if (file.extension() != SectorPreset::kExtension) continue;
            found.push_back(file.lexically_relative(root).generic_string());
        }

        std::ranges::sort(found);
        return found;
    }

    // Linked sectors: which preset, its Open / Revert All / Apply All /
    // Unlink, and each override with its own Revert and Apply.
    static void DrawSectorPresetBar(const Sector &sector, const int floor, MakeDoorRequest *request) {
        using Action = MakeDoorRequest::PresetAction;
        const SectorPresetLink &link = SectorPreset::LinkOf(sector, floor);
        const bool loaded = SectorPreset::Get(link.preset) != nullptr;

        const auto ask = [request, floor](const Action action, const std::string &unit = {}) {
            if (request == nullptr) return;
            request->presetAction = action;
            request->presetUnit = unit;
            request->presetFloor = floor;
        };

        ImGui::PushID("SectorPresetBar");

        ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::OverrideText());
        ImGui::TextUnformatted((Get("sector_preset.linked") + ": " + std::filesystem::path(link.preset).stem().string()).c_str());
        ImGui::PopStyleColor();
        Tooltip(link.preset.c_str());

        if (!loaded) WarningText(Get("sector_preset.missing").c_str());

        const bool hasChanges = !link.overrides.empty() || !link.added.empty();

        ImGui::BeginDisabled(!loaded);
        if (ImGui::SmallButton(Get("sector_preset.open").c_str())) OpenSectorPresetEditor(link.preset);
        Tooltip(Get("editor.tooltip.sector_preset.open").c_str());

        ImGui::BeginDisabled(!hasChanges);
        ImGui::SameLine();
        if (ImGui::SmallButton(Get("sector_preset.revert_all").c_str())) ask(Action::RevertAll);
        Tooltip(Get("editor.tooltip.sector_preset.revert_all").c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(Get("sector_preset.apply_all").c_str())) ask(Action::ApplyAll);
        Tooltip(Get("editor.tooltip.sector_preset.apply_all").c_str());
        ImGui::EndDisabled();
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::SmallButton(Get("sector_preset.unlink").c_str())) ask(Action::Unlink);
        Tooltip(Get("editor.tooltip.sector_preset.unlink").c_str());

        if (hasChanges && loaded) {
            const int count = static_cast<int>(link.overrides.size() + link.added.size());
            const std::string header = Get("sector_preset.overrides") + " (" + std::to_string(count) + ")###overrides";

            if (ImGui::TreeNode(header.c_str())) {
                const std::string revertLabel = Get("sector_preset.revert");
                const std::string applyLabel = Get("sector_preset.apply_to_preset");
                const float buttonsWidth = ImGui::CalcTextSize(revertLabel.c_str()).x + ImGui::CalcTextSize(applyLabel.c_str()).x +
                                           ImGui::GetStyle().FramePadding.x * 4.0f + ImGui::GetStyle().ItemSpacing.x;

                const auto row = [&](const std::string &unit, const bool added) {
                    ImGui::PushID(unit.c_str());
                    ImGui::AlignTextToFramePadding();
                    const std::string text = DescribePresetUnit(unit) + (added ? " " + Get("sector_preset.added") : "");
                    ImGui::TextUnformatted(text.c_str());
                    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - buttonsWidth));
                    if (ImGui::SmallButton(revertLabel.c_str())) ask(Action::RevertUnit, unit);
                    Tooltip(Get(added ? "editor.tooltip.sector_preset.remove_added" : "editor.tooltip.sector_preset.revert").c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton(applyLabel.c_str())) ask(Action::ApplyUnit, unit);
                    Tooltip(Get(added ? "editor.tooltip.sector_preset.add_to_preset" : "editor.tooltip.sector_preset.apply_to_preset").c_str());
                    ImGui::PopID();
                };

                for (const std::string &unit : link.overrides) row(unit, false);
                for (const std::string &unit : link.added) row(unit, true);

                ImGui::TreePop();
            }
        }

        ImGui::Separator();
        ImGui::PopID();
    }

    static void AskApplyPreset(MakeDoorRequest &request, const std::string &reference, const int floor) {
        request.presetAction = MakeDoorRequest::PresetAction::Apply;
        request.presetReference = reference;
        request.presetFloor = floor;
    }

    // A .sectorpreset dropped on the item just drawn is applied to `floor`.
    static void AcceptSectorPresetDrop(MakeDoorRequest &request, const int floor) {
        if (!ImGui::BeginDragDropTarget()) return;
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::SectorPreset)))
            AskApplyPreset(request, AssetBrowser::ToAssetReference(static_cast<const char *>(payload->Data), AssetKind::SectorPreset), floor);
        ImGui::EndDragDropTarget();
    }

    // The ⋮ menu's preset items: the Apply Preset list and Save as Preset.
    // Returns true when Save as Preset was picked: the caller passes that on
    // to DrawSavePresetPopup once the menu is drawn.
    static bool DrawSectorPresetMenuItems(const Sector &sector, const int floor, MakeDoorRequest &request) {
        const bool onFloor = floor != SectorPreset::kWholeSector;

        // Scanned each time the list opens, so new files show up.
        static std::vector<std::string> presets;
        static std::string search;

        ImGui::SetNextWindowSizeConstraints(ImVec2(180.0f, 0.0f), ImVec2(FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * 20.0f));
        const bool listOpen = ImGui::BeginMenu(Get("sector_preset.apply").c_str());
        if (!listOpen) Tooltip(Get(onFloor ? "editor.tooltip.sector_preset.apply_floor" : "editor.tooltip.sector_preset.apply").c_str());

        if (listOpen) {
            if (ImGui::IsWindowAppearing()) {
                presets = ScanSectorPresets();
                search.clear();
            }
            if (presets.empty()) ImGui::TextDisabled("%s", Get("sector_preset.none_found").c_str());

            const std::string needle = SearchCombo::ListSearchBox("##PresetSearch", search, presets.size());

            for (const std::string &reference : presets) {
                const std::string name = std::filesystem::path(reference).stem().string();
                if (!SearchCombo::ListMatches(name, needle)) continue;

                const bool current = reference == SectorPreset::LinkOf(sector, floor).preset;
                if (ImGui::MenuItem((name + "##" + reference).c_str(), nullptr, current)) AskApplyPreset(request, reference, floor);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", reference.c_str());
            }

            ImGui::EndMenu();
        }

        return MenuAction(Get("sector_preset.save_as"),
                          onFloor ? "editor.tooltip.sector_preset.save_as_floor" : "editor.tooltip.sector_preset.save_as");
    }

    // Save as Preset's name and parts. Called every frame, at one ID level.
    static void DrawSavePresetPopup(const Sector &sector, const int floor, MakeDoorRequest &request, const bool openNow) {
        using Action = MakeDoorRequest::PresetAction;

        static char presetName[128] = "";
        static std::uint32_t presetParts = SECTOR_PRESET_EVENTS | SECTOR_PRESET_TAGS;

        if (openNow) {
            const std::string initial = sector.name.empty() ? Get("sector_preset.default_name") : sector.name;
            std::strncpy(presetName, initial.c_str(), sizeof(presetName) - 1);
            presetName[sizeof(presetName) - 1] = '\0';
            ImGui::OpenPopup("save_sector_preset");
        }

        ImGui::SetNextWindowSize(ImVec2(300.0f, 0.0f));
        if (ImGui::BeginPopup("save_sector_preset")) {
            if (BeginProperties("##SavePreset")) {
                Property(Get("sector_preset.name").c_str());
                ImGui::InputText("##PresetName", presetName, sizeof(presetName));
                Tooltip(Get("editor.tooltip.sector_preset.name").c_str());
                EndProperties();
            }

            ImGui::TextUnformatted(Get("sector_preset.what_to_save").c_str());
            for (const SectorPresetPart part : SectorPreset::kAllParts) {
                if (SectorPreset::PartsFor(floor, part) == 0) continue; // a floor has no light or scripts
                bool on = (presetParts & part) != 0;
                if (ImGui::Checkbox(Get(SectorPreset::PartNameKey(part)).c_str(), &on)) {
                    if (on) presetParts |= part;
                    else presetParts &= ~static_cast<std::uint32_t>(part);
                }
            }

            std::string name = presetName;
            while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
            while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());

            const bool badName = name.find_first_of("\\/:*?\"<>|") != std::string::npos || name == "." || name == "..";
            const std::string reference = "Presets/" + name + std::string(SectorPreset::kExtension);

            ImGui::Spacing();
            ImGui::TextDisabled("Assets/%s", reference.c_str());

            std::error_code ec;
            if (badName) WarningText(Get("sector_preset.bad_name").c_str());
            else if (!name.empty() && std::filesystem::exists(ProjectManager::GetAssetsPath() / reference, ec))
                WarningText(Get("sector_preset.replaces").c_str());

            const std::uint32_t parts = SectorPreset::PartsFor(floor, presetParts);
            if (parts == 0) WarningText(Get("sector_preset.nothing_ticked").c_str());

            if (const int cleared = SectorPreset::CountForeignReferences(sector, floor, parts); cleared > 0)
                WarningText((Get("sector_preset.references_cleared") + " " + std::to_string(cleared)).c_str());

            ImGui::BeginDisabled(name.empty() || badName || parts == 0);
            if (ImGui::Button(Get("sector_preset.save_confirm").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
                request.presetAction = Action::SaveAs;
                request.presetReference = reference;
                request.presetParts = parts;
                request.presetFloor = floor;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();

            ImGui::EndPopup();
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Sector Editor
    // ─────────────────────────────────────────────────────────────────────────
    // ── Inspector focus (3D right-click on a floor, ceiling or wall piece) ──
    namespace {
        enum class SurfaceFocusKind { None, Sector, Wall };

        struct SurfaceFocus {
            SurfaceFocusKind kind = SurfaceFocusKind::None;
            ID objectID = INVALID_ID;
            int floorIndex = 0;
            bool ceiling = false;
            WallSurfaceSlot wallSlot = WallSurfaceSlot::Top;
            int requestFrame = 0;
        };

        SurfaceFocus surfaceFocus;

        // Frames a request waits for its inspector to be drawn (the docked
        // Inspector tab can take a few frames to come to the front).
        constexpr int kSurfaceFocusFrames = 10;

        bool SurfaceFocusPending(const SurfaceFocusKind kind, const ID objectID) {
            if (surfaceFocus.kind == SurfaceFocusKind::None) return false;

            if (ImGui::GetFrameCount() - surfaceFocus.requestFrame > kSurfaceFocusFrames) {
                surfaceFocus = {};
                return false;
            }

            return surfaceFocus.kind == kind && surfaceFocus.objectID == objectID;
        }

        // Before the focused section's header: brings it to the top of the
        // inspector unless it already sits in the upper half of the view.
        void ScrollSurfaceFocusIntoView() {
            const float y = ImGui::GetCursorScreenPos().y;
            const float top = ImGui::GetWindowPos().y;
            if (y < top || y > top + ImGui::GetWindowHeight() * 0.5f) ImGui::SetScrollHereY(0.0f);
        }
    }

    void FocusSectorSurface(const ID sectorID, const int floorIndex, const bool ceiling) {
        surfaceFocus = {SurfaceFocusKind::Sector, sectorID, floorIndex, ceiling, WallSurfaceSlot::Top, ImGui::GetFrameCount()};
    }

    void FocusWallSurface(const ID wallID, const WallSurfaceSlot slot) {
        surfaceFocus = {SurfaceFocusKind::Wall, wallID, 0, false, slot, ImGui::GetFrameCount()};
    }

    // Make Door's settings. A window, not a popup: a popup closes as soon as a
    // texture is dragged in from the Asset Browser.
    static void DrawMakeDoorWindow(const Sector &sector, const int floorIndex, MakeDoorRequest &request, const bool openNow) {
        // Lip and Wait are kept between doors, so a row of doors is
        // quick to make. The textures start from Project Settings >
        // Default Assets each time the window opens.
        struct MakeDoorWindow {
            bool open = false;
            ID sectorID = INVALID_ID;
            int floorIndex = -1;
            float lip = 4.0f;
            float wait = 3.0f;
            MakeDoorTextures textures;
            bool justOpened = false; // placed at the mouse when it opens
        };
        static MakeDoorWindow doorWindow;

        if (openNow) {
            const DefaultAssets::Settings& defaults = DefaultAssets::Current();
            doorWindow.open = true;
            doorWindow.sectorID = sector.id;
            doorWindow.floorIndex = floorIndex;
            doorWindow.textures = {defaults.doorTexture, defaults.doorTrackTexture,
                                   defaults.doorCeilingTexture, defaults.doorFloorTexture};
            doorWindow.justOpened = true;
        }

        // Another sector in the inspector: the window was for the old one.
        if (doorWindow.open && doorWindow.sectorID != sector.id) doorWindow.open = false;

        if (doorWindow.open && doorWindow.floorIndex == floorIndex) {
            const std::string title = Get("sector.make_door_window") + " - " +
                                      (sector.name.empty() ? "#" + std::to_string(sector.id) : sector.name) +
                                      "###MakeDoorWindow";
            if (doorWindow.justOpened) {
                // To the left of the mouse: the ⋮ menu sits at the panel's right edge.
                ImGui::SetNextWindowPos(ImGui::GetMousePos(), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
                ImGui::SetNextWindowFocus();
                doorWindow.justOpened = false;
            }
            if (ImGui::Begin(title.c_str(), &doorWindow.open,
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
                if (BeginProperties("##MakeDoor")) {
                    Property(Get("events.door.lip").c_str());
                    ImGui::SetNextItemWidth(160.0f);
                    if (ImGui::DragFloat("##Lip", &doorWindow.lip, 0.25f, 0.0f, 10000.0f, "%.2f"))
                        doorWindow.lip = std::max(0.0f, doorWindow.lip);
                    Tooltip(Get("editor.tooltip.dispatches.door_lip").c_str());

                    Property(Get("events.door.wait").c_str());
                    ImGui::SetNextItemWidth(160.0f);
                    if (ImGui::DragFloat("##Wait", &doorWindow.wait, 0.05f, 0.0f, 10000.0f, "%.2f s"))
                        doorWindow.wait = std::max(0.0f, doorWindow.wait);
                    Tooltip(Get("editor.tooltip.dispatches.door_wait").c_str());

                    EndProperties();
                }

                ImGui::Spacing();
                ImGui::TextUnformatted(Get("sector.make_door_textures").c_str());
                Tooltip(Get("editor.tooltip.sector.make_door_textures").c_str());

                // Four boxes in a row, each with its name under it.
                constexpr float BOX_SIZE = 48.0f;
                const std::pair<const char*, std::string*> boxes[] = {
                    {"sector.make_door_texture_door", &doorWindow.textures.door},
                    {"sector.make_door_texture_track", &doorWindow.textures.track},
                    {"sector.make_door_texture_ceiling", &doorWindow.textures.ceiling},
                    {"sector.make_door_texture_floor", &doorWindow.textures.floor},
                };
                for (std::size_t i = 0; i < std::size(boxes); ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, 12.0f);
                    MapEditorInternal::DrawAssetField(Get(boxes[i].first).c_str(), *boxes[i].second, AssetKind::Texture, BOX_SIZE);
                    Tooltip(Get(std::string("editor.tooltip.") + boxes[i].first).c_str());
                }

                ImGui::Spacing();
                if (ImGui::Button(Get("sector.make_door_confirm").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
                    request.floorIndex = doorWindow.floorIndex;
                    request.lip = doorWindow.lip;
                    request.wait = doorWindow.wait;
                    request.textures = doorWindow.textures;
                    doorWindow.open = false;
                }
            }
            ImGui::End();
        }
    }

    // Make Lift's motion, triggers and heights.
    static void DrawMakeLiftPopup(const int floorIndex, MakeDoorRequest &request, const bool openNow) {
        if (openNow) ImGui::OpenPopup("make_lift");

        ImGui::SetNextWindowSize(ImVec2(300.0f, 0.0f));
        if (ImGui::BeginPopup("make_lift")) {
            MapEditorInternal::MakeLiftSettings &lift = MapEditorInternal::makeLiftSettings;
            using Lift = PayloadDispatchSectorLift;

            if (BeginProperties("##MakeLift")) {
                Property(Get("sector.make_lift.motion").c_str());
                DrawEnumCombo("##Motion", lift.motion, kMakeLiftMotionOptions);
                Tooltip(Get("editor.tooltip.sector.make_lift.motion").c_str());

                Property(Get("sector.make_lift.use_walls").c_str());
                ImGui::Checkbox("##UseWalls", &lift.useWalls);
                Tooltip(Get("editor.tooltip.sector.make_lift.use_walls").c_str());

                Property(Get("sector.make_lift.step_on").c_str());
                ImGui::Checkbox("##StepOn", &lift.stepOn);
                Tooltip(Get("editor.tooltip.sector.make_lift.step_on").c_str());

                Property(Get("sector.make_lift.on_start").c_str());
                ImGui::Checkbox("##OnStart", &lift.onStart);
                Tooltip(Get("editor.tooltip.sector.make_lift.on_start").c_str());

                if (lift.GoesDown()) {
                    Property(Get("events.lift.low_mode").c_str());
                    DrawEnumCombo("##LowMode", lift.lowMode, kLiftLowModeOptions);
                    if (lift.lowMode == Lift::FIXED_LOW) {
                        Property(Get("events.lift.low_height").c_str());
                        ImGui::DragFloat("##LowHeight", &lift.lowHeight, 0.25f, 0.0f, 0.0f, "%.2f");
                    } else {
                        Property(Get("events.lift.low_lip").c_str());
                        ImGui::DragFloat("##LowLip", &lift.lowLip, 0.25f, 0.0f, 0.0f, "%.2f");
                        Tooltip(Get("editor.tooltip.dispatches.lift_low_lip").c_str());
                    }
                }

                if (lift.GoesUp()) {
                    Property(Get("events.lift.high_mode").c_str());
                    DrawEnumCombo("##HighMode", lift.highMode, kLiftHighModeOptions);
                    if (lift.highMode == Lift::FIXED_HIGH) {
                        Property(Get("events.lift.high_height").c_str());
                        ImGui::DragFloat("##HighHeight", &lift.highHeight, 0.25f, 0.0f, 0.0f, "%.2f");
                    } else {
                        Property(Get("events.lift.high_lip").c_str());
                        ImGui::DragFloat("##HighLip", &lift.highLip, 0.25f, 0.0f, 0.0f, "%.2f");
                        Tooltip(Get("editor.tooltip.dispatches.lift_high_lip").c_str());
                    }
                }

                Property(Get("events.speed").c_str());
                if (ImGui::DragFloat("##Speed", &lift.speed, 0.25f, 0.01f, 100000.0f, "%.2f")) lift.speed = std::max(0.01f, lift.speed);
                Tooltip(Get("editor.tooltip.dispatches.move_speed").c_str());

                if (lift.UsesLiftDispatch()) {
                    Property(Get("events.door.wait").c_str());
                    if (ImGui::DragFloat("##Wait", &lift.wait, 0.05f, 0.0f, 10000.0f, "%.2f s")) lift.wait = std::max(0.0f, lift.wait);
                    Tooltip(Get("editor.tooltip.dispatches.lift_wait").c_str());
                }

                if (lift.motion == MapEditorInternal::MakeLiftSettings::DOWN_WAIT_UP ||
                    lift.motion == MapEditorInternal::MakeLiftSettings::UP_WAIT_DOWN) {
                    Property(Get("events.door.retrigger").c_str());
                    DrawEnumCombo("##Retrigger", lift.retrigger, kLiftRetriggerOptions);
                    Tooltip(Get("editor.tooltip.dispatches.lift_retrigger").c_str());
                }

                Property(Get("sector.make_lift.once_only").c_str());
                ImGui::Checkbox("##OnceOnly", &lift.onceOnly);
                Tooltip(Get("editor.tooltip.sector.make_lift.once_only").c_str());

                if (lift.UsesLiftDispatch()) {
                    Property(Get("events.door.locked").c_str());
                    ImGui::Checkbox("##Locked", &lift.locked);
                    Tooltip(Get("editor.tooltip.dispatches.lift_locked").c_str());

                    if (lift.locked) {
                        Property(Get("events.door.required_tag").c_str());
                        DrawTagCombo("##RequiredTag", lift.requiredTag, TagRegistry::TagKind::NORMAL);
                        Tooltip(Get("editor.tooltip.dispatches.door_required_tag").c_str());
                    }
                }

                EndProperties();
            }

            if (ImGui::Button(Get("sector.make_lift_confirm").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
                request.liftFloorIndex = floorIndex;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // What a sector inspector does while it draws: set by its ⋮ menus.
    struct SectorMenuResult {
        bool savePreset = false;
        bool removeFloor = false;
    };

    // Make Door, Make Teleporter and Make Lift: a row of buttons on the floor
    // itself, which wraps when the inspector is too narrow for all of them.
    struct SectorMakeResult {
        bool makeDoor = false;
        bool makeLift = false;
    };

    static SectorMakeResult DrawSectorMakeButtons(const Sector &sector, const int floorIndex, MakeDoorRequest &request) {
        constexpr float MAKE_BUTTON_WIDTH = 130.0f;
        const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

        const auto nextButton = [&] {
            const float nextRight = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + MAKE_BUTTON_WIDTH;
            if (nextRight <= rightEdge) ImGui::SameLine();
        };

        SectorMakeResult result;
        result.makeDoor = ImGui::Button(Get("sector.make_door").c_str(), ImVec2(MAKE_BUTTON_WIDTH, 0.0f));
        Tooltip(Get("editor.tooltip.sector.make_door").c_str());

        // The destination is clicked on the map.
        if (request.teleporterAllowed) {
            const bool waiting = MapEditorInternal::teleporterPick.has_value() &&
                                 MapEditorInternal::teleporterPick->sectorID == sector.id;
            nextButton();
            ImGui::BeginDisabled(waiting);
            if (ImGui::Button(Get(waiting ? "sector.make_teleporter_waiting" : "sector.make_teleporter").c_str(), ImVec2(MAKE_BUTTON_WIDTH, 0.0f)))
                request.teleporterFloorIndex = floorIndex;
            ImGui::EndDisabled();
            Tooltip(Get("editor.tooltip.sector.make_teleporter").c_str());
        }

        nextButton();
        result.makeLift = ImGui::Button(Get("sector.make_lift").c_str(), ImVec2(MAKE_BUTTON_WIDTH, 0.0f));
        Tooltip(Get("editor.tooltip.sector.make_lift").c_str());

        return result;
    }

    // A floor's ⋮ menu: its own presets, Remove Floor.
    static SectorMenuResult DrawSectorFloorMenu(const Sector &sector, const int floorIndex, MakeDoorRequest *request) {
        SectorMenuResult result;
        if (!ImGui::BeginPopup("floor_menu")) return result;

        if (request != nullptr) {
            result.savePreset = DrawSectorPresetMenuItems(sector, floorIndex, *request);
            ImGui::Separator();
        }

        result.removeFloor = DangerMenuAction(Get("sector.remove_floor"), "editor.tooltip.sector.remove_floor", sector.floors.size() > 1);

        ImGui::EndPopup();
        return result;
    }

    bool DrawSectorEditor(Sector &sector, bool *open, const bool draggable, bool *copyRequested,
                          MakeDoorRequest *makeDoorRequest, const char *windowId) {
        bool deleteRequested = false;
        int floorToRemove = -1;

        if (sector.floors.empty()) {
            sector.floors.push_back({
                {0.0f, {}},
                {40.0f, {}}
            });
        }

        ImGui::SetNextWindowSize(ImVec2(320, 0), ImGuiCond_FirstUseEver);

        // The Inspector panel (windowId) has no close button: it always stays open.
        if (!ImGui::Begin(InspectorWindowTitle(Get("sector.title"), windowId).c_str(), windowId != nullptr ? nullptr : open, kInspectorFlags)) {
            ImGui::End();
            return false;
        }

        // A 3D right-click on one of this sector's floors or ceilings: that
        // floor's section opens on the clicked surface's tab.
        int focusFloor = -1;
        bool focusCeiling = false;
        if (SurfaceFocusPending(SurfaceFocusKind::Sector, sector.id)) {
            focusFloor = surfaceFocus.floorIndex;
            focusCeiling = surfaceFocus.ceiling;
            surfaceFocus = {};
        }

        // Preset marks for the sector's own link (each floor swaps in its
        // own with a PresetMarkScope), cleared again at the end.
        pendingPresetMarkAction = MakeDoorRequest::PresetAction::None;
        presetMarks = MarkContextFor(sector, SectorPreset::kWholeSector);

        // ── Header: name, ID and the sector's ⋮ menu ────────────────────────
        const InspectorScope scope("sector");

        if (InspectorNameRow(sector.name, sector.id, true, "editor.tooltip.inspector.name")) ImGui::OpenPopup("sector_menu");

        bool saveSectorPreset = false;
        if (ImGui::BeginPopup("sector_menu")) {
            if (copyRequested != nullptr) {
                if (MenuAction(Get("sector.copy_properties"), "editor.tooltip.sector.copy")) *copyRequested = true;
                ImGui::Separator();
            }

            // Presets for the whole sector; each floor's menu has its own.
            if (makeDoorRequest != nullptr) {
                saveSectorPreset = DrawSectorPresetMenuItems(sector, SectorPreset::kWholeSector, *makeDoorRequest);
                ImGui::Separator();
            }

            if (DangerMenuAction(Get("common.delete"), "editor.tooltip.sector.delete")) {
                deleteRequested = true;
                if (open != nullptr) *open = false;
            }

            ImGui::EndPopup();
        }

        if (makeDoorRequest != nullptr) DrawSavePresetPopup(sector, SectorPreset::kWholeSector, *makeDoorRequest, saveSectorPreset);

        if (sector.presetLink.IsLinked()) DrawSectorPresetBar(sector, SectorPreset::kWholeSector, makeDoorRequest);

        // ── Floors ───────────────────────────────────────────────────────────
        for (size_t floorIndex = 0; floorIndex < sector.floors.size(); ++floorIndex) {
            ImGui::PushID(static_cast<int>(floorIndex));

            SectorFloor &sectorFloor = sector.floors[floorIndex];

            const bool invalidRoom = sectorFloor.floor.height > sectorFloor.ceiling.height;

            const bool overlapsPrevious = floorIndex > 0 && sectorFloor.floor.height < sector.floors[floorIndex - 1].ceiling.height;

            const bool overlapsNext = floorIndex + 1 < sector.floors.size() && sectorFloor.ceiling.height > sector.floors[floorIndex + 1].floor.height;

            const bool hasInvalidHeights = invalidRoom || overlapsPrevious || overlapsNext;

            // The warning marker can come and go without resetting the
            // header's open/closed state (InspectorSection's "###" ID).
            const std::string sectionTitle =
                    Get("sector.floor") + " " + std::to_string(floorIndex + 1) + (hasInvalidHeights ? "  (!)" : "");

            // DefaultOpen only applies the first time ImGui sees this ID, so a
            // floor the user collapses stays collapsed.
            const bool focusThisFloor = static_cast<int>(floorIndex) == focusFloor;
            if (focusThisFloor) {
                ScrollSurfaceFocusIntoView();
                ImGui::SetNextItemOpen(true);
            }

            const int floorTarget = static_cast<int>(floorIndex);
            const std::string floorKey = "floor" + std::to_string(floorIndex);
            bool menuPressed = false;

            const bool floorOpen = InspectorSection(sectionTitle, floorKey.c_str(), -1, true, &menuPressed, [&] {
                // The warning is inside the body, which is hidden while collapsed.
                if (hasInvalidHeights) Tooltip(Get("editor.tooltip.sector.invalid_floor_heights").c_str());
                if (makeDoorRequest != nullptr) AcceptSectorPresetDrop(*makeDoorRequest, floorTarget);
            });

            // The menu works on a closed floor too.
            if (menuPressed) ImGui::OpenPopup("floor_menu");
            const SectorMenuResult menu = DrawSectorFloorMenu(sector, floorTarget, makeDoorRequest);
            if (menu.removeFloor) floorToRemove = floorTarget;

            if (makeDoorRequest != nullptr) DrawSavePresetPopup(sector, floorTarget, *makeDoorRequest, menu.savePreset);

            if (!floorOpen) {
                // Its Make Door window stays up when the floor is collapsed.
                if (makeDoorRequest != nullptr) DrawMakeDoorWindow(sector, floorTarget, *makeDoorRequest, false);
                ImGui::PopID();
                continue;
            }

            // ── Make Door / Teleporter / Lift ────────────────────────────────
            if (makeDoorRequest != nullptr) {
                const SectorMakeResult make = DrawSectorMakeButtons(sector, floorTarget, *makeDoorRequest);
                DrawMakeDoorWindow(sector, floorTarget, *makeDoorRequest, make.makeDoor);
                DrawMakeLiftPopup(floorTarget, *makeDoorRequest, make.makeLift);
            }

            if (hasInvalidHeights) WarningText(Get("editor.tooltip.sector.invalid_floor_heights").c_str());

            if (sectorFloor.presetLink.IsLinked()) DrawSectorPresetBar(sector, floorTarget, makeDoorRequest);

            // ── Heights ──────────────────────────────────────────────────────
            if (BeginProperties("##Heights")) {
                float floorHeight = sectorFloor.floor.height;

                Property(Get("sector.floor_height").c_str());
                if (InputOrDrag("##FloorHeight", &floorHeight, draggable)) {
                    const float minimumHeight = floorIndex > 0 ? sector.floors[floorIndex - 1].ceiling.height : std::numeric_limits<float>::lowest();

                    const float maximumHeight = sectorFloor.ceiling.height - MIN_ROOM_HEIGHT;

                    if (minimumHeight <= maximumHeight) sectorFloor.floor.height = std::clamp(floorHeight, minimumHeight, maximumHeight);
                }
                Tooltip(Get("editor.tooltip.sector.floor_height").c_str());

                float ceilingHeight = sectorFloor.ceiling.height;

                Property(Get("sector.ceil_height").c_str());
                if (InputOrDrag("##CeilingHeight", &ceilingHeight, draggable)) {
                    const float minimumHeight = sectorFloor.floor.height + MIN_ROOM_HEIGHT;

                    const float maximumHeight = floorIndex + 1 < sector.floors.size() ? sector.floors[floorIndex + 1].floor.height : std::numeric_limits<float>::max();

                    if (minimumHeight <= maximumHeight) sectorFloor.ceiling.height = std::clamp(ceilingHeight, minimumHeight, maximumHeight);
                }
                Tooltip(Get("editor.tooltip.sector.ceil_height").c_str());

                EndProperties();
            }

            // The floor's own link marks its look when it holds it, else the sector's does.
            const SectorPresetMarkContext floorMarks = MarkContextFor(sector, floorTarget);
            const SectorPresetMarkContext sectorMarks = presetMarks;
            const auto lookMarks = [&](const SectorPresetPart part) {
                return floorMarks.active && (floorMarks.parts & part) != 0 ? floorMarks : sectorMarks;
            };
            // Tags and events: the floor's own link, else on floor 1 the
            // whole sector's (its events and tags land there).
            const auto layerMarks = [&](const SectorPresetPart part) {
                if (floorMarks.active && (floorMarks.parts & part) != 0) return floorMarks;
                return floorIndex == 0 ? sectorMarks : SectorPresetMarkContext{};
            };

            // ── Floor / Ceiling tabs, like a wall's Top / Bottom / Middle ────
            ImGui::Spacing();
            if (ImGui::BeginTabBar("##Surfaces")) {
                const ImGuiTabItemFlags floorTabFlags = focusThisFloor && !focusCeiling ? ImGuiTabItemFlags_SetSelected : 0;
                const ImGuiTabItemFlags ceilingTabFlags = focusThisFloor && focusCeiling ? ImGuiTabItemFlags_SetSelected : 0;

                if (ImGui::BeginTabItem(Get("sector.floor_surface").c_str(), nullptr, floorTabFlags)) {
                    {
                        PresetMarkScope marks(lookMarks(SECTOR_PRESET_FLOOR));
                        SectorPresetMark presetMark("floor/" + std::to_string(floorIndex), SECTOR_PRESET_FLOOR);
                        DrawSectorSurface("floor", "editor.tooltip.sector.floor_texture", sectorFloor.floor, draggable);
                    }
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem(Get("sector.ceiling_surface").c_str(), nullptr, ceilingTabFlags)) {
                    {
                        PresetMarkScope marks(lookMarks(SECTOR_PRESET_CEILING));
                        SectorPresetMark presetMark("ceiling/" + std::to_string(floorIndex), SECTOR_PRESET_CEILING);
                        DrawSectorSurface("ceiling", "editor.tooltip.sector.ceil_texture", sectorFloor.ceiling, draggable);
                    }
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }

            // ── This floor's information (tags, state), events and dispatches ─
            {
                const InspectorScope floorScope("sector/" + floorKey);
                const ID ownerID = FloorOwnerID(sector.id, floorTarget);
                const auto layerTooltip = [] { Tooltip(Get("editor.tooltip.sector.floor_layer").c_str()); };

                InspectorSubSection(Get("inspector.information"), "Information", static_cast<int>(sectorFloor.tagIds.size()), layerTooltip, [&] {
                    ImGui::PushID("FloorTags");
                    {
                        // Tags and Object State are one preset unit (Information).
                        PresetMarkScope marks(layerMarks(SECTOR_PRESET_TAGS));
                        SectorPresetMark presetMark("tags", SECTOR_PRESET_TAGS);
                        DrawTagsEditor(sectorFloor.tagIds);
                        DrawObjectStateField(sectorFloor, SectorFloor::SectorFloorFlag::SAVE_STATE);
                        DrawShaderMaskField(sectorFloor, SectorFloor::SectorFloorFlag::MASK_ONLY);
                    }
                    ImGui::PopID();
                });

                PresetMarkScope marks(layerMarks(SECTOR_PRESET_EVENTS));

                InspectorSubSection(Get("events.title"), "Events", static_cast<int>(sectorFloor.events.size()), layerTooltip, [&] {
                    ImGui::PushID("FloorEvents");
                    DrawEventsEditor(sectorFloor.events, EventOwnerKind::FLOOR, ownerID);
                    ImGui::PopID();
                });

                InspectorSubSection(Get("dispatches.title"), "Dispatches", static_cast<int>(sectorFloor.dispatches.size()), layerTooltip, [&] {
                    ImGui::PushID("FloorDispatches");
                    DrawDispatchesEditor(sectorFloor.dispatches, EventOwnerKind::FLOOR, ownerID, draggable);
                    ImGui::PopID();
                });
            }

            ImGui::PopID();
        }

        if (floorToRemove >= 0) sector.floors.erase(sector.floors.begin() + floorToRemove);

        ImGui::Spacing();

        if (ImGui::Button(Get("sector.add_floor").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
            // A new floor starts without a layer of its own.
            const float floorHeight = sector.floors.empty() ? 0.0f : sector.floors.back().ceiling.height + 10.0f;

            sector.floors.push_back({
                {
                    floorHeight,
                    {}
                },
                {
                    floorHeight + 40.0f,
                    {}
                }
            });
        }

        Tooltip(Get("editor.tooltip.sector.add_floor").c_str());

        // ── Lighting ─────────────────────────────────────────────────────────
        if (InspectorSection(Get("sector.lighting"), "Lighting") && BeginProperties("##Lighting")) {
            SectorPresetMark presetMark("light", SECTOR_PRESET_LIGHT);

            float lightColor[3] = {
                sector.light.x / 255.0f,
                sector.light.y / 255.0f,
                sector.light.z / 255.0f
            };


            Property(Get("inspector.color").c_str());
            const float colorWidth = WidthBeforeReset();
            FieldWidth(colorWidth);

            if (ImGui::ColorEdit3(
                    "##LightColor", lightColor,
                    ImGuiColorEditFlags_HDR |
                    ImGuiColorEditFlags_Float |
                    ImGuiColorEditFlags_DisplayRGB |
                    ImGuiColorEditFlags_PickerHueWheel |
                    CompactColorFlags(colorWidth, 3))) {
                sector.light.x = lightColor[0] * 255.0f;
                sector.light.y = lightColor[1] * 255.0f;
                sector.light.z = lightColor[2] * 255.0f;
            }

            Tooltip(Get("editor.tooltip.sector.light_color").c_str());

            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);

            if (ResetIconButton("##ResetLight")) sector.light = {255.0f, 255.0f, 255.0f};

            EndProperties();
        }

        // Tags, events and dispatches are on each floor, above.

        // ── Parent Sector ────────────────────────────────────────────────────
        // Picked from the combo or dropped from the hierarchy. Attaching keeps
        // every value as it is - from then on, edits to the parent move this
        // sector's values by the same amount (Level::PropagateSectorChanges).
        if (InspectorSection(Get("sector.parent"), "Parent", sector.parentID != INVALID_ID ? 1 : 0, false)) {
            ImGui::PushID("SectorParent");

            Level &level = LevelManager::CurrentLevel();

            // Keyed by sector ID so an error doesn't follow the user to the next
            // sector they select.
            static ID lastParentEditSectorId = INVALID_ID;
            static bool parentRejected = false;

            if (lastParentEditSectorId != sector.id) {
                lastParentEditSectorId = sector.id;
                parentRejected = false;
            }

            const Sector *currentParent = level.GetSector(sector.parentID);
            const std::string parentPreview = currentParent != nullptr ? DescribeSector(*currentParent) : "(None)";

            ID requestedParent = sector.parentID;

            const bool parentPicked = DrawLevelObjectRefField(
                Get("sector.parent_field").c_str(), requestedParent, parentPreview,
                MapEditorInternal::ObjectPickKind::SECTOR, "editor.tooltip.sector.parent",
                [&level, &sector](ID &id, bool &changed) {
                    for (const Sector &candidate : level.sectors) {
                        // The sector itself and its descendants would make a cycle.
                        if (level.IsSectorAncestor(sector.id, candidate.id)) continue;

                        const bool isSelected = candidate.id == id;

                        if (SearchCombo::Item(DescribeSector(candidate).c_str(), isSelected)) {
                            id = candidate.id;
                            changed = true;
                        }
                    }
                },
                [sectorID = sector.id](const ID id) { return !LevelManager::CurrentLevel().IsSectorAncestor(sectorID, id); },
                "sector.parent_cycle_error"
            );

            // The combo never lists a cycle and the pick refuses one, so this
            // only fails if the level changed underneath.
            if (parentPicked) parentRejected = !level.SetSectorParent(sector.id, requestedParent);

            if (parentRejected) WarningText(Get("sector.parent_cycle_error").c_str());

            if (!sector.children.empty()) SmallMetaText("%s: %d", Get("sector.child_count").c_str(), static_cast<int>(sector.children.size()));

            ImGui::PopID();
        }

        // ── Scripts ──────────────────────────────────────────────────────────
        // Sector scripts (Sector::scripts). Same per-script controls as an
        // entity's Script component (DrawScriptAttachmentFields), drawn
        // inline - one collapsible block per attached script - instead of
        // behind an Edit button.
        if (InspectorSection(Get("sector.scripts"), "Scripts", static_cast<int>(sector.scripts.size()), false)) {
            ImGui::PushID("SectorScripts");
            {
                SectorPresetMark presetMark("scripts", SECTOR_PRESET_SCRIPTS);
                DrawSectorScriptsBody(sector, "sector " + std::to_string(sector.id));
            }
            ImGui::PopID();
        }

        // A Revert / Apply picked on a mark goes to the caller with the rest.
        if (pendingPresetMarkAction != MakeDoorRequest::PresetAction::None && makeDoorRequest != nullptr) {
            makeDoorRequest->presetAction = pendingPresetMarkAction;
            makeDoorRequest->presetUnit = pendingPresetMarkUnit;
            makeDoorRequest->presetFloor = pendingPresetMarkFloor;
        }
        pendingPresetMarkAction = MakeDoorRequest::PresetAction::None;
        presetMarks = {};

        // A .lua dropped anywhere on the inspector is added as a sector script,
        // a .sectorpreset is applied to the sector (a smaller drop target, like
        // a field or a floor's header, still takes its own drop).
        if (ImGuiWindow* window = ImGui::GetCurrentWindow(); ImGui::BeginDragDropTargetCustom(window->InnerRect, window->ID)) {
            if (makeDoorRequest != nullptr)
                if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::SectorPreset)))
                    AskApplyPreset(*makeDoorRequest, AssetBrowser::ToAssetReference(static_cast<const char *>(payload->Data), AssetKind::SectorPreset),
                                   SectorPreset::kWholeSector);

            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Script)))
                MapEditorInternal::AddScriptToSector(sector, AssetBrowser::ToAssetReference(static_cast<const char *>(payload->Data), AssetKind::Script));
            ImGui::EndDragDropTarget();
        }

        ImGui::End();
        return deleteRequested;
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Sector Preset Editor
    // ─────────────────────────────────────────────────────────────────────────
    // One .sectorpreset at a time, edited on a copy. Saving writes the file
    // and brings the open level's linked sectors up to date, as one undo
    // step when there are any.
    namespace {
        struct SectorPresetEditorState {
            bool open = false;
            std::string reference;
            SectorPreset::Data working;
            nlohmann::json savedSector;
            std::uint32_t savedParts = 0;
            std::string error;
        };

        SectorPresetEditorState presetEditor;

        void ResetPresetEditorFrom(const SectorPreset::Data *data) {
            presetEditor.working = data != nullptr ? *data : SectorPreset::Data{};
            if (presetEditor.working.sector.floors.empty()) presetEditor.working.sector.floors.emplace_back();
            presetEditor.savedSector = LevelSerialization::SectorToJson(presetEditor.working.sector);
            presetEditor.savedParts = presetEditor.working.parts;
            presetEditor.error = data != nullptr ? std::string{} : Get("sector_preset.missing");
        }

        bool PresetEditorDirty() {
            return presetEditor.working.parts != presetEditor.savedParts ||
                   LevelSerialization::SectorToJson(presetEditor.working.sector) != presetEditor.savedSector;
        }

        bool SavePresetEditor() {
            if (!LevelManager::HasCurrentLevel()) return false;
            Level &level = LevelManager::CurrentLevel();

            SectorPreset::Data data = presetEditor.working;
            const int cleared = SectorPreset::ClearForeignReferences(data);

            const bool hasLinked = std::ranges::any_of(level.sectors, [](const Sector &sector) {
                return sector.presetLink.preset == presetEditor.reference;
            });

            MapEditorInternal::GeometrySnapshot before = MapEditorInternal::CaptureGeometryUndoSnapshot();

            std::string error;
            if (!SectorPreset::Save(presetEditor.reference, data, level, &error)) {
                presetEditor.error = error;
                return false;
            }

            ResetPresetEditorFrom(SectorPreset::Get(presetEditor.reference));

            if (hasLinked) {
                MapEditorInternal::PushGeometryUndoSnapshot(std::move(before), "editor.history.edit_sector_preset");
                MapEditorInternal::MarkUnsavedChanges();
            }

            if (cleared > 0)
                ShowNotification((Get("sector_preset.references_cleared") + " " + std::to_string(cleared)).c_str(), false);

            return true;
        }
    }

    void OpenSectorPresetEditor(const std::string &reference) {
        presetEditor = {};
        presetEditor.open = true;
        presetEditor.reference = reference;
        ResetPresetEditorFrom(SectorPreset::Get(reference));
        ImGui::SetWindowFocus("###SectorPresetEditor");
    }

    void SectorPresetFileMoved(const std::string &oldReference, const std::string &newReference) {
        if (presetEditor.open && presetEditor.reference == oldReference) presetEditor.reference = newReference;
    }

    void EditOpenSectorPreset(const std::function<void(Level &)> &edit) {
        if (!presetEditor.open) return;
        const bool dirty = PresetEditorDirty();
        Level level;
        level.sectors.push_back(std::move(presetEditor.working.sector));
        edit(level);
        presetEditor.working.sector = std::move(level.sectors.front());
        if (!dirty) presetEditor.savedSector = LevelSerialization::SectorToJson(presetEditor.working.sector);
    }

    void DrawSectorPresetEditor() {
        if (!presetEditor.open) return;

        const bool dirty = PresetEditorDirty();
        const std::string title = Get("sector_preset.editor_title") + ": " +
                                  std::filesystem::path(presetEditor.reference).stem().string() +
                                  (dirty ? " *" : "") + "###SectorPresetEditor";

        ImGui::SetNextWindowSize(ImVec2(380.0f, 520.0f), ImGuiCond_FirstUseEver);

        bool keepOpen = true;
        if (!ImGui::Begin(title.c_str(), &keepOpen)) {
            ImGui::End();
            if (!keepOpen && !dirty) presetEditor.open = false;
            return;
        }

        SectorPreset::Data &data = presetEditor.working;
        Sector &sector = data.sector;
        if (sector.floors.empty()) sector.floors.emplace_back();

        // ── Save / Revert ────────────────────────────────────────────────────
        ImGui::BeginDisabled(!dirty);
        if (ImGui::Button(Get("common.save").c_str())) SavePresetEditor();
        Tooltip(Get("editor.tooltip.sector_preset.editor_save").c_str());
        ImGui::SameLine();
        if (ImGui::Button(Get("sector_preset.revert").c_str())) ResetPresetEditorFrom(SectorPreset::Get(presetEditor.reference));
        Tooltip(Get("editor.tooltip.sector_preset.editor_revert").c_str());
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::TextDisabled("%s", presetEditor.reference.c_str());

        if (!presetEditor.error.empty()) WarningText(presetEditor.error.c_str());
        SmallMetaText("%s", Get("sector_preset.editor_hint").c_str());
        if (data.fromFloor) SmallMetaText("%s", Get("sector_preset.from_floor_hint").c_str());

        // ── Parts ────────────────────────────────────────────────────────────
        const InspectorScope scope("preset");
        if (InspectorSection(Get("sector_preset.parts"), "Parts")) {
            for (const SectorPresetPart part : SectorPreset::kAllParts) {
                bool on = (data.parts & part) != 0;
                if (ImGui::Checkbox(Get(SectorPreset::PartNameKey(part)).c_str(), &on)) {
                    if (on) data.parts |= part;
                    else data.parts &= ~static_cast<std::uint32_t>(part);
                }
            }
            Tooltip(Get("editor.tooltip.sector_preset.parts").c_str());
        }

        // ── The values, part by part ─────────────────────────────────────────
        if ((data.parts & SECTOR_PRESET_FLOOR) && InspectorSection(Get("sector_preset.part.floor"), "PresetFloor")) {
            ImGui::PushID("PresetFloor");
            DrawSectorSurface("floor", "editor.tooltip.sector.floor_texture", sector.floors.front().floor, true, false);
            ImGui::PopID();
        }

        if ((data.parts & SECTOR_PRESET_CEILING) && InspectorSection(Get("sector_preset.part.ceiling"), "PresetCeiling")) {
            ImGui::PushID("PresetCeiling");
            DrawSectorSurface("ceiling", "editor.tooltip.sector.ceil_texture", sector.floors.front().ceiling, true, false);
            ImGui::PopID();
        }

        if ((data.parts & SECTOR_PRESET_LIGHT) && InspectorSection(Get("sector.lighting"), "PresetLighting") &&
            BeginProperties("##PresetLighting")) {
            float lightColor[3] = {sector.light.x / 255.0f, sector.light.y / 255.0f, sector.light.z / 255.0f};

            Property(Get("inspector.color").c_str());
            FieldWidth(ImGui::GetContentRegionAvail().x);
            if (ImGui::ColorEdit3("##LightColor", lightColor,
                                  ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueWheel)) {
                sector.light = {lightColor[0] * 255.0f, lightColor[1] * 255.0f, lightColor[2] * 255.0f};
            }
            Tooltip(Get("editor.tooltip.sector.light_color").c_str());

            EndProperties();
        }

        // A preset's tags, events and dispatches are on its one floor.
        SectorFloor &layer = sector.floors.front();
        if ((data.parts & SECTOR_PRESET_TAGS) &&
            InspectorSection(Get("sector.tags"), "PresetTags", static_cast<int>(layer.tagIds.size()), false)) {
            ImGui::PushID("PresetTags");
            DrawTagsEditor(layer.tagIds);
            ImGui::PopID();
        }

        if (data.parts & SECTOR_PRESET_EVENTS) {
            ImGui::PushID("PresetEvents");
            DrawEventSections(layer.events, layer.dispatches, EventOwnerKind::FLOOR, INVALID_ID, true);
            ImGui::PopID();
        }

        if ((data.parts & SECTOR_PRESET_SCRIPTS) &&
            InspectorSection(Get("sector.scripts"), "PresetScripts", static_cast<int>(sector.scripts.size()), false)) {
            ImGui::PushID("PresetScripts");
            DrawSectorScriptsBody(sector, "sector preset " + presetEditor.reference);
            ImGui::PopID();
        }

        // ── Closing with unsaved changes asks first ──────────────────────────
        if (!keepOpen) {
            if (dirty) ImGui::OpenPopup("##ClosePreset");
            else presetEditor.open = false;
        }

        if (ImGui::BeginPopupModal("##ClosePreset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(Get("sector_preset.close_unsaved").c_str());

            if (ImGui::Button(Get("common.save").c_str())) {
                if (SavePresetEditor()) presetEditor.open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button(Get("sector_preset.discard").c_str())) {
                presetEditor.open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
        }

        ImGui::End();
    }

    // The anchor of one wall surface, as a property row; offset, scale,
    // flips and colour live on each frame.
    static void DrawWallSurfaceRows(WallSurface &surface, [[maybe_unused]] const bool draggable) {
        const WallTextureAnchorInfo *selected = FindWallTextureAnchor(surface.anchor);
        if (selected == nullptr) selected = &WALL_TEXTURE_ANCHORS[0];

        Property(Get("wall.anchor").c_str());

        if (SearchCombo::Begin("##Anchor", Get(selected->labelKey).c_str())) {
            for (const WallTextureAnchorInfo &anchor : WALL_TEXTURE_ANCHORS) {
                const bool isSelected = anchor.anchor == surface.anchor;

                if (SearchCombo::Item(Get(anchor.labelKey).c_str(), isSelected)) surface.anchor = anchor.anchor;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get(anchor.tooltipKey).c_str());
            }

            SearchCombo::End();
        }

        Tooltip(Get(selected->tooltipKey).c_str());

        // The piece's colour is on each frame.
        DrawSurfaceSkyRows(surface.sky);
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Wall Editor
    // ─────────────────────────────────────────────────────────────────────────
    namespace {
        const char* GatewayProblemKey(const Gateways::Problem problem) {
            switch (problem) {
                case Gateways::Problem::NO_TARGET: return "wall.gateway.problem.no_target";
                case Gateways::Problem::SAME_WALL: return "wall.gateway.problem.same_wall";
                case Gateways::Problem::NO_ROOM: return "wall.gateway.problem.no_room";
                case Gateways::Problem::TARGET_NO_ROOM: return "wall.gateway.problem.target_no_room";
                case Gateways::Problem::CLOSED: return "wall.gateway.problem.closed";
                case Gateways::Problem::NONE: break;
            }
            return "";
        }

        // Two-way for the next link made, while the wall has none.
        bool gatewayTwoWayDefault = true;

        void DrawGatewaySection(Wall &wall, ImGuiDrawFunctions::GatewayRequest &request) {
            if (!InspectorSection(Get("wall.gateway"), "Gateway", wall.gatewayTarget != INVALID_ID ? 1 : 0, false)) return;

            Level &level = LevelManager::CurrentLevel();
            const Wall *target = MapQueries::GetWallByID(level, wall.gatewayTarget);
            const bool linked = target != nullptr;
            const bool twoWay = linked ? target->gatewayTarget == wall.id : gatewayTwoWayDefault;

            ImGui::PushID("Gateway");

            ID picked = wall.gatewayTarget;
            const std::string preview = linked ? DescribeWall(*target) : "(None)";
            const std::string label = Get("wall.gateway.target");

            const bool targetChanged = DrawLevelObjectRefField(
                label.c_str(), picked, preview,
                MapEditorInternal::ObjectPickKind::WALL, "editor.tooltip.wall.gateway.target",
                [&level, &wall](ID &id, bool &changed) {
                    for (const Wall &candidate : level.walls) {
                        if (candidate.id == wall.id) continue;

                        const bool isSelected = candidate.id == id;

                        if (SearchCombo::Item(DescribeWall(candidate).c_str(), isSelected)) {
                            id = candidate.id;
                            changed = true;
                        }
                    }
                },
                [wallID = wall.id](const ID id) { return id != wallID; },
                "wall.gateway.pick_same_wall"
            );

            if (targetChanged && picked != wall.gatewayTarget) {
                request.set = true;
                request.target = picked;
                request.twoWay = twoWay;
            }

            bool twoWayChecked = twoWay;
            if (CheckboxRow(Get("wall.gateway.two_way").c_str(), &twoWayChecked)) {
                if (linked) {
                    request.set = true;
                    request.target = wall.gatewayTarget;
                    request.twoWay = twoWayChecked;
                }
                else gatewayTwoWayDefault = twoWayChecked;
            }
            Tooltip(Get("editor.tooltip.wall.gateway.two_way").c_str());

            // Only a wall with a sector on each side has a choice. An
            // ordinary field: the inspector's own undo step holds it.
            const bool twoSided = MapQueries::GetSectorByID(level, wall.frontSector) != nullptr &&
                                  MapQueries::GetSectorByID(level, wall.backSector) != nullptr;

            if (twoSided) {
                static constexpr const char *SIDE_KEYS[] = {
                    "wall.gateway.side.both", "wall.gateway.side.front", "wall.gateway.side.back"
                };
                const int current = std::clamp(static_cast<int>(wall.gatewaySide), 0, 2);

                RowLabel(Get("wall.gateway.side").c_str());

                if (SearchCombo::Begin("##GatewaySide", Get(SIDE_KEYS[current]).c_str())) {
                    for (int side = 0; side < 3; ++side) {
                        if (SearchCombo::Item(Get(SIDE_KEYS[side]).c_str(), side == current))
                            wall.gatewaySide = static_cast<GatewaySide>(side);
                    }
                    SearchCombo::End();
                }
                Tooltip(Get("editor.tooltip.wall.gateway.side").c_str());
            }

            // Why a link doesn't work yet, or what the opening is.
            if (wall.gatewayTarget != INVALID_ID) {
                std::array<Gateways::Opening, 2> openings;
                Gateways::Problem problem = Gateways::Problem::NONE;

                if (Gateways::Compute(level, wall, openings, &problem) > 0) {
                    const Gateways::Opening &opening = openings[0];
                    const float width = (opening.endT - opening.startT) * wall.length;
                    ImGui::TextDisabled("%s %.2f x %.2f", Get("wall.gateway.opening").c_str(), width, opening.top - opening.bottom);
                }
                else WarningText(Get(GatewayProblemKey(problem)).c_str());

                if (ImGui::Button(Get("wall.gateway.remove").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
                    request.set = true;
                    request.target = INVALID_ID;
                    request.twoWay = false;
                }
                Tooltip(Get("editor.tooltip.wall.gateway.remove").c_str());
            }

            ImGui::PopID();
        }
    }

    bool DrawWallEditor(Wall &wall, bool *open, const bool draggable, const char *windowId, ID *openSectorRequest,
                        GatewayRequest *gatewayRequest) {
        bool deleteRequested = false;

        ImGui::SetNextWindowSize(ImVec2(320, 0), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(InspectorWindowTitle(Get("wall.title"), windowId).c_str(), windowId != nullptr ? nullptr : open, kInspectorFlags)) {
            ImGui::End();
            return false;
        }

        // A 3D right-click on this wall: Textures opens on the clicked piece.
        std::optional<WallSurfaceSlot> focusSlot;
        if (SurfaceFocusPending(SurfaceFocusKind::Wall, wall.id)) {
            focusSlot = surfaceFocus.wallSlot;
            surfaceFocus = {};
        }

        const auto slotTabFlags = [&](const WallSurfaceSlot slot) {
            return focusSlot == slot ? ImGuiTabItemFlags_SetSelected : 0;
        };

        // ── Header: name, ID and the ⋮ menu ─────────────────────────────────
        const InspectorScope scope("wall");

        if (InspectorNameRow(wall.name, wall.id, true, "editor.tooltip.inspector.name")) ImGui::OpenPopup("wall_menu");

        if (ImGui::BeginPopup("wall_menu")) {
            if (DangerMenuAction(Get("common.delete"), "editor.tooltip.wall.delete")) {
                deleteRequested = true;
                if (open) *open = false;
            }
            ImGui::EndPopup();
        }

        // ── General ──────────────────────────────────────────────────────────
        if (InspectorSection(Get("inspector.general"), "General") && BeginProperties("##General")) {
            Property(Get("editor.wall.length").c_str());
            ImGui::TextDisabled("%.2f", wall.length);

            Property(Get("editor.wall.angle").c_str());
            ImGui::TextDisabled("%.2f", wall.angle);

            bool wallSectorChanged = false;

            // The sector's ID, then Open for its inspector.
            const auto sectorRow = [&](const char *labelKey, const char *id, ID &sectorID, const char *tooltipKey, const char *openTooltipKey) {
                const std::string openLabel = Get("inspector.open_object");

                Property(Get(labelKey).c_str());
                if (openSectorRequest != nullptr) ImGui::SetNextItemWidth(WidthBeforeButtons({openLabel.c_str()}));
                wallSectorChanged |= InputID(id, sectorID);
                Tooltip(Get(tooltipKey).c_str());

                if (openSectorRequest == nullptr) return;

                ImGui::SameLine();
                ImGui::BeginDisabled(sectorID == INVALID_ID);
                if (ImGui::Button((openLabel + id).c_str())) *openSectorRequest = sectorID;
                ImGui::EndDisabled();
                Tooltip(Get(openTooltipKey).c_str());
            };

            sectorRow("wall.front_sector", "##FrontSector", wall.frontSector, "editor.tooltip.wall.front_sector", "editor.tooltip.wall.edit_front_sector");
            sectorRow("wall.back_sector", "##BackSector", wall.backSector, "editor.tooltip.wall.back_sector", "editor.tooltip.wall.edit_back_sector");

            if (wallSectorChanged)
                MapQueries::RebuildSectorRuntimeLinks(LevelManager::CurrentLevel());

            Property(Get("inspector.color").c_str());
            ImGui::ColorEdit4(
                "##WallColor",
                &wall.color.x,
                ImGuiColorEditFlags_AlphaBar |
                ImGuiColorEditFlags_AlphaPreviewHalf |
                ImGuiColorEditFlags_HDR |
                ImGuiColorEditFlags_Float |
                CompactColorFlags(ImGui::GetContentRegionAvail().x, 4)
            );
            Tooltip(Get("editor.tooltip.wall.color").c_str());

            EndProperties();
        }

        // ── Textures ─────────────────────────────────────────────────────────
        // Only a portal has a step under the neighbour's floor, so only a
        // portal gets a Bottom texture; a solid wall shows Top everywhere.
        // Only a portal has openings too, so only a portal gets a Middle.
        if (focusSlot.has_value()) {
            ScrollSurfaceFocusIntoView();
            ImGui::SetNextItemOpen(true);
        }

        if (InspectorSection(Get("wall.textures"), "Textures")) {
            if (wall.IsPortal()) {
                if (ImGui::BeginTabBar("##Surfaces")) {
                    if (ImGui::BeginTabItem(Get("wall.texture_top").c_str(), nullptr, slotTabFlags(WallSurfaceSlot::Top))) {
                        TextureBlock("Top", wall.top.texture, "editor.tooltip.wall.texture", draggable,
                                     [&] { DrawWallSurfaceRows(wall.top, draggable); });
                        ImGui::EndTabItem();
                    }

                    if (ImGui::BeginTabItem(Get("wall.texture_bottom").c_str(), nullptr, slotTabFlags(WallSurfaceSlot::Bottom))) {
                        TextureBlock("Bottom", wall.bottom.texture, "editor.tooltip.wall.texture", draggable,
                                     [&] { DrawWallSurfaceRows(wall.bottom, draggable); });
                        ImGui::EndTabItem();
                    }

                    if (ImGui::BeginTabItem(Get("wall.texture_middle").c_str(), nullptr, slotTabFlags(WallSurfaceSlot::Middle))) {
                        TextureBlock("Middle", wall.middle.texture, "editor.tooltip.wall.texture_middle", draggable,
                                     [&] { DrawWallSurfaceRows(wall.middle, draggable); });

                        FlagCheckbox(Get("wall.has_collision").c_str(), wall, Wall::WallFlag::MIDDLE_HAS_COLLISION);
                        Tooltip(Get("editor.tooltip.wall.middle_has_collision").c_str());

                        FlagCheckbox(Get("wall.ignored_by_raycast").c_str(), wall, Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST);
                        Tooltip(Get("editor.tooltip.wall.middle_ignored_by_raycast").c_str());

                        ImGui::EndTabItem();
                    }

                    ImGui::EndTabBar();
                }
            }
            else TextureBlock("Top", wall.top.texture, "editor.tooltip.wall.texture", draggable,
                              [&] { DrawWallSurfaceRows(wall.top, draggable); });

        }

        // ── Collision: what passes through, and what it blocks ───────────────
        const int collisionCount = static_cast<int>(wall.collisionFilter.tags.size()) +
                                   wall.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS) + wall.HasFlag(Wall::WallFlag::BLOCKS_SOUND) +
                                   wall.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST);

        if (InspectorSection(Get("inspector.collision"), "Collision", collisionCount, false)) {
            FlagCheckbox(Get("wall.blocks_pathfinders").c_str(), wall, Wall::WallFlag::BLOCKS_PATHFINDERS);
            Tooltip(Get("editor.tooltip.wall.blocks_pathfinders").c_str());

            FlagCheckbox(Get("wall.blocks_sound").c_str(), wall, Wall::WallFlag::BLOCKS_SOUND);
            Tooltip(Get("editor.tooltip.wall.blocks_sound").c_str());

            FlagCheckbox(Get("wall.upper_lower_ignored_by_raycast").c_str(), wall, Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST);
            Tooltip(Get("editor.tooltip.wall.upper_lower_ignored_by_raycast").c_str());

            DrawCollisionFilter(wall.collisionFilter);
        }

        if (gatewayRequest != nullptr) DrawGatewaySection(wall, *gatewayRequest);

        // ── Information: tags, Object State ──────────────────────────────────
        if (InspectorSection(Get("inspector.information"), "Tags", static_cast<int>(wall.tagIds.size()), false)) {
            ImGui::PushID("WallTags");
            DrawTagsEditor(wall.tagIds);
            DrawObjectStateField(wall, Wall::WallFlag::SAVE_STATE);
            DrawShaderMaskField(wall, Wall::WallFlag::MASK_ONLY);

            bool automapSecret = wall.IsAutomapSecret();
            if (CheckboxRow(Get("wall.automap_secret").c_str(), &automapSecret)) wall.SetAutomapBit(WALL_AUTOMAP_SECRET, automapSecret);
            Tooltip(Get("editor.tooltip.wall.automap_secret").c_str());
            ImGui::PopID();
        }

        DrawEventSections(wall.events, wall.dispatches, EventOwnerKind::LINE, wall.id, draggable);

        ImGui::End();
        return deleteRequested;
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Linedef Editor
    // ─────────────────────────────────────────────────────────────────────────
    void DrawLevelEventSections(Level &level, const bool draggable) {
        const InspectorScope scope("level");
        ImGui::PushID("LevelEvents");
        DrawEventSections(level.worldSettings.events, level.worldSettings.dispatches, EventOwnerKind::LEVEL, ID{0}, draggable);
        ImGui::PopID();
    }

    void DrawEntityEventSections(Entity &entity, const bool draggable) {
        // Each list is one prefab field, overridden as a whole.
        if (InspectorSection(Get("events.title"), "Events", static_cast<int>(entity.events.size()), false)) {
            ImGui::PushID("Events");
            {
                PrefabField prefabField("events");
                DrawEventsEditor(entity.events, EventOwnerKind::ENTITY, entity.id);
            }
            ImGui::PopID();
        }

        if (InspectorSection(Get("dispatches.title"), "Dispatches", static_cast<int>(entity.dispatches.size()), false)) {
            ImGui::PushID("Dispatches");
            {
                PrefabField prefabField("dispatches");
                DrawDispatchesEditor(entity.dispatches, EventOwnerKind::ENTITY, entity.id, draggable);
            }
            ImGui::PopID();
        }
    }

    bool DrawLinedefEditor(Linedef &linedef, bool *open, const bool draggable, const char *windowId) {
        bool deleteRequested = false;

        ImGui::SetNextWindowSize(ImVec2(320, 0), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(InspectorWindowTitle(Get("linedef.title"), windowId).c_str(), windowId != nullptr ? nullptr : open, kInspectorFlags)) {
            ImGui::End();
            return false;
        }

        // ── Header: name, ID and the ⋮ menu ─────────────────────────────────
        const InspectorScope scope("linedef");

        if (InspectorNameRow(linedef.name, linedef.id, true, "editor.tooltip.inspector.name")) ImGui::OpenPopup("linedef_menu");

        if (ImGui::BeginPopup("linedef_menu")) {
            if (DangerMenuAction(Get("common.delete"), "editor.tooltip.linedef.delete")) {
                deleteRequested = true;
                if (open) *open = false;
            }
            ImGui::EndPopup();
        }

        // ── General ──────────────────────────────────────────────────────────
        if (InspectorSection(Get("inspector.general"), "General") && BeginProperties("##General")) {
            Property("");
            ImGui::Checkbox(Get("linedef.enabled").c_str(), &linedef.enabled);
            Tooltip(Get("editor.tooltip.linedef.enabled").c_str());

            Property(Get("editor.wall.length").c_str());
            ImGui::TextDisabled("%.2f", linedef.length);

            Property(Get("editor.wall.angle").c_str());
            ImGui::TextDisabled("%.2f", linedef.angle);

            // Nothing shares a linedef's ends, so they are edited directly.
            bool pointsChanged = false;

            Property(Get("linedef.start").c_str());
            pointsChanged |= InputOrDrag2("##Start", &linedef.start.x, draggable);

            Property(Get("linedef.end").c_str());
            pointsChanged |= InputOrDrag2("##End", &linedef.end.x, draggable);

            if (pointsChanged) linedef.RefreshDerived();

            EndProperties();
        }

        // ── Collision ────────────────────────────────────────────────────────
        const int collisionCount = static_cast<int>(linedef.collisionFilter.tags.size()) + linedef.blocksPathfinders + linedef.blocksRays;

        if (InspectorSection(Get("inspector.collision"), "Collision", collisionCount, false)) {
            CheckboxRow(Get("linedef.blocks_pathfinders").c_str(), &linedef.blocksPathfinders);
            Tooltip(Get("editor.tooltip.linedef.blocks_pathfinders").c_str());

            CheckboxRow(Get("linedef.blocks_rays").c_str(), &linedef.blocksRays);
            Tooltip(Get("editor.tooltip.linedef.blocks_rays").c_str());

            DrawCollisionFilter(linedef.collisionFilter);
        }

        // ── Information: Object State (linedefs have no tags) ────────────────
        if (InspectorSection(Get("inspector.information"), "Information", -1, false)) {
            ImGui::PushID("LinedefInformation");
            DrawObjectStateField(linedef.state, linedef.saveState);
            ImGui::PopID();
        }

        DrawEventSections(linedef.events, linedef.dispatches, EventOwnerKind::LINEDEF, linedef.id, draggable);

        ImGui::End();
        return deleteRequested;
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Prefab instance marks
    // ─────────────────────────────────────────────────────────────────────────
    namespace {
        constexpr ImU32 PREFAB_OVERRIDE_BAR = IM_COL32(60, 150, 255, 255);

        // A prefab action picked in the inspector (or another one that adds entities). Run by RunPrefabAction once
        // the window is drawn: it can add and remove entities and components.
        struct PrefabAction {
            enum class Kind { None, RevertPath, ApplyPath, RevertComponent, ApplyComponent, RestoreComponent, RevertAll, ApplyAll, Unpack, ApplyEntity, RestoreEntity, CreateCameraEntity, AddPlayerBody, PasteComponent };
            Kind kind = Kind::None;
            ID entityID = INVALID_ID;
            std::string path;
            int componentType = -1;
            std::uint64_t instanceID = 0;
        };

        struct PrefabFieldContext {
            bool active = false;
            ID entityID = INVALID_ID;
            std::string pathPrefix; // "entity/" or "<key>/<prefab id>/"
            std::vector<std::string> overridden;
        };

        PrefabFieldContext prefabFieldContext;
        PrefabAction pendingPrefabAction;

        void RunPendingPrefabAction() {
            const PrefabAction action = pendingPrefabAction;
            pendingPrefabAction = {};
            if (action.kind == PrefabAction::Kind::None) return;

            Level& level = LevelManager::CurrentLevel();
            Entity* entity = level.GetEntity(action.entityID);
            if (entity == nullptr) return;

            std::string error;
            bool ok = true;

            switch (action.kind) {
                case PrefabAction::Kind::RevertPath: Prefab::RevertOverride(level, *entity, action.path); break;
                case PrefabAction::Kind::ApplyPath: ok = Prefab::ApplyOverride(level, *entity, action.path, &error); break;
                case PrefabAction::Kind::RevertComponent: Prefab::RevertComponent(level, *entity, action.componentType, action.instanceID); break;
                case PrefabAction::Kind::ApplyComponent: ok = Prefab::ApplyComponent(level, *entity, action.componentType, action.instanceID, &error); break;
                case PrefabAction::Kind::RestoreComponent: Prefab::RestoreComponent(level, *entity, action.componentType, action.instanceID); break;
                case PrefabAction::Kind::RevertAll: Prefab::RevertAll(level, *entity); break;
                case PrefabAction::Kind::ApplyAll: ok = Prefab::ApplyAll(level, *entity, &error); break;
                case PrefabAction::Kind::Unpack: Prefab::Unpack(level, *entity); break;
                case PrefabAction::Kind::ApplyEntity: ok = Prefab::ApplyAddedEntity(level, action.entityID, &error); break;
                case PrefabAction::Kind::RestoreEntity: Prefab::RestoreEntity(level, *entity, static_cast<ID>(action.instanceID)); break;
                case PrefabAction::Kind::CreateCameraEntity:
                    PlayerCamera::CreateCameraEntity(level, action.entityID, action.instanceID, Get("component.player_controller.camera_entity.name"));
                    break;
                case PrefabAction::Kind::AddPlayerBody: PlayerCamera::AddBodyComponents(level, action.entityID); break;
                case PrefabAction::Kind::PasteComponent: ComponentClipboard::Paste(level, action.componentType, action.instanceID); break;
                case PrefabAction::Kind::None: break;
            }

            if (!ok) {
                spdlog::error("Prefab: {}", error);
                ShowNotification(error.c_str(), true);
            }
        }

        // Revert / Apply to Prefab for one component, on its card or window.
        void DrawPrefabComponentMenuItems(const Entity& entity, const int componentType, const std::uint64_t instanceID) {
            const bool added = Prefab::PrefabInstanceIDOf(entity, componentType, instanceID) == 0;
            const bool overridden = added || !Prefab::ComponentOverrides(LevelManager::CurrentLevel(), entity, componentType, instanceID).empty();

            if (ImGui::MenuItem(added ? "Remove (Revert)" : "Revert", nullptr, false, overridden))
                pendingPrefabAction = {PrefabAction::Kind::RevertComponent, entity.id, {}, componentType, instanceID};
            if (ImGui::MenuItem(added ? "Add to Prefab" : "Apply to Prefab", nullptr, false, overridden))
                pendingPrefabAction = {PrefabAction::Kind::ApplyComponent, entity.id, {}, componentType, instanceID};
        }
    }

    void BeginPrefabFields(Entity &entity, const int componentType, const std::uint64_t instanceID) {
        prefabFieldContext = {};
        if (!Prefab::IsLinked(LevelManager::CurrentLevel(), entity)) return;

        if (componentType < 0) {
            prefabFieldContext.active = true;
            prefabFieldContext.entityID = entity.id;
            prefabFieldContext.pathPrefix = "entity/";
            prefabFieldContext.overridden = Prefab::EntityOverrides(LevelManager::CurrentLevel(), entity);
            return;
        }

        const std::uint64_t prefabID = Prefab::PrefabInstanceIDOf(entity, componentType, instanceID);
        if (prefabID == 0) return; // added on the instance: the whole component is the override

        prefabFieldContext.active = true;
        prefabFieldContext.entityID = entity.id;
        prefabFieldContext.pathPrefix = std::string(Prefab::ComponentKey(componentType)) + "/" + std::to_string(prefabID) + "/";
        prefabFieldContext.overridden = Prefab::ComponentOverrides(LevelManager::CurrentLevel(), entity, componentType, instanceID);
    }

    void EndPrefabFields() {
        prefabFieldContext = {};
    }

    PrefabField::PrefabField(std::string fieldName) : field(std::move(fieldName)) {
        active = prefabFieldContext.active;
        if (!active) return;

        overridden = std::ranges::find(prefabFieldContext.overridden, field) != prefabFieldContext.overridden.end();
        startY = ImGui::GetCursorScreenPos().y;
        if (overridden) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::OverrideText());
    }

    PrefabField::~PrefabField() {
        if (!active) return;
        if (overridden) ImGui::PopStyleColor();

        const float endY = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
        if (endY <= startY) return;

        const ImVec2 windowPos = ImGui::GetWindowPos();
        const float windowWidth = ImGui::GetWindowWidth();

        if (overridden)
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(windowPos.x + 2.0f, startY),
                                                      ImVec2(windowPos.x + 5.0f, endY), PREFAB_OVERRIDE_BAR);

        const std::string popupID = "prefab_field_menu_" + field;

        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
            ImGui::IsMouseHoveringRect(ImVec2(windowPos.x, startY), ImVec2(windowPos.x + windowWidth, endY)) &&
            ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            ImGui::OpenPopup(popupID.c_str());

        if (ImGui::BeginPopup(popupID.c_str())) {
            const std::string path = prefabFieldContext.pathPrefix + field;
            ImGui::TextDisabled("%s", field.c_str());
            if (ImGui::MenuItem("Revert", nullptr, false, overridden))
                pendingPrefabAction = {PrefabAction::Kind::RevertPath, prefabFieldContext.entityID, path};
            if (ImGui::MenuItem("Apply to Prefab", nullptr, false, overridden))
                pendingPrefabAction = {PrefabAction::Kind::ApplyPath, prefabFieldContext.entityID, path};
            ImGui::EndPopup();
        }
    }

    void DrawPrefabInstanceBar(Entity &entity) {
        const Level& level = LevelManager::CurrentLevel();

        // Put under an instance by hand: not in its prefab yet.
        if (const Entity* root = level.GetEntity(Prefab::AddedTo(level, entity))) {
            ImGui::PushID("prefab_added_bar");
            ImGui::TextColored(EditorStyle::OverrideText(), Get("prefab.added_to").c_str(), root->prefabLink.prefab.c_str());
            if (ImGui::SmallButton(Get("prefab.apply_added").c_str())) pendingPrefabAction = {PrefabAction::Kind::ApplyEntity, entity.id};
            Tooltip(Get("editor.tooltip.prefab.apply_added").c_str());
            ImGui::Separator();
            ImGui::PopID();
        }

        if (!Prefab::IsLinked(level, entity)) return;
        const bool child = entity.prefabLink.IsChild();

        ImGui::PushID("prefab_instance_bar");

        ImGui::TextColored(EditorStyle::OverrideText(), "Prefab: %s", entity.prefabLink.prefab.c_str());
        if (Prefab::Get(entity.prefabLink.prefab) == nullptr)
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Prefab file missing - keeping the last saved values.");

        if (ImGui::SmallButton("Open"))
            MapEditorInternal::assetBrowser.RequestOpenPrefab(ProjectManager::GetAssetsPath() / entity.prefabLink.prefab);
        ImGui::SameLine();
        if (ImGui::SmallButton("Apply All")) pendingPrefabAction = {PrefabAction::Kind::ApplyAll, entity.id};
        Tooltip(Get(child ? "editor.tooltip.prefab.apply_all_child" : "editor.tooltip.prefab.apply_all").c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Revert All")) pendingPrefabAction = {PrefabAction::Kind::RevertAll, entity.id};
        Tooltip(Get(child ? "editor.tooltip.prefab.revert_all_child" : "editor.tooltip.prefab.revert_all").c_str());
        // The whole instance's, so on its top entity.
        if (!child) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Unpack")) pendingPrefabAction = {PrefabAction::Kind::Unpack, entity.id};
            Tooltip(Get("editor.tooltip.prefab.unpack").c_str());
        }

        // Prefab children this instance removed, each restorable.
        for (const Prefab::RemovedEntity& removed : Prefab::RemovedEntities(level, entity)) {
            ImGui::PushID(static_cast<int>(removed.prefabEntityID));
            ImGui::TextDisabled(Get("prefab.removed_child").c_str(), removed.name.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(Get("prefab.restore").c_str()))
                pendingPrefabAction = {PrefabAction::Kind::RestoreEntity, entity.id, {}, -1, removed.prefabEntityID};
            ImGui::PopID();
        }

        // Prefab components this instance removed, each restorable.
        for (const PrefabRemovedComponent& removed : entity.prefabLink.removed) {
            ImGui::PushID(std::to_string(removed.componentType).c_str());
            ImGui::PushID(std::to_string(removed.prefabInstanceID).c_str());
            ImGui::TextDisabled("Removed: %s", GetComponentDisplayName(removed.componentType).c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Restore"))
                pendingPrefabAction = {PrefabAction::Kind::RestoreComponent, entity.id, {}, removed.componentType, removed.prefabInstanceID};
            ImGui::PopID();
            ImGui::PopID();
        }

        ImGui::Separator();
        ImGui::PopID();
    }

    std::string PrefabCardLabel(const Entity &entity, const int componentType, const std::uint64_t instanceID, const std::string &label) {
        if (!Prefab::IsLinked(LevelManager::CurrentLevel(), entity) || componentType == CMP_TRANSFORM || componentType == CMP_UI_TRANSFORM) return label;
        return Prefab::PrefabInstanceIDOf(entity, componentType, instanceID) == 0 ? "+ " + label : label;
    }

    void DrawPrefabCardMarks(const Entity &entity, const int componentType, const std::uint64_t instanceID) {
        if (!Prefab::IsLinked(LevelManager::CurrentLevel(), entity)) return;

        const bool added = Prefab::PrefabInstanceIDOf(entity, componentType, instanceID) == 0 &&
                           componentType != CMP_TRANSFORM && componentType != CMP_UI_TRANSFORM;
        const bool overridden = added ||
            !Prefab::ComponentOverrides(LevelManager::CurrentLevel(), entity, componentType, instanceID).empty();

        if (overridden) {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float x = ImGui::GetWindowPos().x + 2.0f;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, min.y), ImVec2(x + 3.0f, max.y), PREFAB_OVERRIDE_BAR);
        }

    }

    bool HasPrefabAction() { return pendingPrefabAction.kind != PrefabAction::Kind::None; }

    void RunPrefabAction() { RunPendingPrefabAction(); }

    const char *PrefabActionLabelKey() {
        switch (pendingPrefabAction.kind) {
            case PrefabAction::Kind::CreateCameraEntity: return "editor.history.create_camera_entity";
            case PrefabAction::Kind::AddPlayerBody: return "editor.history.add_sprite_and_flipbook";
            case PrefabAction::Kind::PasteComponent: return "editor.history.paste_component_values";
            default: return "editor.history.prefab_action";
        }
    }

    // The ⋮ menu button: three dots drawn by hand, so no icon font is needed.
    bool MenuDotsButton(const char *id, const float size) {
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(size, size));

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        if (ImGui::IsItemHovered())
            drawList->AddRectFilled(min, ImVec2(min.x + size, min.y + size), ImGui::GetColorU32(ImGuiCol_ButtonHovered), 3.0f);

        const float radius = std::max(1.5f, size * 0.07f);
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
        for (int i = -1; i <= 1; ++i)
            drawList->AddCircleFilled(ImVec2(min.x + size * 0.5f, min.y + size * 0.5f + static_cast<float>(i) * size * 0.22f),
                                      radius, color);

        return pressed;
    }

    // The component's Persist Between Levels "take from level copy" flag, in
    // the current level.
    template<typename Storage>
    static bool *LevelCopyFlagIn(Storage &storage, const std::uint64_t instanceID) {
        auto *component = storage.GetInstance(instanceID);
        return component != nullptr ? &component->takeFromLevelCopy : nullptr;
    }

    static bool *LevelCopyFlagIn(ScriptComponentStorage &storage, const std::uint64_t instanceID) {
        ComponentScript *script = storage.GetByID(instanceID);
        return script != nullptr ? &script->takeFromLevelCopy : nullptr;
    }

    static bool *TakeFromLevelCopyFlag(const int componentType, const std::uint64_t instanceID) {
        Level &level = LevelManager::CurrentLevel();

        switch (componentType) {
#define TILKY_LEVEL_COPY_FLAG(Type, Bit, Storage, LabelKey) case Bit: return LevelCopyFlagIn(level.Storage, instanceID);
            TILKY_COMPONENTS(TILKY_LEVEL_COPY_FLAG)
#undef TILKY_LEVEL_COPY_FLAG
            default: return nullptr;
        }
    }

    void DrawPersistenceFields(Entity &entity) {
        ImGui::PushID("persistence");

        {
            PrefabField prefabField("persistent");
            FlagCheckbox(Get("entity.persist_between_levels").c_str(), entity, Entity::EntityFlag::PERSISTENT, false);
            Tooltip(Get("editor.tooltip.entity.persist_between_levels").c_str());
        }

        if (entity.HasFlag(Entity::EntityFlag::PERSISTENT)) {
            PrefabField prefabField("persistenceKey");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##PersistenceKey", Get("entity.persistence_key_hint").c_str(), &entity.persistenceKey);
            Tooltip(Get("editor.tooltip.entity.persistence_key").c_str());
        }

        // UI entities only: the world's post shaders cover them too.
        if (entity.componentsMask.test(static_cast<size_t>(CMP_UI_TRANSFORM))) {
            PrefabField prefabField("affectedByPostShaders");
            FlagCheckbox(Get("entity.affected_by_post_shaders").c_str(), entity, Entity::EntityFlag::AFFECTED_BY_POST_SHADERS, false);
            Tooltip(Get("editor.tooltip.entity.affected_by_post_shaders").c_str());
        }

        ImGui::PopID();
    }

    ComponentHeaderResult DrawComponentHeader(const Entity &entity, const ComponentHeader &header) {
        ComponentHeaderResult result;

        // Only a persistent entity has a level copy to take values from.
        bool *levelCopyFlag = entity.HasFlag(Entity::EntityFlag::PERSISTENT) ? TakeFromLevelCopyFlag(header.componentType, header.instanceID) : nullptr;

        // Remembered per type, so collapsing Transform once keeps every
        // entity's Transform collapsed. Each script file counts as its own type.
        std::string collapseKey = Prefab::ComponentKey(header.componentType);
        if (header.componentType == CMP_SCRIPT)
            if (const ComponentScript *script = LevelManager::CurrentLevel().scripts.GetByID(header.instanceID))
                collapseKey += ":" + script->fileName;
        std::set<std::string> &collapsed = MapEditorInternal::collapsedComponentTypes;
        const bool wasOpen = !collapsed.contains(collapseKey);

        ImGui::PushID(header.componentType);
        ImGui::PushID(std::to_string(header.instanceID).c_str());

        ImGui::Spacing();
        ImGui::SetNextItemOpen(wasOpen, ImGuiCond_Always);

        // Only the arrow and the hit area: the checkbox, the label and the
        // menu button are drawn over it below.
        PushQuietHeaderStyle();
        result.open = ImGui::CollapsingHeader("##component_header", ImGuiTreeNodeFlags_AllowOverlap);
        PopQuietHeaderStyle();

        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        if (result.open != wasOpen) {
            if (result.open) collapsed.erase(collapseKey);
            else collapsed.insert(collapseKey);
            MapEditorInternal::SaveUserSettings();
        }

        DrawPrefabCardMarks(entity, header.componentType, header.instanceID);
        if (header.onHeaderItem) header.onHeaderItem();

        const ImGuiStyle &style = ImGui::GetStyle();
        const float height = headerMax.y - headerMin.y;
        const float menuSize = height;
        // Where CollapsingHeader puts a label, so every foldout's lines up.
        float labelX = afterHeader.x + ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 3.0f;

        if (header.enabled != nullptr) {
            ImGui::SetCursorScreenPos(ImVec2(labelX, headerMin.y + (height - ImGui::GetFrameHeight()) * 0.5f));
            if (ImGui::Checkbox("##enabled", header.enabled)) result.enabledChanged = true;
            if (header.enabledTooltip != nullptr) Tooltip(header.enabledTooltip);
            labelX = ImGui::GetItemRectMax().x + style.ItemInnerSpacing.x;
        }

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(ImVec2(labelX, headerMin.y), ImVec2(headerMax.x - menuSize, headerMax.y), true);
        const ImVec2 labelPos(labelX, headerMin.y + (height - ImGui::GetTextLineHeight()) * 0.5f);
        const bool titleFont = EditorFrames::PushTitleFont(header.label.c_str());
        drawList->AddText(labelPos, EditorFrames::TitleColor(), header.label.c_str());
        const float labelWidth = ImGui::CalcTextSize(header.label.c_str()).x;
        if (titleFont) ImGui::PopFont();

        if (levelCopyFlag != nullptr && *levelCopyFlag) {
            const std::string marker = "  " + Get("entity.component_menu.level_copy_marker");
            drawList->AddText(ImVec2(labelPos.x + labelWidth, labelPos.y),
                              ImGui::GetColorU32(ImGuiCol_TextDisabled), marker.c_str());
        }

        drawList->PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(headerMax.x - menuSize, headerMin.y));
        if (MenuDotsButton("##component_menu_button", menuSize)) openMenu = true;
        Tooltip(Get("editor.tooltip.entity.component_menu").c_str());

        if (openMenu) ImGui::OpenPopup("component_menu");

        if (ImGui::BeginPopup("component_menu")) {
            ImGui::TextDisabled("%s", header.label.c_str());
            ImGui::Separator();

            if (ImGui::MenuItem(Get("entity.component_menu.copy_values").c_str()))
                ComponentClipboard::Copy(LevelManager::CurrentLevel(), header.componentType, header.instanceID);
            Tooltip(Get("editor.tooltip.entity.copy_component_values").c_str());

            // Run by RunPrefabAction, not here: as its own undo step, and with
            // several entities selected a pasted Transform must move only this one.
            const bool canPaste = ComponentClipboard::CanPaste(LevelManager::CurrentLevel(), header.componentType, header.instanceID);
            if (ImGui::MenuItem(Get("entity.component_menu.paste_values").c_str(), nullptr, false, canPaste))
                pendingPrefabAction = {PrefabAction::Kind::PasteComponent, entity.id, {}, header.componentType, header.instanceID};
            TooltipEvenDisabled(Get(canPaste ? "editor.tooltip.entity.paste_component_values"
                                    : header.componentType == CMP_SCRIPT ? "editor.tooltip.entity.paste_component_values_no_script"
                                    : "editor.tooltip.entity.paste_component_values_none").c_str());
            ImGui::Separator();

            if (ImGui::MenuItem(Get("entity.component_menu.move_up").c_str(), nullptr, false, header.canMoveUp))
                result.moveUpRequested = true;
            if (ImGui::MenuItem(Get("entity.component_menu.move_down").c_str(), nullptr, false, header.canMoveDown))
                result.moveDownRequested = true;

            if (Prefab::IsLinked(LevelManager::CurrentLevel(), entity) &&
                header.componentType != CMP_TRANSFORM && header.componentType != CMP_UI_TRANSFORM) {
                ImGui::Separator();
                DrawPrefabComponentMenuItems(entity, header.componentType, header.instanceID);
            }

            if (levelCopyFlag != nullptr) {
                ImGui::Separator();
                ImGui::MenuItem(Get("entity.component_menu.take_from_level_copy").c_str(), nullptr, levelCopyFlag);
                Tooltip(Get("editor.tooltip.entity.take_from_level_copy").c_str());
            }

            if (header.drawMenuItems) {
                ImGui::Separator();
                header.drawMenuItems();
            }

            ImGui::Separator();
            if (ImGui::MenuItem(Get("entity.component_menu.remove").c_str(), nullptr, false, header.canRemove))
                result.removeRequested = true;

            ImGui::EndPopup();
        }

        ImGui::SetCursorScreenPos(afterHeader);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));

        ImGui::PopID();
        ImGui::PopID();
        return result;
    }

    // The Parent field, like a sector's Parent Sector: picked from the list
    // or with Pick. Attaching keeps the entity where it is; from then on it
    // follows the parent (Level::UpdateEntityParenting, or
    // UISystem::UpdateAllTransforms for a UI entity under a UI entity).
    static void DrawEntityParentField(Entity &entity) {
        ImGui::PushID("EntityParent");

        Level &level = LevelManager::CurrentLevel();

        // Keyed by entity ID so an error doesn't follow the user to the next
        // entity they select.
        static ID lastParentEditEntityId = INVALID_ID;
        static bool parentRejected = false;

        if (lastParentEditEntityId != entity.id) {
            lastParentEditEntityId = entity.id;
            parentRejected = false;
        }

        const Entity *currentParent = entity.parentID != INVALID_ID ? level.GetEntity(entity.parentID) : nullptr;
        const std::string parentPreview = currentParent != nullptr ? DescribeEntity(*currentParent) : "(None)";

        ID requestedParent = currentParent != nullptr ? entity.parentID : INVALID_ID;
        const ID entityID = entity.id;

        const bool parentPicked = DrawLevelObjectRefField(
            Get("entity.parent_field").c_str(), requestedParent, parentPreview,
            MapEditorInternal::ObjectPickKind::ENTITY,
            entity.HasComponent<ComponentUITransform>() ? "editor.tooltip.ui.parent" : "editor.tooltip.entity.parent",
            [&level, entityID](ID &id, bool &changed) {
                for (const Entity &candidate : level.entities) {
                    // Not the entity itself, its descendants, or one of the other
                    // kind (UI entities only go under UI entities).
                    if (!level.CanParentEntity(entityID, candidate.id)) continue;

                    if (SearchCombo::Item(DescribeEntity(candidate).c_str(), candidate.id == id)) {
                        id = candidate.id;
                        changed = true;
                    }
                }
            },
            [entityID](const ID id) { return LevelManager::CurrentLevel().CanParentEntity(entityID, id); },
            "entity.parent_cycle_error"
        );

        // The list never offers a bad parent and the pick refuses one, so
        // this only fails if the level changed underneath.
        if (parentPicked) parentRejected = !level.SetEntityParent(entityID, requestedParent, true);

        if (parentRejected) WarningText(Get("entity.parent_cycle_error").c_str());

        if (const size_t children = level.GetEntityChildren(entityID).size(); children > 0)
            SmallMetaText("%s: %d", Get("entity.child_count").c_str(), static_cast<int>(children));

        ImGui::PopID();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Entity Editor
    // ─────────────────────────────────────────────────────────────────────────
    bool DrawEntityEditor(Entity &entity, EntityInspectorState &state, bool *open, const bool draggable) {
        particlePreviewAllowed = state.allowParticlePreview;
        bool deleteRequested = false;

        // UI entities have no place in the world: nothing that snaps to or
        // stands on it, and only the components UI uses.
        const bool uiEntity = entity.HasComponent<ComponentUITransform>();

        if (!state.embedded) ImGui::SetNextWindowSize(ImVec2(340, 0), ImGuiCond_FirstUseEver);
        const std::string entityWindowTitle = state.windowTitle.empty() ? Get("entity.title") : state.windowTitle;

        const bool windowVisible = state.embedded ? ImGui::BeginChild("##Inspector")
                                                  : ImGui::Begin(entityWindowTitle.c_str(), state.closeButton ? open : nullptr, kInspectorFlags);
        const auto endWindow = [&state] {
            if (state.embedded) ImGui::EndChild();
            else ImGui::End();
        };

        if (!windowVisible) {
            endWindow();
            return false;
        }

        if (state.drawExtras) state.drawExtras();

        DrawPrefabInstanceBar(entity);
        BeginPrefabFields(entity, -1, 0);

        // ── Header: enabled, name, ID and the ⋮ menu ────────────────────────
        const InspectorScope scope("entity");

        ImGui::PushID("entity_header");
        {
            // Entity-level active state (Lua: entity.enabled). Disabling
            // an Entity pauses every attached script's ticking without
            // touching each script's own enabled flag - see Entity::enabled.
            // The prefab mark covers the whole row.
            PrefabField prefabField("enabled");

            FlagCheckbox("##Enabled", entity, Entity::EntityFlag::ENABLED, false);
            Tooltip(Get("editor.tooltip.entity.enabled").c_str());
            ImGui::SameLine();

            if (InspectorNameRow(entity.name, entity.id, state.allowDelete, "editor.tooltip.inspector.name")) ImGui::OpenPopup("entity_menu");
        }

        if (state.allowDelete) {
            // Not the Delete key while typing: it deletes text there.
            bool deletePressed = state.allowDeleteKey && !ImGui::GetIO().WantTextInput && InputManager::GetKeyDown(SDL_SCANCODE_DELETE);

            if (ImGui::BeginPopup("entity_menu")) {
                if (DangerMenuAction(Get("common.delete"), "editor.tooltip.entity.common.delete")) deletePressed = true;
                ImGui::EndPopup();
            }

            if (deletePressed) {
                deleteRequested = true;
                if (open) *open = false;
            }
        }
        ImGui::PopID();

        DrawPersistenceFields(entity);

        // ── Snap to Wall / Snap to Floor, under Persist Between Levels ───────
        if (!uiEntity && (state.allowSnapToWall || state.allowSnapToFloor)) {
            ImGui::PushID("snap_buttons");

            using WallSnapStatus = EntityInspectorState::WallSnapStatus;

            const std::string wallLabel = Get(
                state.wallSnapStatus == WallSnapStatus::Picking ? "entity.snap_to_wall_cancel"
                : state.wallSnapStatus == WallSnapStatus::Snapped ? "entity.disable_wall_snap"
                : "entity.snap_to_wall");
            const std::string floorLabel = Get("entity.snap_to_floor");
            const std::string centreLabel = Get("entity.centre_in_sector");

            // Side by side, each as wide as its label plus an even share of
            // the spare room. Centralise on Sector comes with Snap to Floor;
            // when the row can't fit every label it goes on a row of its own.
            // Snap to Floor is a toggle: drawn pressed while on, greyed while
            // Height Mode holds the entity instead.
            struct SnapButton { const std::string* label; const char* tooltip; bool* request; bool on = false; bool disabled = false; };
            std::vector<SnapButton> buttons;
            if (state.allowSnapToWall)
                buttons.push_back({&wallLabel,
                    state.wallSnapStatus == WallSnapStatus::Picking ? "editor.tooltip.entity.snap_to_wall_cancel"
                    : state.wallSnapStatus == WallSnapStatus::Snapped ? "editor.tooltip.entity.disable_wall_snap"
                    : "editor.tooltip.entity.snap_to_wall",
                    &state.wallSnapButtonRequested});
            if (state.allowSnapToFloor) {
                buttons.push_back({&floorLabel,
                    state.snapToFloorBlocked ? "editor.tooltip.entity.snap_to_floor_blocked"
                    : state.snapToFloorOn ? "editor.tooltip.entity.snap_to_floor_on"
                    : "editor.tooltip.entity.snap_to_floor",
                    &state.snapToFloorRequested, state.snapToFloorOn && !state.snapToFloorBlocked, state.snapToFloorBlocked});
                buttons.push_back({&centreLabel, "editor.tooltip.entity.centre_in_sector", &state.centreInSectorRequested});
            }

            const ImGuiStyle& style = ImGui::GetStyle();
            const auto LabelWidth = [&](const SnapButton& button) {
                return ImGui::CalcTextSize(button.label->c_str()).x + style.FramePadding.x * 2.0f;
            };

            const auto DrawRow = [&](const size_t first, const size_t last) {
                const float available = ImGui::GetContentRegionAvail().x;
                float needed = style.ItemSpacing.x * static_cast<float>(last - first - 1);
                for (size_t i = first; i < last; ++i) needed += LabelWidth(buttons[i]);
                const float extra = std::max(0.0f, available - needed) / static_cast<float>(last - first);

                for (size_t i = first; i < last; ++i) {
                    if (i > first) ImGui::SameLine();
                    const SnapButton& button = buttons[i];
                    if (button.on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                    ImGui::BeginDisabled(button.disabled);
                    if (ImGui::Button(button.label->c_str(), ImVec2(LabelWidth(button) + extra, 0.0f)))
                        *button.request = true;
                    ImGui::EndDisabled();
                    if (button.on) ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("%s", Get(button.tooltip).c_str());
                }
            };

            float rowNeeded = style.ItemSpacing.x * static_cast<float>(buttons.size() - 1);
            for (const SnapButton& button : buttons) rowNeeded += LabelWidth(button);

            if (buttons.size() > 1 && rowNeeded > ImGui::GetContentRegionAvail().x) {
                DrawRow(0, buttons.size() - 1);
                DrawRow(buttons.size() - 1, buttons.size());
            }
            else DrawRow(0, buttons.size());

            // A second row while snapped: Gap, Switch Sides.
            if (state.allowSnapToWall && state.wallSnapStatus == WallSnapStatus::Snapped && BeginProperties("##WallSnap")) {
                const std::string switchLabel = Get("entity.switch_sides");

                Property(Get("entity.wall_gap").c_str());
                FieldWidth(WidthBeforeButtons({switchLabel.c_str()}));

                if (ImGui::DragFloat("##WallSnapGap", &state.wallSnapGap, 0.01f, 0.0f, 1000.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp))
                    state.wallSnapGapChanged = true;
                Tooltip(Get("editor.tooltip.entity.wall_gap").c_str());

                ImGui::SameLine();
                if (ImGui::Button(switchLabel.c_str())) state.switchSidesRequested = true;
                Tooltip(Get("editor.tooltip.entity.switch_sides").c_str());

                EndProperties();
            }

            ImGui::PopID();
        }

        // ── Height Mode, under the snap buttons ──────────────────────────────
        // A Transform field, drawn here rather than in its foldout. Prefab
        // marks are the Transform's; the component foldouts below start
        // their own.
        if (ComponentTransform *transform = uiEntity ? nullptr : entity.GetComponent<ComponentTransform>()) {
            ImGui::PushID("height_mode");
            BeginPrefabFields(entity, CMP_TRANSFORM, transform->instanceID);

            if (BeginProperties("##HeightMode")) {
                PrefabField prefabField("heightMode");

                const std::string modeNames[] = {
                    Get("entity.height_mode.free"),
                    Get("entity.height_mode.floor"),
                    Get("entity.height_mode.ceiling")
                };
                const char *modeLabels[] = {modeNames[0].c_str(), modeNames[1].c_str(), modeNames[2].c_str()};

                int mode = static_cast<int>(transform->heightMode);
                if (mode < 0 || mode > 2) mode = 0;

                Property(Get("entity.height_mode").c_str());
                if (SearchCombo::Combo("##HeightModeCombo", &mode, modeLabels, 3)) {
                    transform->heightMode = static_cast<HeightMode>(mode);
                    transform->isDirty = true;
                }
                Tooltip(Get("editor.tooltip.entity.height_mode").c_str());

                EndProperties();
            }

            // A Rigidbody wins: say so rather than leave it silently ignored.
            if (transform->heightMode != HeightMode::FREE && entity.HasComponent<ComponentRigidbody>()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", Get("entity.height_mode.rigidbody_note").c_str());
                ImGui::PopStyleColor();
            }

            ImGui::PopID();
        }

        // ── Components ───────────────────────────────────────────────────────
        // One foldout per component instance, Unity style. An entity can have
        // several of every type except the Transforms; headers of the same type
        // can be dragged onto each other to reorder them - the first one is
        // what entity.<component> returns in Lua. Removing and moving wait
        // until every section is drawn: they shift components around in
        // their storages.
        struct ComponentDragPayload {
            int componentType;
            std::uint64_t instanceID;
        };

        struct PendingComponentChange {
            enum class Kind { None, Remove, Move };
            Kind kind = Kind::None;
            int componentType = -1;
            std::uint64_t instanceID = 0;
            size_t newIndex = 0;
        };
        PendingComponentChange pendingChange;

        // The on/off flag the header's checkbox shows, for the components
        // that have one. Collider, Camera and Player Controller need more
        // than the write, so the checkbox edits a copy.
        auto DrawComponentFoldout = [&](
            const std::string &label,
            const int componentType,
            const std::uint64_t instanceID,
            const size_t indexInType,
            const size_t countInType
        ) {
            BeginPrefabFields(entity, componentType, instanceID);

            const bool movable = componentType != CMP_TRANSFORM && componentType != CMP_UI_TRANSFORM;

            ComponentHeader header;
            header.label = PrefabCardLabel(entity, componentType, instanceID, label);
            header.componentType = componentType;
            header.instanceID = instanceID;
            header.canMoveUp = movable && indexInType > 0;
            header.canMoveDown = movable && indexInType + 1 < countInType;

            bool enabled = true;
            const std::string enabledTooltip = Get("editor.tooltip.entity.component_enabled");
            header.enabledTooltip = enabledTooltip.c_str();

            switch (componentType) {
                case CMP_SPRITE:
                    if (const auto *c = entity.GetComponentInstance<ComponentSprite>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_SCRIPT:
                    if (const auto *c = entity.GetScript(instanceID)) { enabled = c->enabled; header.enabled = &enabled; }
                    break;
                case CMP_COLLIDER:
                    if (const auto *c = entity.GetComponentInstance<ComponentCollider>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_CAMERA:
                    if (const auto *c = entity.GetComponentInstance<ComponentCamera>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_PLAYER_CONTROLLER:
                    if (const auto *c = entity.GetComponentInstance<ComponentPlayerController>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_PATHFINDER:
                    if (const auto *c = entity.GetComponentInstance<ComponentPathfinder>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_MONSTER_AI:
                    if (const auto *c = entity.GetComponentInstance<ComponentMonsterAI>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_PARTICLE_EMITTER:
                    if (const auto *c = entity.GetComponentInstance<ComponentParticleEmitter>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_LIGHT:
                    if (const auto *c = entity.GetComponentInstance<ComponentLight>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                case CMP_UI_SPRITE:
                    if (const auto *c = entity.GetComponentInstance<ComponentUISprite>(instanceID)) { enabled = c->isActive; header.enabled = &enabled; }
                    break;
                default: break;
            }

            if (componentType == CMP_UI_TRANSFORM) {
                header.drawMenuItems = [&entity] {
                    if (!ImGui::MenuItem(Get("editor.ui.transform.reset_all").c_str())) return;

                    if (auto *c = entity.GetComponent<ComponentUITransform>()) {
                        const ComponentUITransform defaults;
                        c->position = defaults.position;
                        c->rotation = defaults.rotation;
                        c->scale = defaults.scale;
                        c->opacity = defaults.opacity;
                        c->anchorMin = defaults.anchorMin;
                        c->anchorMax = defaults.anchorMax;
                        c->pivot = defaults.pivot;
                    }
                };
            }

            if (movable) {
                header.onHeaderItem = [&] {
                    if (ImGui::BeginDragDropSource()) {
                        const ComponentDragPayload payload{componentType, instanceID};
                        ImGui::SetDragDropPayload("TILKY_COMPONENT", &payload, sizeof(payload));
                        ImGui::TextUnformatted(label.c_str());
                        ImGui::EndDragDropSource();
                    }

                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload("TILKY_COMPONENT")) {
                            const auto *payload = static_cast<const ComponentDragPayload *>(dropped->Data);
                            if (payload->componentType == componentType && payload->instanceID != instanceID)
                                pendingChange = {PendingComponentChange::Kind::Move, componentType, payload->instanceID, indexInType};
                        }

                        // An asset from the Asset Browser fills this component's
                        // file field: a texture a Sprite's front slot, a model a
                        // Model, a sound an Audio Source, a flipbook a Flipbook.
                        const auto acceptAsset = [](const AssetKind kind) -> std::optional<std::string> {
                            const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(kind));
                            if (dropped == nullptr) return std::nullopt;
                            return AssetBrowser::ToAssetReference(static_cast<const char *>(dropped->Data), kind);
                        };

                        switch (componentType) {
                            case CMP_SPRITE:
                                if (const auto reference = acceptAsset(AssetKind::Texture))
                                    if (auto *c = entity.GetComponentInstance<ComponentSprite>(instanceID)) c->textureFileNames[0] = *reference;
                                break;
                            case CMP_MODEL:
                                if (const auto reference = acceptAsset(AssetKind::Model))
                                    if (auto *c = entity.GetComponentInstance<ComponentModel>(instanceID)) c->fileName = *reference;
                                break;
                            case CMP_COLLIDER:
                                // Only a Mesh has a file.
                                if (const auto *collider = entity.GetComponentInstance<ComponentCollider>(instanceID);
                                    collider != nullptr && collider->type == COLLIDERTYPE_MESH)
                                    if (const auto reference = acceptAsset(AssetKind::Model))
                                        if (auto *c = entity.GetComponentInstance<ComponentCollider>(instanceID)) c->meshFile = *reference;
                                break;
                            case CMP_AUDIO_SOURCE:
                                if (const auto reference = acceptAsset(AssetKind::Sound))
                                    if (auto *c = entity.GetComponentInstance<ComponentAudioSource>(instanceID)) c->soundFileName = *reference;
                                break;
                            case CMP_MODEL_ANIMATION:
                                if (const auto reference = acceptAsset(AssetKind::ModelAnimation))
                                    if (auto *c = entity.GetComponentInstance<ComponentModelAnimation>(instanceID)) c->animationFile = *reference;
                                break;
                            case CMP_FLIPBOOK:
                                if (const auto reference = acceptAsset(AssetKind::Flipbook))
                                    if (auto *c = entity.GetComponentInstance<ComponentFlipbook>(instanceID)) {
                                        // A list gets it as a new row.
                                        if (c->flipbooks.empty()) c->flipbookFileName = *reference;
                                        else AddFlipbookRow(*c, *reference);
                                    }
                                break;
                            case CMP_UI_SPRITE:
                                if (const auto reference = acceptAsset(AssetKind::Texture))
                                    if (auto *c = entity.GetComponentInstance<ComponentUISprite>(instanceID)) c->texture = *reference;
                                break;
                            case CMP_UI_TEXT:
                                if (const auto reference = acceptAsset(AssetKind::Font))
                                    if (auto *c = entity.GetComponentInstance<ComponentUIText>(instanceID)) c->font = *reference;
                                break;
                            default: break;
                        }

                        ImGui::EndDragDropTarget();
                    }

                    Tooltip(Get("editor.tooltip.entity.component_drag").c_str());
                };
            }

            const ComponentHeaderResult result = DrawComponentHeader(entity, header);

            if (result.enabledChanged) {
                Level &level = LevelManager::CurrentLevel();

                switch (componentType) {
                    case CMP_SPRITE:
                        if (auto *c = entity.GetComponentInstance<ComponentSprite>(instanceID)) c->isActive = enabled;
                        break;
                    case CMP_SCRIPT:
                        if (auto *c = entity.GetScript(instanceID)) c->enabled = enabled;
                        break;
                    // Through SetActive, so physics moves it in or out of the active colliders.
                    case CMP_COLLIDER: level.colliders.SetActive(instanceID, enabled); break;
                    case CMP_CAMERA:
                        if (auto *c = entity.GetComponentInstance<ComponentCamera>(instanceID)) {
                            c->isActive = enabled;
                            if (enabled) level.ActivateCamera(*c);
                        }
                        break;
                    case CMP_PLAYER_CONTROLLER:
                        if (auto *c = entity.GetComponentInstance<ComponentPlayerController>(instanceID)) {
                            c->isActive = enabled;
                            if (enabled) level.ActivatePlayerController(*c);
                        }
                        break;
                    case CMP_PATHFINDER:
                        if (auto *c = entity.GetComponentInstance<ComponentPathfinder>(instanceID)) c->isActive = enabled;
                        break;
                    case CMP_PARTICLE_EMITTER:
                        if (auto *c = entity.GetComponentInstance<ComponentParticleEmitter>(instanceID)) c->isActive = enabled;
                        break;
                    case CMP_LIGHT:
                        if (auto *c = entity.GetComponentInstance<ComponentLight>(instanceID)) c->isActive = enabled;
                        break;
                    case CMP_MONSTER_AI:
                        if (auto *c = entity.GetComponentInstance<ComponentMonsterAI>(instanceID)) c->isActive = enabled;
                        break;
                    case CMP_UI_SPRITE:
                        if (auto *c = entity.GetComponentInstance<ComponentUISprite>(instanceID)) c->isActive = enabled;
                        break;
                    default: break;
                }
            }

            if (result.removeRequested)
                pendingChange = {PendingComponentChange::Kind::Remove, componentType, instanceID};
            if (result.moveUpRequested)
                pendingChange = {PendingComponentChange::Kind::Move, componentType, instanceID, indexInType - 1};
            if (result.moveDownRequested)
                pendingChange = {PendingComponentChange::Kind::Move, componentType, instanceID, indexInType + 1};

            if (result.open) {
                ImGui::PushID(componentType);
                ImGui::PushID(std::to_string(instanceID).c_str());
                DrawComponentFields(entity, componentType, instanceID, draggable);
                ImGui::PopID();
                ImGui::PopID();
            }
        };

        // "Sprite", or "Sprite 1", "Sprite 2"... when there are several.
        auto DrawComponentFoldouts = [&](const int componentType, const std::string &name, const std::vector<std::uint64_t> &instances) {
            for (size_t i = 0; i < instances.size(); ++i) {
                const std::string label = instances.size() > 1 ? name + " " + std::to_string(i + 1) : name;
                DrawComponentFoldout(label, componentType, instances[i], i, instances.size());
            }
        };

#define DRAW_ENTITY_COMPONENT_FOLDOUTS(Type, Bit, Storage, LabelKey) \
        if constexpr (Bit != CMP_SCRIPT) DrawComponentFoldouts(Bit, Get(LabelKey), ComponentInstancesOf<Type>(entity));

        TILKY_UI_COMPONENTS(DRAW_ENTITY_COMPONENT_FOLDOUTS)
        TILKY_NORMAL_COMPONENTS(DRAW_ENTITY_COMPONENT_FOLDOUTS)

#undef DRAW_ENTITY_COMPONENT_FOLDOUTS

        // Scripts are labelled by their file instead of the component name.
        {
            std::vector<std::uint64_t> scriptIDs;
            std::vector<std::string> scriptLabels;

            for (const ComponentScript *script : entity.GetScripts()) {
                scriptIDs.push_back(script->instanceID);
                scriptLabels.push_back(script->fileName.empty()
                    ? std::string("Script (unassigned)")
                    : std::filesystem::path(script->fileName).filename().string());
            }

            for (size_t i = 0; i < scriptIDs.size(); ++i)
                DrawComponentFoldout(scriptLabels[i], CMP_SCRIPT, scriptIDs[i], i, scriptIDs.size());
        }

        BeginPrefabFields(entity, -1, 0);

        switch (pendingChange.kind) {
            case PendingComponentChange::Kind::Remove:
                RemoveEditorComponentByType(entity, pendingChange.componentType, pendingChange.instanceID);
                break;
            case PendingComponentChange::Kind::Move:
                MoveComponentInstance(pendingChange.componentType, pendingChange.instanceID, pendingChange.newIndex);
                break;
            case PendingComponentChange::Kind::None: break;
        }

        // "Add component..." - picking a type adds it straight away.
        {
            ImGui::PushID("add_component_combo");

            std::array<std::string, CMP_COUNT> componentNames{};

#define FILL_COMPONENT_NAME(Type, Bit, Storage, LabelKey) \
            componentNames[Bit] = Get(LabelKey);
            if (uiEntity) {
                TILKY_UI_COMPONENTS(FILL_COMPONENT_NAME)
                // The two others UI uses; a Flipbook plays on its Images.
                for (const int type : {CMP_SCRIPT, CMP_FLIPBOOK}) componentNames[type] = GetComponentDisplayName(type);
            }
            else {
                TILKY_NORMAL_COMPONENTS(FILL_COMPONENT_NAME)
            }
#undef FILL_COMPONENT_NAME

            ImGui::Spacing();

            // A searchable dropdown drawn as a full-width button, like the
            // sector inspector's Add Script.
            const std::string addLabel = Get("entity.add_component");
            const ImVec2 buttonPos = ImGui::GetCursorScreenPos();
            const ImVec2 buttonSize(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
            ImDrawList *drawList = ImGui::GetWindowDrawList();

            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_Button));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
            FieldWidth(-FLT_MIN);
            const bool addOpen = SearchCombo::Begin("##AddComponent", "", ImGuiComboFlags_NoArrowButton);
            ImGui::PopStyleColor(2);

            // Into the inspector's own list: the open dropdown is another window.
            const ImVec2 labelSize = ImGui::CalcTextSize(addLabel.c_str());
            drawList->AddText(ImVec2(buttonPos.x + (buttonSize.x - labelSize.x) * 0.5f, buttonPos.y + (buttonSize.y - labelSize.y) * 0.5f),
                              ImGui::GetColorU32(ImGuiCol_Text), addLabel.c_str());

            if (addOpen) {
                for (int i = 0; i < CMP_COUNT; i++) {
                    if (i == CMP_TRANSFORM || i == CMP_UI_TRANSFORM || componentNames[i].empty()) continue;
                    if (SearchCombo::Item(componentNames[i].c_str())) AddEditorComponentByType(entity, i);
                }
                SearchCombo::End();
            }

            ImGui::PopID();
        }

        // ── Information: tags, Object State ──────────────────────────────────
        if (InspectorSection(Get("inspector.information"), "Tags", static_cast<int>(entity.tagIds.size()), false)) {
            ImGui::PushID("EntityTags");
            {
                PrefabField prefabField("tags");
                DrawTagsEditor(entity.tagIds);
            }
            // Parent. A prefab field on an instance's children only: its top
            // entity's is its own. Not in the prefab window, whose list moves
            // entities. A UI layout's entities have one.
            if (!LevelManager::IsCurrentLevelScoped() || (uiEntity && MapEditorInternal::UIEditedLayout() == &LevelManager::CurrentLevel())) {
                std::optional<PrefabField> prefabField;
                if (entity.prefabLink.IsChild()) prefabField.emplace("parent");
                DrawEntityParentField(entity);
            }
            {
                PrefabField prefabField("state");
                DrawObjectStateField(entity, Entity::EntityFlag::SAVE_STATE);
            }
            {
                // A UI entity only reaches the mask while it's drawn under the
                // post shaders.
                PrefabField prefabField("shaderMask");
                DrawShaderMaskField(entity, Entity::EntityFlag::MASK_ONLY,
                                    !uiEntity || entity.HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS));
            }
            ImGui::PopID();
        }

        // ── Events / Dispatches ──────────────────────────────────────────────
        DrawEntityEventSections(entity, draggable);

        // A .lua dropped anywhere on the inspector is added as a new Script
        // component, as on the sector inspector (a field's own drop target,
        // being smaller, still takes its drop).
        if (ImGuiWindow* window = ImGui::GetCurrentWindow(); ImGui::BeginDragDropTargetCustom(window->InnerRect, window->ID)) {
            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Script))) {
                ComponentScript &script = entity.AddScript();
                script.enabled = true;
                script.fileName = AssetBrowser::ToAssetReference(static_cast<const char *>(payload->Data), AssetKind::Script);
                script.publicValues.clear();
                script.schemaHash = 0;
                LevelSystem::ReconcileScriptPublicValues(script);
            }
            ImGui::EndDragDropTarget();
        }

        // A Revert/Apply picked from the bar, a card or a field runs once the
        // caller is done with the entity (RunPrefabAction).
        EndPrefabFields();

        endWindow();
        return deleteRequested;
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  UI component fields
    // ─────────────────────────────────────────────────────────────────────────

    // Float3Row for two fields, limited to min..max (both 0: no limit).
    static Float3RowResult Float2Row(const std::string &label, const char *id, float *v, const float speed,
                                     const float min, const float max, const char *format, const char *tooltipKey) {
        Float3RowResult result;
        RowLabel(label.c_str());

        ImGui::SetNextItemWidth(WidthBeforeReset());
        result.changed = ImGui::DragFloat2(id, v, speed, min, max, format);
        Tooltip(Get(tooltipKey).c_str());

        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        result.reset = ResetIconButton(id);
        return result;
    }

    // A UI colour: RGBA 0..1 (`hdr`: may go above 1), filling the value column.
    static void UIColorRow(const std::string &label, Vector4 &color, const char *tooltipKey, const bool hdr = false) {
        RowLabel(label.c_str());
        ImGui::ColorEdit4(("##" + label).c_str(), &color.x,
                          ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_Float |
                          (hdr ? ImGuiColorEditFlags_HDR : 0) |
                          CompactColorFlags(ImGui::GetContentRegionAvail().x, 4));
        Tooltip(Get(tooltipKey).c_str());
    }

    struct UIAnchorPreset {
        const char *labelKey;
        Vector2 min;
        Vector2 max;
    };

    // The first nine, where min and max meet, are the pivot's presets too.
    static constexpr int UI_POINT_PRESET_COUNT = 9;
    static const UIAnchorPreset UI_ANCHOR_PRESETS[] = {
        {"editor.ui.anchor.top_left",           {0.0f, 0.0f}, {0.0f, 0.0f}},
        {"editor.ui.anchor.top_center",         {0.5f, 0.0f}, {0.5f, 0.0f}},
        {"editor.ui.anchor.top_right",          {1.0f, 0.0f}, {1.0f, 0.0f}},
        {"editor.ui.anchor.middle_left",        {0.0f, 0.5f}, {0.0f, 0.5f}},
        {"editor.ui.anchor.center",             {0.5f, 0.5f}, {0.5f, 0.5f}},
        {"editor.ui.anchor.middle_right",       {1.0f, 0.5f}, {1.0f, 0.5f}},
        {"editor.ui.anchor.bottom_left",        {0.0f, 1.0f}, {0.0f, 1.0f}},
        {"editor.ui.anchor.bottom_center",      {0.5f, 1.0f}, {0.5f, 1.0f}},
        {"editor.ui.anchor.bottom_right",       {1.0f, 1.0f}, {1.0f, 1.0f}},
        {"editor.ui.anchor.horizontal_stretch", {0.0f, 0.5f}, {1.0f, 0.5f}},
        {"editor.ui.anchor.vertical_stretch",   {0.5f, 0.0f}, {0.5f, 1.0f}},
        {"editor.ui.anchor.full_stretch",       {0.0f, 0.0f}, {1.0f, 1.0f}},
    };

    // A dropdown of the first `count` presets as little pictures, three a row.
    // Its preview names the preset min and max are at. `drawBelow` adds to the
    // open list. Returns the one clicked, or null.
    static const UIAnchorPreset *UIAnchorPresetRow(const std::string &label, const int count, const Vector2 &min, const Vector2 &max,
                                                   const std::function<void()> &drawBelow = {}) {
        const UIAnchorPreset *picked = nullptr;
        const auto same = [](const Vector2 &a, const Vector2 &b) { return a.x == b.x && a.y == b.y; };

        const char *currentKey = "editor.ui.anchor.custom";
        for (int i = 0; i < count; ++i)
            if (same(UI_ANCHOR_PRESETS[i].min, min) && same(UI_ANCHOR_PRESETS[i].max, max)) currentKey = UI_ANCHOR_PRESETS[i].labelKey;

        if (!ImGui::BeginCombo(LabelRow(label).c_str(), Get(currentKey).c_str(), ImGuiComboFlags_HeightLargest)) return nullptr;

        constexpr float buttonSize = 34.0f;
        constexpr float iconSize = 24.0f;
        constexpr ImU32 markColor = IM_COL32(95, 175, 255, 255);

        for (int i = 0; i < count; ++i) {
            const UIAnchorPreset &preset = UI_ANCHOR_PRESETS[i];

            if (i == UI_POINT_PRESET_COUNT) ImGui::Separator();
            if (i % 3 != 0) ImGui::SameLine();

            ImGui::PushID(i);
            if (ImGui::Button("##preset", ImVec2(buttonSize, buttonSize))) {
                picked = &preset;
                ImGui::CloseCurrentPopup();
            }
            Tooltip(Get(preset.labelKey).c_str());

            const ImVec2 itemMin = ImGui::GetItemRectMin();
            const ImVec2 boxMin(itemMin.x + (buttonSize - iconSize) * 0.5f, itemMin.y + (buttonSize - iconSize) * 0.5f);
            const ImVec2 markMin(boxMin.x + preset.min.x * iconSize, boxMin.y + preset.min.y * iconSize);
            const ImVec2 markMax(boxMin.x + preset.max.x * iconSize, boxMin.y + preset.max.y * iconSize);

            ImDrawList *drawList = ImGui::GetWindowDrawList();
            drawList->AddRect(boxMin, ImVec2(boxMin.x + iconSize, boxMin.y + iconSize), ImGui::GetColorU32(ImGuiCol_TextDisabled));
            if (same(preset.min, preset.max)) drawList->AddCircleFilled(markMin, 3.0f, markColor);
            else {
                drawList->AddRectFilled(markMin, markMax, IM_COL32(95, 175, 255, 110));
                drawList->AddRect(markMin, markMax, markColor);
            }
            ImGui::PopID();
        }

        if (drawBelow) drawBelow();

        ImGui::EndCombo();
        return picked;
    }

    // The element's own box, with a dot to drag for the pivot.
    static void DrawUIPivotDiagram(Vector2 &pivot) {
        constexpr float size = 110.0f;

        ImGui::Separator();
        ImGui::InvisibleButton("##UIPivotDiagram", ImVec2(size, size));
        const ImVec2 boxMin = ImGui::GetItemRectMin();
        const ImVec2 boxMax = ImGui::GetItemRectMax();

        if (ImGui::IsItemActive()) {
            const ImVec2 mouse = ImGui::GetMousePos();
            pivot = {std::clamp((mouse.x - boxMin.x) / size, 0.0f, 1.0f), std::clamp((mouse.y - boxMin.y) / size, 0.0f, 1.0f)};
        }
        Tooltip(Get("editor.ui.transform.pivot_diagram_hint").c_str());

        const ImU32 lineColor = ImGui::GetColorU32(ImGuiCol_Border);
        const ImVec2 middle((boxMin.x + boxMax.x) * 0.5f, (boxMin.y + boxMax.y) * 0.5f);
        const ImVec2 dot(boxMin.x + pivot.x * size, boxMin.y + pivot.y * size);

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_FrameBg));
        drawList->AddLine(ImVec2(middle.x, boxMin.y), ImVec2(middle.x, boxMax.y), lineColor);
        drawList->AddLine(ImVec2(boxMin.x, middle.y), ImVec2(boxMax.x, middle.y), lineColor);
        drawList->AddRect(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        drawList->AddCircleFilled(dot, 5.0f, IM_COL32(90, 220, 255, 255));
        drawList->AddCircle(dot, 5.0f, IM_COL32(20, 20, 20, 255), 0, 1.5f);
    }

    static void DrawUITransformFields(ComponentUITransform &transform, const bool prefabChild) {
        // An instance's own place is never a prefab field; its children's is.
        std::optional<PrefabField> placeField;
        if (prefabChild) placeField.emplace("position");
        if (Float2Row(Get("editor.ui.transform.position"), "##UIPosition", &transform.position.x, 1.0f, 0.0f, 0.0f, "%.1f",
                      "editor.ui.transform.tooltip_position").reset) transform.position = {0.0f, 0.0f};

        placeField.reset();
        if (prefabChild) placeField.emplace("rotation");
        RowLabel(Get("editor.ui.transform.rotation").c_str());
        ImGui::SetNextItemWidth(WidthBeforeReset());
        ImGui::DragFloat("##UIRotation", &transform.rotation, 1.0f, 0.0f, 0.0f, "%.2f deg");
        Tooltip(Get("editor.ui.transform.tooltip_rotation").c_str());
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        if (ResetIconButton("##UIRotation")) transform.rotation = 0.0f;
        placeField.reset();

        {
            PrefabField prefabField("opacity");
            ImGui::SliderFloat(LabelRow(Get("editor.ui.transform.opacity")).c_str(), &transform.opacity, 0.0f, 1.0f, "%.2f",
                               ImGuiSliderFlags_AlwaysClamp);
            Tooltip(Get("editor.ui.transform.tooltip_opacity").c_str());
        }

        {
            // No limits: a negative scale flips the element. In pixels, so whole steps.
            PrefabField prefabField("scale");
            if (Float2Row(Get("editor.ui.transform.scale"), "##UIScale", &transform.scale.x, 1.0f, 0.0f, 0.0f, "%.1f",
                          "editor.ui.transform.tooltip_scale").reset) transform.scale = {1.0f, 1.0f};
        }
        {
            PrefabField prefabField("anchorMin");
            if (Float2Row(Get("editor.ui.transform.anchor_min"), "##UIAnchorMin", &transform.anchorMin.x, 0.001f, 0.0f, 1.0f, "%.3f",
                          "editor.ui.transform.tooltip_anchor_min").reset) transform.anchorMin = {0.5f, 0.5f};
        }
        {
            PrefabField prefabField("anchorMax");
            if (Float2Row(Get("editor.ui.transform.anchor_max"), "##UIAnchorMax", &transform.anchorMax.x, 0.001f, 0.0f, 1.0f, "%.3f",
                          "editor.ui.transform.tooltip_anchor_max").reset) transform.anchorMax = {0.5f, 0.5f};
        }

        if (const UIAnchorPreset *preset = UIAnchorPresetRow(Get("editor.ui.transform.anchor_presets"),
                                                             static_cast<int>(std::size(UI_ANCHOR_PRESETS)),
                                                             transform.anchorMin, transform.anchorMax)) {
            transform.anchorMin = preset->min;
            transform.anchorMax = preset->max;
        }

        // Typed values can be out of range, and Max may not be before Min.
        transform.anchorMin.x = std::clamp(transform.anchorMin.x, 0.0f, 1.0f);
        transform.anchorMin.y = std::clamp(transform.anchorMin.y, 0.0f, 1.0f);
        transform.anchorMax.x = std::clamp(transform.anchorMax.x, transform.anchorMin.x, 1.0f);
        transform.anchorMax.y = std::clamp(transform.anchorMax.y, transform.anchorMin.y, 1.0f);

        {
            PrefabField prefabField("pivot");
            if (Float2Row(Get("editor.ui.transform.pivot"), "##UIPivot", &transform.pivot.x, 0.001f, 0.0f, 1.0f, "%.3f",
                          "editor.ui.transform.tooltip_pivot").reset) transform.pivot = {0.5f, 0.5f};
        }

        if (const UIAnchorPreset *preset = UIAnchorPresetRow(Get("editor.ui.transform.pivot_presets"), UI_POINT_PRESET_COUNT,
                                                             transform.pivot, transform.pivot,
                                                             [&transform] { DrawUIPivotDiagram(transform.pivot); }))
            transform.pivot = preset->min;

        transform.pivot.x = std::clamp(transform.pivot.x, 0.0f, 1.0f);
        transform.pivot.y = std::clamp(transform.pivot.y, 0.0f, 1.0f);

        BeginSection(Get("editor.ui.transform.resolved").c_str());
        RowLabel(Get("editor.ui.transform.resolved_position").c_str());
        ImGui::TextDisabled("%.3f, %.3f", transform.resolvedPosition.x, transform.resolvedPosition.y);
        Tooltip(Get("editor.ui.transform.tooltip_resolved").c_str());
        RowLabel(Get("editor.ui.transform.resolved_size").c_str());
        ImGui::TextDisabled("%.3f, %.3f", transform.resolvedSize.x, transform.resolvedSize.y);
        Tooltip(Get("editor.ui.transform.tooltip_resolved").c_str());
        EndSection();
    }

    constexpr std::pair<UIFillMode, const char *> kUIFillModeOptions[] = {
        {UIFillMode::NONE, "editor.ui.sprite.fill.none"},
        {UIFillMode::HORIZONTAL, "editor.ui.sprite.fill.horizontal"},
        {UIFillMode::VERTICAL, "editor.ui.sprite.fill.vertical"},
        {UIFillMode::RADIAL, "editor.ui.sprite.fill.radial"}
    };

    constexpr std::pair<UIFillOrigin, const char *> kUIFillHorizontalOrigins[] = {
        {UIFillOrigin::LEFT, "editor.ui.sprite.origin.left"},
        {UIFillOrigin::RIGHT, "editor.ui.sprite.origin.right"}
    };

    constexpr std::pair<UIFillOrigin, const char *> kUIFillVerticalOrigins[] = {
        {UIFillOrigin::BOTTOM, "editor.ui.sprite.origin.bottom"},
        {UIFillOrigin::TOP, "editor.ui.sprite.origin.top"}
    };

    constexpr std::pair<UIFillOrigin, const char *> kUIFillRadialOrigins[] = {
        {UIFillOrigin::TOP, "editor.ui.sprite.origin.top"},
        {UIFillOrigin::RIGHT, "editor.ui.sprite.origin.right"},
        {UIFillOrigin::BOTTOM, "editor.ui.sprite.origin.bottom"},
        {UIFillOrigin::LEFT, "editor.ui.sprite.origin.left"}
    };

    constexpr std::pair<UITextAlignX, const char *> kUITextAlignXOptions[] = {
        {UITextAlignX::LEFT, "editor.ui.text.align.left"},
        {UITextAlignX::CENTER, "editor.ui.text.align.center"},
        {UITextAlignX::RIGHT, "editor.ui.text.align.right"}
    };

    constexpr std::pair<UITextAlignY, const char *> kUITextAlignYOptions[] = {
        {UITextAlignY::TOP, "editor.ui.text.align.top"},
        {UITextAlignY::MIDDLE, "editor.ui.text.align.middle"},
        {UITextAlignY::BOTTOM, "editor.ui.text.align.bottom"}
    };

    static void DrawUIDrawOrder(int &drawOrder) {
        PrefabField prefabField("drawOrder");
        ImGui::DragInt(LabelRow(Get("editor.ui.sprite.draw_order")).c_str(), &drawOrder, 0.1f);
        Tooltip(Get("editor.tooltip.ui.sprite.draw_order").c_str());
    }

    // How much of the image is drawn: a mode, where it starts and an amount,
    // typed or from variables.
    static void DrawUISpriteFill(ComponentUISprite &sprite) {
        BeginSection(Get("editor.ui.sprite.fill").c_str());
        {
            PrefabField prefabField("fillMode");
            if (DrawEnumCombo(LabelRow(Get("editor.ui.sprite.fill_mode")).c_str(), sprite.fillMode, kUIFillModeOptions))
                sprite.fillOrigin = sprite.fillMode == UIFillMode::VERTICAL ? UIFillOrigin::BOTTOM
                                  : sprite.fillMode == UIFillMode::RADIAL ? UIFillOrigin::TOP : UIFillOrigin::LEFT;
            Tooltip(Get("editor.tooltip.ui.sprite.fill_mode").c_str());
        }

        if (sprite.fillMode != UIFillMode::NONE) {
            {
                PrefabField prefabField("fillOrigin");
                const std::string label = LabelRow(Get("editor.ui.sprite.fill_origin"));
                if (sprite.fillMode == UIFillMode::HORIZONTAL) DrawEnumCombo(label.c_str(), sprite.fillOrigin, kUIFillHorizontalOrigins);
                else if (sprite.fillMode == UIFillMode::VERTICAL) DrawEnumCombo(label.c_str(), sprite.fillOrigin, kUIFillVerticalOrigins);
                else DrawEnumCombo(label.c_str(), sprite.fillOrigin, kUIFillRadialOrigins);
                Tooltip(Get("editor.tooltip.ui.sprite.fill_origin").c_str());
            }
            if (sprite.fillMode == UIFillMode::RADIAL) {
                PrefabField prefabField("fillClockwise");
                CheckboxRow(Get("editor.ui.sprite.fill_clockwise").c_str(), &sprite.fillClockwise);
                Tooltip(Get("editor.tooltip.ui.sprite.fill_clockwise").c_str());
            }

            if (sprite.fillVariable == 0) {
                PrefabField prefabField("fillAmount");
                ImGui::SliderFloat(LabelRow(Get("editor.ui.sprite.fill_amount")).c_str(), &sprite.fillAmount, 0.0f, 1.0f, "%.2f",
                                   ImGuiSliderFlags_AlwaysClamp);
                Tooltip(Get("editor.tooltip.ui.sprite.fill_amount").c_str());
            }
            {
                PrefabField prefabField("fillVariable");
                RowLabel(Get("editor.ui.sprite.fill_variable").c_str());
                DrawEventVariablePicker("##FillVariable", sprite.fillVariable, -FLT_MIN);
                Tooltip(Get("editor.tooltip.ui.sprite.fill_variable").c_str());
            }
            if (sprite.fillVariable != 0) {
                {
                    PrefabField prefabField("fillMaxVariable");
                    RowLabel(Get("editor.ui.sprite.fill_max_variable").c_str());
                    DrawEventVariablePicker("##FillMaxVariable", sprite.fillMaxVariable, -FLT_MIN);
                    Tooltip(Get("editor.tooltip.ui.sprite.fill_max_variable").c_str());
                }
                if (sprite.fillMaxVariable == 0) {
                    PrefabField prefabField("fillMax");
                    ImGui::DragFloat(LabelRow(Get("editor.ui.sprite.fill_max")).c_str(), &sprite.fillMax, 1.0f, 0.0f, 0.0f, "%.2f");
                    Tooltip(Get("editor.tooltip.ui.sprite.fill_max").c_str());
                }
                SmallMetaText("%s %.0f%%", Get("editor.ui.text.shows").c_str(), LevelManager::CurrentLevel().ShownFillAmount(sprite) * 100.0f);
            }
        }
        EndSection();
    }

    // How the texture is put on the rectangle.
    static void DrawUISpriteImageFields(ComponentUISprite &sprite) {
        BeginSection(Get("editor.ui.sprite.image").c_str());
        ImGui::BeginDisabled(sprite.tiled);
        {
            PrefabField prefabField("keepAspect");
            CheckboxRow(Get("editor.ui.sprite.keep_aspect").c_str(), &sprite.keepAspect);
            Tooltip(Get("editor.tooltip.ui.sprite.keep_aspect").c_str());
        }
        ImGui::EndDisabled();
        {
            PrefabField prefabField("tiled");
            CheckboxRow(Get("editor.ui.sprite.tiled").c_str(), &sprite.tiled);
            Tooltip(Get("editor.tooltip.ui.sprite.tiled").c_str());
        }
        if (sprite.tiled) {
            PrefabField prefabField("tileScale");
            ImGui::DragFloat(LabelRow(Get("editor.ui.sprite.tile_scale")).c_str(), &sprite.tileScale, 0.01f, 0.01f, 100.0f, "%.2f",
                             ImGuiSliderFlags_AlwaysClamp);
            Tooltip(Get("editor.tooltip.ui.sprite.tile_scale").c_str());
        }
        {
            PrefabField prefabField("flipX");
            CheckboxRow(Get("editor.ui.sprite.flip_x").c_str(), &sprite.flipX);
            Tooltip(Get("editor.tooltip.ui.sprite.flip_x").c_str());
        }
        {
            PrefabField prefabField("flipY");
            CheckboxRow(Get("editor.ui.sprite.flip_y").c_str(), &sprite.flipY);
            Tooltip(Get("editor.tooltip.ui.sprite.flip_y").c_str());
        }
        {
            PrefabField prefabField("scrollSpeed");
            if (Float2Row(Get("editor.ui.sprite.scroll_speed"), "##ScrollSpeed", &sprite.scrollSpeed.x, 0.01f, 0.0f, 0.0f, "%.2f",
                          "editor.tooltip.ui.sprite.scroll_speed").reset) sprite.scrollSpeed = {0.0f, 0.0f};
        }
        EndSection();
    }

    // `transform` is the owner's, for Set Native Size; may be null.
    static void DrawUISpriteFields(ComponentUISprite &sprite, ComponentUITransform *transform) {
        {
            PrefabField prefabField("texture");
            RowLabel(Get("inspector.texture").c_str());
            MapEditorInternal::DrawTextureThumbnailField(sprite.texture, MapEditorInternal::textureFieldSize, nullptr, [&] {
                const auto *texture = sprite.texture.empty() ? nullptr : MapEditorInternal::GetEditorTexture(sprite.texture);
                if (texture == nullptr || transform == nullptr || texture->width <= 0 || texture->height <= 0) {
                    ImGui::NewLine(); // ends the line Clear left open
                    return;
                }

                const bool stretched = transform->anchorMin.x != transform->anchorMax.x || transform->anchorMin.y != transform->anchorMax.y;
                ImGui::BeginDisabled(stretched);
                if (ImGui::SmallButton(Get("editor.ui.sprite.native_size").c_str()))
                    transform->scale = {static_cast<float>(texture->width), static_cast<float>(texture->height)};
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
                    ShowWrappedTooltip(Get(stretched ? "editor.tooltip.ui.sprite.native_size_stretched" : "editor.tooltip.ui.sprite.native_size").c_str());
            });
        }

        if (sprite.texture.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            SmallMetaText("%s", Get(sprite.fillWhenEmpty ? "editor.ui.sprite.no_texture" : "editor.ui.sprite.no_texture_no_fill").c_str());
            ImGui::PopTextWrapPos();
        }
        else if (MapEditorInternal::GetEditorTexture(sprite.texture) == nullptr) WarningText(Get("editor.ui.sprite.missing_texture").c_str());

        {
            PrefabField prefabField("color");
            UIColorRow(Get("editor.ui.sprite.color"), sprite.color, "editor.tooltip.ui.sprite.color", true);
        }
        {
            PrefabField prefabField("fillWhenEmpty");
            CheckboxRow(Get("editor.ui.sprite.fill_when_empty").c_str(), &sprite.fillWhenEmpty);
            Tooltip(Get("editor.tooltip.ui.sprite.fill_when_empty").c_str());
        }
        DrawUIDrawOrder(sprite.drawOrder);

        DrawUISpriteFill(sprite);
        DrawUISpriteImageFields(sprite);
    }

    // Where the text sits in its rectangle, and how it stands out.
    static void DrawUITextStyleFields(ComponentUIText &text) {
        BeginSection(Get("editor.ui.text.layout").c_str());
        {
            PrefabField prefabField("alignX");
            DrawEnumCombo(LabelRow(Get("editor.ui.text.align_x")).c_str(), text.alignX, kUITextAlignXOptions);
            Tooltip(Get("editor.tooltip.ui.text.align_x").c_str());
        }
        {
            PrefabField prefabField("alignY");
            DrawEnumCombo(LabelRow(Get("editor.ui.text.align_y")).c_str(), text.alignY, kUITextAlignYOptions);
            Tooltip(Get("editor.tooltip.ui.text.align_y").c_str());
        }
        {
            PrefabField prefabField("wordWrap");
            CheckboxRow(Get("editor.ui.text.word_wrap").c_str(), &text.wordWrap);
            Tooltip(Get("editor.tooltip.ui.text.word_wrap").c_str());
        }
        {
            PrefabField prefabField("shrinkToFit");
            CheckboxRow(Get("editor.ui.text.shrink_to_fit").c_str(), &text.shrinkToFit);
            Tooltip(Get("editor.tooltip.ui.text.shrink_to_fit").c_str());
        }
        EndSection();

        BeginSection(Get("editor.ui.text.effects").c_str());
        {
            PrefabField prefabField("shadow");
            CheckboxRow(Get("editor.ui.text.shadow").c_str(), &text.shadow);
            Tooltip(Get("editor.tooltip.ui.text.shadow").c_str());
        }
        if (text.shadow) {
            {
                PrefabField prefabField("shadowColor");
                UIColorRow(Get("editor.ui.text.shadow_color"), text.shadowColor, "editor.tooltip.ui.text.shadow_color");
            }
            {
                PrefabField prefabField("shadowOffset");
                if (Float2Row(Get("editor.ui.text.shadow_offset"), "##ShadowOffset", &text.shadowOffset.x, 0.1f, 0.0f, 0.0f, "%.1f",
                              "editor.tooltip.ui.text.shadow_offset").reset) text.shadowOffset = ComponentUIText{}.shadowOffset;
            }
        }
        {
            PrefabField prefabField("outline");
            CheckboxRow(Get("editor.ui.text.outline").c_str(), &text.outline);
            Tooltip(Get("editor.tooltip.ui.text.outline").c_str());
        }
        if (text.outline) {
            {
                PrefabField prefabField("outlineColor");
                UIColorRow(Get("editor.ui.text.outline_color"), text.outlineColor, "editor.tooltip.ui.text.outline_color");
            }
            {
                PrefabField prefabField("outlineThickness");
                ImGui::DragFloat(LabelRow(Get("editor.ui.text.outline_thickness")).c_str(), &text.outlineThickness, 0.05f, 0.0f, 50.0f, "%.1f",
                                 ImGuiSliderFlags_AlwaysClamp);
                Tooltip(Get("editor.tooltip.ui.text.outline_thickness").c_str());
            }
        }
        EndSection();
    }

    static void DrawUITextFields(ComponentUIText &text) {
        {
            PrefabField prefabField("text");
            const ImVec2 editorMin = ImGui::GetCursorScreenPos();
            ImGui::InputTextMultiline("##UITextEditor", &text.text, ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 5.0f),
                                      ImGuiInputTextFlags_AllowTabInput);

            if (text.text.empty() && !ImGui::IsItemActive()) {
                const ImVec2 padding = ImGui::GetStyle().FramePadding;
                ImGui::GetWindowDrawList()->AddText(ImVec2(editorMin.x + padding.x, editorMin.y + padding.y),
                                                    ImGui::GetColorU32(ImGuiCol_TextDisabled), Get("editor.ui.text.hint").c_str());
            }
        }
        {
            PrefabField prefabField("font");
            MapEditorInternal::DrawAssetField(Get("editor.ui.text.font").c_str(), text.font, AssetKind::Font);
            if (text.font.empty()) SmallMetaText("%s", Get("editor.ui.text.default_font").c_str());
        }
        {
            PrefabField prefabField("fontSize");
            if (ImGui::DragFloat(LabelRow(Get("editor.ui.text.font_size")).c_str(), &text.fontSize, 0.25f, 0.0f, 1000.0f, "%.1f"))
                text.fontSize = std::max(0.0f, text.fontSize);
            Tooltip(Get("editor.tooltip.ui.text.font_size").c_str());
        }
        {
            PrefabField prefabField("color");
            UIColorRow(Get("editor.ui.text.color"), text.color, "editor.tooltip.ui.text.color");
        }
        DrawUIDrawOrder(text.drawOrder);

        DrawUITextStyleFields(text);

        // Instead of the text above: prefix + a variable's value + suffix.
        BeginSection(Get("editor.ui.text.variable_section").c_str());
        {
            PrefabField prefabField("variable");
            RowLabel(Get("editor.ui.text.variable").c_str());
            DrawEventVariablePicker("##Variable", text.variable, -FLT_MIN);
            Tooltip(Get("editor.ui.text.tooltip.variable").c_str());
        }

        ImGui::BeginDisabled(text.variable == 0);
        {
            PrefabField prefabField("prefix");
            ImGui::InputText(LabelRow(Get("editor.ui.text.prefix")).c_str(), &text.prefix);
            Tooltip(Get("editor.ui.text.tooltip.prefix").c_str());
        }
        {
            PrefabField prefabField("suffix");
            ImGui::InputText(LabelRow(Get("editor.ui.text.suffix")).c_str(), &text.suffix);
            Tooltip(Get("editor.ui.text.tooltip.suffix").c_str());
        }
        ImGui::EndDisabled();

        if (text.variable != 0)
            SmallMetaText("%s %s", Get("editor.ui.text.shows").c_str(), LevelManager::CurrentLevel().ShownUIText(text).c_str());
        EndSection();
    }

    // One state's tint and texture.
    static void DrawUIButtonState(const char *labelKey, const char *tooltipKey, const char *colorField, Vector4 &color,
                                  const char *textureField, std::string &texture,
                                  const char *textureTooltipKey = "editor.tooltip.ui.button.texture") {
        ImGui::PushID(colorField);
        BeginSection(Get(labelKey).c_str());
        {
            PrefabField prefabField(colorField);
            UIColorRow(Get("editor.ui.button.tint"), color, tooltipKey);
        }
        {
            PrefabField prefabField(textureField);
            RowLabel(Get("editor.ui.button.texture").c_str());
            MapEditorInternal::DrawTextureThumbnailField(texture, MapEditorInternal::textureFieldSize,
                                                         Get(textureTooltipKey).c_str());
        }
        EndSection();
        ImGui::PopID();
    }

    // A button's or toggle's.
    static void DrawUIButtonSounds(std::string &hoverSound, std::string &clickSound) {
        BeginSection(Get("editor.ui.button.sounds").c_str());
        {
            PrefabField prefabField("hoverSound");
            MapEditorInternal::DrawAssetField(Get("editor.ui.button.hover_sound").c_str(), hoverSound, AssetKind::Sound);
            Tooltip(Get("editor.tooltip.ui.button.hover_sound").c_str());
        }
        {
            PrefabField prefabField("clickSound");
            MapEditorInternal::DrawAssetField(Get("editor.ui.button.click_sound").c_str(), clickSound, AssetKind::Sound);
            Tooltip(Get("editor.tooltip.ui.button.click_sound").c_str());
        }
        EndSection();
    }

    static void DrawUIButtonFields(Entity &entity, ComponentUIButton &button) {
        if (LevelManager::CurrentLevel().ui_toggles.Has(entity.id)) WarningText(Get("editor.ui.button.has_toggle").c_str());
        else if (LevelManager::CurrentLevel().ui_buttons.Get(entity.id) != &button) WarningText(Get("editor.ui.button.not_first").c_str());
        else if (!entity.HasComponent<ComponentUISprite>()) WarningText(Get("editor.ui.button.no_sprite").c_str());

        {
            PrefabField prefabField("interactable");
            CheckboxRow(Get("editor.ui.button.interactable").c_str(), &button.interactable);
            Tooltip(Get("editor.tooltip.ui.button.interactable").c_str());
        }

        DrawUIButtonState("editor.ui.button.normal", "editor.tooltip.ui.button.normal",
                          "normalColor", button.normalColor, "normalTexture", button.normalTexture);
        DrawUIButtonState("editor.ui.button.hover", "editor.tooltip.ui.button.hover",
                          "hoverColor", button.hoverColor, "hoverTexture", button.hoverTexture);
        DrawUIButtonState("editor.ui.button.pressed", "editor.tooltip.ui.button.pressed",
                          "pressedColor", button.pressedColor, "pressedTexture", button.pressedTexture);
        DrawUIButtonState("editor.ui.button.disabled", "editor.tooltip.ui.button.disabled",
                          "disabledColor", button.disabledColor, "disabledTexture", button.disabledTexture);

        DrawUIButtonSounds(button.hoverSound, button.clickSound);
    }

    // One of a toggle's two sets of looks. `jsonNames`: the colour and texture
    // fields' names in the level file, state by state.
    static void DrawUIToggleLooks(const char *titleKey, UIToggleLooks &looks, const std::array<const char *, 8> &jsonNames,
                                  const char *textureNoteKey) {
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (!MiniHeader(Get(titleKey).c_str())) return;

        if (textureNoteKey != nullptr) {
            ImGui::PushTextWrapPos(0.0f);
            SmallMetaText("%s", Get(textureNoteKey).c_str());
            ImGui::PopTextWrapPos();
        }

        const char *textureTooltip = "editor.tooltip.ui.toggle.texture";
        DrawUIButtonState("editor.ui.button.normal", "editor.tooltip.ui.button.normal",
                          jsonNames[0], looks.normalColor, jsonNames[1], looks.normalTexture, textureTooltip);
        DrawUIButtonState("editor.ui.button.hover", "editor.tooltip.ui.toggle.hover",
                          jsonNames[2], looks.hoverColor, jsonNames[3], looks.hoverTexture, textureTooltip);
        DrawUIButtonState("editor.ui.button.pressed", "editor.tooltip.ui.toggle.pressed",
                          jsonNames[4], looks.pressedColor, jsonNames[5], looks.pressedTexture, textureTooltip);
        DrawUIButtonState("editor.ui.button.disabled", "editor.tooltip.ui.button.disabled",
                          jsonNames[6], looks.disabledColor, jsonNames[7], looks.disabledTexture, textureTooltip);
        ImGui::TreePop();
    }

    static void DrawUIToggleFields(Entity &entity, ComponentUIToggle &toggle) {
        Level &level = LevelManager::CurrentLevel();

        if (level.ui_toggles.Get(entity.id) != &toggle) WarningText(Get("editor.ui.toggle.not_first").c_str());
        else if (!entity.HasComponent<ComponentUISprite>()) WarningText(Get("editor.ui.toggle.no_sprite").c_str());

        {
            PrefabField prefabField("interactable");
            CheckboxRow(Get("editor.ui.button.interactable").c_str(), &toggle.interactable);
            Tooltip(Get("editor.tooltip.ui.toggle.interactable").c_str());
        }

        // With a variable the level starts with the variable's value, so
        // that's what shows.
        const float *value = toggle.variable != 0 ? level.GetEventVariableValue(toggle.variable) : nullptr;
        {
            PrefabField prefabField("state");
            if (value != nullptr) {
                bool shown = *value != 0.0f;
                ImGui::BeginDisabled();
                CheckboxRow(Get("editor.ui.toggle.state").c_str(), &shown);
                ImGui::EndDisabled();
            }
            else CheckboxRow(Get("editor.ui.toggle.state").c_str(), &toggle.state);
            Tooltip(Get(value != nullptr ? "editor.tooltip.ui.toggle.state_from_variable" : "editor.tooltip.ui.toggle.state").c_str());
        }
        {
            PrefabField prefabField("variable");
            RowLabel(Get("editor.ui.toggle.variable").c_str());
            DrawEventVariablePicker("##ToggleVariable", toggle.variable, -FLT_MIN);
            Tooltip(Get("editor.tooltip.ui.toggle.variable").c_str());
        }

        DrawUIToggleLooks("editor.ui.toggle.off", toggle.off,
                          {"offNormalColor", "offNormalTexture", "offHoverColor", "offHoverTexture",
                           "offPressedColor", "offPressedTexture", "offDisabledColor", "offDisabledTexture"}, nullptr);
        DrawUIToggleLooks("editor.ui.toggle.on", toggle.on,
                          {"onNormalColor", "onNormalTexture", "onHoverColor", "onHoverTexture",
                           "onPressedColor", "onPressedTexture", "onDisabledColor", "onDisabledTexture"}, "editor.ui.toggle.on_textures");

        DrawUIButtonSounds(toggle.hoverSound, toggle.clickSound);
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Component fields
    // ─────────────────────────────────────────────────────────────────────────
    void DrawComponentFields(Entity &entity, const int componentType, const std::uint64_t instanceID, const bool _draggable) {
        constexpr bool draggable = true;

        // Sprite/Model/Collider/AudioSource sit at an offset from the Transform.
        auto DrawOffsetRow = [&](Vector3 &offset, const char* tooltipKey = "editor.tooltip.component.offset", const float speed = 1.0f) {
            {
                PrefabField prefabField("offset");
                if (Float3Row(Get("component.offset"), "##offset", &offset.x, draggable, speed, Get(tooltipKey).c_str()).reset) offset = {0.0f, 0.0f, 0.0f};
            }
        };

        // Sprite and Model.
        auto DrawShadowModeRow = [](ShadowMode& shadow) {
            PrefabField prefabField("shadow");
            const std::string labels[] = {Get("component.shadow.none"), Get("component.shadow.blob"), Get("component.shadow.outline")};
            const int value = static_cast<int>(shadow);
            if (SearchCombo::Begin(LabelRow(Get("component.shadow")).c_str(), labels[value].c_str())) {
                for (int i = 0; i < 3; ++i)
                    if (SearchCombo::Item(labels[i].c_str(), value == i)) shadow = static_cast<ShadowMode>(i);
                SearchCombo::End();
            }
            Tooltip(Get("editor.tooltip.component.shadow").c_str());
        };

        // ════════════════════════════════════════════════════════════════════
        //  Transform
        // ════════════════════════════════════════════════════════════════════
        if (componentType == CMP_TRANSFORM) {
            auto* c = entity.GetComponent<ComponentTransform>();

            if (c) {
                // An instance's own place is never a prefab field; its children's is.
                std::optional<PrefabField> placeField;
                if (entity.prefabLink.IsChild()) placeField.emplace("position");

                if (const Float3RowResult row = Float3Row(Get("component.transform.position"), "##pos", &c->position.x, draggable); row.changed || row.reset) {
                    if (row.reset) c->position = {0.0f, 0.0f, 0.0f};
                    c->isDirty = true;
                }

                placeField.reset();
                if (entity.prefabLink.IsChild()) placeField.emplace("rotation");

                static ID rotationEditorOwner = INVALID_ENTITY_ID;
                static Vector3 rotationEuler = {0.0f, 0.0f, 0.0f};

                // Re-read too when something else (the runtime editor's rotate
                // gizmo, a script) changed the rotation, or the next edit here
                // would write the stale angles back over it. Two quaternions
                // are the same rotation when |dot| is 1.
                const Quaternion shownRotation = Quaternion::FromEulerDegrees(rotationEuler.x, rotationEuler.y, rotationEuler.z);
                const Quaternion actualRotation = c->rotation.Normalized();
                const float rotationDot =
                    shownRotation.x * actualRotation.x + shownRotation.y * actualRotation.y +
                    shownRotation.z * actualRotation.z + shownRotation.w * actualRotation.w;

                if (rotationEditorOwner != c->ownerID || std::abs(rotationDot) < 0.99999f) {
                    rotationEditorOwner = c->ownerID;
                    rotationEuler = c->rotation.ToEulerDegrees();
                }

                if (const Float3RowResult row = Float3Row(Get("component.transform.rotation"), "##rotation", &rotationEuler.x, draggable); row.changed || row.reset) {
                    if (row.reset) rotationEuler = {0.0f, 0.0f, 0.0f};
                    c->rotation = Quaternion::FromEulerDegrees(rotationEuler.x, rotationEuler.y, rotationEuler.z);
                    c->isDirty = true;
                }
                placeField.reset();

                {
                    PrefabField prefabField("scale");

                    // A multiplier (1 = as authored), so small steps.
                    constexpr float TRANSFORM_SCALE_SPEED = 0.01f;
                    if (const Float3RowResult row = Float3Row(Get("component.transform.scale"), "##scale", &c->scale.x, draggable, TRANSFORM_SCALE_SPEED);
                        row.changed || row.reset) {
                        if (row.reset) c->scale = {1.0f, 1.0f, 1.0f};
                        c->isDirty = true;
                    }
                }
            }
            else ImGui::TextDisabled("Transform component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  UI components
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_UI_TRANSFORM) {
            if (auto *c = entity.GetComponent<ComponentUITransform>()) DrawUITransformFields(*c, entity.prefabLink.IsChild());
        }
        else if (componentType == CMP_UI_SPRITE) {
            if (auto *c = entity.GetComponentInstance<ComponentUISprite>(instanceID))
                DrawUISpriteFields(*c, entity.GetComponent<ComponentUITransform>());
        }
        else if (componentType == CMP_UI_TEXT) {
            if (auto *c = entity.GetComponentInstance<ComponentUIText>(instanceID)) DrawUITextFields(*c);
        }
        else if (componentType == CMP_UI_BUTTON) {
            if (auto *c = entity.GetComponentInstance<ComponentUIButton>(instanceID)) DrawUIButtonFields(entity, *c);
        }
        else if (componentType == CMP_UI_TOGGLE) {
            if (auto *c = entity.GetComponentInstance<ComponentUIToggle>(instanceID)) DrawUIToggleFields(entity, *c);
        }

        // ════════════════════════════════════════════════════════════════════
        //  Sprite
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_SPRITE) {
            auto *c = entity.GetComponentInstance<ComponentSprite>(instanceID);

            if (c) {
                int directionMode = 0;

                if (c->sideCount == SIDECOUNT_SINGLE) directionMode = 0;
                else if (c->sideCount == SIDECOUNT_90) directionMode = 1;
                else if (c->sideCount == SIDECOUNT_45) directionMode = 2;
                else {
                    c->sideCount = SIDECOUNT_SINGLE;
                    directionMode = 0;
                }

                const std::string singleText = Get("component.sprite.directions.single");
                const std::string sided90Text = Get("component.sprite.directions.90");
                const std::string sided45Text = Get("component.sprite.directions.45");

                const char *directionModes[] = {
                    singleText.c_str(),
                    sided90Text.c_str(),
                    sided45Text.c_str()
                };

                {
                    PrefabField prefabField("sideCount");
                    RowLabel(Get("component.sprite.directional").c_str());

                    if (SearchCombo::Combo("##sprite_direction_mode", &directionMode, directionModes, 3)) {
                        if (directionMode == 0) c->sideCount = SIDECOUNT_SINGLE;
                        else if (directionMode == 1) c->sideCount = SIDECOUNT_90;
                        else if (directionMode == 2) c->sideCount = SIDECOUNT_45;
                    }
                }

                {
                    PrefabField prefabField("textureFileNames");

                    if (c->sideCount == SIDECOUNT_SINGLE) {
                        RowLabel(Get("inspector.texture").c_str());
                        MapEditorInternal::DrawTextureThumbnailField(c->textureFileNames[0], MapEditorInternal::textureFieldSize);
                    }
                    else {
                        ImGui::Spacing();
                        DrawDirectionalTextureSlots(c->textureFileNames, c->sideCount);
                        if (ImGui::SmallButton(Get("component.sprite.clear_all").c_str())) for (std::string& name : c->textureFileNames) name.clear();
                        ImGui::Spacing();
                    }
                }

                {
                    PrefabField prefabField("color");
                    RowLabel(Get("component.sprite.color").c_str());
                    ImGui::ColorEdit4("##SpriteColor", &c->color.x,
                                      ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf |
                                      ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float |
                                      CompactColorFlags(ImGui::GetContentRegionAvail().x, 4));
                }

                {
                    PrefabField prefabField("isStatic");
                    CheckboxRow(Get("component.sprite.is_static").c_str(), &c->isStatic);
                    Tooltip(Get("editor.tooltip.component.sprite.is_static").c_str());
                }

                DrawShadowModeRow(c->shadow);

                DrawOffsetRow(c->offset);
            }
            else ImGui::TextDisabled("Sprite component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  Audio Source
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_AUDIO_SOURCE) {
            auto *c = entity.GetComponentInstance<ComponentAudioSource>(instanceID);
            if (c) {
                BeginSection("Sound");
                {
                    PrefabField prefabField("soundFileName");
                    MapEditorInternal::DrawAssetField("Sound", c->soundFileName, AssetKind::Sound);
                    Tooltip(Get("editor.tooltip.component.audio_source.sound").c_str());
                }
                {
                    PrefabField prefabField("pitch");
                    InputOrDrag(LabelRow(Get("component.audio_source.pitch")).c_str(), &c->pitch, draggable, 0.01f);
                }
                {
                    PrefabField prefabField("gain");
                    InputOrDrag(LabelRow(Get("component.audio_source.gain")).c_str(),  &c->gain,  draggable, 0.01f);
                }
                {
                    PrefabField prefabField("looping");
                    CheckboxRow(Get("component.audio_source.looping").c_str(),       &c->looping);
                }
                {
                    PrefabField prefabField("playOnStart");
                    CheckboxRow(Get("component.audio_source.play_on_start").c_str(), &c->playOnStart);
                }
                ImGui::BeginDisabled(c->soundFileName.empty());
                if (ImGui::Button(Get("component.audio_source.play_sound").c_str()))
                    SoundManager::PlayPreviewSound(c->soundFileName, c->pitch, c->gain);
                ImGui::EndDisabled();
                EndSection();

                BeginSection("Attenuation");
                {
                    PrefabField prefabField("referenceDistance");
                    InputOrDrag(LabelRow(Get("component.audio_source.ref_distance")).c_str(), &c->referenceDistance, draggable, 0.1f);
                    Tooltip(Get("editor.tooltip.component.audio_source.ref_distance").c_str());
                }
                {
                    PrefabField prefabField("maxDistance");
                    InputOrDrag(LabelRow(Get("component.audio_source.max_distance")).c_str(), &c->maxDistance,       draggable, 1.0f);
                    Tooltip(Get("editor.tooltip.component.audio_source.max_distance").c_str());
                }
                {
                    PrefabField prefabField("rollOffFactor");
                    InputOrDrag(LabelRow(Get("component.audio_source.rolloff")).c_str(),       &c->rollOffFactor,     draggable, 0.01f);
                    Tooltip(Get("editor.tooltip.component.audio_source.rolloff").c_str());
                }
                EndSection();

                BeginSection("Cone");
                {
                    PrefabField prefabField("innerConeAngle");
                    InputOrDrag(LabelRow(Get("component.audio_source.inner_angle")).c_str(), &c->innerConeAngle, draggable, 1.0f);
                    Tooltip(Get("editor.tooltip.component.audio_source.inner_angle").c_str());
                }
                {
                    PrefabField prefabField("outerConeAngle");
                    InputOrDrag(LabelRow(Get("component.audio_source.outer_angle")).c_str(), &c->outerConeAngle, draggable, 1.0f);
                    Tooltip(Get("editor.tooltip.component.audio_source.outer_angle").c_str());
                }
                {
                    PrefabField prefabField("outerGain");
                    InputOrDrag(LabelRow(Get("component.audio_source.outer_gain")).c_str(),  &c->outerGain,      draggable, 0.01f);
                }
                EndSection();

                DrawOffsetRow(c->offset);
            } else { ImGui::TextDisabled("Audio component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Script
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_SCRIPT) {
            // The specific instance, not the first-by-owner script - an
            // Entity may have several scripts attached.
            auto *c = entity.GetScript(instanceID);

            if (c) {
                DrawScriptAttachmentFields(*c, "entity " + std::to_string(entity.id), false);
            }
            else ImGui::TextDisabled("Script component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  Player Controller
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_PLAYER_CONTROLLER) {
            auto *c = entity.GetComponentInstance<ComponentPlayerController>(instanceID);
            if (c) {
                BeginSection(Get("component.player_controller.section.view").c_str());
                {
                    PrefabField prefabField("view");
                    DrawEnumCombo(LabelRow(Get("component.player_controller.view")).c_str(), c->view, kPlayerViewOptions);
                    Tooltip(Get("editor.tooltip.component.player_controller.view").c_str());
                }
                const bool thirdPerson = c->IsThirdPerson();
                // Every direction is forward then: no speeds of its own sideways.
                const bool facesMovement = thirdPerson && c->bodyFacing == PlayerBodyFacing::MOVEMENT;
                if (thirdPerson) {
                    {
                        PrefabField prefabField("cameraDistance");
                        InputOrDrag(LabelRow(Get("component.player_controller.camera_distance")).c_str(), &c->cameraDistance, draggable);
                        c->cameraDistance = std::max(c->cameraDistance, 0.0f);
                        Tooltip(Get("editor.tooltip.component.player_controller.camera_distance").c_str());
                    }
                    {
                        PrefabField prefabField("cameraHeight");
                        InputOrDrag(LabelRow(Get("component.player_controller.camera_height")).c_str(), &c->cameraHeight, draggable);
                        Tooltip(Get("editor.tooltip.component.player_controller.camera_height").c_str());
                    }
                    {
                        PrefabField prefabField("shoulderOffset");
                        InputOrDrag(LabelRow(Get("component.player_controller.shoulder_offset")).c_str(), &c->shoulderOffset, draggable);
                        Tooltip(Get("editor.tooltip.component.player_controller.shoulder_offset").c_str());
                    }
                    {
                        PrefabField prefabField("cameraCollision");
                        CheckboxRow(Get("component.player_controller.camera_collision").c_str(), &c->cameraCollision);
                        Tooltip(Get("editor.tooltip.component.player_controller.camera_collision").c_str());
                    }
                    {
                        PrefabField prefabField("bodyFacing");
                        DrawEnumCombo(LabelRow(Get("component.player_controller.body_facing")).c_str(), c->bodyFacing, kPlayerBodyFacingOptions);
                        Tooltip(Get("editor.tooltip.component.player_controller.body_facing").c_str());
                    }
                    if (facesMovement) {
                        PrefabField prefabField("turnSpeed");
                        InputOrDrag(LabelRow(Get("component.player_controller.turn_speed")).c_str(), &c->turnSpeed, draggable);
                        c->turnSpeed = std::max(c->turnSpeed, 0.0f);
                        Tooltip(Get("editor.tooltip.component.player_controller.turn_speed").c_str());
                    }
                }
                else {
                    {
                        PrefabField prefabField("hideOwnBody");
                        CheckboxRow(Get("component.player_controller.hide_own_body").c_str(), &c->hideOwnBody);
                        Tooltip(Get("editor.tooltip.component.player_controller.hide_own_body").c_str());
                    }
                    {
                        PrefabField prefabField("turnBodyWithView");
                        CheckboxRow(Get("component.player_controller.turn_body_with_view").c_str(), &c->turnBodyWithView);
                        Tooltip(Get("editor.tooltip.component.player_controller.turn_body_with_view").c_str());
                    }
                }
                EndSection();

                BeginSection(Get("component.player_controller.section.animations").c_str());
                {
                    const Level &level = LevelManager::CurrentLevel();
                    const ComponentFlipbook *flipbook = level.flipbooks.Get(entity.id);

                    if (flipbook == nullptr || !level.sprites.Has(entity.id)) {
                        if (ImGui::Button(Get("component.player_controller.add_sprite_and_flipbook").c_str()))
                            pendingPrefabAction = {PrefabAction::Kind::AddPlayerBody, entity.id, {}, -1, c->instanceID};
                        Tooltip(Get("editor.tooltip.component.player_controller.add_sprite_and_flipbook").c_str());
                    }

                    if (flipbook != nullptr) {
                        if (flipbook->flipbooks.empty()) ImGui::TextWrapped("%s", Get("component.player_controller.animations_need_list").c_str());

                        const auto row = [&](const char *field, std::uint32_t &entryID, const char *key) {
                            PrefabField prefabField(field);
                            DrawPlayerAnimationRow(entryID, *flipbook, key);
                        };
                        row("idleAnimation", c->animations.idle, "idle");
                        row("walkAnimation", c->animations.walk, "walk");
                        row("runAnimation", c->animations.run, "run");
                        row("crouchAnimation", c->animations.crouch, "crouch");
                        row("crouchWalkAnimation", c->animations.crouchWalk, "crouch_walk");
                        row("jumpAnimation", c->animations.jump, "jump");
                        row("fallAnimation", c->animations.fall, "fall");
                        row("interactAnimation", c->animations.interact, "interact");
                    }
                }
                EndSection();

                BeginSection("Movement");
                {
                    PrefabField prefabField("speed");
                    InputOrDrag(LabelRow(Get("component.player_controller.speed")).c_str(), &c->speed, draggable);
                }
                {
                    PrefabField prefabField("runningSpeed");
                    InputOrDrag(LabelRow(Get("component.player_controller.running_speed")).c_str(), &c->runningSpeed, draggable);
                }
                if (!facesMovement) {
                    PrefabField prefabField("strafeSpeed");
                    InputOrDrag(LabelRow(Get("component.player_controller.strafe_speed")).c_str(), &c->strafeSpeed, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.strafe_speed").c_str());
                }
                if (!facesMovement) {
                    PrefabField prefabField("runningStrafeSpeed");
                    InputOrDrag(LabelRow(Get("component.player_controller.running_strafe_speed")).c_str(), &c->runningStrafeSpeed, draggable);
                }
                if (!facesMovement) {
                    PrefabField prefabField("canOnlyRunForwards");
                    CheckboxRow(Get("component.player_controller.can_only_run_forwards").c_str(), &c->canOnlyRunForwards);
                    Tooltip(Get("editor.tooltip.component.player_controller.can_only_run_forwards").c_str());
                }
                {
                    PrefabField prefabField("stayOnSteps");
                    CheckboxRow(Get("component.player_controller.stay_on_steps").c_str(), &c->stayOnSteps);
                    Tooltip(Get("editor.tooltip.component.player_controller.stay_on_steps").c_str());
                }
                {
                    PrefabField prefabField("alwaysRun");
                    CheckboxRow(Get("component.player_controller.always_run").c_str(), &c->alwaysRun);
                    Tooltip(Get("editor.tooltip.component.player_controller.always_run").c_str());
                }
                {
                    PrefabField prefabField("friction");
                    InputOrDrag(LabelRow(Get("component.player_controller.friction")).c_str(), &c->friction, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.friction").c_str());
                }
                {
                    PrefabField prefabField("airControl");
                    InputOrDrag(LabelRow(Get("component.player_controller.air_control")).c_str(), &c->airControl, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.air_control").c_str());
                }

                EndSection();

                BeginSection("Jumping");
                {
                    PrefabField prefabField("canJump");
                    CheckboxRow(Get("component.player_controller.can_jump").c_str(), &c->canJump);
                    Tooltip(Get("editor.tooltip.component.player_controller.can_jump").c_str());
                }
                {
                    PrefabField prefabField("jumpPower");
                    InputOrDrag(LabelRow(Get("component.player_controller.jump_power")).c_str(), &c->jumpPower, draggable);
                }
                {
                    PrefabField prefabField("jumpBufferMs");
                    InputOrDrag(LabelRow(Get("component.player_controller.jump_buffer_ms")).c_str(), &c->jumpBufferMs, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.jump_buffer").c_str());
                }
                {
                    PrefabField prefabField("coyoteTimeMs");
                    InputOrDrag(LabelRow(Get("component.player_controller.coyote_time_ms")).c_str(), &c->coyoteTimeMs, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.coyote_time_ms").c_str());
                }
                {
                    PrefabField prefabField("airJumps");
                    InputOrDrag(LabelRow(Get("component.player_controller.air_jumps")).c_str(), &c->airJumps, draggable, 0.05f);
                    c->airJumps = std::max(c->airJumps, 0);
                    Tooltip(Get("editor.tooltip.component.player_controller.air_jumps").c_str());
                }
                if (c->airJumps > 0) {
                    {
                        PrefabField prefabField("airJumpPower");
                        InputOrDrag(LabelRow(Get("component.player_controller.air_jump_power")).c_str(), &c->airJumpPower, draggable);
                        Tooltip(Get("editor.tooltip.component.player_controller.air_jump_power").c_str());
                    }
                }
                {
                    PrefabField prefabField("variableJumpHeight");
                    CheckboxRow(Get("component.player_controller.variable_jump_height").c_str(), &c->variableJumpHeight);
                    Tooltip(Get("editor.tooltip.component.player_controller.variable_jump_height").c_str());
                }
                if (c->variableJumpHeight) {
                    {
                        PrefabField prefabField("shortJumpMultiplier");
                        InputOrDrag(LabelRow(Get("component.player_controller.short_jump_multiplier")).c_str(), &c->shortJumpMultiplier, draggable, 0.01f);
                        Tooltip(Get("editor.tooltip.component.player_controller.short_jump_multiplier").c_str());
                    }
                }
                EndSection();

                BeginSection(Get("component.player_controller.section.crouch").c_str());
                {
                    PrefabField prefabField("canCrouch");
                    CheckboxRow(Get("component.player_controller.can_crouch").c_str(), &c->canCrouch);
                    Tooltip(Get("editor.tooltip.component.player_controller.can_crouch").c_str());
                }
                if (c->canCrouch) {
                    {
                        PrefabField prefabField("toggleCrouch");
                        CheckboxRow(Get("component.player_controller.toggle_crouch").c_str(), &c->toggleCrouch);
                        Tooltip(Get("editor.tooltip.component.player_controller.toggle_crouch").c_str());
                    }
                    {
                        PrefabField prefabField("crouchHeight");
                        InputOrDrag(LabelRow(Get("component.player_controller.crouch_height")).c_str(), &c->crouchHeight, draggable, 0.01f);
                        c->crouchHeight = std::clamp(c->crouchHeight, 0.1f, 1.0f);
                        Tooltip(Get("editor.tooltip.component.player_controller.crouch_height").c_str());
                    }
                    {
                        PrefabField prefabField("crouchSpeed");
                        InputOrDrag(LabelRow(Get("component.player_controller.crouch_speed")).c_str(), &c->crouchSpeed, draggable);
                        Tooltip(Get("editor.tooltip.component.player_controller.crouch_speed").c_str());
                    }
                    {
                        PrefabField prefabField("crouchTime");
                        InputOrDrag(LabelRow(Get("component.player_controller.crouch_time")).c_str(), &c->crouchTime, draggable, 0.01f);
                        c->crouchTime = std::max(c->crouchTime, 0.0f);
                        Tooltip(Get("editor.tooltip.component.player_controller.crouch_time").c_str());
                    }
                }
                EndSection();

                BeginSection("Camera");
                {
                    PrefabField prefabField("cameraEntityID");
                    Level &level = LevelManager::CurrentLevel();
                    const Entity *cameraEntity = c->cameraEntityID == INVALID_ID ? nullptr : level.GetEntity(c->cameraEntityID);
                    const ID selfID = entity.id;
                    // Any entity with a Camera that the player isn't, and isn't under.
                    const auto accept = [&level, selfID](const ID id) {
                        return level.cameras.Has(id) && !level.IsEntityAncestor(id, selfID);
                    };

                    if (DrawLevelObjectRefField(
                        Get("component.player_controller.camera_entity").c_str(), c->cameraEntityID,
                        cameraEntity != nullptr ? DescribeEntity(*cameraEntity) : "(None)",
                        MapEditorInternal::ObjectPickKind::ENTITY, "editor.tooltip.component.player_controller.camera_entity",
                        [&level, &accept](ID &id, bool &changed) {
                            for (const Entity &candidate : level.entities) {
                                if (!accept(candidate.id)) continue;
                                if (SearchCombo::Item(DescribeEntity(candidate).c_str(), candidate.id == id)) {
                                    id = candidate.id;
                                    changed = true;
                                }
                            }
                        },
                        accept, "editor.object_pick.needs_camera"))
                        c->cameraMeasured = false;
                }

                const bool usesCameraEntity = PlayerCamera::UsesCameraEntity(LevelManager::CurrentLevel(), *c);
                if (usesCameraEntity && thirdPerson) ImGui::TextWrapped("%s", Get("component.player_controller.camera_entity.third_person").c_str());
                if (usesCameraEntity) {
                    // A leftover one on the player would still be the view while it's active.
                    if (entity.HasComponent<ComponentCamera>())
                        ImGui::TextWrapped("%s", Get("component.player_controller.camera_entity.extra_camera").c_str());
                }
                else if (c->cameraEntityID != INVALID_ID) {
                    ImGui::TextWrapped("%s", Get("component.player_controller.camera_entity.unusable").c_str());
                }
                else {
                    if (ImGui::Button(Get("component.player_controller.camera_entity.create").c_str()))
                        pendingPrefabAction = {PrefabAction::Kind::CreateCameraEntity, entity.id, {}, -1, c->instanceID};
                    Tooltip(Get("editor.tooltip.component.player_controller.camera_entity.create").c_str());
                }

                if (!usesCameraEntity || thirdPerson) {
                    PrefabField prefabField("eyeHeight");
                    InputOrDrag(LabelRow(Get("component.player_controller.eye_height")).c_str(), &c->eyeHeight, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.eye_height").c_str());
                }
                // The rest of these move the view as the player's own eyes would.
                if (!thirdPerson) {
                    PrefabField prefabField("viewBob");
                    CheckboxRow(Get("component.player_controller.view_bob").c_str(), &c->viewBob);
                    Tooltip(Get("editor.tooltip.component.player_controller.view_bob").c_str());
                }
                if (!thirdPerson && c->viewBob) {
                    PrefabField prefabField("viewBobAmount");
                    InputOrDrag(LabelRow(Get("component.player_controller.view_bob_amount")).c_str(), &c->viewBobAmount, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.view_bob_amount").c_str());
                }
                // Side Bob keeps time with the View Bob.
                if (!thirdPerson && (c->viewBob || c->sideBob)) {
                    PrefabField prefabField("viewBobSpeed");
                    InputOrDrag(LabelRow(Get("component.player_controller.view_bob_speed")).c_str(), &c->viewBobSpeed, draggable);
                    Tooltip(Get("editor.tooltip.component.player_controller.view_bob_speed").c_str());
                }
                {
                    PrefabField prefabField("sensitivityX");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.sensitivity_x")).c_str(),
                        &c->sensitivityX, 0.001f, 2.0f);
                }
                {
                    PrefabField prefabField("sensitivityY");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.sensitivity_y")).c_str(),
                                       &c->sensitivityY, 0.001f, 2.0f);
                }
                {
                    PrefabField prefabField("maxPitch");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.max_pitch")).c_str(),
                                       &c->maxPitch, 0.0f, 360.0f);
                }
                {
                    PrefabField prefabField("minPitch");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.min_pitch")).c_str(),
                                       &c->minPitch, 0.0f, 360.0f);
                }
                {
                    PrefabField prefabField("maxYaw");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.max_yaw")).c_str(),
                                       &c->maxYaw, 0.0f, 360.0f);
                }
                {
                    PrefabField prefabField("minYaw");
                    ImGui::SliderFloat(LabelRow(Get("component.player_controller.min_yaw")).c_str(),
                                       &c->minYaw, 0.0f, 360.0f);
                }
                if (c->minYaw < .0f) c->minYaw = 0.0f;

                EndSection();

                if (!thirdPerson) {
                    BeginSection(Get("component.player_controller.section.sway").c_str());
                    {
                        PrefabField prefabField("strafeTilt");
                        CheckboxRow(Get("component.player_controller.strafe_tilt").c_str(), &c->strafeTilt);
                        Tooltip(Get("editor.tooltip.component.player_controller.strafe_tilt").c_str());
                    }
                    if (c->strafeTilt) {
                        {
                            PrefabField prefabField("strafeTiltAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.strafe_tilt_amount")).c_str(), &c->strafeTiltAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.strafe_tilt_amount").c_str());
                        }
                    }
                    {
                        PrefabField prefabField("turnTilt");
                        CheckboxRow(Get("component.player_controller.turn_tilt").c_str(), &c->turnTilt);
                        Tooltip(Get("editor.tooltip.component.player_controller.turn_tilt").c_str());
                    }
                    if (c->turnTilt) {
                        {
                            PrefabField prefabField("turnTiltAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.turn_tilt_amount")).c_str(), &c->turnTiltAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.turn_tilt_amount").c_str());
                        }
                    }
                    if (c->strafeTilt || c->turnTilt || c->fallTilt) {
                        {
                            PrefabField prefabField("tiltSpeed");
                            InputOrDrag(LabelRow(Get("component.player_controller.tilt_speed")).c_str(), &c->tiltSpeed, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.tilt_speed").c_str());
                        }
                    }
                    {
                        PrefabField prefabField("sideBob");
                        CheckboxRow(Get("component.player_controller.side_bob").c_str(), &c->sideBob);
                        Tooltip(Get("editor.tooltip.component.player_controller.side_bob").c_str());
                    }
                    if (c->sideBob) {
                        {
                            PrefabField prefabField("sideBobAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.side_bob_amount")).c_str(), &c->sideBobAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.side_bob_amount").c_str());
                        }
                    }
                    EndSection();

                    BeginSection(Get("component.player_controller.section.fall").c_str());
                    {
                        PrefabField prefabField("fallTilt");
                        CheckboxRow(Get("component.player_controller.fall_tilt").c_str(), &c->fallTilt);
                        Tooltip(Get("editor.tooltip.component.player_controller.fall_tilt").c_str());
                    }
                    if (c->fallTilt) {
                        {
                            PrefabField prefabField("fallTiltAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.fall_tilt_amount")).c_str(), &c->fallTiltAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.fall_tilt_amount").c_str());
                        }
                    }
                    {
                        PrefabField prefabField("fallSway");
                        CheckboxRow(Get("component.player_controller.fall_sway").c_str(), &c->fallSway);
                        Tooltip(Get("editor.tooltip.component.player_controller.fall_sway").c_str());
                    }
                    if (c->fallSway) {
                        {
                            PrefabField prefabField("fallSwayAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.fall_sway_amount")).c_str(), &c->fallSwayAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.fall_sway_amount").c_str());
                        }
                        {
                            PrefabField prefabField("fallSwaySpeed");
                            InputOrDrag(LabelRow(Get("component.player_controller.fall_sway_speed")).c_str(), &c->fallSwaySpeed, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.fall_sway_speed").c_str());
                        }
                    }
                    {
                        PrefabField prefabField("landingKick");
                        CheckboxRow(Get("component.player_controller.landing_kick").c_str(), &c->landingKick);
                        Tooltip(Get("editor.tooltip.component.player_controller.landing_kick").c_str());
                    }
                    if (c->landingKick) {
                        {
                            PrefabField prefabField("landingKickAmount");
                            InputOrDrag(LabelRow(Get("component.player_controller.landing_kick_amount")).c_str(), &c->landingKickAmount, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.landing_kick_amount").c_str());
                        }
                        {
                            PrefabField prefabField("landingKickSpeed");
                            InputOrDrag(LabelRow(Get("component.player_controller.landing_kick_speed")).c_str(), &c->landingKickSpeed, draggable, 0.1f);
                            Tooltip(Get("editor.tooltip.component.player_controller.landing_kick_speed").c_str());
                        }
                    }
                    if (c->fallTilt || c->fallSway || c->landingKick) {
                        {
                            PrefabField prefabField("fullFallSpeed");
                            InputOrDrag(LabelRow(Get("component.player_controller.full_fall_speed")).c_str(), &c->fullFallSpeed, draggable);
                            c->fullFallSpeed = std::max(c->fullFallSpeed, 1.0f);
                            Tooltip(Get("editor.tooltip.component.player_controller.full_fall_speed").c_str());
                        }
                    }
                    EndSection();
                }

                BeginSection(Get("component.player_controller.section.fov").c_str());
                {
                    PrefabField prefabField("runFov");
                    CheckboxRow(Get("component.player_controller.run_fov").c_str(), &c->runFov);
                    Tooltip(Get("editor.tooltip.component.player_controller.run_fov").c_str());
                }
                if (c->runFov) {
                    {
                        PrefabField prefabField("runFovAmount");
                        InputOrDrag(LabelRow(Get("component.player_controller.run_fov_amount")).c_str(), &c->runFovAmount, draggable, 0.1f);
                        Tooltip(Get("editor.tooltip.component.player_controller.run_fov_amount").c_str());
                    }
                    {
                        PrefabField prefabField("runFovSpeed");
                        InputOrDrag(LabelRow(Get("component.player_controller.run_fov_speed")).c_str(), &c->runFovSpeed, draggable, 0.1f);
                        Tooltip(Get("editor.tooltip.component.player_controller.run_fov_speed").c_str());
                    }
                }
                EndSection();

                const auto KeyBindButton = [](const char* fieldName, SDL_Scancode* key, const std::string& label) {
                    PrefabField prefabField(fieldName);
                    RowLabel(label.c_str());
                    DrawKeyBindButton(fieldName, key, -FLT_MIN);
                };

                BeginSection("Use");
                KeyBindButton("useKey", &c->useKey, Get("component.player_controller.use_key"));
                Tooltip(Get("editor.tooltip.component.player_controller.use_key").c_str());
                {
                    PrefabField prefabField("useReach");
                    if (InputOrDrag(LabelRow(Get("component.player_controller.use_reach")).c_str(), &c->useReach, draggable))
                        c->useReach = std::max(0.0f, c->useReach);
                    Tooltip(Get("editor.tooltip.component.player_controller.use_reach").c_str());
                }
                {
                    PrefabField prefabField("useRayType");
                    DrawEnumCombo(LabelRow(Get("component.player_controller.use_ray_type")).c_str(), c->useRayType, kRayTypeOptionsWithGeneral);
                    Tooltip(Get("editor.tooltip.component.player_controller.use_ray_type").c_str());
                }
                EndSection();

                BeginSection("Keybinds");
                KeyBindButton("forwardKey", &c->forward, Get("component.player_controller.key_bind.forward"));
                KeyBindButton("backwardsKey", &c->backwards, Get("component.player_controller.key_bind.backward"));
                KeyBindButton("leftKey", &c->left, Get("component.player_controller.key_bind.left"));
                KeyBindButton("rightKey", &c->right, Get("component.player_controller.key_bind.right"));
                KeyBindButton("jumpKey", &c->jump, Get("component.player_controller.key_bind.jump"));
                KeyBindButton("runKey", &c->run, Get("component.player_controller.key_bind.run"));
                KeyBindButton("crouchKey", &c->crouch, Get("component.player_controller.key_bind.crouch"));
                EndSection();
            } else { ImGui::TextDisabled("Player Controller component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Camera
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_CAMERA) {
            auto *c = entity.GetComponentInstance<ComponentCamera>(instanceID);
            if (c) {
                BeginSection("Projection");
                {
                    PrefabField prefabField("fov");
                    ImGui::SliderFloat(LabelRow(Get("component.camera.fov")).c_str(), &c->fov, 1.0f, 179.0f);
                    Tooltip(Get("editor.tooltip.component.camera.fov").c_str());
                }
                {
                    PrefabField prefabField("aspectRatio");
                    InputOrDrag(LabelRow(Get("component.camera.aspect_ratio")).c_str(), &c->aspectRatio, draggable);
                }
                EndSection();

                BeginSection("Clipping Planes");
                {
                    PrefabField prefabField("nearPlane");
                    InputOrDrag(LabelRow(Get("component.camera.near_plane")).c_str(), &c->nearPlane, draggable);
                    Tooltip(Get("editor.tooltip.component.camera.near_plane").c_str());
                }
                {
                    PrefabField prefabField("farPlane");
                    InputOrDrag(LabelRow(Get("component.camera.far_plane")).c_str(),  &c->farPlane,  draggable);
                    Tooltip(Get("editor.tooltip.component.camera.far_plane").c_str());
                }
                EndSection();

                BeginSection(Get("component.camera.view_model").c_str());
                {
                    PrefabField prefabField("viewModelFov");
                    ImGui::SliderFloat(LabelRow(Get("component.camera.view_model_fov")).c_str(), &c->viewModelFov, 1.0f, 179.0f);
                    Tooltip(Get("editor.tooltip.component.camera.view_model_fov").c_str());
                }
                {
                    PrefabField prefabField("viewModelDrawOrder");
                    ImGui::DragInt(LabelRow(Get("component.camera.view_model_draw_order")).c_str(), &c->viewModelDrawOrder, 0.1f);
                    Tooltip(Get("editor.tooltip.component.camera.view_model_draw_order").c_str());
                }
                EndSection();

                BeginSection(Get("component.camera.offset").c_str());
                {
                    PrefabField prefabField("positionOffset");
                    if (Float3Row(Get("component.camera.position_offset"), "##CameraPositionOffset", &c->positionOffset.x, draggable, 1.0f,
                                  Get("editor.tooltip.component.camera.position_offset").c_str()).reset)
                        c->positionOffset = {0.0f, 0.0f, 0.0f};
                }
                {
                    PrefabField prefabField("rotationOffset");
                    if (Float3Row(Get("component.camera.rotation_offset"), "##CameraRotationOffset", &c->rotationOffset.x, draggable, 1.0f,
                                  Get("editor.tooltip.component.camera.rotation_offset").c_str()).reset)
                        c->rotationOffset = {0.0f, 0.0f, 0.0f};
                }
                EndSection();

                BeginSection("Gameplay");
                {
                    PrefabField prefabField("smoothStep");
                    CheckboxRow(Get("component.camera.smooth_step").c_str(), &c->smoothStep);
                    Tooltip(Get("editor.tooltip.component.camera.smooth_step").c_str());
                }
                {
                    PrefabField prefabField("smoothingSpeed");
                    InputOrDrag(LabelRow(Get("component.camera.smoothing_speed")).c_str(), &c->smoothingSpeed, draggable);
                    Tooltip(Get("editor.tooltip.component.camera.smoothing_speed").c_str());
                }
            } else { ImGui::TextDisabled("Camera component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Collider
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_COLLIDER) {
            auto *c = entity.GetComponentInstance<ComponentCollider>(instanceID);
            if (c) {
                BeginSection("Shape");

                // In ColliderType order, so the index is the type.
                const std::array<std::string, 4> typeLabels = {
                    Get("component.collider.type.sphere"),
                    Get("component.collider.type.box"),
                    Get("component.collider.type.capsule"),
                    Get("component.collider.type.mesh")
                };
                const char *items[] = { typeLabels[0].c_str(), typeLabels[1].c_str(), typeLabels[2].c_str(), typeLabels[3].c_str() };
                int selectedColliderIndex = static_cast<int>(c->type);

                {
                    PrefabField prefabField("type");
                    if (SearchCombo::Combo(LabelRow(Get("component.collider.type")).c_str(),
                                     &selectedColliderIndex, items, IM_ARRAYSIZE(items))) {
                        // Type decides where the collider sits in the storage, so it goes
                        // through SetType. That can move the component, so fetch it again.
                        LevelManager::CurrentLevel().colliders.SetType(
                            instanceID, static_cast<ColliderType>(selectedColliderIndex));
                        c = entity.GetComponentInstance<ComponentCollider>(instanceID);
                    }
                }

                if (c->type == COLLIDERTYPE_MESH) {
                    {
                        PrefabField prefabField("meshFile");
                        RowLabel(Get("component.collider.mesh.file").c_str());
                        MapEditorInternal::DrawAssetField("", c->meshFile, AssetKind::Model, 64.0f);
                        Tooltip(Get("editor.tooltip.component.collider.mesh_file").c_str());
                    }
                    {
                        PrefabField prefabField("simplify");
                        ImGui::SliderInt(LabelRow(Get("component.collider.mesh.simplify")).c_str(), &c->simplify, 0,
                                         ComponentCollider::MAX_SIMPLIFY, "%d%%", ImGuiSliderFlags_AlwaysClamp);
                        Tooltip(Get("editor.tooltip.component.collider.mesh_simplify").c_str());
                    }

                    // The outlines do this too, but they can be off.
                    CollisionMeshes::Resolve(LevelManager::CurrentLevel(), false);

                    // Whose shape it has now, or why it has none.
                    const std::string &file = CollisionMeshes::FileOf(LevelManager::CurrentLevel(), *c);
                    std::string error;
                    if (file.empty()) ImGui::TextWrapped("%s", Get("component.collider.mesh.none").c_str());
                    else switch (CollisionMeshes::StatusOf(file, &error)) {
                        case CollisionMeshes::Status::Loading:
                            ImGui::TextDisabled("%s", Get("component.collider.mesh.loading").c_str());
                            break;
                        case CollisionMeshes::Status::Failed:
                            ImGui::TextWrapped("%s %s", Get("component.collider.mesh.failed").c_str(), error.c_str());
                            break;
                        case CollisionMeshes::Status::Ready:
                            if (c->meshFile.empty()) ImGui::TextDisabled("%s", Get("component.collider.mesh.from_model").c_str());
                            if (c->mesh != nullptr) {
                                if (c->mesh->triangles.size() == c->mesh->fullCount)
                                    ImGui::TextDisabled("%s: %zu", Get("component.collider.mesh.triangles").c_str(), c->mesh->fullCount);
                                else
                                    ImGui::TextDisabled("%s: %zu / %zu", Get("component.collider.mesh.triangles").c_str(), c->mesh->triangles.size(), c->mesh->fullCount);
                            }
                            break;
                    }
                }
                else {
                    PrefabField prefabField("scale");
                    // World units (times the Transform's scale).
                    constexpr float COLLIDER_SIZE_SPEED = 0.5f;

                    if (c->type == COLLIDERTYPE_SPHERE) {
                        InputOrDrag(LabelRow(Get("component.collider.sphere.scale")).c_str(), &c->scale.x, draggable, COLLIDER_SIZE_SPEED);
                        Tooltip(Get("editor.tooltip.component.collider.sphere_radius").c_str());
                    }
                    else if (c->type == COLLIDERTYPE_CAPSULE) {
                        InputOrDrag(LabelRow(Get("component.collider.sphere.scale")).c_str(), &c->scale.x, draggable, COLLIDER_SIZE_SPEED);
                        Tooltip(Get("editor.tooltip.component.collider.capsule_radius").c_str());
                        InputOrDrag(LabelRow(Get("component.collider.capsule.height")).c_str(), &c->scale.y, draggable, COLLIDER_SIZE_SPEED);
                        Tooltip(Get("editor.tooltip.component.collider.capsule_height").c_str());
                    }
                    else {
                        InputOrDrag3(LabelRow(Get("component.collider.box.scale")).c_str(), &c->scale.x, draggable, COLLIDER_SIZE_SPEED);
                        Tooltip(Get("editor.tooltip.component.collider.box_scale").c_str());
                    }
                }

                EndSection();

                BeginSection("Behaviour");
                {
                    PrefabField prefabField("stepSize");
                    InputOrDrag(LabelRow(Get("component.collider.step_size")).c_str(), &c->stepSize, draggable);
                    Tooltip(Get("editor.tooltip.component.collider.step_size").c_str());
                }
                {
                    PrefabField prefabField("maxSlope");
                    InputOrDrag(LabelRow(Get("component.collider.max_slope")).c_str(), &c->maxSlope, draggable);
                    Tooltip(Get("editor.tooltip.component.collider.max_slope").c_str());
                    c->maxSlope = std::clamp(c->maxSlope, 0.0f, 90.0f);
                }
                {
                    PrefabField prefabField("isTrigger");
                    CheckboxRow(Get("component.collider.is_trigger").c_str(), &c->isTrigger);
                    Tooltip(Get("editor.tooltip.component.collider.is_trigger").c_str());
                }
                EndSection();

                DrawOffsetRow(c->offset, "editor.tooltip.component.collider.offset", 0.01f);
            } else ImGui::TextDisabled("Collider component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  Rigidbody
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_RIGIDBODY) {
            auto *c = entity.GetComponentInstance<ComponentRigidbody>(instanceID);
            if (c) {
                if (entity.GetComponent<ComponentRigidbody>() != c)
                    ImGui::TextWrapped("%s", Get("component.rigidbody.not_first").c_str());

                if (!entity.HasComponent<ComponentCollider>())
                    ImGui::TextWrapped("%s", Get("component.rigidbody.no_collider").c_str());

                BeginSection("Physics");
                {
                    PrefabField prefabField("mass");
                    InputOrDrag(LabelRow(Get("component.rigidbody.mass")).c_str(),          &c->mass,         draggable);
                    Tooltip(Get("editor.tooltip.component.rigidbody.mass").c_str());
                }
                {
                    PrefabField prefabField("gravityScale");
                    InputOrDrag(LabelRow(Get("component.rigidbody.gravityScale")).c_str(),  &c->gravityScale, draggable);
                    Tooltip(Get("editor.tooltip.component.rigidbody.gravity_scale").c_str());
                }
                {
                    PrefabField prefabField("friction");
                    InputOrDrag(LabelRow(Get("component.rigidbody.friction")).c_str(),      &c->friction,     draggable);
                }
                {
                    PrefabField prefabField("isStatic");
                    CheckboxRow(Get("component.rigidbody.is_static").c_str(), &c->isStatic);
                    Tooltip(Get("editor.tooltip.component.rigidbody.is_static").c_str());
                }
                EndSection();
            } else { ImGui::TextDisabled("Rigidbody component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Model
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_MODEL) {
            auto *c = entity.GetComponentInstance<ComponentModel>(instanceID);
            if (c) {
                // Dependency scan of the selected file. Reading a model is not
                // cheap, so it only reruns when the file changes or on Rescan.
                struct ModelDependencyReport {
                    std::string fileName;
                    bool scanned = false;
                    bool readable = false;
                    std::string error;
                    std::vector<ModelLoader::ModelDependency> dependencies;
                };

                static ModelDependencyReport report;

                BeginSection(Get("component.model.section").c_str());

                {
                    PrefabField prefabField("fileName");
                    RowLabel(Get("component.model.file_name").c_str());
                    MapEditorInternal::DrawAssetField("", c->fileName, AssetKind::Model, 64.0f);
                    Tooltip(Get("editor.tooltip.component.model.file_name").c_str());
                }

                if (c->fileName.empty()) ImGui::TextDisabled("%s", Get("editor.none").c_str());
                else ImGui::TextWrapped("%s", c->fileName.c_str());

                ImGui::Spacing();

                {
                    PrefabField prefabField("color");
                    RowLabel(Get("component.model.color").c_str());
                    ImGui::ColorEdit3("##ModelColor", &c->color.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
                    Tooltip(Get("editor.tooltip.component.model.color").c_str());
                }

                {
                    PrefabField prefabField("culling");
                    const std::string labels[MODEL_CULLING_COUNT] = {Get("component.model.culling.backface"), Get("component.model.culling.frontface"),
                                                                     Get("component.model.culling.both"), Get("component.model.culling.none")};
                    const int value = static_cast<int>(c->culling);
                    if (SearchCombo::Begin(LabelRow(Get("component.model.culling")).c_str(), labels[value].c_str())) {
                        for (int i = 0; i < MODEL_CULLING_COUNT; ++i)
                            if (SearchCombo::Item(labels[i].c_str(), value == i)) c->culling = static_cast<ModelCulling>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.model.culling").c_str());
                }

                // A view model casts none.
                ImGui::BeginDisabled(c->drawAsViewModel);
                DrawShadowModeRow(c->shadow);
                ImGui::EndDisabled();

                {
                    PrefabField prefabField("drawAsViewModel");
                    CheckboxRow(Get("component.model.draw_as_view_model").c_str(), &c->drawAsViewModel);
                    Tooltip(Get("editor.tooltip.component.model.draw_as_view_model").c_str());
                }

                EndSection();

                DrawOffsetRow(c->offset);

                if (!c->fileName.empty()) {
                    const bool rescan = ImGui::SmallButton(Get("component.model.rescan").c_str());

                    if (rescan || !report.scanned || report.fileName != c->fileName) {
                        report = {};
                        report.fileName = c->fileName;
                        report.scanned = true;
                        report.readable = ModelLoader::CollectDependencies(
                            ModelLoader::ResolveModelPath(c->fileName),
                            ProjectManager::GetAssetsPath(),
                            report.dependencies,
                            report.error
                        );
                    }

                    BeginSection(Get("component.model.dependencies").c_str());

                    const ImVec4 missingColor = {0.95f, 0.35f, 0.30f, 1.0f};

                    if (!report.readable) ImGui::TextColored(missingColor, "%s", report.error.c_str());
                    else if (report.dependencies.empty()) ImGui::TextDisabled("%s", Get("component.model.no_dependencies").c_str());

                    for (const ModelLoader::ModelDependency& dependency : report.dependencies) {
                        const bool isTexture = dependency.kind == ModelLoader::DependencyKind::Texture;
                        const std::string label = isTexture
                            ? dependency.reference + "  (" + dependency.materialName + ")"
                            : dependency.reference;

                        switch (dependency.status) {
                            case ModelLoader::DependencyStatus::Found:
                                ImGui::BulletText("%s", label.c_str());
                                Tooltip(dependency.resolvedPath.string().c_str());
                                break;
                            case ModelLoader::DependencyStatus::Embedded:
                                ImGui::BulletText("%s  [%s]", label.c_str(), Get("component.model.embedded").c_str());
                                break;
                            case ModelLoader::DependencyStatus::Missing:
                                ImGui::Bullet();
                                ImGui::TextColored(missingColor, "%s  [%s]", label.c_str(), Get("component.model.missing").c_str());
                                break;
                        }
                    }

                    EndSection();
                }
            } else { ImGui::TextDisabled("Model component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Flipbook
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_FLIPBOOK) {
            if (auto *c = entity.GetComponentInstance<ComponentFlipbook>(instanceID)) DrawFlipbookInspector(entity, *c, draggable);
            else ImGui::TextDisabled("Flipbook component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  Model Animation
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_MODEL_ANIMATION) {
            if (auto *c = entity.GetComponentInstance<ComponentModelAnimation>(instanceID)) DrawModelAnimationInspector(entity, *c, draggable);
            else ImGui::TextDisabled("Model Animation component missing");
        }

        // ════════════════════════════════════════════════════════════════════
        //  Pathfinder
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_PATHFINDER) {
            auto *c = entity.GetComponentInstance<ComponentPathfinder>(instanceID);
            if (c) {
                if (entity.GetComponent<ComponentPathfinder>() != c)
                    ImGui::TextWrapped("%s", Get("component.pathfinder.not_first").c_str());

                BeginSection(Get("component.pathfinder.destination").c_str());
                {
                    PrefabField prefabField("input");
                    const std::string inputLabels[] = {
                        Get("component.pathfinder.input.position"), Get("component.pathfinder.input.entity")
                    };
                    const int input = static_cast<int>(c->input);
                    if (SearchCombo::Begin(LabelRow(Get("component.pathfinder.input")).c_str(), inputLabels[input].c_str())) {
                        for (int i = 0; i < 2; ++i)
                            if (SearchCombo::Item(inputLabels[i].c_str(), input == i)) c->input = static_cast<PathfinderInput>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.pathfinder.input").c_str());
                }

                if (c->input == PathfinderInput::POSITION) {
                    PrefabField prefabField("destination");
                    if (Float3Row(Get("component.pathfinder.input.position"), "##destination", &c->destination.x, draggable, 1.0f,
                                  Get("editor.tooltip.component.pathfinder.destination").c_str()).reset)
                        c->destination = {0.0f, 0.0f, 0.0f};
                }
                else {
                    {
                        PrefabField prefabField("targetEntityID");
                        Level &level = LevelManager::CurrentLevel();
                        const Entity *target = c->targetEntityID == INVALID_ID ? nullptr : level.GetEntity(c->targetEntityID);
                        const ID selfID = entity.id;

                        DrawLevelObjectRefField(
                            Get("component.pathfinder.target").c_str(), c->targetEntityID,
                            target != nullptr ? DescribeEntity(*target) : "(None)",
                            MapEditorInternal::ObjectPickKind::ENTITY, "editor.tooltip.component.pathfinder.target",
                            [&level, selfID](ID &id, bool &changed) {
                                for (const Entity &candidate : level.entities) {
                                    if (candidate.id == selfID) continue;
                                    const bool isSelected = candidate.id == id;
                                    if (SearchCombo::Item(DescribeEntity(candidate).c_str(), isSelected)) {
                                        id = candidate.id;
                                        changed = true;
                                    }
                                }
                            },
                            [selfID](const ID id) { return id != selfID; },
                            "editor.object_pick.not_itself"
                        );
                    }
                    {
                        PrefabField prefabField("offset");
                        if (Float3Row(Get("component.pathfinder.offset"), "##target_offset", &c->offset.x, draggable, 1.0f,
                                      Get("editor.tooltip.component.pathfinder.offset").c_str()).reset)
                            c->offset = {0.0f, 0.0f, 0.0f};
                    }
                }
                EndSection();

                BeginSection(Get("component.pathfinder.movement").c_str());
                {
                    PrefabField prefabField("speed");
                    InputOrDrag(LabelRow(Get("component.pathfinder.speed")).c_str(), &c->speed, draggable);
                    Tooltip(Get("editor.tooltip.component.pathfinder.speed").c_str());
                    c->speed = std::max(c->speed, 0.0f);
                }
                {
                    PrefabField prefabField("metadata");
                    bool air = c->IsAirEntity();
                    if (CheckboxRow(Get("component.pathfinder.air").c_str(), &air)) c->SetFlag(ComponentPathfinder::IS_AIR_ENTITY, air);
                    Tooltip(Get("editor.tooltip.component.pathfinder.air").c_str());

                    bool ranged = c->IsRangedEntity();
                    if (CheckboxRow(Get("component.pathfinder.ranged").c_str(), &ranged)) c->SetFlag(ComponentPathfinder::IS_RANGED_ENTITY, ranged);
                    Tooltip(Get("editor.tooltip.component.pathfinder.ranged").c_str());
                }
                if (c->IsRangedEntity()) {
                    PrefabField prefabField("range");
                    InputOrDrag(LabelRow(Get("component.pathfinder.range")).c_str(), &c->range, draggable);
                    Tooltip(Get("editor.tooltip.component.pathfinder.range").c_str());
                    c->range = std::max(c->range, 0.0f);
                }
                {
                    PrefabField prefabField("metadata");
                    if (c->IsRangedEntity()) {
                        bool keepMoving = c->KeepsMovingInRange();
                        if (CheckboxRow(Get("component.pathfinder.keep_moving").c_str(), &keepMoving))
                            c->SetFlag(ComponentPathfinder::KEEP_MOVING_IN_RANGE, keepMoving);
                        Tooltip(Get("editor.tooltip.component.pathfinder.keep_moving").c_str());
                    }

                    bool dropOff = c->CanDropOff();
                    if (CheckboxRow(Get("component.pathfinder.can_drop_off").c_str(), &dropOff))
                        c->SetFlag(ComponentPathfinder::CAN_DROP_OFF, dropOff);
                    Tooltip(Get("editor.tooltip.component.pathfinder.can_drop_off").c_str());

                    bool doors = c->OpensDoors();
                    if (CheckboxRow(Get("component.pathfinder.opens_doors").c_str(), &doors))
                        c->SetFlag(ComponentPathfinder::OPENS_DOORS, doors);
                    Tooltip(Get("editor.tooltip.component.pathfinder.opens_doors").c_str());
                }
                EndSection();

                BeginSection(Get("component.pathfinder.facing_section").c_str());
                {
                    PrefabField prefabField("facing");
                    const std::string labels[] = {
                        Get("component.pathfinder.facing.move_direction"), Get("component.pathfinder.facing.target"), Get("component.pathfinder.facing.none")
                    };
                    const int value = static_cast<int>(c->facing);
                    if (SearchCombo::Begin(LabelRow(Get("component.pathfinder.facing")).c_str(), labels[value].c_str())) {
                        for (int i = 0; i < 3; ++i)
                            if (SearchCombo::Item(labels[i].c_str(), value == i)) c->facing = static_cast<PathfinderFacing>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.pathfinder.facing").c_str());
                }
                if (c->facing == PathfinderFacing::MOVE_DIRECTION) {
                    PrefabField prefabField("turning");
                    const std::string labels[] = {Get("component.pathfinder.turning.steps_45"), Get("component.pathfinder.turning.snap")};
                    const int value = static_cast<int>(c->turning);
                    if (SearchCombo::Begin(LabelRow(Get("component.pathfinder.turning")).c_str(), labels[value].c_str())) {
                        for (int i = 0; i < 2; ++i)
                            if (SearchCombo::Item(labels[i].c_str(), value == i)) c->turning = static_cast<PathfinderTurning>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.pathfinder.turning").c_str());
                }
                EndSection();

                BeginSection(Get("component.pathfinder.doom_numbers").c_str());
                {
                    const auto number = [&](const char *field, const char *labelKey, const char *tooltipKey, float *value) {
                        PrefabField prefabField(field);
                        InputOrDrag(LabelRow(Get(labelKey)).c_str(), value, draggable);
                        Tooltip(Get(tooltipKey).c_str());
                        *value = std::max(*value, 0.0f);
                    };

                    number("chaseStep", "component.pathfinder.chase_step", "editor.tooltip.component.pathfinder.chase_step", &c->chaseStep);
                    number("holdMinSteps", "component.pathfinder.hold_min", "editor.tooltip.component.pathfinder.hold_min", &c->holdMinSteps);
                    number("holdMaxSteps", "component.pathfinder.hold_max", "editor.tooltip.component.pathfinder.hold_max", &c->holdMaxSteps);
                    number("deadzone", "component.pathfinder.deadzone", "editor.tooltip.component.pathfinder.deadzone", &c->deadzone);
                    number("swapChance", "component.pathfinder.swap_chance", "editor.tooltip.component.pathfinder.swap_chance", &c->swapChance);
                    if (c->IsAirEntity()) {
                        number("floatSpeed", "component.pathfinder.float_speed", "editor.tooltip.component.pathfinder.float_speed", &c->floatSpeed);
                        number("floatRatio", "component.pathfinder.float_ratio", "editor.tooltip.component.pathfinder.float_ratio", &c->floatRatio);
                    }
                    number("pushFriction", "component.pathfinder.push_friction", "editor.tooltip.component.pathfinder.push_friction", &c->pushFriction);
                    c->pushFriction = std::min(c->pushFriction, 1.0f);
                    number("stuckTime", "component.pathfinder.stuck_time", "editor.tooltip.component.pathfinder.stuck_time", &c->stuckTime);
                }
                EndSection();

                if (!entity.HasComponent<ComponentRigidbody>())
                    ImGui::TextWrapped("%s", Get("component.pathfinder.no_rigidbody").c_str());
            } else { ImGui::TextDisabled("Pathfinder component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Light
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_LIGHT) {
            auto *c = entity.GetComponentInstance<ComponentLight>(instanceID);
            if (c) {
                const auto number = [&](const char *field, const char *key, float *value, const float low, const float high) {
                    PrefabField prefabField(field);
                    InputOrDrag(LabelRow(Get(std::string("component.light.") + key)).c_str(), value, draggable);
                    Tooltip(Get(std::string("editor.tooltip.component.light.") + key).c_str());
                    *value = std::clamp(*value, low, high);
                };

                {
                    PrefabField prefabField("type");
                    const std::string labels[] = {Get("component.light.type.point"), Get("component.light.type.spot")};
                    const int value = static_cast<int>(c->type);
                    if (SearchCombo::Begin(LabelRow(Get("component.light.type")).c_str(), labels[value].c_str())) {
                        for (int i = 0; i < 2; ++i)
                            if (SearchCombo::Item(labels[i].c_str(), value == i)) c->type = static_cast<LightType>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.light.type").c_str());
                }
                {
                    PrefabField prefabField("color");
                    ImGui::ColorEdit3(LabelRow(Get("component.light.color")).c_str(), &c->color.x);
                    Tooltip(Get("editor.tooltip.component.light.color").c_str());
                }
                {
                    PrefabField prefabField("intensity");
                    ImGui::DragFloat(LabelRow(Get("component.light.intensity")).c_str(), &c->intensity, 0.01f, 0.0f, 100.0f, "%.2f");
                    Tooltip(Get("editor.tooltip.component.light.intensity").c_str());
                    c->intensity = std::max(c->intensity, 0.0f);
                }
                number("range", "range", &c->range, 0.0f, 100000.0f);
                if (c->type == LightType::SPOT) {
                    number("outerAngle", "outer_angle", &c->outerAngle, MIN_SPOT_ANGLE, MAX_SPOT_ANGLE);
                    number("innerAngle", "inner_angle", &c->innerAngle, 0.0f, c->outerAngle);
                }
                {
                    PrefabField prefabField("offset");
                    InputOrDrag3(LabelRow(Get("component.light.offset")).c_str(), &c->offset.x, draggable);
                    Tooltip(Get("editor.tooltip.component.light.offset").c_str());
                }
                {
                    PrefabField prefabField("castShadows");
                    CheckboxRow(Get("component.light.cast_shadows").c_str(), &c->castShadows);
                    Tooltip(Get("editor.tooltip.component.light.cast_shadows").c_str());
                }
            } else { ImGui::TextDisabled("Light component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Particle Emitter
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_PARTICLE_EMITTER) {
            auto *c = entity.GetComponentInstance<ComponentParticleEmitter>(instanceID);
            if (c) {
                const auto number = [&](const char *field, const char *key, float *value, const float low = 0.0f) {
                    PrefabField prefabField(field);
                    InputOrDrag(LabelRow(Get(std::string("component.particle_emitter.") + key)).c_str(), value, draggable);
                    Tooltip(Get(std::string("editor.tooltip.component.particle_emitter.") + key).c_str());
                    *value = std::max(*value, low);
                };
                const auto whole = [&](const char *field, const char *key, int *value) {
                    PrefabField prefabField(field);
                    ImGui::DragInt(LabelRow(Get(std::string("component.particle_emitter.") + key)).c_str(), value);
                    Tooltip(Get(std::string("editor.tooltip.component.particle_emitter.") + key).c_str());
                    *value = std::max(*value, 0);
                };
                const auto flag = [&](const char *field, const char *key, bool *value) {
                    PrefabField prefabField(field);
                    CheckboxRow(Get(std::string("component.particle_emitter.") + key).c_str(), value);
                    Tooltip(Get(std::string("editor.tooltip.component.particle_emitter.") + key).c_str());
                };
                const auto colorField = [&](const char *field, const char *key, Vector4 *value) {
                    PrefabField prefabField(field);
                    ImGui::ColorEdit4(LabelRow(Get(std::string("component.particle_emitter.") + key)).c_str(), &value->x);
                    Tooltip(Get(std::string("editor.tooltip.component.particle_emitter.") + key).c_str());
                };
                const auto textureList = [&](const char *field, const char *key, std::vector<std::string> &list) {
                    PrefabField prefabField(field);
                    ImGui::PushID(field);
                    ImGui::TextUnformatted(Get(std::string("component.particle_emitter.") + key).c_str());
                    Tooltip(Get(std::string("editor.tooltip.component.particle_emitter.") + key).c_str());
                    for (std::size_t i = 0; i < list.size(); ++i) {
                        ImGui::PushID(static_cast<int>(i));
                        MapEditorInternal::DrawAssetField("", list[i], AssetKind::Texture, 40.0f);
                        ImGui::SameLine();
                        const bool removed = ImGui::SmallButton("X");
                        ImGui::PopID();
                        if (removed) {
                            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                            break;
                        }
                    }
                    if (ImGui::SmallButton(Get("component.particle_emitter.add_texture").c_str())) list.emplace_back();
                    ImGui::PopID();
                };

                if (particlePreviewAllowed) {
                    ImGui::PushID("ParticlePreview");
                    if (ImGui::Button(Get("component.particle_emitter.preview_play").c_str())) ParticleSystem::PreviewPlay(*c);
                    Tooltip(Get("editor.tooltip.component.particle_emitter.preview_play").c_str());
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!ParticleSystem::IsPreviewing(c->instanceID));
                    if (ImGui::Button(Get("component.particle_emitter.preview_stop").c_str())) ParticleSystem::PreviewStop(c->instanceID);
                    ImGui::EndDisabled();
                    Tooltip(Get("editor.tooltip.component.particle_emitter.preview_stop").c_str());
                    ImGui::PopID();
                }

                BeginSection(Get("component.particle_emitter.emission").c_str());
                flag("playOnStart", "play_on_start", &c->playOnStart);
                flag("loop", "loop", &c->loop);
                number("duration", "duration", &c->duration);
                number("rate", "rate", &c->rate);
                whole("burstMin", "burst_min", &c->burstMin);
                whole("burstMax", "burst_max", &c->burstMax);
                c->burstMax = std::max(c->burstMax, c->burstMin);
                textureList("textures", "textures", c->textures);
                flag("animate", "animate", &c->animate);
                EndSection();

                BeginSection(Get("component.particle_emitter.motion").c_str());
                {
                    PrefabField prefabField("offset");
                    InputOrDrag3(LabelRow(Get("component.particle_emitter.offset")).c_str(), &c->offset.x, draggable);
                    Tooltip(Get("editor.tooltip.component.particle_emitter.offset").c_str());
                }
                {
                    PrefabField prefabField("direction");
                    InputOrDrag3(LabelRow(Get("component.particle_emitter.direction")).c_str(), &c->direction.x, draggable);
                    Tooltip(Get("editor.tooltip.component.particle_emitter.direction").c_str());
                }
                number("spread", "spread", &c->spread);
                c->spread = std::min(c->spread, 180.0f);
                number("speedMin", "speed_min", &c->speedMin);
                number("speedMax", "speed_max", &c->speedMax);
                c->speedMax = std::max(c->speedMax, c->speedMin);
                number("gravity", "gravity", &c->gravity, -100000.0f);
                number("drag", "drag", &c->drag);
                EndSection();

                BeginSection(Get("component.particle_emitter.look").c_str());
                number("lifetimeMin", "lifetime_min", &c->lifetimeMin);
                number("lifetimeMax", "lifetime_max", &c->lifetimeMax);
                c->lifetimeMax = std::max(c->lifetimeMax, c->lifetimeMin);
                number("sizeMin", "size_min", &c->sizeMin);
                number("sizeMax", "size_max", &c->sizeMax);
                c->sizeMax = std::max(c->sizeMax, c->sizeMin);
                number("sizeEnd", "size_end", &c->sizeEnd);
                colorField("colorStart", "color_start", &c->colorStart);
                colorField("colorEnd", "color_end", &c->colorEnd);
                EndSection();

                BeginSection(Get("component.particle_emitter.surfaces").c_str());
                {
                    PrefabField prefabField("collision");
                    const std::string labels[] = {
                        Get("component.particle_emitter.collision.none"), Get("component.particle_emitter.collision.die"), Get("component.particle_emitter.collision.bounce")
                    };
                    const int value = static_cast<int>(c->collision);
                    if (SearchCombo::Begin(LabelRow(Get("component.particle_emitter.collision")).c_str(), labels[value].c_str())) {
                        for (int i = 0; i < 3; ++i)
                            if (SearchCombo::Item(labels[i].c_str(), value == i)) c->collision = static_cast<ParticleCollision>(i);
                        SearchCombo::End();
                    }
                    Tooltip(Get("editor.tooltip.component.particle_emitter.collision").c_str());
                }
                if (c->collision == ParticleCollision::BOUNCE) number("bounciness", "bounciness", &c->bounciness);
                if (c->collision != ParticleCollision::NONE) {
                    textureList("stainTextures", "stain_textures", c->stainTextures);
                    if (!c->stainTextures.empty()) {
                        number("stainChance", "stain_chance", &c->stainChance);
                        c->stainChance = std::min(c->stainChance, 1.0f);
                        number("stainSizeMin", "stain_size_min", &c->stainSizeMin);
                        number("stainSizeMax", "stain_size_max", &c->stainSizeMax);
                        c->stainSizeMax = std::max(c->stainSizeMax, c->stainSizeMin);
                        number("stainLifetime", "stain_lifetime", &c->stainLifetime);
                        colorField("stainColor", "stain_color", &c->stainColor);
                        {
                            PrefabField prefabField("noStainTag");
                            bool useTag = c->noStainTag != NO_TAG;
                            TagId tag = useTag ? c->noStainTag : TagId{0};
                            if (DrawTagCombo(LabelRow(Get("component.particle_emitter.no_stain_tag")).c_str(), tag, TagRegistry::TagKind::NORMAL, &useTag))
                                c->noStainTag = useTag ? tag : NO_TAG;
                            Tooltip(Get("editor.tooltip.component.particle_emitter.no_stain_tag").c_str());
                        }
                    }
                }
                EndSection();
            } else { ImGui::TextDisabled("Particle Emitter component missing"); }
        }

        // ════════════════════════════════════════════════════════════════════
        //  Monster AI
        // ════════════════════════════════════════════════════════════════════
        else if (componentType == CMP_MONSTER_AI) {
            auto *c = entity.GetComponentInstance<ComponentMonsterAI>(instanceID);
            if (c) {
                if (entity.GetComponent<ComponentMonsterAI>() != c)
                    ImGui::TextWrapped("%s", Get("component.monster_ai.not_first").c_str());

                const auto number = [&](const char *field, const char *labelKey, const char *tooltipKey, float *value) {
                    PrefabField prefabField(field);
                    InputOrDrag(LabelRow(Get(labelKey)).c_str(), value, draggable);
                    Tooltip(Get(tooltipKey).c_str());
                    *value = std::max(*value, 0.0f);
                };
                const auto flag = [&](const char *field, const char *labelKey, const char *tooltipKey, bool *value) {
                    PrefabField prefabField(field);
                    CheckboxRow(Get(labelKey).c_str(), value);
                    Tooltip(Get(tooltipKey).c_str());
                };

                BeginSection(Get("component.monster_ai.body").c_str());
                number("health", "component.monster_ai.health", "editor.tooltip.component.monster_ai.health", &c->health);

                const auto flipbookField = [&](const char *field, const char *labelKey, const char *tooltipKey, std::string &value) {
                    PrefabField prefabField(field);
                    MapEditorInternal::DrawAssetField(Get(labelKey).c_str(), value, AssetKind::Flipbook);
                    Tooltip(Get(tooltipKey).c_str());
                };
                flipbookField("walkFlipbook", "component.monster_ai.walk_flipbook", "editor.tooltip.component.monster_ai.walk_flipbook", c->walkFlipbook);
                flipbookField("attackFlipbook", "component.monster_ai.attack_flipbook", "editor.tooltip.component.monster_ai.attack_flipbook", c->attackFlipbook);
                flipbookField("dieFlipbook", "component.monster_ai.die_flipbook", "editor.tooltip.component.monster_ai.die_flipbook", c->dieFlipbook);

                if ((!c->walkFlipbook.empty() || !c->attackFlipbook.empty() || !c->dieFlipbook.empty()) && !entity.HasComponent<ComponentFlipbook>())
                    ImGui::TextWrapped("%s", Get("component.monster_ai.no_flipbook").c_str());
                EndSection();

                BeginSection(Get("component.monster_ai.senses").c_str());
                {
                    PrefabField prefabField("targetTags");
                    ImGui::TextUnformatted(Get("component.monster_ai.target_tags").c_str());
                    Tooltip(Get("editor.tooltip.component.monster_ai.target_tags").c_str());
                    ImGui::PushID("MonsterTargetTags");
                    DrawTagsEditor(c->targetTags);
                    ImGui::PopID();
                }
                number("sightFov", "component.monster_ai.sight_fov", "editor.tooltip.component.monster_ai.sight_fov", &c->sightFov);
                number("sightRange", "component.monster_ai.sight_range", "editor.tooltip.component.monster_ai.sight_range", &c->sightRange);
                number("nearRange", "component.monster_ai.near_range", "editor.tooltip.component.monster_ai.near_range", &c->nearRange);
                number("lookInterval", "component.monster_ai.look_interval", "editor.tooltip.component.monster_ai.look_interval", &c->lookInterval);
                flag("hearing", "component.monster_ai.hearing", "editor.tooltip.component.monster_ai.hearing", &c->hearing);
                flag("ambush", "component.monster_ai.ambush", "editor.tooltip.component.monster_ai.ambush", &c->ambush);
                flag("startAwake", "component.monster_ai.start_awake", "editor.tooltip.component.monster_ai.start_awake", &c->startAwake);
                EndSection();

                BeginSection(Get("component.monster_ai.attacks").c_str());
                flag("hasMelee", "component.monster_ai.has_melee", "editor.tooltip.component.monster_ai.has_melee", &c->hasMelee);
                if (c->hasMelee) number("meleeRange", "component.monster_ai.melee_range", "editor.tooltip.component.monster_ai.melee_range", &c->meleeRange);
                flag("hasMissile", "component.monster_ai.has_missile", "editor.tooltip.component.monster_ai.has_missile", &c->hasMissile);
                if (c->hasMissile) {
                    number("reactionTime", "component.monster_ai.reaction_time", "editor.tooltip.component.monster_ai.reaction_time", &c->reactionTime);
                    number("missileMinRange", "component.monster_ai.missile_min_range", "editor.tooltip.component.monster_ai.missile_min_range", &c->missileMinRange);
                    number("missileMaxRange", "component.monster_ai.missile_max_range", "editor.tooltip.component.monster_ai.missile_max_range", &c->missileMaxRange);
                    number("missileDistanceOffset", "component.monster_ai.missile_distance_offset", "editor.tooltip.component.monster_ai.missile_distance_offset", &c->missileDistanceOffset);
                    number("missileDistanceScale", "component.monster_ai.missile_distance_scale", "editor.tooltip.component.monster_ai.missile_distance_scale", &c->missileDistanceScale);
                    number("missileDistanceCap", "component.monster_ai.missile_distance_cap", "editor.tooltip.component.monster_ai.missile_distance_cap", &c->missileDistanceCap);
                }
                number("attackPause", "component.monster_ai.attack_pause", "editor.tooltip.component.monster_ai.attack_pause", &c->attackPause);
                number("chaseStep", "component.monster_ai.chase_step", "editor.tooltip.component.monster_ai.chase_step", &c->chaseStep);
                flag("aggressive", "component.monster_ai.aggressive", "editor.tooltip.component.monster_ai.aggressive", &c->aggressive);
                flag("faceTargetOnAttack", "component.monster_ai.face_target", "editor.tooltip.component.monster_ai.face_target", &c->faceTargetOnAttack);
                EndSection();

                BeginSection(Get("component.monster_ai.pain").c_str());
                number("painChance", "component.monster_ai.pain_chance", "editor.tooltip.component.monster_ai.pain_chance", &c->painChance);
                number("painPause", "component.monster_ai.pain_pause", "editor.tooltip.component.monster_ai.pain_pause", &c->painPause);
                flag("infights", "component.monster_ai.infights", "editor.tooltip.component.monster_ai.infights", &c->infights);
                if (c->infights) number("targetLockTime", "component.monster_ai.target_lock_time", "editor.tooltip.component.monster_ai.target_lock_time", &c->targetLockTime);
                EndSection();

                BeginSection(Get("component.monster_ai.other").c_str());
                number("activeChance", "component.monster_ai.active_chance", "editor.tooltip.component.monster_ai.active_chance", &c->activeChance);
                flag("drivePathfinder", "component.monster_ai.drive_pathfinder", "editor.tooltip.component.monster_ai.drive_pathfinder", &c->drivePathfinder);
                EndSection();

                if (c->drivePathfinder && !entity.HasComponent<ComponentPathfinder>())
                    ImGui::TextWrapped("%s", Get("component.monster_ai.no_pathfinder").c_str());
                if (!c->hasMelee && !c->hasMissile)
                    ImGui::TextWrapped("%s", Get("component.monster_ai.no_attacks").c_str());
            } else { ImGui::TextDisabled("Monster AI component missing"); }
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Runtime HUD hint overlay
    //  Call every frame from the Runtime Editor tick (not the Map Editor).
    //  Place it after all other ImGui windows are drawn.
    // ─────────────────────────────────────────────────────────────────────────
    void DrawRuntimeHUD() {
        // Pin to bottom-left corner with a small margin
        const float PAD = 10.0f;
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImVec2 workPos  = vp->WorkPos;
        ImVec2 workSize = vp->WorkSize;

        ImVec2 windowPos = ImVec2(workPos.x + PAD, workPos.y + workSize.y - PAD);
        ImGui::SetNextWindowPos(windowPos, ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.35f);
        ImGui::SetNextWindowSize(ImVec2(0, 0)); // auto-size

        constexpr ImGuiWindowFlags hudFlags =
            ImGuiWindowFlags_NoDecoration   |
            ImGuiWindowFlags_NoInputs        |
            ImGuiWindowFlags_NoNav           |
            ImGuiWindowFlags_NoMove          |
            ImGuiWindowFlags_NoSavedSettings |
            //ImGuiWindowFlags_NoBringToDisplayFrontOnFocus |
            ImGuiWindowFlags_NoFocusOnAppearing;

        if (ImGui::Begin("##RuntimeHUD", nullptr, hudFlags)) {
            ImGui::TextDisabled("WASD");
            ImGui::SameLine(60);
            ImGui::TextUnformatted("Move");
            ImGui::TextDisabled("Space");
            ImGui::SameLine(60);
            ImGui::TextUnformatted("Up");
            ImGui::TextDisabled("CTRL");
            ImGui::SameLine(60);
            ImGui::TextUnformatted("Down");
            ImGui::TextDisabled("RMB");
            ImGui::SameLine(60);
            ImGui::TextUnformatted("Pick wall / entity / sector");
            ImGui::TextDisabled("ESC");
            ImGui::SameLine(60);
            ImGui::TextUnformatted("Close");
        }
        ImGui::End();
    }

    // ─────────────────────────────────────────────────────────────────────────
    //  Focus helper
    // ─────────────────────────────────────────────────────────────────────────
    namespace {
        struct Toast {
            char message[128];
            float remainingSeconds;
            bool isError;
        };

        Toast s_toast{};

        // The window's `pivot` point goes at `position`.
        void DrawToast(const float dt, const ImVec2 position, const ImVec2 pivot) {
            if (s_toast.remainingSeconds <= 0.0f) return;
            s_toast.remainingSeconds -= dt;

            ImGui::SetNextWindowPos(position, ImGuiCond_Always, pivot);
            ImGui::SetNextWindowBgAlpha(0.88f);

            constexpr ImGuiWindowFlags flags =
                    ImGuiWindowFlags_NoDecoration |
                    ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings |
                    ImGuiWindowFlags_NoFocusOnAppearing |
                    ImGuiWindowFlags_NoNav |
                    ImGuiWindowFlags_AlwaysAutoResize;

            ImGui::Begin("##Toast", nullptr, flags);

            const ImVec4 col = s_toast.isError
                                   ? ImVec4(1.00f, 0.45f, 0.45f, 1.00f)
                                   : ImVec4(0.55f, 1.00f, 0.65f, 1.00f);

            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::Text("  %s  ", s_toast.message);
            ImGui::PopStyleColor();

            ImGui::End();
        }
    }

    void ShowNotification(const char *msg, const bool isError, const float duration) {
        std::strncpy(s_toast.message, msg, sizeof(s_toast.message) - 1);
        s_toast.message[sizeof(s_toast.message) - 1] = '\0';
        s_toast.remainingSeconds = duration;
        s_toast.isError = isError;
    }

    void DrawNotification(const float dt) {
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        constexpr float margin = 16.0f;

        DrawToast(dt, ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y - margin), ImVec2(0.5f, 1.0f));
    }

    void DrawNotificationBelow(const float dt, const float topY) {
        const ImGuiViewport *vp = ImGui::GetMainViewport();

        DrawToast(dt, ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, topY), ImVec2(0.5f, 0.0f));
    }

    void SetImGuiFocus(const bool focus) {
        ImGuiIO &io = ImGui::GetIO();
        if (focus) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        else       io.ConfigFlags |=  ImGuiConfigFlags_NoMouse;
    }

} // namespace ImGuiDrawFunctions

namespace ImGuiDrawFunctions {
    bool DrawEventVariablePicker(const char *label, EventVariableID &id, const float width) {
        return DrawEventVariableCombo(label, id, width, true);
    }

    int DrawHistoryList(const std::vector<std::string>& undoLabels,
                        const std::vector<std::string>& redoLabels,
                        const std::string& initialLabel) {
        int clicked = -1;

        const int done = static_cast<int>(undoLabels.size());
        const int total = done + static_cast<int>(redoLabels.size());

        if (ImGui::BeginChild("##HistoryList")) {
            for (int position = total; position >= 0; --position) {
                const bool redoRow = position > done;
                const std::string& label = position == 0 ? initialLabel
                                         : redoRow ? redoLabels[position - done - 1]
                                         : undoLabels[position - 1];

                ImGui::PushID(position);
                if (redoRow) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));

                if (ImGui::Selectable(label.c_str(), position == done) && position != done) clicked = position;

                if (redoRow) ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        return clicked;
    }
}
