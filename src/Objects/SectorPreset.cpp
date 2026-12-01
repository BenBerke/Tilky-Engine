#include "Headers/Objects/SectorPreset.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_map>

#include <spdlog/spdlog.h>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace {
    using SectorPreset::Data;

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

    // ── References ───────────────────────────────────────────────────────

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

    // The sector's events/dispatches/scripts the way a preset stores them.
    struct PresetSpace {
        std::vector<Event> events;
        std::vector<Dispatch> dispatches;
        std::vector<SectorScript> scripts;
        int cleared = 0;
    };

    PresetSpace ToPresetSpace(const Sector& sector, const bool clearOthers) {
        PresetSpace space{sector.events, sector.dispatches, sector.scripts};
        Remap remap{sector.id, SectorPreset::kSelfSector, clearOthers};
        remap.Events(space.events, space.dispatches);
        remap.Scripts(space.scripts);
        space.cleared = remap.cleared;
        return space;
    }

    // The preset's events/dispatches/scripts for the sector `self`.
    PresetSpace FromPresetSpace(const Sector& preset, const ID self) {
        PresetSpace space{preset.events, preset.dispatches, preset.scripts};
        Remap remap{SectorPreset::kSelfSector, self, false};
        remap.Events(space.events, space.dispatches);
        remap.Scripts(space.scripts);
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

    // What a preset sets on a surface: its texture and color.
    bool SameLook(const SectorSurface& a, const SectorSurface& b) {
        return a.texture == b.texture && a.color == b.color;
    }

    void CopyLook(SectorSurface& to, const SectorSurface& from) {
        to.texture = from.texture;
        to.color = from.color;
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
                                                          data->parts, &error)) {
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
}

namespace SectorPreset {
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

    Data Capture(const Sector& sector, const std::uint32_t parts, int* clearedReferences) {
        Data data;
        data.parts = parts;
        data.sector.id = 1;
        data.sector.name = sector.name;

        // One floor: the floor and ceiling looks, from the sector's bottom floor.
        SectorFloor floor;
        floor.floor.height = 0.0f;
        floor.ceiling.height = 40.0f;
        if (!sector.floors.empty()) {
            CopyLook(floor.floor, sector.floors.front().floor);
            CopyLook(floor.ceiling, sector.floors.front().ceiling);
        }
        data.sector.floors = {floor};

        const PresetSpace space = ToPresetSpace(sector, true);
        int cleared = 0;

        if (parts & SECTOR_PRESET_EVENTS) {
            data.sector.events = space.events;
            for (Event& event : data.sector.events) event.triggerCount = 0;
            data.sector.dispatches = space.dispatches;
        }
        if (parts & SECTOR_PRESET_TAGS) data.sector.tagIds = sector.tagIds;
        if (parts & SECTOR_PRESET_LIGHT) data.sector.light = sector.light;
        if (parts & SECTOR_PRESET_SCRIPTS) {
            data.sector.scripts.clear();
            SetScripts(data.sector, space.scripts);
        }

        if (clearedReferences != nullptr) {
            // Only what's in the preset counts.
            Sector counted;
            counted.id = sector.id;
            if (parts & SECTOR_PRESET_EVENTS) { counted.events = sector.events; counted.dispatches = sector.dispatches; }
            if (parts & SECTOR_PRESET_SCRIPTS) counted.scripts = sector.scripts;
            cleared = ToPresetSpace(counted, true).cleared;
            *clearedReferences = cleared;
        }

        return data;
    }

    int ClearForeignReferences(Data& data) {
        Remap remap{kSelfSector, kSelfSector, true};
        remap.Events(data.sector.events, data.sector.dispatches);
        remap.Scripts(data.sector.scripts);
        return remap.cleared;
    }

    int CountForeignReferences(const Sector& sector, const std::uint32_t parts) {
        int cleared = 0;
        (void)Capture(sector, parts, &cleared);
        return cleared;
    }

