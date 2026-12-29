#ifndef TILKY_ENGINE_COMPONENTCLIPBOARD_HPP
#define TILKY_ENGINE_COMPONENTCLIPBOARD_HPP

#include <cstdint>

struct Level;

// Copy Values / Paste Values in a component's menu. One set of values is held
// per component type (per file for scripts), so a Transform and a Sprite can be
// copied one after the other and each pasted onto its own kind. They last until
// the editor closes.
//
// `componentType` is a CMP_* value, `instanceID` the component (a
// ScriptInstanceID for scripts).
namespace ComponentClipboard {
    void Copy(const Level& level, int componentType, std::uint64_t instanceID);

    // Whether values of this component's kind have been copied.
    [[nodiscard]] bool CanPaste(const Level& level, int componentType, std::uint64_t instanceID);

    // Writes the copied values over the component: everything a level saves of
    // it, except Take Values from Level Copy and, on a Camera or a Player
    // Controller, whether it is the active one (a level has one). False if
    // there was nothing to paste.
    bool Paste(Level& level, int componentType, std::uint64_t instanceID);

    // `level` is about to be closed or replaced. What the values copied from it
    // point at (entities, sectors...) means nothing in the next one: pasting
    // leaves those empty, as in any other level.
    void ForgetOrigin(const Level& level);
}

#endif //TILKY_ENGINE_COMPONENTCLIPBOARD_HPP
