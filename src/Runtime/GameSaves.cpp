#include "Headers/Runtime/GameSaves.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <unordered_map>
#include <utility>

#include <spdlog/spdlog.h>

#include "Headers/Engine/BuildVariant.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/SaveSystem.hpp"
#include "Headers/Runtime/SaveWriter.hpp"

namespace {
    namespace fs = std::filesystem;
    using json = nlohmann::json;

    std::optional<GameSaves::PendingSave> requestedSave;
    std::optional<std::string> requestedLoad;

    fs::path PathOf(const std::string& slot) {
        return SaveSystem::Folder() / (slot + GameSaves::EXTENSION);
    }

    // Saves read either way, whichever wrote them: JSON starts with '{',
    // BSON with its length.
    std::optional<json> ReadDocument(const fs::path& path, std::string* errorMessage) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            if (errorMessage) *errorMessage = "there is no save file " + path.string();
            return std::nullopt;
        }

        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

        try {
            if (!bytes.empty() && bytes.front() == '{') return json::parse(bytes);
            return json::from_bson(bytes);
        }
        catch (const json::exception& e) {
            if (errorMessage) *errorMessage = "the save file " + path.string() + " can't be read: " + e.what();
            return std::nullopt;
        }
    }

    std::string LocalDate(const std::int64_t seconds) {
        const std::time_t time = static_cast<std::time_t>(seconds);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &time);
#else
        localtime_r(&time, &local);
