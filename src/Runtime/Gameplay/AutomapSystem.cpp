#include "Headers/Runtime/Gameplay/AutomapSystem.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Project/AutomapSettings.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Renderer/Editor2DTypes.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"

namespace AutomapSystem {
namespace {
    using Editor2D::Frame;
    using Editor2D::GpuOverlayVertex;
    using Editor2D::Layer;

    // Doom's starting automap scale shows 840 map units from top to bottom
    // (its 168 pixel tall view at 0.2 pixels per unit). Units here are the
    // project's: Doom units are 1 texel per unit, so the height in world
    // units is this over Texels Per Unit.
    constexpr float VIEW_HEIGHT_TEXELS = 840.0f;

    // Line and marker sizes follow the screen, as Doom's would scaled up.
    constexpr float WALL_PIXELS_PER_SCREEN_PIXEL = 1.0f / 300.0f;
    constexpr float PLAYER_PIXELS_PER_SCREEN_PIXEL = 1.0f / 36.0f;

    // World size of an entity square at least, as the 2D editor draws them.
    constexpr float MIN_ENTITY_SIZE = 10.0f;
    // Floors without their image size yet (it loads on first draw).
    constexpr float FALLBACK_TILE_SIZE = 64.0f;
    // Two floor or ceiling heights closer than this are the same.
    constexpr float HEIGHT_EPSILON = 0.001f;

    const Vector4 PLAYER_COLOR = {1.0f, 1.0f, 1.0f, 1.0f};        // Doom's arrow is white
    const Vector4 ENTITY_COLOR = {0.27f, 0.85f, 0.27f, 1.0f};     // Doom's things (IDDT) are green

    // Doom pans 4 of its 200 screen rows a tic: 0.7 screen heights a second.
    constexpr float PAN_SCREENS_PER_SECOND = 4.0f * 35.0f / 200.0f;

    bool open = false;
    std::uint32_t openedEpoch = 0;
    Vector2 panOffset; // world units the pan keys moved the map from the player; 0 each time it opens
    Frame frame;

    struct View {
        Vector2 camera;
        float zoom = 1.0f;
        Vector2 half; // screen centre

        [[nodiscard]] Vector2 ToScreen(const Vector2 world) const {
            return {(world.x - camera.x) * zoom + half.x, (world.y - camera.y) * zoom + half.y};
        }
    };

    void AddQuad(const Layer layer, const Vector2 a, const Vector2 b, const Vector2 c, const Vector2 d, const Vector4& color,
                 const std::string& texture = {}, const bool clamp = false) {
        const GpuOverlayVertex va{{a.x, a.y, 0.0f, 0.0f}, color};
        const GpuOverlayVertex vb{{b.x, b.y, 1.0f, 0.0f}, color};
        const GpuOverlayVertex vc{{c.x, c.y, 1.0f, 1.0f}, color};
        const GpuOverlayVertex vd{{d.x, d.y, 0.0f, 1.0f}, color};
        frame.AddOverlayTriangle(layer, va, vb, vc, texture, clamp);
        frame.AddOverlayTriangle(layer, va, vc, vd, texture, clamp);
    }

    const Sector* SectorOf(const Level& level, const ID sectorID) {
        return sectorID == INVALID_ID ? nullptr : MapQueries::GetSectorByID(level, sectorID);
    }

    // Doom's rule: a one-sided wall always, a two-sided one only where the
    // floor or the ceiling changes height across it.
    bool DrawnByDoomRule(const Level& level, const Wall& wall) {
        const Sector* front = SectorOf(level, wall.frontSector);
        const Sector* back = SectorOf(level, wall.backSector);
        if (front == nullptr || back == nullptr || front == back) return true;
        if (front->floors.empty() || back->floors.empty()) return true;

        const float floorChange = std::abs(front->floors.front().floor.height - back->floors.front().floor.height);
        const float ceilingChange = std::abs(front->floors.back().ceiling.height - back->floors.back().ceiling.height);
        return floorChange > HEIGHT_EPSILON || ceilingChange > HEIGHT_EPSILON;
    }

