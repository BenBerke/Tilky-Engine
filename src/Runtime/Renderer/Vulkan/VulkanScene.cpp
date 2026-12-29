// The 3D view, as the OpenGL renderer draws it (OpenGLUpdate.cpp,
// OpenGLGateway.cpp, OpenGLBackground.cpp, OpenGLUI.cpp, OpenGLMapBuild.cpp)
// line for line, through Vulkan.hpp's GL-like state.
//
// Compiled per executable (TILKY_VARIANT_SOURCES): the editor overlays are
// left out of the game.

#include "Headers/Runtime/Renderer/Vulkan/Vulkan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include <spdlog/spdlog.h>

#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"
#include "Headers/UISystem.hpp"
#include "tracy/Tracy.hpp"

using namespace VulkanInternal;
using namespace RendererGpu;
using namespace RendererGpu::GatewayMath;

namespace {
    // Matches SKY_NONE in Background.fs.glsl.
    constexpr int SKY_NONE = -1;

    constexpr std::array<const char*, SKY_FACE_COUNT> FACE_UNIFORMS = {
        "faceRight", "faceLeft", "faceUp", "faceDown", "faceFront", "faceBack"
    };

    constexpr int BINDING_WALLS = 0;
    constexpr int BINDING_FLATS = 1;
    constexpr int BINDING_SPRITES = 2;
    constexpr int BINDING_MODELS = 3;
    constexpr int BINDING_SECTORS = 4;
    constexpr int BINDING_TEXTURE_REGIONS = 5;
    constexpr int BINDING_COLLIDERS = 6;
    constexpr int BINDING_SECTOR_FLOORS = 7;
    constexpr int BINDING_ENTITY_MARKERS = 8;
    constexpr int BINDING_EDITOR_GIZMOS = 9;
    constexpr int BINDING_WALL_SEEN = 13; // Rendering/WallSeen.fs.glsl
}

// ============================================================================
// Programs and the map
// ============================================================================

bool Vulkan::InitScenePrograms() {
    using ModelLoader::ModelVertex;
    baseProjectionProgram = LoadProgram("Rendering", "Rendering/Rendering.vs.glsl", "Rendering/Rendering.fs.glsl", nullptr,
                                    {{0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, position))},
                                     {1, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, normal))},
                                     {2, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, uv))}});
    backgroundProgram = LoadProgram("Background", "Background/Background.vs.glsl", "Background/Background.fs.glsl",
                                    nullptr, {});
    uiProgram = LoadProgram("UI", "UI/UI.vs.glsl", "UI/UI.fs.glsl", nullptr,
                            {{0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, VK_FORMAT_R32G32_SFLOAT, 8}});
    textProgram = LoadProgram("Glyph", "Glyph/glyph.vs.glsl", "Glyph/glyph.fs.glsl", nullptr,
                              {{0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}});

    projectionProgram = baseProjectionProgram.get();

    if (projectionProgram == nullptr || backgroundProgram == nullptr || uiProgram == nullptr || textProgram == nullptr) {
        spdlog::critical("Vulkan: the renderer's shaders could not be made");
        return false;
    }

    // The UI quad, as OpenGLInit.cpp's InitUI.
    constexpr float vertices[] = {
         0.5f,  0.5f, 1.0f, 0.0f,
         0.5f, -0.5f, 1.0f, 1.0f,
        -0.5f, -0.5f, 0.0f, 1.0f,
        -0.5f,  0.5f, 0.0f, 0.0f
    };
    constexpr uint32_t indices[] = {0, 1, 3, 1, 2, 3};

    if (!CreateBuffer(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true, uiQuadVertices) ||
        !CreateBuffer(sizeof(indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true, uiQuadIndices))
        return false;
    std::memcpy(uiQuadVertices.mapped, vertices, sizeof(vertices));
    std::memcpy(uiQuadIndices.mapped, indices, sizeof(indices));

    return true;
}

void Vulkan::UploadFlatTriangles() {
    DeferDestroyBuffer(flatBuffer);

    const size_t bytes = flatTriangles.size() * sizeof(GpuFlatTriangle);
    if (bytes == 0) return;

    if (CreateBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true, flatBuffer))
        std::memcpy(flatBuffer.mapped, flatTriangles.data(), bytes);
}

void Vulkan::RefreshFlatTrianglesIfLayoutChanged() {
    if (!mapCreated || !FlatLayoutChanged()) return;

    BuildFlatTrianglesFromSectors();
    UploadFlatTriangles();
}

bool Vulkan::CreateMap() {
    spdlog::info("Creating Vulkan renderer map data");

    // Another level: seen flags still on their way belong to the old one.
    ++wallSeenGeneration;
    ForgetWallBuild();

    LevelManager::TriangulateCurrentLevelSectors();

    BuildFlatTrianglesFromSectors();
    UploadFlatTriangles();
    mapCreated = true;

    spdlog::info("Built Vulkan map GPU data. Walls: {}, flat triangles: {}", LevelManager::CurrentLevel().walls.size(), flatTriangles.size());
    return true;
}

void Vulkan::ReloadMap() {
    spdlog::info("Reloading Vulkan renderer map data");

    ++wallSeenGeneration;
    ForgetWallBuild();

    LevelManager::TriangulateCurrentLevelSectors();

    // Walls store atlas region indices, so the atlas comes first. They're
    // built on the GPU every frame (BuildWallsOnGpu), nothing to bake here.
    RefreshTexturesFromLevel();

    BuildFlatTrianglesFromSectors();
    UploadFlatTriangles();

    spdlog::info("Reloaded Vulkan map GPU data. Walls: {}, flat triangles: {}", LevelManager::CurrentLevel().walls.size(), flatTriangles.size());
}

// ============================================================================
// The scene
// ============================================================================

