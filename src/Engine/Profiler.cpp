//
// Created by berke on 12/26/2026.

#include <imgui.h>
#include "Headers/Engine/Profiler/Profiler.hpp"

namespace Profiler {
    std::array<ZoneSummary, MAX_ZONES> zones{};
    std::uint16_t nextZoneIndex = 0;

    void DrawMenu() {
        ImGui::Begin("Profiler");

        ImGui::End();
    }
}
