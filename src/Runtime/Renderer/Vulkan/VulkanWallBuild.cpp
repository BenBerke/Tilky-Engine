// The GPU wall build on Vulkan (as OpenGLWallBuild.cpp's):
// Shaders/Rendering/WallBuild.cs.glsl, compiled to SPIR-V as written (it
// reads its buffers through the device addresses in its push constants, so
// the vertex/fragment translator isn't involved). Three dispatches between
// two render passes: count, scan, write; the piece count ends up in an
// indirect draw command.

#include "Headers/Runtime/Renderer/Vulkan/Vulkan.hpp"

#include <algorithm>
#include <climits>
#include <string>

#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Runtime/Renderer/EmbeddedShaders.hpp"
#include "tracy/Tracy.hpp"

using namespace VulkanInternal;
using namespace RendererGpu;

namespace {
    // VulkanScene.cpp's bindings.
    constexpr int BINDING_WALLS = 0;
    constexpr int BINDING_SECTOR_FLOORS = 7;
    // Rendering.vs.glsl's SectorVisibleBuffer.
    constexpr int BINDING_SECTOR_VISIBLE = 15;

    // WallBuild.cs.glsl's WallBuildPush.
    struct WallBuildPush {
        VkDeviceAddress wallInputs = 0;
        VkDeviceAddress wallSectors = 0;
        VkDeviceAddress sectorFloors = 0;
        VkDeviceAddress prebuiltPieces = 0;
        VkDeviceAddress pieces = 0;
        VkDeviceAddress offsets = 0;
        VkDeviceAddress command = 0;
        int32_t pass = 0;
        int32_t wallCount = 0;
        int32_t pieceCapacity = 0;
        int32_t fullbright = 0;
        float wallContrast = 0.0f;
        int32_t padding = 0;
    };

    static_assert(sizeof(WallBuildPush) == 80);

    void Barrier(const VkCommandBuffer commands, const VkPipelineStageFlags from, const VkAccessFlags fromAccess,
                 const VkPipelineStageFlags to, const VkAccessFlags toAccess) {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = fromAccess;
        barrier.dstAccessMask = toAccess;
        vkCmdPipelineBarrier(commands, from, to, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
}

bool Vulkan::InitWallBuild() {
    if (wallBuildPipeline != VK_NULL_HANDLE) return true;
    if (wallBuildTried) return false;
    wallBuildTried = true;

    const std::optional<std::string_view> body = EmbeddedShaders::Find("Rendering/WallBuild.cs.glsl");
    if (!body.has_value()) {
        spdlog::error("Vulkan: Rendering/WallBuild.cs.glsl is not embedded; walls won't draw");
        return false;
    }

    const std::string source = "#version 460\n#extension GL_EXT_buffer_reference : require\n#define TILKY_VULKAN 1\n" + std::string(*body);

    std::vector<uint32_t> spirv;
    if (!CompileComputeSpirv("WallBuild", source, spirv)) return false;

    VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    moduleInfo.codeSize = spirv.size() * sizeof(uint32_t);
    moduleInfo.pCode = spirv.data();

    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &moduleInfo, nullptr, &module) != VK_SUCCESS) {
        spdlog::error("Vulkan: vkCreateShaderModule failed for WallBuild");
        return false;
    }

    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(WallBuildPush)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;

