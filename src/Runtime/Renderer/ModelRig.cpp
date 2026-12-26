#include "Headers/Runtime/Renderer/ModelRig.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>

#include <spdlog/spdlog.h>

#include "Headers/Runtime/Renderer/ModelCache.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"

namespace fs = std::filesystem;

namespace {
    // The last key at or before `time`, 0 when it's before them all.
    template<typename Key>
    size_t KeyBefore(const std::vector<Key>& keys, const float time) {
        const auto after = std::ranges::upper_bound(keys, time, {}, &Key::time);
        return after == keys.begin() ? 0 : static_cast<size_t>(after - keys.begin()) - 1;
    }

    // How far `time` is from key `index` to the next, 0 at the ends.
    template<typename Key>
    float KeyProgress(const std::vector<Key>& keys, const size_t index, const float time) {
        if (index + 1 >= keys.size() || keys[index].step || time <= keys[index].time) return 0.0f;
        const float span = keys[index + 1].time - keys[index].time;
        return span > 0.0f ? std::clamp((time - keys[index].time) / span, 0.0f, 1.0f) : 0.0f;
    }

    void Mix3(const float from[3], const float to[3], const float amount, float out[3]) {
        for (int i = 0; i < 3; ++i) out[i] = from[i] + (to[i] - from[i]) * amount;
    }

    // Spherical, the short way round.
    void MixRotation(const float from[4], const float to[4], const float amount, float out[4]) {
        float dot = 0.0f;
        for (int i = 0; i < 4; ++i) dot += from[i] * to[i];
        const float sign = dot < 0.0f ? -1.0f : 1.0f;
        dot = std::min(dot * sign, 1.0f);

        float fromWeight = 1.0f - amount;
        float toWeight = amount;
        if (dot < 0.9995f) {
            const float angle = std::acos(dot);
            const float sine = std::sin(angle);
            fromWeight = std::sin(fromWeight * angle) / sine;
            toWeight = std::sin(toWeight * angle) / sine;
        }

        float length = 0.0f;
        for (int i = 0; i < 4; ++i) {
            out[i] = from[i] * fromWeight + to[i] * sign * toWeight;
            length += out[i] * out[i];
        }
        length = std::sqrt(length);
        for (int i = 0; i < 4; ++i) out[i] = length > 1e-8f ? out[i] / length : (i == 3 ? 1.0f : 0.0f);
    }

    void SampleVector(const std::vector<ModelRig::VectorKey>& keys, const float time, float out[3]) {
        if (keys.empty()) return;
        const size_t index = KeyBefore(keys, time);
        const size_t next = std::min(index + 1, keys.size() - 1);
        Mix3(keys[index].value, keys[next].value, KeyProgress(keys, index, time), out);
    }

    Matrix4 ToMatrix(const ModelNodePose& pose) {
        const float x = pose.rotation[0], y = pose.rotation[1], z = pose.rotation[2], w = pose.rotation[3];
        const float rotation[3][3] = {
            {1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - z * w), 2.0f * (x * z + y * w)},
            {2.0f * (x * y + z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - x * w)},
            {2.0f * (x * z - y * w), 2.0f * (y * z + x * w), 1.0f - 2.0f * (x * x + y * y)}
        };

