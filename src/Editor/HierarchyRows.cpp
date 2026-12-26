#include "HierarchyRows.hpp"

#include <cstring>
#include <map>
#include <utility>

#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"

namespace MapEditorInternal {
    namespace {
        using Localisation::Get;

        // The list, and which UI its rows are of (0: the open level).
        using ListKey = std::pair<HierarchyList, std::uint64_t>;

        ListKey KeyOf(const HierarchyList list) {
            return {list, list == HierarchyList::UIEntities ? uiEditedLayout : 0};
        }

        std::map<ListKey, std::unordered_set<ID>> foldedRows;

        std::map<HierarchyList, std::pair<ListKey, ID>> lastPrimary;
        std::map<HierarchyList, ID> rowToReveal;

        struct Rename {
            ListKey key;
            ID id = INVALID_ID;
            std::string original;
            std::string text;
            bool active = false;  // the field has got the keyboard
            int lastFrame = 0;    // drawn last; gone when its row stops being drawn
        };
        std::optional<Rename> rename;

        constexpr const char* LAYOUT_ENTITY_PAYLOAD = "TILKY_LAYOUT_ENTITY";
        constexpr const char* SECTOR_ROW_PAYLOAD = "TILKY_SECTOR_ROW";

        // Where the object of the row keeps its name; nullptr if it's gone.
        std::string* NameOf(Level& level, const HierarchyList list, const ID id) {
            const auto in = [id](auto& objects) -> std::string* {
                for (auto& object : objects) if (object.id == id) return &object.name;
                return nullptr;
            };

            switch (list) {
                case HierarchyList::Sectors: return in(level.sectors);
                case HierarchyList::Walls: return in(level.walls);
                case HierarchyList::Linedefs: return in(level.linedefs);
                default: return in(level.entities);
            }
        }

        // The Inspector's copy of the Map's selected entity.
        void RefreshSelectedEntity(const Level& level) {
            if (&level != &EditorLevel()) return;
            if (const Entity* entity = level.GetEntity(selectedEntity.id)) selectedEntity = *entity;
        }

        void ApplyRename(Level& level, const HierarchyList list, const ID id, const std::string& text) {
            std::string* name = NameOf(level, list, id);
            if (name == nullptr || *name == text) return;

            constexpr const char* label = "editor.history.rename";

            if (list == HierarchyList::Entities || list == HierarchyList::UIEntities) {
                EntitiesSnapshot before = CaptureEntitiesSnapshot();
                *name = text;
                RefreshSelectedEntity(level);
                PushEntitiesUndo(std::move(before), label);
            }
            else {
                GeometrySnapshot before = CaptureGeometryUndoSnapshot();
                *name = text;
                PushGeometryUndoSnapshot(std::move(before), label);
            }
            MarkUnsavedChanges();
        }

        std::string WithCount(const std::string& label, const std::size_t count) {
            return count > 1 ? label + " (" + std::to_string(count) + ")" : label;
        }
    }

    // ---------------------------------------------------------------------
    // Folding
    // ---------------------------------------------------------------------

    bool IsHierarchyRowFolded(const HierarchyList list, const ID id) {
        const auto found = foldedRows.find(KeyOf(list));
        return found != foldedRows.end() && found->second.contains(id);
    }

    void SetHierarchyRowFolded(const HierarchyList list, const ID id, const bool folded) {
        if (folded) foldedRows[KeyOf(list)].insert(id);
        else if (const auto found = foldedRows.find(KeyOf(list)); found != foldedRows.end()) found->second.erase(id);
    }

    void DrawHierarchyFoldArrow(const HierarchyList list, const ID id, const bool hasChildren, const bool reserve) {
        if (!reserve) return;

        const float size = ImGui::GetFontSize();

        if (hasChildren) {
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const bool folded = IsHierarchyRowFolded(list, id);

            if (ImGui::InvisibleButton("##Fold", ImVec2(size, ImGui::GetTextLineHeight()))) SetHierarchyRowFolded(list, id, !folded);

            constexpr float scale = 0.7f;
            const float inset = size * (1.0f - scale) * 0.5f;
            ImGui::RenderArrow(ImGui::GetWindowDrawList(), ImVec2(position.x + inset, position.y + inset),
                               ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled),
                               folded ? ImGuiDir_Right : ImGuiDir_Down, scale);
        }
        else ImGui::Dummy(ImVec2(size, ImGui::GetTextLineHeight()));