void Vulkan::DrawFlats() {
    const auto draw = [this](const int first, const int count) {
        SetInt("uFlatInstanceOffset", first);
        Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3, static_cast<uint32_t>(count));
    };

    if (!visibilityCulling || flatSectorRanges.size() != sectorVisible.size()) {
        draw(0, flatTriangleCount);
        return;
    }

    int runFirst = 0;
    int runCount = 0;

    const auto flush = [&] {
        if (runCount <= 0) return;
        draw(runFirst, runCount);
        runCount = 0;
    };

    for (size_t index = 0; index < flatSectorRanges.size(); ++index) {
        const FlatSectorRange& range = flatSectorRanges[index];

        if (!sectorVisible[index] || range.count <= 0) continue;

        if (runCount > 0 && runFirst + runCount == range.first) runCount += range.count;
        else {
            flush();
            runFirst = range.first;
            runCount = range.count;
        }
    }

    flush();
}

void Vulkan::SetSceneCamera(const ComponentCamera& camera, const Vector3& eye) {
    SetMat4RowMajor("uView", camera.view.Data());
    SetMat4RowMajor("uProjection", camera.projection.Data());

    // Distance lighting and which way sprites face are measured from here.
    SetVec3("uCameraWorldPos", eye.x, eye.y, eye.z);

    // Sky surfaces' Cylinder rows follow the field of view, as the background's.
    SetFloat("uTanHalfFovY", std::tan(CameraSystem::DrawnFov(camera) * Constants::DegToRad * 0.5f));
}

void Vulkan::UseAtlasSampling(const TextureUse use) {
    const size_t index = static_cast<size_t>(use);
    const Vector4 mip = AtlasMipSettings(levelSamplings[index]);

    SetTexture("uAtlas", atlas.image != VK_NULL_HANDLE ? &atlas : nullptr, SAMPLER_WALLS + static_cast<uint32_t>(index));
    SetVec4("uAtlasMip", mip.x, mip.y, mip.z, mip.w);
}

void Vulkan::SetupSceneShader(const Level& level, const ComponentCamera& camera, const Vector3& eye) {
    ZoneScopedN("Shader Setup");

    // The engine's program, or the vertex shader's for this view.
    SelectWorldProgram();
    UseProgram(projectionProgram);

    SetSceneCamera(camera, eye);
    SetVertexShaderUniforms();

    // Not a view through a gateway (that one sets its plane after this).
    SetVec4("uClipPlane", 0.0f, 0.0f, 0.0f, 1.0f);

    SetInt("uTextureCount", static_cast<int>(textureRegions.size()));
    SetFloat("uTexelsPerUnit", ProjectManager::GetTexelsPerUnit());

    BindStorage(BINDING_TEXTURE_REGIONS, textureRegionBuffer.address);

    SetInt("uFullbright", fullbright ? 1 : 0);
    SetInt("uNoBackfaceCulling", DrawnBackfaces(level.rendererSettings));

    // The fade needs End above Start, whatever the sliders say mid-drag.
    const RendererSettings& renderer = level.rendererSettings;
    SetFloat("uDistanceLightStart", renderer.distanceLightStart);
    SetFloat("uDistanceLightEnd", std::max(renderer.distanceLightEnd, renderer.distanceLightStart + 1.0f));
    SetFloat("uDistanceLightDarkest", renderer.distanceLightDarkest);
    SetFloat("uWallEdgeShading", renderer.wallEdgeShading);

    SetInt("uLightListCount", lightListCount);
    SetInt("uLightSteps", renderer.lightSteps);
    SetInt("uShadowHard", renderer.shadowEdges == ShadowEdges::HARD ? 1 : 0);
    SetTexture("uShadowAtlas", shadowAtlas.image != VK_NULL_HANDLE ? &shadowAtlas : nullptr, SAMPLER_NEAREST_CLAMP);
    BindStorage(LIGHT_BINDING, lightAddress);
    BindStorage(LIGHT_LIST_BINDING, lightListAddress);

    SetVec2("uViewportSize", static_cast<float>(screenWidth), static_cast<float>(screenHeight));
}

void Vulkan::DrawSceneGeometry() {
    // The world writes the shader mask (when a post shader reads it).
    SetMaskWrites(true);

    {
        ZoneScopedN("Draw Flats");
        ProfileZone("flats");

        BindStorage(BINDING_FLATS, flatBuffer.address);

        state.blend = true;
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;
        SetInt("renderMode", RENDER_FLAT);
        UseAtlasSampling(TextureUse::Flats);

        DrawFlats();
    }

    {
        ZoneScopedN("Draw Walls");
        ProfileZone("walls");

        // Walls can't be backface culled: they're seen from both sides. The
        // pieces were built on the GPU this frame (BuildWallsOnGpu); each
        // view drops the ones its culling hides.
        SetWallCulling();

        state.blend = true;
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;
        SetInt("renderMode", RENDER_WALL);
        UseAtlasSampling(TextureUse::Walls);
        DrawWallPieces();
        state.blend = false;
    }

    {
        ZoneScopedN("Build GPU Models");
        ProfileZone("models");

        // Opaque geometry: drawn before sprites so their alpha blends over models.
        BuildGpuModels();

        state.blend = true;
        state.blendFunc = Blend::Alpha;
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;

        DrawGpuModels();
        state.blend = false;
    }

    {
        ZoneScopedN("Build GPU Sprites");
        ProfileZone("sprites");

        BuildGpuSprites();
        BindStorage(BINDING_SPRITES, UploadFrame(gpuSprites.data(), gpuSprites.size() * sizeof(GpuSprite)));

        state.blend = true;
        state.blendFunc = Blend::Alpha;
        state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
        state.depthWrite = true;

        SetInt("renderMode", RENDER_SPRITE);
        UseAtlasSampling(TextureUse::Sprites);
        Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 4, static_cast<uint32_t>(spriteCount));
        state.blend = false;
    }

    DrawMaskOnlyPass();
    SetMaskWrites(false);
}

void Vulkan::SwapPostViewModelDepth() {
    VkCommandBuffer commands = Commands();
    EndRendering();
    std::swap(postScene.depth, postWork.depth);

    // The next rendering loads what the last one drew, in the same layouts:
    // Transition would do nothing.
    const auto wait = [&](const Image& image) {
        if (image.layout != VK_IMAGE_LAYOUT_UNDEFINED) Transition(commands, image.image, image.aspect, image.layout, image.layout);
    };
    wait(postScene.color);
    wait(postScene.depth);
    if (postScene.mask != nullptr) wait(*postScene.mask);
}

