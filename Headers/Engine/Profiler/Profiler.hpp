//
// Created by berke on 12/24/2026.
//

#ifndef TILKY_ENGINE_PROFILER_HPP
#define TILKY_ENGINE_PROFILER_HPP

#include <SDL3/SDL_timer.h>
#include <cstdint>

#ifndef TILKY_STANDALONE
#define ProfileZone(a) Zone(a)
#else
#define ProfileZone(a)
#endif

namespace Profiler {

    struct ZoneSummary {
        std::array<char, 64> name{};
        std::uint64_t time = std::numeric_limits<std::uint64_t>::max();
    };

    constexpr int MAX_ZONES = 64;
    extern std::array<ZoneSummary, MAX_ZONES> zones;
    extern std::uint16_t nextZoneIndex;

    class Zone {
        // Avoid heap allocation
        std::array<char, 64> name{};

        std::uint64_t start = 0;

        explicit Zone(const std::string_view n) {
            const auto count = std::min(n.size(), name.size() - 1);
            std::copy_n(n.data(), count, name.begin());
            name[count] = '\0';

            start = SDL_GetTicksNS();
            ++nextZoneIndex;
        }

        ~Zone() {
            zones[--nextZoneIndex] = ZoneSummary{name, SDL_GetTicksNS() - start};
        }
    };

    void DrawMenu();
}

#endif //TILKY_ENGINE_PROFILER_HPP