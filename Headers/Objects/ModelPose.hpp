#ifndef TILKY_ENGINE_MODELPOSE_HPP
#define TILKY_ENGINE_MODELPOSE_HPP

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
};

#endif //TILKY_ENGINE_MODELPOSE_HPP
