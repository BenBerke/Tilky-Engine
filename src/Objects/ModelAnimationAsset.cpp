#include "Headers/Objects/ModelAnimationAsset.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <memory>
#include <unordered_map>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    // Bumped when the layout changes in a way older engines can't read.
    constexpr int MODEL_ANIMATION_FORMAT_VERSION = 1;

    void SetModelAnimationError(std::string* errorMessage, const std::string& message) {
        if (errorMessage != nullptr) *errorMessage = message;
    }

    json ModelAnimationToJson(const ModelAnimationAsset& asset) {
        json clips = json::array();

        for (const ModelClipSettings& settings : asset.clips) {
            json calls = json::array();
            for (const ModelClipCall& call : settings.calls) {
                json dispatches = json::array();
                for (const FlipbookFrameCall& dispatch : call.calls) dispatches.push_back(FlipbookIO::CallToJson(dispatch));
                calls.push_back({{"time", call.time}, {"eventFunction", call.eventFunction}, {"calls", std::move(dispatches)}});
            }

            clips.push_back({
                {"clip", settings.clip}, {"loopMode", static_cast<int>(settings.loopMode)}, {"speed", settings.speed},
                {"blendTime", settings.blendTime}, {"rootMotion", static_cast<int>(settings.rootMotion)}, {"calls", std::move(calls)}
            });
        }

        return {{"version", MODEL_ANIMATION_FORMAT_VERSION}, {"model", asset.model}, {"clips", std::move(clips)}};
    }

    ModelAnimationAsset ModelAnimationFromJson(const json& data) {
        ModelAnimationAsset asset;
        asset.model = data.value("model", std::string{});

        for (const json& clipJson : data.value("clips", json::array())) {
            ModelClipSettings settings;
            settings.clip = clipJson.value("clip", std::string{});
            settings.loopMode = static_cast<FlipbookLoopMode>(std::clamp(clipJson.value("loopMode", static_cast<int>(settings.loopMode)), 0, 2));
            settings.speed = clipJson.value("speed", settings.speed);
            settings.blendTime = clipJson.value("blendTime", settings.blendTime);
            settings.rootMotion = static_cast<ModelRootMotion>(std::clamp(clipJson.value("rootMotion", static_cast<int>(settings.rootMotion)), 0, 1));

            for (const json& callJson : clipJson.value("calls", json::array())) {
                ModelClipCall call;
                call.time = callJson.value("time", 0.0f);
                call.eventFunction = callJson.value("eventFunction", std::string{});
                for (const json& dispatchJson : callJson.value("calls", json::array())) {
                    if (FlipbookFrameCall dispatch; FlipbookIO::CallFromJson(dispatchJson, dispatch)) call.calls.push_back(std::move(dispatch));
                    else spdlog::warn("Model animation clip '{}': skipped a call with an unknown target", settings.clip);
                }
                settings.calls.push_back(std::move(call));
            }

            asset.clips.push_back(std::move(settings));
        }

        return asset;
    }

    std::unordered_map<std::string, std::unique_ptr<ModelAnimationAsset>>& LoadedModelAnimations() {
        static std::unordered_map<std::string, std::unique_ptr<ModelAnimationAsset>> loaded; // nullptr = failed to load
        return loaded;
    }
}

const ModelClipSettings& ModelAnimationAsset::SettingsOf(const std::string_view clip) const {
    static const ModelClipSettings defaults;
    const auto it = std::ranges::find(clips, clip, &ModelClipSettings::clip);
    return it == clips.end() ? defaults : *it;
}

ModelClipSettings& ModelAnimationAsset::Edit(const std::string& clip) {
    if (const auto it = std::ranges::find(clips, clip, &ModelClipSettings::clip); it != clips.end()) return *it;
    clips.emplace_back().clip = clip;
    return clips.back();
}

