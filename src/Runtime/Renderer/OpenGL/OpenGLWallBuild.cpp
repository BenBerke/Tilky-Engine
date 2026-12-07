// The GPU wall build on OpenGL: Shaders/Rendering/WallBuild.cs.glsl cuts the
// level's walls into the pieces Rendering.vs.glsl draws, once a frame, in
// three compute dispatches (count, scan, write), and leaves the piece count
// in an indirect draw command. See RendererCore::BuildGpuWallInputs for what
// the CPU still packs.

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <algorithm>
#include <climits>
#include <string>

#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Runtime/Renderer/EmbeddedShaders.hpp"
#include "tracy/Tracy.hpp"

using namespace OpenGLRendererInternal;

namespace {
    // WallBuild.cs.glsl's bindings (Rendering.vs.glsl reads 0 and 7 too).
    constexpr GLuint BINDING_PIECES = 0;
    constexpr GLuint BINDING_INPUTS = 10;
    constexpr GLuint BINDING_SECTORS = 11;
    constexpr GLuint BINDING_OFFSETS = 12;
    constexpr GLuint BINDING_PREBUILT = 13;
    constexpr GLuint BINDING_COMMAND = 14;
    // Rendering.vs.glsl's SectorVisibleBuffer.
    constexpr GLuint BINDING_SECTOR_VISIBLE = 15;

    // glBufferData of `bytes`, at least 16 so an empty array still binds.
    void Fill(const GLuint buffer, const GLuint binding, const void* data, const size_t bytes) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
        if (bytes == 0) glBufferData(GL_SHADER_STORAGE_BUFFER, 16, nullptr, GL_DYNAMIC_DRAW);
        else glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), data, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buffer);
    }
}

bool OpenGL::InitWallBuild() {
    if (wallBuildProgram != 0) return true;
    if (wallBuildTried) return false;
    wallBuildTried = true;

    const std::optional<std::string_view> body = EmbeddedShaders::Find("Rendering/WallBuild.cs.glsl");
    if (!body.has_value()) {
        spdlog::error("OpenGL: Rendering/WallBuild.cs.glsl is not embedded; walls won't draw");
        return false;
    }

    const std::string source = "#version 430 core\n" + std::string(*body);
    const char* text = source.c_str();

    const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);

    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[4096] = {};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        spdlog::error("OpenGL: compiling Rendering/WallBuild.cs.glsl failed: {}", log);
        glDeleteShader(shader);
        return false;
    }

    const GLuint program = glCreateProgram();
    glAttachShader(program, shader);
    glLinkProgram(program);
    glDeleteShader(shader);

    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[4096] = {};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        spdlog::error("OpenGL: linking Rendering/WallBuild.cs.glsl failed: {}", log);
        glDeleteProgram(program);
        return false;
    }

    wallBuildProgram = program;
    wallBuildPassUniform = glGetUniformLocation(program, "uPass");
    wallBuildCountUniform = glGetUniformLocation(program, "uWallCount");
    wallBuildCapacityUniform = glGetUniformLocation(program, "uPieceCapacity");
    wallBuildFullbrightUniform = glGetUniformLocation(program, "uFullbright");
    wallBuildContrastUniform = glGetUniformLocation(program, "uWallContrast");

    GLuint buffers[6] = {};
    glGenBuffers(6, buffers);
    wallInputSSBO = buffers[0];
    wallSectorSSBO = buffers[1];
    wallOffsetSSBO = buffers[2];
    wallPrebuiltSSBO = buffers[3];
    wallCommandBuffer = buffers[4];
    sectorVisibleSSBO = buffers[5];

    // Nothing visible yet: still a buffer behind the binding.
    Fill(sectorVisibleSSBO, BINDING_SECTOR_VISIBLE, nullptr, 0);

    return true;
}

