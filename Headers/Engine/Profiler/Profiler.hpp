//
// Created by berke on 12/24/2026.
//

#ifndef TILKY_ENGINE_PROFILER_HPP
#define TILKY_ENGINE_PROFILER_HPP

#ifndef TILKY_STANDALONE
#define ProfileZone(a) Zone(a)
#else
#define ProfileZone(a)
#endif

namespace Profiler {

    struct ZoneSummary {
        char name[64]{};
        uint32_t time;
    };

    class Zone {
        // Avoid heap allocation
        char name[64]{};

        uint64_t start = 0;

        explicit Zone(const std::string_view n) {
            const std::size_t len = std::min(n.size(), sizeof(name) - 1);
            std::memcpy(name, n.data(), len);
            name[len] = '\0';
            start = SDL_GetTicksNS();
        }

        ~Zone() {

        }
    };
}

#endif //TILKY_ENGINE_PROFILER_HPP