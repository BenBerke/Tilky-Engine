#include "Headers/Runtime/ObjectStateSaves.hpp"

#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/SaveSystem.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace {
    // The last value seen of every saved object, by key: Sync only writes
    // what moved away from it.
    std::unordered_map<std::string, ObjectState> baseline;
    bool active = false;

    std::string Prefix(const Level& level) { return level.name + "/"; }

    // Calls f(key, state) for every object of the level with Save Permanently.
    template <typename State, typename F>
    void ForEachSaved(State& level, F&& f) {
        const std::string prefix = Prefix(level);
        for (auto& wall : level.walls)
            if (wall.HasFlag(Wall::WallFlag::SAVE_STATE)) f(prefix + "wall/" + std::to_string(wall.id), wall.state);
        for (auto& linedef : level.linedefs)
            if (linedef.saveState) f(prefix + "linedef/" + std::to_string(linedef.id), linedef.state);
        for (auto& sector : level.sectors)
            for (size_t i = 0; i < sector.floors.size(); ++i)
                if (sector.floors[i].HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE))
                    f(prefix + "floor/" + std::to_string(sector.id) + "/" + std::to_string(i), sector.floors[i].state);
        for (auto& entity : level.entities)
            if (entity.HasFlag(Entity::EntityFlag::SAVE_STATE)) f(prefix + "entity/" + std::to_string(entity.id), entity.state);
    }
}

namespace ObjectStateSaves {
    void Restore(Level& level) {
        active = true;
        baseline.clear();
        ForEachSaved(level, [](const std::string& key, ObjectState& state) {
            if (const nlohmann::json* saved = SaveSystem::Find(FILE_NAME, key)) {
                const auto value = saved->find("value");
                if (value != saved->end() && value->is_number())
                    state = ClampObjectState(static_cast<int64_t>(std::llround(std::clamp(value->get<double>(), -9.0e18, 9.0e18))));
            }
            baseline[key] = state;
        });
    }

    void Sync(const Level& level) {
        if (!active) return;
        ForEachSaved(level, [](const std::string& key, const ObjectState state) {
            const auto it = baseline.find(key);
            if (it != baseline.end() && it->second == state) return;

            baseline[key] = state;
            SaveSystem::Set(FILE_NAME, key, "number", state);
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
        ForEachSaved(level, [](const std::string& key, const ObjectState state) { baseline[key] = state; });
    }
}