namespace ModelAnimation {
    bool Advance(ModelClipClock& clock, const float length, const FlipbookLoopMode mode, float seconds,
                 const std::function<void(float from, float to)>& passed, float& leftover) {
        // Never more laps than this in one go: a stall on a tiny clip.
        constexpr int MAX_LAPS = 64;
        constexpr float BEFORE_START = -1.0f; // so a call at 0 is reached

        leftover = 0.0f;
        clock.time = std::clamp(clock.time, 0.0f, std::max(length, 0.0f));

        float from = clock.time;
        if (clock.atStart) {
            clock.atStart = false;
            if (clock.time <= 0.0f) from = BEFORE_START;
            clock.direction = 1;
        }

        // A pose rather than a movement.
        if (length <= 0.0f) {
            if (from < 0.0f) passed(from, 0.0f);
            leftover = seconds;
            return mode != FlipbookLoopMode::Once;
        }

        if (mode != FlipbookLoopMode::PingPong) clock.direction = 1;

        for (int lap = 0; lap < MAX_LAPS; ++lap) {
            if (clock.direction > 0) {
                const float left = length - clock.time;
                if (seconds < left) {
                    clock.time += seconds;
                    if (clock.time > from) passed(from, clock.time);
                    return true;
                }

                if (length > from) passed(from, length);
                seconds -= left;

                if (mode == FlipbookLoopMode::Once) {
                    clock.time = length;
                    leftover = seconds;
                    return false;
                }
                if (mode == FlipbookLoopMode::Loop) {
                    clock.time = 0.0f;
                    from = BEFORE_START;
                }
                else {
                    clock.time = from = length;
                    clock.direction = -1;
                }
            }
            else {
                if (seconds < clock.time) {
                    clock.time -= seconds;
                    if (clock.time < from) passed(from, clock.time);
                    return true;
                }

                if (from > 0.0f) passed(from, 0.0f);
                seconds -= clock.time;
                clock.time = from = 0.0f;
                clock.direction = 1;
            }
        }
        return true;
    }

    bool Reached(const float time, const float length, const float from, const float to) {
        const float at = std::clamp(time, 0.0f, std::max(length, 0.0f));
        return from <= to ? at > from && at <= to : at >= to && at < from;
    }
}

namespace ModelAnimationIO {
    bool Load(const fs::path& file, ModelAnimationAsset& outAsset, std::string* errorMessage) {
        std::vector<std::uint8_t> bsonData;
        if (!AssetFS::ReadFile(file, bsonData)) {
            SetModelAnimationError(errorMessage, "Could not open model animation file: " + file.string());
            return false;
        }

        try {
            outAsset = ModelAnimationFromJson(json::from_bson(bsonData));
        }
        catch (const std::exception& e) {
            SetModelAnimationError(errorMessage, "Failed to read model animation " + file.string() + ": " + e.what());
            return false;
        }
        return true;
    }

    bool Save(const fs::path& file, const ModelAnimationAsset& asset, std::string* errorMessage) {
        std::vector<std::uint8_t> bsonData;

        try {
            bsonData = json::to_bson(ModelAnimationToJson(asset));
        }
        catch (const std::exception& e) {
            SetModelAnimationError(errorMessage, "Failed to encode model animation " + file.string() + ": " + e.what());
            return false;
        }

        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        if (!stream.is_open()) {
            SetModelAnimationError(errorMessage, "Could not open model animation file for saving: " + file.string());
            return false;
        }

        stream.write(reinterpret_cast<const char*>(bsonData.data()), static_cast<std::streamsize>(bsonData.size()));
        if (!stream) {
            SetModelAnimationError(errorMessage, "Failed to write model animation file: " + file.string());
            return false;
        }
        return true;
    }

    int RenameModelReferenceInProject(const std::string& oldReference, const std::string& newReference) {
        if (oldReference == newReference) return 0;

        const fs::path assetsPath = ProjectManager::GetAssetsPath();
        int rewritten = 0;

        const std::shared_ptr<const AssetFileIndex::FileList> files = AssetFileIndex::Files(assetsPath);
        for (const fs::path& file : *files) {
            std::string extension = file.extension().string();
            std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (extension != kExtension) continue;

            ModelAnimationAsset asset;
            std::string error;
            if (!Load(file, asset, &error)) {
                spdlog::warn("Model rename: skipped a model animation that could not be read: {}", error);
                continue;
            }
            if (asset.model != oldReference) continue;

            asset.model = newReference;
            if (!Save(file, asset, &error)) {
                spdlog::error("Model rename: {}", error);
                continue;
            }

            ModelAnimationLibrary::Invalidate(file.lexically_relative(assetsPath).generic_string());
            ++rewritten;
        }
        return rewritten;
    }
}

namespace ModelAnimationLibrary {
    const ModelAnimationAsset* Get(const std::string& reference) {
        if (reference.empty()) return nullptr;

        auto& loaded = LoadedModelAnimations();
        if (const auto found = loaded.find(reference); found != loaded.end()) return found->second.get();

        auto asset = std::make_unique<ModelAnimationAsset>();
        std::string error;
        if (!ModelAnimationIO::Load(ProjectManager::GetAssetsPath() / reference, *asset, &error)) {
            spdlog::error("Model animation '{}' could not be loaded: {}", reference, error);
            asset.reset();
        }
        return loaded.emplace(reference, std::move(asset)).first->second.get();
    }

    void Invalidate(const std::string& reference) {
        LoadedModelAnimations().erase(reference);
    }

    void Clear() {
        LoadedModelAnimations().clear();
    }
}