#endif
        char text[32];
        std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local);
        return text;
    }

    GameSaves::Info InfoFrom(const std::string& slot, const json& save) {
        GameSaves::Info info;
        info.slot = slot;
        const json header = save.value("info", json::object());
        info.title = header.value("title", std::string());
        info.level = header.value("level", std::string());
        info.time = header.value("time", std::int64_t{0});
        info.date = LocalDate(info.time);
        if (info.title.empty()) info.title = info.level;
        return info;
    }

    // Reading a whole save to list it is slow for big levels: kept per file
    // while its size and time don't change.
    struct CachedInfo {
        fs::file_time_type written;
        std::uintmax_t size = 0;
        GameSaves::Info info;
    };
    std::unordered_map<std::string, CachedInfo> infoCache;

    // Saves the writer thread hasn't finished. They count as saved already:
    // a script sees its save from the next frame on, as if it were on disk.
    struct PendingWrite {
        std::uint64_t number = 0; // the slot's newest save has the highest
        GameSaves::Info info;
    };
    std::unordered_map<std::string, PendingWrite> pendingWrites;
    std::uint64_t writeCount = 0;

    // Guards infoCache and pendingWrites, which the writer thread updates
    // when a save is on disk. Never held while reading or writing a file.
    std::mutex infoMutex;

    std::optional<GameSaves::Info> PendingInfo(const std::string& slot) {
        const std::lock_guard lock(infoMutex);
        const auto it = pendingWrites.find(slot);
        return it != pendingWrites.end() ? std::optional(it->second.info) : std::nullopt;
    }

    // On the writer thread.
    bool WriteFile(const fs::path& path, GameSaves::Snapshot snapshot) {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);

        try {
            const json save = GameSaves::ToJson(std::move(snapshot));

            if (BuildVariant::IsStandalone()) {
                const std::vector<std::uint8_t> bytes = json::to_bson(save);
                return SaveWriter::ReplaceFile(path, reinterpret_cast<const char*>(bytes.data()), bytes.size());
            }

            // Floats that went through Lua or physics can be NaN or
            // infinite, which JSON has no words for: dump writes null.
            const std::string text = save.dump(1, ' ', false, json::error_handler_t::replace);
            return SaveWriter::ReplaceFile(path, text.data(), text.size());
        }
        catch (const std::exception& e) {
            spdlog::error("Game.SaveGame: {}", e.what());
            return false;
        }
    }

    // ── Vectors ─────────────────────────────────────────────────────────────

    json V2(const Vector2& v) { return {v.x, v.y}; }
    json V3(const Vector3& v) { return {v.x, v.y, v.z}; }

    void ReadField(const json& j, const char* key, Vector2& out) {
        if (const auto it = j.find(key); it != j.end() && it->is_array() && it->size() == 2)
            out = {(*it)[0].get<float>(), (*it)[1].get<float>()};
    }

    void ReadField(const json& j, const char* key, Vector3& out) {
        if (const auto it = j.find(key); it != j.end() && it->is_array() && it->size() == 3)
            out = {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()};
    }

    template<typename T>
    void ReadField(const json& j, const char* key, T& out) {
        if (const auto it = j.find(key); it != j.end() && !it->is_null()) {
            if constexpr (std::is_enum_v<T>) out = static_cast<T>(it->get<std::underlying_type_t<T>>());
            else out = it->get<T>();
        }
    }

    // ── Runtime fields the level file doesn't hold ──────────────────────────
    //
    // One entry per component type: the fields systems keep while playing.
    // Keyed by instance ID, which the level data keeps.

    json MoveToJson(const SurfaceMove& m) {
        if (!m.active && !m.retracting) return nullptr;
        return {{"active", m.active}, {"speed", m.speed}, {"gap", m.gap}, {"hasTargetHeight", m.hasTargetHeight},
                {"targetHeight", m.targetHeight}, {"collision", static_cast<int>(m.collision)},
                {"startHeight", m.startHeight}, {"retracting", m.retracting}};
    }

    void MoveFromJson(const json& j, SurfaceMove& m) {
        if (!j.is_object()) return;
        ReadField(j, "active", m.active);
        ReadField(j, "speed", m.speed);
        ReadField(j, "gap", m.gap);
        ReadField(j, "hasTargetHeight", m.hasTargetHeight);
        ReadField(j, "targetHeight", m.targetHeight);
        ReadField(j, "collision", m.collision);
        ReadField(j, "startHeight", m.startHeight);
        ReadField(j, "retracting", m.retracting);
    }

    // A surface's Once animation that was restarted while playing.
    json SurfaceTimingToJson(const SurfaceTexture& texture) {
        if (texture.startTime == 0.0 && !texture.startPending) return nullptr;
        return {{"startTime", texture.startTime}, {"startPending", texture.startPending}};
    }

    void SurfaceTimingFromJson(const json& j, SurfaceTexture& texture) {
        if (!j.is_object()) return;
        ReadField(j, "startTime", texture.startTime);
        ReadField(j, "startPending", texture.startPending);
    }

    template<typename T, typename ToJson>
    json StorageToJson(const std::vector<T>& components, ToJson&& toJson) {
        json out = json::object();
        for (const T& c : components) {
            json fields = toJson(c);
            if (!fields.is_null()) out[std::to_string(c.instanceID)] = std::move(fields);
        }
        return out;
    }

    template<typename Storage, typename FromJson>
    void StorageFromJson(const json& data, const char* key, Storage& storage, FromJson&& fromJson) {
        const auto it = data.find(key);
        if (it == data.end() || !it->is_object()) return;

        for (const auto& [id, fields] : it->items()) {
            const ComponentInstanceID instanceID = std::stoull(id);
            if (auto* component = storage.GetInstance(instanceID)) fromJson(fields, *component);
        }
    }
}

namespace GameSaves {
    std::string SlotProblem(const std::string& slot) {
        return SaveSystem::FileNameProblem(slot);
    }

    void RequestSave(const std::string& slot, const std::string& title) {
        requestedSave = PendingSave{slot, title};
    }

    bool RequestLoad(const std::string& slot) {
        // A save asked for this frame is written before the load runs.
        if (!Exists(slot) && !(requestedSave && requestedSave->slot == slot)) return false;
        requestedLoad = slot;
        return true;
    }

    std::optional<PendingSave> TakeRequestedSave() {
        return std::exchange(requestedSave, std::nullopt);
    }

    std::optional<std::string> TakeRequestedLoad() {
        return std::exchange(requestedLoad, std::nullopt);
    }

    void ClearRequests() {
        requestedSave.reset();
        requestedLoad.reset();

        const std::lock_guard lock(infoMutex);
        infoCache.clear();
    }

    bool Exists(const std::string& slot) {
        if (PendingInfo(slot)) return true;

        std::error_code ec;
        return fs::is_regular_file(PathOf(slot), ec);
    }

