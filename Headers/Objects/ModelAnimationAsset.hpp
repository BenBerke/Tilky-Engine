#ifndef TILKY_ENGINE_MODELANIMATIONASSET_HPP
#define TILKY_ENGINE_MODELANIMATIONASSET_HPP

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "FlipbookAsset.hpp"

// How a 3D model's animation clips play, stored in a .modelanim file (BSON):
// one file per model, for all of its clips. The movement itself stays in the
// model file, so exporting the model again from Blender keeps everything
// here (a clip that was renamed there loses its settings).
//
// Playback state lives on each ComponentModelAnimation, so many entities can
// share one file.

// Something that happens at a moment of a clip.
struct ModelClipCall {
    float time = 0.0f; // seconds into the clip

    // Name of a script function called on the owner entity's scripts, with
    // the clip's name. Empty = none.
    std::string eventFunction;

    // Dispatches run after it.
    std::vector<FlipbookFrameCall> calls;
};

// What to do with a clip that carries the body away from where it starts
// (only on models with bones). The entity itself never moves with it.
enum class ModelRootMotion : int {
    InPlace,   // stays above the entity: no sideways or forward movement, only up and down
    AsAuthored // leaves the entity behind, as it was made
};

struct ModelClipSettings {
    std::string clip; // its name in the model file
    FlipbookLoopMode loopMode = FlipbookLoopMode::Loop;
    float speed = 1.0f;
    float blendTime = 0.15f; // seconds to ease into it from the pose before, 0 = at once
    ModelRootMotion rootMotion = ModelRootMotion::InPlace;
    std::vector<ModelClipCall> calls;
};

struct ModelAnimationAsset {
    std::string model; // Assets-relative reference, extension included
    // Only the clips that were changed. The rest play with the defaults.
    std::vector<ModelClipSettings> clips;

    // The clip's settings, or the defaults.
    [[nodiscard]] const ModelClipSettings& SettingsOf(std::string_view clip) const;

    // The clip's settings to change, added when it has none.
    ModelClipSettings& Edit(const std::string& clip);
};

// Where playback is in a clip.
struct ModelClipClock {
    float time = 0.0f;
    int direction = 1; // -1 on the way back of a ping-pong
    // Nothing played yet: calls right at `time` still have to run.
    bool atStart = false;
};

namespace ModelAnimation {
    // Moves `clock` on by `seconds`. `passed(from, to)` gets each stretch it
    // went over: a call at t was reached when from < t <= to, or to <= t <
    // from going backward (see Reached). False when a Once clip got to its
    // end; `leftover` is then the time that was left. Shared by the game and
    // the editor preview.
    bool Advance(ModelClipClock& clock, float length, FlipbookLoopMode mode, float seconds,
                 const std::function<void(float from, float to)>& passed, float& leftover);

    // Whether a call at `time` lies in the stretch. Calls past the clip's end
    // (the model was exported again, shorter) run at the end.
    bool Reached(float time, float length, float from, float to);
}

namespace ModelAnimationIO {
    inline constexpr std::string_view kExtension = ".modelanim";

    bool Load(const std::filesystem::path& file, ModelAnimationAsset& outAsset, std::string* errorMessage = nullptr);
    bool Save(const std::filesystem::path& file, const ModelAnimationAsset& asset, std::string* errorMessage = nullptr);

    // The model was moved or renamed: rewrites every .modelanim in the
    // project that names it. Returns how many.
    int RenameModelReferenceInProject(const std::string& oldReference, const std::string& newReference);
}

// Loaded .modelanim files by Assets-relative reference, like FlipbookLibrary.
namespace ModelAnimationLibrary {
    const ModelAnimationAsset* Get(const std::string& reference);
    void Invalidate(const std::string& reference);
    void Clear();
}

#endif //TILKY_ENGINE_MODELANIMATIONASSET_HPP
