//
// Created by berke on 9/26/2026.
//

#include "Headers/Runtime/Renderer/ModelLoader.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cctype>
#include <cmath>
#include <limits>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <assimp/DefaultIOSystem.h>
#include <assimp/IOStream.hpp>
#include <assimp/Importer.hpp>
#include <assimp/anim.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <SDL3_image/SDL_image.h>
#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>

#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFSImage.hpp"
#include "Headers/Engine/CpuThreads.hpp"

namespace fs = std::filesystem;

namespace {
    fs::path Utf8ToPath(const std::string& text) {
        return fs::path(std::u8string(text.begin(), text.end()));
    }

    std::string LowerCopy(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        return text;
    }

    // Records every file the importer opens besides the model itself, so .mtl
    // libraries, .gltf buffers and similar side files can be reported and
    // exported. Assimp does not expose that list any other way.
    // Wraps DefaultIOSystem instead of deriving from it: newer Assimp marks it final.
    class RecordingIOSystem final : public Assimp::IOSystem {
    public:
        explicit RecordingIOSystem(fs::path modelPath) : modelPath(std::move(modelPath)) {}

        bool Exists(const char* file) const override { return inner.Exists(file); }

        char getOsSeparator() const override { return inner.getOsSeparator(); }

        bool ComparePaths(const char* first, const char* second) const override {
            return inner.ComparePaths(first, second);
        }

        void Close(Assimp::IOStream* stream) override { inner.Close(stream); }

        Assimp::IOStream* Open(const char* file, const char* mode) override {
            Assimp::IOStream* stream = inner.Open(file, mode);

            const fs::path path = Utf8ToPath(file).lexically_normal();

            if (!IsModel(path)) {
                if (stream != nullptr) opened.push_back(path);
                else missing.push_back(path);
            }

            return stream;
        }

        std::vector<fs::path> opened;
        std::vector<fs::path> missing;

    private:
        Assimp::DefaultIOSystem inner;
        fs::path modelPath;

        [[nodiscard]] bool IsModel(const fs::path& path) const {
            std::error_code ec;
            if (fs::equivalent(path, modelPath, ec)) return true;

            return path == modelPath;
        }
    };

    // An exported game's model and the files it opens (.mtl, .bin...), read
    // from Data.pak.
    class PackIOStream final : public Assimp::IOStream {
    public:
        explicit PackIOStream(std::vector<unsigned char> bytes) : bytes(std::move(bytes)) {}

        size_t Read(void* buffer, const size_t size, const size_t count) override {
            if (size == 0) return 0;
            const size_t whole = (std::min)(count, (bytes.size() - position) / size);
            std::memcpy(buffer, bytes.data() + position, whole * size);
            position += whole * size;
            return whole;
        }

        size_t Write(const void*, size_t, size_t) override { return 0; }

        aiReturn Seek(const size_t offset, const aiOrigin origin) override {
            size_t target = 0;
            if (origin == aiOrigin_SET) target = offset;
            else if (origin == aiOrigin_CUR) target = position + offset;
            else {
                if (offset > bytes.size()) return aiReturn_FAILURE;
                target = bytes.size() - offset;
            }
            if (target > bytes.size()) return aiReturn_FAILURE;
            position = target;
            return aiReturn_SUCCESS;
        }

        size_t Tell() const override { return position; }
        size_t FileSize() const override { return bytes.size(); }
        void Flush() override {}

    private:
        std::vector<unsigned char> bytes;
        size_t position = 0;
    };

    class PackIOSystem final : public Assimp::IOSystem {
    public:
        bool Exists(const char* file) const override { return AssetFS::IsFile(Utf8ToPath(file)); }

        char getOsSeparator() const override { return '/'; }

        Assimp::IOStream* Open(const char* file, const char* mode) override {
            if (mode != nullptr && std::strpbrk(mode, "wa+") != nullptr) return nullptr;

            std::vector<unsigned char> bytes;
            if (!AssetFS::ReadFile(Utf8ToPath(file), bytes)) return nullptr;
            return new PackIOStream(std::move(bytes));
        }

        void Close(Assimp::IOStream* stream) override { delete stream; }
    };

    // The one texture slot the renderer samples. glTF puts it in BASE_COLOR,
    // every other format in DIFFUSE.
    bool FindColorTexture(const aiMaterial& material, aiString& outReference) {
        for (const aiTextureType type : {aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE}) {
            if (material.GetTextureCount(type) == 0) continue;

            if (material.GetTexture(type, 0, &outReference) == AI_SUCCESS && outReference.length > 0) return true;
        }

        return false;
    }