    void RefreshOverrides(Sector& sector, const Data& data) {
        SectorPresetLink& link = sector.presetLink;
        link.overrides.clear();
        link.added.clear();

        const Sector& preset = data.sector;
        const std::uint32_t parts = data.parts;

        if ((parts & SECTOR_PRESET_TAGS) && sector.tagIds != preset.tagIds) link.overrides.emplace_back(TAGS);
        if ((parts & SECTOR_PRESET_LIGHT) && !(sector.light == preset.light)) link.overrides.emplace_back(LIGHT);

        for (size_t i = 0; i < sector.floors.size(); ++i) {
            if ((parts & SECTOR_PRESET_FLOOR) && !SameLook(sector.floors[i].floor, PresetFloor(data)))
                link.overrides.push_back(FloorUnit(i));
            if ((parts & SECTOR_PRESET_CEILING) && !SameLook(sector.floors[i].ceiling, PresetCeiling(data)))
                link.overrides.push_back(CeilingUnit(i));
        }

        if (!(parts & (SECTOR_PRESET_EVENTS | SECTOR_PRESET_SCRIPTS))) return;

        const PresetSpace space = ToPresetSpace(sector, false);

        if ((parts & SECTOR_PRESET_SCRIPTS) && !SameScripts(space.scripts, preset.scripts))
            link.overrides.emplace_back(SCRIPTS);

        if (!(parts & SECTOR_PRESET_EVENTS)) return;

        // Event rows, by position.
        for (size_t i = 0; i < preset.events.size(); ++i)
            if (i >= space.events.size() || !(space.events[i] == preset.events[i])) link.overrides.push_back(EventUnit(i));
        for (size_t i = preset.events.size(); i < space.events.size(); ++i) link.added.push_back(EventUnit(i));

        // Dispatches, by name.
        const std::vector<std::string> sectorKeys = DispatchKeys(space.dispatches);
        const std::vector<std::string> presetKeys = DispatchKeys(preset.dispatches);

        for (size_t i = 0; i < presetKeys.size(); ++i) {
            const int at = IndexOf(sectorKeys, presetKeys[i]);
            if (at < 0 || !(space.dispatches[at] == preset.dispatches[i])) link.overrides.push_back(DispatchUnit(presetKeys[i]));
        }
        for (const std::string& key : sectorKeys)
            if (IndexOf(presetKeys, key) < 0) link.added.push_back(DispatchUnit(key));
    }

    void Sync(Sector& sector, const Data& data) {
        const SectorPresetLink link = sector.presetLink;
        const auto overridden = [&link](const std::string& unit) { return Contains(link.overrides, unit); };

        const Sector& preset = data.sector;
        const std::uint32_t parts = data.parts;

        if ((parts & SECTOR_PRESET_TAGS) && !overridden(TAGS)) sector.tagIds = preset.tagIds;
        if ((parts & SECTOR_PRESET_LIGHT) && !overridden(LIGHT)) sector.light = preset.light;

        for (size_t i = 0; i < sector.floors.size(); ++i) {
            if ((parts & SECTOR_PRESET_FLOOR) && !overridden(FloorUnit(i))) CopyLook(sector.floors[i].floor, PresetFloor(data));
            if ((parts & SECTOR_PRESET_CEILING) && !overridden(CeilingUnit(i))) CopyLook(sector.floors[i].ceiling, PresetCeiling(data));
        }

        const PresetSpace own = FromPresetSpace(preset, sector.id);

        if ((parts & SECTOR_PRESET_SCRIPTS) && !overridden(SCRIPTS)) SetScripts(sector, own.scripts);

        if (parts & SECTOR_PRESET_EVENTS) {
            // Event rows: the preset's, the sector's own where it overrides
            // one (none where it removed one), then the ones it added.
            const std::vector<Event>& current = sector.events;
            std::vector<Event> events;

            for (size_t i = 0; i < own.events.size(); ++i) {
                if (!overridden(EventUnit(i))) events.push_back(own.events[i]);
                else if (i < current.size()) events.push_back(current[i]);
            }

            // Overridden rows past the preset's end (it lost them) are kept,
            // like rows the sector added.
            for (size_t i = own.events.size(); i < current.size(); ++i)
                if (overridden(EventUnit(i)) || Contains(link.added, EventUnit(i))) events.push_back(current[i]);

            // Dispatches: the preset's, the sector's own version where it
            // overrides one, then the ones it added.
            const std::vector<std::string> currentKeys = DispatchKeys(sector.dispatches);
            const std::vector<std::string> presetKeys = DispatchKeys(own.dispatches);
            std::vector<Dispatch> dispatches;

            for (size_t i = 0; i < presetKeys.size(); ++i) {
                if (!overridden(DispatchUnit(presetKeys[i]))) dispatches.push_back(own.dispatches[i]);
                else if (const int at = IndexOf(currentKeys, presetKeys[i]); at >= 0) dispatches.push_back(sector.dispatches[at]);
            }

            for (size_t i = 0; i < currentKeys.size(); ++i) {
                if (IndexOf(presetKeys, currentKeys[i]) >= 0) continue;
                const std::string unit = DispatchUnit(currentKeys[i]);
                if (overridden(unit) || Contains(link.added, unit)) dispatches.push_back(sector.dispatches[i]);
            }

            sector.events = std::move(events);
            sector.dispatches = std::move(dispatches);
        }

        RefreshOverrides(sector, data);
    }

