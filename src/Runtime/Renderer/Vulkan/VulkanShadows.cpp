// The shadow atlas of Lights with castShadows (see RendererCoreShadows.cpp),
// as OpenGLShadows.cpp. Its rows go down where OpenGL's go up, like every
// image drawn here; LightShadow in Rendering.fs.glsl turns them round.

#include "Headers/Runtime/Renderer/Vulkan/Vulkan.hpp"

#include <spdlog/spdlog.h>

using namespace VulkanInternal;
using namespace RendererGpu;

namespace {
    // As VulkanScene.cpp's.
    constexpr int BINDING_FLATS = 1;
    constexpr int BINDING_SPRITES = 2;
}

bool Vulkan::CreateShadowAtlas(const int width, const int height) {
    DestroyShadowAtlas();

    if (!CreateImage(width, height, 1, 1, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_DEPTH_BIT, false, shadowAtlas)) {
        spdlog::error("Vulkan: the shadow atlas couldn't be made; Lights cast no shadows");
        return false;
    }
    shadowAtlas.slot = AllocateTextureSlot(false);
    WriteTextureSlot(shadowAtlas, false);

    // Nothing in any light's way until it's drawn.
    if (rendering) EndRendering();
    drawingShadows = true;
    BeginRendering(false, {}, true);
    EndRendering();
    drawingShadows = false;
    Transition(Commands(), shadowAtlas, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

void Vulkan::DestroyShadowAtlas() {
    if (shadowAtlas.image != VK_NULL_HANDLE) DeferDestroyImage(shadowAtlas);
}

void Vulkan::BeginShadows() {
    // Another target: drawing goes on in a rendering of its own.
    if (rendering) EndRendering();
    drawingShadows = true;
    stateBeforeShadows = state;
    wireframeBeforeShadows = wireframe;

    wireframe = false;
    state.blend = false;
    state.depthTest = true;
    state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_GREATER;
    state.stencilTest = false;
    state.scissorTest = false;
    state.clipDistance = false;
    state.polygonOffset = false;

    SetInt("uShadowPass", 1);
    SetInt("uNoBackfaceCulling", 0);
    BindStorage(BINDING_FLATS, flatBuffer.address);
}

void Vulkan::EndShadows() {
    SetInt("uShadowPass", 0);

    if (rendering) EndRendering();
    drawingShadows = false;
    state = stateBeforeShadows;
    wireframe = wireframeBeforeShadows;
    Transition(Commands(), shadowAtlas, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void Vulkan::DrawShadowViews(const std::vector<ShadowView>& views, const Vector3& eye) {
    BuildGpuModels();
    if (spriteCount > 0) BindStorage(BINDING_SPRITES, UploadFrame(gpuSprites.data(), gpuSprites.size() * sizeof(GpuSprite)));
    SetWallCulling();
    SetVec3("uCameraWorldPos", eye.x, eye.y, eye.z);

    for (const ShadowView& view : views) {
        if (!rendering) BeginRendering(false, {}, false);
        if (!rendering) return;

        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        clear.clearValue.depthStencil = {0.0f, 0};
        VkClearRect rect{};
        rect.rect = {{view.x, shadowAtlas.height - (view.y + view.size)}, {static_cast<uint32_t>(view.size), static_cast<uint32_t>(view.size)}};
        rect.layerCount = 1;
        vkCmdClearAttachments(Commands(), 1, &clear, 1, &rect);

        state.viewport[0] = view.x;
        state.viewport[1] = view.y;
        state.viewport[2] = view.size;
        state.viewport[3] = view.size;

        SetMat4RowMajor("uView", view.view.Data());
        SetMat4RowMajor("uProjection", view.projection.Data());

        SetInt("renderMode", RENDER_FLAT);
        UseAtlasSampling(TextureUse::Flats);
        DrawFlats();

        SetInt("renderMode", RENDER_WALL);
        UseAtlasSampling(TextureUse::Walls);
        DrawWallPieces();

        DrawGpuModels();

        if (spriteCount > 0) {
            SetInt("renderMode", RENDER_SPRITE);
            UseAtlasSampling(TextureUse::Sprites);
            Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 4, static_cast<uint32_t>(spriteCount));
        }
    }
}