    bool Delete(const std::string& slot) {
        // A save still being written would come back after the delete.
        if (PendingInfo(slot)) SaveWriter::Finish();

        std::error_code ec;
        {
            const std::lock_guard lock(infoMutex);
            infoCache.erase(slot);
        }
        return fs::remove(PathOf(slot), ec);
    }

    std::optional<Info> GetInfo(const std::string& slot) {
        if (std::optional<Info> pending = PendingInfo(slot)) return pending;

        const fs::path path = PathOf(slot);
        std::error_code ec;
        const fs::file_time_type written = fs::last_write_time(path, ec);
        if (ec) return std::nullopt;
        const std::uintmax_t size = fs::file_size(path, ec);
        if (ec) return std::nullopt;

        {
            const std::lock_guard lock(infoMutex);
            if (const auto it = infoCache.find(slot); it != infoCache.end() && it->second.written == written && it->second.size == size)
                return it->second.info;
        }

        const std::optional<json> save = ReadDocument(path, nullptr);
        if (!save || !save->is_object()) return std::nullopt;

        Info info = InfoFrom(slot, *save);
        const std::lock_guard lock(infoMutex);
        infoCache[slot] = {written, size, info};
        return info;
    }

    std::vector<Info> List() {
        std::vector<Info> saves;

        // The ones being written first: a new slot may not be on disk yet.
        {
            const std::lock_guard lock(infoMutex);
            for (const auto& [slot, pending] : pendingWrites) saves.push_back(pending.info);
        }
        const std::size_t pendingCount = saves.size();

        std::error_code ec;
        for (fs::directory_iterator it(SaveSystem::Folder(), ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file() || it->path().extension() != EXTENSION) continue;

            const std::string slot = it->path().stem().string();
            if (!SlotProblem(slot).empty()) continue;
            if (std::any_of(saves.begin(), saves.begin() + static_cast<std::ptrdiff_t>(pendingCount),
                            [&](const Info& info) { return info.slot == slot; })) continue;
            if (std::optional<Info> info = GetInfo(slot)) saves.push_back(std::move(*info));
        }

        std::ranges::sort(saves, [](const Info& a, const Info& b) {
            return a.time != b.time ? a.time > b.time : a.slot < b.slot;
        });
        return saves;
    }

    Snapshot Capture(Level& level, const std::string& slot, const std::string& title) {
        const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        json globals = json::object();
        for (const auto& [id, value] : GlobalEventVariables::Values()) globals[std::to_string(id)] = value;

        Snapshot snapshot;
        snapshot.info = {slot, title.empty() ? level.name : title, level.name, now, LocalDate(now)};
        snapshot.state["time"] = {{"time", GameTime::time}, {"unscaledTime", GameTime::unscaledTime},
                                  {"frameCount", GameTime::frameCount}, {"timeScale", GameTime::timeScale}};
        snapshot.state["globalVariables"] = std::move(globals);
        // Before the systems: that runs OnSaveGame, which may change the level.
        snapshot.level = std::make_shared<const Level>(level);
        snapshot.state["systems"] = LevelSystem::CaptureSavedState(level);
        return snapshot;
    }

    json ToJson(Snapshot snapshot) {
        const Info& info = snapshot.info;
        json save = std::move(snapshot.state);
        save["format"] = FORMAT_VERSION;
        save["info"] = {{"slot", info.slot}, {"title", info.title}, {"level", info.level}, {"time", info.time}};
        save["level"] = LevelSerialization::LevelToJson(*snapshot.level);
        save["levelRuntime"] = CaptureLevelRuntime(*snapshot.level);
        return save;
    }

    void Write(Snapshot snapshot) {
        const Info info = snapshot.info;
        const std::string slot = info.slot;
        const fs::path path = PathOf(slot);

        std::uint64_t number;
        {
            const std::lock_guard lock(infoMutex);
            number = ++writeCount;
            pendingWrites[slot] = {number, info};
        }

        SaveWriter::Queue(path, [slot, path, info, number, snapshot = std::move(snapshot)]() mutable {
            const bool written = WriteFile(path, std::move(snapshot));

            std::error_code timeError, sizeError;
            const fs::file_time_type time = fs::last_write_time(path, timeError);
            const std::uintmax_t size = fs::file_size(path, sizeError);

            {
                const std::lock_guard lock(infoMutex);
                // Known without reading the save back, which is as slow as writing it.
                if (written && !timeError && !sizeError) infoCache[slot] = {time, size, info};
                else infoCache.erase(slot);

                // Unless the slot was saved again meanwhile.
                if (const auto it = pendingWrites.find(slot); it != pendingWrites.end() && it->second.number == number)
                    pendingWrites.erase(it);
            }

            if (written) spdlog::info("Saved the game to \"{}\"", slot);
            else spdlog::error("Game.SaveGame: couldn't write {}", path.string());
        });
    }

