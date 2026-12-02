#include "Headers/Runtime/ObjectStateSaves.hpp"

#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/SaveSystem.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>

namespace {
    // The last value seen of every saved object, by key: Sync only writes
    // what moved away from it.
    std::unordered_map<std::string, int8_t> baseline;
    bool active = false;

    std::string Prefix(const Level& level) { return level.name + "/"; }

    // Calls f(key, state) for every object of the level with Save Permanently.
    template <typename State, typename F>
    void ForEachSaved(State& level, F&& f) {
        const std::string prefix = Prefix(level);
        for (auto& wall : level.walls)
            if (wall.saveState) f(prefix + "wall/" + std::to_string(wall.id), wall.state);
        for (auto& linedef : level.linedefs)
            if (linedef.saveState) f(prefix + "linedef/" + std::to_string(linedef.id), linedef.state);
        for (auto& sector : level.sectors)
            for (size_t i = 0; i < sector.floors.size(); ++i)
                if (sector.floors[i].saveState)
                    f(prefix + "floor/" + std::to_string(sector.id) + "/" + std::to_string(i), sector.floors[i].state);
        for (auto& entity : level.entities)
            if (entity.saveState) f(prefix + "entity/" + std::to_string(entity.id), entity.state);
    }
}

namespace ObjectStateSaves {
    void Restore(Level& level) {
        active = true;
        baseline.clear();
        ForEachSaved(level, [](const std::string& key, int8_t& state) {
            if (const nlohmann::json* saved = SaveSystem::Find(FILE_NAME, key)) {
                const auto value = saved->find("value");
                if (value != saved->end() && value->is_number())
                    state = static_cast<int8_t>(std::clamp(value->get<int>(), -128, 127));
            }
            baseline[key] = state;
        });
    }

    void Sync(const Level& level) {
        if (!active) return;
        ForEachSaved(level, [](const std::string& key, const int8_t state) {
            const auto it = baseline.find(key);
            if (it != baseline.end() && it->second == state) return;

            baseline[key] = state;
            SaveSystem::Set(FILE_NAME, key, "number", static_cast<int>(state));
        });
    }

    void Stop() {
        active = false;
        baseline.clear();
    }

    void ForgetEntity(const Level& level, const ID entityID) {
        const std::string key = Prefix(level) + "entity/" + std::to_string(entityID);
        baseline.erase(key);
        SaveSystem::DeleteKey(FILE_NAME, key);
    }

    void ClearAll(const Level& level) {
        SaveSystem::DeleteSaveFile(FILE_NAME);
        baseline.clear();
        ForEachSaved(level, [](const std::string& key, const int8_t state) { baseline[key] = state; });
    }
}
