#ifndef TILKY_ENGINE_MODELCACHE_HPP
#define TILKY_ENGINE_MODELCACHE_HPP

#include <memory>
#include <optional>
#include <string>

#include "Headers/Runtime/Renderer/ModelLoader.hpp"

// Reads model files once for everyone who needs them: the renderer, clips,
// the Asset Browser's pictures and the Model Animation editor. Whoever asks
// while a file is being read shares that read. A model stays for a few
// seconds after it was last asked for; users keep what they need longer.
//
// Thread safe. A model is named as ComponentModel::fileName names it.
namespace ModelCache {
    struct Result {
        // Its textures are decoded (ModelTextureSource::rgbaPixels), except
        // ones that can't be. nullptr when the model can't be read.
        std::shared_ptr<const ModelLoader::ModelData> model;
        std::string error; // why
    };

    // Reads it on a background thread. std::nullopt until that's done: ask again.
    std::optional<Result> Find(const std::string& fileName);

    // Waits for it. `keep` false doesn't hold on to it for the next one who
    // asks: for reading many models in a row.
    Result Get(const std::string& fileName, bool keep = true);

    // Lets go of the ones nobody asked for lately. Call once per frame.
    void ReleaseUnused();

    // Stops the background threads. The cache works again afterwards.
    void Shutdown();
}

#endif //TILKY_ENGINE_MODELCACHE_HPP
