#ifndef TILKY_ENGINE_VSBLOCKS_HPP
#define TILKY_ENGINE_VSBLOCKS_HPP

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Headers/Editor/VS/VS.hpp"

// Every kind of block there is. The language's own blocks (if, loops, maths)
// are a table in VSBlocks.cpp; the engine's API (events, properties,
// functions) comes from LuaBindingMetadata, so a new binding gets its blocks
// by being documented there.
//
// Types are LuaBindingMetadata's names: "number", "Entity?", "Entity|Vector3",
// "Entity[]", and "Dictionary<string, number>". A block that works on a list or
// dictionary can name a type by the one in its own slot 0:
//     $value0    an item's, or an entry's value
//     $key0      an entry's key
//     $value0[]  a list of those
// On the canvas they are what is in the slot; in the palette they fit anything.
//
// Templates (BlockDef::code, BodyDef::open, ...) are Luau with holes:
//     %0 .. %9   the slot's input. For a dropdown: the picked ChoiceDef::code, a template too
//     %@         the slots from firstArgument on, as call arguments
//     %v         the names of the def's values, comma separated
//     %%         a percent sign
namespace VS {
    enum class BlockKind : uint8_t {
        Hat,        // starts a chain: an event
        Statement,  // sits in a chain
        Expression, // plugs into a slot
    };

    enum class SlotKind : uint8_t {
        Value,    // anything that has a value of the slot's type
        Choice,   // one of SlotDef::choices
        Variable, // a variable itself, to change it
        Name,     // a name typed in, put into the script as it is
    };

    struct ChoiceDef {
        std::string key;  // saved
        std::string text; // shown: a symbol, or a localisation key
        std::string code;
        // While it is picked:
        std::string takes = {};              // the type of all Value slots
        std::vector<std::string> types = {}; // or of each slot
        std::string gives = {};              // BlockDef::type
        std::string doc = {};
    };

    struct SlotDef {
        std::string name;
        std::string type = "any";
        SlotKind kind = SlotKind::Value;
        Input defaultInput = {};
        std::vector<ChoiceDef> choices = {};
        bool optional = false; // may be left empty
        bool variadic = false; // last slot only: takes any number of inputs
        int sameTypeAs = -1;   // takes the type of the variable in this slot instead of `type`
    };

    // A value the block hands to the blocks inside it, see LocalRef.
    struct ValueDef {
        std::string name, type;
    };

    // A place for a chain of blocks inside a block.
    struct BodyDef {
        std::string open;         // the line before the body
        bool skipIfEmpty = false; // an empty body leaves `open` out too: else
        bool isLoop = false;      // break and continue work inside
        bool isFunction = false;  // runs on its own: can't break a loop around it
    };

    struct BlockDef {
        std::string key;      // saved in graphs: never change or reuse one
        std::string category; // "flow", "math", "event", or an engine type's name
        std::string group;    // a part of a large category: "physics" events
        BlockKind kind = BlockKind::Statement;
        std::string code;     // the statement or expression; unused with bodies
        std::string type;     // Expression: what it gives
        std::vector<SlotDef> slots;
        std::vector<ValueDef> values;
        std::vector<BodyDef> bodies;
        std::string close;    // the line after the last body
        int firstArgument = 0;
        bool isCall = false;           // Expression that can be a statement too
        bool returnsSeveral = false;   // only the first value is used
        bool needsLoop = false;        // break, continue
        bool inPairs = false;          // no slots, but any number of inputs: a key, its value, a key...; a blank pair doesn't count
        // The engine's blocks: what DisplayText makes their text from, in the current language.
        std::string textPattern;   // a localisation key whose text has [name] and [type], or empty: just textName
        std::string textName, textType;
        std::string textArguments; // " {1} {2}"
        std::string doc;
    };

    // The engine's blocks are only there once scripting is initialized
    // (LevelSystem::EnsureScriptingInitialized). Addresses stay valid.
    [[nodiscard]] const std::deque<BlockDef>& AllBlockDefs();
    [[nodiscard]] const BlockDef* FindBlockDef(std::string_view key);

    // The same blocks, the most used first (VSPriority.hpp): for lists.
    [[nodiscard]] const std::vector<const BlockDef*>& BlocksByPriority();

    // A block from before alike blocks were merged (VSMerge.hpp) becomes the
    // merged one. Blocks that are up to date stay as they are.
    void UpgradeBlock(Block& block);

    // The picked entry of the block's first dropdown, or nullptr.
    [[nodiscard]] const ChoiceDef* PickedChoice(const Block& block);

    // A block that gives a value, with its dropdown on `choice` if it has one.
    struct BlockPick {
        const BlockDef* def = nullptr;
        const ChoiceDef* choice = nullptr;

        // The type of the value.
        [[nodiscard]] const std::string& Gives() const { return choice && !choice->gives.empty() ? choice->gives : def->type; }
    };

    // The blocks one would first think of for a value of this type: Vector3
    // for a Vector3, "Rigidbody of" for a Rigidbody. Only one: a click on an
    // empty slot can put it in.
    [[nodiscard]] std::vector<BlockPick> UsualBlocks(std::string_view type);

    // The block, on the first dropdown entry whose value fits `wanted`. nullopt if none does.
    [[nodiscard]] std::optional<BlockPick> PickThatGives(const BlockDef& def, std::string_view wanted);

    // What's written on the block, with {0}, {1}... where its slots go.
    [[nodiscard]] std::string DisplayText(const BlockDef& def);

    // A dropdown entry's text.
    [[nodiscard]] std::string ChoiceText(const ChoiceDef& choice);

    // Letters, digits and _, not starting with a digit.
    [[nodiscard]] bool IsIdentifier(std::string_view name);

    // The values of an engine enum, or empty if there is no enum of that name.
    [[nodiscard]] std::vector<std::string> EnumValueNames(std::string_view type);

    // Whether a value of type `from` may go where `to` is wanted. When it only
    // might fit (any, a nil-able, one of several types), it does.
    [[nodiscard]] bool TypesFit(std::string_view from, std::string_view to);

    // The type of what's in a slot. Empty: nothing there, or it has no value.
    [[nodiscard]] std::string InputType(const Graph& graph, const Input& input);

    // Whether `input` may go into slot `slotIndex` of `block`: what the canvas
    // asks before it lets go of a block, and the compiler again.
    [[nodiscard]] bool InputFits(const Graph& graph, const Block& block, std::size_t slotIndex, const Input& input);

    // Whether nothing is filled in yet at input `index` of an inPairs block: "" is no key.
    [[nodiscard]] bool IsBlankInPair(const Block& block, std::size_t index);

    // The slot an input belongs to; the inputs past the end belong to a
    // variadic last slot. A call of the script's own function has one per
    // parameter after its name.
    [[nodiscard]] std::optional<SlotDef> SlotOf(const Graph& graph, const Block& block, std::size_t inputIndex);

    // Without the extra inputs of a variadic slot.
    [[nodiscard]] std::size_t SlotCount(const Graph& graph, const Block& block);

    // BlockDef::values, or a function's parameters.
    [[nodiscard]] std::vector<ValueDef> ValuesOf(const Block& block);

    // The name in a function.define or function.call.
    [[nodiscard]] std::string FunctionName(const Block& block);
}

#endif //TILKY_ENGINE_VSBLOCKS_HPP
