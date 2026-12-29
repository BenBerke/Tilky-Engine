//
// Created by berke on 5/14/2026.
//

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <algorithm>
#include <cmath>

#include <spdlog/spdlog.h>

#ifndef TILKY_STANDALONE
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#endif

#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/UISystem.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "tracy/Tracy.hpp"

void OpenGL::UploadSSBO(const GLuint buffer, const GLuint binding, const void* data, const size_t bytes) {
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), bytes == 0 ? nullptr : data, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buffer);
}

// Only when something changed: with still lights nothing is sent.
void OpenGL::UploadLights() {
    const auto upload = [&](const auto& now, auto& uploaded, GLuint& buffer, const GLuint binding) {
        const size_t bytes = now.size() * sizeof(now[0]);
        if (bytes == 0 || (now.size() == uploaded.size() && std::memcmp(now.data(), uploaded.data(), bytes) == 0)) return;

        if (buffer == 0) glGenBuffers(1, &buffer);
        UploadSSBO(buffer, binding, now.data(), bytes);
        uploaded = now;
    };

    upload(gpuLights, uploadedLights, lightSSBO, RendererGpu::LIGHT_BINDING);
    upload(gpuLightLists, uploadedLightLists, lightListSSBO, RendererGpu::LIGHT_LIST_BINDING);
}

// One instanced draw per run of visible sectors that sit next to each other
// in flatTriangles; everything in one draw when nothing is culled.
void OpenGL::DrawFlats() const {
    if (!visibilityCulling || flatSectorRanges.size() != sectorVisible.size()) {
        glUniform1i(flatInstanceOffsetUniform, 0);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 3, flatTriangleCount);
        return;
    }

    GLint runFirst = 0;
    GLsizei runCount = 0;

    const auto flush = [&] {
        if (runCount <= 0) return;

        glUniform1i(flatInstanceOffsetUniform, runFirst);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 3, runCount);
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

void OpenGL::SetSceneCamera(const ComponentCamera& camera, const Vector3& eye) const {
    glUniformMatrix4fv(viewUniform, 1, GL_TRUE, camera.view.Data());
    glUniformMatrix4fv(projectionUniform, 1, GL_TRUE, camera.projection.Data());

    // Distance lighting and which way sprites face are measured from here.
    glUniform3f(cameraWorldPosUniform, eye.x, eye.y, eye.z);

    // Sky surfaces' Cylinder rows follow the field of view, as the background's.
    glUniform1f(tanHalfFovYUniform, std::tan(CameraSystem::DrawnFov(camera) * Constants::DegToRad * 0.5f));
}

