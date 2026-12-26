#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct ModelPose;
struct ModelRig;

namespace ModelLoader {
    struct ModelData;
}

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

    // From where a Scene is drawn. Angles in degrees; yaw 0 is the model's
    // front, pitch is how far above.
    struct View {
        float yaw = 35.0f;
        float pitch = 25.0f;

        // What fills the picture. A radius of 0 fits the model as it's drawn.
        float centre[3] = {0.0f, 0.0f, 0.0f};
        float radius = 0.0f;
    };

    // A model kept in memory, to draw many times: the Model Animation
    // editor's preview.
    class Scene {
    public:
        Scene();
        ~Scene();
        Scene(Scene&&) noexcept;
        Scene& operator=(Scene&&) noexcept;

        bool Load(const std::string& modelReference, std::string& errorMessage);
        // Reads it in the background: std::nullopt while that goes on, then
        // whether it could be. Call again until then.
        std::optional<bool> TryLoad(const std::string& modelReference, std::string& errorMessage);
        [[nodiscard]] const ModelRig& Rig() const;

        // Points `view` at the box around everywhere the clip takes the
        // model, so it stays in the picture and keeps its size. -1 = at rest.
        // `inPlace` as in ModelRig::Sample.
        void Frame(int clip, bool inPlace, View& view) const;

        // `pose` places the model (ModelRig::Place), empty = at rest. `smooth` softens the edges, at 4 times the work.
        // False, and says why, when there's nothing to draw.
        bool Draw(const View& view, const ModelPose& pose, bool smooth, int size,
                  std::vector<unsigned char>& outRGBA, std::string& errorMessage);

    private:
        bool Show(std::shared_ptr<const ModelLoader::ModelData> model);

        struct Data;
        std::unique_ptr<Data> data;
    };
}
