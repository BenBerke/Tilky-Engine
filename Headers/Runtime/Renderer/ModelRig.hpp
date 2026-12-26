#ifndef TILKY_ENGINE_MODELRIG_HPP
#define TILKY_ENGINE_MODELRIG_HPP

#include <string>
#include <string_view>
#include <vector>

#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Objects/ModelPose.hpp"

// What moves in a model: its nodes and the animation clips stored in its file
// (ModelLoader fills this in). No geometry, so playing an animation doesn't
// need the renderer.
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

        // Root motion, on models with bones: the node that carries the whole
        // body away from where the clip starts. -1 = the clip stays there.
        int travelNode = -1;
        float travelStart[3]{};
        // Times how far the node is from travelStart: the sideways and
        // forward part of it, which playing In Place takes off.
        float travelRemoval[3][3]{};
    };

    // One bone of a bent mesh.
    struct Joint {
        int node = -1; // -1 = the part's own node: vertices no bone moves
        Matrix4 offset = Matrix4::Identity(); // from the mesh to the bone, as it was modelled
    };

    std::vector<Node> nodes;
    std::vector<Clip> clips;
    std::vector<int> partNodes; // the node of each ModelData::draws entry
    std::vector<int> partSkins; // and its skin, -1 = moves as a whole
    std::vector<std::vector<Joint>> skins; // ModelVertexSkin::bones points into one
    // Fits the model in its 1-unit box. Measured once on the resting model,
    // so it doesn't change size while it moves.
    Matrix4 normalization = Matrix4::Identity();

    [[nodiscard]] bool HasBones() const { return !skins.empty(); }

    // Fills in every clip's travelNode. Once the rest is there.
    void FindTravel();

    // -1 when there's none.
    [[nodiscard]] int FindClip(std::string_view name) const;

    [[nodiscard]] std::vector<ModelNodePose> RestPose() const;

    // The clip at `time`, held at its ends. The resting pose for a bad index.
    // `inPlace` keeps the body where the clip starts, seen from above.
    [[nodiscard]] std::vector<ModelNodePose> Sample(int clip, float time, bool inPlace = false) const;

    // `from` at 0, `to` at 1. `to` alone when they're for different models.
    [[nodiscard]] std::vector<ModelNodePose> Blend(const std::vector<ModelNodePose>& from, const std::vector<ModelNodePose>& to, float amount) const;

    // Where every part and bone is.
    [[nodiscard]] ModelPose Place(const std::vector<ModelNodePose>& pose) const;
};

// Rigs by model reference (relative to Assets, with extension). Loaded on
// first use and kept, so entities sharing a model share one.
namespace ModelRigs {
    // nullptr when the model can't be read (logged once).
    const ModelRig* Get(const std::string& modelReference);

    // Doesn't wait: nullptr with `loading` set while the model is read in the
    // background.
    const ModelRig* Find(const std::string& modelReference, bool& loading);

    // The renderer just read the model: no need to read it again.
    void Provide(const std::string& modelReference, ModelRig rig);

    void Invalidate(const std::string& modelReference);

    // Forgets the ones whose file changed since, and those that failed.
    // Pointers from Get are void after this.
    void ForgetChanged();
}

#endif //TILKY_ENGINE_MODELRIG_HPP