        Matrix4 matrix = Matrix4::Identity();
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) matrix.m[row][column] = rotation[row][column] * pose.scale[column];
            matrix.m[row][3] = pose.position[row];
        }
        return matrix;
    }

    // Column major, and the inverse transpose of its upper 3x3. By cofactors,
    // so a part scaled flat still gets usable normals.
    ModelPartPose ToPartPose(const Matrix4& matrix) {
        ModelPartPose part;
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column) part.localMatrix[column * 4 + row] = matrix.m[row][column];

        const auto& m = matrix.m;
        float cofactor[3][3];
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 3; ++column) {
                const int r1 = (row + 1) % 3, r2 = (row + 2) % 3, c1 = (column + 1) % 3, c2 = (column + 2) % 3;
                cofactor[row][column] = m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1];
            }

        const float determinant = m[0][0] * cofactor[0][0] + m[0][1] * cofactor[0][1] + m[0][2] * cofactor[0][2];
        const float factor = std::abs(determinant) > 1e-20f ? 1.0f / determinant : 1.0f;
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 3; ++column) part.localNormalMatrix[column * 3 + row] = cofactor[row][column] * factor;
        return part;
    }

    struct LoadedRig {
        std::unique_ptr<ModelRig> rig; // nullptr = failed to load
        std::optional<fs::file_time_type> writeTime; // none for a packed game's
    };

    std::unordered_map<std::string, LoadedRig>& LoadedRigs() {
        static std::unordered_map<std::string, LoadedRig> loaded;
        return loaded;
    }

    // By source, then target.
    std::map<std::pair<std::string, std::string>, ModelRetarget>& Retargets() {
        static std::map<std::pair<std::string, std::string>, ModelRetarget> made;
        return made;
    }

    struct BoneRotation {
        float q[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    };

    BoneRotation RotationOf(const ModelNodePose& pose) {
        BoneRotation rotation;
        std::copy_n(pose.rotation, 4, rotation.q);
        return rotation;
    }

    BoneRotation Turn(const BoneRotation& first, const BoneRotation& second) {
        const float* a = first.q;
        const float* b = second.q;
        return {{a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                 a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]}};
    }

    BoneRotation TurnBack(const BoneRotation& rotation) {
        return {{-rotation.q[0], -rotation.q[1], -rotation.q[2], rotation.q[3]}};
    }

    // Tools disagree on how to write the same bone: "mixamorig:LeftArm",
    // "mixamorig1:LeftArm", "mixamorigLeftArm".
    std::string PlainBoneName(const std::string& name) {
        std::string plain;
        for (const char c : name.substr(name.find_last_of(':') + 1))
            if (std::isalnum(static_cast<unsigned char>(c))) plain += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        constexpr std::string_view MIXAMO = "mixamorig";
        if (!plain.starts_with(MIXAMO)) return plain;
        size_t start = MIXAMO.size();
        while (start < plain.size() && std::isdigit(static_cast<unsigned char>(plain[start]))) ++start;
        return plain.substr(start);
    }

    // Where every node is at rest, in the file's own units.
    std::vector<Matrix4> RestPlaces(const ModelRig& rig) {
        std::vector<Matrix4> places(rig.nodes.size());
        for (size_t i = 0; i < places.size(); ++i)
            places[i] = rig.nodes[i].parent >= 0 ? places[rig.nodes[i].parent] * rig.nodes[i].rest : rig.nodes[i].rest;
        return places;
    }

    std::optional<fs::file_time_type> WriteTime(const std::string& modelReference) {
        std::error_code error;
        const fs::file_time_type time = fs::last_write_time(ModelLoader::ResolveModelPath(modelReference), error);
        return error ? std::nullopt : std::optional(time);
    }
}

int ModelRig::FindClip(const std::string_view name) const {
    auto it = std::ranges::find(clips, name, &Clip::name);
    if (it == clips.end()) it = std::ranges::find(clips, name, &Clip::label);
    return it == clips.end() ? -1 : static_cast<int>(it - clips.begin());
}

bool ModelRig::IsHelper(const Node& node) {
    return node.name.find("_$AssimpFbx$_") != std::string::npos;
}

std::vector<bool> ModelRig::AnimatedNodes() const {
    std::vector<bool> animated(nodes.size(), false);
    for (const Clip& clip : clips)
        for (const Channel& channel : clip.channels) animated[channel.node] = true;

    // Parents come first, so this goes down a whole chain of helpers.
    for (size_t i = 0; i < nodes.size(); ++i)
        if (const int parent = nodes[i].parent; parent >= 0 && animated[parent] && IsHelper(nodes[parent])) animated[i] = true;
    return animated;
}

std::vector<ModelNodePose> ModelRig::RestPose() const {
    std::vector<ModelNodePose> pose;
    pose.reserve(nodes.size());
    for (const Node& node : nodes) pose.push_back(node.restPose);
    return pose;
}

std::vector<ModelNodePose> ModelRig::Sample(const int clip, const float time, const bool inPlace) const {
    std::vector<ModelNodePose> pose = RestPose();
    if (clip < 0 || clip >= static_cast<int>(clips.size())) return pose;

    for (const Channel& channel : clips[clip].channels) {
        ModelNodePose& node = pose[channel.node];
        node.animated = true;
        SampleVector(channel.positions, time, node.position);
        SampleVector(channel.scales, time, node.scale);

        if (channel.rotations.empty()) continue;
        const size_t index = KeyBefore(channel.rotations, time);
        const size_t next = std::min(index + 1, channel.rotations.size() - 1);
        MixRotation(channel.rotations[index].value, channel.rotations[next].value, KeyProgress(channel.rotations, index, time), node.rotation);
    }

    if (const Clip& played = clips[clip]; inPlace && played.travelNode != -1) {
        float* position = pose[played.travelNode].position;
        const float moved[3] = {position[0] - played.travelStart[0], position[1] - played.travelStart[1], position[2] - played.travelStart[2]};
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 3; ++column) position[row] -= played.travelRemoval[row][column] * moved[column];
    }
    return pose;
}