    bool Save(const std::string& reference, const Data& data, Level& level, std::string* errorMessage) {
        // The version linked sectors follow now, before the file changes.
        // (A new file has none: Get would only warn that it's missing.)
        std::shared_ptr<const Data> previous;
        std::error_code ec;
        if (IsKnown(reference) || std::filesystem::exists(ProjectManager::GetAssetsPath() / reference, ec))
            previous = Find(reference);

        if (!LevelSerialization::SaveSectorPresetToFile(ProjectManager::GetAssetsPath() / reference, data.sector, data.parts, errorMessage))
            return false;

        auto stored = std::make_shared<Data>(data);
        if (stored->sector.floors.empty()) stored->sector.floors.emplace_back();

        for (Sector& sector : level.sectors) {
            if (sector.presetLink.preset != reference) continue;
            if (previous != nullptr) RefreshOverrides(sector, *previous);
            Sync(sector, *stored);
        }

        Store(reference, std::move(stored));
        return true;
    }

    bool CreateFromSector(Level& level, Sector& sector, const std::string& reference, const std::uint32_t parts,
                          int* clearedReferences, std::string* errorMessage) {
        const Data data = Capture(sector, parts, clearedReferences);

        // Other sectors linked to a file this overwrites follow the new one.
        const ID sectorID = sector.id;
        if (!Save(reference, data, level, errorMessage)) return false;

        Sector* saved = level.GetSector(sectorID);
        if (saved == nullptr) return true;

        saved->presetLink = {};
        saved->presetLink.preset = reference;
        RefreshOverrides(*saved, *Get(reference));
        return true;
    }

    void Apply(Sector& sector, const std::string& reference, const Data& data) {
        sector.presetLink = {};
        sector.presetLink.preset = reference;
        Sync(sector, data);
        for (Event& event : sector.events) event.triggerCount = 0;
    }

    bool Apply(Sector& sector, const std::string& reference) {
        const Data* data = Get(reference);
        if (data == nullptr) return false;
        Apply(sector, reference, *data);
        return true;
    }

    void SyncAll(Level& level) {
        for (Sector& sector : level.sectors) {
            if (!sector.presetLink.IsLinked()) continue;
            if (const Data* data = Get(sector.presetLink.preset)) Sync(sector, *data);
        }
    }

    void RefreshAll(Level& level) {
        for (Sector& sector : level.sectors) Refresh(sector);
    }

    void Refresh(Sector& sector) {
        if (!sector.presetLink.IsLinked()) return;
        if (const std::shared_ptr<const Data> data = Find(sector.presetLink.preset)) RefreshOverrides(sector, *data);
    }

