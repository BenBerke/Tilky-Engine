// Shadows of Lights with castShadows, shared by every backend: which lights
// have room in the shadow atlas, when a light's part of it has to be drawn
// again, and what is drawn into it. The backends make the atlas (a depth
// image) and draw. Rendering.fs.glsl's LightShadow reads it.
//
// The atlas is split into equal slots, 1.5 R wide and R high (R =
// RendererSettings::shadowResolution). A Spot uses one R x R square of its
// slot, a Point six of R/2, one per direction.
//
// A direction is only drawn again when what it shows changed. That is found by
// comparing a fingerprint of everything drawn into it (as SectorLighting
// finds what changed in the sectors), so nothing has to report changes.

#include "Headers/Runtime/Renderer/RendererCore.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"

#include "tracy/Tracy.hpp"

using namespace RendererGpu;

namespace {
    constexpr int SLOTS_PER_ROW = 4;

    // A square's outermost pixels, past what it has to show, so filtering at
    // its edge finds real depths. SHADOW_BORDER in Rendering.fs.glsl.
    constexpr float SHADOW_BORDER = 3.0f;

    // A Spot wider than this would be a badly stretched square: it is drawn
    // as a Point, whose light the cone then cuts.
    constexpr float WIDEST_SPOT_SQUARE = 120.0f;

    // Nothing nearer the light than this much of its range casts a shadow.
    constexpr float NEAR_OF_RANGE = 0.002f;

    // Less opaque than this lets the light through, as see-through floors do.
    constexpr float OPAQUE_ALPHA = 0.99f; // SHADOW_OPAQUE in Rendering.fs.glsl

    struct Fingerprint {
        std::uint64_t value = 14695981039346656037ull;

        void Add(const std::uint32_t word) {
            value ^= word;
            value *= 1099511628211ull;
            value ^= value >> 32;
        }
        void Add(const int word) { Add(static_cast<std::uint32_t>(word)); }
        void Add(const float number) { Add(std::bit_cast<std::uint32_t>(number)); }
        void Add(const Vector3& v) { Add(v.x); Add(v.y); Add(v.z); }
        void Add(const Vector4& v) { Add(v.x); Add(v.y); Add(v.z); Add(v.w); }
        void Add(const Quaternion& q) { Add(q.x); Add(q.y); Add(q.z); Add(q.w); }
        void Add(const std::string& text) { AddBytes(text.data(), text.size()); }

        void AddBytes(const void* data, const size_t size) {
            const auto* bytes = static_cast<const unsigned char*>(data);
            size_t i = 0;
            for (; i + 4 <= size; i += 4) {
                std::uint32_t word;
                std::memcpy(&word, bytes + i, 4);
                Add(word);
            }
            for (; i < size; ++i) Add(static_cast<std::uint32_t>(bytes[i]));
            Add(static_cast<std::uint32_t>(size));
        }
    };

    // Rows: the light's right, up and forward, then none.
    Matrix4 ViewOf(const Vector3& eye, const Vector3& right, const Vector3& up, const Vector3& forward) {
        const auto row = [&](Matrix4& view, const int index, const Vector3& axis) {
            view.SetValue(index, 0, axis.x);
            view.SetValue(index, 1, axis.y);
            view.SetValue(index, 2, axis.z);
            view.SetValue(index, 3, -(axis.x * eye.x + axis.y * eye.y + axis.z * eye.z));
        };
        Matrix4 view;
        row(view, 0, right);
        row(view, 1, up);
        row(view, 2, forward);
        view.SetValue(3, 3, 1.0f);
        return view;
    }

    // Depth is near / distance along forward: 1 at the near plane, 0 at
    // infinity, as the scene's reversed depth.
    Matrix4 ProjectionOf(const float scale, const float nearPlane) {
        Matrix4 projection;
        projection.SetValue(0, 0, scale);
        projection.SetValue(1, 1, scale);
        projection.SetValue(2, 3, nearPlane);
        projection.SetValue(3, 2, 1.0f);
        return projection;
    }

