//
// Created by berke on 12/26/2026.

#include "Headers/Engine/Profiler/Profiler.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include <SDL3/SDL_timer.h>

#ifndef TILKY_STANDALONE
#include <imgui.h>

#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#endif

namespace {
    // The shown times are averages over this long, so they can be read.
    constexpr std::uint64_t REFRESH_TIME = SDL_NS_PER_SECOND / 2;

    bool recording = false; // inside a measured frame
    Profiler::Zone* currentZone = nullptr;

    std::uint64_t frameStart = 0;
    std::uint64_t frameSum = 0; // as ZoneSummary's sum and time, for whole frames
    std::uint64_t frameTime = 0;
    std::uint64_t framesSummed = 0;

    // The zone's place in zones, added when it's new. -1: no room left.
    int FindOrAddZone(const std::string_view name) {
        using namespace Profiler;

        const std::string_view shortName = name.substr(0, ZoneSummary{}.name.size() - 1);

        for (int i = 0; i < zoneCount; ++i)
            if (shortName == zones[i].name.data()) return i;

        if (zoneCount >= MAX_ZONES) return -1;

        zones[zoneCount] = {};
        std::copy(shortName.begin(), shortName.end(), zones[zoneCount].name.begin());
        return zoneCount++;
    }
}

namespace Profiler {
    std::array<ZoneSummary, MAX_ZONES> zones{};
    std::uint16_t zoneCount = 0;
    bool visible = false;

    Zone::Zone(const std::string_view name) {
        if (!recording) return;

        index = FindOrAddZone(name);
        if (index < 0) return;

        outer = currentZone;
        currentZone = this;
        start = SDL_GetTicksNS();
    }

    Zone::~Zone() {
        if (index < 0) return;

        const std::uint64_t elapsed = SDL_GetTicksNS() - start;
        zones[index].sum += elapsed - std::min(innerTime, elapsed);

        if (outer != nullptr) outer->innerTime += elapsed;
        currentZone = outer;
    }

    void Reset() {
        zoneCount = 0;
        frameSum = 0;
        frameTime = 0;
        framesSummed = 0;
    }

    void BeginFrame() {
        recording = visible;
        frameStart = SDL_GetTicksNS();
    }

    void EndFrame() {
        if (!recording) return;
        recording = false;

        frameSum += SDL_GetTicksNS() - frameStart;
        ++framesSummed;
        if (frameSum < REFRESH_TIME) return;

        for (int i = 0; i < zoneCount; ++i) {
            zones[i].time = zones[i].sum / framesSummed;
            zones[i].sum = 0;
        }

        frameTime = frameSum / framesSummed;
        frameSum = 0;
        framesSummed = 0;
    }

#ifndef TILKY_STANDALONE
    namespace {
        struct Section {
            const char* id; // "profiler.section.<id>" in en.json
            std::vector<std::string_view> zones; // in the order shown
        };

        // A zone listed nowhere here is shown in the last one.
        const std::vector<Section> SECTIONS = {
            {"gameplay", {"scripts", "events", "player", "monsters", "pathfinders", "particles", "animations", "map_movement", "entities", "ui_buttons"}},
            {"physics", {"physics", "collision"}},
            {"rendering", {"visibility", "sky", "flats", "walls", "models", "sprites", "shader_mask", "gateways", "post_shaders", "automap", "ui", "messages", "render_setup"}},
            {"system", {"waiting", "audio", "profiler"}},
        };

        struct Row {
            std::string label;
            const std::string* tooltip = nullptr;
            std::uint64_t time = 0;
        };

        float ShareOfFrame(const std::uint64_t time) {
            return static_cast<float>(static_cast<double>(time) / static_cast<double>(frameTime));
        }

        Row MakeRow(const ZoneSummary& zone) {
            const std::string id = zone.name.data();

            // A zone without a text yet shows its id.
            const std::string* label = Localisation::Find("profiler.zone." + id);
            return {label != nullptr ? *label : id, Localisation::Find("profiler.tooltip.zone." + id), zone.time};
        }

