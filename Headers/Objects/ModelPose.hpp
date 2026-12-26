#ifndef TILKY_ENGINE_MODELPOSE_HPP
#define TILKY_ENGINE_MODELPOSE_HPP

#include <cstdint>
#include <vector>

// Where one node of a model is, relative to its parent. Kept apart rather
// than as a matrix, so two poses can be blended.
struct ModelNodePose {
    float position[3] = {0.0f, 0.0f, 0.0f};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // quaternion, x y z w
    float scale[3] = {1.0f, 1.0f, 1.0f};
    // False: nothing moves it, so it keeps the model file's own matrix
    // (which can hold a skew that the three above can't).
    bool animated = false;
};

// One drawn part of a posed model, column major: what the renderers upload.
struct ModelPartPose {
    float localMatrix[16]{};
    float localNormalMatrix[9]{};
    // Bent by bones: its first in ModelPose::bones, and the matrices above
    // aren't used. -1 = moves as a whole.
    int firstBone = -1;
};

// Takes a vertex of the mesh file to where one bone puts it: the top three
// rows, as Rendering.vs.glsl's modelBones reads them.
struct ModelBone {
    float rows[3][4]{};
};

// The bones a vertex follows (into its part's bones) and how much, adding up
// to 65535. Rendering.vs.glsl's modelSkin.
struct ModelVertexSkin {
    std::uint16_t bones[4]{};
    std::uint16_t weights[4]{};
};
static_assert(sizeof(ModelVertexSkin) == 16);

// Everything a renderer needs to draw a model in one pose.
struct ModelPose {
    std::vector<ModelPartPose> parts; // in the order of ModelData::draws
    std::vector<ModelBone> bones;     // every bent part's, one after the other

    void clear() {
        parts.clear();
        bones.clear();
    }
};

// What the vertex shader does, for the CPU. `bones` starts at the part's first.
inline ModelBone BlendBones(const ModelBone* bones, const ModelVertexSkin& skin) {
    ModelBone blended;
    for (int i = 0; i < 4; ++i) {
        if (skin.weights[i] == 0) continue;
        const float weight = static_cast<float>(skin.weights[i]) / 65535.0f;
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 4; ++column) blended.rows[row][column] += bones[skin.bones[i]].rows[row][column] * weight;
    }
    return blended;
}

#endif //TILKY_ENGINE_MODELPOSE_HPP