    // Which of a Point's six squares (+x, -x, +y, -y, +z, -z) a ball `apart`
    // from the light may show in, a bit each. Their borders count.
    std::uint8_t DirectionsShowing(const Vector3& apart, const float radius, const float squareSize) {
        const float at[3] = {apart.x, apart.y, apart.z};
        const float edge = 1.0f / (1.0f - 2.0f * SHADOW_BORDER / squareSize); // the square's half width, one unit ahead
        const float slack = radius * std::sqrt(1.0f + edge * edge) + 0.01f;

        std::uint8_t directions = 0;
        for (int face = 0; face < 6; ++face) {
            const int axis = face / 2;
            const float ahead = face % 2 == 0 ? at[axis] : -at[axis];
            if (ahead < -radius) continue;
            const float widest = std::max(std::abs(at[(axis + 1) % 3]), std::abs(at[(axis + 2) % 3]));
            if (widest <= ahead * edge + slack) directions |= 1u << face;
        }
        return directions;
    }

    Vector3 Cross(const Vector3& a, const Vector3& b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }
}

// ============================================================================
// Which lights cast shadows
// ============================================================================

void RendererCore::AssignShadowSlots(const Vector3& eye, const std::unordered_map<ComponentInstanceID, std::int32_t>& indices) {
    const Level& level = LevelManager::CurrentLevel();
    shadowLights.clear();

    bool anyCaster = false; // lit or not
    std::vector<ShadowLight> wanted;

    for (const ComponentLight& light : level.lights.components) {
        if (!light.castShadows) continue;
        anyCaster = true;
        if (const auto it = indices.find(light.instanceID); it != indices.end())
            wanted.push_back({light.instanceID, light.ownerID, it->second});
    }

    if (!anyCaster) {
        if (shadowSlotCapacity != 0) {
            DestroyShadowAtlas();
            ForgetShadows();
        }
        return;
    }
    if (wanted.empty()) return;

    const auto slotOf = [&](const ComponentInstanceID light) {
        for (int i = 0; i < MAX_SHADOW_LIGHTS; ++i) if (shadowSlots[i].light == light) return i;
        return -1;
    };

    // Too many: those that light something in view, then the nearest to the
    // camera, with one that has a slot counting as a bit nearer so two lights
    // don't keep swapping.
    if (static_cast<int>(wanted.size()) > MAX_SHADOW_LIGHTS) {
        const auto outOfView = [&](const ShadowLight& light) { return !LightsTheView(light); };
        const auto distance = [&](const ShadowLight& light) {
            const Vector4& at = gpuLights[light.gpuIndex].positionRange;
            const Vector3 apart = {at.x - eye.x, at.y - eye.y, at.z - eye.z};
            return (apart.x * apart.x + apart.y * apart.y + apart.z * apart.z) * (slotOf(light.light) >= 0 ? 0.7f : 1.0f);
        };
        std::ranges::stable_sort(wanted, {}, [&](const ShadowLight& light) { return std::pair(outOfView(light), distance(light)); });
        wanted.resize(MAX_SHADOW_LIGHTS);
    }

    for (ShadowSlot& slot : shadowSlots)
        if (std::ranges::find(wanted, slot.light, &ShadowLight::light) == wanted.end()) slot = {};

    int slotsNeeded = 0;
    for (ShadowLight& light : wanted) {
        light.slot = slotOf(light.light);
        if (light.slot < 0) {
            light.slot = slotOf(INVALID_COMPONENT_INSTANCE_ID);
            shadowSlots[light.slot] = {light.light, {}};
        }
        slotsNeeded = std::max(slotsNeeded, light.slot + 1);
    }

    // Room for them. It only grows, so a light being switched on and off
    // doesn't make a new atlas each time.
    const int resolution = std::clamp(level.rendererSettings.shadowResolution, MIN_SHADOW_RESOLUTION, MAX_SHADOW_RESOLUTION) & ~1;
    int capacity = std::max(shadowSlotCapacity, 1);
    while (capacity < slotsNeeded) capacity = capacity < SLOTS_PER_ROW ? capacity * 2 : capacity + SLOTS_PER_ROW;

    if (capacity != shadowSlotCapacity || resolution != shadowAtlasResolution) {
        for (ShadowSlot& slot : shadowSlots) slot.drawn.fill(0);

        const int columns = std::min(capacity, SLOTS_PER_ROW);
        const int rows = (capacity + SLOTS_PER_ROW - 1) / SLOTS_PER_ROW;
        const bool made = CreateShadowAtlas(columns * (resolution / 2) * 3, rows * resolution);

        // Kept even when it failed, so it isn't tried again every frame.
        shadowSlotCapacity = capacity;
        shadowAtlasResolution = resolution;
        shadowAtlasReady = made;
    }
    if (!shadowAtlasReady) return;

    for (ShadowLight& light : wanted) {
        GpuLight& gpu = gpuLights[light.gpuIndex];
        const ComponentLight* component = level.lights.GetInstance(light.light);

        light.sixWays = component->type == LightType::POINT || component->outerAngle > WIDEST_SPOT_SQUARE;
        const int size = light.sixWays ? resolution / 2 : resolution;

        gpu.shadowTile = {static_cast<float>(light.slot % SLOTS_PER_ROW * (resolution / 2) * 3),
                          static_cast<float>(light.slot / SLOTS_PER_ROW * resolution),
                          static_cast<float>(size), std::max(gpu.positionRange.w * NEAR_OF_RANGE, 1e-4f)};

        if (!light.sixWays) {
            const Vector3 forward = {gpu.directionOuter.x, gpu.directionOuter.y, gpu.directionOuter.z};
            const Vector3 helper = std::abs(forward.y) < 0.99f ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{1.0f, 0.0f, 0.0f};
            const Vector3 right = Vector3Math::Normalized(Cross(helper, forward));
            const float edge = 1.0f - 2.0f * SHADOW_BORDER / static_cast<float>(size);
            gpu.shadowRight = {right.x, right.y, right.z, edge / std::tan(component->outerAngle * 0.5f * Constants::DegToRad)};
        }
        shadowLights.push_back(light);
    }
}

