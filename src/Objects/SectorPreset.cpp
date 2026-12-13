#include "Headers/Objects/SectorPreset.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unordered_map>

#include <spdlog/spdlog.h>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace {
    using SectorPreset::Data;
    using SectorPreset::kWholeSector;

    // ── Units ────────────────────────────────────────────────────────────

    constexpr const char* TAGS = "tags";
    constexpr const char* LIGHT = "light";
    constexpr const char* SCRIPTS = "scripts";

    std::string EventUnit(const size_t row) { return "events/" + std::to_string(row); }
    std::string FloorUnit(const size_t floor) { return "floor/" + std::to_string(floor); }
    std::string CeilingUnit(const size_t floor) { return "ceiling/" + std::to_string(floor); }
    std::string DispatchUnit(const std::string& key) { return "dispatches/" + key; }

    bool Contains(const std::vector<std::string>& list, const std::string& unit) {
        return std::ranges::find(list, unit) != list.end();
    }

    using SectorPreset::DispatchKeys;

    int IndexOf(const std::vector<std::string>& keys, const std::string& key) {
        const auto it = std::ranges::find(keys, key);
        return it == keys.end() ? -1 : static_cast<int>(it - keys.begin());
    }

    // "events/3" -> 3, -1 for anything else.
    int EventRowOf(const std::string& unit) {
        if (!unit.starts_with("events/")) return -1;
        try { return std::stoi(unit.substr(7)); } catch (...) { return -1; }
    }

    // ── The target: the sector, or one floor's layer ─────────────────────

    std::shared_ptr<const Data> Find(const std::string& reference);

    struct Target {
        Sector& sector;
        int floor; // kWholeSector or a floor index

        [[nodiscard]] bool IsFloor() const { return floor != kWholeSector; }
        SectorFloor& Floor() const { return sector.floors[static_cast<size_t>(floor)]; }
        SectorPresetLink& Link() const { return IsFloor() ? Floor().presetLink : sector.presetLink; }

        // Where the link's `part` (EVENTS or TAGS) lives: the floor's own
        // layer, or for the whole sector floor 1's, unless floor 1 has a
        // link of its own holding that part. nullptr: nowhere.
        SectorFloor* Layer(const SectorPresetPart part) const {
            if (IsFloor()) return &Floor();
            if (sector.floors.empty()) return nullptr;
            SectorFloor& first = sector.floors.front();
            if (first.presetLink.IsLinked())
                if (const std::shared_ptr<const Data> own = Find(first.presetLink.preset); own && (own->parts & part)) return nullptr;
            return &first;
        }
    };

    // A preset's tags, events and dispatches: on its one floor.
    const SectorFloor& PresetLayer(const Data& data) { return data.sector.floors.front(); }
    SectorFloor& PresetLayer(Data& data) {
        if (data.sector.floors.empty()) data.sector.floors.emplace_back();
        return data.sector.floors.front();
    }

    // ── References ───────────────────────────────────────────────────────

    // Floor numbers in the dispatches (and Move Finished events) that act on
    // their own sector: those with a floorIndex and no target of their own.
    template <typename Payload>
    void ShiftFloorIndex(Payload& payload, const int from, const int to) {
        if constexpr (requires { payload.floorIndex; } && !requires { payload.targetID; })
            if (payload.floorIndex == from) payload.floorIndex = to;
    }

    void ShiftFloors(std::vector<Event>& events, std::vector<Dispatch>& dispatches, const int from, const int to) {
        if (from == to) return;
        for (Event& event : events) std::visit([&](auto& payload) { ShiftFloorIndex(payload, from, to); }, event.payload);
        for (Dispatch& dispatch : dispatches) std::visit([&](auto& payload) { ShiftFloorIndex(payload, from, to); }, dispatch.payload);
    }

    // Rewrites the sector references in events, dispatches and script
    // fields: `self` <-> kSelfSector. With `clearOthers`, references to any
    // other level object are cleared and counted.
    struct Remap {
        ID from = INVALID_ID;
        ID to = INVALID_ID;
        bool clearOthers = false;
        int cleared = 0;

        EntityTransfer::ReferenceVisitor Visitor() {
            EntityTransfer::ReferenceVisitor visitor;
            visitor.sector = [this](ID& id) {
                if (id == from) id = to;
                else if (clearOthers && id != SectorPreset::kSelfSector) { id = INVALID_ID; ++cleared; }
            };
            if (clearOthers) {
                visitor.entity = [this](ID& id) { id = INVALID_ID; ++cleared; };
                visitor.component = [this](int, ID& owner, std::uint64_t&) { owner = INVALID_ID; ++cleared; };
                visitor.wall = [this](ID& id) { id = INVALID_ID; ++cleared; };
                visitor.linedef = [this](ID& id) { id = INVALID_ID; ++cleared; };
            }
            return visitor;
        }

        void Events(std::vector<Event>& events, std::vector<Dispatch>& dispatches) {
            EntityTransfer::VisitEvents(events, dispatches, Visitor());
        }

        void Scripts(std::vector<SectorScript>& scripts) {
            const EntityTransfer::ReferenceVisitor visitor = Visitor();
            for (SectorScript& script : scripts) EntityTransfer::VisitScriptValues(script.publicValues, visitor);
        }
    };

    // The target's events/dispatches/scripts the way a preset stores them.
    struct PresetSpace {
        std::vector<Event> events;
        std::vector<Dispatch> dispatches;
        std::vector<SectorScript> scripts;
        int cleared = 0;
    };

    // `fromFloor`: the preset counts floors from the target's (a floor saved
    // from a floor), so the target's floor number becomes floor 1.
    PresetSpace ToPresetSpace(const Target& target, const bool clearOthers, const bool fromFloor) {
        PresetSpace space;
        if (const SectorFloor* layer = target.Layer(SECTOR_PRESET_EVENTS)) {
            space.events = layer->events;
            space.dispatches = layer->dispatches;
        }
        if (!target.IsFloor()) space.scripts = target.sector.scripts;

        Remap remap{target.sector.id, SectorPreset::kSelfSector, clearOthers};
        remap.Events(space.events, space.dispatches);
        remap.Scripts(space.scripts);
        space.cleared = remap.cleared;

        if (fromFloor && target.IsFloor()) ShiftFloors(space.events, space.dispatches, target.floor, 0);
        return space;
    }

    // The preset's events/dispatches/scripts for the target.
    PresetSpace FromPresetSpace(const Data& data, const Target& target) {
        PresetSpace space{PresetLayer(data).events, PresetLayer(data).dispatches, data.sector.scripts};
        Remap remap{SectorPreset::kSelfSector, target.sector.id, false};
        remap.Events(space.events, space.dispatches);
        remap.Scripts(space.scripts);

        if (data.fromFloor && target.IsFloor()) ShiftFloors(space.events, space.dispatches, 0, target.floor);
        return space;
    }

    // ── Comparing ────────────────────────────────────────────────────────

    // Instance IDs are the sector's own.
    bool SameScripts(const std::vector<SectorScript>& a, const std::vector<SectorScript>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].fileName != b[i].fileName || a[i].enabled != b[i].enabled ||
                a[i].publicValues != b[i].publicValues || a[i].schemaHash != b[i].schemaHash)
                return false;
        }
        return true;
    }

    // What a preset sets on a surface: its texture (frames, with their
    // colors) and sky.
    bool SameLook(const SectorSurface& a, const SectorSurface& b) {
        return a.texture == b.texture && a.sky == b.sky;
    }

    void CopyLook(SectorSurface& to, const SectorSurface& from) {
        to.texture = from.texture;
        to.sky = from.sky;
    }

    // The preset's scripts on a sector, with instance IDs of its own. The
    // sector's are kept when they already match, so a sync changes nothing.
    void SetScripts(Sector& sector, const std::vector<SectorScript>& scripts) {
        if (SameScripts(sector.scripts, scripts)) return;

        sector.scripts.clear();
        for (const SectorScript& script : scripts) {
            SectorScript& added = sector.AddScript();
            const ScriptInstanceID id = added.instanceID;
            added = script;
            added.instanceID = id;
        }
    }

    // ── Library ──────────────────────────────────────────────────────────

    // Shared, and behind a lock: a level save on the autosave thread works
    // out overrides (Refresh) while the editor may be replacing a preset.
    // A replaced preset stays alive for whoever still holds it.
    using Library = std::unordered_map<std::string, std::shared_ptr<const Data>>;

    Library& Loaded() {
        static Library loaded;
        return loaded;
    }

    std::mutex& LibraryMutex() {
        static std::mutex mutex;
        return mutex;
    }

    // The loaded preset, loading it the first time (null: missing or broken).
    std::shared_ptr<const Data> Find(const std::string& reference) {
        if (reference.empty()) return nullptr;

        std::lock_guard lock(LibraryMutex());
        Library& loaded = Loaded();
        if (const auto found = loaded.find(reference); found != loaded.end()) return found->second;

        auto data = std::make_shared<Data>();
        std::string error;

        if (!LevelSerialization::LoadSectorPresetFromFile(ProjectManager::GetAssetsPath() / reference, data->sector,
                                                          data->parts, &error, &data->fromFloor)) {
            spdlog::warn("Sector preset '{}' could not be loaded: {}", reference, error);
            data.reset();
        }
        else if (data->sector.floors.empty()) {
            data->sector.floors.emplace_back();
        }

        return loaded.emplace(reference, std::move(data)).first->second;
    }

    bool IsKnown(const std::string& reference) {
        std::lock_guard lock(LibraryMutex());
        return Loaded().contains(reference);
    }

    void Store(const std::string& reference, std::shared_ptr<const Data> data) {
        std::lock_guard lock(LibraryMutex());
        Loaded()[reference] = std::move(data);
    }

    const SectorSurface& PresetFloor(const Data& data) { return data.sector.floors.front().floor; }
    const SectorSurface& PresetCeiling(const Data& data) { return data.sector.floors.front().ceiling; }

    // The floors whose look (`part`: FLOOR or CEILING) this target's link
    // sets: its own floor, or for the sector every floor that doesn't take
    // that look from a link of its own.
    std::vector<size_t> LookFloors(const Target& target, const SectorPresetPart part) {
        if (target.IsFloor()) return {static_cast<size_t>(target.floor)};

        std::vector<size_t> floors;
        for (size_t i = 0; i < target.sector.floors.size(); ++i) {
            const SectorPresetLink& own = target.sector.floors[i].presetLink;
            if (own.IsLinked()) {
                if (const std::shared_ptr<const Data> data = Find(own.preset); data && (data->parts & part)) continue;
            }
            floors.push_back(i);
        }
        return floors;
    }

    // The parts the target takes from `data`.
    std::uint32_t PartsOf(const Target& target, const Data& data) {
        return SectorPreset::PartsFor(target.floor, data.parts);
    }

    bool ValidTarget(const Sector& sector, const int floor) {
        return floor == kWholeSector || (floor >= 0 && floor < static_cast<int>(sector.floors.size()));
    }

    // Every link of the level: (sector, kWholeSector) and (sector, floor).
    template <typename F>
    void ForEachLink(Level& level, F&& f) {
        for (Sector& sector : level.sectors) {
            f(sector, kWholeSector);
            for (int i = 0; i < static_cast<int>(sector.floors.size()); ++i) f(sector, i);
        }
    }

    void RefreshOverrides(const Target& target, const Data& data) {
        SectorPresetLink& link = target.Link();
        link.overrides.clear();
        link.added.clear();

        const Sector& preset = data.sector;
        const std::uint32_t parts = PartsOf(target, data);

        const SectorFloor* tagLayer = target.Layer(SECTOR_PRESET_TAGS);
        // The Information part: tags, Object State and Shader Mask, one unit.
        if ((parts & SECTOR_PRESET_TAGS) && tagLayer &&
            (tagLayer->tagIds != PresetLayer(data).tagIds || tagLayer->state != PresetLayer(data).state ||
             tagLayer->HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE) != PresetLayer(data).HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE) ||
             tagLayer->shaderMask != PresetLayer(data).shaderMask ||
             tagLayer->HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY) != PresetLayer(data).HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY)))
            link.overrides.emplace_back(TAGS);
        if ((parts & SECTOR_PRESET_LIGHT) && !(target.sector.light == preset.light)) link.overrides.emplace_back(LIGHT);

        if (parts & SECTOR_PRESET_FLOOR)
            for (const size_t i : LookFloors(target, SECTOR_PRESET_FLOOR))
                if (!SameLook(target.sector.floors[i].floor, PresetFloor(data))) link.overrides.push_back(FloorUnit(i));
        if (parts & SECTOR_PRESET_CEILING)
            for (const size_t i : LookFloors(target, SECTOR_PRESET_CEILING))
                if (!SameLook(target.sector.floors[i].ceiling, PresetCeiling(data))) link.overrides.push_back(CeilingUnit(i));

        if (!(parts & (SECTOR_PRESET_EVENTS | SECTOR_PRESET_SCRIPTS))) return;

        const PresetSpace space = ToPresetSpace(target, false, data.fromFloor);

        if ((parts & SECTOR_PRESET_SCRIPTS) && !SameScripts(space.scripts, preset.scripts))
            link.overrides.emplace_back(SCRIPTS);

        if (!(parts & SECTOR_PRESET_EVENTS) || target.Layer(SECTOR_PRESET_EVENTS) == nullptr) return;
        const SectorFloor& presetLayer = PresetLayer(data);

        // Event rows, by position.
        for (size_t i = 0; i < presetLayer.events.size(); ++i)
            if (i >= space.events.size() || !(space.events[i] == presetLayer.events[i])) link.overrides.push_back(EventUnit(i));
        for (size_t i = presetLayer.events.size(); i < space.events.size(); ++i) link.added.push_back(EventUnit(i));

        // Dispatches, by name.
        const std::vector<std::string> ownKeys = DispatchKeys(space.dispatches);
        const std::vector<std::string> presetKeys = DispatchKeys(presetLayer.dispatches);

        for (size_t i = 0; i < presetKeys.size(); ++i) {
            const int at = IndexOf(ownKeys, presetKeys[i]);
            if (at < 0 || !(space.dispatches[at] == presetLayer.dispatches[i])) link.overrides.push_back(DispatchUnit(presetKeys[i]));
        }
        for (const std::string& key : ownKeys)
            if (IndexOf(presetKeys, key) < 0) link.added.push_back(DispatchUnit(key));
    }

    void Sync(const Target& target, const Data& data) {
        const SectorPresetLink link = target.Link();
        const auto overridden = [&link](const std::string& unit) { return Contains(link.overrides, unit); };

        const Sector& preset = data.sector;
        const std::uint32_t parts = PartsOf(target, data);
        Sector& sector = target.sector;

        if (SectorFloor* layer = target.Layer(SECTOR_PRESET_TAGS); layer && (parts & SECTOR_PRESET_TAGS) && !overridden(TAGS)) {
            layer->tagIds = PresetLayer(data).tagIds;
            layer->state = PresetLayer(data).state;
            layer->SetFlag(SectorFloor::SectorFloorFlag::SAVE_STATE, PresetLayer(data).HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE));
            layer->shaderMask = PresetLayer(data).shaderMask;
            layer->SetFlag(SectorFloor::SectorFloorFlag::MASK_ONLY, PresetLayer(data).HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY));
        }
        if ((parts & SECTOR_PRESET_LIGHT) && !overridden(LIGHT)) sector.light = preset.light;

        if (parts & SECTOR_PRESET_FLOOR)
            for (const size_t i : LookFloors(target, SECTOR_PRESET_FLOOR))
                if (!overridden(FloorUnit(i))) CopyLook(sector.floors[i].floor, PresetFloor(data));
        if (parts & SECTOR_PRESET_CEILING)
            for (const size_t i : LookFloors(target, SECTOR_PRESET_CEILING))
                if (!overridden(CeilingUnit(i))) CopyLook(sector.floors[i].ceiling, PresetCeiling(data));

        const PresetSpace own = FromPresetSpace(data, target);

        if ((parts & SECTOR_PRESET_SCRIPTS) && !overridden(SCRIPTS)) SetScripts(sector, own.scripts);

        if (SectorFloor* layer = target.Layer(SECTOR_PRESET_EVENTS); layer && (parts & SECTOR_PRESET_EVENTS)) {
            // Event rows: the preset's, the target's own where it overrides
            // one (none where it removed one), then the ones it added.
            const std::vector<Event>& current = layer->events;
            std::vector<Event> events;

            for (size_t i = 0; i < own.events.size(); ++i) {
                if (!overridden(EventUnit(i))) events.push_back(own.events[i]);
                else if (i < current.size()) events.push_back(current[i]);
            }

            // Overridden rows past the preset's end (it lost them) are kept,
            // like rows the target added.
            for (size_t i = own.events.size(); i < current.size(); ++i)
                if (overridden(EventUnit(i)) || Contains(link.added, EventUnit(i))) events.push_back(current[i]);

            // Dispatches: the preset's, the target's own version where it
            // overrides one, then the ones it added.
            const std::vector<Dispatch>& currentDispatches = layer->dispatches;
            const std::vector<std::string> currentKeys = DispatchKeys(currentDispatches);
            const std::vector<std::string> presetKeys = DispatchKeys(own.dispatches);
            std::vector<Dispatch> dispatches;

            for (size_t i = 0; i < presetKeys.size(); ++i) {
                if (!overridden(DispatchUnit(presetKeys[i]))) dispatches.push_back(own.dispatches[i]);
                else if (const int at = IndexOf(currentKeys, presetKeys[i]); at >= 0) dispatches.push_back(currentDispatches[at]);
            }

            for (size_t i = 0; i < currentKeys.size(); ++i) {
                if (IndexOf(presetKeys, currentKeys[i]) >= 0) continue;
                const std::string unit = DispatchUnit(currentKeys[i]);
                if (overridden(unit) || Contains(link.added, unit)) dispatches.push_back(currentDispatches[i]);
            }

            layer->events = std::move(events);
            layer->dispatches = std::move(dispatches);
        }

        RefreshOverrides(target, data);
    }
}

