//
// Created by berke on 12/24/2026.
//

#include "Headers/Editor/VS/VS.hpp"

#include <algorithm>
#include <ranges>
#include <utility>
#include <type_traits>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Editor/VS/VSBlocks.hpp"
#include "Headers/Map/LevelSerialization.hpp"

namespace VS {
    BlockId Graph::CreateBlock(const std::string_view def, const Vector2 position) {
        Block block;
        block.def = def;
        UpgradeBlock(block);
        const BlockDef* blockDef = FindBlockDef(block.def);
        if (!blockDef) return INVALID_ID;
        const std::vector<Input> given = std::move(block.inputs); // the dropdown of a merged block

        block.inputs.clear();
        block.id = nextBlockId++;
        block.def = blockDef->key;
        block.position = position;
        for (std::size_t i = 0; i < blockDef->slots.size(); ++i) {
            const bool isGiven = i < given.size() && std::holds_alternative<Choice>(given[i]);
            block.inputs.push_back(isGiven ? given[i] : blockDef->slots[i].defaultInput);
        }
        for (std::size_t i = 0; i < block.inputs.size(); ++i)
            if (blockDef->slots[i].kind == SlotKind::Value) block.inputs[i] = SlotOf(*this, block, i)->defaultInput;
        if (blockDef->inPairs) block.inputs.resize(2); // a blank entry, to show what goes in
        block.bodies.assign(blockDef->bodies.size(), INVALID_ID);

        // A new function gets a free name; a new call, a function there is.
        if (block.def == "function.define") {
            const std::string name = FunctionName(block);
            for (int i = 2; FindFunction(FunctionName(block)); ++i) block.inputs.front() = name + std::to_string(i);
        }
        else if (block.def == "function.call" && !FindFunction(FunctionName(block))) {
            const auto function = std::ranges::find_if(blocks, [](const auto& each) { return each.second.def == "function.define"; });
            if (function != blocks.end()) block.inputs.front() = FunctionName(function->second);
        }

        const BlockId id = block.id;
        blocks.emplace(id, std::move(block));
        return id;
    }

    namespace {
        // What a slot starts with, for one that is emptied.
        Input DefaultInput(const Graph& graph, const Block& block, const std::size_t index) {
            const std::optional<SlotDef> slot = SlotOf(graph, block, index);
            return slot ? slot->defaultInput : Input();
        }

        BlockId PluggedIn(const Input& input) {
            const BlockRef* plugged = std::get_if<BlockRef>(&input);
            return plugged ? plugged->id : INVALID_ID;
        }
    }

    void Graph::DeleteBlock(const BlockId id) {
        if (!FindBlock(id)) return;
        Detach(id, true);

        const std::vector<BlockId> deleted = Contents(id, false);
        for (const BlockId gone : deleted) blocks.erase(gone);

        for (Block& block : blocks | std::views::values)
            for (std::size_t i = 0; i < block.inputs.size(); ++i)
                if (const LocalRef* local = std::get_if<LocalRef>(&block.inputs[i]); local && std::ranges::find(deleted, local->source) != deleted.end())
                    block.inputs[i] = DefaultInput(*this, block, i);
    }

    std::optional<Place> Graph::PlaceOf(const BlockId id) const {
        if (id == INVALID_ID) return std::nullopt;
        for (const Block& block : blocks | std::views::values) {
            if (block.nextId == id) return Place{block.id, Place::Kind::Under, 0};
            for (std::size_t i = 0; i < block.bodies.size(); ++i)
                if (block.bodies[i] == id) return Place{block.id, Place::Kind::Body, i};
            for (std::size_t i = 0; i < block.inputs.size(); ++i)
                if (PluggedIn(block.inputs[i]) == id) return Place{block.id, Place::Kind::Input, i};
        }
        return std::nullopt;
    }

    void Graph::Detach(const BlockId id, const bool alone) {
        Block* block = FindBlock(id);
        if (!block) return;

        BlockId left = INVALID_ID;
        if (alone) std::swap(left, block->nextId);

        const std::optional<Place> place = PlaceOf(id);
        if (!place) {
            if (Block* below = FindBlock(left)) below->position = block->position;
            return;
        }

        Block& owner = blocks.at(place->owner);
        if (place->kind == Place::Kind::Under) owner.nextId = left;
        else if (place->kind == Place::Kind::Body) owner.bodies[place->index] = left;
        else owner.inputs[place->index] = DefaultInput(*this, owner, place->index);
    }