std::vector<ModelNodePose> ModelRig::Blend(const std::vector<ModelNodePose>& from, const std::vector<ModelNodePose>& to, const float amount) const {
    if (from.size() != to.size() || amount >= 1.0f) return to;

    std::vector<ModelNodePose> pose = to;
    for (size_t i = 0; i < pose.size(); ++i) {
        // Moved by neither: both are the resting pose.
        if (!from[i].animated && !to[i].animated) continue;
        pose[i].animated = true;
        Mix3(from[i].position, to[i].position, amount, pose[i].position);
        MixRotation(from[i].rotation, to[i].rotation, amount, pose[i].rotation);
        Mix3(from[i].scale, to[i].scale, amount, pose[i].scale);
    }
    return pose;
}

ModelPose ModelRig::Place(const std::vector<ModelNodePose>& pose) const {
    std::vector<Matrix4> global(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Matrix4 local = i < pose.size() && pose[i].animated ? ToMatrix(pose[i]) : nodes[i].rest;
        global[i] = (nodes[i].parent >= 0 ? global[nodes[i].parent] : normalization) * local;
    }

    ModelPose placed;
    placed.parts.reserve(partNodes.size());
    for (size_t part = 0; part < partNodes.size(); ++part) {
        placed.parts.push_back(ToPartPose(global[partNodes[part]]));
        if (partSkins[part] < 0) continue;

        placed.parts.back().firstBone = static_cast<int>(placed.bones.size());
        for (const Joint& joint : skins[partSkins[part]]) {
            const Matrix4 matrix = global[joint.node >= 0 ? joint.node : partNodes[part]] * joint.offset;
            ModelBone& bone = placed.bones.emplace_back();
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 4; ++column) bone.rows[row][column] = matrix.m[row][column];
        }
    }
    return placed;
}

void ModelRig::FindTravel() {
    // Shorter than this (of the model's size) is swaying, not going somewhere.
    constexpr double MIN_TRAVEL = 0.1;

    std::vector<bool> isJoint(nodes.size(), false);
    for (const std::vector<Joint>& skin : skins)
        for (const Joint& joint : skin)
            if (joint.node >= 0) isJoint[joint.node] = true;
    if (skeletonOnly) isJoint = AnimatedNodes();

    // How many joints hang under each node, itself included. Parents come first.
    std::vector<int> jointsUnder(nodes.size(), 0);
    int joints = 0;
    for (size_t i = nodes.size(); i-- > 0;) {
        if (isJoint[i]) {
            ++jointsUnder[i];
            ++joints;
        }
        if (nodes[i].parent >= 0) jointsUnder[nodes[i].parent] += jointsUnder[i];
    }
    if (joints == 0) return;

    std::vector<Matrix4> global(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) global[i] = (nodes[i].parent >= 0 ? global[nodes[i].parent] : normalization) * nodes[i].rest;

    for (Clip& clip : clips) {
        for (const Channel& channel : clip.channels) {
            // Something that holds the body, not a hand or a foot. The topmost
            // one that travels, as a rig's root bone is above its hips.
            if (jointsUnder[channel.node] * 2 < joints || channel.positions.empty()) continue;
            if (clip.travelNode != -1 && clip.travelNode < channel.node) continue;

            const Matrix4& above = nodes[channel.node].parent >= 0 ? global[nodes[channel.node].parent] : normalization;
            const float* start = channel.positions.front().value;
            double farthest = 0.0;
            for (const VectorKey& key : channel.positions) {
                double moved[3]{};
                for (int row = 0; row < 3; ++row)
                    for (int column = 0; column < 3; ++column)
                        moved[row] += static_cast<double>(above.m[row][column]) * (static_cast<double>(key.value[column]) - start[column]);
                farthest = std::max(farthest, std::hypot(moved[0], moved[2]));
            }
            if (farthest < MIN_TRAVEL) continue;

            // Into the model's axes, height dropped, and back.
            double cofactor[3][3];
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 3; ++column) {
                    const int r1 = (row + 1) % 3, r2 = (row + 2) % 3, c1 = (column + 1) % 3, c2 = (column + 2) % 3;
                    cofactor[row][column] = static_cast<double>(above.m[r1][c1]) * above.m[r2][c2] - static_cast<double>(above.m[r1][c2]) * above.m[r2][c1];
                }
            const double determinant = above.m[0][0] * cofactor[0][0] + above.m[0][1] * cofactor[0][1] + above.m[0][2] * cofactor[0][2];
            if (determinant == 0.0) continue;

            clip.travelNode = channel.node;
            std::copy_n(start, 3, clip.travelStart);
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 3; ++column)
                    clip.travelRemoval[row][column] = static_cast<float>(
                        (cofactor[0][row] * above.m[0][column] + cofactor[2][row] * above.m[2][column]) / determinant);
        }
    }
}

