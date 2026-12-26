#ifndef TILKY_ENGINE_HIERARCHYROWS_HPP
#define TILKY_ENGINE_HIERARCHYROWS_HPP

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "imgui.h"
#include "Headers/Objects/Level.hpp"

// The Hierarchy panel's rows with children indented under their parent,
// shared by its sector and entity lists and its UI list.
namespace MapEditorInternal {
    // A row of the Hierarchy's sector, entity or UI list: which object, and how
    // many parents it has above it.
    struct HierarchyRow {
        size_t index = 0;
        int depth = 0;
    };

    // Every object `shown` takes, in list order, with children right under
    // their parent. `flat` keeps the plain list order: search results can
    // leave a parent out.
    template <typename T, typename Shown>
    std::vector<HierarchyRow> BuildHierarchyRows(const std::vector<T> &objects, const bool flat, const Shown &shown) {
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

            pending.push_back({i, 0});

            while (!pending.empty()) {
                const HierarchyRow row = pending.back();
                pending.pop_back();
                rows.push_back(row);

                const auto found = children.find(objects[row.index].id);
                if (found == children.end()) continue;

                // Backwards: the last one pushed is the next one drawn.
                for (size_t child = found->second.size(); child-- > 0;) pending.push_back({found->second[child], row.depth + 1});
            }
        }

        return rows;
    }

    inline void IndentHierarchyRow(const int depth) {
        if (depth > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + static_cast<float>(depth) * ImGui::GetFontSize() * 1.2f);
    }
}

#endif //TILKY_ENGINE_HIERARCHYROWS_HPP
