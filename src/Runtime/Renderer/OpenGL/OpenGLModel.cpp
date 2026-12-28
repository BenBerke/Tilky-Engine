//
// Created by berke on 9/26/2026.
//

/// 3D models: per-file GPU meshes (uploaded once, never modified; bones bend
/// them in the vertex shader) and
/// the per-entity model SSBO, rebuilt from ComponentModel + ComponentTransform.

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"
#include "Headers/Engine/AssetFSImage.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <ranges>

#include <SDL3_image/SDL_image.h>
#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Runtime/Renderer/ModelCache.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"

namespace {
    using namespace OpenGLRendererInternal;

    // How long a loaded model stays in memory after the last entity using it
    // is removed or switched to another file. Long enough that a script
    // swapping between two models does not reload them from disk every time.
    constexpr Uint64 MODEL_UNUSED_LIFETIME_MS = 5000;

    // SSBO binding of ModelInstanceBuffer in Rendering.vs.glsl. 3 is the only
    // binding below 8 (the guaranteed minimum) nothing else uses.
    constexpr GLuint MODEL_INSTANCE_BINDING = 3;

    // ModelBoneBuffer and ModelSkinBuffer there.
    constexpr GLuint MODEL_BONE_BINDING = 10;
    constexpr GLuint MODEL_SKIN_BINDING = 11;

    // Texture unit the model texture is sampled from; unit 0 is the atlas.
    constexpr GLint MODEL_TEXTURE_UNIT = 1;

    // Bound, and with room for its mipmaps: drivers take 100 ms and more to
    // make those for a big texture that has to be reallocated for them.
    GLuint CreateEmptyTexture(const int width, const int height) {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexStorage2D(GL_TEXTURE_2D, static_cast<GLsizei>(std::bit_width(static_cast<unsigned>(std::max({width, height, 1})))), GL_RGBA8, width, height);
        return texture;
    }

    GLuint UploadRgbaTexture(
        const void* pixels,
        const int width,
        const int height,
        const int rowLengthPixels,
        const TextureSampling& setting
    ) {
        const GLuint texture = CreateEmptyTexture(width, height);

        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, rowLengthPixels);

        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

        // Model UVs routinely leave 0..1 to tile a texture across a surface.
        // (Repeat unless a Custom texture setting says otherwise.)
        ApplyTextureSampling(setting, GL_TEXTURE_2D, true);

        glBindTexture(GL_TEXTURE_2D, 0);