        ImGui::SameLine(0.0f, 2.0f);
    }

    void ForgetHierarchyState() {
        // A layout's rows are still the same.
        std::erase_if(foldedRows, [](const auto& entry) { return entry.first.second == 0; });
        lastPrimary.clear();
        rowToReveal.clear();
        rename.reset();
    }

    // ---------------------------------------------------------------------
    // Showing what gets selected elsewhere
    // ---------------------------------------------------------------------

    bool HierarchySelectionChanged(const HierarchyList list, const ID primary) {
        const std::pair<ListKey, ID> now{KeyOf(list), primary};

        auto [last, isNew] = lastPrimary.try_emplace(list, KeyOf(list), INVALID_ID);
        if (last->second == now) return false;

        last->second = now;
        rowToReveal[list] = primary;
        return primary != INVALID_ID;
    }

    void ScrollToRevealedHierarchyRow(const HierarchyList list, const ID id) {
        const auto found = rowToReveal.find(list);
        if (found == rowToReveal.end() || found->second != id || id == INVALID_ID) return;

        rowToReveal.erase(found);
        if (!ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
    }

    // ---------------------------------------------------------------------
    // Renaming
    // ---------------------------------------------------------------------

    void BeginHierarchyRename(const HierarchyList list, const ID id, const std::string& name) {
        rename = Rename{KeyOf(list), id, name, name, false, ImGui::GetFrameCount()};
    }

    bool DrawHierarchyRename(Level& level, const HierarchyList list, const ID id) {
        if (!rename.has_value() || rename->key != KeyOf(list) || rename->id != id) return false;

        // Its row was away (folded, filtered out, another tab): given up.
        if (ImGui::GetFrameCount() - rename->lastFrame > 2) {
            rename.reset();
            return false;
        }
        rename->lastFrame = ImGui::GetFrameCount();

        // Asked for until it has it: a menu closing takes the focus back.
        if (!rename->active) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##Rename", &rename->text, ImGuiInputTextFlags_AutoSelectAll);

        if (ImGui::IsItemActive()) rename->active = true;
        else if (rename->active) {
            // Escape has put the old name back in the field.
            const std::string text = rename->text;
            rename.reset();
            ApplyRename(level, list, id, text);
        }

        return true;
    }

    void OpenRenamedHierarchyList(const HierarchyList list) {
        if (rename.has_value() && rename->key == KeyOf(list) && !rename->active) ImGui::SetNextItemOpen(true);
    }

    bool HandleHierarchyRenameKey(Level& level) {
        if (ImGui::GetIO().WantTextInput || keyBindBeingListened != nullptr || DoesAssetBrowserHaveKeyboard()) return false;

        // Not while the Scene has the keys: the game may be playing there.
        const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (!focused && keyboardPanel == EditorPanel::Scene) return false;
        if (!GetKeyBindDown(KEYBIND_RENAME)) return false;

        const auto begin = [](Level& from, const HierarchyList list, const ID id) {
            const std::string* name = NameOf(from, list, id);
            if (name == nullptr) return false;

            BeginHierarchyRename(list, id, *name);
            if (list == HierarchyList::Sectors) UnfoldHierarchyParents(list, from.sectors, id);
            else if (list == HierarchyList::Entities || list == HierarchyList::UIEntities) UnfoldHierarchyParents(list, from.entities, id);
            return true;
        };

        // A UI selection only stays while the Inspector shows it.
        bool started = false;
        if (selectedUIEntityID != INVALID_ID) {
            UIEditedLevelScope editedScope;
            started = begin(LevelManager::CurrentLevel(), HierarchyList::UIEntities, selectedUIEntityID);
        }
        else if (!selectedEntities.empty()) started = begin(level, HierarchyList::Entities, selectedEntity.id);
        else if (!selectedSectors.empty()) started = begin(level, HierarchyList::Sectors, selectedSectorID);
        else if (!selectedWalls.empty()) started = begin(level, HierarchyList::Walls, selectedWallID);
        else if (!selectedLinedefs.empty()) started = begin(level, HierarchyList::Linedefs, selectedLinedefID);

        // Selecting on a canvas brings the Inspector up, often a tab of the
        // same dock. This is the Hierarchy's window.
        if (started && !focused) ImGui::SetWindowFocus();
        return started;
    }

    void HierarchyRenameMenuItem(const HierarchyList list, const ID id, const std::string& name) {
        if (ImGui::MenuItem(Get("editor.hierarchy.rename").c_str(), KeyBindName(KEYBIND_RENAME).c_str())) BeginHierarchyRename(list, id, name);
    }

    // ---------------------------------------------------------------------
    // Parenting by dragging
    // ---------------------------------------------------------------------

    const char* HierarchyDragPayload(const HierarchyList list) {
        if (list == HierarchyList::Sectors) return SECTOR_ROW_PAYLOAD;
        return list == HierarchyList::UIEntities && uiEditedLayout != 0 ? LAYOUT_ENTITY_PAYLOAD : ENTITY_REF_PAYLOAD;
    }

    std::optional<ID> HierarchyDropTarget(const HierarchyList list, const std::function<bool(ID)>& accepts) {
        const ImGuiPayload* payload = ImGui::GetDragDropPayload();
        const char* type = HierarchyDragPayload(list);
        if (payload == nullptr || !payload->IsDataType(type)) return std::nullopt;

        LevelObjectDragPayload dragged;
        std::memcpy(&dragged, payload->Data, sizeof(dragged));

        // One dragged on the map has been moving along with the cursor.
        if (dragged.fromCanvas || !accepts(dragged.id) || !ImGui::BeginDragDropTarget()) return std::nullopt;

        const bool dropped = ImGui::AcceptDragDropPayload(type) != nullptr;
        ImGui::EndDragDropTarget();

        return dropped ? std::optional(dragged.id) : std::nullopt;
    }

    std::vector<ID> DraggedHierarchyEntities(const Level& level, const HierarchyList list, const ID dragged) {
        const std::vector<ID>& selection = list == HierarchyList::UIEntities ? selectedUIEntities : selectedEntities;
        if (std::ranges::find(selection, dragged) == selection.end()) return {dragged};
        return level.TopmostEntities(selection);
    }

    bool CanSetEntitiesParent(const Level& level, const std::vector<ID>& entities, const ID parent) {
        bool changes = false;

        for (const ID id : entities) {
            const Entity* entity = level.GetEntity(id);
            if (entity == nullptr || !level.CanParentEntity(id, parent)) return false;
            changes |= entity->parentID != parent;
        }

        return changes;
    }

    void SetEntitiesParent(Level& level, const HierarchyList list, const std::vector<ID>& entities, const ID parent) {
        if (!CanSetEntitiesParent(level, entities, parent)) return;

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        for (const ID id : entities) level.SetEntityParent(id, parent);

        if (parent != INVALID_ID) SetHierarchyRowFolded(list, parent, false);
        RefreshSelectedEntity(level);
        PushEntitiesUndo(std::move(before), parent != INVALID_ID ? "editor.history.set_parent" : "editor.history.unparent",
                         static_cast<int>(entities.size()));
        MarkUnsavedChanges();
    }

    // ---------------------------------------------------------------------
    // The right-click menu
    // ---------------------------------------------------------------------

    HierarchyAction DrawHierarchyEntityMenu(Level& level, const HierarchyList list, const Entity& entity, const std::vector<ID>& targets,
                                            const std::function<void()>& extraItems) {
        const bool ui = list == HierarchyList::UIEntities;
        const std::size_t count = targets.size();
        const ID id = entity.id; // Create Child, in extraItems, can move the entities

        HierarchyAction action = HierarchyAction::None;
        const auto item = [&](const char* labelKey, const std::string& shortcut, const HierarchyAction result, const bool enabled = true) {
            if (ImGui::MenuItem(WithCount(Get(labelKey), count).c_str(), shortcut.c_str(), false, enabled)) action = result;
        };

        HierarchyRenameMenuItem(list, entity.id, entity.name);
        if (ImGui::MenuItem(WithCount(Get("editor.hierarchy.enabled"), count).c_str(), nullptr, entity.HasFlag(Entity::EntityFlag::ENABLED)))
            action = HierarchyAction::ToggleEnabled;

        ImGui::Separator();

        if (ui) {
            item("editor.hierarchy.cut", ComboName(COMBO_UI_CUT), HierarchyAction::Cut);
            item("editor.hierarchy.copy", ComboName(COMBO_UI_COPY), HierarchyAction::Copy);
            if (ImGui::MenuItem(Get("editor.hierarchy.paste").c_str(), ComboName(COMBO_UI_PASTE).c_str(), false, CanPasteUIEntities()))
                action = HierarchyAction::Paste;
        }
        item("editor.ui.context.duplicate", ComboName(ui ? COMBO_UI_DUPLICATE : COMBO_DUPLICATE), HierarchyAction::Duplicate);

        ImGui::Separator();

        if (extraItems) extraItems();
        if (ui) {
            item("editor.hierarchy.group", ComboName(COMBO_UI_GROUP), HierarchyAction::Group);
            if (CanUngroupUIEntities() && IsUIEntitySelected(id)) item("editor.hierarchy.ungroup", {}, HierarchyAction::Ungroup);
        }
        item("editor.hierarchy.unparent", {}, HierarchyAction::Unparent, CanSetEntitiesParent(level, level.TopmostEntities(targets), INVALID_ID));

        ImGui::Separator();

        item("editor.delete", KeyBindName(ui ? KEYBIND_UI_DELETE : KEYBIND_DELETE), HierarchyAction::Delete);

        ImGui::Separator();

        if (ImGui::MenuItem(Get("common.copy_id").c_str())) {
            ImGui::SetClipboardText(std::to_string(id).c_str());
            ImGuiDrawFunctions::ShowNotification(Get("editor.notification.entity_id_copied").c_str());
        }

        return action;
    }

    void ToggleEntitiesEnabled(Level& level, const std::vector<ID>& targets, const ID clicked) {
        const Entity* source = level.GetEntity(clicked);
        if (source == nullptr) return;

        const bool enabled = !source->HasFlag(Entity::EntityFlag::ENABLED);

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        for (const ID id : targets)
            if (Entity* entity = level.GetEntity(id)) entity->SetFlag(Entity::EntityFlag::ENABLED, enabled);

        RefreshSelectedEntity(level);
        PushEntitiesUndo(std::move(before), enabled ? "editor.history.enable_entities" : "editor.history.disable_entities",
                         static_cast<int>(targets.size()));
        MarkUnsavedChanges();
    }
}