bool RendererCore::LightsTheView(const ShadowLight& light) const {
    // A gateway may show what's behind a corner.
    if (!visibilityCulling || !gatewayOpenings.empty()) return true;

    return std::ranges::any_of(lighting.GetLight(light.light)->reached, [&](const MapQueries::FloorLayerRef& layer) {
        return layer.sector >= static_cast<int>(sectorShowsEntities.size()) || sectorShowsEntities[layer.sector];
    });
}

void RendererCore::ForgetShadows() {
    shadowSlots.fill({});
    shadowSlotCapacity = 0;
    shadowAtlasResolution = 0;
    shadowAtlasReady = false;
}

// ============================================================================
// What casts one
// ============================================================================

// Whether something `radius` big can throw a shadow in the light being drawn.
bool RendererCore::InShadowReach(const ShadowPass& pass, const ID ownerID, const Vector3& centre, const float radius) const {
    const Vector3 apart = centre - pass.position;
    const float reach = pass.range + radius;
    if (apart.x * apart.x + apart.y * apart.y + apart.z * apart.z >= reach * reach) return false;

    return std::ranges::find(pass.unshadowed, ownerID) == pass.unshadowed.end();
}

bool RendererCore::CastsShadow(const ShadowPass& pass, const ComponentModel& model, const ComponentTransform& transform,
                               ShadowCaster* caster) const {
    if (model.fileName.empty() || model.drawAsViewModel || model.shadow != ShadowMode::OUTLINE || !model.ownerEnabled || IsEntityCulled(transform))
        return false;

    // Loosely around the box it's fitted into: an animation can reach out of it.
    const float scale = std::max({std::abs(transform.scale.x), std::abs(transform.scale.y), std::abs(transform.scale.z)});
    const ShadowCaster ball = {transform.LocalToWorld(model.offset), scale * MODEL_BASE_SIZE * 1.5f, !model.pose.parts.empty() || !model.pose.bones.empty()};
    if (caster != nullptr) *caster = ball;
    return InShadowReach(pass, model.ownerID, ball.centre, ball.radius);
}

bool RendererCore::CastsShadow(const ShadowPass& pass, const ComponentSprite& sprite, const ComponentTransform& transform,
                               ShadowCaster* caster) const {
    // Its pictures' size last: finding them is most of the work.
    if (!sprite.isActive || sprite.color.w < OPAQUE_ALPHA || sprite.shadow != ShadowMode::OUTLINE || !sprite.ownerEnabled || IsEntityCulled(transform))
        return false;

    float width = 0.0f, height = 0.0f; // texels
    bool missing = false;
    for (const std::string& name : sprite.textureFileNames) {
        if (name.empty()) continue;
        const int region = GetTextureRegionIndex(name);
        if (region < 0 || region >= static_cast<int>(textureRegions.size())) {
            missing = true;
            continue;
        }
        width = std::max(width, textureRegions[region].data.z);
        height = std::max(height, textureRegions[region].data.w);
    }
    const float unitsPerTexel = 1.0f / std::max(ProjectManager::GetTexelsPerUnit(), 1e-4f);
    const float radius = std::hypot(width * std::abs(transform.scale.x) * 0.5f, height * std::abs(transform.scale.y)) * unitsPerTexel;
    const ShadowCaster ball = {transform.LocalToWorld(sprite.offset), radius, missing};
    if (caster != nullptr) *caster = ball;
    return InShadowReach(pass, sprite.ownerID, ball.centre, ball.radius);
}

