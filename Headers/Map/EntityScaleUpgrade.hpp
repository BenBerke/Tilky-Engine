#ifndef TILKY_ENGINE_ENTITYSCALEUPGRADE_HPP
#define TILKY_ENGINE_ENTITYSCALEUPGRADE_HPP

// =============================================================================
// BACKWARD COMPATIBILITY - remove in 3.0.0.
//
// Files saved before formatVersion 2 (engine 2.2.x and older) used the
// Transform's scale as a size in world units: a sprite was drawn scale.x
// wide and scale.z tall, the default scale was 64, and colliders were
// fractions of it (Doom's player was 0.25 x 0.875 x 0.25 at scale 64).
//
// Since formatVersion 2 the scale is a multiplier with 1 = as authored: a
// sprite is its picture's pixel size (TextureTiling), a model is
// MODEL_BASE_SIZE units, and a collider's size is in world units, then
// multiplied by the scale.
//
// LevelSerialization calls Apply on every level, prefab, UI layout and save
// game read from older data (no "formatVersion", or under 2), so they open
// looking and playing the same, and are saved in the new format. To drop support for those files, delete this header, its .cpp,
// the calls marked "BACKWARD COMPATIBILITY" in LevelSerialization.cpp and the
// CMakeLists.txt entry.
// =============================================================================

#include <cstddef>

struct Level;

namespace EntityScaleUpgrade {
    // Converts every entity of `level` from the old meaning of Transform
    // scale to the new one, keeping what's drawn and every collider the same
    // world size:
    //   - with a Model: scale / MODEL_BASE_SIZE;
    //   - else with a Sprite: x = old x / picture width, y = old z / picture
    //     height (old sprites took their height from z), z = the new x;
    //   - else: 1 on every axis (sign kept).
    // Colliders' sizes and offsets take the difference, and so do Change Component Field
    // dispatches that set or add to the Transform's or a Collider's scale or
    // offset with a fixed value. UI entities are left alone. Only
    // level.entities from `firstEntity` on are touched.
    void Apply(Level& level, std::size_t firstEntity = 0);
}

#endif //TILKY_ENGINE_ENTITYSCALEUPGRADE_HPP
