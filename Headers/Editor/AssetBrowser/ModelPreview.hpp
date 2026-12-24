#pragma once

#include <string>
#include <vector>

// Asset Browser thumbnails of 3D models (model files, and prefabs with a
// Model component). Drawn on the CPU, so it works the same on every renderer
// and on EditorTextureCache's worker threads: an orthographic three-quarter
// view from the front right, lit by one light, on a transparent background,
// with the model's textures and material colours.
namespace ModelPreview {
    // Renders `modelReference` (relative to Assets, extension included, as
    // ComponentModel::fileName stores it) into `outRGBA`, `size` x `size`
    // RGBA8 pixels, top row first. False when the model can't be read or has
    // no triangles; `errorMessage` then says why. Thread safe.
    bool Render(const std::string& modelReference, int size, std::vector<unsigned char>& outRGBA, std::string& errorMessage);
}