void OpenGL::BuildWallsOnGpu() {
    ZoneScopedN("Build GPU Walls");

    {
        ZoneScopedN("Pack Wall Inputs");
        BuildGpuWallInputs();
    }

    builtWallCount = 0;
    if (gpuWallInputs.empty() || !InitWallBuild()) return;

    ZoneNamedN(dispatchZone, "Dispatch Wall Build", true);

    const Level& level = LevelManager::CurrentLevel();

    // Room for every piece the walls can make; grown, never shrunk. A grown
    // buffer starts empty, so it's built again.
    const GLsizeiptr pieceBytes = static_cast<GLsizeiptr>(std::max<size_t>(gpuWallPieceBound, 1) * sizeof(GpuWall));
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, wallSSBO);
    if (pieceBytes > wallSSBOCapacity) {
        wallSSBOCapacity = std::max(pieceBytes, wallSSBOCapacity + wallSSBOCapacity / 2);
        glBufferData(GL_SHADER_STORAGE_BUFFER, wallSSBOCapacity, nullptr, GL_DYNAMIC_DRAW);
        ForgetWallBuild();
    }
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, BINDING_PIECES, wallSSBO);

    // Nothing moved since the last build (most editor frames): its pieces
    // and draw command are still right.
    if (!WallBuildInputsChanged()) {
        builtWallCount = gpuWallInputs.size();
        return;
    }

    Fill(wallInputSSBO, BINDING_INPUTS, gpuWallInputs.data(), gpuWallInputs.size() * sizeof(GpuWallInput));
    Fill(wallSectorSSBO, BINDING_SECTORS, gpuWallSectors.data(), gpuWallSectors.size() * sizeof(GpuWallSector));
    Fill(wallPrebuiltSSBO, BINDING_PREBUILT, gpuPrebuiltWallPieces.data(), gpuPrebuiltWallPieces.size() * sizeof(GpuWall));
    Fill(wallOffsetSSBO, BINDING_OFFSETS, nullptr, gpuWallInputs.size() * sizeof(std::uint32_t));

    const GpuDrawCommand empty{};
    Fill(wallCommandBuffer, BINDING_COMMAND, &empty, sizeof(empty));

    // The floors BuildGpuSectors uploaded.
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, sectorFloorSSBO);

    const auto capacity = static_cast<GLint>(std::min<GLsizeiptr>(wallSSBOCapacity / static_cast<GLsizeiptr>(sizeof(GpuWall)), INT_MAX));
    const auto wallCount = static_cast<GLint>(gpuWallInputs.size());
    const auto groups = static_cast<GLuint>((gpuWallInputs.size() + GPU_WALL_BUILD_GROUP_SIZE - 1) / GPU_WALL_BUILD_GROUP_SIZE);

    glUseProgram(wallBuildProgram);
    glUniform1i(wallBuildCountUniform, wallCount);
    glUniform1i(wallBuildCapacityUniform, capacity);
    glUniform1i(wallBuildFullbrightUniform, fullbright ? 1 : 0);
    glUniform1f(wallBuildContrastUniform, level.rendererSettings.wallContrast);

    glUniform1i(wallBuildPassUniform, GPU_WALL_PASS_COUNT);
    glDispatchCompute(groups, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    glUniform1i(wallBuildPassUniform, GPU_WALL_PASS_SCAN);
    glDispatchCompute(1, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    glUniform1i(wallBuildPassUniform, GPU_WALL_PASS_WRITE);
    glDispatchCompute(groups, 1, 1);

    // The pieces are read by vertex shaders, the count by indirect draws.
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);

    builtWallCount = gpuWallInputs.size();
}

void OpenGL::DrawWallPieces() const {
    if (builtWallCount == 0) return;

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, BINDING_PIECES, wallSSBO);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, wallCommandBuffer);
    glDrawArraysIndirect(GL_TRIANGLES, nullptr);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
}

void OpenGL::SetWallCulling(const GLint cullUniform) {
    if (sectorVisibleSSBO == 0) {
        glUniform1i(cullUniform, 0);
        return;
    }

    const bool cull = BuildGpuSectorVisibility();
    if (cull) Fill(sectorVisibleSSBO, BINDING_SECTOR_VISIBLE, gpuSectorVisible.data(), gpuSectorVisible.size() * sizeof(std::uint32_t));
    else glBindBufferBase(GL_SHADER_STORAGE_BUFFER, BINDING_SECTOR_VISIBLE, sectorVisibleSSBO);

    glUniform1i(cullUniform, cull ? 1 : 0);
}

void OpenGL::DestroyWallBuild() {
    if (wallBuildProgram != 0) glDeleteProgram(wallBuildProgram);
    wallBuildProgram = 0;
    wallBuildTried = false;

    GLuint buffers[6] = {wallInputSSBO, wallSectorSSBO, wallOffsetSSBO, wallPrebuiltSSBO, wallCommandBuffer, sectorVisibleSSBO};
    for (const GLuint buffer : buffers)
        if (buffer != 0) glDeleteBuffers(1, &buffer);

    wallInputSSBO = wallSectorSSBO = wallOffsetSSBO = wallPrebuiltSSBO = wallCommandBuffer = sectorVisibleSSBO = 0;
    wallSSBOCapacity = 0;
    builtWallCount = 0;
    ForgetWallBuild();

    gpuWallInputs.clear();
    gpuWallSectors.clear();
    gpuPrebuiltWallPieces.clear();
}
