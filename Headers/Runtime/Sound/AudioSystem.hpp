//
// Created by berke on 5/14/2026.
//

#ifndef TILKY_ENGINE_AUDIOSYSTEM_H
#define TILKY_ENGINE_AUDIOSYSTEM_H

#include <string>

#include "Headers/Math/Vector/Vector3.hpp"

struct Level;
struct ComponentAudioSource;

namespace AudioSystem {
    void Start(Level& level);
    void Update(Level& level);
    void Shutdown(Level& level);

    // Creates the sound source for one audio source and applies its settings,
    // the same as Start() does for every one. For an AudioSource added while
    // the game is running.
    void StartSource(Level& level, ComponentAudioSource& audio);

    // Frees the sound source of one audio source. Call before removing it.
    void DestroySource(ComponentAudioSource& audio);

    void ApplyListenerSettings(const Level& level);

    // A sound source that isn't a component (a one-shot) at a world point:
    // put there, or where it is heard through gateways, and kept there as
    // the listener moves until ForgetOneShot. Call before its source is
    // deleted.
    void PlaceOneShot(const std::string& sourceName, const Vector3& position);
    void ForgetOneShot(const std::string& sourceName);
}

#endif //TILKY_ENGINE_AUDIOSYSTEM_H