    bool Revealed(const Wall& wall, const AutomapSettings::Reveal reveal) {
        switch (reveal) {
            case AutomapSettings::Reveal::Everything: return true;
            case AutomapSettings::Reveal::EverythingExceptSecret: return !wall.IsAutomapSecret() || wall.IsAutomapSeen();
            case AutomapSettings::Reveal::StartHidden: break;
        }
        return wall.IsAutomapSeen();
    }

    void AddFloors(const Level& level, const IRenderer& renderer, const View& view, const std::vector<char>& sectorRevealed) {
        const float texelsPerUnit = std::max(ProjectManager::GetTexelsPerUnit(), ProjectManager::MIN_TEXELS_PER_UNIT);

        for (size_t sectorIndex = 0; sectorIndex < level.sectors.size(); ++sectorIndex) {
            if (!sectorRevealed[sectorIndex]) continue;

            const Sector& sector = level.sectors[sectorIndex];
            if (sector.floors.empty()) continue;

            // The lowest floor, placed as the 3D view places it (Rendering.vs.glsl renderFlat).
            const SectorSurface& surface = sector.floors.front().floor;
            const std::string& texture = surface.texture.Current();
            if (texture.empty()) continue;

            const TextureFrame& placement = surface.texture.Shown();

            Vector2 tileSize = {FALLBACK_TILE_SIZE, FALLBACK_TILE_SIZE};
            IRenderer::LoadedTexture loaded;
            if (renderer.FindLoadedTexture(texture, &loaded) && loaded.width > 0 && loaded.height > 0)
                tileSize = {static_cast<float>(loaded.width) / texelsPerUnit, static_cast<float>(loaded.height) / texelsPerUnit};

            const auto uvOf = [&](const Vector2 point) {
                Vector2 uv = {point.x / tileSize.x * placement.textureScale.x, point.y / tileSize.y * placement.textureScale.y};
                if (placement.flipTextureX) uv.x = -uv.x;
                if (placement.flipTextureY) uv.y = -uv.y;
                return Vector2{uv.x + placement.textureOffset.x / tileSize.x, uv.y + placement.textureOffset.y / tileSize.y};
            };

            const Vector4 white = {1.0f, 1.0f, 1.0f, 1.0f};

            for (const Triangle& triangle : sector.triangles) {
                const auto vertex = [&](const Vector2 point) {
                    const Vector2 screen = view.ToScreen(point);
                    const Vector2 uv = uvOf(point);
                    return GpuOverlayVertex{{screen.x, screen.y, uv.x, uv.y}, white};
                };
                frame.AddOverlayTriangle(Layer::Background, vertex(triangle.a), vertex(triangle.b), vertex(triangle.c), texture);
            }
        }
    }

    void AddEntities(const Level& level, const View& view, const ID playerID, const float minHalfPixels) {
        for (const Entity& entity : level.entities) {
            if (!level.IsEntityActive(entity) || entity.id == playerID) continue;

            const ComponentTransform* transform = level.transforms.Get(entity.id);
            if (transform == nullptr) continue;

            const Vector2 centre = view.ToScreen({transform->position.x, transform->position.z});

            const ComponentSprite* sprite = level.sprites.Get(entity.id);
            const bool textured = sprite != nullptr && !sprite->textureFileNames.empty() && !sprite->textureFileNames[0].empty();

            // A picture is drawn at its own size (width by height); anything
            // else is its footprint.
            Vector2 size;
            if (textured) size = MapQueries::SpriteWorldSize(*sprite, *transform);
            else {
                const Vector3 box = MapQueries::EntityBoxSize(level, *transform);
                size = {box.x, box.z};
            }

            const Vector2 half = {
                std::max(std::max(size.x, MIN_ENTITY_SIZE) * 0.5f * view.zoom, minHalfPixels),
                std::max(std::max(size.y, MIN_ENTITY_SIZE) * 0.5f * view.zoom, minHalfPixels)
            };

            AddQuad(Layer::Top,
                    {centre.x - half.x, centre.y - half.y}, {centre.x + half.x, centre.y - half.y},
                    {centre.x + half.x, centre.y + half.y}, {centre.x - half.x, centre.y + half.y},
                    textured ? Vector4{1.0f, 1.0f, 1.0f, 1.0f} : ENTITY_COLOR,
                    textured ? sprite->textureFileNames[0] : std::string{}, true);
        }
    }

