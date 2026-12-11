#pragma once

struct SDL_Window;

namespace WindowIcon {
    // Gives the game's window its icon: the project's .svg (Project Settings >
    // Game Window), or the engine's fox when none is set or it can't be read.
    // A missing icon only logs a warning; the window works without one.
    void Apply(SDL_Window* window);
}