void Vulkan::DrawViewModels(const Level& level, const ComponentCamera& camera, const Vector3& eye) {
    if (!PrepareViewModels(camera, eye)) return;

    ZoneScopedN("Draw View Models");
    ProfileZone("models");

    if (!postFramePrograms.empty()) SwapPostViewModelDepth();
    ClearDepth(true);

    SetupSceneShader(level, CameraSystem::ViewModelCamera(camera), eye);

    drawingViewModels = true;
    BuildGpuModels();
    drawingViewModels = false;

    SetMaskWrites(true);
    state.stencilTest = true;
    state.stencilWriteMask = 0xFF;
    state.stencilCompare = VK_COMPARE_OP_ALWAYS;
    state.stencilReference = 1;
    state.stencilCompareMask = 0xFF;
    state.stencilFail = state.stencilDepthFail = VK_STENCIL_OP_KEEP;
    state.stencilPass = VK_STENCIL_OP_REPLACE;

    state.depthTest = true;
    state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_GREATER;
    state.blend = true;
    state.blendFunc = Blend::Alpha;
    DrawGpuModels();

    // Draw Only To Mask ones, as DrawMaskOnlyPass does the world's.
    if (maskFrameActive && maskOnlyIn[static_cast<int>(MaskSource::Models)]) {
        SetInt("uMaskPass", 1);
        SetInt("uMaskGhost", 0);
        state.depthWrite = false;
        state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
        DrawGpuModels();
        SetInt("uMaskPass", 0);
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;
    }

    state.blend = false;
    state.stencilPass = VK_STENCIL_OP_KEEP;
    state.stencilTest = false;
    SetMaskWrites(false);
    SetSceneCamera(camera, eye);

    viewModelsDrawn = true;
}

void Vulkan::TestViewModelStencil(const bool on) {
    state.stencilTest = on;
    if (!on) return;
    state.stencilCompare = VK_COMPARE_OP_EQUAL;
    state.stencilReference = 0;
    state.stencilCompareMask = 0xFF;
    state.stencilFail = state.stencilDepthFail = state.stencilPass = VK_STENCIL_OP_KEEP;
}

void Vulkan::DrawMaskOnlyPass() {
    // Draw Only To Mask objects: left out above, drawn last without writing
    // depth, so they hide nothing behind them. Without a post shader reading
    // the mask they're only shown in the editor's view, faded.
    const bool ghost = !maskFrameActive;
    if (!AnyMaskOnly() || (ghost && !useEditorCamera)) return;

    ZoneScopedN("Draw Only To Mask");
    ProfileZone("shader_mask");

    SetInt("uMaskPass", 1);
    SetInt("uMaskGhost", ghost ? 1 : 0);

    state.blend = true;
    state.blendFunc = Blend::Alpha;
    state.depthWrite = false;
    state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;

    SetInt("renderMode", RENDER_FLAT);
    UseAtlasSampling(TextureUse::Flats);
    DrawFlats();

    SetInt("renderMode", RENDER_WALL);
    UseAtlasSampling(TextureUse::Walls);
    DrawWallPieces();

    DrawGpuModels();

    SetInt("renderMode", RENDER_SPRITE);
    UseAtlasSampling(TextureUse::Sprites);
    Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 4, static_cast<uint32_t>(spriteCount));

    SetInt("uMaskPass", 0);
    state.blend = false;
    state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_GREATER;
}

// ============================================================================
// Automap seen pass (as OpenGLUpdate.cpp's)
// ============================================================================

bool Vulkan::InitWallSeenPass() {
    if (wallSeenInitTried) return wallSeenProgram != nullptr;
    wallSeenInitTried = true;

    if (!fragmentStoresSupported) {
        spdlog::warn("Vulkan: the GPU can't write from fragment shaders; the automap counts walls as seen when their sector is in view");
        return false;
    }

    using ModelLoader::ModelVertex;
    wallSeenProgram = LoadProgram("WallSeen", "Rendering/Rendering.vs.glsl", "Rendering/WallSeen.fs.glsl", "WALL_SEEN_PASS",
                                  {{0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, position))},
                                   {1, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, normal))},
                                   {2, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, uv))}});

    if (wallSeenProgram == nullptr)
        spdlog::warn("Vulkan: the automap's seen pass shader didn't build; walls count as seen when their sector is in view");

    return wallSeenProgram != nullptr;
}

void Vulkan::CollectWallSeenPass() {
    // Opening the frame waited for this slot's last submission.
    Commands();

    WallSeenSlot& slot = wallSeenSlots[frameIndex];
    if (!slot.inFlight) return;
    slot.inFlight = false;

    InvalidateBuffer(slot.buffer);
    const size_t count = std::min<size_t>(slot.pass.wallCount, slot.buffer.size / sizeof(std::uint32_t));
    ApplyWallSeenFlags(static_cast<const std::uint32_t*>(slot.buffer.mapped), count, slot.pass);
}