        return texture;
    }

    // For one ModelLoader::DecodeTextures couldn't decode: tries again, and says why not.
    GLuint CreateModelTexture(
        const ModelLoader::ModelTextureSource& source,
        const TextureSampling& setting,
        const std::string& modelFileName
    ) {
        SDL_Surface* loadedSurface = nullptr;

        if (!source.encodedData.empty()) {
            SDL_IOStream* stream = SDL_IOFromConstMem(source.encodedData.data(), source.encodedData.size());
            loadedSurface = stream != nullptr ? IMG_Load_IO(stream, true) : nullptr;
        }
        else loadedSurface = AssetFS::IsPacked() ? AssetFS::LoadImage(source.filePath) : IMG_Load(ModelLoader::PathToUtf8(source.filePath).c_str());

        if (loadedSurface == nullptr) {
            spdlog::error(
                "Model '{}': failed to decode texture '{}': {}",
                modelFileName, source.reference, SDL_GetError()
            );
            return 0;
        }

        SDL_Surface* surface = SDL_ConvertSurface(loadedSurface, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(loadedSurface);

        if (surface == nullptr) {
            spdlog::error(
                "Model '{}': failed to convert texture '{}': {}",
                modelFileName, source.reference, SDL_GetError()
            );
            return 0;
        }

        const GLuint texture = UploadRgbaTexture(surface->pixels, surface->w, surface->h, surface->pitch / 4, setting);

        SDL_DestroySurface(surface);

        return texture;
    }

    GpuMesh CreateGpuMesh(const ModelLoader::ModelMesh& mesh) {
        using ModelLoader::ModelVertex;

        GpuMesh gpuMesh;
        gpuMesh.indexCount = static_cast<GLsizei>(mesh.indices.size());
        gpuMesh.materialIndex = mesh.materialIndex;

        glGenVertexArrays(1, &gpuMesh.vao);
        glGenBuffers(1, &gpuMesh.vbo);
        glGenBuffers(1, &gpuMesh.ebo);

        glBindVertexArray(gpuMesh.vao);

        // Static: model vertices never change after upload. Movement and
        // rotation come from the per-entity model SSBO.
        glBindBuffer(GL_ARRAY_BUFFER, gpuMesh.vbo);
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(ModelVertex)),
            mesh.vertices.data(),
            GL_STATIC_DRAW
        );

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpuMesh.ebo);
        glBufferData(
            GL_ELEMENT_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(std::uint32_t)),
            mesh.indices.data(),
            GL_STATIC_DRAW
        );

        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ModelVertex),
                              reinterpret_cast<void*>(offsetof(ModelVertex, position)));
        glEnableVertexAttribArray(0);

        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(ModelVertex),
                              reinterpret_cast<void*>(offsetof(ModelVertex, normal)));
        glEnableVertexAttribArray(1);

        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(ModelVertex),
                              reinterpret_cast<void*>(offsetof(ModelVertex, uv)));
        glEnableVertexAttribArray(2);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        if (!mesh.skin.empty()) {
            glGenBuffers(1, &gpuMesh.skinBuffer);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, gpuMesh.skinBuffer);
            glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(mesh.skin.size() * sizeof(ModelVertexSkin)), mesh.skin.data(), GL_STATIC_DRAW);
        }

        return gpuMesh;
    }

    void DestroyModelAsset(GpuModelAsset& asset) {
        for (GpuMesh& mesh : asset.meshes) {
            glDeleteVertexArrays(1, &mesh.vao);
            glDeleteBuffers(1, &mesh.vbo);
            glDeleteBuffers(1, &mesh.ebo);
            if (mesh.skinBuffer != 0) glDeleteBuffers(1, &mesh.skinBuffer);
        }

        for (const GLuint texture : asset.textures)
            if (texture != 0) glDeleteTextures(1, &texture);

        asset = {};
    }

    void ToColumnMajor(const Matrix4& matrix, float out[16]) {
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                out[column * 4 + row] = matrix.m[row][column];
    }

    // Inverse transpose of the upper 3x3, column major. It is the cofactor
    // matrix divided by the determinant; the shader normalizes the result, so
    // a degenerate (zero scale) matrix keeps its cofactors instead of failing.
    void ToNormalMatrix(const Matrix4& matrix, float out[9]) {
        const auto& a = matrix.m;

        float cofactor[3][3];
        cofactor[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
        cofactor[0][1] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
        cofactor[0][2] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
        cofactor[1][0] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
        cofactor[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
        cofactor[1][2] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
        cofactor[2][0] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
        cofactor[2][1] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
        cofactor[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];

        const float determinant = a[0][0] * cofactor[0][0] + a[0][1] * cofactor[0][1] + a[0][2] * cofactor[0][2];
        const float inverse = std::abs(determinant) > 1e-12f ? 1.0f / determinant : 1.0f;

        for (int column = 0; column < 3; ++column)
            for (int row = 0; row < 3; ++row)
                out[column * 3 + row] = cofactor[row][column] * inverse;
    }

    GpuModelInstance BuildModelInstance(const ComponentTransform& transform, const Vector3& offset, const Level& level, const bool fullbright) {
        const Quaternion q = transform.rotation.Normalized();

        // Rotation matrix columns.
        const float rotation[3][3] = {
            {1.0f - 2.0f * (q.y * q.y + q.z * q.z), 2.0f * (q.x * q.y + q.z * q.w), 2.0f * (q.x * q.z - q.y * q.w)},
            {2.0f * (q.x * q.y - q.z * q.w), 1.0f - 2.0f * (q.x * q.x + q.z * q.z), 2.0f * (q.y * q.z + q.x * q.w)},
            {2.0f * (q.x * q.z + q.y * q.w), 2.0f * (q.y * q.z - q.x * q.w), 1.0f - 2.0f * (q.x * q.x + q.y * q.y)}
        };

        // The mesh is fitted into a 1-unit box, MODEL_BASE_SIZE units at scale 1.
        const float scale[3] = {transform.scale.x * MODEL_BASE_SIZE, transform.scale.y * MODEL_BASE_SIZE, transform.scale.z * MODEL_BASE_SIZE};

        GpuModelInstance instance;

        for (int column = 0; column < 3; ++column) {
            // Normal matrix of rotation * scale is rotation * scale^-1, which
            // keeps normals perpendicular under nonuniform scale.
            const float inverseScale = std::abs(scale[column]) > Constants::Epsilon ? 1.0f / scale[column] : 0.0f;

            for (int row = 0; row < 3; ++row) {
                instance.modelMatrix[column * 4 + row] = rotation[column][row] * scale[column];
                instance.normalMatrix[column * 4 + row] = rotation[column][row] * inverseScale;
            }
        }

        const Vector3 position = transform.LocalToWorld(offset);

        instance.modelMatrix[12] = position.x;
        instance.modelMatrix[13] = position.y;
        instance.modelMatrix[14] = position.z;
        instance.modelMatrix[15] = 1.0f;

        instance.color = {1.0f, 1.0f, 1.0f, 1.0f};

        // Same sector light rule as sprites: light 255 = unlit color.
        if (transform.sectorIndex >= 0 && transform.sectorIndex < static_cast<int>(level.sectors.size())) {
            const Vector3 light = fullbright ? Vector3{255.0f, 255.0f, 255.0f} : level.sectors[transform.sectorIndex].light;

            instance.color = {
                std::max(light.x / 255.0f, 0.0f),
                std::max(light.y / 255.0f, 0.0f),
                std::max(light.z / 255.0f, 0.0f),
                1.0f
            };
        }

        return instance;
    }
}

bool OpenGL::UploadModelTextures(const std::string& fileName, OpenGLRendererInternal::GpuModelUpload& upload) {
    const std::vector<ModelLoader::ModelTextureSource>& sources = upload.model->textures;

    while (upload.nextRow > 0 || upload.textures.size() < sources.size()) {
        const ModelLoader::ModelTextureSource& source = sources[upload.nextRow > 0 ? upload.textures.size() - 1 : upload.textures.size()];
        if (source.rgbaPixels.empty()) {
            upload.textures.push_back(CreateModelTexture(source, modelTextureSetting, fileName));
            continue;
        }
        if (useEditorCamera && modelUploadBudget == 0) return false;

        if (upload.nextRow == 0) upload.textures.push_back(CreateEmptyTexture(source.width, source.height));
        else glBindTexture(GL_TEXTURE_2D, upload.textures.back());

        const size_t rowBytes = static_cast<size_t>(source.width) * 4;
        int rows = source.height - upload.nextRow;
        if (useEditorCamera) {
            rows = static_cast<int>(std::clamp<size_t>(modelUploadBudget / rowBytes, 1, static_cast<size_t>(rows)));
            modelUploadBudget -= std::min(modelUploadBudget, std::max<size_t>(rows * rowBytes, 1));
        }

        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, upload.nextRow, source.width, rows, GL_RGBA, GL_UNSIGNED_BYTE,
                        source.rgbaPixels.data() + upload.nextRow * rowBytes);
        upload.nextRow += rows;

        if (upload.nextRow == source.height) {
            // Model UVs routinely leave 0..1 to tile a texture across a surface.
            ApplyTextureSampling(modelTextureSetting, GL_TEXTURE_2D, true);
            upload.nextRow = 0;
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    return true;
}

OpenGL::GpuModelAsset* OpenGL::AcquireModelAsset(const std::string& fileName) {
    if (const auto existing = modelAssets.find(fileName); existing != modelAssets.end()) return &existing->second;

    if (failedModelFiles.contains(fileName)) return nullptr;

    // The editor carries on without the model until it's read and its textures
    // are in; the game waits.
    auto upload = modelUploads.find(fileName);
    if (upload == modelUploads.end()) {
        const std::optional<ModelCache::Result> loadedModel = useEditorCamera ? ModelCache::Find(fileName) : ModelCache::Get(fileName);
        if (!loadedModel.has_value()) return nullptr;

        if (loadedModel->model == nullptr) {
            spdlog::error("Failed to load model '{}': {}", fileName, loadedModel->error);
            failedModelFiles.insert(fileName);
            return nullptr;
        }
        upload = modelUploads.emplace(fileName, OpenGLRendererInternal::GpuModelUpload{loadedModel->model}).first;
    }

    upload->second.lastUsedTicks = SDL_GetTicks();
    if (!UploadModelTextures(fileName, upload->second)) return nullptr;

    const std::shared_ptr<const ModelLoader::ModelData> model = std::move(upload->second.model);
    GpuModelAsset asset;
    asset.textures = std::move(upload->second.textures);
    modelUploads.erase(upload);

    for (const ModelLoader::ModelMaterial& material : model->materials) {
        OpenGLRendererInternal::GpuModelMaterial gpuMaterial;
        gpuMaterial.baseColor = material.baseColor;
        gpuMaterial.texture = material.textureIndex >= 0 ? asset.textures[material.textureIndex] : 0;

        asset.materials.push_back(gpuMaterial);
    }

    for (const ModelLoader::ModelMesh& mesh : model->meshes) asset.meshes.push_back(CreateGpuMesh(mesh));

    for (const ModelLoader::ModelDraw& draw : model->draws) {
        OpenGLRendererInternal::GpuModelDraw gpuDraw;
        gpuDraw.meshIndex = draw.meshIndex;

        ToColumnMajor(draw.localTransform, gpuDraw.localMatrix);
        ToNormalMatrix(draw.localTransform, gpuDraw.localNormalMatrix);

        asset.draws.push_back(gpuDraw);
    }

    spdlog::info(
        "Loaded model '{}': {} mesh(es), {} draw(s), {} material(s), {} texture(s)",
        fileName, asset.meshes.size(), asset.draws.size(), asset.materials.size(), asset.textures.size()
    );

    if (model->rig.HasBones()) asset.restPose = model->rig.Place(model->rig.RestPose());
    ModelRigs::Provide(fileName, model->rig);

    return &modelAssets.emplace(fileName, std::move(asset)).first->second;
}

void OpenGL::ReleaseUnusedModelAssets(const Uint64 nowTicks) {
    for (auto it = modelAssets.begin(); it != modelAssets.end();) {
        if (nowTicks - it->second.lastUsedTicks < MODEL_UNUSED_LIFETIME_MS) {
            ++it;
            continue;
        }

        spdlog::info("Released unused model '{}'", it->first);

        DestroyModelAsset(it->second);
        it = modelAssets.erase(it);
    }

    // Its last entity went before it was all in.
    std::erase_if(modelUploads, [&](auto& entry) {
        if (nowTicks < entry.second.lastUsedTicks + MODEL_UNUSED_LIFETIME_MS) return false;
        glDeleteTextures(static_cast<GLsizei>(entry.second.textures.size()), entry.second.textures.data());
        return true;
    });
}

void OpenGL::ApplyModelTextureSampling(const TextureSampling& setting) {
    modelTextureSetting = setting;

    for (const GpuModelAsset& asset : modelAssets | std::views::values) {
        for (const GLuint texture : asset.textures) {
            if (texture == 0) continue;

            glBindTexture(GL_TEXTURE_2D, texture);
            ApplyTextureSampling(setting, GL_TEXTURE_2D, true);
        }
    }

    for (const OpenGLRendererInternal::GpuModelUpload& upload : modelUploads | std::views::values)
        for (size_t i = 0; i + (upload.nextRow > 0 ? 1 : 0) < upload.textures.size(); ++i) {
            if (upload.textures[i] == 0) continue;
            glBindTexture(GL_TEXTURE_2D, upload.textures[i]);
            ApplyTextureSampling(setting, GL_TEXTURE_2D, true);
        }

    glBindTexture(GL_TEXTURE_2D, 0);
}

void OpenGL::DestroyAllModelAssets() {
    for (GpuModelAsset& asset : modelAssets | std::views::values) DestroyModelAsset(asset);

    for (const OpenGLRendererInternal::GpuModelUpload& upload : modelUploads | std::views::values)
        glDeleteTextures(static_cast<GLsizei>(upload.textures.size()), upload.textures.data());

    modelAssets.clear();
    modelUploads.clear();
    failedModelFiles.clear();
    ModelCache::Shutdown();

    gpuModelInstances.clear();
    uploadedModelInstances.clear();
    modelBatches.clear();

    if (modelSSBO != 0) {
        glDeleteBuffers(1, &modelSSBO);
        modelSSBO = 0;
    }

    modelSSBOCapacity = 0;

    if (modelBoneSSBO != 0) {
        glDeleteBuffers(1, &modelBoneSSBO);
        modelBoneSSBO = 0;
    }
}

void OpenGL::BuildGpuModels() {
    Level& level = LevelManager::CurrentLevel();

    // Before acquiring, so newly loaded textures already use the current setting.
    const TextureSampling sampling = ResolveTextureSampling(level.rendererSettings, TextureUse::Models);
    if (sampling != modelTextureSetting) ApplyModelTextureSampling(sampling);

    const Uint64 nowTicks = SDL_GetTicks();
    modelUploadBudget = Models::MODEL_UPLOAD_BYTES_PER_FRAME;

    modelBatches.clear();
    modelPartPoses.clear();
    modelBones.clear();
    gpuModelInstances.clear();
    ClearMaskOnly(MaskSource::Models);

    // Entities are grouped per asset so each mesh is drawn once, instanced,
    // for every entity that uses its file. Each ModelCulling
    // needs a draw of its own.
    std::unordered_map<const GpuModelAsset*, size_t> batchIndexByAsset[MODEL_CULLING_COUNT];
    std::vector<std::vector<GpuModelInstance>> instancesByBatch;

    // The game waits for its models: have them read side by side.
    if (!useEditorCamera)
        for (const ComponentModel& modelComponent : level.models.components) {
            const std::string& file = modelComponent.fileName;
            if (file.empty() || !modelComponent.ownerEnabled || modelAssets.contains(file) || failedModelFiles.contains(file)) continue;
            if (!IsEntityCulled(*level.transforms.Get(modelComponent.ownerID))) ModelCache::Find(file);
        }

    for (const ComponentModel& modelComponent : level.models.components) {
        if (modelComponent.fileName.empty()) continue;

        // A disabled entity's models are hidden in game, still shown to the editor camera.
        if (!modelComponent.ownerEnabled && !useEditorCamera) continue;

        const ComponentTransform* transform = level.transforms.Get(modelComponent.ownerID);

        if (shadowPass != nullptr) {
            if (!CastsShadow(*shadowPass, modelComponent, *transform)) continue;
        }
        else if (modelComponent.ownerID == hiddenBodyID || IsEntityCulled(*transform)) continue;

        GpuModelAsset* asset = AcquireModelAsset(modelComponent.fileName);

        if (asset == nullptr) {
            shadowCasterLoading |= !failedModelFiles.contains(modelComponent.fileName);
            continue;
        }

        asset->lastUsedTicks = nowTicks;

        // One whose parts are moved (a Model Animation) is drawn by itself.
        const bool posed = modelComponent.pose.parts.size() == asset->draws.size();
        size_t batchIndex = modelBatches.size();
        if (!posed) batchIndex = batchIndexByAsset[static_cast<int>(modelComponent.culling)].try_emplace(asset, batchIndex).first->second;

        if (batchIndex == modelBatches.size()) {
            // Bones place a model at rest too.
            const ModelPose& pose = posed ? modelComponent.pose : asset->restPose;
            modelBatches.push_back({asset, 0, 0, pose.parts.empty() ? -1 : static_cast<int>(modelPartPoses.size()), static_cast<int>(modelBones.size()),
                                    modelComponent.culling});
            instancesByBatch.emplace_back();
            modelPartPoses.insert(modelPartPoses.end(), pose.parts.begin(), pose.parts.end());
            modelBones.insert(modelBones.end(), pose.bones.begin(), pose.bones.end());
        }

        GpuModelInstance instance = BuildModelInstance(*transform, modelComponent.offset, level, fullbright);
        // The component's colour tints the sector light, as a sprite's does.
        instance.color.x *= std::max(modelComponent.color.x, 0.0f);
        instance.color.y *= std::max(modelComponent.color.y, 0.0f);
        instance.color.z *= std::max(modelComponent.color.z, 0.0f);
        instance.color.w = static_cast<float>(EntityMetaData(modelComponent.ownerID));
        instance.light = {std::max(modelComponent.color.x, 0.0f), std::max(modelComponent.color.y, 0.0f), std::max(modelComponent.color.z, 0.0f),
                          static_cast<float>(ModelLightList(modelComponent, *transform))};
        // For the project's vertex shader (Vertex() in Rendering.vs.glsl).
        const Entity* owner = level.GetEntity(modelComponent.ownerID);
        instance.info = {owner != nullptr ? owner->state : 0,
                         owner != nullptr ? PackShaderMask(owner->shaderMask, owner->HasFlag(Entity::EntityFlag::MASK_ONLY), MaskSource::Models) : 0, 0, 0};

        instancesByBatch[batchIndex].push_back(instance);
    }

    for (size_t i = 0; i < modelBatches.size(); ++i) {
        modelBatches[i].firstInstance = static_cast<GLint>(gpuModelInstances.size());
        modelBatches[i].instanceCount = static_cast<GLsizei>(instancesByBatch[i].size());

        gpuModelInstances.insert(gpuModelInstances.end(), instancesByBatch[i].begin(), instancesByBatch[i].end());
    }

    ReleaseUnusedModelAssets(nowTicks);
    ModelCache::ReleaseUnused();

    if (!modelBones.empty()) {
        if (modelBoneSSBO == 0) glGenBuffers(1, &modelBoneSSBO);
        UploadSSBO(modelBoneSSBO, MODEL_BONE_BINDING, modelBones.data(), modelBones.size() * sizeof(ModelBone));
    }

    // Only touch the SSBO when a transform, light, or the entity list changed.
    const size_t byteSize = gpuModelInstances.size() * sizeof(GpuModelInstance);

    const bool changed =
        gpuModelInstances.size() != uploadedModelInstances.size() ||
        (byteSize > 0 && std::memcmp(gpuModelInstances.data(), uploadedModelInstances.data(), byteSize) != 0);

    if (!changed) return;

    uploadedModelInstances = gpuModelInstances;

    if (byteSize == 0) return;

    glBindBuffer(GL_SHADER_STORAGE_BUFFER, modelSSBO);

    if (static_cast<GLsizeiptr>(byteSize) > modelSSBOCapacity) {
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(byteSize), gpuModelInstances.data(), GL_DYNAMIC_DRAW);
        modelSSBOCapacity = static_cast<GLsizeiptr>(byteSize);
    }
    else glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(byteSize), gpuModelInstances.data());

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, MODEL_INSTANCE_BINDING, modelSSBO);
}

