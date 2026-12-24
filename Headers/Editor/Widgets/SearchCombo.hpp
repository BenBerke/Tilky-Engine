//
// Searchable dropdowns for every ImGui combo in the editor, runtime editor
// and launcher.
//

#ifndef TILKY_ENGINE_SEARCHCOMBO_HPP
#define TILKY_ENGINE_SEARCHCOMBO_HPP

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include "Headers/Engine/Local/Local.hpp"

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <string>

// Use like BeginCombo / Selectable / EndCombo:
//
//     if (SearchCombo::Begin("##Mode", preview)) {
//         for (...) if (SearchCombo::Item(name, selected)) ...;
//         SearchCombo::End();
//     }
//
// A combo with more than SEARCH_THRESHOLD items gets a search box at the
// top. It has keyboard focus when the dropdown opens; typing hides the items
// whose label doesn't contain the text (plain substring, case ignored, the
// part after "##" not counted). Up/Down move the highlight, Enter picks the
// highlighted item (the first match after typing), Escape closes.
//
// Item counts what was listed, so a combo learns its size the first frame
// it opens (that frame is hidden by ImGui while it measures the popup).
//
// Rules for call sites:
// - Only Item() rows are searched. Use SearchCombo::Separator/SeparatorText
//   for decoration: they hide while a filter is typed.
// - IsItemHovered after a hidden Item is false, so per-item tooltips stay
//   on the right item.
// - Item() already scrolls to / focuses the selected item; don't call
//   SetItemDefaultFocus.
namespace SearchCombo {
    inline constexpr int SEARCH_THRESHOLD = 8;

    enum Flags : int {
        Flags_None = 0,
        // Show the search box whatever the item count.
        Flags_AlwaysSearch = 1 << 0,
        // Typing doesn't highlight the first match, so Enter with no
        // highlighted item submits the typed text (see SubmittedText).
        Flags_TypedText = 1 << 1,
    };

    namespace Detail {
        struct State {
            ImGuiID comboId = 0;
            int flags = 0;
            bool searching = false;
            bool appearing = false;
            bool focusPending = false;
            bool enter = false;
            bool submittedText = false;
            bool scrollToHighlight = false;
            int frames = 0;

            std::string text;
            std::string needle; // lower case

            int highlight = 0;
            int itemCount = 0;
            int matchCount = 0;   // rows shown, FixedItem included
            int searchedMatches = 0; // Item rows shown
            int lastMatchCount = 0;
            float widest = 0.0f;

            ImGuiStorage counts; // combo id -> item count when last open
        };

        inline State &S() {
            static State state;
            return state;
        }

        inline char Lower(const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

        inline const char *LabelEnd(const char *text) {
            const char *hash = std::strstr(text, "##");
            return hash != nullptr ? hash : text + std::strlen(text);
        }

        inline bool Contains(const char *text, const char *end, const std::string &needle) {
            const std::size_t length = static_cast<std::size_t>(end - text);
            if (needle.size() > length) return false;
            for (std::size_t start = 0; start + needle.size() <= length; ++start) {
                std::size_t i = 0;
                while (i < needle.size() && Lower(text[start + i]) == needle[i]) ++i;
                if (i == needle.size()) return true;
            }
            return false;
        }

        inline int LowestHighlight() { return (S().flags & Flags_TypedText) ? -1 : 0; }

        inline void ClampHighlight(State &s, const int count) {
            s.highlight = std::clamp(s.highlight, LowestHighlight(), std::max(LowestHighlight(), count - 1));
        }

        inline int HistoryCallback(ImGuiInputTextCallbackData *data) {
            State &s = S();
            if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory) return 0;

            if (data->EventKey == ImGuiKey_UpArrow) --s.highlight;
            else if (data->EventKey == ImGuiKey_DownArrow) ++s.highlight;
            ClampHighlight(s, s.lastMatchCount);
            s.scrollToHighlight = true;
            return 0;
        }

        inline float MaxListHeight(const ImGuiComboFlags comboFlags) {
            int rows = 8;
            if (comboFlags & ImGuiComboFlags_HeightSmall) rows = 4;
            else if (comboFlags & ImGuiComboFlags_HeightLarge) rows = 20;
            else if (comboFlags & ImGuiComboFlags_HeightLargest) rows = 64;
            return static_cast<float>(rows) * ImGui::GetTextLineHeightWithSpacing();
        }
    }