    Vector4 GetBaseColor(const aiMaterial& material) {
        aiColor4D color(1.0f, 1.0f, 1.0f, 1.0f);

        if (material.Get(AI_MATKEY_BASE_COLOR, color) == AI_SUCCESS) return {color.r, color.g, color.b, color.a};

        if (material.Get(AI_MATKEY_COLOR_DIFFUSE, color) != AI_SUCCESS) color = aiColor4D(1.0f, 1.0f, 1.0f, 1.0f);

        float opacity = 1.0f;
        if (material.Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS) color.a *= opacity;

        return {color.r, color.g, color.b, color.a};
    }

    Matrix4 ToMatrix4(const aiMatrix4x4& matrix) {
        Matrix4 result;

        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column)
                result.m[row][column] = matrix[row][column];

        return result;
    }

    // Which bones move the mesh's vertices. Only the four that matter most per
    // vertex are kept, as is usual.
    void CollectSkin(const aiMesh& source, ModelLoader::ModelMesh& mesh, ModelRig& rig) {
        struct Influence {
            unsigned vertex = 0;
            std::uint16_t joint = 0;
            float weight = 0.0f;
        };

        // The first joint is the part's own node, for vertices without bones.
        // Nodes aren't known yet: ResolveJoints finds them by name.
        std::vector<ModelRig::Joint> joints(1);
        std::vector<Influence> influences;

        for (unsigned b = 0; b < source.mNumBones && joints.size() <= std::numeric_limits<std::uint16_t>::max(); ++b) {
            const aiBone& bone = *source.mBones[b];
            const auto joint = static_cast<std::uint16_t>(joints.size());
            joints.push_back({static_cast<int>(b), ToMatrix4(bone.mOffsetMatrix)});

            for (unsigned w = 0; w < bone.mNumWeights; ++w)
                if (bone.mWeights[w].mVertexId < source.mNumVertices && bone.mWeights[w].mWeight > 0.0f)
                    influences.push_back({bone.mWeights[w].mVertexId, joint, bone.mWeights[w].mWeight});
        }
        if (influences.empty()) return;

        std::ranges::stable_sort(influences, [](const Influence& a, const Influence& b) {
            return a.vertex != b.vertex ? a.vertex < b.vertex : a.weight > b.weight;
        });

        mesh.skin.resize(source.mNumVertices);
        for (ModelVertexSkin& skin : mesh.skin) skin.weights[0] = 65535;

        for (size_t i = 0; i < influences.size();) {
            const unsigned vertex = influences[i].vertex;
            size_t end = i;
            while (end < influences.size() && influences[end].vertex == vertex) ++end;

            const size_t count = std::min<size_t>(end - i, 4);
            float total = 0.0f;
            for (size_t k = 0; k < count; ++k) total += influences[i + k].weight;

            ModelVertexSkin& skin = mesh.skin[vertex];
            int left = 65535;
            for (size_t k = 0; k < count; ++k) {
                skin.bones[k] = influences[i + k].joint;
                skin.weights[k] = static_cast<std::uint16_t>(std::min(left, static_cast<int>(influences[i + k].weight / total * 65535.0f)));
                left -= skin.weights[k];
            }
            skin.weights[0] = static_cast<std::uint16_t>(skin.weights[0] + left); // what rounding lost
            i = end;
        }

        mesh.skinIndex = static_cast<int>(rig.skins.size());
        rig.skins.push_back(std::move(joints));
    }

    // CollectSkin's joints hold their bone's index until the nodes are read.
    void ResolveJoints(const aiMesh& source, std::vector<ModelRig::Joint>& joints, const ModelRig& rig) {
        for (ModelRig::Joint& joint : joints) {
            if (joint.node < 0) continue;
            const aiString& name = source.mBones[joint.node]->mName;
            const auto found = std::ranges::find(rig.nodes, std::string_view(name.C_Str()), &ModelRig::Node::name);
            if (found != rig.nodes.end()) joint.node = static_cast<int>(found - rig.nodes.begin());
            else joint = {}; // no such bone: moves with the part
        }
    }

    void CollectDraws(
        const aiNode& node,
        const int parent,
        const Matrix4& parentTransform,
        const std::vector<int>& meshRemap,
        std::vector<ModelLoader::ModelDraw>& outDraws,
        ModelRig& rig
    ) {
        const int index = static_cast<int>(rig.nodes.size());
        ModelRig::Node& rigNode = rig.nodes.emplace_back();
        rigNode.name = node.mName.C_Str();
        rigNode.parent = parent;
        rigNode.rest = ToMatrix4(node.mTransformation);

        aiVector3D position, scale;
        aiQuaternion rotation;
        node.mTransformation.Decompose(scale, rotation, position);
        rigNode.restPose = {{position.x, position.y, position.z}, {rotation.x, rotation.y, rotation.z, rotation.w}, {scale.x, scale.y, scale.z}};

        const Matrix4 globalTransform = parentTransform * ToMatrix4(node.mTransformation);

        for (unsigned i = 0; i < node.mNumMeshes; ++i) {
            const int meshIndex = meshRemap[node.mMeshes[i]];

            if (meshIndex < 0) continue;

            outDraws.push_back({static_cast<unsigned>(meshIndex), globalTransform});
            rig.partNodes.push_back(index);
        }

        for (unsigned i = 0; i < node.mNumChildren; ++i)
            CollectDraws(*node.mChildren[i], index, globalTransform, meshRemap, outDraws, rig);
    }

    // The clips in the file, as movements of the rig's nodes.
    void CollectClips(const aiScene& scene, const std::string& fileStem, ModelRig& rig) {
        std::unordered_map<std::string, int> nodeByName;
        for (size_t i = 0; i < rig.nodes.size(); ++i) nodeByName.emplace(rig.nodes[i].name, static_cast<int>(i));

        for (unsigned i = 0; i < scene.mNumAnimations; ++i) {
            const aiAnimation& source = *scene.mAnimations[i];
            const double ticksPerSecond = source.mTicksPerSecond > 0.0 ? source.mTicksPerSecond : 25.0;
            const auto seconds = [&](const double ticks) { return static_cast<float>(std::max(ticks, 0.0) / ticksPerSecond); };
            const auto isStep = [](const aiAnimInterpolation interpolation) { return interpolation == aiAnimInterpolation_Step; };

            ModelRig::Clip clip;
            clip.length = seconds(source.mDuration);

            for (unsigned c = 0; c < source.mNumChannels; ++c) {
                const aiNodeAnim& from = *source.mChannels[c];
                const auto node = nodeByName.find(from.mNodeName.C_Str());
                if (node == nodeByName.end()) continue;

                ModelRig::Channel channel;
                channel.node = node->second;

                const auto addVectors = [&](const aiVectorKey* keys, const unsigned count, std::vector<ModelRig::VectorKey>& out) {
                    for (unsigned k = 0; k < count; ++k)
                        out.push_back({seconds(keys[k].mTime), {keys[k].mValue.x, keys[k].mValue.y, keys[k].mValue.z}, isStep(keys[k].mInterpolation)});
                };
                addVectors(from.mPositionKeys, from.mNumPositionKeys, channel.positions);
                addVectors(from.mScalingKeys, from.mNumScalingKeys, channel.scales);
                for (unsigned k = 0; k < from.mNumRotationKeys; ++k) {
                    const aiQuatKey& key = from.mRotationKeys[k];
                    channel.rotations.push_back({seconds(key.mTime), {key.mValue.x, key.mValue.y, key.mValue.z, key.mValue.w}, isStep(key.mInterpolation)});
                }

                clip.channels.push_back(std::move(channel));
            }

            // Files are picked apart by clip name, so each needs its own.
            const std::string base = source.mName.length > 0 ? source.mName.C_Str() : "Clip " + std::to_string(i + 1);
            clip.name = base;
            for (int number = 2; rig.FindClip(clip.name) != -1; ++number) clip.name = base + " " + std::to_string(number);

            const std::string label = base.find("mixamo.com") != std::string::npos ? fileStem : clip.name;
            clip.label = label;
            for (int number = 2; rig.FindClip(clip.label) != -1; ++number) clip.label = label + " " + std::to_string(number);

            rig.clips.push_back(std::move(clip));
        }
    }

    // A file with only movement: a stick from every bone to the ones it carries.
    void AddSkeletonSticks(ModelLoader::ModelData& model) {
        ModelRig& rig = model.rig;
        const std::vector<bool> animated = rig.AnimatedNodes();

        std::vector<Matrix4> places(rig.nodes.size());
        for (size_t i = 0; i < places.size(); ++i)
            places[i] = rig.nodes[i].parent >= 0 ? places[rig.nodes[i].parent] * rig.nodes[i].rest : rig.nodes[i].rest;

        std::vector<ModelLoader::ModelMesh> sticks(rig.nodes.size());
        for (size_t i = 0; i < rig.nodes.size(); ++i) {
            if (ModelRig::IsHelper(rig.nodes[i])) continue;
            int from = rig.nodes[i].parent;
            while (from >= 0 && ModelRig::IsHelper(rig.nodes[from])) from = rig.nodes[from].parent;
            if (from < 0 || !animated[from]) continue;

            const std::optional<Matrix4> back = Matrix4::Invert(places[from]);
            if (!back.has_value()) continue;
            const Matrix4 local = *back * places[i];
            const Vector3 end = {local.m[0][3], local.m[1][3], local.m[2][3]};
            const float length = std::sqrt(end.x * end.x + end.y * end.y + end.z * end.z);
            if (length <= 1e-6f) continue;

            // Two directions across it.
            const Vector3 along = {end.x / length, end.y / length, end.z / length};
            const Vector3 helper = std::abs(along.y) < 0.9f ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{1.0f, 0.0f, 0.0f};
            const auto cross = [](const Vector3& a, const Vector3& b) {
                return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
            };
            Vector3 side = cross(along, helper);
            const float sideLength = std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z);
            side = {side.x / sideLength, side.y / sideLength, side.z / sideLength};
            const Vector3 other = cross(along, side);

            // Thickest near its start, as Blender draws them.
            const float width = length * 0.1f;
            Vector3 ring[4];
            for (int corner = 0; corner < 4; ++corner) {
                const float a = corner == 0 ? width : corner == 2 ? -width : 0.0f;
                const float b = corner == 1 ? width : corner == 3 ? -width : 0.0f;
                ring[corner] = {end.x * 0.15f + side.x * a + other.x * b, end.y * 0.15f + side.y * a + other.y * b, end.z * 0.15f + side.z * a + other.z * b};
            }

            const auto triangle = [&](const Vector3& a, const Vector3& b, const Vector3& c) {
                Vector3 normal = cross({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z});
                const float size = std::max(std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z), 1e-20f);
                for (const Vector3& point : {a, b, c}) {
                    sticks[from].indices.push_back(static_cast<std::uint32_t>(sticks[from].vertices.size()));
                    sticks[from].vertices.push_back({{point.x, point.y, point.z}, {normal.x / size, normal.y / size, normal.z / size}, {0.0f, 0.0f}});
                }
            };
            for (int corner = 0; corner < 4; ++corner) {
                triangle(Vector3{}, ring[(corner + 1) % 4], ring[corner]);
                triangle(end, ring[corner], ring[(corner + 1) % 4]);
            }
        }

        for (size_t i = 0; i < sticks.size(); ++i) {
            if (sticks[i].vertices.empty()) continue;
            model.draws.push_back({static_cast<unsigned>(model.meshes.size()), places[i]});
            model.meshes.push_back(std::move(sticks[i]));
            rig.partNodes.push_back(static_cast<int>(i));
        }

        if (model.draws.empty()) return;
        rig.skeletonOnly = true;
        model.materials.assign(1, {});
        model.materials.front().baseColor = {0.75f, 0.75f, 0.78f, 1.0f};
        model.textures.clear();
    }

    // Assimp reads a glTF's STEP keys (which hold, then snap) as smooth ones,
    // so which channels have them comes from the file's own JSON.
    void ReadGltfStepKeys(const fs::path& modelPath, ModelRig& rig) {
        std::string extension = modelPath.extension().string();
        std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (rig.clips.empty() || (extension != ".glb" && extension != ".gltf")) return;

        std::string bytes;
        if (!AssetFS::ReadFile(modelPath, bytes)) return;

        // .glb: a 12-byte header, then the JSON chunk's length, type and text.
        std::string_view text = bytes;
        if (extension == ".glb") {
            std::uint32_t length = 0;
            if (bytes.size() < 20) return;
            std::memcpy(&length, bytes.data() + 12, sizeof(length));
            text = text.substr(20, length);
        }

        const nlohmann::json file = nlohmann::json::parse(text, nullptr, false);
        if (!file.is_object()) return;

        try {
            const nlohmann::json& animations = file.at("animations");
            for (size_t i = 0; i < animations.size() && i < rig.clips.size(); ++i)
                for (const nlohmann::json& channel : animations[i].at("channels")) {
                    const nlohmann::json& sampler = animations[i].at("samplers").at(channel.at("sampler").get<size_t>());
                    if (sampler.value("interpolation", std::string{}) != "STEP") continue;

                    const nlohmann::json& target = channel.at("target");
                    if (!target.contains("node")) continue;
                    const std::string node = file.at("nodes").at(target["node"].get<size_t>()).value("name", std::string{});
                    const std::string path = target.value("path", std::string{});

                    for (ModelRig::Channel& moved : rig.clips[i].channels) {
                        if (node.empty() || rig.nodes[moved.node].name != node) continue;
                        if (path == "rotation") for (ModelRig::RotationKey& key : moved.rotations) key.step = true;
                        if (path == "translation") for (ModelRig::VectorKey& key : moved.positions) key.step = true;
                        if (path == "scale") for (ModelRig::VectorKey& key : moved.scales) key.step = true;
                    }
                }
        }
        catch (const nlohmann::json::exception&) {} // an odd file: its keys stay smooth
    }

    // Scales the model uniformly so its largest side is 1 and moves its bottom
    // center to the origin - see the comment on the ModelLoader namespace.
    // Returns the matrix that does it.
    Matrix4 NormalizeToUnitBox(ModelLoader::ModelData& model) {
        constexpr float MAX_FLOAT = std::numeric_limits<float>::max();

        float minimum[3] = {MAX_FLOAT, MAX_FLOAT, MAX_FLOAT};
        float maximum[3] = {-MAX_FLOAT, -MAX_FLOAT, -MAX_FLOAT};

        std::vector<ModelLoader::ModelDraw>& draws = model.draws;
        const ModelPose rest = model.rig.Place(model.rig.RestPose());

        for (size_t part = 0; part < draws.size(); ++part) {
            const ModelLoader::ModelMesh& mesh = model.meshes[draws[part].meshIndex];
            const int firstBone = rest.parts[part].firstBone;

            ModelBone whole;
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 4; ++column) whole.rows[row][column] = draws[part].localTransform.m[row][column];

            for (size_t v = 0; v < mesh.vertices.size(); ++v) {
                const float* p = mesh.vertices[v].position;
                const ModelBone placed = firstBone >= 0 ? BlendBones(rest.bones.data() + firstBone, mesh.skin[v]) : whole;

                for (int axis = 0; axis < 3; ++axis) {
                    const float* row = placed.rows[axis];
                    const float point = row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
                    minimum[axis] = std::min(minimum[axis], point);
                    maximum[axis] = std::max(maximum[axis], point);
                }
            }
        }

        if (minimum[0] > maximum[0]) return Matrix4::Identity();

        const float largestSide = std::max({maximum[0] - minimum[0], maximum[1] - minimum[1], maximum[2] - minimum[2]});
        const float scale = largestSide > Constants::Epsilon ? 1.0f / largestSide : 1.0f;

        Matrix4 normalization = Matrix4::Identity();
        normalization.m[0][0] = scale;
        normalization.m[1][1] = scale;
        normalization.m[2][2] = scale;
        normalization.m[0][3] = -scale * (minimum[0] + maximum[0]) * 0.5f;
        normalization.m[1][3] = -scale * minimum[1];
        normalization.m[2][3] = -scale * (minimum[2] + maximum[2]) * 0.5f;

        for (ModelLoader::ModelDraw& draw : draws) draw.localTransform = normalization * draw.localTransform;
        return normalization;
    }

    int AddTextureSource(
        const aiScene& scene,
        const fs::path& modelPath,
        const std::string& reference,
        const std::string& materialName,
        std::vector<ModelLoader::ModelTextureSource>& textures,
        std::unordered_map<std::string, int>& textureIndexByReference
    ) {
        if (const auto existing = textureIndexByReference.find(reference); existing != textureIndexByReference.end())
            return existing->second;

        ModelLoader::ModelTextureSource source;
        source.reference = reference;

        if (const aiTexture* embedded = scene.GetEmbeddedTexture(reference.c_str())) {
            const auto* bytes = reinterpret_cast<const unsigned char*>(embedded->pcData);

            // mHeight == 0 means pcData is a compressed file of mWidth bytes.
            if (embedded->mHeight == 0) source.encodedData.assign(bytes, bytes + embedded->mWidth);
            else {
                source.width = static_cast<int>(embedded->mWidth);
                source.height = static_cast<int>(embedded->mHeight);
                source.rgbaPixels.reserve(static_cast<size_t>(source.width) * source.height * 4);

                for (unsigned i = 0; i < embedded->mWidth * embedded->mHeight; ++i) {
                    const aiTexel& texel = embedded->pcData[i];
                    source.rgbaPixels.insert(source.rgbaPixels.end(), {texel.r, texel.g, texel.b, texel.a});
                }
            }
        }
        else {
            source.filePath = ModelLoader::ResolveTexturePath(modelPath, reference, ProjectManager::GetAssetsPath());

            if (source.filePath.empty()) {
                spdlog::warn(
                    "Model '{}': texture '{}' used by material '{}' was not found. The material renders untextured",
                    ModelLoader::PathToUtf8(modelPath), reference, materialName
                );
                textureIndexByReference.emplace(reference, -1);
                return -1;
            }
        }

        textures.push_back(std::move(source));

        const int index = static_cast<int>(textures.size()) - 1;
        textureIndexByReference.emplace(reference, index);

        return index;
    }

    void DecodeTexture(ModelLoader::ModelTextureSource& source) {
        if (!source.rgbaPixels.empty()) return;

        SDL_Surface* loaded = nullptr;
        if (!source.encodedData.empty()) {
            SDL_IOStream* stream = SDL_IOFromConstMem(source.encodedData.data(), source.encodedData.size());
            loaded = stream != nullptr ? IMG_Load_IO(stream, true) : nullptr;
        }
        else loaded = AssetFS::IsPacked() ? AssetFS::LoadImage(source.filePath) : IMG_Load(ModelLoader::PathToUtf8(source.filePath).c_str());
        if (loaded == nullptr) return;

        // Straight into the vector: a big texture is slow to copy twice.
        std::vector<unsigned char> pixels(static_cast<size_t>(loaded->w) * loaded->h * 4);
        SDL_Surface* target = SDL_CreateSurfaceFrom(loaded->w, loaded->h, SDL_PIXELFORMAT_RGBA32, pixels.data(), loaded->w * 4);
        const bool converted = target != nullptr && SDL_SetSurfaceBlendMode(loaded, SDL_BLENDMODE_NONE) &&
                               SDL_BlitSurface(loaded, nullptr, target, nullptr);
        if (converted) {
            source.width = loaded->w;
            source.height = loaded->h;
            source.rgbaPixels = std::move(pixels);
            source.encodedData = {};
            source.filePath.clear();
        }
        SDL_DestroySurface(target);
        SDL_DestroySurface(loaded);
    }
}