void OpenGL::DrawGpuModels() const {
    if (modelBatches.empty()) return;

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, MODEL_INSTANCE_BINDING, modelSSBO);
    if (!modelBones.empty()) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, MODEL_BONE_BINDING, modelBoneSSBO);

    glUniform1i(renderModeUniform, RENDER_MODEL);
    glUniform1i(modelTextureUniform, MODEL_TEXTURE_UNIT);

    glActiveTexture(GL_TEXTURE0 + MODEL_TEXTURE_UNIT);

    for (const GpuModelBatch& batch : modelBatches) {
        // Light is blocked from either side, whatever the culling.
        const ModelCulling culling = shadowPass == nullptr ? batch.culling : ModelCulling::NONE;
        if (culling == ModelCulling::BOTH) continue;

        if (culling == ModelCulling::NONE) glDisable(GL_CULL_FACE);
        else {
            glEnable(GL_CULL_FACE);
            glCullFace(culling == ModelCulling::FRONTFACE ? GL_FRONT : GL_BACK);
        }

        glUniform1i(modelInstanceOffsetUniform, batch.firstInstance);

        for (size_t i = 0; i < batch.asset->draws.size(); ++i) {
            const OpenGLRendererInternal::GpuModelDraw& draw = batch.asset->draws[i];
            const ModelPartPose* pose = batch.firstPose >= 0 ? &modelPartPoses[batch.firstPose + i] : nullptr;
            const GpuMesh& mesh = batch.asset->meshes[draw.meshIndex];
            const OpenGLRendererInternal::GpuModelMaterial& material = batch.asset->materials[mesh.materialIndex];

            glUniformMatrix4fv(modelLocalUniform, 1, GL_FALSE, pose != nullptr ? pose->localMatrix : draw.localMatrix);
            glUniformMatrix3fv(modelLocalNormalUniform, 1, GL_FALSE, pose != nullptr ? pose->localNormalMatrix : draw.localNormalMatrix);

            const bool bent = pose != nullptr && pose->firstBone >= 0 && mesh.skinBuffer != 0;
            glUniform1i(modelFirstBoneUniform, bent ? batch.firstBone + pose->firstBone : -1);
            if (bent) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, MODEL_SKIN_BINDING, mesh.skinBuffer);

            glUniform4f(
                modelBaseColorUniform,
                material.baseColor.x,
                material.baseColor.y,
                material.baseColor.z,
                material.baseColor.w
            );
            glUniform1i(modelHasTextureUniform, material.texture != 0 ? 1 : 0);

            glBindTexture(GL_TEXTURE_2D, material.texture);

            glBindVertexArray(mesh.vao);
            glDrawElementsInstanced(GL_TRIANGLES, mesh.indexCount, GL_UNSIGNED_INT, nullptr, batch.instanceCount);
        }
    }

    glDisable(GL_CULL_FACE);

    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    glBindVertexArray(VAO);
}