namespace SectorPreset {
    SectorPresetLink& LinkOf(Sector& sector, const int floor) {
        return Target{sector, floor}.Link();
    }

    const SectorPresetLink& LinkOf(const Sector& sector, const int floor) {
        return floor == kWholeSector ? sector.presetLink : sector.floors[static_cast<size_t>(floor)].presetLink;
    }

    std::vector<std::string> DispatchKeys(const std::vector<Dispatch>& dispatches) {
        std::unordered_map<std::string, int> seen;
        std::vector<std::string> keys;
        keys.reserve(dispatches.size());
        for (const Dispatch& dispatch : dispatches)
            keys.push_back(dispatch.name + "#" + std::to_string(seen[dispatch.name]++));
        return keys;
    }

    const char* PartNameKey(const SectorPresetPart part) {
        switch (part) {
            case SECTOR_PRESET_EVENTS: return "sector_preset.part.events";
            case SECTOR_PRESET_TAGS: return "sector_preset.part.tags";
            case SECTOR_PRESET_FLOOR: return "sector_preset.part.floor";
            case SECTOR_PRESET_CEILING: return "sector_preset.part.ceiling";
            case SECTOR_PRESET_LIGHT: return "sector_preset.part.light";
            case SECTOR_PRESET_SCRIPTS: return "sector_preset.part.scripts";
            case SECTOR_PRESET_SECRET_WALLS: return "sector_preset.part.secret_walls";
        }
        return "";
    }