void OpenGL::SetupSceneShader(const Level& level, const ComponentCamera& camera, const Vector3& eye) {
    ZoneScopedN("Shader Setup");

    // The engine's program, or the vertex shader's for this view.
    SelectWorldProgram();

    projectionShader->use();
    glBindVertexArray(VAO);

    SetSceneCamera(camera, eye);
    SetVertexShaderUniforms(projectionShader->ID);

    // Not a view through a gateway (that one sets its plane after this).
    glUniform4f(clipPlaneUniform, 0.0f, 0.0f, 0.0f, 1.0f);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);

    glUniform1i(projectionShader->Uniform("uAtlas"), 0);

    // uModelTexture (sampler2D) must never share uAtlas's unit (a
    // sampler2DArray): Mesa, unlike the Windows drivers, then refuses every
    // draw with GL_INVALID_OPERATION. DrawGpuModels sets it too, but only
    // when the level has models. 1 = OpenGLModel.cpp's MODEL_TEXTURE_UNIT.
    glUniform1i(modelTextureUniform, 1);

    glUniform1i(projectionShader->Uniform("uTextureCount"), static_cast<int>(textureRegions.size()));
    glUniform1f(projectionShader->Uniform("uTexelsPerUnit"), ProjectManager::GetTexelsPerUnit());

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, textureRegionSSBO);

    glUniform1i(fullbrightUniform, fullbright ? 1 : 0);
    glUniform1i(projectionShader->Uniform("uNoBackfaceCulling"), DrawnBackfaces(level.rendererSettings));

    // The fade needs End above Start, whatever the sliders say mid-drag.
    const RendererSettings& renderer = level.rendererSettings;
    glUniform1f(distanceLightStartUniform, renderer.distanceLightStart);
    glUniform1f(distanceLightEndUniform, std::max(renderer.distanceLightEnd, renderer.distanceLightStart + 1.0f));
    glUniform1f(distanceLightDarkestUniform, renderer.distanceLightDarkest);
    glUniform1f(wallEdgeShadingUniform, renderer.wallEdgeShading);

    // The wall build uses these bindings too, so they're set again after it.
    glUniform1i(projectionShader->Uniform("uLightListCount"), lightListCount);
    glUniform1i(projectionShader->Uniform("uLightSteps"), renderer.lightSteps);
    glUniform1i(projectionShader->Uniform("uShadowHard"), renderer.shadowEdges == ShadowEdges::HARD ? 1 : 0);

    // Always set: left at 0 it would share uAtlas's unit (as uModelTexture above).
    glUniform1i(projectionShader->Uniform("uShadowAtlas"), SHADOW_ATLAS_UNIT);
    glActiveTexture(GL_TEXTURE0 + SHADOW_ATLAS_UNIT);
    glBindTexture(GL_TEXTURE_2D, shadowAtlas);
    glActiveTexture(GL_TEXTURE0);
    if (lightListCount > 0) {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, RendererGpu::LIGHT_BINDING, lightSSBO);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, RendererGpu::LIGHT_LIST_BINDING, lightListSSBO);
    }

    glUniform2f(viewportSizeUniform, static_cast<float>(screenWidth), static_cast<float>(screenHeight));
}

void OpenGL::DrawSceneGeometry() {
    using namespace OpenGLRendererInternal;

    // The world writes the shader mask (when a post shader reads it).
    SetMaskWrites(true);

    const GLint atlasMip = projectionShader->Uniform("uAtlasMip");

    {
        ZoneScopedN("Draw Flats");
        ProfileZone("flats");

        //glEnable(GL_CULL_FACE);
        //glCullFace(GL_BACK);
        //glFrontFace(GL_CCW);

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, flatSSBO);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, sectorSSBO);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, sectorFloorSSBO);

        glEnable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_GREATER);
        glUniform1i(renderModeUniform, RENDER_FLAT);
        UseAtlasSampling(TextureUse::Flats, atlasMip);

        DrawFlats();
    }

    {
        ZoneScopedN("Draw Walls");
        ProfileZone("walls");

        // Walls can't be backface culled: they're seen from both sides. The
        // pieces were built on the GPU this frame (BuildWallsOnGpu); each
        // view drops the ones its culling hides.
        SetWallCulling(cullWallsUniform);

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, wallSSBO);
        glEnable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_GREATER);
        glUniform1i(renderModeUniform, RENDER_WALL);
        UseAtlasSampling(TextureUse::Walls, atlasMip);
        DrawWallPieces();
        glDisable(GL_BLEND);
    }

    {
        ZoneScopedN("Build GPU Models");
        ProfileZone("models");

        // Opaque geometry: drawn before sprites so their alpha blends over models.
        BuildGpuModels();

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_GREATER);

        DrawGpuModels();
        glDisable(GL_BLEND);
    }

    {
        ZoneScopedN("Build GPU Sprites");
        ProfileZone("sprites");

        BuildGpuSprites();
        UploadSSBO(spriteSSBO, 2, gpuSprites.data(), gpuSprites.size() * sizeof(GpuSprite));

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, spriteSSBO);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthFunc(GL_GEQUAL);
        glDepthMask(GL_TRUE);

        glUniform1i(renderModeUniform, RENDER_SPRITE);
        UseAtlasSampling(TextureUse::Sprites, atlasMip);

        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, spriteCount);
        glDisable(GL_BLEND);
    }

    DrawMaskOnlyPass();
    EndAtlasSampling();
    SetMaskWrites(false);
}

