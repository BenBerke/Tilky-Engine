// 3D models (see OpenGLModel.cpp): per-file meshes uploaded once and
// the per-entity instance buffer, rebuilt from ComponentModel +
// ComponentTransform every frame.

#include "Headers/Runtime/Renderer/Vulkan/Vulkan.hpp"
#include "Headers/Engine/AssetFSImage.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <ranges>

#include <SDL3_image/SDL_image.h>
#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Renderer/ModelCache.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"

using namespace VulkanInternal;
using namespace RendererGpu;

namespace {
    constexpr int MODEL_INSTANCE_BINDING = 3;
    constexpr int MODEL_BONE_BINDING = 10;
    constexpr int MODEL_SKIN_BINDING = 11;

    int MipCount(const int width, const int height) {
        return static_cast<int>(std::bit_width(static_cast<unsigned>(std::max(std::max(width, height), 1))));
    }

    // Tightly packed RGBA8 rows from a surface's pitch.
    std::vector<unsigned char> PackRows(const void* pixels, const int width, const int height, const int rowLengthPixels) {
        std::vector<unsigned char> packed(static_cast<size_t>(width) * height * 4);
        for (int row = 0; row < height; ++row)
            std::memcpy(packed.data() + static_cast<size_t>(row) * width * 4,
                        static_cast<const unsigned char*>(pixels) + static_cast<size_t>(row) * rowLengthPixels * 4,
                        static_cast<size_t>(width) * 4);
        return packed;
    }
}