    void Graph::DetachRange(const BlockId first, const BlockId last) {
        Block* end = FindBlock(last);
        if (!FindBlock(first) || !end) return;

        const BlockId after = std::exchange(end->nextId, INVALID_ID);
        const std::optional<Place> place = PlaceOf(first);
        Detach(first);
        if (!place || after == INVALID_ID) return;

        Block& owner = blocks.at(place->owner);
        if (place->kind == Place::Kind::Under) owner.nextId = after;
        else if (place->kind == Place::Kind::Body) owner.bodies[place->index] = after;
    }

    BlockId Graph::Attach(const BlockId id, const Place& place) {
        Block* block = FindBlock(id);
        Block* owner = FindBlock(place.owner);
        if (!block || !owner) return INVALID_ID;

        if (place.kind == Place::Kind::Input) {
            if (place.index >= owner->inputs.size()) owner->inputs.resize(place.index + 1);
            const BlockId replaced = PluggedIn(owner->inputs[place.index]);
            owner->inputs[place.index] = BlockRef{id};
            return FindBlock(replaced) ? replaced : INVALID_ID;
        }

        if (place.kind == Place::Kind::Body && place.index >= owner->bodies.size()) owner->bodies.resize(place.index + 1, INVALID_ID);
        BlockId& link = place.kind == Place::Kind::Under ? owner->nextId : owner->bodies[place.index];

        Block* last = block;
        while (Block* below = FindBlock(last->nextId)) last = below;
        last->nextId = link;
        link = id;
        return INVALID_ID;
    }

    std::vector<BlockId> Graph::Contents(const BlockId id, const bool below) const {
        std::vector<BlockId> found;
        const auto add = [&](const auto& self, const BlockId at, const bool withBelow) -> void {
            const Block* block = FindBlock(at);
            if (!block) return;
            found.push_back(at);
            for (const Input& input : block->inputs) self(self, PluggedIn(input), false);
            for (const BlockId body : block->bodies) self(self, body, true);
            if (withBelow) self(self, block->nextId, true);
        };
        add(add, id, below);
        return found;
    }

    std::vector<LocalRef> Graph::ReachableValues(const BlockId id) const {
        std::vector<LocalRef> values;
        for (std::optional<Place> place = PlaceOf(id); place; place = PlaceOf(place->owner)) {
            const Block& owner = blocks.at(place->owner);
            const BlockDef* def = FindBlockDef(owner.def);
            // Under a block isn't inside it, except under an event. A block's own slots don't see its values either.
            const bool inside = place->kind == Place::Kind::Body || (place->kind == Place::Kind::Under && def && def->kind == BlockKind::Hat);
            if (!def || !inside) continue;
            for (const ValueDef& value : ValuesOf(owner)) values.push_back({owner.id, value.name});
        }
        return values;
    }

    Graph Graph::Copy(const BlockId id) const { return Copy(std::vector{id}); }

    Graph Graph::Copy(const std::vector<BlockId>& ids) const {
        Graph copy;
        for (const BlockId id : ids)
            for (const BlockId each : Contents(id, false)) copy.blocks.emplace(each, blocks.at(each));
        if (copy.blocks.empty()) return copy;

        for (Block& block : copy.blocks | std::views::values)
            if (!copy.blocks.contains(block.nextId)) block.nextId = INVALID_ID;
        for (const Variable& variable : variables)
            for (const Block& block : copy.blocks | std::views::values)
                if (std::ranges::find(block.inputs, Input(VariableRef{variable.id})) != block.inputs.end()) {
                    copy.variables.push_back(variable);
                    break;
                }

        copy.nextBlockId = nextBlockId;
        copy.nextVariableId = nextVariableId;
        return copy;
    }

    BlockId Graph::Paste(const Graph& copy, const Vector2 position, const bool sameGraph) {
        const std::vector<BlockId> pasted = PasteAll(copy, position, sameGraph);
        return pasted.empty() ? INVALID_ID : pasted.front();
    }