ModelRetarget ModelRetarget::Make(const ModelRig& source, const ModelRig& target) {
    // Above the bones are only the file's own containers (an "Armature"), which
    // aren't matched: what they do to the body ends up in the hips.
    std::vector<bool> isBone(target.nodes.size(), !target.HasBones());
    for (const std::vector<ModelRig::Joint>& skin : target.skins)
        for (const ModelRig::Joint& joint : skin)
            if (joint.node >= 0) isBone[joint.node] = true;
    for (size_t i = 0; i < isBone.size(); ++i)
        if (const int parent = target.nodes[i].parent; parent >= 0 && isBone[parent]) isBone[i] = true;

    std::unordered_map<std::string, int> exact, plain;
    const std::vector<bool> animated = source.AnimatedNodes();
    int moving = 0;
    for (size_t i = 0; i < source.nodes.size(); ++i) {
        if (!animated[i] || ModelRig::IsHelper(source.nodes[i])) continue;
        ++moving;
        exact.emplace(source.nodes[i].name, static_cast<int>(i));
        plain.emplace(PlainBoneName(source.nodes[i].name), static_cast<int>(i));
    }

    ModelRetarget made;
    made.matches.resize(target.nodes.size());
    std::vector<bool> used(source.nodes.size(), false);
    int bones = 0, matched = 0;

    const std::vector<Matrix4> sourceRest = RestPlaces(source);
    const std::vector<Matrix4> targetRest = RestPlaces(target);
    const auto distance = [](const Matrix4& a, const Matrix4& b) {
        return std::hypot(static_cast<double>(a.m[0][3]) - b.m[0][3], static_cast<double>(a.m[1][3]) - b.m[1][3], static_cast<double>(a.m[2][3]) - b.m[2][3]);
    };
    double sourceLength = 0.0, targetLength = 0.0;

    for (size_t i = 0; i < target.nodes.size(); ++i) {
        if (!isBone[i] || ModelRig::IsHelper(target.nodes[i])) continue;
        ++bones;

        auto found = exact.find(target.nodes[i].name);
        if (found == exact.end()) {
            const std::string name = PlainBoneName(target.nodes[i].name);
            if (name.empty() || (found = plain.find(name)) == plain.end()) continue;
        }
        if (used[found->second]) continue;
        used[found->second] = true;
        ++matched;

        int above = target.nodes[i].parent;
        while (above >= 0 && made.matches[above].source == -1) above = target.nodes[above].parent;
        made.matches[i] = {found->second, above < 0};

        if (above < 0) continue;
        sourceLength += distance(sourceRest[found->second], sourceRest[made.matches[above].source]);
        targetLength += distance(targetRest[i], targetRest[above]);
    }

    if (sourceLength > 0.0 && targetLength > 0.0) made.size = static_cast<float>(targetLength / sourceLength);
    // Half of them, so one without fingers still gets a clip that moves them.
    made.fits = matched > 0 && matched * 2 >= std::min(moving, bones);
    return made;
}