        std::vector<Row> SectionRows(const Section& section) {
            std::vector<Row> rows;

            for (const std::string_view id : section.zones)
                for (int i = 0; i < zoneCount; ++i)
                    if (id == zones[i].name.data()) rows.push_back(MakeRow(zones[i]));

            if (&section != &SECTIONS.back()) return rows;

            std::uint64_t measured = 0;

            for (int i = 0; i < zoneCount; ++i) {
                measured += zones[i].time;

                const bool listed = std::ranges::any_of(SECTIONS, [&](const Section& other) {
                    return std::ranges::find(other.zones, std::string_view(zones[i].name.data())) != other.zones.end();
                });
                if (!listed) rows.push_back(MakeRow(zones[i]));
            }

            rows.push_back({Localisation::Get("profiler.other"), Localisation::Find("profiler.tooltip.other"), frameTime - std::min(measured, frameTime)});
            return rows;
        }

        void DrawRow(const Row& row) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            // Hovering anywhere on the row lights it up and explains it.
            ImGui::Selectable(row.label.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
            if (row.tooltip != nullptr) ImGuiDrawFunctions::Tooltip(row.tooltip->c_str());

            ImGui::TableNextColumn();
            ImGui::Text("%.2f ms", static_cast<double>(row.time) / SDL_NS_PER_MS);

            ImGui::TableNextColumn();
            const float share = ShareOfFrame(row.time);
            char percent[16];
            std::snprintf(percent, sizeof(percent), "%.0f%%", share * 100.0f);
            ImGui::ProgressBar(share, ImVec2(-1.0f, ImGui::GetTextLineHeight()), percent);
        }

        void DrawZones(const bool canHover) {
            if (frameTime == 0) {
                ImGui::TextWrapped("%s", Localisation::Get("profiler.empty").c_str());
                return;
            }

            ImGui::Text("%s: %.2f ms (%.0f FPS)", Localisation::Get("profiler.frame").c_str(), static_cast<double>(frameTime) / SDL_NS_PER_MS,
                        static_cast<double>(SDL_NS_PER_SECOND) / static_cast<double>(frameTime));
            ImGuiDrawFunctions::Tooltip(Localisation::Get("profiler.tooltip.frame").c_str());

            // The game has the mouse, so nothing here can be hovered.
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", Localisation::Get(canHover ? "profiler.hint.hover" : "profiler.hint.playing").c_str());
            ImGui::PopStyleColor();

            std::vector<std::vector<Row>> sections;
            float nameWidth = 0.0f; // one for all, so the sections' columns line up

            for (const Section& section : SECTIONS) {
                sections.push_back(SectionRows(section));
                for (const Row& row : sections.back()) nameWidth = std::max(nameWidth, ImGui::CalcTextSize(row.label.c_str()).x);
            }

            for (size_t i = 0; i < SECTIONS.size(); ++i) {
                if (sections[i].empty()) continue;

                const std::string id = SECTIONS[i].id;
                std::uint64_t total = 0;
                for (const Row& row : sections[i]) total += row.time;

                char totalText[48];
                std::snprintf(totalText, sizeof(totalText), ": %.2f ms (%.0f%%)", static_cast<double>(total) / SDL_NS_PER_MS, ShareOfFrame(total) * 100.0f);

                const bool open = ImGuiDrawFunctions::FoldoutSection(Localisation::Get("profiler.section." + id) + totalText, "profiler." + id, -1, true, nullptr,
                    [&] { ImGuiDrawFunctions::Tooltip(Localisation::Get("profiler.tooltip.section." + id).c_str()); });
                if (!open) continue;

                if (!ImGui::BeginTable(id.c_str(), 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) continue;

                ImGui::TableSetupColumn("##Name", ImGuiTableColumnFlags_WidthFixed, nameWidth);
                ImGui::TableSetupColumn("##Time", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("000.00 ms").x);
                ImGui::TableSetupColumn("##Share", ImGuiTableColumnFlags_WidthStretch);

                for (const Row& row : sections[i]) DrawRow(row);

                ImGui::EndTable();
            }
        }
    }

    void DrawMenu(const int extraWindowFlags) {
        if (!visible) return;

        ImGui::SetNextWindowPos(ImVec2(60.0f, 60.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(480.0f, 900.0f), ImGuiCond_FirstUseEver);

        if (ImGui::Begin((Localisation::Get("profiler.title") + "###Profiler").c_str(), &visible, extraWindowFlags))
            DrawZones((extraWindowFlags & ImGuiWindowFlags_NoMouseInputs) == 0);

        ImGui::End();
    }
#else
    // The game has no ImGui and measures nothing.
    void DrawMenu(int) {}
#endif
}
