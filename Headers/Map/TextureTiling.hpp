#ifndef TILKY_ENGINE_TEXTURETILING_HPP
#define TILKY_ENGINE_TEXTURETILING_HPP

#include <string>

#include "Headers/Math/Vector/Vector2.hpp"

// How big one repeat of a texture is in the world. At scale 1 a texture
// covers its pixel size / the project's texels per unit, so it keeps its
// aspect ratio. Mirrors GetTextureTileSize() in Rendering.vs.glsl.
namespace TextureTiling {
    // World units one repeat covers when a texture is missing or unreadable.
    // Same as FALLBACK_TILE_SIZE in Rendering.vs.glsl.
    inline constexpr float FALLBACK_TILE_SIZE = 32.0f;

    // World size of one repeat of `texture` (a path under Assets) at scale 1.
    // The image size is read once and cached until the file changes.
    Vector2 GetTileSize(const std::string& texture);

    // GetTileSize without checking the file: the last answer for `texture`,
    // read once. For per-frame callers (sprite sizes in rays, the automap).
    Vector2 GetTileSizeCached(const std::string& texture);

    // Whether a sprite with this texture shows anything at the point, u and v
    // 0..1 from the picture's top left: the renderer leaves out its transparent
    // pixels. One that can't be read is drawn as a full square. Checks the file.
    bool ShowsAt(const std::string& texture, float u, float v);

    // How far the visible pixels reach to either side of the picture's middle,
    // as a part of its width: 0.5 = to an edge. 0.5 too when nothing shows or
    // it can't be read. Read once, as GetTileSizeCached.
    float VisibleReachCached(const std::string& texture);
}

#endif //TILKY_ENGINE_TEXTURETILING_HPP
