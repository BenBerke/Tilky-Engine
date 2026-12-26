//
// Created by berke on 12/24/2026.
//

#ifndef TILKY_ENGINE_PROFILER_HPP
#define TILKY_ENGINE_PROFILER_HPP

#include <array>
#include <cstdint>
#include <string_view>

// The profiler the engine's user sees (Window > Profiler): where a frame of
// Play goes, in broad strokes. Not a second Tracy - a zone here should mean
// something to someone who only makes levels.
//
// ProfileZone("walls") times the rest of its scope. The name is an id, shown
// as "profiler.zone.<id>" from en.json, explained by "profiler.tooltip.zone.<id>"
// and put under a header by SECTIONS in Profiler.cpp. The same id in several
// places adds up to one row, and a zone inside another is taken off the outer
// one, so the rows never count anything twice. Main thread only.
#ifndef TILKY_STANDALONE
#define TILKY_PROFILE_JOIN_INNER(a, b) a##b
#define TILKY_PROFILE_JOIN(a, b) TILKY_PROFILE_JOIN_INNER(a, b)
#define ProfileZone(a) const Profiler::Zone TILKY_PROFILE_JOIN(profileZone, __LINE__)(a)
#else
#define ProfileZone(a) static_cast<void>(0)
#endif

namespace Profiler {

    struct ZoneSummary {
        std::array<char, 64> name{};
        std::uint64_t sum = 0;  // ns, since the shown times were last refreshed
        std::uint64_t time = 0; // ns a frame on average: what is shown
    };

    constexpr int MAX_ZONES = 64;
    extern std::array<ZoneSummary, MAX_ZONES> zones; // in the order they first ran
    extern std::uint16_t zoneCount;

    // The window is open. Nothing is measured while it's closed.
    extern bool visible;

    class Zone {
        int index = -1; // in zones, -1: not measured
        std::uint64_t start = 0;
        std::uint64_t innerTime = 0; // spent in the zones inside this one
        Zone* outer = nullptr;

    public:
        explicit Zone(std::string_view name);
        ~Zone();

        Zone(const Zone&) = delete;
        Zone& operator=(const Zone&) = delete;
    };

    // Forgets every zone and time: a new Play starts clean.
    void Reset();

    // Around each frame to measure. Zones outside a frame aren't measured.
    void BeginFrame();
    void EndFrame();

    // Inside an ImGui frame. extraWindowFlags are ImGuiWindowFlags.
    void DrawMenu(int extraWindowFlags = 0);
}

#endif //TILKY_ENGINE_PROFILER_HPP