bool Vulkan::UploadImageRows(const unsigned char* pixels, const int firstRow, const int rows, Image& image) {
    const VkDeviceSize rowBytes = static_cast<VkDeviceSize>(image.width) * 4;
    Buffer staging;
    if (!CreateBuffer(rowBytes * rows, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, staging)) return false;
    std::memcpy(staging.mapped, pixels + firstRow * rowBytes, rowBytes * rows);

    // A copy can't happen inside rendering, which picks up again at the next draw.
    VkCommandBuffer commands = Commands();
    EndRendering();

    if (firstRow == 0) {
        Transition(commands, image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        image.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    }

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {0, firstRow, 0};
    copy.imageExtent = {static_cast<uint32_t>(image.width), static_cast<uint32_t>(rows), 1};
    vkCmdCopyBufferToImage(commands, staging.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    DeferDestroyBuffer(staging);

    if (firstRow + rows == image.height) {
        if (image.mips > 1) GenerateMips(commands, image);
        else Transition(commands, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    return true;
}

bool Vulkan::UploadModelTextures(const std::string& fileName, ModelUpload& upload) {
    const std::vector<ModelLoader::ModelTextureSource>& sources = upload.model->textures;

    while (upload.nextRow > 0 || upload.textures.size() < sources.size()) {
        const ModelLoader::ModelTextureSource& source = sources[upload.nextRow > 0 ? upload.textures.size() - 1 : upload.textures.size()];
        bool loaded = false;

        if (source.rgbaPixels.empty()) {
            // ModelLoader::DecodeTextures couldn't: try again, to say why not.
            Image& image = upload.textures.emplace_back();
            SDL_Surface* loadedSurface = nullptr;

            if (!source.encodedData.empty()) {
                SDL_IOStream* stream = SDL_IOFromConstMem(source.encodedData.data(), source.encodedData.size());
                loadedSurface = stream != nullptr ? IMG_Load_IO(stream, true) : nullptr;
            }
            else loadedSurface = AssetFS::IsPacked() ? AssetFS::LoadImage(source.filePath) : IMG_Load(ModelLoader::PathToUtf8(source.filePath).c_str());

            SDL_Surface* surface = loadedSurface != nullptr ? SDL_ConvertSurface(loadedSurface, SDL_PIXELFORMAT_RGBA32) : nullptr;
            if (loadedSurface != nullptr) SDL_DestroySurface(loadedSurface);

            if (surface == nullptr) {
                spdlog::error("Model '{}': failed to decode texture '{}': {}", fileName, source.reference, SDL_GetError());
            }
            else {
                const std::vector<unsigned char> packed = PackRows(surface->pixels, surface->w, surface->h, surface->pitch / 4);
                loaded = UploadImage(packed.data(), surface->w, surface->h, VK_FORMAT_R8G8B8A8_UNORM, MipCount(surface->w, surface->h), image);
                SDL_DestroySurface(surface);
            }
        }
        else if (!useEditorCamera && upload.nextRow == 0) {
            loaded = UploadImage(source.rgbaPixels.data(), source.width, source.height, VK_FORMAT_R8G8B8A8_UNORM,
                                 MipCount(source.width, source.height), upload.textures.emplace_back());
        }
        else {
            if (useEditorCamera && modelUploadBudget == 0) return false;

            if (upload.nextRow == 0) {
                constexpr VkImageUsageFlags USAGE = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
                if (!CreateImage(source.width, source.height, 1, MipCount(source.width, source.height), VK_FORMAT_R8G8B8A8_UNORM, USAGE,
                                 VK_IMAGE_ASPECT_COLOR_BIT, false, upload.textures.emplace_back()))
                    continue; // drawn without it
            }

            const size_t rowBytes = static_cast<size_t>(source.width) * 4;
            int rows = source.height - upload.nextRow;
            if (useEditorCamera) {
                rows = static_cast<int>(std::clamp<size_t>(modelUploadBudget / rowBytes, 1, static_cast<size_t>(rows)));
                modelUploadBudget -= std::min(modelUploadBudget, rows * rowBytes);
            }

            if (!UploadImageRows(source.rgbaPixels.data(), upload.nextRow, rows, upload.textures.back())) {
                DeferDestroyImage(upload.textures.back());
                upload.nextRow = 0;
                continue;
            }
            upload.nextRow += rows;
            if (upload.nextRow < source.height) continue;
            upload.nextRow = 0;
            loaded = true;
        }

        if (loaded) {
            Image& image = upload.textures.back();
            image.slot = AllocateTextureSlot(false);
            WriteTextureSlot(image, false);
        }
    }
    return true;
}

VulkanInternal::ModelAsset* Vulkan::AcquireModelAsset(const std::string& fileName) {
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
        upload = modelUploads.emplace(fileName, ModelUpload{loadedModel->model}).first;
    }

    upload->second.lastUsedTicks = SDL_GetTicks();
    if (!UploadModelTextures(fileName, upload->second)) return nullptr;

    const std::shared_ptr<const ModelLoader::ModelData> model = std::move(upload->second.model);
    ModelAsset asset;
    asset.textures = std::move(upload->second.textures);
    modelUploads.erase(upload);

    for (const ModelLoader::ModelMaterial& material : model->materials) {
        ModelMaterial gpuMaterial;
        gpuMaterial.baseColor = material.baseColor;
        gpuMaterial.texture = material.textureIndex >= 0 && asset.textures[material.textureIndex].image != VK_NULL_HANDLE
                                  ? material.textureIndex : -1;
        asset.materials.push_back(gpuMaterial);
    }

    for (const ModelLoader::ModelMesh& mesh : model->meshes) {
        using ModelLoader::ModelVertex;

        Mesh gpuMesh;
        gpuMesh.indexCount = static_cast<uint32_t>(mesh.indices.size());
        gpuMesh.materialIndex = mesh.materialIndex;

        const size_t vertexBytes = mesh.vertices.size() * sizeof(ModelVertex);
        const size_t indexBytes = mesh.indices.size() * sizeof(std::uint32_t);

        // Host visible: model vertices never change after upload.
        if (CreateBuffer(vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true, gpuMesh.vertices) && vertexBytes > 0)
            std::memcpy(gpuMesh.vertices.mapped, mesh.vertices.data(), vertexBytes);
        if (CreateBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true, gpuMesh.indices) && indexBytes > 0)
            std::memcpy(gpuMesh.indices.mapped, mesh.indices.data(), indexBytes);
        if (const size_t skinBytes = mesh.skin.size() * sizeof(ModelVertexSkin); skinBytes > 0 &&
            CreateBuffer(skinBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true, gpuMesh.skin))
            std::memcpy(gpuMesh.skin.mapped, mesh.skin.data(), skinBytes);

        asset.meshes.push_back(gpuMesh);
    }

    for (const ModelLoader::ModelDraw& draw : model->draws) {
        ModelDraw gpuDraw;
        gpuDraw.meshIndex = draw.meshIndex;

        Models::ToColumnMajor(draw.localTransform, gpuDraw.localMatrix);
        Models::ToNormalMatrix(draw.localTransform, gpuDraw.localNormalMatrix);

        asset.draws.push_back(gpuDraw);
    }

    spdlog::info("Loaded model '{}': {} mesh(es), {} draw(s), {} material(s), {} texture(s)", fileName, asset.meshes.size(),
                 asset.draws.size(), asset.materials.size(), asset.textures.size());

    if (model->rig.HasBones()) asset.restPose = model->rig.Place(model->rig.RestPose());
    ModelRigs::Provide(fileName, model->rig);

    return &modelAssets.emplace(fileName, std::move(asset)).first->second;
}

void Vulkan::DestroyModelAsset(ModelAsset& asset) {
    for (Mesh& mesh : asset.meshes) {
        DeferDestroyBuffer(mesh.vertices);
        DeferDestroyBuffer(mesh.indices);
        DeferDestroyBuffer(mesh.skin);
    }
    for (Image& texture : asset.textures) DeferDestroyImage(texture);
    asset = {};
}

void Vulkan::ReleaseUnusedModelAssets(const Uint64 nowTicks) {
    for (auto it = modelAssets.begin(); it != modelAssets.end();) {
        if (nowTicks - it->second.lastUsedTicks < Models::MODEL_UNUSED_LIFETIME_MS) {
            ++it;
            continue;
        }

        spdlog::info("Released unused model '{}'", it->first);

        DestroyModelAsset(it->second);
        it = modelAssets.erase(it);
    }

    // Its last entity went before it was all in.
    std::erase_if(modelUploads, [&](auto& entry) {
        if (nowTicks < entry.second.lastUsedTicks + Models::MODEL_UNUSED_LIFETIME_MS) return false;
        for (Image& texture : entry.second.textures) DeferDestroyImage(texture);
        return true;
    });
}

void Vulkan::DestroyAllModelAssets() {
    for (ModelAsset& asset : modelAssets | std::views::values) DestroyModelAsset(asset);

    for (ModelUpload& upload : modelUploads | std::views::values)
        for (Image& texture : upload.textures) DeferDestroyImage(texture);

    modelAssets.clear();
    modelUploads.clear();
    failedModelFiles.clear();
    ModelCache::Shutdown();
    gpuModelInstances.clear();
    modelBatches.clear();
    modelInstanceAddress = 0;
}

void Vulkan::BuildGpuModels() {
    Level& level = LevelManager::CurrentLevel();

    // SAMPLER_MODELS follows the level's setting (SyncLevelSamplers; OpenGL re-sets its textures).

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
    std::unordered_map<const ModelAsset*, size_t> batchIndexByAsset[MODEL_CULLING_COUNT];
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

        ModelAsset* asset = AcquireModelAsset(modelComponent.fileName);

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

        GpuModelInstance instance = Models::BuildModelInstance(*transform, modelComponent.offset, level, fullbright);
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
        modelBatches[i].firstInstance = static_cast<int>(gpuModelInstances.size());
        modelBatches[i].instanceCount = static_cast<int>(instancesByBatch[i].size());

        gpuModelInstances.insert(gpuModelInstances.end(), instancesByBatch[i].begin(), instancesByBatch[i].end());
    }

    ReleaseUnusedModelAssets(nowTicks);
    ModelCache::ReleaseUnused();

    // This frame's copy (each frame in flight needs its own).
    modelInstanceAddress = UploadFrame(gpuModelInstances.data(), gpuModelInstances.size() * sizeof(GpuModelInstance));
    BindStorage(MODEL_BONE_BINDING, modelBones.empty() ? 0 : UploadFrame(modelBones.data(), modelBones.size() * sizeof(ModelBone)));
}

void Vulkan::DrawGpuModels() {
    if (modelBatches.empty()) return;

    BindStorage(MODEL_INSTANCE_BINDING, modelInstanceAddress);
    SetInt("renderMode", RENDER_MODEL);

    const uint32_t sampler = SAMPLER_MODELS;

    for (const ModelBatch& batch : modelBatches) {
        // Light is blocked from either side, whatever the culling.
        const ModelCulling culling = shadowPass == nullptr ? batch.culling : ModelCulling::NONE;
        if (culling == ModelCulling::BOTH) continue;

        state.cull = culling == ModelCulling::NONE ? VK_CULL_MODE_NONE
                   : culling == ModelCulling::FRONTFACE ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_BACK_BIT;
        SetInt("uModelInstanceOffset", batch.firstInstance);

        for (size_t i = 0; i < batch.asset->draws.size(); ++i) {
            const ModelDraw& draw = batch.asset->draws[i];
            const ModelPartPose* pose = batch.firstPose >= 0 ? &modelPartPoses[batch.firstPose + i] : nullptr;
            const Mesh& mesh = batch.asset->meshes[draw.meshIndex];
            const ModelMaterial& material = batch.asset->materials[mesh.materialIndex];
            const Image* texture = material.texture >= 0 ? &batch.asset->textures[material.texture] : nullptr;

            SetMat4ColumnMajor("uModelLocal", pose != nullptr ? pose->localMatrix : draw.localMatrix);
            SetMat3ColumnMajor("uModelLocalNormal", pose != nullptr ? pose->localNormalMatrix : draw.localNormalMatrix);

            const bool bent = pose != nullptr && pose->firstBone >= 0 && mesh.skin.address != 0;
            SetInt("uModelFirstBone", bent ? batch.firstBone + pose->firstBone : -1);
            BindStorage(MODEL_SKIN_BINDING, bent ? mesh.skin.address : 0);

            SetVec4("uModelBaseColor", material.baseColor.x, material.baseColor.y, material.baseColor.z, material.baseColor.w);
            SetInt("uModelHasTexture", texture != nullptr ? 1 : 0);
            SetTexture("uModelTexture", texture, sampler);

            DrawIndexed(mesh.vertices, sizeof(ModelLoader::ModelVertex), mesh.indices, mesh.indexCount,
                        static_cast<uint32_t>(batch.instanceCount));
        }
    }

    state.cull = VK_CULL_MODE_NONE;
}