// A sum per sector, so a light only adds up the sectors it reaches. A wall
// between two is in both.
void RendererCore::BuildSectorShadowPrints(const WorldVertexShader& vertexShader) {
    sectorShadowPrints.assign(LevelManager::CurrentLevel().sectors.size(), 0);

    // A solid surface looks the same whatever its texture does; one with
    // holes is its texture, wherever that is right now.
    const auto hasHoles = [&](const int region) {
        return region >= 0 && region < static_cast<int>(textureRegions.size()) && textureRegions[region].mip.z > 0.5f;
    };
    const auto addTo = [&](const int sector, const std::uint64_t print) {
        if (sector >= 0 && sector < static_cast<int>(sectorShadowPrints.size())) sectorShadowPrints[sector] += print;
    };

    for (size_t i = 0; i < gpuWallInputs.size(); ++i) {
        const GpuWallInput& wall = gpuWallInputs[i];
        if (wall.build.x < 0 && wall.build.y < 0) continue;

        Fingerprint print;
        print.Add(static_cast<std::uint32_t>(i));
        print.Add(wall.build.z);

        // The project's Vertex() may go by any of it.
        if (vertexShader.running) print.AddBytes(&wall, sizeof(wall));
        else {
            const int textures[3] = {wall.textures.x, wall.textures.y, wall.textures.z};
            print.Add(wall.info.y & 256);
            for (int slot = 0; slot < 3; ++slot) {
                print.Add(wall.color.w * wall.surfaceColor[slot].w < OPAQUE_ALPHA ? 1 : 0);
                if (!hasHoles(textures[slot])) continue;
                print.Add(textures[slot]);
                print.Add(wall.surfaceOffsetScale[slot]);
                print.Add(wall.info.w);
            }
        }

        addTo(wall.build.x, print.value);
        if (wall.build.y != wall.build.x) addTo(wall.build.y, print.value);
    }

    for (size_t i = 0; i < gpuSectors.size(); ++i) {
        const int first = static_cast<int>(gpuSectors[i].floorData.x);
        const int count = static_cast<int>(gpuSectors[i].floorData.y);

        Fingerprint print;
        for (int f = first; f < first + count && f < static_cast<int>(gpuSectorFloors.size()); ++f) {
            const GpuSectorFloor& floor = gpuSectorFloors[f];
            if (vertexShader.running) {
                print.AddBytes(&floor, sizeof(floor));
                continue;
            }

            const bool floorHoles = hasHoles(static_cast<int>(floor.textureData.x));
            const bool ceilingHoles = hasHoles(static_cast<int>(floor.textureData.y));

            print.Add((floor.floorColor.w < OPAQUE_ALPHA ? 1 : 0) | (floor.ceilingColor.w < OPAQUE_ALPHA ? 2 : 0) | (floor.info.y & 256));
            if (!floorHoles && !ceilingHoles) continue;
            if (floorHoles) print.Add(floor.textureData.x);
            if (ceilingHoles) print.Add(floor.textureData.y);
            print.Add(floor.textureOffsets);
            print.Add(floor.textureFlip);
            print.Add(floor.textureScales);
        }
        addTo(static_cast<int>(i), print.value);
    }
}

