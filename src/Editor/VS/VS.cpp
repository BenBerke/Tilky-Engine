//
// Created by berke on 12/24/2026.
//

#include "Headers/Editor/VS/VS.hpp"

#include <algorithm>
#include <ranges>
#include <type_traits>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Editor/VS/VSBlocks.hpp"

namespace VS {
    BlockId Graph::CreateBlock(const std::string_view def, const Vector2 position) {
        const BlockDef* blockDef = FindBlockDef(def);
        if (!blockDef) return INVALID_ID;

        Block block;
        block.id = nextBlockId++;
        block.def = blockDef->key;
        block.position = position;
        for (const SlotDef& slot : blockDef->slots) block.inputs.push_back(slot.defaultInput);
        block.bodies.assign(blockDef->bodies.size(), INVALID_ID);

        const BlockId id = block.id;
        blocks.emplace(id, std::move(block));
        return id;
    }

    namespace {
        // What a slot starts with, for one that is emptied.
        Input DefaultInput(const Block& block, const std::size_t index) {
            const BlockDef* def = FindBlockDef(block.def);
            const SlotDef* slot = def ? SlotOf(*def, index) : nullptr;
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
                    block.inputs[i] = DefaultInput(block, i);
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
        else owner.inputs[place->index] = DefaultInput(owner, place->index);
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
            for (const ValueDef& value : def->values) values.push_back({owner.id, value.name});
        }
        return values;
    }

    Graph Graph::Copy(const BlockId id) const {
        Graph copy;
        for (const BlockId each : Contents(id, false)) copy.blocks.emplace(each, blocks.at(each));
        if (copy.blocks.empty()) return copy;

        copy.blocks.at(id).nextId = INVALID_ID;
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
            newVariables[variable.id] = own != variables.end() ? own->id
                                                               : CreateVariable(variable.name, variable.type, variable.defaultValue, variable.isPublic);
        }

        BlockId root = INVALID_ID;
        for (const Block& original : copy.blocks | std::views::values) {
            if (!copy.PlaceOf(original.id)) root = renamed(original.id);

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
                    else if (!sameGraph) input = DefaultInput(block, i);
                }
            }
            blocks.emplace(block.id, std::move(block));
        }

        if (Block* block = FindBlock(root)) block->position = position;
        return root;
    }

    void Graph::DeleteVariable(const VariableId id) {
        std::erase_if(variables, [id](const Variable& variable) { return variable.id == id; });
        for (Block& block : blocks | std::views::values)
            for (std::size_t i = 0; i < block.inputs.size(); ++i)
                if (block.inputs[i] == Input(VariableRef{id})) block.inputs[i] = DefaultInput(block, i);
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
            for (const Input& input : block.inputs) saved["inputs"].push_back(InputToJson(input));
            for (const BlockId body : block.bodies) saved["bodies"].push_back(IdToJson(body));
            blocks.push_back(std::move(saved));
        }

        json variables = json::array();
        for (const Variable& variable : graph.variables)
            variables.push_back({{"id", variable.id}, {"name", variable.name}, {"type", variable.type},
                                 {"default", InputToJson(variable.defaultValue)}, {"public", variable.isPublic}});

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
                block.position = {saved.at("position").at(0).get<float>(), saved.at("position").at(1).get<float>()};
                for (const json& input : saved.value("inputs", json::array())) block.inputs.push_back(InputFromJson(input));
                for (const json& body : saved.value("bodies", json::array())) block.bodies.push_back(IdFromJson(body));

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