void Vulkan::DrawWallSeenPass(const ComponentCamera& camera, const Vector3& eye) {
    WallSeenSlot& slot = wallSeenSlots[frameIndex];
    if (slot.inFlight || builtWallCount == 0) return;

    if (!InitWallSeenPass()) {
        MarkVisibleWallsSeen();
        return;
    }

    // One flag per level wall (the pieces carry their wall's index).
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(builtWallCount) * sizeof(std::uint32_t);

    if (slot.buffer.buffer == VK_NULL_HANDLE || slot.buffer.size < bytes) {
        const VkDeviceSize size = std::max<VkDeviceSize>(bytes, slot.buffer.size * 2);
        DeferDestroyBuffer(slot.buffer);
        if (!CreateBuffer(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true, slot.buffer, true)) {
            MarkVisibleWallsSeen();
            return;
        }
    }

    std::memset(slot.buffer.mapped, 0, static_cast<size_t>(bytes));
    FlushBuffer(slot.buffer);

    // The walls the main view just drew are still bound (BINDING_WALLS).
    // A vertex shader moved them: the pass moves them the same way, so they
    // meet their own depth.
    Program* hookSeen = FrameWallSeenProgram();
    UseProgram(hookSeen != nullptr ? hookSeen : wallSeenProgram.get());
    if (hookSeen != nullptr) SetVertexShaderUniforms();
    SetSceneCamera(camera, eye);
    SetVec4("uClipPlane", 0.0f, 0.0f, 0.0f, 1.0f);
    SetInt("uTextureCount", static_cast<int>(textureRegions.size()));
    SetFloat("uTexelsPerUnit", ProjectManager::GetTexelsPerUnit());
    SetInt("renderMode", RENDER_WALL);
    SetInt("uNoBackfaceCulling", DrawnBackfaces(LevelManager::CurrentLevel().rendererSettings));
    SetWallCulling();
    BindStorage(BINDING_WALL_SEEN, slot.buffer.address);

    // Nothing written: depth tested only (reverse Z), nudged towards the
    // camera so a wall passes over its own depth.
    const DrawState saved = state;
    state.colorMask = 0;
    state.blend = false;
    state.depthTest = true;
    state.depthWrite = false;
    state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
    state.polygonOffset = true;

    DrawWallPieces();

    state = saved;
    BindStorage(BINDING_WALL_SEEN, 0);
    UseProgram(projectionProgram);

    slot.pass.wallCount = builtWallCount;
    slot.pass.generation = wallSeenGeneration;
    slot.inFlight = true;
    wallSeenRecorded = true;
}

void Vulkan::DrawNoCameraScreen() {
    if (!UpdateScreenSize()) return;

    SetViewport(screenWidth, screenHeight);
    ClearColor({0.0f, 0.0f, 0.0f, 1.0f});

    // The default font, centred, at a size that follows the window's height.
    const std::string& text = Localisation::Get("screen.no_active_camera");
    const float pixelSize = std::max(16.0f, static_cast<float>(screenHeight) * 0.05f);
    const FontMetrics metrics = GetFontMetrics("", pixelSize);
    const float width = MeasureTextLine("", pixelSize, text);

    const Vector2 baseline = {
        (static_cast<float>(screenWidth) - width) * 0.5f,
        (static_cast<float>(screenHeight) - metrics.lineHeight) * 0.5f + metrics.ascender
    };

    DrawTextLine("", pixelSize, text, baseline, {1.0f, 1.0f, 1.0f, 1.0f});
}