    if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &wallBuildLayout) != VK_SUCCESS) {
        spdlog::error("Vulkan: creating the wall build's pipeline layout failed");
        vkDestroyShaderModule(device, module, nullptr);
        return false;
    }

    VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = module;
    pipelineInfo.stage.pName = "main";
    pipelineInfo.layout = wallBuildLayout;

    const VkResult result = vkCreateComputePipelines(device, pipelineCache, 1, &pipelineInfo, nullptr, &wallBuildPipeline);
    vkDestroyShaderModule(device, module, nullptr);

    if (result != VK_SUCCESS) {
        spdlog::error("Vulkan: creating the wall build's compute pipeline failed");
        wallBuildPipeline = VK_NULL_HANDLE;
        return false;
    }

    if (!CreateBuffer(sizeof(GpuDrawCommand),
                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                      false, wallCommand)) {
        vkDestroyPipeline(device, wallBuildPipeline, nullptr);
        wallBuildPipeline = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

void Vulkan::BuildWallsOnGpu() {
    ZoneScopedN("Build GPU Walls");

    {
        ZoneScopedN("Pack Wall Inputs");
        BuildGpuWallInputs();
    }

    builtWallCount = 0;
    if (gpuWallInputs.empty() || !InitWallBuild()) return;

    ZoneNamedN(dispatchZone, "Dispatch Wall Build", true);

    const Level& level = LevelManager::CurrentLevel();

    // Device-local buffers the GPU fills, grown (never shrunk) to fit. A
    // replaced one lives on until the frames still reading it are done.
    // A new buffer starts empty, so it's built again.
    const auto ensure = [&](Buffer& buffer, const VkDeviceSize bytes) {
        if (buffer.buffer != VK_NULL_HANDLE && buffer.size >= bytes) return true;
        const VkDeviceSize size = std::max(bytes, buffer.size + buffer.size / 2);
        ForgetWallBuild();
        DeferDestroyBuffer(buffer);
        return CreateBuffer(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, buffer);
    };

    if (!ensure(wallPieces, std::max<size_t>(gpuWallPieceBound, 1) * sizeof(GpuWall)) ||
        !ensure(wallOffsets, gpuWallInputs.size() * sizeof(uint32_t)))
        return;

    // Nothing moved since the last build (most editor frames): its pieces
    // and draw command are still right.
    if (!WallBuildInputsChanged()) {
        BindStorage(BINDING_WALLS, wallPieces.address);
        builtWallCount = gpuWallInputs.size();
        return;
    }

    WallBuildPush push;
    push.wallInputs = UploadFrame(gpuWallInputs.data(), gpuWallInputs.size() * sizeof(GpuWallInput));
    push.wallSectors = UploadFrame(gpuWallSectors.data(), gpuWallSectors.size() * sizeof(GpuWallSector));
    push.sectorFloors = storage[BINDING_SECTOR_FLOORS] != 0 ? storage[BINDING_SECTOR_FLOORS] : zeroBuffer.address;
    push.prebuiltPieces = UploadFrame(gpuPrebuiltWallPieces.data(), gpuPrebuiltWallPieces.size() * sizeof(GpuWall));
    push.pieces = wallPieces.address;
    push.offsets = wallOffsets.address;
    push.command = wallCommand.address;
    push.wallCount = static_cast<int32_t>(gpuWallInputs.size());
    push.pieceCapacity = static_cast<int32_t>(std::min<VkDeviceSize>(wallPieces.size / sizeof(GpuWall), INT_MAX));
    push.fullbright = fullbright ? 1 : 0;
    push.wallContrast = level.rendererSettings.wallContrast;

    const auto groups = static_cast<uint32_t>((gpuWallInputs.size() + GPU_WALL_BUILD_GROUP_SIZE - 1) / GPU_WALL_BUILD_GROUP_SIZE);

    // Compute can't run inside a render pass: the next draw starts a new one
    // that keeps what's drawn so far.
    VkCommandBuffer commands = Commands();
    EndRendering();

    // Earlier frames' draws (and this frame's other views) may still read
    // the pieces and the command.
    Barrier(commands,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, wallBuildPipeline);

    const auto dispatch = [&](const int pass, const uint32_t groupCount) {
        push.pass = pass;
        vkCmdPushConstants(commands, wallBuildLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(commands, groupCount, 1, 1);
    };

    const auto computeToCompute = [&] {
        Barrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    };

    dispatch(GPU_WALL_PASS_COUNT, groups);
    computeToCompute();
    dispatch(GPU_WALL_PASS_SCAN, 1);
    computeToCompute();
    dispatch(GPU_WALL_PASS_WRITE, groups);

    // The pieces go to vertex shaders, the count to indirect draws.
    Barrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);

    BindStorage(BINDING_WALLS, wallPieces.address);
    builtWallCount = gpuWallInputs.size();
}

void Vulkan::DrawWallPieces() {
    if (builtWallCount == 0) return;

    BindStorage(BINDING_WALLS, wallPieces.address);
    DrawIndirect(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, wallCommand);
}

void Vulkan::SetWallCulling() {
    const bool cull = BuildGpuSectorVisibility();

    BindStorage(BINDING_SECTOR_VISIBLE,
                cull ? UploadFrame(gpuSectorVisible.data(), gpuSectorVisible.size() * sizeof(uint32_t)) : zeroBuffer.address);
    SetInt("uCullWalls", cull ? 1 : 0);
}

void Vulkan::DestroyWallBuild() {
    if (wallBuildPipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, wallBuildPipeline, nullptr);
    if (wallBuildLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, wallBuildLayout, nullptr);
    wallBuildPipeline = VK_NULL_HANDLE;
    wallBuildLayout = VK_NULL_HANDLE;
    wallBuildTried = false;

    DestroyBuffer(wallPieces);
    DestroyBuffer(wallOffsets);
    DestroyBuffer(wallCommand);
    builtWallCount = 0;
    ForgetWallBuild();

    gpuWallInputs.clear();
    gpuWallSectors.clear();
    gpuPrebuiltWallPieces.clear();
}
