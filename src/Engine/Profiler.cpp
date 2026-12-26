//
// Created by berke on 12/26/2026.

#include "Headers/Engine/Profiler/Profiler.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include <SDL3/SDL_timer.h>

#ifndef TILKY_STANDALONE
#include <imgui.h>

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
        void DrawRow(const char* label, const std::uint64_t time) {
            const float share = static_cast<float>(static_cast<double>(time) / static_cast<double>(frameTime));

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(label);

            ImGui::TableNextColumn();
            ImGui::Text("%.2f ms", static_cast<double>(time) / SDL_NS_PER_MS);

            ImGui::TableNextColumn();
            char percent[16];
            std::snprintf(percent, sizeof(percent), "%.0f%%", share * 100.0f);
            ImGui::ProgressBar(share, ImVec2(-1.0f, ImGui::GetTextLineHeight()), percent);
        }

        void DrawZones() {
            if (frameTime == 0) {
                ImGui::TextWrapped("%s", Localisation::Get("profiler.empty").c_str());
                return;
            }

            ImGui::Text("%s: %.2f ms", Localisation::Get("profiler.frame").c_str(), static_cast<double>(frameTime) / SDL_NS_PER_MS);
            ImGui::SetItemTooltip("%s", Localisation::Get("profiler.tooltip.frame").c_str());

            if (!ImGui::BeginTable("##Zones", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) return;

            ImGui::TableSetupColumn("##Name");
            ImGui::TableSetupColumn("##Time");
            ImGui::TableSetupColumn("##Share", ImGuiTableColumnFlags_WidthStretch);

            std::uint64_t measured = 0;

            for (int i = 0; i < zoneCount; ++i) {
                const ZoneSummary& zone = zones[i];
                measured += zone.time;

                // A zone without a text yet shows its id.
                const std::string* label = Localisation::Find(std::string("profiler.zone.") + zone.name.data());
                DrawRow(label != nullptr ? label->c_str() : zone.name.data(), zone.time);
            }

            DrawRow(Localisation::Get("profiler.other").c_str(), frameTime - std::min(measured, frameTime));

            ImGui::EndTable();
        }
    }

    void DrawMenu(const int extraWindowFlags) {
        if (!visible) return;

        ImGui::SetNextWindowPos(ImVec2(60.0f, 60.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(460.0f, 480.0f), ImGuiCond_FirstUseEver);

        if (ImGui::Begin((Localisation::Get("profiler.title") + "###Profiler").c_str(), &visible, extraWindowFlags)) DrawZones();

        ImGui::End();
    }
#else
    // The game has no ImGui and measures nothing.
    void DrawMenu(int) {}
#endif
}