    // Valid until the preset is saved, invalidated or renamed (all on the
    // editor's thread).
    const Data* Get(const std::string& reference) {
        return Find(reference).get();
    }

    void Invalidate(const std::string& reference) {
        std::lock_guard lock(LibraryMutex());
        Loaded().erase(reference);
    }

    void Clear() {
        std::lock_guard lock(LibraryMutex());
        Loaded().clear();
    }

    Data Capture(const Sector& sector, const int floor, std::uint32_t parts, int* clearedReferences) {
        parts = PartsFor(floor, parts);
        Sector& source = const_cast<Sector&>(sector); // Target only reads here
        const Target target{source, floor};

        Data data;
        data.parts = parts;
        data.fromFloor = target.IsFloor();
        data.sector.id = 1;
        data.sector.name = sector.name;

        // One floor: the floor and ceiling looks, from the target's floor
        // (the bottom one for the whole sector).
        SectorFloor look;
        look.floor.height = 0.0f;
        look.ceiling.height = DEFAULT_SECTOR_CEILING_HEIGHT;
        if (!sector.floors.empty()) {
            const SectorFloor& from = sector.floors[target.IsFloor() ? static_cast<size_t>(floor) : 0];
            CopyLook(look.floor, from.floor);
            CopyLook(look.ceiling, from.ceiling);
        }
        data.sector.floors = {look};

        const PresetSpace space = ToPresetSpace(target, true, data.fromFloor);

        SectorFloor& layer = data.sector.floors.front();
        if (parts & SECTOR_PRESET_EVENTS) {
            layer.events = space.events;
            for (Event& event : layer.events) event.triggerCount = 0;
            layer.dispatches = space.dispatches;
        }
        if (parts & SECTOR_PRESET_TAGS)
            if (const SectorFloor* from = target.Layer(SECTOR_PRESET_TAGS)) {
                layer.tagIds = from->tagIds;
                layer.state = from->state;
                layer.SetFlag(SectorFloor::SectorFloorFlag::SAVE_STATE, from->HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE));
                layer.shaderMask = from->shaderMask;
                layer.SetFlag(SectorFloor::SectorFloorFlag::MASK_ONLY, from->HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY));
            }
        if (parts & SECTOR_PRESET_LIGHT) data.sector.light = sector.light;
        if (parts & SECTOR_PRESET_SCRIPTS) {
            data.sector.scripts.clear();
            SetScripts(data.sector, space.scripts);
        }

        if (clearedReferences != nullptr) {
            // Only what's in the preset counts.
            int cleared = 0;
            PresetSpace counted;
            if (const SectorFloor* from = target.Layer(SECTOR_PRESET_EVENTS); from && (parts & SECTOR_PRESET_EVENTS)) {
                counted.events = from->events;
                counted.dispatches = from->dispatches;
            }
            if ((parts & SECTOR_PRESET_SCRIPTS) && !target.IsFloor()) counted.scripts = sector.scripts;
            Remap remap{sector.id, kSelfSector, true};
            remap.Events(counted.events, counted.dispatches);
            remap.Scripts(counted.scripts);
            cleared = remap.cleared;
            *clearedReferences = cleared;
        }

        return data;
    }

    int ClearForeignReferences(Data& data) {
        Remap remap{kSelfSector, kSelfSector, true};
        SectorFloor& layer = PresetLayer(data);
        remap.Events(layer.events, layer.dispatches);
        remap.Scripts(data.sector.scripts);
        return remap.cleared;
    }

    int CountForeignReferences(const Sector& sector, const int floor, const std::uint32_t parts) {
        int cleared = 0;
        (void)Capture(sector, floor, parts, &cleared);
        return cleared;
    }

    void RefreshOverrides(Sector& sector, const int floor, const Data& data) {
        if (!ValidTarget(sector, floor)) return;
        ::RefreshOverrides(Target{sector, floor}, data);
    }

    void Sync(Sector& sector, const int floor, const Data& data) {
        if (!ValidTarget(sector, floor)) return;
        ::Sync(Target{sector, floor}, data);
    }

    bool Save(const std::string& reference, const Data& data, Level& level, std::string* errorMessage) {
        // The version links follow now, before the file changes.
        // (A new file has none: Get would only warn that it's missing.)
        std::shared_ptr<const Data> previous;
        std::error_code ec;
        if (IsKnown(reference) || std::filesystem::exists(ProjectManager::GetAssetsPath() / reference, ec))
            previous = Find(reference);

        if (!LevelSerialization::SaveSectorPresetToFile(ProjectManager::GetAssetsPath() / reference, data.sector, data.parts,
                                                        errorMessage, data.fromFloor))
            return false;

        auto stored = std::make_shared<Data>(data);
        if (stored->sector.floors.empty()) stored->sector.floors.emplace_back();

        // Overrides against the old version first, for every link, before
        // any of them changes (a sector's look depends on its floors' links).
        std::vector<std::pair<ID, int>> linked;
        ForEachLink(level, [&](Sector& sector, const int floor) {
            if (LinkOf(sector, floor).preset != reference) return;
            if (previous != nullptr) ::RefreshOverrides(Target{sector, floor}, *previous);
            linked.emplace_back(sector.id, floor);
        });

        Store(reference, stored);

        for (const auto& [sectorID, floor] : linked)
            if (Sector* sector = level.GetSector(sectorID)) ::Sync(Target{*sector, floor}, *stored);
        return true;
    }

    bool CreateFromSector(Level& level, Sector& sector, const int floor, const std::string& reference, const std::uint32_t parts,
                          int* clearedReferences, std::string* errorMessage) {
        if (!ValidTarget(sector, floor)) return false;
        const Data data = Capture(sector, floor, parts, clearedReferences);

        // Other links to a file this overwrites follow the new one.
        const ID sectorID = sector.id;
        if (!Save(reference, data, level, errorMessage)) return false;

        Sector* saved = level.GetSector(sectorID);
        if (saved == nullptr) return true;

        SectorPresetLink& link = LinkOf(*saved, floor);
        link = {};
        link.preset = reference;
        ::RefreshOverrides(Target{*saved, floor}, *Get(reference));
        MarkSecretWalls(level, sectorID, *Get(reference));
        return true;
    }

    int MarkSecretWalls(Level& level, const ID sectorID, const Data& data) {
        if ((data.parts & SECTOR_PRESET_SECRET_WALLS) == 0 || sectorID == INVALID_ID) return 0;

        int marked = 0;
        for (Wall& wall : level.walls) {
            if (wall.frontSector != sectorID && wall.backSector != sectorID) continue;
            if (!wall.IsAutomapSecret()) ++marked;
            wall.SetAutomapBit(WALL_AUTOMAP_SECRET, true);
        }
        return marked;
    }

    void Apply(Sector& sector, const int floor, const std::string& reference, const Data& data) {
        if (!ValidTarget(sector, floor)) return;
        const Target target{sector, floor};
        target.Link() = {};
        target.Link().preset = reference;
        ::Sync(target, data);
        if (SectorFloor* layer = target.Layer(SECTOR_PRESET_EVENTS))
            for (Event& event : layer->events) event.triggerCount = 0;
    }

    bool Apply(Sector& sector, const int floor, const std::string& reference) {
        const Data* data = Get(reference);
        if (data == nullptr) return false;
        Apply(sector, floor, reference, *data);
        return true;
    }

    void SyncAll(Level& level) {
        ForEachLink(level, [](Sector& sector, const int floor) {
            const SectorPresetLink& link = LinkOf(sector, floor);
            if (!link.IsLinked()) return;
            if (const Data* data = Get(link.preset)) ::Sync(Target{sector, floor}, *data);
        });
    }

    void RefreshAll(Level& level) {
        for (Sector& sector : level.sectors) Refresh(sector);
    }

    void Refresh(Sector& sector, const int floor) {
        if (!ValidTarget(sector, floor)) return;
        const SectorPresetLink& link = LinkOf(sector, floor);
        if (!link.IsLinked()) return;
        if (const std::shared_ptr<const Data> data = Find(link.preset)) ::RefreshOverrides(Target{sector, floor}, *data);
    }

    void Refresh(Sector& sector) {
        Refresh(sector, kWholeSector);
        for (int i = 0; i < static_cast<int>(sector.floors.size()); ++i) Refresh(sector, i);
    }

    void RenameReference(Level& level, const std::string& oldReference, const std::string& newReference) {
        ForEachLink(level, [&](Sector& sector, const int floor) {
            SectorPresetLink& link = LinkOf(sector, floor);
            if (link.preset == oldReference) link.preset = newReference;
        });

        std::lock_guard lock(LibraryMutex());
        Library& loaded = Loaded();
        if (const auto found = loaded.find(oldReference); found != loaded.end()) {
            std::shared_ptr<const Data> data = std::move(found->second);
            loaded.erase(found);
            if (data != nullptr) loaded[newReference] = std::move(data);
        }
    }

    void Unlink(Sector& sector, const int floor) {
        if (ValidTarget(sector, floor)) LinkOf(sector, floor) = {};
    }

    void RevertOverride(Sector& sector, const int floor, const std::string& unit) {
        if (!ValidTarget(sector, floor)) return;
        const Data* data = Get(LinkOf(sector, floor).preset);
        if (data == nullptr) return;

        const Target target{sector, floor};
        ::RefreshOverrides(target, *data);
        std::erase(target.Link().overrides, unit);
        std::erase(target.Link().added, unit);
        ::Sync(target, *data);
    }

    void RevertAll(Sector& sector, const int floor) {
        if (!ValidTarget(sector, floor)) return;
        const Data* data = Get(LinkOf(sector, floor).preset);
        if (data == nullptr) return;

        const Target target{sector, floor};
        target.Link().overrides.clear();
        target.Link().added.clear();
        ::Sync(target, *data);
    }

    bool ApplyOverride(Level& level, Sector& sector, const int floor, const std::string& unit, std::string* errorMessage) {
        if (!ValidTarget(sector, floor)) return false;
        const Target target{sector, floor};
        const std::string reference = target.Link().preset;
        const Data* current = Get(reference);
        if (current == nullptr) {
            if (errorMessage) *errorMessage = "the preset " + reference + " can't be loaded";
            return false;
        }

        ::RefreshOverrides(target, *current);
        Data edited = *current;
        Sector& preset = edited.sector;
        SectorFloor& presetLayer = PresetLayer(edited);
        const PresetSpace space = ToPresetSpace(target, true, current->fromFloor);

        if (unit == TAGS) {
            const SectorFloor* layer = target.Layer(SECTOR_PRESET_TAGS);
            if (layer == nullptr) return false;
            presetLayer.tagIds = layer->tagIds;
            presetLayer.state = layer->state;
            presetLayer.SetFlag(SectorFloor::SectorFloorFlag::SAVE_STATE, layer->HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE));
            presetLayer.shaderMask = layer->shaderMask;
            presetLayer.SetFlag(SectorFloor::SectorFloorFlag::MASK_ONLY, layer->HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY));
        }
        else if (unit == LIGHT) preset.light = sector.light;
        else if (unit == SCRIPTS) { preset.scripts.clear(); SetScripts(preset, space.scripts); }
        else if (unit.starts_with("floor/") || unit.starts_with("ceiling/")) {
            const bool isFloor = unit.starts_with("floor/");
            size_t index = 0;
            try { index = static_cast<size_t>(std::stoul(unit.substr(isFloor ? 6 : 8))); } catch (...) { return false; }
            if (index >= sector.floors.size()) return false;
            if (isFloor) CopyLook(preset.floors.front().floor, sector.floors[index].floor);
            else CopyLook(preset.floors.front().ceiling, sector.floors[index].ceiling);
        }
        else if (const int row = EventRowOf(unit); row >= 0) {
            const size_t i = static_cast<size_t>(row);
            if (i < space.events.size()) {
                Event event = space.events[i];
                event.triggerCount = 0;
                if (i < presetLayer.events.size()) presetLayer.events[i] = event;
                else presetLayer.events.push_back(event);
            }
            else if (i < presetLayer.events.size()) {
                presetLayer.events.erase(presetLayer.events.begin() + row); // removed here
            }
        }
        else if (unit.starts_with("dispatches/")) {
            const std::string key = unit.substr(11);
            const int at = IndexOf(DispatchKeys(space.dispatches), key);
            const int presetAt = IndexOf(DispatchKeys(presetLayer.dispatches), key);

            if (at >= 0 && presetAt >= 0) presetLayer.dispatches[presetAt] = space.dispatches[at];
            else if (at >= 0) presetLayer.dispatches.push_back(space.dispatches[at]);
            else if (presetAt >= 0) presetLayer.dispatches.erase(presetLayer.dispatches.begin() + presetAt);
        }
        else return false;

        return Save(reference, edited, level, errorMessage);
    }

    bool ApplyAll(Level& level, Sector& sector, const int floor, std::string* errorMessage) {
        if (!ValidTarget(sector, floor)) return false;
        const std::string reference = LinkOf(sector, floor).preset;
        const Data* current = Get(reference);
        if (current == nullptr) {
            if (errorMessage) *errorMessage = "the preset " + reference + " can't be loaded";
            return false;
        }

        // Every override and addition is the target's value of the preset's
        // parts, so that is the new preset. The whole sector's floor looks
        // come from its bottom floor. A preset saved from a floor and now
        // on the whole sector keeps counting from a floor.
        Data edited = Capture(sector, floor, current->parts);
        edited.parts = current->parts;
        if (floor != kWholeSector) {
            // A floor has no light or scripts of its own: the preset keeps its.
            edited.sector.light = current->sector.light;
            edited.sector.scripts = current->sector.scripts;
        }
        edited.fromFloor = current->fromFloor || floor != kWholeSector;
        edited.sector.name = current->sector.name;
        return Save(reference, edited, level, errorMessage);
    }
}
