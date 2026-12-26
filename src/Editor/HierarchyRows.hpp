#ifndef TILKY_ENGINE_HIERARCHYROWS_HPP
#define TILKY_ENGINE_HIERARCHYROWS_HPP

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "imgui.h"
#include "Headers/Objects/Level.hpp"

// The Hierarchy panel's rows with children indented under their parent, and
// what every list does with a row: folding, renaming, dragging to another place.
// Shared by its level lists (MapEditorUI.cpp) and its UI list (UIEditorUI.cpp).
namespace MapEditorInternal {
    enum class HierarchyList { Sectors, Walls, Linedefs, Entities, UIEntities };

    // A row of the Hierarchy's sector, entity or UI list: which object, and how
    // many parents it has above it.
    struct HierarchyRow {
        size_t index = 0;
        ID id = INVALID_ID;
        int depth = 0;
        bool hasChildren = false;
    };

    // Where a dragged row goes: under which parent (INVALID_ID: none), and
    // where among that parent's children.
    struct HierarchyPlace {
        enum class Position {
            Keep,  // wherever its place in the list puts it
            After, // right below the sibling `after` (INVALID_ID: first)
            Last
        };

        ID parent = INVALID_ID;
        Position position = Position::Keep;
        ID after = INVALID_ID;
    };

    struct HierarchyDrop {
        ID dragged = INVALID_ID;
        HierarchyPlace place;
    };

    // ---- Folding ----------------------------------------------------------
    // Which rows are folded, for this session only. The UI list's are kept
    // per UI (the level's or a layout's), whose entity IDs are its own.
    [[nodiscard]] bool IsHierarchyRowFolded(HierarchyList list, ID id);
    void SetHierarchyRowFolded(HierarchyList list, ID id, bool folded);
    // The arrow before a row's icon. `reserve`: some row of the list has one,
    // so a row without children leaves its space free.
    void DrawHierarchyFoldArrow(HierarchyList list, ID id, bool hasChildren, bool reserve);
    // Another level replaces the open one: its IDs start over.
    void ForgetHierarchyState();

    // ---- Showing what gets selected elsewhere -----------------------------
    // Call once per list before its rows, with its primary selection. True
    // when that changed: its parents should unfold and its row comes into view.
    bool HierarchySelectionChanged(HierarchyList list, ID primary);
    // After a row is drawn: scrolls to it if it's the one waited for and it
    // isn't in view already.
    void ScrollToRevealedHierarchyRow(HierarchyList list, ID id);

    // ---- Renaming ---------------------------------------------------------
    void BeginHierarchyRename(HierarchyList list, ID id, const std::string& name);
    // Draws the name field in place of the row's label while it is being
    // renamed, and applies the name when done (one undo step). False when it
    // isn't: draw the row as usual. Enter or clicking away keeps the name,
    // Escape doesn't.
    bool DrawHierarchyRename(Level& level, HierarchyList list, ID id);
    // The rename key, for what the Inspector shows. Inside the Hierarchy
    // window, which it brings to the front. True when a rename started.
    bool HandleHierarchyRenameKey(Level& level);
    // Before a list's title: opens the list when a rename waits in it.
    void OpenRenamedHierarchyList(HierarchyList list);
    // The Rename entry of a row's right-click menu.
    void HierarchyRenameMenuItem(HierarchyList list, ID id, const std::string& name);

    // ---- Moving rows by dragging ------------------------------------------
    // What a row of the list is dragged as. A layout's entities have their
    // own type: the Asset Browser looks dropped ones up in the open level.
    [[nodiscard]] const char* HierarchyDragPayload(HierarchyList list);
    // After the list's title is drawn: the ID dropped on it, if `accepts`
    // takes it. Others don't highlight it.
    std::optional<ID> HierarchyDropTarget(HierarchyList list, const std::function<bool(ID)>& accepts);
    // After rows[row] is drawn: what was dropped on it. Near its top or bottom
    // edge that's between two rows, elsewhere on it: its last child. `left`:
    // the screen x of a row without parents. `accepts`: whether the dragged
    // row may have that parent.
    std::optional<HierarchyDrop> HierarchyRowDropTarget(HierarchyList list, const std::vector<HierarchyRow>& rows, std::size_t row, float left,
                                                        bool canReorder, const std::function<bool(ID dragged, ID parent)>& accepts);
    // Once per frame in the Hierarchy window: scrolls while a row is dragged
    // to its top or bottom edge.
    void ScrollHierarchyWhileDragging();

    // The dragged row's object, or the whole selection when it's part of it,
    // without what has a parent among them.
    [[nodiscard]] std::vector<ID> DraggedHierarchyObjects(const Level& level, HierarchyList list, ID dragged);
    // Whether they can all have this parent (INVALID_ID: none), or have it.
    [[nodiscard]] bool CanHaveHierarchyParent(const Level& level, HierarchyList list, const std::vector<ID>& objects, ID parent);
    // The same, and it's a new one for some of them.
    [[nodiscard]] bool CanSetHierarchyParent(const Level& level, HierarchyList list, const std::vector<ID>& objects, ID parent);
    // Entities stay where they are in the world or on the screen. One undo
    // step, none when nothing changes.
    void MoveHierarchyObjects(Level& level, HierarchyList list, const std::vector<ID>& objects, const HierarchyPlace& place);