void Vulkan::Update(const bool renderDebug, const bool renderUI) {
    // Textures last frame found missing from the atlas (exported games).
    ServiceLateTextures();

    Level& level = LevelManager::CurrentLevel();

    ComponentCamera* camera = nullptr;
    ComponentTransform* cameraTransform = nullptr;

    switch (ResolveFrameCamera(level, camera, cameraTransform)) {
        case FrameCamera::Failed: return;
        case FrameCamera::NoCamera:
            DrawNoCameraScreen();
            return;
        case FrameCamera::Ready: break;
    }

    if (!UpdateScreenSize()) return;

    SetViewport(screenWidth, screenHeight);

    if (screenHeight > 0) [[likely]] camera->aspectRatio = static_cast<float>(screenWidth) / static_cast<float>(screenHeight);

    const ComponentTransform renderCameraTransform = ComputeRenderCameraTransform(level, *camera, *cameraTransform);

    CameraSystem::RebuildCameraMatrices(renderCameraTransform, *camera);

#ifndef TILKY_STANDALONE
    const bool drawUI = renderUI;
#else
    // The game always draws its UI.
    (void)renderUI;
    constexpr bool drawUI = true;
#endif

    // With post shaders on, everything up to them draws offscreen.
    const bool postShaders = BeginPostFrame();

    // This frame's gateways.
    gatewayOpenings.clear();
    if (Gateways::AnyLinked(level)) Gateways::Collect(level, gatewayOpenings);

    {
        ZoneScopedN("Visible Sectors");

        visibilityCulling = false;
        if (!useEditorCamera) UpdateVisibleSectors(level, *camera, renderCameraTransform);
    }

    // Everything the camera sees directly is stencil 0; each view through a
    // gateway draws only where its opening marked the stencil.
    const bool drawGateways = !gatewayOpenings.empty();

    if (drawGateways) {
        state.stencilTest = true;
        state.stencilWriteMask = 0xFF;
        state.stencilCompare = VK_COMPARE_OP_EQUAL;
        state.stencilReference = 0;
        state.stencilCompareMask = 0xFF;
        state.stencilFail = state.stencilDepthFail = state.stencilPass = VK_STENCIL_OP_KEEP;
    }

    {
        ZoneScopedN("Background");
        ProfileZone("sky");
        DrawBackground(*camera, level.sky);
    }

    {
        ZoneScopedN("Lights");
        ProfileZone("lights");
        BuildGpuLights(renderCameraTransform.position);
        lightAddress = gpuLights.empty() ? 0 : UploadFrame(gpuLights.data(), gpuLights.size() * sizeof(GpuLight));
        lightListAddress = gpuLights.empty() ? 0 : UploadFrame(gpuLightLists.data(), gpuLightLists.size() * sizeof(gpuLightLists[0]));
        BuildUILights(level, *camera, renderCameraTransform);
    }

    {
        ZoneScopedN("Upload GPU Sectors");
        ProfileZone("flats");

        // Floor data is the same in every view, so it is uploaded once.
        BuildGpuSectors();
        BindStorage(BINDING_SECTORS, UploadFrame(gpuSectors.data(), gpuSectors.size() * sizeof(GpuSector)));
        BindStorage(BINDING_SECTOR_FLOORS, UploadFrame(gpuSectorFloors.data(), gpuSectorFloors.size() * sizeof(GpuSectorFloor)));
        RefreshFlatTrianglesIfLayoutChanged();
    }

    // Every view this frame (gateways too) draws these pieces.
    {
        ProfileZone("walls");
        BuildWallsOnGpu();
    }

    SetupSceneShader(level, *camera, renderCameraTransform.position);
    if (DrawShadows()) SetupSceneShader(level, *camera, renderCameraTransform.position);
    DrawSceneGeometry();

    {
        ProfileZone("automap");
        CollectWallSeenPass();
    }
    if (WantsWallSeenPass()) {
        ZoneScopedN("Wall Seen Pass");
        ProfileZone("automap");
        DrawWallSeenPass(*camera, renderCameraTransform.position);
    }

    if (drawGateways) {
        ZoneScopedN("Gateways");
        ProfileZone("gateways");

        // Put back after: the editor overlays below are of this view.
        const bool culling = visibilityCulling;
        const std::vector<uint8_t> visible = sectorVisible;
        const std::vector<uint8_t> showsEntities = sectorShowsEntities;

        GatewayView view;
        view.camera = *camera;
        view.eye = renderCameraTransform.position;
        view.scissor[2] = screenWidth;
        view.scissor[3] = screenHeight;

        int passesLeft = MAX_GATEWAY_VIEWS;
        DrawGatewayViews(level, view, 0, passesLeft);

        visibilityCulling = culling;
        sectorVisible = visible;
        sectorShowsEntities = showsEntities;

        state.stencilTest = false;
        state.scissorTest = false;
        state.clipDistance = false;
        state.colorMask = 0xF;

        UseProgram(projectionProgram);
        SetSceneCamera(*camera, renderCameraTransform.position);
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;
    }

    if (postShaders) {
        DrawViewModels(level, *camera, renderCameraTransform.position);

        // UI ticked "Affected by Post Shaders" goes under them with the world.
        if (drawUI) DrawLevelUI(level, nullptr, static_cast<int>(UIPass::AffectedByPostShaders));

        // The world's depth back, for the shaders and the editor's overlays.
        if (viewModelsDrawn) SwapPostViewModelDepth();

        ProfileZone("post_shaders");
        RunPostShaders(*camera, renderCameraTransform.position);
    }

#ifndef TILKY_STANDALONE
    {
        ZoneScopedN("Build Colliders");

        // Turning entity markers off hides the collider outlines too.
        if (renderDebug && entityMarkers != EntityMarkers::Off) {
            BuildGpuColliders();
            BindStorage(BINDING_COLLIDERS, UploadFrame(gpuColliders.data(), gpuColliders.size() * sizeof(GpuCollider)));

            if (colliderCount > 0) {
                state.depthWrite = true;
                state.depthTest = true;

                SetInt("renderMode", RENDER_COLLIDER);
                Draw(VK_PRIMITIVE_TOPOLOGY_LINE_LIST, static_cast<uint32_t>(colliderCount * COLLIDER_VERTICES_PER_COLLIDER));
                Draw(VK_PRIMITIVE_TOPOLOGY_LINE_LIST, static_cast<uint32_t>(colliderCount * COLLIDER_VERTICES_PER_COLLIDER));
            }
        }
    }

    if (entityMarkers != EntityMarkers::Off) {
        ZoneScopedN("Editor Gizmos");

        // Not for the camera being looked through: its gizmos sit at the eye.
        BuildGpuEditorGizmos(useEditorCamera ? INVALID_ENTITY_ID : camera->ownerID, renderCameraTransform, *camera);
        BindStorage(BINDING_EDITOR_GIZMOS,
                    UploadFrame(gpuEditorGizmos.data(), gpuEditorGizmos.size() * sizeof(GpuEditorGizmo)));

        if (!gpuEditorGizmos.empty()) {
            // They write depth so an arrow's own faces sort. Always mode
            // shows them through walls by dropping the scene's depth first;
            // nothing after this pass reads it.
            if (entityMarkers == EntityMarkers::Always) {
                state.depthWrite = true;
                ClearDepth();
            }

            state.depthTest = true;
            state.depthWrite = true;
            state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;

            SetInt("renderMode", RENDER_EDITOR_GIZMO);
            SetVec3("uGizmoEye", editorGizmoEye.x, editorGizmoEye.y, editorGizmoEye.z);
            SetVec3("uGizmoForward", editorGizmoForward.x, editorGizmoForward.y, editorGizmoForward.z);
            SetFloat("uGizmoWorldPerPixel", editorGizmoWorldPerPixel);

            // The shader makes each one's triangles: arrows, then frustum edges.
            SetInt("uGizmoKind", 0);
            SetInt("uGizmoFirst", 0);
            if (editorGizmoArrowCount > 0)
                Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, static_cast<uint32_t>(editorGizmoArrowCount * EDITOR_GIZMO_ARROW_VERTICES));

            SetInt("uGizmoKind", 1);
            SetInt("uGizmoFirst", editorGizmoArrowCount);
            if (editorGizmoBeamCount > 0)
                Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, static_cast<uint32_t>(editorGizmoBeamCount * EDITOR_GIZMO_BEAM_VERTICES));
        }
    }

    if (entityMarkers != EntityMarkers::Off) {
        ZoneScopedN("Entity Markers");

        BuildGpuEntityMarkers();
        BindStorage(BINDING_ENTITY_MARKERS, UploadFrame(gpuEntityMarkers.data(), gpuEntityMarkers.size() * sizeof(Vector4)));

        if (entityMarkerCount > 0) {
            state.blend = true;
            state.blendFunc = Blend::Alpha;
            state.depthWrite = false;

            if (entityMarkers == EntityMarkers::Always) state.depthTest = false;
            else state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;

            SetInt("renderMode", RENDER_ENTITY_MARKER);
            Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, static_cast<uint32_t>(entityMarkerCount * VERTICES_PER_ENTITY_MARKER));

            state.depthTest = true;
            state.depthWrite = true;
            state.blend = false;
        }
    }

#else
    (void)renderDebug;
#endif
    // Last before the UI: they take over the depth buffer.
    if (!postShaders) DrawViewModels(level, *camera, renderCameraTransform.position);
    else if (viewModelsDrawn) SwapPostViewModelDepth();

    if (drawUI) DrawLevelUI(level, automapFrame, static_cast<int>(postShaders ? UIPass::NotAffectedByPostShaders : UIPass::All));

    if (postShaders) {
        if (viewModelsDrawn) SwapPostViewModelDepth();

        ProfileZone("post_shaders");
        EndPostFrame();
    }
}