    std::vector<BlockId> Graph::PasteAll(const Graph& copy, const Vector2 position, const bool sameGraph) {
        std::map<BlockId, BlockId> newIds;
        for (const BlockId id : copy.blocks | std::views::keys) newIds.emplace(id, nextBlockId++);
        const auto renamed = [&](const BlockId id) {
            const auto found = newIds.find(id);
            return found == newIds.end() ? INVALID_ID : found->second;
        };

        std::map<VariableId, VariableId> newVariables;
        for (const Variable& variable : copy.variables) {
            const auto own = std::ranges::find_if(variables, [&](const Variable& v) {
                return sameGraph ? v.id == variable.id : v.name == variable.name && v.type == variable.type;
            });
            if (own != variables.end()) newVariables[variable.id] = own->id;
            else {
                newVariables[variable.id] = CreateVariable(variable.name, variable.type, variable.defaultValue, variable.isPublic);
                variables.back().startsAs = variable.startsAs;
                variables.back().tooltip = variable.tooltip;
            }
        }

        std::vector<BlockId> roots;
        for (const Block& original : copy.blocks | std::views::values) {
            if (!copy.PlaceOf(original.id)) roots.push_back(renamed(original.id));

            Block block = original;
            block.id = renamed(original.id);
            block.nextId = renamed(original.nextId);
            for (BlockId& body : block.bodies) body = renamed(body);

            for (std::size_t i = 0; i < block.inputs.size(); ++i) {
                Input& input = block.inputs[i];
                if (BlockRef* plugged = std::get_if<BlockRef>(&input)) plugged->id = renamed(plugged->id);
                else if (VariableRef* variable = std::get_if<VariableRef>(&input)) variable->id = newVariables.contains(variable->id) ? newVariables[variable->id] : INVALID_ID;
                else if (LocalRef* local = std::get_if<LocalRef>(&input)) {
                    if (const BlockId source = renamed(local->source); source != INVALID_ID) local->source = source;
                    else if (!sameGraph) input = DefaultInput(*this, block, i);
                }
            }
            blocks.emplace(block.id, std::move(block));
        }

        if (roots.empty()) return {};
        Vector2 corner = blocks.at(roots.front()).position;
        for (const BlockId root : roots) corner = {std::min(corner.x, blocks.at(root).position.x), std::min(corner.y, blocks.at(root).position.y)};

        std::vector<BlockId> pasted;
        for (const BlockId root : roots) {
            Block& block = blocks.at(root);
            block.position = {block.position.x - corner.x + position.x, block.position.y - corner.y + position.y};
            for (BlockId id = root; id != INVALID_ID; id = blocks.at(id).nextId) pasted.push_back(id);
        }
        return pasted;
    }

    const Block* Graph::FindFunction(const std::string_view name) const {
        const Block* disabled = nullptr;
        for (const Block& block : blocks | std::views::values) {
            if (block.def != "function.define" || FunctionName(block) != name) continue;
            if (!block.disabled) return &block;
            disabled = &block;
        }
        return disabled;
    }

    void Graph::AddParameter(const BlockId function) {
        Block* block = FindBlock(function);
        if (!block) return;
        std::string name = "value";
        for (int i = 2; std::ranges::find(block->parameters, name, &Parameter::name) != block->parameters.end(); ++i) name = "value" + std::to_string(i);
        block->parameters.push_back({name});
    }

    namespace {
        // Takes what's in a slot out of the block. A plugged-in block becomes
        // loose, above everything the slot's block is part of.
        void EraseInput(Graph& graph, Block& block, const std::size_t index) {
            const BlockId plugged = index < block.inputs.size() ? PluggedIn(block.inputs[index]) : INVALID_ID;
            if (index < block.inputs.size()) block.inputs.erase(block.inputs.begin() + static_cast<std::ptrdiff_t>(index));

            Block* loose = graph.FindBlock(plugged);
            if (!loose) return;
            BlockId root = block.id;
            while (const std::optional<Place> place = graph.PlaceOf(root)) root = place->owner;
            const Vector2 at = graph.FindBlock(root)->position;
            loose->position = {at.x, at.y - 40.0f};
        }
    }

    void Graph::RemoveParameter(const BlockId function, const std::size_t index) {
        Block* block = FindBlock(function);
        if (!block || index >= block->parameters.size()) return;

        const Input removed = LocalRef{function, block->parameters[index].name};
        const bool isCalled = FindFunction(FunctionName(*block)) == block;
        for (Block& each : blocks | std::views::values) {
            for (std::size_t i = 0; i < each.inputs.size(); ++i)
                if (each.inputs[i] == removed) each.inputs[i] = DefaultInput(*this, each, i);
            if (isCalled && each.def == "function.call" && FunctionName(each) == FunctionName(*block)) EraseInput(*this, each, index + 1);
        }
        block->parameters.erase(block->parameters.begin() + static_cast<std::ptrdiff_t>(index));
    }