    // An arrow pointing along `facing` (map space), or a dot.
    void AddPlayer(const Vector2 centre, const Vector2 facing, const bool arrow, const float size) {
        if (!arrow) {
            constexpr int SIDES = 12;
            const float radius = size * 0.3f;
            const GpuOverlayVertex middle{{centre.x, centre.y, 0.0f, 0.0f}, PLAYER_COLOR};

            for (int side = 0; side < SIDES; ++side) {
                const float a0 = 2.0f * Constants::Pi * static_cast<float>(side) / SIDES;
                const float a1 = 2.0f * Constants::Pi * static_cast<float>(side + 1) / SIDES;
                const GpuOverlayVertex v0{{centre.x + std::cos(a0) * radius, centre.y + std::sin(a0) * radius, 0.0f, 0.0f}, PLAYER_COLOR};
                const GpuOverlayVertex v1{{centre.x + std::cos(a1) * radius, centre.y + std::sin(a1) * radius, 0.0f, 0.0f}, PLAYER_COLOR};
                frame.AddOverlayTriangle(Layer::Top, middle, v0, v1);
            }
            return;
        }

        const Vector2 side = {-facing.y, facing.x};
        const Vector2 tip = centre + facing * (size * 0.6f);
        const Vector2 notch = centre - facing * (size * 0.15f);
        const Vector2 backLeft = centre - facing * (size * 0.4f) + side * (size * 0.35f);
        const Vector2 backRight = centre - facing * (size * 0.4f) - side * (size * 0.35f);

        const auto vertex = [](const Vector2 point) { return GpuOverlayVertex{{point.x, point.y, 0.0f, 0.0f}, PLAYER_COLOR}; };
        frame.AddOverlayTriangle(Layer::Top, vertex(tip), vertex(backLeft), vertex(notch));
        frame.AddOverlayTriangle(Layer::Top, vertex(tip), vertex(notch), vertex(backRight));
    }

    // False when there's nothing to follow (no active camera).
    // Moves panOffset by the held pan keys. Up is towards the top of the
    // screen (map y, world z, decreasing).
    void Pan(const AutomapSettings::Settings& settings, const float zoom, const float screenHeight) {
        const auto held = [](const SDL_Scancode key) { return key != SDL_SCANCODE_UNKNOWN && InputManager::GetKey(key); };

        Vector2 direction;
        if (held(settings.panUp)) direction.y -= 1.0f;
        if (held(settings.panDown)) direction.y += 1.0f;
        if (held(settings.panLeft)) direction.x -= 1.0f;
        if (held(settings.panRight)) direction.x += 1.0f;
        if (direction.x == 0.0f && direction.y == 0.0f) return;

        // Real time, so it pans while the game is paused or slowed.
        const float step = PAN_SCREENS_PER_SECOND * screenHeight / zoom * GameTime::unscaledDeltaTime;
        panOffset += direction * step;
    }

