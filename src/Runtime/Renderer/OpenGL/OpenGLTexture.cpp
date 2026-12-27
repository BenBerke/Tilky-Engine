// The OpenGL side of textures: standalone GL_TEXTURE_2Ds and the atlas, a
// GL_TEXTURE_2D_ARRAY with its region SSBO. Which images go where is
// RendererCore's (Core/RendererCoreTextures.cpp).

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"

unsigned OpenGL::UploadTextureGpu(const void* pixels, const int width, const int height) {
    GLuint textureID = 0;
    glGenTextures(1, &textureID);
    glBindTexture(GL_TEXTURE_2D, textureID);

    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -0.25f);

    return textureID;
}

void OpenGL::DestroyTextureGpu(const unsigned id) {
    const GLuint texture = id;
    glDeleteTextures(1, &texture);
}

ImTextureID OpenGL::TextureImGuiID(const unsigned id) const {
    return static_cast<ImTextureID>(id);
}

bool OpenGL::AtlasExists() const {
    return atlasTexture != 0;
}

int OpenGL::MaxAtlasPages() const {
    GLint maxLayers = 0;
    glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    return maxLayers;
}

void OpenGL::CreateAtlasGpu(const int pageCount) {
    using namespace RendererGpu;

    glGenTextures(1, &atlasTexture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);

    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, ATLAS_SIZE, ATLAS_SIZE, pageCount, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}

void OpenGL::UploadAtlasPage(const int page, const unsigned char* pixels) {
    using namespace RendererGpu;
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, page, ATLAS_SIZE, ATLAS_SIZE, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

void OpenGL::FinishAtlasGpu(const TextureSampling& sampling) {
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    OpenGLRendererInternal::ApplyAtlasSampling(sampling);
    atlasSampling = sampling;

    glGenBuffers(1, &textureRegionSSBO);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, textureRegionSSBO);

    const std::vector<RendererGpu::GPUTextureRegion> regions = AtlasRegionBuffer();
    glBufferData(GL_SHADER_STORAGE_BUFFER, regions.size() * sizeof(RendererGpu::GPUTextureRegion), regions.empty() ? nullptr : regions.data(),
                 GL_STATIC_DRAW);

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, textureRegionSSBO);
}

void OpenGL::UploadAtlasRegionGpu(const int page, const int x, const int y, const int width, const int height, const unsigned char* pixels) {
    if (atlasTexture == 0) return;
    glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, x, y, page, width, height, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

void OpenGL::RefreshAtlasGpu(const TextureSampling& sampling) {
    if (atlasTexture == 0) return;

    // The sampling again, then the longer region list.
    glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);
    OpenGLRendererInternal::ApplyAtlasSampling(sampling);
    atlasSampling = sampling;

    if (textureRegionSSBO == 0) glGenBuffers(1, &textureRegionSSBO);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, textureRegionSSBO);
    const std::vector<RendererGpu::GPUTextureRegion> regions = AtlasRegionBuffer();
    glBufferData(GL_SHADER_STORAGE_BUFFER, regions.size() * sizeof(RendererGpu::GPUTextureRegion), regions.empty() ? nullptr : regions.data(),
                 GL_STATIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, textureRegionSSBO);
}

void OpenGL::SyncAtlasSampling() {
    if (atlasTexture == 0) return;
    const TextureSampling sampling = ResolveTextureSampling(LevelManager::CurrentLevel().rendererSettings);
    if (sampling == atlasSampling) return;

    glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);
    OpenGLRendererInternal::ApplyAtlasSampling(sampling);
    atlasSampling = sampling;
}

void OpenGL::BeginSpriteSampling(const GLint mipUniform) const {
    const TextureSampling sampling = ResolveSpriteSampling(LevelManager::CurrentLevel().rendererSettings);

    if (spriteSampler == 0 || sampling != spriteSampling) {
        if (spriteSampler == 0) {
            glGenSamplers(1, &spriteSampler);
            glSamplerParameteri(spriteSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glSamplerParameteri(spriteSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        // Only the two filters: the shaders pick the mips (see ApplyAtlasSampling).
        glSamplerParameteri(spriteSampler, GL_TEXTURE_MIN_FILTER, sampling.minLinear ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(spriteSampler, GL_TEXTURE_MAG_FILTER, sampling.magLinear ? GL_LINEAR : GL_NEAREST);
        spriteSampling = sampling;
    }

    glBindSampler(0, spriteSampler);
    const Vector4 mip = AtlasMipSettings(spriteSampling);
    glUniform4f(mipUniform, mip.x, mip.y, mip.z, mip.w);
}

void OpenGL::EndSpriteSampling() { glBindSampler(0, 0); }

void OpenGL::DestroyAtlasGpu() {
    if (spriteSampler != 0) {
        glDeleteSamplers(1, &spriteSampler);
        spriteSampler = 0;
    }

    if (atlasTexture != 0) {
        glDeleteTextures(1, &atlasTexture);
        atlasTexture = 0;
    }

    if (textureRegionSSBO != 0) {
        glDeleteBuffers(1, &textureRegionSSBO);
        textureRegionSSBO = 0;
    }
}