void OpenGL::DrawViewModels(const Level& level, const ComponentCamera& camera, const Vector3& eye) {
    if (!PrepareViewModels(camera, eye)) return;

    const bool post = !postFramePrograms.empty();
    if (post && !EnsurePostViewModelTarget()) return;

    ZoneScopedN("Draw View Models");
    ProfileZone("models");

    if (post) glBindFramebuffer(GL_FRAMEBUFFER, postViewModelFramebuffer);

    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glClearDepth(0.0);
    glClearStencil(0);
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    SetupSceneShader(level, CameraSystem::ViewModelCamera(camera), eye);

    drawingViewModels = true;
    BuildGpuModels();
    drawingViewModels = false;

    SetMaskWrites(true);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawGpuModels();

    // Draw Only To Mask ones, as DrawMaskOnlyPass does the world's.
    if (maskFrameActive && maskOnlyIn[static_cast<int>(MaskSource::Models)]) {
        glUniform1i(projectionShader->Uniform("uMaskPass"), 1);
        glUniform1i(projectionShader->Uniform("uMaskGhost"), 0);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_GEQUAL);
        DrawGpuModels();
        glUniform1i(projectionShader->Uniform("uMaskPass"), 0);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_GREATER);
    }

    glDisable(GL_BLEND);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glDisable(GL_STENCIL_TEST);
    SetMaskWrites(false);
    SetSceneCamera(camera, eye);

    viewModelsDrawn = true;
}

void OpenGL::TestViewModelStencil(const bool on) const {
    if (!on) {
        glDisable(GL_STENCIL_TEST);
        return;
    }
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_EQUAL, 0, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

void OpenGL::DrawMaskOnlyPass() {
    using namespace OpenGLRendererInternal;

    // Draw Only To Mask objects: left out above, drawn last without writing
    // depth, so they hide nothing behind them. Without a post shader reading
    // the mask they're only shown in the editor's view, faded.
    const bool ghost = !maskFrameActive;
    if (!AnyMaskOnly() || (ghost && !useEditorCamera)) return;

    ZoneScopedN("Draw Only To Mask");
    ProfileZone("shader_mask");

    const GLint maskPass = projectionShader->Uniform("uMaskPass");
    glUniform1i(maskPass, 1);
    glUniform1i(projectionShader->Uniform("uMaskGhost"), ghost ? 1 : 0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_GEQUAL);

    const GLint atlasMip = projectionShader->Uniform("uAtlasMip");

    glUniform1i(renderModeUniform, RENDER_FLAT);
    UseAtlasSampling(TextureUse::Flats, atlasMip);
    DrawFlats();

    glUniform1i(renderModeUniform, RENDER_WALL);
    UseAtlasSampling(TextureUse::Walls, atlasMip);
    DrawWallPieces();

    DrawGpuModels();

    glUniform1i(renderModeUniform, RENDER_SPRITE);
    UseAtlasSampling(TextureUse::Sprites, atlasMip);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, spriteCount);

    glUniform1i(maskPass, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GREATER);
}

// ============================================================================
// Automap seen pass
// ============================================================================

bool OpenGL::InitWallSeenPass() {
    if (wallSeenInitTried) return wallSeenReady;
    wallSeenInitTried = true;

    wallSeenShader = std::make_unique<Shader>("Rendering/Rendering.vs.glsl", "Rendering/WallSeen.fs.glsl");

    GLint linked = GL_FALSE;
    if (wallSeenShader->ID != 0) glGetProgramiv(wallSeenShader->ID, GL_LINK_STATUS, &linked);

    if (linked != GL_TRUE) {
        spdlog::warn("The automap's seen pass shader didn't build; walls count as seen when their sector is in view");
        wallSeenShader.reset();
        return false;
    }

    glGenBuffers(1, &wallSeenSSBO);
    wallSeenReady = true;
    return true;
}

