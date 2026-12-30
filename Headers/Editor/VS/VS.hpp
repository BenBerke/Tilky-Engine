//
// Created by berke on 12/23/2026.
//

#ifndef TILKY_ENGINE_VSEDITOR_HPP
#define TILKY_ENGINE_VSEDITOR_HPP

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Objects/ScriptPublicType.hpp"

// Visual scripting: scripts made of blocks. A Graph is what the user builds
// and what is saved. Compile() (VSCompiler.hpp) turns it into a Tilky script;
// that script is output only and never read back into blocks.
//
// What a block looks like and turns into is its BlockDef (VSBlocks.hpp).
namespace VS {
    using BlockId = uint32_t;
    using VariableId = uint32_t;

    inline constexpr uint32_t INVALID_ID = std::numeric_limits<uint32_t>::max();

    // --- What can be in a block's input slot ---

    // A block plugged into the slot; its value is the input.
    struct BlockRef {
        BlockId id = INVALID_ID;
        bool operator==(const BlockRef&) const = default;
    };

    // A value an enclosing block hands out: `other` of an OnTriggerEnter
    // event, the index of a loop. `source` is the block that hands it out.
    struct LocalRef {
        BlockId source = INVALID_ID;
        std::string name;
        bool operator==(const LocalRef&) const = default;
    };

    struct VariableRef {
        VariableId id = INVALID_ID;
        bool operator==(const VariableRef&) const = default;
    };

    // An engine enum's value: {"Key", "Space"}.
    struct EnumValue {
        std::string type, value;
        bool operator==(const EnumValue&) const = default;
    };

    // The picked entry of a dropdown slot, by ChoiceDef::key.
    struct Choice {
        std::string key;
        bool operator==(const Choice&) const = default;
    };

    // Texts picked for a string[] slot: the tags of a raycast.
    struct TextList {
        std::vector<std::string> texts;
        bool operator==(const TextList&) const = default;
    };

    // monostate = left empty.
    using Input = std::variant<std::monostate, double, bool, std::string, EnumValue, Choice, BlockRef, LocalRef, VariableRef, TextList>;

    // --- Graph ---

    // A value the script's own function takes. In it, a LocalRef by name.
    struct Parameter {
        std::string name;
        std::string type = "number"; // LuaScriptCompiler::FieldTypeNames(), or "any"
        bool operator==(const Parameter&) const = default;
    };

    struct Block {
        BlockId id = INVALID_ID;
        std::string def; // BlockDef::key. Saved, so a key never changes its meaning

        BlockId nextId = INVALID_ID;  // the block under this one
        std::vector<Input> inputs;    // one per BlockDef::slots; more if the last slot is variadic
        std::vector<BlockId> bodies;  // the first block of each BlockDef::bodies, INVALID_ID = empty
        std::vector<Parameter> parameters; // function.define only

        Vector2 position; // on the canvas
        bool disabled = false; // left out of the script, with what's inside it. An event: with everything under it
    };

    // A variable every block of the graph can use.
    struct Variable {
        VariableId id = INVALID_ID;
        std::string name;
        std::string type = "number"; // LuaScriptCompiler::FieldTypeNames()
        Input defaultValue;          // a number, bool, string or nothing
        bool isPublic = false;       // in the Inspector and reachable from other scripts
        // Instead of defaultValue for a list, a dictionary, a vector or a Key. nullopt: empty
        std::optional<ScriptValue> startsAs = std::nullopt;
        std::string tooltip; // what hovering it in the Inspector shows. Public ones only
    };

    // Where a block sits when it isn't loose on the canvas.
    struct Place {
        enum class Kind : uint8_t { Under, Body, Input };
        BlockId owner = INVALID_ID; // the block above, around or plugged into
        Kind kind = Kind::Under;
        std::size_t index = 0;      // Body: which one. Input: the slot
        bool operator==(const Place&) const = default;
    };

    struct Graph {
        // By id, so references stay valid when other blocks come and go, and
        // saved files keep their order.
        std::map<BlockId, Block> blocks;
        std::vector<Variable> variables;

        // An id is never used twice, or a leftover reference could find a new block.
        BlockId nextBlockId = 0;
        VariableId nextVariableId = 0;

        // Makes a block with its def's default inputs. INVALID_ID if there is no such def.
        BlockId CreateBlock(std::string_view def, Vector2 position = {});

        // Removes a block with everything plugged into it or inside its
        // bodies. The blocks under it move up to the one above.
        void DeleteBlock(BlockId id);

        // nullopt: loose on the canvas (or no such block).
        [[nodiscard]] std::optional<Place> PlaceOf(BlockId id) const;

        // Takes a block out of its place, with the blocks under it. `alone`:
        // those stay behind and move up instead.
        void Detach(BlockId id, bool alone = false);

        // Takes `first`, the blocks under it and `last` out together. The ones
        // under `last` move up; under a loose `first` they become loose.
        void DetachRange(BlockId first, BlockId last);

        // Puts a loose block, and the blocks under it, into a place. What was
        // there goes under them, or - in a slot - becomes loose and is returned.
        BlockId Attach(BlockId id, const Place& place);

        // The block, everything plugged into it and inside its bodies, and with
        // `below` the blocks under it and theirs.
        [[nodiscard]] std::vector<BlockId> Contents(BlockId id, bool below) const;

        // The values blocks around `id` hand out to it, nearest first.
        [[nodiscard]] std::vector<LocalRef> ReachableValues(BlockId id) const;

        // Copies Contents(id) and the variables it uses into a graph of its own.
        [[nodiscard]] Graph Copy(BlockId id) const;
        // Several at once: those right under each other stay together.
        [[nodiscard]] Graph Copy(const std::vector<BlockId>& ids) const;

        // Adds a Copy() made from this graph (`sameGraph`) or another one,
        // loose at `position`. Variables from another graph are matched by name
        // and type, or added. INVALID_ID if the copy is empty.
        BlockId Paste(const Graph& copy, Vector2 position, bool sameGraph);
        // The same for a copy of several: they keep their distances, with the
        // top left at `position`. Returns the loose blocks and those under them.
        std::vector<BlockId> PasteAll(const Graph& copy, Vector2 position, bool sameGraph);

        // The function.define block of that name, or nullptr.
        [[nodiscard]] const Block* FindFunction(std::string_view name) const;

        // Gives a function one more parameter, with a name it doesn't have yet.
        void AddParameter(BlockId function);

        // Clears its uses in the function, and takes it out of the function's calls.
        void RemoveParameter(BlockId function, std::size_t index);

        // Gives every call of the script's own functions one input per
        // parameter. Blocks in slots that are gone become loose.
        void MatchCalls();

        // Clears every use of the variable too.
        void DeleteVariable(VariableId id);

        VariableId CreateVariable(std::string name, std::string type, Input defaultValue = {}, bool isPublic = false);

        // nullptr if there is none.
        [[nodiscard]] Block* FindBlock(BlockId id);
        [[nodiscard]] const Block* FindBlock(BlockId id) const;
        [[nodiscard]] const Variable* FindVariable(VariableId id) const;
    };

    [[nodiscard]] nlohmann::json ToJson(const Graph& graph);

    // False (graph untouched) if the JSON isn't a graph. Blocks this engine
    // version doesn't know are kept; Compile() reports them. Links no editor
    // could have made (circles, a block in two places) are dropped.
    [[nodiscard]] bool FromJson(const nlohmann::json& json, Graph& graph);
}

#endif //TILKY_ENGINE_VSEDITOR_HPP