void Vulkan::DrawLevelUI(Level& level, const Editor2D::Frame* automap, const int uiPass) {
    const auto pass = static_cast<UIPass>(uiPass);

    // Whether this pass draws the UI entity's things.
    const auto inPass = [&](const ID ownerID) {
        if (pass == UIPass::All) return true;
        const Entity* entity = level.GetEntity(ownerID);
        const bool affected = entity != nullptr && entity->HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS);
        return affected == (pass == UIPass::AffectedByPostShaders);
    };

    // Post shaders never cover the automap.
    if (pass == UIPass::AffectedByPostShaders) automap = nullptr;

    {
        ZoneScopedN("Rendering UI Sprites");
        ProfileZone("ui");

        state.depthTest = false;
        state.cull = VK_CULL_MODE_NONE;
        state.blend = true;
        state.blendFunc = Blend::Alpha;

        UseProgram(uiProgram.get());

        SetVec2("uViewTan", uiLights.viewTan.x, uiLights.viewTan.y);
        SetVec3("uSectorLoss", uiLights.sectorLoss.x, uiLights.sectorLoss.y, uiLights.sectorLoss.z);
        SetInt("uLightCount", uiLights.count);
        SetInt("uLightSteps", level.rendererSettings.lightSteps);
        if (uiLights.count > 0) SetVec4Array("uLights", &uiLights.lights[0].x, uiLights.count * 3);

        // Once a frame: the pass after the post shaders reuses them.
        if (pass != UIPass::NotAffectedByPostShaders) UISystem::UpdateAllTransforms(level, screenWidth, screenHeight);

        // Sprites and Texts by Draw Order. Text drawing switches
        // programs, so the sprite state is set again after it.
        bool spriteStateSet = true;

        // The automap, once: before the first Sprite
        // or Text with a Draw Order of 0 or more.
        const auto drawAutomap = [&] {
            if (automap == nullptr) return;
            ProfileZone("automap");
            DrawEditor2D(*automap);
            automap = nullptr;
            state.depthTest = false;
            state.cull = VK_CULL_MODE_NONE;
            spriteStateSet = false;
        };

        UISystem::ForEachInDrawOrder(level,
            [&](const ComponentUISprite& sprite) {
                if (sprite.drawOrder >= 0) drawAutomap();

                if (!inPass(sprite.ownerID)) return;

                const std::optional<UISpriteDraw> draw = PrepareUISprite(level, sprite);
                if (!draw) return;

                TestViewModelStencil(IsBehindViewModels(sprite.drawOrder));

                if (!spriteStateSet) {
                    state.blend = true;
                    state.blendFunc = Blend::Alpha;
                    UseProgram(uiProgram.get());
                    spriteStateSet = true;
                }

                // Shader Mask: only for UI drawn under the post shaders.
                const Entity* owner = level.GetEntity(sprite.ownerID);
                const bool underPost = owner != nullptr && owner->HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS);
                SetInt("uShaderMask", underPost ? owner->shaderMask | (owner->HasFlag(Entity::EntityFlag::MASK_ONLY) ? 256 : 0) : 0);
                SetInt("uMaskGhost", useEditorCamera && !maskFrameActive ? 1 : 0);
                SetMaskWrites(pass == UIPass::AffectedByPostShaders);

                SetInt("uLit", uiLights.active && MaterialIO::IsMaterial(*draw->texture) ? 1 : 0);
                DrawUIRectangle(draw->image, draw->color255, draw->rotation, *draw->texture);

                SetMaskWrites(false);
                // Other UI rectangles (the loading screen) have none.
                SetInt("uShaderMask", 0);
                SetInt("uLit", 0);
            },
            [&](const ComponentUIText& text) {
                if (text.drawOrder >= 0) drawAutomap();

                if (!text.ownerEnabled || level.IsUIHidden(text.ownerID) || !inPass(text.ownerID)) return;

                const ComponentUITransform* transform = level.ui_transforms.Get(text.ownerID);

                if (transform == nullptr) [[unlikely]] {
                    spdlog::error("UI Text does not have UI transform");
                    return;
                }

                if (spriteStateSet) state.blend = false;
                spriteStateSet = false;

                TestViewModelStencil(IsBehindViewModels(text.drawOrder));
                RenderUIText(text, level.ShownUIText(text), *transform);
            });

        drawAutomap();

        TestViewModelStencil(false);
        state.blend = false;
    }
}

void Vulkan::DrawLoadingScreen(Level& uiLevel) {
    if (!UpdateScreenSize()) return;
    uiLights = {}; // the last level's
    viewModelsDrawn = false;

    SetViewport(screenWidth, screenHeight);
    ClearColor({0.0f, 0.0f, 0.0f, 1.0f});

    DrawLevelUI(uiLevel);
}


// ============================================================================
// Gateways (see OpenGLGateway.cpp)
// ============================================================================

void Vulkan::SetGatewayClip(const GatewayView& view) {
    if (view.clipped) {
        state.clipDistance = true;
        SetVec4("uClipPlane", view.clipPlane.x, view.clipPlane.y, view.clipPlane.z, view.clipPlane.w);
    }
    else {
        state.clipDistance = false;
        SetVec4("uClipPlane", 0.0f, 0.0f, 0.0f, 1.0f);
    }

    state.scissorTest = true;
    std::copy(view.scissor, view.scissor + 4, state.scissor);
}

void Vulkan::DrawGatewayBox(const Gateways::Opening& opening, const float depthBehind, const bool farDepth, const bool whole) {
    const std::array<float, 8 * 4> corners = BoxCorners(opening, depthBehind);

    SetVec4Array("uGatewayCorners", corners.data(), 8);
    SetInt("uGatewayFarDepth", farDepth ? 1 : 0);
    SetInt("renderMode", RENDER_GATEWAY);

    state.blend = false;
    state.cull = VK_CULL_MODE_NONE;

    // The opening's own wall is drawn whole: the box is pulled a little
    // toward the camera so it covers it there (reverse Z: nearer is greater).
    state.polygonOffset = !farDepth;
    Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, whole ? 36 : 6); // 6: the front face alone
    state.polygonOffset = false;
}