    // ---- An entity row's right-click menu ----------------------------------
    enum class HierarchyAction { None, ToggleEnabled, Copy, Cut, Paste, Duplicate, Group, Ungroup, Unparent, Delete };

    // Fills the open popup and returns what was picked. `targets`: what it
    // acts on. Rename and Copy ID, which need nothing from the caller, are
    // done here.
    HierarchyAction DrawHierarchyEntityMenu(Level& level, HierarchyList list, const Entity& entity, const std::vector<ID>& targets,
                                            const std::function<void()>& extraItems = {});
    // Every target gets the opposite of `clicked`'s Enabled. One undo step.
    void ToggleEntitiesEnabled(Level& level, const std::vector<ID>& targets, ID clicked);

    // Every parent above `id` unfolds, so its row shows.
    template <typename T>
    void UnfoldHierarchyParents(const HierarchyList list, const std::vector<T> &objects, ID id) {
        for (size_t steps = 0; id != INVALID_ID && steps <= objects.size(); ++steps) {
            const auto found = std::ranges::find(objects, id, &T::id);
            if (found == objects.end()) return;

            id = found->parentID;
            if (id != INVALID_ID) SetHierarchyRowFolded(list, id, false);
        }
    }

    // The rows from one object's to another's, both included, as a
    // Shift-click takes them. Empty when either has no row.
    template <typename T>
    std::vector<ID> HierarchyRange(const std::vector<HierarchyRow> &rows, const std::vector<T> &objects, const ID from, const ID to) {
        const auto rowOf = [&](const ID id) {
            return std::ranges::find_if(rows, [&](const HierarchyRow &row) { return objects[row.index].id == id; });
        };

        auto first = rowOf(from);
        auto last = rowOf(to);
        if (first == rows.end() || last == rows.end()) return {};
        if (last < first) std::swap(first, last);

        std::vector<ID> range;
        for (auto row = first; row <= last; ++row) range.push_back(objects[row->index].id);
        return range;
    }

    // Every object `shown` takes, in list order, with children right under
    // their parent, except under a folded row. `flat` keeps the plain list
    // order: search results can leave a parent out.
    template <typename T, typename Shown>
    std::vector<HierarchyRow> BuildHierarchyRows(const HierarchyList list, const std::vector<T> &objects, const bool flat, const Shown &shown) {
        std::vector<HierarchyRow> rows;
        rows.reserve(objects.size());

        std::unordered_map<ID, std::vector<size_t>> children;

        if (!flat && std::ranges::any_of(objects, [](const T &object) { return object.parentID != INVALID_ID; })) {
            std::unordered_set<ID> shownIDs;
            for (const T &object: objects) if (shown(object)) shownIDs.insert(object.id);

            for (size_t i = 0; i < objects.size(); ++i)
                if (shown(objects[i]) && shownIDs.contains(objects[i].parentID)) children[objects[i].parentID].push_back(i);
        }

        std::vector<char> isChild(objects.size(), 0);
        for (const auto &[parentID, indices]: children) for (const size_t index: indices) isChild[index] = 1;

        std::vector<HierarchyRow> pending;

        for (size_t i = 0; i < objects.size(); ++i) {
            if (isChild[i] || !shown(objects[i])) continue;

            pending.push_back({i, objects[i].id, 0, false});

            while (!pending.empty()) {
                HierarchyRow row = pending.back();
                pending.pop_back();

                const auto found = children.find(objects[row.index].id);
                row.hasChildren = found != children.end();
                rows.push_back(row);
                if (!row.hasChildren || IsHierarchyRowFolded(list, objects[row.index].id)) continue;

                // Backwards: the last one pushed is the next one drawn.
                for (size_t child = found->second.size(); child-- > 0;) pending.push_back({found->second[child], objects[found->second[child]].id, row.depth + 1, false});
            }
        }

        return rows;
    }

    // The rows of a list whose objects have no parents.
    template <typename T>
    std::vector<HierarchyRow> FlatHierarchyRows(const std::vector<T> &objects) {
        std::vector<HierarchyRow> rows;
        rows.reserve(objects.size());
        for (size_t i = 0; i < objects.size(); ++i) rows.push_back({i, objects[i].id, 0, false});
        return rows;
    }

    [[nodiscard]] inline float HierarchyIndentStep() { return ImGui::GetFontSize() * 1.2f; }

    inline void IndentHierarchyRow(const int depth) {
        if (depth > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + static_cast<float>(depth) * HierarchyIndentStep());
    }
}

#endif //TILKY_ENGINE_HIERARCHYROWS_HPP