void OpenGL::DestroyWallSeenPass() {
    if (wallSeenFence != nullptr) glDeleteSync(wallSeenFence);
    wallSeenFence = nullptr;

    if (wallSeenSSBO != 0) glDeleteBuffers(1, &wallSeenSSBO);
    wallSeenSSBO = 0;
    wallSeenCapacity = 0;

    wallSeenShader.reset();
    wallSeenInitTried = false;
    wallSeenReady = false;
}

void OpenGL::CollectWallSeenPass() {
    if (wallSeenFence == nullptr) return;

    const GLenum status = glClientWaitSync(wallSeenFence, 0, 0);
    if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) return;

    glDeleteSync(wallSeenFence);
    wallSeenFence = nullptr;

    const size_t count = wallSeenPending.wallCount;
    wallSeenFlags.resize(count);

    if (count > 0) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, wallSeenSSBO);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(count * sizeof(std::uint32_t)), wallSeenFlags.data());
        ApplyWallSeenFlags(wallSeenFlags.data(), count, wallSeenPending);
    }
}

void OpenGL::DrawWallSeenPass(const ComponentCamera& camera, const Vector3& eye) {
    using namespace OpenGLRendererInternal;

    if (wallSeenFence != nullptr || builtWallCount == 0) return;

    if (!InitWallSeenPass()) {
        MarkVisibleWallsSeen();
        return;
    }

    // One flag per level wall (the pieces carry their wall's index).
    const GLsizeiptr bytes = static_cast<GLsizeiptr>(builtWallCount) * static_cast<GLsizeiptr>(sizeof(std::uint32_t));

    glBindBuffer(GL_SHADER_STORAGE_BUFFER, wallSeenSSBO);
    if (bytes > wallSeenCapacity) {
        wallSeenCapacity = std::max<GLsizeiptr>(bytes, wallSeenCapacity * 2);
        glBufferData(GL_SHADER_STORAGE_BUFFER, wallSeenCapacity, nullptr, GL_DYNAMIC_READ);
    }
    const std::uint32_t zero = 0;
    glClearBufferSubData(GL_SHADER_STORAGE_BUFFER, GL_R32UI, 0, bytes, GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 13, wallSeenSSBO);

    // The walls the main view just drew are still in wallSSBO (binding 0).
    // A vertex shader moved them: the pass moves them the same way, so they
    // meet their own depth.
    const GLuint hookProgram = FrameWallSeenProgram();
    const GLuint program = hookProgram != 0 ? hookProgram : wallSeenShader->ID;
    glUseProgram(program);
    if (hookProgram != 0) SetVertexShaderUniforms(program);
    glBindVertexArray(VAO);
    glUniformMatrix4fv(glGetUniformLocation(program, "uView"), 1, GL_TRUE, camera.view.Data());
    glUniformMatrix4fv(glGetUniformLocation(program, "uProjection"), 1, GL_TRUE, camera.projection.Data());
    glUniform3f(glGetUniformLocation(program, "uCameraWorldPos"), eye.x, eye.y, eye.z);
    glUniform4f(glGetUniformLocation(program, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);
    glUniform1i(glGetUniformLocation(program, "uTextureCount"), static_cast<int>(textureRegions.size()));
    glUniform1f(glGetUniformLocation(program, "uTexelsPerUnit"), ProjectManager::GetTexelsPerUnit());
    glUniform1i(glGetUniformLocation(program, "renderMode"), RENDER_WALL);
    glUniform1i(glGetUniformLocation(program, "uNoBackfaceCulling"), DrawnBackfaces(LevelManager::CurrentLevel().rendererSettings));
    SetWallCulling(glGetUniformLocation(program, "uCullWalls"));

    // Nothing written: depth tested only (reverse Z), nudged towards the
    // camera so a wall passes over its own depth.
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GEQUAL);
    glDisable(GL_BLEND);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 4.0f); // as the gateway box: reverse Z, so this is nearer

    DrawWallPieces();

    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0.0f, 0.0f);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GREATER);

    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    wallSeenFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

    wallSeenPending.wallCount = builtWallCount;
    wallSeenPending.generation = wallSeenGeneration;

    projectionShader->use();
}