namespace ModelLoader {
    void DecodeTextures(ModelData& model) {
        std::atomic<size_t> next = 0;
        const auto decode = [&] {
            for (size_t i = next++; i < model.textures.size(); i = next++) DecodeTexture(model.textures[i]);
        };

        // Joins its threads at the end. Not std::jthread: Apple's standard library doesn't have it.
        struct Helpers {
            std::vector<std::thread> threads;
            ~Helpers() { for (std::thread& thread : threads) thread.join(); }
        } helpers;
        for (unsigned i = 1; i < std::min(CpuThreads::ForJob(model.textures.size()), 4u); ++i) helpers.threads.emplace_back(decode);
        decode();
    }

    const std::vector<std::string>& SupportedExtensions() {
        static const std::vector<std::string> extensions = {
            ".obj", ".fbx", ".gltf", ".glb", ".dae", ".3ds", ".ply", ".stl"
        };

        return extensions;
    }

    bool IsModelFile(const fs::path& path) {
        const std::string extension = LowerCopy(path.extension().string());

        return std::ranges::find(SupportedExtensions(), extension) != SupportedExtensions().end();
    }

    std::string PathToUtf8(const fs::path& path) {
        const std::u8string text = path.u8string();

        return {text.begin(), text.end()};
    }

    fs::path ResolveModelPath(const std::string& fileName) {
        return (ProjectManager::GetAssetsPath() / Utf8ToPath(fileName)).lexically_normal();
    }

