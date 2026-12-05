#ifndef TILKY_ENGINE_AUTOMAPSYSTEM_HPP
#define TILKY_ENGINE_AUTOMAPSYSTEM_HPP

#include "Headers/Objects/Level.hpp"

class IRenderer;

/// The engine's built-in automap (Project Settings > Automap), in Play and
/// the exported game. Its key opens and closes a top-down map of the level
/// over the game, which keeps running; the map follows the player (the
/// active camera's entity) and is drawn by the renderer's 2D canvas between
/// the UI Sprites with a negative Draw Order (the weapon) and the rest.
/// Which walls it shows follows the Reveal setting and each wall's automap
/// bits (Wall::automap), which the renderer's seen pass fills in.
namespace AutomapSystem {
    // Each frame before the renderer draws. `acceptInput`: the key may
    // toggle the map (false while the editor has the mouse in Play).
    void Update(Level& level, IRenderer& renderer, bool acceptInput);

    // The session ended: closed again, and the renderer let go of it.
    void Stop(IRenderer& renderer);

    [[nodiscard]] bool IsOpen();
}

#endif