    void Graph::MatchCalls() {
        for (Block& block : blocks | std::views::values) {
            if (block.def != "function.call") continue;
            const Block* function = FindFunction(FunctionName(block));
            if (!function) continue;

            const std::size_t count = function->parameters.size() + 1;
            while (block.inputs.size() > count) EraseInput(*this, block, block.inputs.size() - 1);
            while (block.inputs.size() < count) block.inputs.push_back(DefaultInput(*this, block, block.inputs.size()));
        }
    }

    void Graph::DeleteVariable(const VariableId id) {
        std::erase_if(variables, [id](const Variable& variable) { return variable.id == id; });
        for (Block& block : blocks | std::views::values)
            for (std::size_t i = 0; i < block.inputs.size(); ++i)
                if (block.inputs[i] == Input(VariableRef{id})) block.inputs[i] = DefaultInput(*this, block, i);
    }

    VariableId Graph::CreateVariable(std::string name, std::string type, Input defaultValue, const bool isPublic) {
        variables.push_back({nextVariableId, std::move(name), std::move(type), std::move(defaultValue), isPublic});
        return nextVariableId++;
    }

    Block* Graph::FindBlock(const BlockId id) {
        const auto found = blocks.find(id);
        return found == blocks.end() ? nullptr : &found->second;
    }

    const Block* Graph::FindBlock(const BlockId id) const {
        const auto found = blocks.find(id);
        return found == blocks.end() ? nullptr : &found->second;
    }

    const Variable* Graph::FindVariable(const VariableId id) const {
        const auto found = std::ranges::find(variables, id, &Variable::id);
        return found == variables.end() ? nullptr : &*found;
    }

    namespace {
        using nlohmann::json;

        constexpr int kFormatVersion = 1;

        json InputToJson(const Input& input) {
            return std::visit([]<typename T>(const T& value) -> json {
                if constexpr (std::is_same_v<T, std::monostate>) return nullptr;
                else if constexpr (std::is_same_v<T, EnumValue>) return {{"enum", value.type}, {"value", value.value}};
                else if constexpr (std::is_same_v<T, TextList>) return {{"list", value.texts}};
                else if constexpr (std::is_same_v<T, Choice>) return {{"choice", value.key}};
                else if constexpr (std::is_same_v<T, BlockRef>) return {{"block", value.id}};
                else if constexpr (std::is_same_v<T, LocalRef>) return {{"local", value.name}, {"source", value.source}};
                else if constexpr (std::is_same_v<T, VariableRef>) return {{"variable", value.id}};
                else return value;
            }, input);
        }

        Input InputFromJson(const json& value) {
            if (value.is_number()) return value.get<double>();
            if (value.is_boolean()) return value.get<bool>();
            if (value.is_string()) return value.get<std::string>();
            if (!value.is_object()) return {};

            if (value.contains("enum")) return EnumValue{value.at("enum").get<std::string>(), value.at("value").get<std::string>()};
            if (value.contains("list")) return TextList{value.at("list").get<std::vector<std::string>>()};
            if (value.contains("choice")) return Choice{value.at("choice").get<std::string>()};
            if (value.contains("block")) return BlockRef{value.at("block").get<BlockId>()};
            if (value.contains("local")) return LocalRef{value.at("source").get<BlockId>(), value.at("local").get<std::string>()};
            if (value.contains("variable")) return VariableRef{value.at("variable").get<VariableId>()};
            return {};
        }

        // INVALID_ID is left out of the file or written as null.
        json IdToJson(const BlockId id) { return id == INVALID_ID ? json(nullptr) : json(id); }
        // Every block gets at most one place, and none is inside itself:
        // drawing and editing follow links without looking for circles.
        void DropBadLinks(Graph& graph) {
            std::map<BlockId, BlockId> owners;
            const auto keeps = [&](const BlockId owner, const BlockId id) {
                if (!graph.FindBlock(id) || owners.contains(id)) return false;
                for (BlockId at = owner; at != INVALID_ID; at = owners.contains(at) ? owners[at] : INVALID_ID)
                    if (at == id) return false;
                owners[id] = owner;
                return true;
            };

            for (Block& block : graph.blocks | std::views::values) {
                if (!keeps(block.id, block.nextId)) block.nextId = INVALID_ID;
                for (BlockId& body : block.bodies)
                    if (!keeps(block.id, body)) body = INVALID_ID;
                for (Input& input : block.inputs)
                    if (std::holds_alternative<BlockRef>(input) && !keeps(block.id, PluggedIn(input))) input = {};
            }
        }