    bool Read(const std::string& slot, json& outSave, std::string* errorMessage) {
        if (PendingInfo(slot)) SaveWriter::Finish();

        std::optional<json> save = ReadDocument(PathOf(slot), errorMessage);
        if (!save) return false;

        if (!save->is_object() || !save->contains("level")) {
            if (errorMessage) *errorMessage = "\"" + slot + "\" is not a saved game";
            return false;
        }

        if (save->value("format", 0) > FORMAT_VERSION) {
            if (errorMessage) *errorMessage = "\"" + slot + "\" was saved by a newer version of the engine";
            return false;
        }

        outSave = std::move(*save);
        return true;
    }

    json CaptureLevelRuntime(const Level& level) {
        json out;

        json layouts = json::object();
        for (const Entity& entity : level.entities)
            if (entity.layoutID != 0) layouts[std::to_string(entity.id)] = entity.layoutID;
        out["entityLayouts"] = std::move(layouts);
        out["hiddenUILayouts"] = level.hiddenUILayouts;
        out["surfaceClock"] = level.surfaceClock;
        out["skySpin"] = level.sky.spin;

        json sectors = json::array();
        for (const Sector& sector : level.sectors) {
            json s;
            if (sector.lightFade.active)
                s["lightFade"] = {{"from", V3(sector.lightFade.from)}, {"to", V3(sector.lightFade.to)},
                                  {"elapsed", sector.lightFade.elapsed}, {"duration", sector.lightFade.duration}};

            json floors = json::array();
            bool anyFloor = false;
            for (const SectorFloor& floor : sector.floors) {
                json f;
                if (json m = MoveToJson(floor.floorMove); !m.is_null()) f["floorMove"] = std::move(m);
                if (json m = MoveToJson(floor.ceilingMove); !m.is_null()) f["ceilingMove"] = std::move(m);
                if (json t = SurfaceTimingToJson(floor.floor.texture); !t.is_null()) f["floorTiming"] = std::move(t);
                if (json t = SurfaceTimingToJson(floor.ceiling.texture); !t.is_null()) f["ceilingTiming"] = std::move(t);
                anyFloor = anyFloor || !f.is_null();
                floors.push_back(std::move(f));
            }
            if (anyFloor) s["floors"] = std::move(floors);

            if (!s.is_null()) {
                s["id"] = sector.id;
                sectors.push_back(std::move(s));
            }
        }
        out["sectors"] = std::move(sectors);

        json walls = json::array();
        for (const Wall& wall : level.walls) {
            json w;
            if (json t = SurfaceTimingToJson(wall.top.texture); !t.is_null()) w["top"] = std::move(t);
            if (json t = SurfaceTimingToJson(wall.middle.texture); !t.is_null()) w["middle"] = std::move(t);
            if (json t = SurfaceTimingToJson(wall.bottom.texture); !t.is_null()) w["bottom"] = std::move(t);
            if (!w.is_null()) {
                w["id"] = wall.id;
                walls.push_back(std::move(w));
            }
        }
        out["walls"] = std::move(walls);

        json components;
        components["rigidbodies"] = StorageToJson(level.rigidbodies.components, [](const ComponentRigidbody& c) -> json {
            return {{"velocity", V3(c.velocity)}, {"isGrounded", c.isGrounded}, {"groundNormal", V3(c.groundNormal)},
                    {"slideNormal", V3(c.slideNormal)}};
        });
        components["playerControllers"] = StorageToJson(level.playerControllers.components, [](const ComponentPlayerController& c) -> json {
            return {{"currentSpeed", c.currentSpeed}, {"viewBobTime", c.viewBobTime}, {"viewBobCurrent", c.viewBobCurrent},
                    {"viewBobOffset", c.viewBobOffset}, {"currentEyeHeight", c.currentEyeHeight},
                    {"airJumpsUsed", c.airJumpsUsed}, {"crouchAmount", c.crouchAmount},
                    {"crouchToggled", c.crouchToggled}, {"crouchScale", c.crouchScale},
                    {"cameraOffset", V3(c.cameraOffset)}, {"cameraMeasured", c.cameraMeasured},
                    {"shownAnimation", c.shownAnimation}};
        });
        components["cameras"] = StorageToJson(level.cameras.components, [](const ComponentCamera& c) -> json {
            return {{"stepOffsetY", c.stepOffsetY}, {"stepOffsetSpeed", c.stepOffsetSpeed},
                    {"entityRotationApplied", c.entityRotationApplied}};
        });
        components["pathfinders"] = StorageToJson(level.pathfinders.components, [](const ComponentPathfinder& c) -> json {
            return {{"destination", V3(c.destination)}, {"targetEntityID", c.targetEntityID},
                    {"last", V2({c.lastX, c.lastZ})}, {"expectedStep", c.expectedStep}, {"moveTimer", c.moveTimer},
                    {"turnTimer", c.turnTimer}, {"pauseTimer", c.pauseTimer}, {"stuckTimer", c.stuckTimer},
                    {"blockedCooldown", c.blockedCooldown}, {"push", V2({c.pushX, c.pushZ})},
                    {"settled", V2({c.settledX, c.settledZ})}, {"moveDirection", c.moveDirection},
                    {"facingOctant", c.facingOctant}, {"driving", c.driving}, {"arrived", c.arrived},
                    {"moving", c.moving}, {"stuck", c.stuck}};
        });
        components["monsterAIs"] = StorageToJson(level.monsterAIs.components, [](const ComponentMonsterAI& c) -> json {
            return {{"lookTimer", c.lookTimer}, {"chaseTimer", c.chaseTimer}, {"reactionLeft", c.reactionLeft},
                    {"lockLeft", c.lockLeft}, {"attackLeft", c.attackLeft}, {"targetID", c.targetID},
                    {"state", static_cast<int>(c.state)}, {"justAttacked", c.justAttacked}, {"justHit", c.justHit},
                    {"started", c.started}, {"animation", static_cast<int>(c.animation)},
                    {"flipbookWasPlaying", c.flipbookWasPlaying}, {"beforeAttackFlipbook", c.beforeAttackFlipbook}};
        });
        components["flipbooks"] = StorageToJson(level.flipbooks.components, [](const ComponentFlipbook& c) -> json {
            // The file too: starting the level puts a list back on its first pick.
            return {{"file", c.flipbookFileName}, {"entry", c.currentEntryID}, {"currentFrame", c.currentFrame}, {"frameTime", c.frameTime}, {"pingPongDirection", c.pingPongDirection},
                    {"playing", c.playing}, {"applyPending", c.applyPending}, {"eventPending", c.eventPending},
                    {"started", c.started}, {"controlled", c.controlled}};
        });
        components["modelAnimations"] = StorageToJson(level.modelAnimations.components, [](const ComponentModelAnimation& c) -> json {
            return {{"file", c.animationFile}, {"clip", c.currentClip}, {"entry", c.currentEntryID}, {"time", c.time}, {"direction", c.direction},
                    {"playing", c.playing}, {"atStart", c.atStart}, {"started", c.started}, {"controlled", c.controlled}};
        });
        components["particleEmitters"] = StorageToJson(level.particleEmitters.components, [](const ComponentParticleEmitter& c) -> json {
            return {{"started", c.started}, {"playing", c.clock.playing}, {"burstDue", c.clock.burstDue},
                    {"cycleTime", c.clock.cycleTime}, {"spawnDebt", c.clock.spawnDebt}};
        });
        components["audioSources"] = StorageToJson(level.audioSources.components, [](const ComponentAudioSource& c) -> json {
            if (!c.isHeld) return nullptr;
            return {{"isHeld", true}};
        });
        out["components"] = std::move(components);

        return out;
    }