// Everything drawn into the slot of the light `pass` is about.
std::array<std::uint64_t, 6> RendererCore::ShadowFingerprint(const ShadowPass& pass, const WorldVertexShader& vertexShader) const {
    const Level& level = LevelManager::CurrentLevel();
    const SectorLighting::Light& light = *lighting.GetLight(pass.light.light);
    const GpuLight& gpu = gpuLights[pass.light.gpuIndex];

    Fingerprint all;
    all.Add(light.version); // signals from the sectors it reaches: surfaces, shapes
    all.Add(gpu.positionRange);
    all.Add(gpu.directionOuter);
    all.Add(gpu.shadowTile);
    all.Add(gpu.shadowRight);
    all.Add(static_cast<std::uint32_t>(atlasSignature));
    all.Add(static_cast<std::uint32_t>(textureRegions.size()));
    all.Add(atlasMaterialsVersion);
    all.AddBytes(&vertexShader.print, sizeof(vertexShader.print));
    for (const int sector : pass.sectors) all.AddBytes(&sectorShadowPrints[sector], sizeof(sectorShadowPrints[sector]));

    std::array<Fingerprint, 6> prints;
    prints.fill(all);

    // Into every direction it may show in. Vertex() can move it anywhere.
    const auto add = [&](const Fingerprint& one, const ShadowCaster& caster) {
        const std::uint8_t directions =
            !pass.light.sixWays || caster.unbounded || vertexShader.running ? 0b111111
                                                                           : DirectionsShowing(caster.centre - pass.position, caster.radius, gpu.shadowTile.z);
        for (int i = 0; i < 6; ++i)
            if ((directions >> i & 1) != 0) prints[i].AddBytes(&one.value, sizeof(one.value));
    };

    // `turns` false: a sprite that always faces the light, whichever way its entity does.
    const auto addTransform = [&](Fingerprint& print, const ComponentTransform& transform, const Vector3& offset, const bool turns) {
        print.Add(transform.LocalToWorld(offset));
        if (turns) print.Add(transform.rotation);
        print.Add(transform.scale);
        const Entity* owner = level.GetEntity(transform.ownerID);
        print.Add(owner != nullptr && owner->HasFlag(Entity::EntityFlag::MASK_ONLY) ? 1 : 0);
        if (vertexShader.running) print.Add(owner != nullptr ? owner->state : 0);
    };

    ShadowCaster caster;
    for (const ComponentSprite& sprite : level.sprites.components) {
        const ComponentTransform* transform = level.transforms.Get(sprite.ownerID);
        if (transform == nullptr || !CastsShadow(pass, sprite, *transform, &caster)) continue;

        Fingerprint print;
        print.Add(static_cast<std::uint32_t>(sprite.instanceID));
        addTransform(print, *transform, sprite.offset, vertexShader.running || sprite.isStatic || sprite.sideCount != SIDECOUNT_SINGLE);
        print.Add(static_cast<int>(sprite.sideCount) | (sprite.isStatic ? 256 : 0));
        for (const std::string& name : sprite.textureFileNames) print.Add(name.empty() ? -1 : GetTextureRegionIndex(name));
        if (vertexShader.running) print.Add(sprite.color);
        add(print, caster);
    }

    for (const ComponentModel& model : level.models.components) {
        const ComponentTransform* transform = level.transforms.Get(model.ownerID);
        if (transform == nullptr || !CastsShadow(pass, model, *transform, &caster)) continue;

        Fingerprint print;
        print.Add(static_cast<std::uint32_t>(model.instanceID));
        addTransform(print, *transform, model.offset, true);
        print.Add(model.fileName);
        print.AddBytes(model.pose.parts.data(), model.pose.parts.size() * sizeof(ModelPartPose));
        print.AddBytes(model.pose.bones.data(), model.pose.bones.size() * sizeof(ModelBone));
        if (vertexShader.running) {
            print.Add(model.color.x);
            print.Add(model.color.y);
            print.Add(model.color.z);
            if (transform->sectorIndex >= 0 && transform->sectorIndex < static_cast<int>(level.sectors.size()))
                print.Add(level.sectors[transform->sectorIndex].light);
        }
        add(print, caster);
    }

    std::array<std::uint64_t, 6> values;
    for (int i = 0; i < 6; ++i) values[i] = prints[i].value | 1; // 0 = never drawn
    return values;
}

// ============================================================================
// Drawing them
// ============================================================================