    void RenameReference(Level& level, const std::string& oldReference, const std::string& newReference) {
        for (Sector& sector : level.sectors)
            if (sector.presetLink.preset == oldReference) sector.presetLink.preset = newReference;

        std::lock_guard lock(LibraryMutex());
        Library& loaded = Loaded();
        if (const auto found = loaded.find(oldReference); found != loaded.end()) {
            std::shared_ptr<const Data> data = std::move(found->second);
            loaded.erase(found);
            if (data != nullptr) loaded[newReference] = std::move(data);
        }
    }

    void Unlink(Sector& sector) {
        sector.presetLink = {};
    }

    void RevertOverride(Sector& sector, const std::string& unit) {
        const Data* data = Get(sector.presetLink.preset);
        if (data == nullptr) return;

        RefreshOverrides(sector, *data);
        std::erase(sector.presetLink.overrides, unit);
        std::erase(sector.presetLink.added, unit);
        Sync(sector, *data);
    }

    void RevertAll(Sector& sector) {
        const Data* data = Get(sector.presetLink.preset);
        if (data == nullptr) return;

        sector.presetLink.overrides.clear();
        sector.presetLink.added.clear();
        Sync(sector, *data);
    }

    bool ApplyOverride(Level& level, Sector& sector, const std::string& unit, std::string* errorMessage) {
        const std::string reference = sector.presetLink.preset;
        const Data* current = Get(reference);
        if (current == nullptr) {
            if (errorMessage) *errorMessage = "the preset " + reference + " can't be loaded";
            return false;
        }

        RefreshOverrides(sector, *current);
        Data edited = *current;
        Sector& preset = edited.sector;
        const PresetSpace space = ToPresetSpace(sector, true);

        if (unit == TAGS) preset.tagIds = sector.tagIds;
        else if (unit == LIGHT) preset.light = sector.light;
        else if (unit == SCRIPTS) { preset.scripts.clear(); SetScripts(preset, space.scripts); }
        else if (unit.starts_with("floor/") || unit.starts_with("ceiling/")) {
            const bool isFloor = unit.starts_with("floor/");
            size_t floor = 0;
            try { floor = static_cast<size_t>(std::stoul(unit.substr(isFloor ? 6 : 8))); } catch (...) { return false; }
            if (floor >= sector.floors.size()) return false;
            if (isFloor) CopyLook(preset.floors.front().floor, sector.floors[floor].floor);
            else CopyLook(preset.floors.front().ceiling, sector.floors[floor].ceiling);
        }
        else if (const int row = EventRowOf(unit); row >= 0) {
            const size_t i = static_cast<size_t>(row);
            if (i < space.events.size()) {
                Event event = space.events[i];
                event.triggerCount = 0;
                if (i < preset.events.size()) preset.events[i] = event;
                else preset.events.push_back(event);
            }
            else if (i < preset.events.size()) {
                preset.events.erase(preset.events.begin() + row); // removed on the sector
            }
        }
        else if (unit.starts_with("dispatches/")) {
            const std::string key = unit.substr(11);
            const int at = IndexOf(DispatchKeys(space.dispatches), key);
            const int presetAt = IndexOf(DispatchKeys(preset.dispatches), key);

            if (at >= 0 && presetAt >= 0) preset.dispatches[presetAt] = space.dispatches[at];
            else if (at >= 0) preset.dispatches.push_back(space.dispatches[at]);
            else if (presetAt >= 0) preset.dispatches.erase(preset.dispatches.begin() + presetAt);
        }
        else return false;

        return Save(reference, edited, level, errorMessage);
    }

    bool ApplyAll(Level& level, Sector& sector, std::string* errorMessage) {
        const std::string reference = sector.presetLink.preset;
        const Data* current = Get(reference);
        if (current == nullptr) {
            if (errorMessage) *errorMessage = "the preset " + reference + " can't be loaded";
            return false;
        }

        // Every override and addition is the sector's value of the preset's
        // parts, so that is the new preset. Floor looks come from the bottom floor.
        Data edited = Capture(sector, current->parts);
        edited.sector.name = current->sector.name;
        return Save(reference, edited, level, errorMessage);
    }
}
