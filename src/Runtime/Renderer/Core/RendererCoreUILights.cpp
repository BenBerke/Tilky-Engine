// The light on UI Sprites that show a material (.mat): they are lit as if they
// hung right in front of the camera, so a weapon on the HUD darkens in a dark
// sector and catches the Lights it passes. Other UI stays as it is.

#include "Headers/Runtime/Renderer/RendererCore.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Objects/RayHit.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"

#include "tracy/Tracy.hpp"

using namespace RendererGpu;

namespace {
    constexpr float OPAQUE_ALPHA = 0.99f; // RendererCoreShadows.cpp's

    // How far around the eye a shadow is felt, so walking into one isn't a jump.
    constexpr float SHADOW_SPREAD = 6.0f;
    constexpr int MAX_SEE_THROUGH = 8;

    constexpr float VISIBLE_STRENGTH = 0.002f; // half of 1/255
}

bool RendererCore::LightPasses(const RayHit& hit) const {
    const TextureFrame* frame = nullptr;
    float alpha = 1.0f;
    if (hit.HitWall()) {
        // Top and Bottom are the wall itself. Middle fills an opening.
        if (hit.pieceSlot != WallSurfaceSlot::Middle) return false;
        frame = &hit.wall->middle.texture.Shown();
        alpha = hit.wall->color.w;
    }
    else if (hit.sector != nullptr && hit.sectorFloorIndex >= 0 && hit.sectorFloorIndex < static_cast<int>(hit.sector->floors.size())) {
        const SectorFloor& layer = hit.sector->floors[hit.sectorFloorIndex];
        frame = hit.HitSectorCeiling() ? &layer.ceiling.texture.Shown() : &layer.floor.texture.Shown();
    }
    if (frame == nullptr) return false;
    if (frame->color.w * alpha < OPAQUE_ALPHA) return true;

    const int region = frame->texture.empty() ? -1 : GetTextureRegionIndex(frame->texture);
    return region >= 0 && region < static_cast<int>(textureRegions.size()) && textureRegions[region].mip.z > 0.5f;
}

// 1 = all of the light gets there, 0 = none.
float RendererCore::LightReaching(Level& level, const Vector3& light, const Vector3& eye, const Vector3& right, const Vector3& up) const {
    const std::array around = {eye, eye + right * SHADOW_SPREAD, eye - right * SHADOW_SPREAD, eye + up * SHADOW_SPREAD, eye - up * SHADOW_SPREAD};

    int open = 0;
    for (const Vector3& point : around) {
        const Vector3 way = point - light;
        const float distance = Vector3Math::Length(way);
        if (distance < 0.1f) {
            ++open;
            continue;
        }
        const Vector3 direction = way * (1.0f / distance);

        float travelled = 0.0f;
        for (int i = 0; i < MAX_SEE_THROUGH; ++i) {
            const std::optional<RayHit> hit = GameFunctions::RaycastGeometry(level, light + direction * travelled, direction, distance - travelled);
            if (!hit) {
                ++open;
                break;
            }
            if (!LightPasses(*hit)) break;
            travelled += hit->distance + 0.05f;
            if (travelled >= distance) {
                ++open;
                break;
            }
        }
    }
    return static_cast<float>(open) / static_cast<float>(around.size());
}

void RendererCore::BuildUILights(Level& level, const ComponentCamera& camera, const ComponentTransform& eye) {
    uiLights = {};
    if (fullbright) return;

    const bool wanted = std::ranges::any_of(level.ui_sprites.components, [](const ComponentUISprite& sprite) {
        return sprite.isActive && sprite.ownerEnabled && MaterialIO::IsMaterial(sprite.buttonTexture.empty() ? sprite.texture : sprite.buttonTexture);
    });
    if (!wanted) return;

    ZoneScopedN("UI Lights");

    // Outside the level there's no light to speak of: drawn as it is.
    const int sector = MapQueries::FindSectorContainingPoint(level.sectors, {eye.position.x, eye.position.z}, eye.sectorIndex);
    if (sector < 0) return;

    const Vector3 light = SectorLight(level.sectors[sector]);
    uiLights.active = true;
    uiLights.sectorLoss = {(255.0f - light.x) / 255.0f, (255.0f - light.y) / 255.0f, (255.0f - light.z) / 255.0f};

    const float tanHalfFov = std::tan(CameraSystem::DrawnFov(camera) * 0.5f * Constants::DegToRad);
    uiLights.viewTan = {tanHalfFov * camera.aspectRatio, tanHalfFov};

    const int list = LightListAt(sector, eye.position);
    if (list < 0 || list >= lightListCount) return;

    // The strongest at the eye.
    struct Reaching {
        int index;
        float strength;
    };
    std::vector<Reaching> reaching;
    const int first = gpuLightLists[list * 2];
    for (int i = first; i < first + gpuLightLists[list * 2 + 1]; ++i) {
        const GpuLight& gpu = gpuLights[gpuLightLists[i]];
        const Vector3 apart = Vector3{gpu.positionRange.x, gpu.positionRange.y, gpu.positionRange.z} - eye.position;

        // The image hangs a little off the eye, so its nearest corner may still be in reach.
        const float distance = std::max(Vector3Math::Length(apart) - UI_LIGHT_DISTANCE, 0.0f);
        const float fade = 1.0f - distance * distance / (gpu.positionRange.w * gpu.positionRange.w);
        if (fade <= 0.0f) continue;

        const float strength = fade * fade * std::max({gpu.colorInner.x, gpu.colorInner.y, gpu.colorInner.z});
        if (strength > VISIBLE_STRENGTH) reaching.push_back({gpuLightLists[i], strength});
    }
    std::ranges::stable_sort(reaching, std::greater{}, &Reaching::strength);

    const Vector3 right = CameraSystem::ViewRight(camera.view);
    const Vector3 up = CameraSystem::ViewUp(camera.view);
    const Vector3 forward = CameraSystem::ViewForward(camera.view);
    const auto inView = [&](const Vector3& way) {
        return Vector3{Vector3Math::Dot(way, right), Vector3Math::Dot(way, up), Vector3Math::Dot(way, forward)};
    };

    for (const Reaching& one : reaching) {
        if (uiLights.count == MAX_UI_LIGHTS) break;
        const GpuLight& gpu = gpuLights[one.index];
        const Vector3 position = {gpu.positionRange.x, gpu.positionRange.y, gpu.positionRange.z};

        const float open = gpu.shadowTile.z > 0.0f ? LightReaching(level, position, eye.position, right, up) : 1.0f;
        if (open <= 0.0f) continue;

        const Vector3 at = inView(position - eye.position);
        const Vector3 facing = inView({gpu.directionOuter.x, gpu.directionOuter.y, gpu.directionOuter.z});
        Vector4* values = &uiLights.lights[static_cast<size_t>(uiLights.count) * 3];
        values[0] = {at.x, at.y, at.z, gpu.positionRange.w};
        values[1] = {gpu.colorInner.x * open, gpu.colorInner.y * open, gpu.colorInner.z * open, gpu.colorInner.w};
        values[2] = {facing.x, facing.y, facing.z, gpu.directionOuter.w};
        ++uiLights.count;
    }
}