void OpenGL::DrawNoCameraScreen() {
    if (!UpdateScreenSize()) return;

    glViewport(0, 0, screenWidth, screenHeight);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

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

void OpenGL::Update(const bool renderDebug, const bool renderUI) {
    using namespace OpenGLRendererInternal;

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

    glViewport(0, 0, screenWidth, screenHeight);

    if (screenHeight > 0) [[likely]] camera->aspectRatio = static_cast<float>(screenWidth) / static_cast<float>(screenHeight);

    const ComponentTransform renderCameraTransform = ComputeRenderCameraTransform(level, *camera, *cameraTransform);

    CameraSystem::RebuildCameraMatrices(renderCameraTransform, *camera);

#ifndef TILKY_STANDALONE
    const bool drawUI = renderUI;
#else
    // The game always draws its UI.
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
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0xFF);
        glStencilFunc(GL_EQUAL, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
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
        UploadLights();
        BuildUILights(level, *camera, renderCameraTransform);
    }

    {
        ZoneScopedN("Upload GPU Sectors");
        ProfileZone("flats");

        // Floor data is the same in every view, so it is uploaded once.
        BuildGpuSectors();
        UploadSSBO(sectorSSBO, 4, gpuSectors.data(), gpuSectors.size() * sizeof(GpuSector));
        UploadSSBO(sectorFloorSSBO, 7, gpuSectorFloors.data(), gpuSectorFloors.size() * sizeof(GpuSectorFloor));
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

        glDisable(GL_STENCIL_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CLIP_DISTANCE0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        projectionShader->use();
        glBindVertexArray(VAO);
        SetSceneCamera(*camera, renderCameraTransform.position);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_GREATER);
    }

    if (postShaders) {
        DrawViewModels(level, *camera, renderCameraTransform.position);

        // UI ticked "Affected by Post Shaders" goes under them with the world.
        if (drawUI) DrawLevelUI(level, nullptr, static_cast<int>(UIPass::AffectedByPostShaders));

        ProfileZone("post_shaders");
        RunPostShaders(*camera, renderCameraTransform.position);
    }

#ifndef TILKY_STANDALONE
    {
        ZoneScopedN("Build Colliders");

        // Turning entity markers off hides the collider outlines too.
        if (renderDebug && entityMarkers != EntityMarkers::Off) {
            BuildGpuColliders();
            UploadSSBO(colliderSSBO, 6, gpuColliders.data(), gpuColliders.size() * sizeof(GpuCollider));

            if (colliderCount > 0) {
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, colliderSSBO);

                glDepthMask(GL_TRUE);
                glEnable(GL_DEPTH_TEST);

                glUniform1i(renderModeUniform, RENDER_COLLIDER);
                glDrawArrays(GL_LINES, 0, colliderCount * COLLIDER_VERTICES_PER_COLLIDER);

                glUniform1i(renderModeUniform, RENDER_COLLIDER);

                glDrawArrays(GL_LINES, 0, colliderCount * COLLIDER_VERTICES_PER_COLLIDER);
            }
        }
    }

    if (entityMarkers != EntityMarkers::Off) {
        ZoneScopedN("Editor Gizmos");

        // Not for the camera being looked through: its gizmos sit at the eye.
        BuildGpuEditorGizmos(useEditorCamera ? INVALID_ENTITY_ID : camera->ownerID, renderCameraTransform, *camera);
        UploadSSBO(editorGizmoSSBO, 9, gpuEditorGizmos.data(), gpuEditorGizmos.size() * sizeof(GpuEditorGizmo));

        if (!gpuEditorGizmos.empty()) {
            // They write depth so an arrow's own faces sort. Always mode
            // shows them through walls by dropping the scene's depth first;
            // nothing after this pass reads it.
            if (entityMarkers == EntityMarkers::Always) {
                glDepthMask(GL_TRUE);
                glClear(GL_DEPTH_BUFFER_BIT);
            }

            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_GEQUAL);

            glUniform1i(renderModeUniform, RENDER_EDITOR_GIZMO);
            glUniform3f(gizmoEyeUniform, editorGizmoEye.x, editorGizmoEye.y, editorGizmoEye.z);
            glUniform3f(gizmoForwardUniform, editorGizmoForward.x, editorGizmoForward.y, editorGizmoForward.z);
            glUniform1f(gizmoWorldPerPixelUniform, editorGizmoWorldPerPixel);

            // The shader makes each one's triangles: arrows, then frustum edges.
            glUniform1i(gizmoKindUniform, 0);
            glUniform1i(gizmoFirstUniform, 0);
            glDrawArrays(GL_TRIANGLES, 0, editorGizmoArrowCount * EDITOR_GIZMO_ARROW_VERTICES);

            glUniform1i(gizmoKindUniform, 1);
            glUniform1i(gizmoFirstUniform, editorGizmoArrowCount);
            glDrawArrays(GL_TRIANGLES, 0, editorGizmoBeamCount * EDITOR_GIZMO_BEAM_VERTICES);
        }
    }

    if (entityMarkers != EntityMarkers::Off) {
        ZoneScopedN("Entity Markers");

        BuildGpuEntityMarkers();
        UploadSSBO(entityMarkerSSBO, 8, gpuEntityMarkers.data(), gpuEntityMarkers.size() * sizeof(Vector4));

        if (entityMarkerCount > 0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);

            if (entityMarkers == EntityMarkers::Always) glDisable(GL_DEPTH_TEST);
            else glDepthFunc(GL_GEQUAL);

            glUniform1i(renderModeUniform, RENDER_ENTITY_MARKER);
            glDrawArrays(GL_TRIANGLES, 0, entityMarkerCount * VERTICES_PER_ENTITY_MARKER);

            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
    }

