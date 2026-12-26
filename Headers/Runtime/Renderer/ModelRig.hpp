#ifndef TILKY_ENGINE_MODELRIG_HPP
#define TILKY_ENGINE_MODELRIG_HPP

#include <string>
#include <string_view>
#include <vector>

#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Objects/ModelPose.hpp"

// What moves in a model: its nodes and the animation clips stored in its file
// (ModelLoader fills this in). No geometry, so playing an animation doesn't
// need the renderer. Only whole parts move: bones aren't supported yet.
struct ModelRig {
    struct Node {
        std::string name;
        int parent = -1; // always before this one in the list
        Matrix4 rest = Matrix4::Identity();
        ModelNodePose restPose;
    };

    struct VectorKey {
        float time = 0.0f; // seconds
        float value[3]{};
        bool step = false; // holds until the next key
    };

    struct RotationKey {
        float time = 0.0f;
        float value[4]{};
        bool step = false;
    };

    // How one node moves in a clip.
    struct Channel {
        int node = 0;
        std::vector<VectorKey> positions;
        std::vector<RotationKey> rotations;
        std::vector<VectorKey> scales;
    };

    struct Clip {
        std::string name; // unique in the model, never empty
        float length = 0.0f; // seconds
        std::vector<Channel> channels;
    };

    std::vector<Node> nodes;
    std::vector<Clip> clips;
    std::vector<int> partNodes; // the node of each ModelData::draws entry
    // Fits the model in its 1-unit box. Measured once on the resting model,
    // so it doesn't change size while it moves.
    Matrix4 normalization = Matrix4::Identity();
    bool hasBones = false; // some mesh bends with bones, which stays still for now

    // -1 when there's none.
    [[nodiscard]] int FindClip(std::string_view name) const;

    [[nodiscard]] std::vector<ModelNodePose> RestPose() const;

    // The clip at `time`, held at its ends. The resting pose for a bad index.
    [[nodiscard]] std::vector<ModelNodePose> Sample(int clip, float time) const;

    // `from` at 0, `to` at 1. `to` alone when they're for different models.
    [[nodiscard]] std::vector<ModelNodePose> Blend(const std::vector<ModelNodePose>& from, const std::vector<ModelNodePose>& to, float amount) const;

    // Where every part is drawn, in the order of ModelData::draws.
    [[nodiscard]] std::vector<Matrix4> PartTransforms(const std::vector<ModelNodePose>& pose) const;
    [[nodiscard]] std::vector<ModelPartPose> PartPoses(const std::vector<ModelNodePose>& pose) const;
};

// Rigs by model reference (relative to Assets, with extension). Loaded on
// first use and kept, so entities sharing a model share one.
namespace ModelRigs {
    // nullptr when the model can't be read (logged once).
    const ModelRig* Get(const std::string& modelReference);

    // The renderer just read the model: no need to read it again.
    void Provide(const std::string& modelReference, ModelRig rig);

    void Invalidate(const std::string& modelReference);

    // Forgets the ones whose file changed since, and those that failed.
    // Pointers from Get are void after this.
    void ForgetChanged();
}

#endif //TILKY_ENGINE_MODELRIG_HPP
