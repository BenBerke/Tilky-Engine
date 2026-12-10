#ifndef TILKY_ENGINE_LEVELSERIALIZATIONEVENTS_HPP
#define TILKY_ENGINE_LEVELSERIALIZATIONEVENTS_HPP

#include <vector>

#include <nlohmann/json.hpp>

#include "Headers/Objects/Event.hpp"

// Level-file JSON for events and dispatches, used by LevelSerialization.cpp
// only (prefabs and presets go through it too).
namespace LevelSerializationEvents {
    nlohmann::json EventToJson(const Event& event);
    Event EventFromJson(const nlohmann::json& j);
    nlohmann::json DispatchToJson(const Dispatch& dispatch);
    Dispatch DispatchFromJson(const nlohmann::json& j);
    nlohmann::json FlowToJson(const DispatchFlow& flow);
    DispatchFlow FlowFromJson(const nlohmann::json& j);

    // Writes "events" and "dispatches" into objectJson (left out when empty).
    void SaveEventsAndDispatches(nlohmann::json& objectJson, const std::vector<Event>& events,
                                 const std::vector<Dispatch>& dispatches);
}

#endif //TILKY_ENGINE_LEVELSERIALIZATIONEVENTS_HPP
