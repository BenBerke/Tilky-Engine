#include "HierarchyRows.hpp"

#include <cmath>
#include <cstring>
#include <map>
#include <utility>

#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"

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
        constexpr const char* WALL_ROW_PAYLOAD = "TILKY_WALL_ROW";
        constexpr const char* LINEDEF_ROW_PAYLOAD = "TILKY_LINEDEF_ROW";

        bool IsEntityList(const HierarchyList list) {
            return list == HierarchyList::Entities || list == HierarchyList::UIEntities;
        }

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

        // The dragged row of this list, if one is being dragged.
        std::optional<ID> DraggedRow(const HierarchyList list) {
            const ImGuiPayload* payload = ImGui::GetDragDropPayload();
            if (payload == nullptr || !payload->IsDataType(HierarchyDragPayload(list))) return std::nullopt;

            LevelObjectDragPayload dragged;
            std::memcpy(&dragged, payload->Data, sizeof(dragged));

            // One dragged on the map has been moving along with the cursor.
            return dragged.fromCanvas ? std::nullopt : std::optional(dragged.id);
        }

        // The place between rows[gap - 1] and rows[gap]. Between a last child
        // and what follows its parent there are several: the cursor's
        // distance from the left picks how deep. `depth`: the one it got.
        HierarchyPlace PlaceBetweenRows(const std::vector<HierarchyRow>& rows, const std::size_t gap, const int wantedDepth, int& depth) {
            const int shallowest = gap < rows.size() ? rows[gap].depth : 0;
            const int deepest = std::max(shallowest, gap > 0 ? rows[gap - 1].depth : 0);
            depth = std::clamp(wantedDepth, shallowest, deepest);

            HierarchyPlace place;
            place.position = HierarchyPlace::Position::After;

            for (std::size_t i = gap; i-- > 0;) {
                if (rows[i].depth == depth && place.after == INVALID_ID) place.after = rows[i].id;
                if (rows[i].depth < depth) {
                    place.parent = rows[i].id;
                    break;
                }
                if (depth == 0 && place.after != INVALID_ID) break;
            }
            return place;
        }

        struct HierarchyNode {
            ID id = INVALID_ID;
            ID parent = INVALID_ID;
            bool shown = true; // has a row in the list
        };

        // The order the objects are in once `moved`, which have their new
        // parent already, are at `place`: indices into `nodes`. Their children
        // come along, and everything else keeps its order.
        std::vector<std::size_t> OrderAfterMove(const std::vector<HierarchyNode>& nodes, const std::vector<ID>& moved, const HierarchyPlace& place) {
            std::unordered_map<ID, ID> parentOf;
            for (const HierarchyNode& node : nodes) parentOf[node.id] = node.parent;

            const auto isUnder = [&](ID id, const auto& isIt) {
                for (std::size_t steps = 0; id != INVALID_ID && steps <= nodes.size(); ++steps) {
                    if (isIt(id)) return true;
                    const auto found = parentOf.find(id);
                    if (found == parentOf.end()) return false;
                    id = found->second;
                }
                return false;
            };

            const std::unordered_set<ID> movedIDs(moved.begin(), moved.end());
            const auto isMoved = [&](const ID id) { return movedIDs.contains(id); };

            // The sibling to end up below. One that moves itself stands for
            // the one before it.
            ID above = INVALID_ID;
            if (place.position == HierarchyPlace::Position::Last || place.after != INVALID_ID) {
                for (const HierarchyNode& node : nodes) {
                    if (node.shown && node.parent == place.parent && !isMoved(node.id)) above = node.id;
                    if (place.position == HierarchyPlace::Position::After && node.id == place.after) break;
                }
            }

            std::vector<std::size_t> order, block;
            for (std::size_t i = 0; i < nodes.size(); ++i) (isUnder(nodes[i].id, isMoved) ? block : order).push_back(i);

            // Below that sibling's own children, which a UI draws in this
            // order too, but always above the next sibling.
            std::size_t position = 0;
            const ID start = above != INVALID_ID ? above : place.parent;
            for (std::size_t i = 0; start != INVALID_ID && i < order.size(); ++i) {
                const ID id = nodes[order[i]].id;
                if (id == start || (above != INVALID_ID && isUnder(id, [&](const ID it) { return it == above; }))) position = i + 1;
            }

            bool pastAbove = above == INVALID_ID;
            for (std::size_t i = 0; i < order.size(); ++i) {
                const HierarchyNode& node = nodes[order[i]];
                if (pastAbove && node.shown && node.parent == place.parent) {
                    // With no sibling above, the first one is the limit both ways.
                    position = above == INVALID_ID && place.parent == INVALID_ID ? i : std::min(position, i);
                    break;
                }
                if (node.id == above) pastAbove = true;
            }

            order.insert(order.begin() + static_cast<std::ptrdiff_t>(position), block.begin(), block.end());
            return order;
        }

        template <typename T>
        bool ReorderObjects(std::vector<T>& objects, const std::vector<std::size_t>& order) {
            if (std::ranges::is_sorted(order)) return false;

            std::vector<T> reordered;
            reordered.reserve(objects.size());
            for (const std::size_t index : order) reordered.push_back(std::move(objects[index]));
            objects = std::move(reordered);
            return true;
        }

        // With equal Draw Orders a UI draws in its components' order, which
        // is the entities' once it has been saved and loaded. This has it so
        // right away.
        void SortUIByEntities(Level& level) {
            std::unordered_map<ID, std::size_t> rank;
            for (std::size_t i = 0; i < level.entities.size(); ++i) rank[level.entities[i].id] = i;

            const auto lower = [&rank](const auto& a, const auto& b) {
                if (a.drawLayer != b.drawLayer) return a.drawLayer < b.drawLayer;
                return rank[a.ownerID] < rank[b.ownerID];
            };
            level.ui_sprites.StableSortComponents(lower);
            level.ui_texts.StableSortComponents(lower);
        }

        void MoveEntities(Level& level, const HierarchyList list, const std::vector<ID>& entities, const HierarchyPlace& place) {
            const bool newParent = CanSetHierarchyParent(level, list, entities, place.parent);

            EntitiesSnapshot before = CaptureEntitiesSnapshot();
            for (const ID id : entities)
                if (const Entity* entity = level.GetEntity(id); entity != nullptr && entity->parentID != place.parent) level.SetEntityParent(id, place.parent);

            bool reordered = false;
            if (place.position != HierarchyPlace::Position::Keep) {
                std::vector<HierarchyNode> nodes;
                nodes.reserve(level.entities.size());
                for (const Entity& entity : level.entities)
                    nodes.push_back({entity.id, entity.parentID, level.ui_transforms.Has(entity.id) == (list == HierarchyList::UIEntities)});

                reordered = ReorderObjects(level.entities, OrderAfterMove(nodes, entities, place));
                if (reordered && list == HierarchyList::UIEntities) SortUIByEntities(level);
            }
            if (!newParent && !reordered) return;

            RefreshSelectedEntity(level);
            PushEntitiesUndo(std::move(before),
                             !newParent ? "editor.history.reorder" : place.parent != INVALID_ID ? "editor.history.set_parent" : "editor.history.unparent",
                             static_cast<int>(entities.size()));
            MarkUnsavedChanges();
        }

        void MoveGeometry(Level& level, const HierarchyList list, const std::vector<ID>& objects, const HierarchyPlace& place) {
            const bool newParent = CanSetHierarchyParent(level, list, objects, place.parent);

            GeometrySnapshot before = CaptureGeometryUndoSnapshot();
            bool reordered = false;

            const auto reorder = [&](auto& all, const auto& parentOf) {
                if (place.position == HierarchyPlace::Position::Keep) return;

                std::vector<HierarchyNode> nodes;
                nodes.reserve(all.size());
                for (const auto& object : all) nodes.push_back({object.id, parentOf(object), true});
                reordered = ReorderObjects(all, OrderAfterMove(nodes, objects, place));
            };
            const auto noParent = [](const auto&) { return INVALID_ID; };

            if (list == HierarchyList::Sectors) {
                for (const ID id : objects) level.SetSectorParent(id, place.parent);

                const std::vector<ID> oldOrder = SectorIDsInOrder(level);
                reorder(level.sectors, [](const Sector& sector) { return sector.parentID; });
                if (reordered) {
                    MapQueries::RebuildSectorRuntimeLinks(level);
                    RemapSectorIndices(level, oldOrder);
                }
            }
            else if (list == HierarchyList::Walls) {
                reorder(level.walls, noParent);
                if (reordered) MapQueries::RebuildSectorRuntimeLinks(level);
            }
            else {
                reorder(level.linedefs, noParent);
                if (reordered) MapQueries::RebuildLinedefIDLookup(level);
            }
            if (!newParent && !reordered) return;

            PushGeometryUndoSnapshot(std::move(before),
                                     !newParent ? "editor.history.reorder" : place.parent != INVALID_ID ? "editor.history.set_parent" : "editor.history.unparent",
                                     static_cast<int>(objects.size()));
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
    // Moving rows by dragging
    // ---------------------------------------------------------------------

    const char* HierarchyDragPayload(const HierarchyList list) {
        switch (list) {
            case HierarchyList::Sectors: return SECTOR_ROW_PAYLOAD;
            case HierarchyList::Walls: return WALL_ROW_PAYLOAD;
            case HierarchyList::Linedefs: return LINEDEF_ROW_PAYLOAD;
            default: return list == HierarchyList::UIEntities && uiEditedLayout != 0 ? LAYOUT_ENTITY_PAYLOAD : ENTITY_REF_PAYLOAD;
        }
    }

    std::optional<ID> HierarchyDropTarget(const HierarchyList list, const std::function<bool(ID)>& accepts) {
        const std::optional<ID> dragged = DraggedRow(list);
        if (!dragged.has_value() || !accepts(*dragged) || !ImGui::BeginDragDropTarget()) return std::nullopt;

        const bool dropped = ImGui::AcceptDragDropPayload(HierarchyDragPayload(list)) != nullptr;
        ImGui::EndDragDropTarget();

        return dropped ? dragged : std::nullopt;
    }

    std::optional<HierarchyDrop> HierarchyRowDropTarget(const HierarchyList list, const std::vector<HierarchyRow>& rows, const std::size_t row, const float left,
                                                        const bool canReorder, const std::function<bool(ID dragged, ID parent)>& accepts) {
        const std::optional<ID> dragged = DraggedRow(list);
        if (!dragged.has_value()) return std::nullopt;

        // The whole width: how far left the cursor is means something.
        const ImRect rect({left, ImGui::GetItemRectMin().y}, ImGui::GetItemRectMax());
        const ImVec2 mouse = ImGui::GetMousePos();
        if (!rect.Contains(mouse)) return std::nullopt;

        const bool nests = list != HierarchyList::Walls && list != HierarchyList::Linedefs;
        const float edge = rect.GetHeight() * (nests ? 0.3f : 0.5f);

        std::size_t gap = 0;
        bool between = false;
        if (canReorder) {
            if (mouse.y < rect.Min.y + edge) { gap = row; between = true; }
            else if (mouse.y >= rect.Max.y - edge) { gap = row + 1; between = true; }
        }
        if (!between && !nests) return std::nullopt;

        HierarchyPlace place{rows[row].id, HierarchyPlace::Position::Last};
        int depth = 0;
        if (between) place = PlaceBetweenRows(rows, gap, static_cast<int>((mouse.x - left) / HierarchyIndentStep()), depth);

        if (!accepts(*dragged, place.parent) || !ImGui::BeginDragDropTargetCustom(rect, ImGui::GetID("##RowDrop"))) return std::nullopt;

        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
            HierarchyDragPayload(list), between ? ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect : ImGuiDragDropFlags_None);
        // Read now: ending the target clears a delivered payload.
        const bool over = payload != nullptr;
        const bool dropped = over && payload->IsDelivery();
        ImGui::EndDragDropTarget();

        if (over && between) {
            // In front: the next row would draw over half of it.
            const float y = gap == row ? rect.Min.y : rect.Max.y;
            const float x = left + static_cast<float>(depth) * HierarchyIndentStep();
            const ImRect& clip = ImGui::GetCurrentWindow()->InnerClipRect;
            const ImU32 color = ImGui::GetColorU32(ImGuiCol_DragDropTarget);

            ImDrawList* drawList = ImGui::GetForegroundDrawList(ImGui::GetWindowViewport());
            drawList->PushClipRect(clip.Min, clip.Max);
            drawList->AddLine({x, y}, {rect.Max.x, y}, color, 2.0f);
            drawList->AddCircleFilled({x, y}, 3.5f, color);
            drawList->PopClipRect();
        }

        return dropped ? std::optional(HierarchyDrop{*dragged, place}) : std::nullopt;
    }

    void ScrollHierarchyWhileDragging() {
        bool dragging = false;
        for (const HierarchyList list : {HierarchyList::Sectors, HierarchyList::Walls, HierarchyList::Linedefs, HierarchyList::Entities, HierarchyList::UIEntities})
            dragging |= DraggedRow(list).has_value();
        if (!dragging) return;

        const ImRect& inside = ImGui::GetCurrentWindow()->InnerRect;
        const ImVec2 mouse = ImGui::GetMousePos();
        if (mouse.x < inside.Min.x || mouse.x > inside.Max.x) return;

        // Faster the closer to the edge, and past it.
        const float zone = ImGui::GetFontSize() * 2.0f;
        const float into = mouse.y < inside.Min.y + zone ? mouse.y - (inside.Min.y + zone) : mouse.y > inside.Max.y - zone ? mouse.y - (inside.Max.y - zone) : 0.0f;
        if (into != 0.0f && std::abs(into) < zone * 2.0f) ImGui::SetScrollY(ImGui::GetScrollY() + into * 15.0f * ImGui::GetIO().DeltaTime);
    }

    std::vector<ID> DraggedHierarchyObjects(const Level& level, const HierarchyList list, const ID dragged) {
        const std::vector<ID>& selection = list == HierarchyList::UIEntities ? selectedUIEntities
                                         : list == HierarchyList::Entities   ? selectedEntities
                                         : list == HierarchyList::Sectors    ? selectedSectors
                                         : list == HierarchyList::Walls      ? selectedWalls
                                                                             : selectedLinedefs;
        if (std::ranges::find(selection, dragged) == selection.end()) return {dragged};
        if (IsEntityList(list)) return level.TopmostEntities(selection);
        if (list != HierarchyList::Sectors) return selection;

        std::vector<ID> topmost;
        for (const ID id : selection)
            if (std::ranges::none_of(selection, [&](const ID other) { return other != id && level.IsSectorAncestor(other, id); })) topmost.push_back(id);
        return topmost;
    }

    bool CanHaveHierarchyParent(const Level& level, const HierarchyList list, const std::vector<ID>& objects, const ID parent) {
        return std::ranges::all_of(objects, [&](const ID id) {
            if (IsEntityList(list)) {
                const Entity* entity = level.GetEntity(id);
                return entity != nullptr && (entity->parentID == parent || level.CanParentEntity(id, parent));
            }
            if (list == HierarchyList::Sectors) return level.GetSector(id) != nullptr && (parent == INVALID_ID || !level.IsSectorAncestor(id, parent));
            return parent == INVALID_ID;
        });
    }

    bool CanSetHierarchyParent(const Level& level, const HierarchyList list, const std::vector<ID>& objects, const ID parent) {
        if (!CanHaveHierarchyParent(level, list, objects, parent)) return false;

        return std::ranges::any_of(objects, [&](const ID id) {
            if (IsEntityList(list)) return level.GetEntity(id)->parentID != parent;
            return list == HierarchyList::Sectors && level.GetSector(id)->parentID != parent;
        });
    }

    void MoveHierarchyObjects(Level& level, const HierarchyList list, const std::vector<ID>& objects, const HierarchyPlace& place) {
        if (objects.empty() || !CanHaveHierarchyParent(level, list, objects, place.parent)) return;

        if (IsEntityList(list)) MoveEntities(level, list, objects, place);
        else MoveGeometry(level, list, objects, place);

        if (place.parent != INVALID_ID) SetHierarchyRowFolded(list, place.parent, false);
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
        item("editor.hierarchy.unparent", {}, HierarchyAction::Unparent, CanSetHierarchyParent(level, list, level.TopmostEntities(targets), INVALID_ID));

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