        BlockId IdFromJson(const json& value) { return value.is_number_unsigned() ? value.get<BlockId>() : INVALID_ID; }
    }

    json ToJson(const Graph& graph) {
        json blocks = json::array();
        for (const Block& block : graph.blocks | std::views::values) {
            json saved = {{"id", block.id}, {"def", block.def}, {"position", {block.position.x, block.position.y}}};
            if (block.nextId != INVALID_ID) saved["next"] = block.nextId;
            if (block.disabled) saved["disabled"] = true;
            for (const Input& input : block.inputs) saved["inputs"].push_back(InputToJson(input));
            for (const BlockId body : block.bodies) saved["bodies"].push_back(IdToJson(body));
            for (const Parameter& parameter : block.parameters) saved["parameters"].push_back({{"name", parameter.name}, {"type", parameter.type}});
            blocks.push_back(std::move(saved));
        }

        json variables = json::array();
        for (const Variable& variable : graph.variables) {
            json saved = {{"id", variable.id}, {"name", variable.name}, {"type", variable.type},
                          {"default", InputToJson(variable.defaultValue)}, {"public", variable.isPublic}};
            if (variable.startsAs) saved["startsAs"] = LevelSerialization::ScriptValueToJson(*variable.startsAs);
            if (!variable.tooltip.empty()) saved["tooltip"] = variable.tooltip;
            variables.push_back(std::move(saved));
        }

        return {{"version", kFormatVersion}, {"nextBlockId", graph.nextBlockId}, {"nextVariableId", graph.nextVariableId},
                {"blocks", std::move(blocks)}, {"variables", std::move(variables)}};
    }

    bool FromJson(const json& source, Graph& graph) {
        try {
            if (source.at("version").get<int>() > kFormatVersion) {
                spdlog::error("This block script was saved by a newer engine version");
                return false;
            }

            Graph loaded;
            loaded.nextBlockId = source.value("nextBlockId", 0u);
            loaded.nextVariableId = source.value("nextVariableId", 0u);

            for (const json& saved : source.at("blocks")) {
                Block block;
                block.id = saved.at("id").get<BlockId>();
                block.def = saved.at("def").get<std::string>();
                block.nextId = IdFromJson(saved.value("next", json()));
                block.disabled = saved.value("disabled", false);
                block.position = {saved.at("position").at(0).get<float>(), saved.at("position").at(1).get<float>()};
                for (const json& input : saved.value("inputs", json::array())) block.inputs.push_back(InputFromJson(input));
                for (const json& body : saved.value("bodies", json::array())) block.bodies.push_back(IdFromJson(body));
                for (const json& parameter : saved.value("parameters", json::array()))
                    block.parameters.push_back({parameter.at("name").get<std::string>(), parameter.at("type").get<std::string>()});

                UpgradeBlock(block);

                loaded.nextBlockId = std::max(loaded.nextBlockId, block.id + 1);
                loaded.blocks.insert_or_assign(block.id, std::move(block));
            }

            for (const json& saved : source.at("variables")) {
                Variable variable;
                variable.id = saved.at("id").get<VariableId>();
                variable.name = saved.at("name").get<std::string>();
                variable.type = saved.at("type").get<std::string>();
                variable.defaultValue = InputFromJson(saved.value("default", json()));
                variable.isPublic = saved.value("public", false);
                if (saved.contains("startsAs")) variable.startsAs = LevelSerialization::ScriptValueFromJson(saved.at("startsAs"));
                variable.tooltip = saved.value("tooltip", "");

                loaded.nextVariableId = std::max(loaded.nextVariableId, variable.id + 1);
                loaded.variables.push_back(std::move(variable));
            }

            DropBadLinks(loaded);
            graph = std::move(loaded);
            return true;
        }
        catch (const json::exception& e) {
            spdlog::error("Not a block script: {}", e.what());
            return false;
        }
    }
}