std::vector<ModelNodePose> ModelRetarget::Apply(const ModelRig& source, const ModelRig& target, const std::vector<ModelNodePose>& pose) const {
    std::vector<ModelNodePose> result = target.RestPose();
    if (matches.size() != target.nodes.size() || pose.size() != source.nodes.size()) return result;

    // Every bone ends up turned the way the source's is, seen from outside the
    // model. For the same skeleton that's copying it, and it also holds when a
    // file has other nodes in between.
    std::vector<BoneRotation> sourceTurned(source.nodes.size());
    std::vector<Matrix4> sourcePlaces(source.nodes.size());
    std::vector<bool> moved(source.nodes.size());
    std::vector<bool> carried(source.nodes.size()); // moved by anything above it
    for (size_t i = 0; i < source.nodes.size(); ++i) {
        const int parent = source.nodes[i].parent;
        const Matrix4 local = pose[i].animated ? ToMatrix(pose[i]) : source.nodes[i].rest;
        sourceTurned[i] = parent >= 0 ? Turn(sourceTurned[parent], RotationOf(pose[i])) : RotationOf(pose[i]);
        sourcePlaces[i] = parent >= 0 ? sourcePlaces[parent] * local : local;
        moved[i] = pose[i].animated || (parent >= 0 && moved[parent] && ModelRig::IsHelper(source.nodes[parent]));
        carried[i] = pose[i].animated || (parent >= 0 && carried[parent]);
    }

    std::vector<BoneRotation> targetTurned(target.nodes.size());
    std::vector<Matrix4> targetPlaces(target.nodes.size()); // of what's above a carrying bone, so at rest
    for (size_t i = 0; i < target.nodes.size(); ++i) {
        const int parent = target.nodes[i].parent;
        const Match& match = matches[i];
        ModelNodePose& node = result[i];
        const auto turnedAbove = parent >= 0 ? targetTurned[parent] : BoneRotation{};

        if (match.source != -1 && (match.carries ? carried[match.source] : moved[match.source])) {
            node.animated = true;
            const BoneRotation local = Turn(TurnBack(turnedAbove), sourceTurned[match.source]);
            std::copy_n(local.q, 4, node.rotation);

            const ModelNodePose& from = pose[match.source];
            const ModelNodePose& rest = source.nodes[match.source].restPose;
            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(rest.scale[axis]) > 1e-8f) node.scale[axis] *= from.scale[axis] / rest.scale[axis];
                // Parts without a skin can slide, a skeleton's bones can't.
                if (!target.HasBones()) node.position[axis] += (from.position[axis] - rest.position[axis]) * size;
            }

            if (target.HasBones() && match.carries) {
                const Matrix4& place = sourcePlaces[match.source];
                const float at[3] = {place.m[0][3] * size, place.m[1][3] * size, place.m[2][3] * size};
                const std::optional<Matrix4> back = parent >= 0 ? Matrix4::Invert(targetPlaces[parent]) : std::optional(Matrix4::Identity());
                for (int row = 0; back.has_value() && row < 3; ++row)
                    node.position[row] = back->m[row][0] * at[0] + back->m[row][1] * at[1] + back->m[row][2] * at[2] + back->m[row][3];
            }
        }

        targetTurned[i] = Turn(turnedAbove, RotationOf(node));
        const Matrix4 local = node.animated ? ToMatrix(node) : target.nodes[i].rest;
        targetPlaces[i] = parent >= 0 ? targetPlaces[parent] * local : local;
    }
    return result;
}

namespace {
    const ModelRig* KeepRig(const std::string& modelReference, const ModelCache::Result& loaded) {
        LoadedRig entry;
        entry.writeTime = WriteTime(modelReference);
        if (loaded.model != nullptr) entry.rig = std::make_unique<ModelRig>(loaded.model->rig);
        else spdlog::error("Model animations of '{}' could not be loaded: {}", modelReference, loaded.error);

        return LoadedRigs().emplace(modelReference, std::move(entry)).first->second.rig.get();
    }
}

namespace ModelRigs {
    const ModelRig* Find(const std::string& modelReference, bool& loading) {
        loading = false;
        if (modelReference.empty()) return nullptr;
        if (const auto found = LoadedRigs().find(modelReference); found != LoadedRigs().end()) return found->second.rig.get();

        const std::optional<ModelCache::Result> loaded = ModelCache::Find(modelReference);
        loading = !loaded.has_value();
        return loading ? nullptr : KeepRig(modelReference, *loaded);
    }

    const ModelRig* Get(const std::string& modelReference) {
        if (modelReference.empty()) return nullptr;

        if (const auto found = LoadedRigs().find(modelReference); found != LoadedRigs().end()) return found->second.rig.get();
        return KeepRig(modelReference, ModelCache::Get(modelReference));
    }

    const ModelRetarget* Retarget(const std::string& source, const std::string& target) {
        if (const auto made = Retargets().find({source, target}); made != Retargets().end()) return &made->second;

        const auto from = LoadedRigs().find(source);
        const auto to = LoadedRigs().find(target);
        if (from == LoadedRigs().end() || to == LoadedRigs().end() || from->second.rig == nullptr || to->second.rig == nullptr) return nullptr;
        return &Retargets().emplace(std::pair(source, target), ModelRetarget::Make(*from->second.rig, *to->second.rig)).first->second;
    }

    void Provide(const std::string& modelReference, ModelRig rig) {
        std::erase_if(Retargets(), [&](const auto& made) { return made.first.first == modelReference || made.first.second == modelReference; });
        LoadedRigs()[modelReference] = {std::make_unique<ModelRig>(std::move(rig)), WriteTime(modelReference)};
    }

    void Invalidate(const std::string& modelReference) {
        LoadedRigs().erase(modelReference);
        Retargets().clear();
    }

    void ForgetChanged() {
        Retargets().clear();
        std::erase_if(LoadedRigs(), [](const auto& entry) {
            return entry.second.rig == nullptr || entry.second.writeTime != WriteTime(entry.first);
        });
    }
}