bool RendererCore::DrawShadows() {
    lastShadowRedraws = 0;
    lastShadowViews = 0;
    if (shadowLights.empty()) return false;

    ZoneScopedN("Shadows");
    ProfileZone("shadows");

    const Level& level = LevelManager::CurrentLevel();

    const WorldVertexShader vertexShader = FrameVertexShader();
    BuildSectorShadowPrints(vertexShader);

    // Put back after: this frame's view was already worked out. Lights only
    // out of its sight wait, unless a gateway may show them.
    std::array<bool, MAX_SHADOW_LIGHTS> inView{};
    for (size_t i = 0; i < shadowLights.size(); ++i) inView[i] = LightsTheView(shadowLights[i]);

    const bool viewCulls = visibilityCulling;
    const std::vector<uint8_t> viewVisible = std::move(sectorVisible);
    const std::vector<uint8_t> viewShowsEntities = std::move(sectorShowsEntities);

    visibilityCulling = true;

    for (size_t i = 0; i < shadowLights.size(); ++i) {
        if (!inView[i]) continue;
        const ShadowLight& shadowLight = shadowLights[i];
        const SectorLighting::Light* light = lighting.GetLight(shadowLight.light);

        ShadowPass pass;
        pass.light = shadowLight;
        pass.position = light->position;
        pass.range = light->range;

        // A torch would stand in its own light, and so would whoever carries it.
        for (ID id = shadowLight.owner; id != INVALID_ENTITY_ID && pass.unshadowed.size() < 64;) {
            pass.unshadowed.push_back(id);
            const Entity* entity = level.GetEntity(id);
            id = entity != nullptr ? entity->parentID : INVALID_ENTITY_ID;
        }

        // Only what the light reaches. An entity can stick out of the sector it's in.
        sectorVisible.assign(level.sectors.size(), 0);
        sectorShowsEntities.assign(level.sectors.size(), 0);
        for (const MapQueries::FloorLayerRef& layer : light->reached) {
            if (sectorVisible[layer.sector]) continue;
            sectorVisible[layer.sector] = 1;
            pass.sectors.push_back(layer.sector);
            sectorShowsEntities[layer.sector] = 1;
            for (const Sector* neighbour : level.sectors[layer.sector].neighbors)
                if (neighbour != nullptr) sectorShowsEntities[static_cast<size_t>(neighbour - level.sectors.data())] = 1;
        }

        ShadowSlot& slot = shadowSlots[shadowLight.slot];
        const std::array<std::uint64_t, 6> prints = ShadowFingerprint(pass, vertexShader);

        // Only the directions that would look different.
        std::array<bool, 6> draws{};
        bool any = false;
        for (int view = 0; view < (shadowLight.sixWays ? 6 : 1); ++view)
            any |= draws[view] = prints[view] != slot.drawn[view] || vertexShader.usesClock;
        if (!any) continue;

        if (lastShadowRedraws++ == 0) BeginShadows();

        shadowPass = &pass;
        shadowCasterLoading = false;
        BuildShadowSprites();
        BuildShadowViews(shadowLight);

        size_t kept = 0;
        for (size_t view = 0; view < shadowViews.size(); ++view)
            if (draws[view]) shadowViews[kept++] = shadowViews[view];
        shadowViews.resize(kept);
        lastShadowViews += static_cast<int>(kept);

        DrawShadowViews(shadowViews, pass.position);
        shadowPass = nullptr;

        // A model still being read joins in once it's there.
        for (int view = 0; view < 6; ++view)
            if (draws[view]) slot.drawn[view] = shadowCasterLoading ? 0 : prints[view];
    }

    visibilityCulling = viewCulls;
    sectorVisible = viewVisible;
    sectorShowsEntities = viewShowsEntities;

    if (lastShadowRedraws == 0) return false;
    EndShadows();
    return true;
}

void RendererCore::BuildShadowViews(const ShadowLight& light) {
    const GpuLight& gpu = gpuLights[light.gpuIndex];
    const Vector3 eye = {gpu.positionRange.x, gpu.positionRange.y, gpu.positionRange.z};
    const int x = static_cast<int>(gpu.shadowTile.x);
    const int y = static_cast<int>(gpu.shadowTile.y);
    const int size = static_cast<int>(gpu.shadowTile.z);

    shadowViews.clear();

    if (!light.sixWays) {
        const Vector3 forward = {gpu.directionOuter.x, gpu.directionOuter.y, gpu.directionOuter.z};
        const Vector3 right = {gpu.shadowRight.x, gpu.shadowRight.y, gpu.shadowRight.z};
        shadowViews.push_back({ViewOf(eye, right, Cross(forward, right), forward), ProjectionOf(gpu.shadowRight.w, gpu.shadowTile.w), x, y, size});
        return;
    }

    // +x, -x, +y, -y, +z, -z, as LightShadow in Rendering.fs.glsl.
    const float scale = 1.0f - 2.0f * SHADOW_BORDER / static_cast<float>(size);
    for (int face = 0; face < 6; ++face) {
        const float sign = face % 2 == 0 ? 1.0f : -1.0f;
        const Vector3 forward = {face / 2 == 0 ? sign : 0.0f, face / 2 == 1 ? sign : 0.0f, face / 2 == 2 ? sign : 0.0f};
        const Vector3 up = face / 2 == 1 ? Vector3{0.0f, 0.0f, 1.0f} : Vector3{0.0f, 1.0f, 0.0f};
        shadowViews.push_back({ViewOf(eye, Cross(up, forward), up, forward), ProjectionOf(scale, gpu.shadowTile.w),
                               x + face % 3 * size, y + face / 3 * size, size});
    }
}