#endif
    // Last before the UI: they take over the depth buffer.
    if (!postShaders) DrawViewModels(level, *camera, renderCameraTransform.position);
    else if (viewModelsDrawn) glBindFramebuffer(GL_FRAMEBUFFER, postViewModelFramebuffer);

    if (drawUI) DrawLevelUI(level, automapFrame, static_cast<int>(postShaders ? UIPass::NotAffectedByPostShaders : UIPass::All));

    if (postShaders) {
        ProfileZone("post_shaders");
        EndPostFrame();
    }
}

void OpenGL::DrawLevelUI(Level& level, const Editor2D::Frame* automap, const int uiPass) {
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

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        uiShader->use();

        if (uiShader == nullptr) {
            spdlog::critical("DrawUIRectangle failed: uiShader is null");
            return;
        }

        if (uiShader->ID == 0) {
            spdlog::critical("DrawUIRectangle failed: uiShader program ID is 0");
            return;
        }

        if (uiVAO == 0) {
            spdlog::critical("DrawUIRectangle failed: invalid uiVAO {}", uiVAO);
            return;
        }

        glUniform2f(uiShader->Uniform("uViewTan"), uiLights.viewTan.x, uiLights.viewTan.y);
        glUniform3f(uiShader->Uniform("uSectorLoss"), uiLights.sectorLoss.x, uiLights.sectorLoss.y, uiLights.sectorLoss.z);
        uiShader->setInt("uLightCount", uiLights.count);
        uiShader->setInt("uLightSteps", level.rendererSettings.lightSteps);
        if (uiLights.count > 0) glUniform4fv(uiShader->Uniform("uLights"), uiLights.count * 3, &uiLights.lights[0].x);

        // Once a frame: the pass after the post shaders reuses them.
        if (pass != UIPass::NotAffectedByPostShaders) UISystem::UpdateAllTransforms(level, screenWidth, screenHeight);

        // Sprites and Texts by Draw Order. Text drawing switches
        // shaders, so the sprite state is set again after it.
        bool spriteStateSet = true;

        // The automap, once: before the first Sprite
        // or Text with a Draw Order of 0 or more.
        const auto drawAutomap = [&] {
            if (automap == nullptr) return;
            ProfileZone("automap");
            DrawEditor2D(*automap);
            automap = nullptr;
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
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
                    glEnable(GL_BLEND);
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    uiShader->use();
                    spriteStateSet = true;
                }

                // Shader Mask: only for UI drawn under the post shaders.
                const Entity* owner = level.GetEntity(sprite.ownerID);
                const bool underPost = owner != nullptr && owner->HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS);
                uiShader->setInt("uShaderMask", underPost ? owner->shaderMask | (owner->HasFlag(Entity::EntityFlag::MASK_ONLY) ? 256 : 0) : 0);
                uiShader->setInt("uMaskGhost", useEditorCamera && !maskFrameActive ? 1 : 0);
                SetMaskWrites(pass == UIPass::AffectedByPostShaders);

                uiShader->setInt("uLit", uiLights.active && MaterialIO::IsMaterial(*draw->texture) ? 1 : 0);
                DrawUIRectangle(draw->image, draw->color255, draw->rotation, *draw->texture);

                SetMaskWrites(false);
                // Other UI rectangles (the loading screen) have none.
                uiShader->setInt("uShaderMask", 0);
                uiShader->setInt("uLit", 0);
            },
            [&](const ComponentUIText& text) {
                if (text.drawOrder >= 0) drawAutomap();

                if (!text.ownerEnabled || level.IsUIHidden(text.ownerID) || !inPass(text.ownerID)) return;

                const ComponentUITransform* transform = level.ui_transforms.Get(text.ownerID);

                if (transform == nullptr) [[unlikely]] {
                    spdlog::error("UI Text does not have UI transform");
                    return;
                }

                if (spriteStateSet) glDisable(GL_BLEND);
                spriteStateSet = false;

                TestViewModelStencil(IsBehindViewModels(text.drawOrder));
                RenderUIText(text, level.ShownUIText(text), *transform);
            });

        drawAutomap();

        TestViewModelStencil(false);
        glDisable(GL_BLEND);

        // Once a second: asking makes the CPU wait for the driver, and an
        // error stays until it's asked for.
        static Uint64 nextErrorCheck = 0;
        if (const Uint64 now = SDL_GetTicks(); now >= nextErrorCheck) {
            nextErrorCheck = now + 1000;
            if (const GLenum error = glGetError(); error != GL_NO_ERROR)
                spdlog::critical("DrawLevelUI OpenGL error: {}", static_cast<unsigned int>(error));
        }
    }
}

void OpenGL::DrawLoadingScreen(Level& uiLevel) {
    if (!UpdateScreenSize()) return;
    uiLights = {}; // the last level's
    viewModelsDrawn = false;

    glViewport(0, 0, screenWidth, screenHeight);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    DrawLevelUI(uiLevel);
}


#ifndef TILKY_STANDALONE
void OpenGL::BeginImGuiFrame() const {
    {
        // ImGui saves the GL state before drawing, and the first question asked
        // waits for the driver to catch up with the whole frame. Asked here, so
        // that wait isn't taken for ImGui's own time.
        ProfileZone("waiting");
        GLint program = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    }

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void OpenGL::EndImGuiFrame() const {
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}
#else
// The game draws no ImGui; these only fill IRenderer's vtable.
void OpenGL::BeginImGuiFrame() const {}
void OpenGL::EndImGuiFrame() const {}
#endif
