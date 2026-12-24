#pragma once

// Tag IDs are numbers in the files and names only in the project settings,
// so a level, prefab, sector preset or UI layout copied in from another
// project keeps that project's tag IDs. Install() makes the registry give a
// new tag an ID nothing in the project uses yet: not one of those files,
// and not the open levels (unsaved edits, a paste).
namespace TagIdsInUse {
    // Once, when the editor starts. Every new tag reads the files that
    // changed since the last one; the rest come from a cache.
    void Install();
}