void Vulkan::DrawGatewayViews(const Level& level, const GatewayView& view, const int stencilRef, int& passesLeft) {
    ZoneScopedN("Gateway Views");

    const int maxDepth = std::clamp(level.rendererSettings.gatewayDepth, 0, MAX_GATEWAY_DEPTH);
    const Vector2 eye = {view.eye.x, view.eye.z};

    // Picked before any is drawn: drawing a view through one replaces the
    // visibility this view was culled with.
    const std::vector<SeenGateway> seen = CollectSeenGateways(view);

    const float boxDepth = BoxDepth(view.camera);

    const auto stencil = [this](const int reference, const VkStencilOp pass) {
        state.stencilCompare = VK_COMPARE_OP_EQUAL;
        state.stencilReference = static_cast<uint32_t>(reference);
        state.stencilCompareMask = 0xFF;
        state.stencilFail = VK_STENCIL_OP_KEEP;
        state.stencilDepthFail = VK_STENCIL_OP_KEEP;
        state.stencilPass = pass;
    };

    for (const SeenGateway& entry : seen) {
        const Gateways::Opening& opening = *entry.opening;
        const bool wholeBox = NeedsWholeBox(opening, eye, boxDepth);

        // This view's own state: the last opening drew another view.
        UseProgram(projectionProgram);
        SetSceneCamera(view.camera, view.eye);
        SetGatewayClip(view);

        const bool drawView = view.depth < maxDepth && passesLeft > 0 && stencilRef < 254;

        if (!drawView) {
            state.colorMask = 0xF;
            stencil(stencilRef, VK_STENCIL_OP_KEEP);
            state.depthWrite = true;
            state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
            DrawGatewayBox(opening, boxDepth, false, wholeBox);
            continue;
        }

        --passesLeft;

        // 1. Where the opening shows.
        state.colorMask = 0;
        state.depthWrite = false;
        state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
        stencil(stencilRef, VK_STENCIL_OP_INCREMENT_AND_CLAMP);
        DrawGatewayBox(opening, boxDepth, false, wholeBox);

        // 2. Nothing in the way there yet.
        stencil(stencilRef + 1, VK_STENCIL_OP_KEEP);
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_ALWAYS;
        DrawGatewayBox(opening, boxDepth, true, wholeBox);

        // 3. The view through it.
        const GatewayView through = ViewThrough(view, entry);

        if (visibilityCulling)
            UpdateVisibleSectorsFrom(level, opening.exitSectorIndex, through.camera.projection * through.camera.view);

        state.colorMask = 0xF;
        stencil(stencilRef + 1, VK_STENCIL_OP_KEEP);

        // The sky shader writes no clip distance.
        state.clipDistance = false;
        state.scissorTest = true;
        std::copy(through.scissor, through.scissor + 4, state.scissor);
        DrawBackground(through.camera, level.sky);

        SetupSceneShader(level, through.camera, through.eye);
        SetGatewayClip(through);
        DrawSceneGeometry();

        DrawGatewayViews(level, through, stencilRef + 1, passesLeft);

        // 4. Back to this view: the opening's depth, then its stencil.
        UseProgram(projectionProgram);
        SetSceneCamera(view.camera, view.eye);
        SetGatewayClip(view);

        state.colorMask = 0;
        stencil(stencilRef + 1, VK_STENCIL_OP_KEEP);
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_ALWAYS;
        DrawGatewayBox(opening, boxDepth, true, wholeBox);

        state.depthCompare = VK_COMPARE_OP_GREATER;
        DrawGatewayBox(opening, boxDepth, false, wholeBox);

        state.depthWrite = false;
        state.depthCompare = VK_COMPARE_OP_ALWAYS;
        stencil(stencilRef + 1, VK_STENCIL_OP_DECREMENT_AND_CLAMP);
        DrawGatewayBox(opening, boxDepth, false, wholeBox);

        state.colorMask = 0xF;
        state.depthWrite = true;
        state.depthCompare = VK_COMPARE_OP_GREATER;
        stencil(stencilRef, VK_STENCIL_OP_KEEP);
    }
}

// ============================================================================
// Sky (see OpenGLBackground.cpp)
// ============================================================================

const VulkanInternal::Image* Vulkan::SkyTexture(const std::string& fileName, Vector2* outSize) {
    const int textureIndex = GetOrCreateTextureIndex(fileName);
    if (textureIndex < 0 || textureIndex >= GetTextureCount()) return nullptr;

    const GPUTexture& texture = GetTexture(textureIndex);
    const Image* image = StandaloneImage(texture.id);
    if (image == nullptr) return nullptr;

    if (outSize != nullptr) *outSize = {static_cast<float>(texture.width), static_cast<float>(texture.height)};
    return image;
}