    fs::path ResolveTexturePath(const fs::path& modelPath, const std::string& reference, const fs::path& assetsRoot) {
        std::string normalized = reference;
        std::ranges::replace(normalized, '\\', '/');

        if (normalized.empty()) return {};

        const fs::path raw = Utf8ToPath(normalized);
        const fs::path modelDirectory = modelPath.parent_path();

        std::vector<fs::path> candidates;

        if (raw.is_absolute()) candidates.push_back(raw);
        else {
            candidates.push_back(modelDirectory / raw);
            if (!assetsRoot.empty()) candidates.push_back(assetsRoot / raw);
        }

        candidates.push_back(modelDirectory / raw.filename());

        for (const fs::path& candidate : candidates)
            if (AssetFS::IsFile(candidate)) return candidate.lexically_normal();

        return {};
    }

    std::optional<ModelData> Load(const std::string& fileName, std::string& errorMessage) {
        const fs::path modelPath = ResolveModelPath(fileName);

        if (!AssetFS::IsFile(modelPath)) {
            errorMessage = "Model file does not exist: " + PathToUtf8(modelPath);
            return std::nullopt;
        }

        Assimp::Importer importer;

        // The importer owns the IO system.
        if (AssetFS::IsPacked()) importer.SetIOHandler(new PackIOSystem);

        // Points and lines can not be drawn as triangles; drop them.
        importer.SetPropertyInteger(AI_CONFIG_PP_SBP_REMOVE, aiPrimitiveType_POINT | aiPrimitiveType_LINE);

        // FlipUVs: textures are uploaded top row first, so v = 0 is the top.
        constexpr unsigned IMPORT_FLAGS =
            aiProcess_Triangulate |
            aiProcess_JoinIdenticalVertices |
            aiProcess_GenSmoothNormals |
            aiProcess_SortByPType |
            aiProcess_FlipUVs |
            aiProcess_GenUVCoords |
            aiProcess_TransformUVCoords |
            aiProcess_ImproveCacheLocality |
            aiProcess_RemoveRedundantMaterials |
            aiProcess_FindInvalidData |
            aiProcess_ValidateDataStructure;

        const aiScene* scene = importer.ReadFile(PathToUtf8(modelPath), IMPORT_FLAGS);

        // Assimp calls a file without meshes incomplete, but its clips are all there.
        if (scene == nullptr || scene->mRootNode == nullptr || ((scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 && scene->mNumAnimations == 0)) {
            errorMessage = "Assimp could not import " + PathToUtf8(modelPath) + ": " + importer.GetErrorString();
            return std::nullopt;
        }

        ModelData model;

        std::unordered_map<std::string, int> textureIndexByReference;

        for (unsigned i = 0; i < scene->mNumMaterials; ++i) {
            const aiMaterial& source = *scene->mMaterials[i];

            ModelMaterial material;
            material.name = source.GetName().C_Str();
            material.baseColor = GetBaseColor(source);

            if (aiString reference; FindColorTexture(source, reference)) {
                material.textureIndex = AddTextureSource(
                    *scene, modelPath, reference.C_Str(), material.name, model.textures, textureIndexByReference
                );
            }

            model.materials.push_back(std::move(material));
        }

        if (model.materials.empty()) model.materials.emplace_back();

        // Index in scene->mMeshes -> index in model.meshes, -1 if skipped.
        std::vector<int> meshRemap(scene->mNumMeshes, -1);

        for (unsigned i = 0; i < scene->mNumMeshes; ++i) {
            const aiMesh& source = *scene->mMeshes[i];

            if ((source.mPrimitiveTypes & aiPrimitiveType_TRIANGLE) == 0 || source.mNumVertices == 0) continue;

            ModelMesh mesh;
            mesh.materialIndex = source.mMaterialIndex < model.materials.size() ? source.mMaterialIndex : 0;

            mesh.vertices.resize(source.mNumVertices);

            for (unsigned v = 0; v < source.mNumVertices; ++v) {
                ModelVertex& vertex = mesh.vertices[v];

                vertex.position[0] = source.mVertices[v].x;
                vertex.position[1] = source.mVertices[v].y;
                vertex.position[2] = source.mVertices[v].z;

                if (source.HasNormals()) {
                    vertex.normal[0] = source.mNormals[v].x;
                    vertex.normal[1] = source.mNormals[v].y;
                    vertex.normal[2] = source.mNormals[v].z;
                }
                else vertex.normal[0] = vertex.normal[1] = vertex.normal[2] = 0.0f;

                if (source.HasTextureCoords(0)) {
                    vertex.uv[0] = source.mTextureCoords[0][v].x;
                    vertex.uv[1] = source.mTextureCoords[0][v].y;
                }
                else vertex.uv[0] = vertex.uv[1] = 0.0f;
            }

            mesh.indices.reserve(static_cast<size_t>(source.mNumFaces) * 3);

            for (unsigned f = 0; f < source.mNumFaces; ++f) {
                const aiFace& face = source.mFaces[f];

                if (face.mNumIndices != 3) continue;

                mesh.indices.insert(mesh.indices.end(), {face.mIndices[0], face.mIndices[1], face.mIndices[2]});
            }

            if (mesh.indices.empty()) continue;

            if (source.HasBones()) CollectSkin(source, mesh, model.rig);

            meshRemap[i] = static_cast<int>(model.meshes.size());
            model.meshes.push_back(std::move(mesh));
        }

        CollectDraws(*scene->mRootNode, -1, Matrix4::Identity(), meshRemap, model.draws, model.rig);
        CollectClips(*scene, PathToUtf8(modelPath.stem()), model.rig);
        if (model.draws.empty() && !model.rig.clips.empty()) AddSkeletonSticks(model);

        if (model.draws.empty()) {
            errorMessage = "Model " + PathToUtf8(modelPath) + " contains no triangle meshes";
            return std::nullopt;
        }

        for (unsigned i = 0; i < scene->mNumMeshes; ++i)
            if (meshRemap[i] >= 0 && model.meshes[meshRemap[i]].skinIndex >= 0)
                ResolveJoints(*scene->mMeshes[i], model.rig.skins[model.meshes[meshRemap[i]].skinIndex], model.rig);
        for (const ModelDraw& draw : model.draws) model.rig.partSkins.push_back(model.meshes[draw.meshIndex].skinIndex);

        model.rig.normalization = NormalizeToUnitBox(model);
        ReadGltfStepKeys(modelPath, model.rig);
        model.rig.FindTravel();

        return model;
    }

    bool CollectDependencies(
        const fs::path& modelPath,
        const fs::path& assetsRoot,
        std::vector<ModelDependency>& outDependencies,
        std::string& errorMessage
    ) {
        outDependencies.clear();

        std::error_code ec;
        if (!fs::is_regular_file(modelPath, ec)) {
            errorMessage = "Model file does not exist: " + PathToUtf8(modelPath);
            return false;
        }

        Assimp::Importer importer;

        // The importer owns the IO system; the pointer stays valid until the importer is destroyed.
        auto* ioSystem = new RecordingIOSystem(modelPath.lexically_normal());
        importer.SetIOHandler(ioSystem);

        const aiScene* scene = importer.ReadFile(PathToUtf8(modelPath), 0);

        if (scene == nullptr) {
            errorMessage = "Assimp could not import " + PathToUtf8(modelPath) + ": " + importer.GetErrorString();
            return false;
        }

        std::unordered_set<std::string> seen;

        for (const fs::path& path : ioSystem->opened) {
            if (!seen.insert("file:" + PathToUtf8(path)).second) continue;

            outDependencies.push_back({DependencyKind::File, DependencyStatus::Found, PathToUtf8(path.filename()), path, {}});
        }

        for (const fs::path& path : ioSystem->missing) {
            if (!seen.insert("file:" + PathToUtf8(path)).second) continue;

            outDependencies.push_back({DependencyKind::File, DependencyStatus::Missing, PathToUtf8(path.filename()), {}, {}});
        }

        for (unsigned i = 0; i < scene->mNumMaterials; ++i) {
            const aiMaterial& material = *scene->mMaterials[i];

            aiString reference;
            if (!FindColorTexture(material, reference)) continue;

            const std::string referenceText = reference.C_Str();

            if (!seen.insert("texture:" + referenceText).second) continue;

            ModelDependency dependency;
            dependency.kind = DependencyKind::Texture;
            dependency.reference = referenceText;
            dependency.materialName = material.GetName().C_Str();

            if (scene->GetEmbeddedTexture(reference.C_Str()) != nullptr) dependency.status = DependencyStatus::Embedded;
            else {
                dependency.resolvedPath = ResolveTexturePath(modelPath, referenceText, assetsRoot);
                dependency.status = dependency.resolvedPath.empty() ? DependencyStatus::Missing : DependencyStatus::Found;
            }

            outDependencies.push_back(std::move(dependency));
        }

        return true;
    }
}