    // BeginCombo with search. `hint` replaces the search box's "Search...".
    inline bool Begin(const char *label, const char *preview, const ImGuiComboFlags comboFlags = 0,
                      const int flags = Flags_None, const char *hint = nullptr) {
        Detail::State &s = Detail::S();
        const ImGuiID id = ImGui::GetID(label);
        const bool wantSearch = (flags & Flags_AlwaysSearch) || s.counts.GetInt(id, 0) > SEARCH_THRESHOLD;

        // The list scrolls inside its own child, so the popup itself may grow.
        if (wantSearch) ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, FLT_MAX));

        if (!ImGui::BeginCombo(label, preview, comboFlags)) {
            if (s.comboId == id) s.comboId = 0;
            return false;
        }

        s.appearing = ImGui::IsWindowAppearing() || s.comboId != id;
        if (s.appearing) {
            s.comboId = id;
            s.text.clear();
            s.needle.clear();
            s.highlight = (flags & Flags_TypedText) ? -1 : 0;
            s.frames = 0;
            s.focusPending = true;
            s.scrollToHighlight = false;
            s.lastMatchCount = 0;
            s.widest = 0.0f;
        } else {
            ++s.frames;
        }

        s.flags = flags;
        s.searching = wantSearch;
        s.itemCount = 0;
        s.matchCount = 0;
        s.searchedMatches = 0;
        s.enter = false;
        s.submittedText = false;
        if (!wantSearch) return true;

        const ImGuiID inputId = ImGui::GetID("##SearchComboInput");
        const bool typing = ImGui::GetActiveID() == inputId;
        if (typing && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        if (typing && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
            if (s.highlight >= 0 && s.lastMatchCount > 0) s.enter = true;
            else if (flags & Flags_TypedText) {
                s.submittedText = true;
                ImGui::CloseCurrentPopup();
            }
        }

        if (s.focusPending) {
            ImGui::SetKeyboardFocusHere();
            s.focusPending = false;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##SearchComboInput",
                                     hint != nullptr ? hint : Localisation::Get("editor.combo_search.hint").c_str(),
                                     &s.text, ImGuiInputTextFlags_CallbackHistory, Detail::HistoryCallback)) {
            s.needle = s.text;
            for (char &c: s.needle) c = Detail::Lower(c);
            s.highlight = s.needle.empty() || (flags & Flags_TypedText) ? Detail::LowestHighlight() : 0;
            s.scrollToHighlight = true;
        }

        // Wide enough for every item, filtered or not, so typing doesn't
        // make the popup jump.
        const ImGuiStyle &style = ImGui::GetStyle();
        const float width = std::max(ImGui::GetContentRegionAvail().x,
                                     s.widest + style.FramePadding.x * 2.0f + style.ScrollbarSize);
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, Detail::MaxListHeight(comboFlags)));
        ImGui::BeginChild("##SearchComboItems", ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY);
        return true;
    }

    // True while a filter is typed into the open combo.
    inline bool Filtering() {
        const Detail::State &s = Detail::S();
        return s.searching && !s.needle.empty();
    }

    // True the first frame the open combo is shown (like IsWindowAppearing
    // for the popup).
    inline bool Appearing() { return Detail::S().appearing; }

    // The search box text.
    inline const std::string &Text() { return Detail::S().text; }

    // Flags_TypedText: Enter was pressed with no item highlighted this frame.
    inline bool SubmittedText() { return Detail::S().submittedText; }

    namespace Detail {
        inline bool ItemImpl(const char *text, const bool selected, ImGuiSelectableFlags flags, const ImVec2 &size,
                             const bool fixed) {
            State &s = S();
            const char *end = LabelEnd(text);

            ++s.itemCount;
            if (s.searching) s.widest = std::max(s.widest, ImGui::CalcTextSize(text, end).x);

            if (!fixed && s.searching && !s.needle.empty() && !Contains(text, end, s.needle)) {
                ImGuiContext &g = *GImGui;
                g.LastItemData.ID = 0;
                g.LastItemData.StatusFlags = ImGuiItemStatusFlags_None;
                return false;
            }

            if (!fixed) ++s.searchedMatches;
            const int index = s.matchCount++;
            if (!s.searching) {
                const bool pressed = ImGui::Selectable(text, selected, flags, size);
                if (selected) ImGui::SetItemDefaultFocus();
                return pressed;
            }

            // Opened with nothing typed: start on the current pick.
            if (selected && s.frames <= 1 && s.needle.empty()) {
                s.highlight = index;
                s.scrollToHighlight = true;
            }

            const bool highlighted = index == s.highlight;
            bool pressed = ImGui::Selectable(text, selected, highlighted ? flags | ImGuiSelectableFlags_Highlight : flags, size);

            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                (ImGui::GetIO().MouseDelta.x != 0.0f || ImGui::GetIO().MouseDelta.y != 0.0f))
                s.highlight = index;

            if (highlighted && s.scrollToHighlight) {
                ImGui::ScrollToItem(s.frames <= 1 ? ImGuiScrollFlags_AlwaysCenterY : ImGuiScrollFlags_KeepVisibleEdgeY);
                s.scrollToHighlight = false;
            }
            if (highlighted && s.enter) {
                s.enter = false;
                pressed = true;
            }

            // Items sit in a child window, so Selectable can't close the popup.
            if (pressed && !(flags & ImGuiSelectableFlags_NoAutoClosePopups)) ImGui::CloseCurrentPopup();
            return pressed;
        }
    }

    // Selectable with search. Hidden rows return false and leave no item.
    inline bool Item(const char *text, const bool selected = false, const ImGuiSelectableFlags flags = 0,
                     const ImVec2 &size = ImVec2(0.0f, 0.0f)) {
        return Detail::ItemImpl(text, selected, flags, size, false);
    }

    // A row that stays while filtering, like "New tag...": it isn't one of
    // the choices, so the search never hides it.
    inline bool FixedItem(const char *text, const bool selected = false, const ImGuiSelectableFlags flags = 0,
                          const ImVec2 &size = ImVec2(0.0f, 0.0f)) {
        return Detail::ItemImpl(text, selected, flags, size, true);
    }

    inline bool Item(const std::string &text, const bool selected = false, const ImGuiSelectableFlags flags = 0,
                     const ImVec2 &size = ImVec2(0.0f, 0.0f)) {
        return Item(text.c_str(), selected, flags, size);
    }

    inline void Separator() {
        if (!Filtering()) ImGui::Separator();
    }

    inline void SeparatorText(const char *text) {
        if (!Filtering()) ImGui::SeparatorText(text);
    }

    inline void End() {
        Detail::State &s = Detail::S();
        if (s.searching) {
            if (s.searchedMatches == 0 && !s.needle.empty())
                ImGui::TextDisabled("%s", Localisation::Get("editor.combo_search.no_matches").c_str());
            ImGui::EndChild();
        }

        s.counts.SetInt(s.comboId, s.itemCount);
        s.lastMatchCount = s.matchCount;
        Detail::ClampHighlight(s, s.matchCount);
        ImGui::EndCombo();
    }

    // Search box for a plain list (Project Settings tags, event variables):
    // shown, like a combo's, only when the list has more than
    // SEARCH_THRESHOLD entries. Returns the lower-case needle to pass to
    // ListMatches, empty when nothing is filtered.
    inline std::string ListSearchBox(const char *id, std::string &text, const std::size_t count) {
        if (count <= static_cast<std::size_t>(SEARCH_THRESHOLD)) return {};

        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint(id, Localisation::Get("editor.combo_search.hint").c_str(), &text);

        std::string needle = text;
        for (char &c: needle) c = Detail::Lower(c);
        return needle;
    }

    inline bool ListMatches(const std::string &name, const std::string &needle) {
        return needle.empty() || Detail::Contains(name.c_str(), name.c_str() + name.size(), needle);
    }

    // ImGui::Combo with search.
    inline bool Combo(const char *label, int *current, const char *const items[], const int count,
                      const ImGuiComboFlags comboFlags = 0) {
        const char *preview = *current >= 0 && *current < count ? items[*current] : "";
        if (!Begin(label, preview, comboFlags)) return false;

        bool changed = false;
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            if (Item(items[i], i == *current) && i != *current) {
                *current = i;
                changed = true;
            }
            ImGui::PopID();
        }
        End();
        return changed;
    }
}

#endif //TILKY_ENGINE_SEARCHCOMBO_HPP