    bool BuildFrame(Level& level, const IRenderer& renderer, const AutomapSettings::Settings& settings, const bool acceptInput) {
        frame.Clear();
        frame.clear = false;

        const ComponentCamera* camera = LevelSystem::GetActiveCamera(level);
        if (camera == nullptr || !camera->ownerEnabled) return false;

        // The player, when it sees through a camera entity.
        const ID viewerID = PlayerCamera::BodyOf(level, *camera);
        const ComponentTransform* transform = level.transforms.Get(viewerID);
        if (transform == nullptr) return false;

        const int width = renderer.screenWidth;
        const int height = renderer.screenHeight;
        if (width <= 0 || height <= 0) return false;

        const float screenHeight = static_cast<float>(height);
        const float texelsPerUnit = std::max(ProjectManager::GetTexelsPerUnit(), ProjectManager::MIN_TEXELS_PER_UNIT);

        View view;
        const Vector2 player = {transform->position.x, transform->position.z};
        if (acceptInput) Pan(settings, screenHeight / (VIEW_HEIGHT_TEXELS / texelsPerUnit), screenHeight);
        view.camera = player + panOffset;
        view.zoom = screenHeight / (VIEW_HEIGHT_TEXELS / texelsPerUnit);
        view.half = {static_cast<float>(width) * 0.5f, screenHeight * 0.5f};

        frame.view.camera = view.camera;
        frame.view.zoom = view.zoom;
        frame.view.width = width;
        frame.view.height = height;

        // ---- Background ----
        if (settings.backgroundColor.w > 0.0f)
            AddQuad(Layer::Background, {0.0f, 0.0f}, {static_cast<float>(width), 0.0f},
                    {static_cast<float>(width), screenHeight}, {0.0f, screenHeight}, settings.backgroundColor);

        // ---- Walls, and the sectors they reveal ----
        const float wallThickness = std::max(1.0f, std::round(screenHeight * WALL_PIXELS_PER_SCREEN_PIXEL));
        frame.style.normalWallColor = settings.wallColor;
        frame.style.portalWallColor = settings.wallColor;
        frame.style.wallAlpha = settings.wallColor.w;
        frame.style.wallFaintAlpha = settings.wallColor.w;
        frame.style.normalWallThickness = wallThickness;
        frame.style.portalWallThickness = wallThickness;

        std::vector<char> sectorRevealed(level.sectors.size(), settings.reveal != AutomapSettings::Reveal::StartHidden);

        for (const Wall& wall : level.walls) {
            if (!Revealed(wall, settings.reveal)) continue;

            for (const ID sectorID : {wall.frontSector, wall.backSector}) {
                if (const auto it = level.sectorIDToIndex.find(sectorID); it != level.sectorIDToIndex.end() &&
                    it->second >= 0 && it->second < static_cast<int>(sectorRevealed.size()))
                    sectorRevealed[it->second] = 1;
            }

            if (!DrawnByDoomRule(level, wall)) continue;

            frame.walls.push_back({{wall.start.x, wall.start.y, wall.end.x, wall.end.y}, {wall.IsPortal() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}});
            frame.wallFlags.push_back(0);
        }

        if (settings.showSectorTextures) AddFloors(level, renderer, view, sectorRevealed);

        // ---- Entities and the player ----
        const float playerSize = std::max(12.0f, screenHeight * PLAYER_PIXELS_PER_SCREEN_PIXEL);

        if (settings.showEntities) AddEntities(level, view, viewerID, playerSize * 0.15f);

        if (settings.showPlayer) {
            const Vector3 forward = CameraSystem::GetCameraForwardEngineSpace(camera->yaw, 0.0f);
            const float length = std::sqrt(forward.x * forward.x + forward.z * forward.z);
            const Vector2 facing = length > Constants::Epsilon ? Vector2{forward.x / length, forward.z / length} : Vector2{0.0f, -1.0f};
            AddPlayer(view.ToScreen(player), facing, settings.showRotation, playerSize);
        }

        return true;
    }
}

void Update(Level& level, IRenderer& renderer, const bool acceptInput) {
    const AutomapSettings::Settings& settings = AutomapSettings::Current();

    renderer.SetWallSeenTracking(AutomapSettings::TracksSeenWalls(settings));

    // A new level starts with the map closed, as Doom's does.
    if (openedEpoch != LevelEpoch::current) {
        open = false;
        panOffset = {};
        openedEpoch = LevelEpoch::current;
    }

    if (settings.key == SDL_SCANCODE_UNKNOWN) open = false;
    else if (acceptInput && InputManager::GetKeyDown(settings.key)) {
        open = !open;
        if (open) panOffset = {}; // centred on the player again
    }

    if (!open || !BuildFrame(level, renderer, settings, acceptInput)) {
        renderer.SetAutomapFrame(nullptr);
        return;
    }

    renderer.SetAutomapFrame(&frame);
}

void Stop(IRenderer& renderer) {
    open = false;
    frame.Clear();
    renderer.SetAutomapFrame(nullptr);
    renderer.SetWallSeenTracking(false);
}

bool IsOpen() {
    return open;
}
}