void Vulkan::DrawBackground(const ComponentCamera& camera, const SkySettings& sky) {
    if (backgroundProgram == nullptr) return;

    // Pick the textures first; anything missing falls back to the solid color.
    int mode = static_cast<int>(sky.mode);
    Vector2 textureSize = {1.0f, 1.0f};
    std::array<const Image*, SKY_FACE_COUNT> images = {};

    if (sky.mode == SkyMode::Cubemap) {
        for (int face = 0; face < SKY_FACE_COUNT; ++face) {
            images[face] = SkyTexture(sky.cubemapFaces[face], nullptr);
            if (images[face] == nullptr) mode = SKY_NONE;
        }
    }
    else {
        images[0] = SkyTexture(sky.texture, &textureSize);
        if (images[0] == nullptr) mode = SKY_NONE;
    }

    // Equirectangular clamps at the poles; DOOM's cylinder repeats both ways.
    const uint32_t flatSampler = sky.mode == SkyMode::Cylinder ? SAMPLER_STANDALONE : SAMPLER_STANDALONE_REPEAT_CLAMP;

    // The view matrix's own axes, so the sky lines up with the world however
    // the view leans.
    const Vector3 forward = CameraSystem::ViewForward(camera.view);
    const Vector3 right = CameraSystem::ViewRight(camera.view);
    const Vector3 up = CameraSystem::ViewUp(camera.view);

    state.depthTest = false;
    state.depthWrite = false;
    state.blend = false;

    Program* previous = program;
    UseProgram(backgroundProgram.get());

    SetInt("skyMode", mode);
    SetVec3("cameraForward", forward.x, forward.y, forward.z);
    SetVec3("cameraRight", right.x, right.y, right.z);
    SetVec3("cameraUp", up.x, up.y, up.z);
    SetFloat("tanHalfFovY", std::tan(CameraSystem::DrawnFov(camera) * Constants::DegToRad * 0.5f));
    SetFloat("aspect", camera.aspectRatio);
    SetFloat("rotation", (sky.rotation + sky.spin) * Constants::DegToRad);
    SetFloat("horizonOffset", sky.horizonOffset * Constants::DegToRad);
    SetVec3("tint", sky.tint.x / 255.0f, sky.tint.y / 255.0f, sky.tint.z / 255.0f);
    SetVec3("fallbackColor", sky.fallbackColor.x / 255.0f, sky.fallbackColor.y / 255.0f, sky.fallbackColor.z / 255.0f);
    SetVec2("skyTextureSize", textureSize.x, textureSize.y);
    const Vector4 cap = sky.mode == SkyMode::Cylinder ? GetSkyCapColor(sky.texture) : Vector4{};
    SetVec4("skyCapColor", cap.x, cap.y, cap.z, cap.w);
    SetInt("upFaceTurns", sky.upFaceTurns & 3);
    SetInt("downFaceTurns", sky.downFaceTurns & 3);

    SetTexture("skyTexture", sky.mode == SkyMode::Cubemap ? nullptr : images[0], flatSampler);
    for (int face = 0; face < SKY_FACE_COUNT; ++face)
        SetTexture(FACE_UNIFORMS[face], sky.mode == SkyMode::Cubemap ? images[face] : nullptr, SAMPLER_STANDALONE_CLAMP);

    Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);

    UseProgram(previous);
    state.blend = true;
    state.depthWrite = true;
    state.depthTest = true;
    state.depthCompare = VK_COMPARE_OP_GREATER;
}

// ============================================================================
// Screen rectangles (see OpenGLUI.cpp)
// ============================================================================

void Vulkan::DrawScreenRectangle(const Vector2 position, const Vector2 size, const Vector4 color, const std::string& texture) {
    if (size.x <= 0.0f || size.y <= 0.0f || color.w <= 0.0f || uiProgram == nullptr) return;

    const DrawState saved = state;
    Program* previous = program;

    state.depthTest = false;
    state.cull = VK_CULL_MODE_NONE;
    state.blend = true;
    state.blendFunc = Blend::Alpha;

    UseProgram(uiProgram.get());
    DrawUIRectangle(UISystem::ImageDraw{position, size}, {color.x * 255.0f, color.y * 255.0f, color.z * 255.0f, color.w * 255.0f}, 0.0f, texture);

    state.blend = saved.blend;
    state.blendFunc = saved.blendFunc;
    state.cull = saved.cull;
    state.depthTest = saved.depthTest;
    UseProgram(previous);
}

void Vulkan::DrawUIRectangle(const UISystem::ImageDraw& image, const Vector4& color, const float rotation, const std::string& texture) {
    const Vector2& position = image.position;
    const Vector2& size = image.size;

    if (size.x <= 0.0f || size.y <= 0.0f) {
        spdlog::critical("DrawUIRectangle failed: invalid size ({}, {}) for texture '{}'", size.x, size.y, texture);
        return;
    }

    // An empty texture is a solid rectangle of `color`.
    SetVec2("uScreenSize", static_cast<float>(screenWidth), static_cast<float>(screenHeight));
    SetVec2("uPosition", position.x, position.y);
    SetVec2("uSize", size.x, size.y);
    SetVec4("uColor", color.x / 255.0f, color.y / 255.0f, color.z / 255.0f, color.w / 255.0f);
    SetFloat("rotation", rotation * Constants::DegToRad);

    SetVec2("uUVScale", image.uvScale.x, image.uvScale.y);
    SetVec2("uUVOffset", image.uvOffset.x, image.uvOffset.y);
    SetInt("uRepeat", image.repeat ? 1 : 0);
    SetInt("uFillMode", static_cast<int>(image.fillMode));
    SetInt("uFillOrigin", static_cast<int>(image.fillOrigin));
    SetInt("uFillClockwise", image.fillClockwise ? 1 : 0);
    SetFloat("uFillAmount", image.fillAmount);

    int textureIndex = -1;
    if (!texture.empty()) textureIndex = GetTextureRegionIndex(texture);

    const bool useTexture = textureIndex >= 0 && textureIndex < static_cast<int>(textureRegions.size());

    if (!texture.empty() && textureRegions.empty())
        spdlog::critical("DrawUIRectangle failed: textureRegions is empty while drawing '{}'", texture);

    if (!texture.empty() && textureIndex < 0)
        spdlog::critical("DrawUIRectangle failed: texture '{}' was not found in the atlas", texture);

    if (textureIndex >= static_cast<int>(textureRegions.size()) && textureIndex >= 0)
        spdlog::critical("DrawUIRectangle failed: texture '{}' resolved to invalid index {} with only {} atlas regions", texture,
                         textureIndex, textureRegions.size());

    SetInt("uUseTexture", useTexture ? 1 : 0);

    if (useTexture) {
        if (atlas.image == VK_NULL_HANDLE || textureRegionBuffer.buffer == VK_NULL_HANDLE) {
            spdlog::critical("DrawUIRectangle failed: no atlas");
            return;
        }

        UseAtlasSampling(TextureUse::Sprites);
        SetInt("uTextureIndex", textureIndex);
        SetInt("uTextureCount", static_cast<int>(textureRegions.size()));
        BindStorage(BINDING_TEXTURE_REGIONS, textureRegionBuffer.address);
    }

    DrawIndexed(uiQuadVertices, 4 * sizeof(float), uiQuadIndices, 6);
}
