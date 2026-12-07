//
// Created by berke on 12/7/2026.
//

#ifndef TILKY_ENGINE_COLLISION_FILTER_HPP
#define TILKY_ENGINE_COLLISION_FILTER_HPP

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "Types.hpp"

// Which entities a wall or linedef physically blocks, by the entity's tags.
// Only physics and Pathfinders read it: events, sound and rays don't.
enum class CollisionFilterMode : uint8_t {
    // Blocks every entity except those with any of the tags (no tags:
    // blocks everything). A wall's default.
    IGNORE_TAGS = 0,
    // Blocks only entities with any of the tags (no tags: blocks nothing).
    // A linedef's default.
    ONLY_TAGS = 1,
};

// Saved by name.
inline constexpr const char* COLLISION_FILTER_MODE_NAMES[] = {"ignore", "only"};

inline std::optional<CollisionFilterMode> CollisionFilterModeFromName(const std::string_view name) {
    if (name == COLLISION_FILTER_MODE_NAMES[0]) return CollisionFilterMode::IGNORE_TAGS;
    if (name == COLLISION_FILTER_MODE_NAMES[1]) return CollisionFilterMode::ONLY_TAGS;
    return std::nullopt;
}

inline const char* CollisionFilterModeName(const CollisionFilterMode mode) {
    return COLLISION_FILTER_MODE_NAMES[mode == CollisionFilterMode::ONLY_TAGS ? 1 : 0];
}

struct CollisionFilter {
    CollisionFilterMode mode = CollisionFilterMode::IGNORE_TAGS;

    // TagRegistry IDs.
    std::vector<TagId> tags;

    bool operator==(const CollisionFilter&) const = default;

    // Ignore with no tags: the case almost every wall is in.
    [[nodiscard]] bool BlocksEverything() const {
        return mode == CollisionFilterMode::IGNORE_TAGS && tags.empty();
    }

    [[nodiscard]] bool BlocksNothing() const {
        return mode == CollisionFilterMode::ONLY_TAGS && tags.empty();
    }

    // Whether an entity with these tags is blocked.
    [[nodiscard]] bool Blocks(const std::vector<TagId>& entityTags) const {
        if (tags.empty()) return mode == CollisionFilterMode::IGNORE_TAGS;

        const bool tagged = std::ranges::any_of(entityTags, [&](const TagId tag) {
            return std::ranges::find(tags, tag) != tags.end();
        });

        return mode == CollisionFilterMode::ONLY_TAGS ? tagged : !tagged;
    }
};

#endif //TILKY_ENGINE_COLLISION_FILTER_HPP
