#ifndef TILKY_ENGINE_SECTORPRESET_HPP
#define TILKY_ENGINE_SECTORPRESET_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Headers/Objects/Level.hpp"

// Sector presets: chosen parts of a sector (events and dispatches, tags,
// floor and ceiling looks, light, scripts) saved in a .sectorpreset file,
// so one click gives another sector the same toxic floor, secret or exit.
//
// Applying a preset replaces those parts of the sector (and only those) and
// links it (Sector::presetLink): from then on the parts follow the file,
// except what the sector overrides. A unit counts as overridden whenever it
// differs from the preset (RefreshOverrides), like prefab instances. A
// sector has at most one preset; applying another swaps the link. When the
// file is gone the sector keeps what it has.
//
// References inside the preset: the sector itself is stored as kSelfSector
// and becomes whichever sector the preset is applied to. Saving a preset
// clears references to anything else in the level (one level's entity or
// wall means nothing in another).
namespace SectorPreset {
    inline constexpr std::string_view kExtension = ".sectorpreset";

    // Stands for "the sector this preset is on" inside a preset.
    inline constexpr ID kSelfSector = INVALID_ID - 1;

    struct Data {
        std::uint32_t parts = 0; // SectorPresetPart bits
        Sector sector;           // the values; one floor holds the floor and ceiling looks
    };

    // Every part, in the order the editor lists them.
    inline constexpr SectorPresetPart kAllParts[] = {
        SECTOR_PRESET_EVENTS, SECTOR_PRESET_TAGS, SECTOR_PRESET_FLOOR,
        SECTOR_PRESET_CEILING, SECTOR_PRESET_LIGHT, SECTOR_PRESET_SCRIPTS
    };

    // Each dispatch's key in "dispatches/<key>" units: "<name>#<n>", the nth
    // dispatch with that name, so ones sharing a name still differ.
    std::vector<std::string> DispatchKeys(const std::vector<Dispatch>& dispatches);

    // The localisation key of a part's name.
    const char* PartNameKey(SectorPresetPart part);

    // The loaded preset for an asset reference (Assets-relative, with
    // extension), cached. nullptr when missing or broken (logged once until
    // invalidated).
    const Data* Get(const std::string& reference);
    void Invalidate(const std::string& reference);
    void Clear();

    // The parts of `sector` in `parts`, as a preset. `clearedReferences`
    // gets how many references to other level objects were left out.
    Data Capture(const Sector& sector, std::uint32_t parts, int* clearedReferences = nullptr);

    // Clears references to level objects in the preset's own values (the
    // preset editor can pick some). Returns how many.
    int ClearForeignReferences(Data& data);

    // How many references to other level objects Capture would leave out.
    int CountForeignReferences(const Sector& sector, std::uint32_t parts);

    // Writes the file and replaces the cached copy, bringing every sector of
    // `level` linked to it up to date (their overrides worked out against
    // the old version first).
    bool Save(const std::string& reference, const Data& data, Level& level, std::string* errorMessage = nullptr);

    // Saves `parts` of the sector as a new preset at `reference` (an
    // existing file is overwritten) and links the sector to it.
    bool CreateFromSector(Level& level, Sector& sector, const std::string& reference, std::uint32_t parts,
                          int* clearedReferences = nullptr, std::string* errorMessage = nullptr);

    // Replaces the preset's parts of the sector with the preset's values and
    // links it, dropping any earlier link and its overrides.
    void Apply(Sector& sector, const std::string& reference, const Data& data);
    bool Apply(Sector& sector, const std::string& reference);

    // Works out sector.presetLink's overrides and added units by comparing
    // the sector with `data`, the version it follows.
    void RefreshOverrides(Sector& sector, const Data& data);

    // Copies the preset's values over every unit that isn't overridden,
    // keeps added ones, then refreshes the overrides.
    void Sync(Sector& sector, const Data& data);

    // Every linked sector: Sync with its preset's current file. Called after
    // a level loads. Sectors whose preset can't be loaded keep their data.
    void SyncAll(Level& level);
    // Every linked sector: RefreshOverrides. Called before a save.
    void RefreshAll(Level& level);

    // Same, for the sector alone; does nothing when its preset can't load.
    void Refresh(Sector& sector);

    // Points every sector linked to `oldReference` at `newReference` (the
    // file was moved or renamed).
    void RenameReference(Level& level, const std::string& oldReference, const std::string& newReference);

    void Unlink(Sector& sector);

    // Sets one overridden or added unit back: an override takes the preset's
    // value, an added row or dispatch is removed.
    void RevertOverride(Sector& sector, const std::string& unit);
    void RevertAll(Sector& sector);

    // Writes the sector's value of one overridden or added unit into the
    // preset (saving the file), so every sector linked to it follows.
    bool ApplyOverride(Level& level, Sector& sector, const std::string& unit, std::string* errorMessage = nullptr);
    bool ApplyAll(Level& level, Sector& sector, std::string* errorMessage = nullptr);
}

#endif //TILKY_ENGINE_SECTORPRESET_HPP