    void RestoreLevelRuntime(Level& level, const json& data) {
        if (!data.is_object()) return;

        if (const auto it = data.find("entityLayouts"); it != data.end() && it->is_object())
            for (const auto& [id, layout] : it->items())
                if (Entity* entity = level.GetEntity(static_cast<ID>(std::stoull(id)))) entity->layoutID = layout.get<std::uint64_t>();

        ReadField(data, "hiddenUILayouts", level.hiddenUILayouts);
        ReadField(data, "surfaceClock", level.surfaceClock);
        ReadField(data, "skySpin", level.sky.spin);

        if (const auto it = data.find("sectors"); it != data.end() && it->is_array()) {
            for (const json& s : *it) {
                Sector* sector = level.GetSector(s.value("id", INVALID_ID));
                if (sector == nullptr) continue;

                if (const auto fade = s.find("lightFade"); fade != s.end() && fade->is_object()) {
                    sector->lightFade.active = true;
                    ReadField(*fade, "from", sector->lightFade.from);
                    ReadField(*fade, "to", sector->lightFade.to);
                    ReadField(*fade, "elapsed", sector->lightFade.elapsed);
                    ReadField(*fade, "duration", sector->lightFade.duration);
                }

                if (const auto floors = s.find("floors"); floors != s.end() && floors->is_array()) {
                    for (size_t i = 0; i < floors->size() && i < sector->floors.size(); ++i) {
                        const json& f = (*floors)[i];
                        if (!f.is_object()) continue;
                        SectorFloor& floor = sector->floors[i];
                        if (f.contains("floorMove")) MoveFromJson(f["floorMove"], floor.floorMove);
                        if (f.contains("ceilingMove")) MoveFromJson(f["ceilingMove"], floor.ceilingMove);
                        if (f.contains("floorTiming")) SurfaceTimingFromJson(f["floorTiming"], floor.floor.texture);
                        if (f.contains("ceilingTiming")) SurfaceTimingFromJson(f["ceilingTiming"], floor.ceiling.texture);
                    }
                }
            }
        }

        if (const auto it = data.find("walls"); it != data.end() && it->is_array()) {
            for (const json& w : *it) {
                const auto index = level.wallIDToIndex.find(w.value("id", INVALID_ID));
                if (index == level.wallIDToIndex.end()) continue;
                Wall& wall = level.walls[static_cast<size_t>(index->second)];
                if (w.contains("top")) SurfaceTimingFromJson(w["top"], wall.top.texture);
                if (w.contains("middle")) SurfaceTimingFromJson(w["middle"], wall.middle.texture);
                if (w.contains("bottom")) SurfaceTimingFromJson(w["bottom"], wall.bottom.texture);
            }
        }

        const auto componentsIt = data.find("components");
        if (componentsIt == data.end() || !componentsIt->is_object()) return;
        const json& components = *componentsIt;

        StorageFromJson(components, "rigidbodies", level.rigidbodies, [](const json& j, ComponentRigidbody& c) {
            ReadField(j, "velocity", c.velocity);
            ReadField(j, "isGrounded", c.isGrounded);
            ReadField(j, "groundNormal", c.groundNormal);
            ReadField(j, "slideNormal", c.slideNormal);
        });
        StorageFromJson(components, "playerControllers", level.playerControllers, [](const json& j, ComponentPlayerController& c) {
            ReadField(j, "currentSpeed", c.currentSpeed);
            ReadField(j, "viewBobTime", c.viewBobTime);
            ReadField(j, "viewBobCurrent", c.viewBobCurrent);
            ReadField(j, "viewBobOffset", c.viewBobOffset);
            ReadField(j, "currentEyeHeight", c.currentEyeHeight);
            ReadField(j, "airJumpsUsed", c.airJumpsUsed);
            ReadField(j, "crouchAmount", c.crouchAmount);
            ReadField(j, "crouchToggled", c.crouchToggled);
            ReadField(j, "crouchScale", c.crouchScale);
            ReadField(j, "cameraOffset", c.cameraOffset);
            ReadField(j, "cameraMeasured", c.cameraMeasured);
            ReadField(j, "shownAnimation", c.shownAnimation);
        });
        StorageFromJson(components, "cameras", level.cameras, [](const json& j, ComponentCamera& c) {
            ReadField(j, "stepOffsetY", c.stepOffsetY);
            ReadField(j, "stepOffsetSpeed", c.stepOffsetSpeed);
            ReadField(j, "entityRotationApplied", c.entityRotationApplied);
        });
        StorageFromJson(components, "pathfinders", level.pathfinders, [](const json& j, ComponentPathfinder& c) {
            Vector2 v;
            ReadField(j, "destination", c.destination);
            ReadField(j, "targetEntityID", c.targetEntityID);
            v = {c.lastX, c.lastZ}; ReadField(j, "last", v); c.lastX = v.x; c.lastZ = v.y;
            ReadField(j, "expectedStep", c.expectedStep);
            ReadField(j, "moveTimer", c.moveTimer);
            ReadField(j, "turnTimer", c.turnTimer);
            ReadField(j, "pauseTimer", c.pauseTimer);
            ReadField(j, "stuckTimer", c.stuckTimer);
            ReadField(j, "blockedCooldown", c.blockedCooldown);
            v = {c.pushX, c.pushZ}; ReadField(j, "push", v); c.pushX = v.x; c.pushZ = v.y;
            v = {c.settledX, c.settledZ}; ReadField(j, "settled", v); c.settledX = v.x; c.settledZ = v.y;
            ReadField(j, "moveDirection", c.moveDirection);
            ReadField(j, "facingOctant", c.facingOctant);
            ReadField(j, "driving", c.driving);
            ReadField(j, "arrived", c.arrived);
            ReadField(j, "moving", c.moving);
            ReadField(j, "stuck", c.stuck);
        });
        StorageFromJson(components, "monsterAIs", level.monsterAIs, [](const json& j, ComponentMonsterAI& c) {
            ReadField(j, "lookTimer", c.lookTimer);
            ReadField(j, "chaseTimer", c.chaseTimer);
            ReadField(j, "reactionLeft", c.reactionLeft);
            ReadField(j, "lockLeft", c.lockLeft);
            ReadField(j, "attackLeft", c.attackLeft);
            ReadField(j, "targetID", c.targetID);
            ReadField(j, "state", c.state);
            ReadField(j, "justAttacked", c.justAttacked);
            ReadField(j, "justHit", c.justHit);
            ReadField(j, "started", c.started);
            ReadField(j, "animation", c.animation);
            ReadField(j, "flipbookWasPlaying", c.flipbookWasPlaying);
            ReadField(j, "beforeAttackFlipbook", c.beforeAttackFlipbook);
        });
        StorageFromJson(components, "flipbooks", level.flipbooks, [](const json& j, ComponentFlipbook& c) {
            ReadField(j, "file", c.flipbookFileName);
            ReadField(j, "entry", c.currentEntryID);
            ReadField(j, "currentFrame", c.currentFrame);
            ReadField(j, "frameTime", c.frameTime);
            ReadField(j, "pingPongDirection", c.pingPongDirection);
            ReadField(j, "playing", c.playing);
            ReadField(j, "applyPending", c.applyPending);
            ReadField(j, "eventPending", c.eventPending);
            ReadField(j, "started", c.started);
            ReadField(j, "controlled", c.controlled);
            // The sprite shows the saved frame from the first update.
            c.applyPending = true;
        });
        StorageFromJson(components, "modelAnimations", level.modelAnimations, [](const json& j, ComponentModelAnimation& c) {
            ReadField(j, "file", c.animationFile);
            ReadField(j, "clip", c.currentClip);
            ReadField(j, "entry", c.currentEntryID);
            ReadField(j, "time", c.time);
            ReadField(j, "direction", c.direction);
            ReadField(j, "playing", c.playing);
            ReadField(j, "atStart", c.atStart);
            ReadField(j, "started", c.started);
            ReadField(j, "controlled", c.controlled);
            c.poseDirty = true;
        });
        StorageFromJson(components, "particleEmitters", level.particleEmitters, [](const json& j, ComponentParticleEmitter& c) {
            ReadField(j, "started", c.started);
            ReadField(j, "playing", c.clock.playing);
            ReadField(j, "burstDue", c.clock.burstDue);
            ReadField(j, "cycleTime", c.clock.cycleTime);
            ReadField(j, "spawnDebt", c.clock.spawnDebt);
        });
        StorageFromJson(components, "audioSources", level.audioSources, [](const json& j, ComponentAudioSource& c) {
            ReadField(j, "isHeld", c.isHeld);
        });
    }
}
