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
// A preset links to a sector as a whole, or to one of its floors (the
// floor's own layer: its tags, events and dispatches, and its own floor and
// ceiling look). A floor can't hold light or scripts, so those parts are
// left out there. One file works either way. A sector can follow one
// preset itself plus one per floor.
//
// Applying a preset replaces those parts (and only those) and links them
// (Sector::presetLink, SectorFloor::presetLink): from then on the parts
// follow the file, except what the sector overrides. A unit counts as
// overridden whenever it differs from the preset (RefreshOverrides), like
// prefab instances. Applying another preset swaps the link. When the file
// is gone the sector keeps what it has.
//
// References inside the preset: the sector itself is stored as kSelfSector
// and becomes whichever sector the preset is applied to. Saving a preset
// clears references to anything else in the level (one level's entity or
// wall means nothing in another). Saved from a floor, the floor numbers its
// own dispatches use for that floor are stored as floor 1 and become the
// floor the preset is on.
namespace SectorPreset {
    inline constexpr std::string_view kExtension = ".sectorpreset";

    // Stands for "the sector this preset is on" inside a preset.
    inline constexpr ID kSelfSector = INVALID_ID - 1;

    // A link target: the sector itself, or the index of one of its floors.
    inline constexpr int kWholeSector = -1;

    // What a floor's own link can hold.
    inline constexpr std::uint32_t kFloorParts =
        SECTOR_PRESET_EVENTS | SECTOR_PRESET_TAGS | SECTOR_PRESET_FLOOR | SECTOR_PRESET_CEILING | SECTOR_PRESET_SECRET_WALLS;

    struct Data {
        std::uint32_t parts = 0; // SectorPresetPart bits
        Sector sector;           // the values; one floor holds the floor and ceiling looks
        bool fromFloor = false;  // saved from one floor (its floor numbers count from it)
    };

    // Every part, in the order the editor lists them.
    inline constexpr SectorPresetPart kAllParts[] = {
        SECTOR_PRESET_EVENTS, SECTOR_PRESET_TAGS, SECTOR_PRESET_FLOOR,
        SECTOR_PRESET_CEILING, SECTOR_PRESET_LIGHT, SECTOR_PRESET_SCRIPTS, SECTOR_PRESET_SECRET_WALLS
    };

    // The parts a target can take: all of them for the sector, kFloorParts
    // for a floor.
    [[nodiscard]] constexpr std::uint32_t PartsFor(const int floor, const std::uint32_t parts) {
        return floor == kWholeSector ? parts : parts & kFloorParts;
    }

    // The link of the sector (kWholeSector) or of floor `floor`.
    SectorPresetLink& LinkOf(Sector& sector, int floor);
    const SectorPresetLink& LinkOf(const Sector& sector, int floor);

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

    // The parts of the sector (or of floor `floor`) in `parts`, as a
    // preset. `clearedReferences` gets how many references to other level
    // objects were left out.
    Data Capture(const Sector& sector, int floor, std::uint32_t parts, int* clearedReferences = nullptr);

    // Clears references to level objects in the preset's own values (the
    // preset editor can pick some). Returns how many.
    int ClearForeignReferences(Data& data);

    // How many references to other level objects Capture would leave out.
    int CountForeignReferences(const Sector& sector, int floor, std::uint32_t parts);

    // Writes the file and replaces the cached copy, bringing every link of
    // `level` to it up to date (their overrides worked out against the old
    // version first).
    bool Save(const std::string& reference, const Data& data, Level& level, std::string* errorMessage = nullptr);

    // Saves `parts` of the sector or floor as a new preset at `reference`
    // (an existing file is overwritten) and links it.
    bool CreateFromSector(Level& level, Sector& sector, int floor, const std::string& reference, std::uint32_t parts,
                          int* clearedReferences = nullptr, std::string* errorMessage = nullptr);

    // Replaces the preset's parts of the sector or floor with the preset's
    // values and links it, dropping any earlier link and its overrides.
    void Apply(Sector& sector, int floor, const std::string& reference, const Data& data);
    bool Apply(Sector& sector, int floor, const std::string& reference);

    // A preset with SECTOR_PRESET_SECRET_WALLS was applied to (or saved
    // from) sector `sectorID`: marks every wall with it on either side
    // Secret on the automap. Returns how many walls it marked. Callers that
    // apply with a level at hand call it after Apply / CreateFromSector
    // (CreateFromSector calls it itself).
    int MarkSecretWalls(Level& level, ID sectorID, const Data& data);

    // Works out the link's overrides and added units by comparing the
    // sector or floor with `data`, the version it follows.
    void RefreshOverrides(Sector& sector, int floor, const Data& data);

    // Copies the preset's values over every unit that isn't overridden,
    // keeps added ones, then refreshes the overrides.
    void Sync(Sector& sector, int floor, const Data& data);

    // Every link: Sync with its preset's current file. Called after a level
    // loads. Links whose preset can't be loaded keep their data.
    void SyncAll(Level& level);
    // Every link: RefreshOverrides. Called before a save.
    void RefreshAll(Level& level);

    // Same, for the sector's links alone (its own and its floors');
    // a link whose preset can't load is left as it is.
    void Refresh(Sector& sector);
    void Refresh(Sector& sector, int floor);

    // Points every link to `oldReference` at `newReference` (the file was
    // moved or renamed).
    void RenameReference(Level& level, const std::string& oldReference, const std::string& newReference);

    void Unlink(Sector& sector, int floor);

    // Sets one overridden or added unit back: an override takes the preset's
    // value, an added row or dispatch is removed.
    void RevertOverride(Sector& sector, int floor, const std::string& unit);
    void RevertAll(Sector& sector, int floor);

    // Writes the sector's value of one overridden or added unit into the
    // preset (saving the file), so every link to it follows.
    bool ApplyOverride(Level& level, Sector& sector, int floor, const std::string& unit, std::string* errorMessage = nullptr);
    bool ApplyAll(Level& level, Sector& sector, int floor, std::string* errorMessage = nullptr);
}

#endif //TILKY_ENGINE_SECTORPRESET_HPP
