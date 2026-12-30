#include "Headers/Editor/AssetEditors/VisualScriptEditor.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <ranges>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/CodeEditor/ScriptIntellisense.hpp"
#include "Headers/Editor/VS/VSFile.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/TagRegistry.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;
    using VS::BlockDef;
    using VS::BlockId;
    using VS::BlockKind;
    using VS::SlotDef;
    using VS::SlotKind;

    // Sizes at zoom 1.
    constexpr float FONT_SIZE = 15.0f;
    constexpr float PAD_X = 9.0f;
    constexpr float PAD_Y = 5.0f;
    constexpr float ITEM_GAP = 6.0f;
    constexpr float WRAP_WIDTH = 460.0f; // a block's row breaks after this
    constexpr float BODY_INDENT = 14.0f;
    constexpr float EMPTY_BODY = 24.0f;
    constexpr float BODY_BAR = 22.0f;
    constexpr float FOOT = 12.0f;
    constexpr float ROUNDING = 5.0f;
    constexpr float SNAP_DISTANCE = 32.0f;
    constexpr float MIN_ZOOM = 0.3f;
    constexpr float MAX_ZOOM = 2.5f;
    constexpr float GRID = 32.0f;

    constexpr std::size_t MAX_UNDO = 200;
    constexpr double TYPE_CHECK_DELAY = 0.5; // after the last edit

    constexpr ImU32 ERROR_COLOR = IM_COL32(242, 90, 77, 255);
    constexpr ImU32 DROP_COLOR = IM_COL32(255, 255, 255, 230);
    constexpr const char* CLIPBOARD_MARK = "tilkyBlocks";

    ImVec2 Add(const ImVec2 a, const ImVec2 b) { return {a.x + b.x, a.y + b.y}; }
    ImVec2 Subtract(const ImVec2 a, const ImVec2 b) { return {a.x - b.x, a.y - b.y}; }
    bool Contains(const ImVec2 min, const ImVec2 max, const ImVec2 p) { return p.x >= min.x && p.y >= min.y && p.x < max.x && p.y < max.y; }

    // The engine's types all share a colour: there are dozens.
    ImU32 CategoryColor(const std::string& category) {
        static const std::map<std::string, ImU32> colors = {
            {"event", IM_COL32(168, 122, 28, 255)},    {"flow", IM_COL32(171, 86, 36, 255)},  {"function", IM_COL32(163, 58, 92, 255)},
            {"variable", IM_COL32(176, 72, 40, 255)},  {"math", IM_COL32(52, 118, 62, 255)},  {"logic", IM_COL32(28, 116, 116, 255)},
            {"text", IM_COL32(88, 104, 48, 255)},      {"vector", IM_COL32(104, 70, 150, 255)},
            {"list", IM_COL32(36, 104, 134, 255)},     {"dictionary", IM_COL32(134, 62, 128, 255)},
        };
        const auto found = colors.find(category);
        return found == colors.end() ? IM_COL32(52, 88, 152, 255) : found->second;
    }

    ImU32 Shade(const ImU32 color, const float amount) {
        ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
        const auto shade = [amount](const float v) { return amount >= 0.0f ? v + (1.0f - v) * amount : v * (1.0f + amount); };
        return ImGui::ColorConvertFloat4ToU32(ImVec4(shade(c.x), shade(c.y), shade(c.z), c.w));
    }

    // --- The palette ---

    // The header a category is under. A type that isn't here is under "other".
    std::string SectionOf(const BlockDef& def) {
        static const std::map<std::string, std::string> sections = {
            {"event", "event"}, {"flow", "flow"}, {"function", "function"}, {"variable", "variable"}, {"logic", "logic"}, {"math", "math"}, {"text", "text"},
            {"list", "list"}, {"dictionary", "dictionary"},
            {"vector", "vector"}, {"Vector2", "vector"}, {"Vector3", "vector"}, {"Vector4", "vector"},
            {"Entity", "entity"}, {"Behaviour", "entity"},
            {"Transform", "component"}, {"Sprite", "component"}, {"AudioSource", "component"}, {"PlayerController", "component"}, {"Camera", "component"},
            {"Collider", "component"}, {"Rigidbody", "component"}, {"Model", "component"}, {"Flipbook", "component"}, {"Pathfinder", "component"},
            {"ModelAnimation", "component"}, {"MonsterAI", "component"}, {"ParticleEmitter", "component"}, {"Light", "component"},
            {"UI", "ui"}, {"UITransform", "ui"}, {"UISprite", "ui"}, {"UIText", "ui"}, {"UIButton", "ui"}, {"UIToggle", "ui"}, {"Game.MessageBox", "ui"},
            {"Wall", "world"}, {"Sector", "world"}, {"SectorFloor", "world"},
            {"Input", "input"}, {"Cursor", "input"}, {"Audio", "audio"}, {"Music", "audio"}, {"Renderer", "rendering"}, {"Game.Sky", "rendering"},
            {"Game", "game"}, {"GameTime", "game"}, {"LevelInfo", "game"}, {"SaveGameInfo", "game"}, {"Saving", "game"}, {"Debug", "game"},
        };
        if (def.key.starts_with("global.")) return "entity";
        if (def.category == "mathT") return def.group.starts_with("Vector") || def.group == "quaternion" ? "vector" : "math";
        const auto found = sections.find(def.category);
        return found == sections.end() ? "other" : found->second;
    }

    // The headers' order, and the ones under them as they come.
    constexpr const char* SECTIONS[] = {"event", "flow", "function", "variable", "logic", "math", "text", "list", "dictionary", "vector",
                                        "entity", "component", "ui", "world", "input", "audio", "rendering", "game", "other"};

    std::string HeaderName(const std::string& name) {
        if (const std::string* text = Localisation::Find("editor.vs.category." + name)) return *text;
        return LuaScriptCompiler::DisplayNameFromIdentifier(name.starts_with("Game.") ? name.substr(5) : name);
    }

    // A header with blocks and more headers under it.
    struct Folder {
        std::string name;
        std::vector<const BlockDef*> blocks;
        std::vector<Folder> folders;

        Folder& Sub(const std::string& sub) {
            const auto found = std::ranges::find(folders, sub, &Folder::name);
            return found == folders.end() ? folders.emplace_back(Folder{sub}) : *found;
        }
    };

    // This entity and this sector: at the top of the Variables tab instead.
    constexpr const char* THIS_BLOCKS[] = {"global.entity", "global.sector"};

    // Types with this many blocks get Get, Set and Actions headers.
    constexpr std::size_t SPLIT_TYPE_AT = 10;

    const std::vector<Folder>& PaletteFolders() {
        static std::vector<Folder> folders;
        static std::size_t madeFor = 0;
        const auto& defs = VS::AllBlockDefs();
        if (madeFor == defs.size()) return folders;
        madeFor = defs.size();

        folders.clear();
        for (const char* section : SECTIONS) folders.push_back({section});

        std::map<std::string, std::size_t> counts;
        for (const BlockDef& def : defs) ++counts[def.category];

        const auto folderOf = [&counts](const BlockDef& def) -> Folder& {
            Folder* folder = &*std::ranges::find(folders, SectionOf(def), &Folder::name);
            const std::string prefix = def.key.substr(0, def.key.find('.'));
            const bool ofType = prefix == "get" || prefix == "set" || (prefix == "call" && def.category != "flow");

            if (!def.group.empty()) folder = &folder->Sub(def.group);
            else if (ofType) {
                if (def.category != "Entity") folder = &folder->Sub(def.category); // has a header of its own
                if (counts[def.category] >= SPLIT_TYPE_AT) folder = &folder->Sub(prefix);
            }
            return *folder;
        };
        for (const BlockDef& def : defs)
            if (std::ranges::find(THIS_BLOCKS, def.key) == std::end(THIS_BLOCKS)) folderOf(def);
        // The headers are as the API has them, the blocks under each by how much they are used.
        for (const BlockDef* def : VS::BlocksByPriority())
            if (std::ranges::find(THIS_BLOCKS, def->key) == std::end(THIS_BLOCKS)) folderOf(*def).blocks.push_back(def);
        std::erase_if(folders, [](const Folder& folder) { return folder.blocks.empty() && folder.folders.empty(); });

        // Types by name; events, maths and Get / Set / Actions keep their order.
        for (Folder& folder : folders)
            if (folder.name != "event" && folder.name != "math" && folder.name != "vector" && folder.name != "entity")
                std::ranges::sort(folder.folders, {}, [](const Folder& sub) { return HeaderName(sub.name); });
        return folders;
    }

    template <typename Row>
    void DrawFolder(const Folder& folder, const bool top, const Row& row) {
        ImGui::PushID(folder.name.c_str());
        const std::string name = HeaderName(folder.name);
        const bool open = top ? ImGui::CollapsingHeader(name.c_str(), folder.name == "flow" ? ImGuiTreeNodeFlags_DefaultOpen : 0)
                              : ImGui::TreeNodeEx(name.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
        if (open) {
            if (top) ImGui::Indent(6.0f);
            for (const BlockDef* def : folder.blocks) row(*def, nullptr);
            for (const Folder& sub : folder.folders) DrawFolder(sub, false, row);
            if (top) ImGui::Unindent(6.0f);
            else ImGui::TreePop();
        }
        ImGui::PopID();
    }

    std::string ParameterName(const std::string& name) { return name == "..." ? Get("editor.vs.ui.value") : LuaScriptCompiler::DisplayNameFromIdentifier(name); }

    // A block's text with its slots' names in the holes, for lists. `choice`:
    // the entry its dropdown is shown on; otherwise the first, with a "..."
    std::string ListText(const BlockDef& def, const VS::ChoiceDef* choice = nullptr) {
        if (const std::string* text = choice ? nullptr : Localisation::Find("editor.vs.list." + def.key)) return *text;
        std::string text = VS::DisplayText(def);
        for (std::size_t i = 0; i < def.slots.size(); ++i) {
            const std::string hole = "{" + std::to_string(i) + "}";
            const std::string name = def.slots[i].kind != SlotKind::Choice ? "(" + ParameterName(def.slots[i].name) + ")"
                                   : "[" + (choice ? VS::ChoiceText(*choice) : VS::ChoiceText(def.slots[i].choices.front()) + " ...") + "]";
            if (const std::size_t at = text.find(hole); at != std::string::npos) text.replace(at, hole.size(), name);
        }
        return text;
    }

    std::string Lower(std::string text) {
        for (char& c : text) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return text;
    }

    // Every word typed is somewhere in the text.
    bool HasWords(const std::string& text, const std::string& search) {
        const std::string all = Lower(text), wanted = Lower(search);
        for (std::size_t begin = 0; begin < wanted.size();) {
            const std::size_t end = std::min(wanted.find(' ', begin), wanted.size());
            if (all.find(wanted.substr(begin, end - begin)) == std::string::npos) return false;
            begin = end + 1;
        }
        return true;
    }

    // Whether the search finds the block, and if it took an entry of the
    // dropdown to find it, which: "south texture" is the sprite's texture
    // block, on South.
    bool MatchesSearch(const BlockDef& def, const std::string& search, const VS::ChoiceDef*& choice) {
        choice = nullptr;
        std::string text = VS::DisplayText(def) + " " + HeaderName(def.category) + " " + def.key;
        for (const SlotDef& slot : def.slots) text += " " + slot.name;
        if (HasWords(text, search)) return true;

        const std::string owner = def.key.substr(0, def.key.rfind('.', def.key.find('{')) + 1); // for "Debug.Print"
        for (const SlotDef& slot : def.slots)
            for (const VS::ChoiceDef& each : slot.choices)
                if (HasWords(text + " " + VS::ChoiceText(each) + " " + owner + each.key, search)) {
                    choice = &each;
                    return true;
                }
        return false;
    }

    // A block of the palette, with its dropdown on `choice`.
    std::string PaletteKey(const BlockDef& def, const VS::ChoiceDef* choice) { return def.key + (choice ? "\n" + choice->key : ""); }

    BlockId CreateFromPalette(VS::Graph& graph, const std::string& paletteKey, const Vector2 position) {
        const std::size_t line = paletteKey.find('\n');
        const BlockId id = graph.CreateBlock(paletteKey.substr(0, line), position);
        VS::Block* block = graph.FindBlock(id);
        if (!block || line == std::string::npos) return id;

        for (VS::Input& input : block->inputs) if (std::holds_alternative<VS::Choice>(input)) input = VS::Choice{paletteKey.substr(line + 1)};
        for (std::size_t i = 0; i < block->inputs.size(); ++i)
            if (const std::optional<SlotDef> slot = VS::SlotOf(graph, *block, i); slot && slot->kind == SlotKind::Value) block->inputs[i] = slot->defaultInput;
        return id;
    }

    std::string NumberText(const double value) {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%.10g", value);
        return buffer;
    }

    // At most 40 characters, with "..." for the rest.
    std::string Shorten(std::string text) {
        if (text.size() <= 40) return text;
        std::size_t end = 37;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end; // not inside a UTF-8 character
        text.resize(end);
        return text + "...";
    }

    // What a slot shows when no block is plugged in. Empty: nothing is there.
    std::string InputText(const VS::Graph& graph, const SlotDef* slot, const VS::Input& input) {
        if (const double* number = std::get_if<double>(&input)) return NumberText(*number);
        if (const bool* value = std::get_if<bool>(&input)) return Get(*value ? "editor.vs.ui.true" : "editor.vs.ui.false");
        if (const VS::EnumValue* value = std::get_if<VS::EnumValue>(&input)) return value->value;
        if (const VS::LocalRef* local = std::get_if<VS::LocalRef>(&input)) return ParameterName(local->name);
        if (const VS::TextList* list = std::get_if<VS::TextList>(&input)) {
            std::string all;
            for (const std::string& text : list->texts) all += (all.empty() ? "" : ", ") + text;
            return Shorten(std::move(all));
        }

        if (const std::string* text = std::get_if<std::string>(&input)) {
            if (slot && slot->kind == SlotKind::Name) return *text;
            const std::string line = text->substr(0, text->find('\n'));
            const std::string shown = Shorten(line);
            return "\"" + shown + (shown == line && line.size() < text->size() ? "..." : "") + "\"";
        }
        if (const VS::VariableRef* ref = std::get_if<VS::VariableRef>(&input)) {
            const VS::Variable* variable = graph.FindVariable(ref->id);
            return variable ? variable->name : std::string();
        }
        if (const VS::Choice* choice = std::get_if<VS::Choice>(&input); choice && slot) {
            const auto found = std::ranges::find(slot->choices, choice->key, &VS::ChoiceDef::key);
            return found == slot->choices.end() ? std::string() : VS::ChoiceText(*found);
        }
        return {};
    }

    bool IsReference(const VS::Input& input) { return std::holds_alternative<VS::VariableRef>(input) || std::holds_alternative<VS::LocalRef>(input); }

    // To tell two graphs apart. Without the next free ids: undoing a new block
    // doesn't give its id back, and leaves nothing to save.
    std::string GraphText(VS::Graph graph) {
        graph.nextBlockId = graph.nextVariableId = 1;
        return VS::ToJson(graph).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    // A Font Awesome button, or `fallback` where the icon font is missing.
    bool IconButton(const char* id, const char* icon, const char* fallback, const std::string& tooltip, const bool enabled = true, const bool lit = false) {
        ImGui::BeginDisabled(!enabled);
        if (lit) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

        ImGui::PushID(id);
        ImFont* iconFont = MapEditorInternal::editorIconFont;
        if (iconFont) ImGui::PushFont(iconFont, 0.0f);
        const bool pressed = ImGui::Button(iconFont ? icon : fallback, ImVec2(ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight()));
        if (iconFont) ImGui::PopFont();
        ImGui::PopID();

        if (lit) ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip.c_str());
        return pressed;
    }

    // One row of a block list. True when clicked; `dragged` when it is being pulled out.
    bool BlockRow(const BlockDef& def, const VS::ChoiceDef* choice, bool& dragged) {
        ImGui::PushID(def.key.c_str());
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetTextLineHeight();
        const bool clicked = ImGui::Selectable("##row", false, 0, ImVec2(0.0f, height));
        dragged = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f);

        const std::string text = ListText(def, choice);
        const std::string& doc = choice && !choice->doc.empty() ? choice->doc : def.doc;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
            ImGui::TextUnformatted(text.c_str());
            if (!doc.empty()) ImGui::TextDisabled("%s", doc.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(ImVec2(at.x, at.y + 1.0f), ImVec2(at.x + 4.0f, at.y + height - 1.0f), Shade(CategoryColor(def.category), 0.25f), 2.0f);
        drawList->AddText(ImVec2(at.x + 10.0f, at.y), ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
        ImGui::PopID();
        return clicked;
    }

    // Edits a value that isn't a block or a reference. True if it changed.
    bool EditLiteral(VS::Input& input, const std::string& type) {
        ImGui::SetNextItemWidth(220.0f);

        if (double* number = std::get_if<double>(&input)) return ImGui::InputDouble("##number", number, 0.0, 0.0, "%.10g");
        if (std::string* text = std::get_if<std::string>(&input)) return ImGui::InputTextMultiline("##text", text, ImVec2(220.0f, ImGui::GetTextLineHeight() * 3.5f));

        if (const bool* value = std::get_if<bool>(&input)) {
            for (const bool option : {true, false}) {
                if (ImGui::RadioButton(Get(option ? "editor.vs.ui.true" : "editor.vs.ui.false").c_str(), *value == option)) {
                    input = option;
                    return true;
                }
                if (option) ImGui::SameLine();
            }
            return false;
        }

        // An enum, picked or not yet.
        const VS::EnumValue* picked = std::get_if<VS::EnumValue>(&input);
        const std::string enumType = picked ? picked->type : type;
        const std::vector<std::string> names = VS::EnumValueNames(enumType);
        if (names.empty()) return false;

        const std::string current = picked ? picked->value : std::string();
        bool changed = false;
        if (SearchCombo::Begin("##enum", current.empty() ? Get("editor.vs.ui.pick").c_str() : current.c_str())) {
            for (const std::string& name : names)
                if (SearchCombo::Item(name, name == current)) {
                    input = VS::EnumValue{enumType, name};
                    changed = true;
                }
            SearchCombo::End();
        }
        return changed;
    }

    // A dropdown for a variable's or parameter's type. A list or dictionary has
    // more under it, for what is in it: that can be a list again. True if it changed.
    bool EditType(const char* id, std::string& type, const float width, const bool any = false) {
        const std::string list = Get("editor.vs.ui.type_list"), dictionary = Get("editor.vs.ui.type_dictionary");
        const auto parts = LuaScriptCompiler::SplitContainerType(type);
        const std::string before = type;
        const std::string inner = parts ? parts->value : type == "any" ? "number" : type; // stays when the kind around it changes

        ImGui::PushID(id);
        ImGui::SetNextItemWidth(width);
        if (SearchCombo::Begin("##type", !parts ? type.c_str() : parts->key.empty() ? list.c_str() : dictionary.c_str())) {
            if (any && SearchCombo::Item("any", type == "any")) type = "any";
            if (SearchCombo::Item(list, parts && parts->key.empty())) type = inner + "[]";
            if (SearchCombo::Item(dictionary, parts && !parts->key.empty())) type = "Dictionary<string, " + inner + ">";
            for (const std::string& name : LuaScriptCompiler::FieldTypeNames())
                if (name != "enum" && name != "Dictionary" && SearchCombo::Item(name, name == type)) type = name;
            SearchCombo::End();
        }

        if (parts && type == before) {
            std::string key = parts->key, value = parts->value;
            const float indent = ImGui::GetStyle().IndentSpacing * 0.5f;
            const float innerWidth = width > 0.0f ? width - indent : width;
            ImGui::Indent(indent);
            if (!key.empty()) {
                ImGui::TextDisabled("%s", Get("editor.vs.ui.type_key").c_str());
                ImGui::SetNextItemWidth(innerWidth);
                if (SearchCombo::Begin("##key", key.c_str())) {
                    for (const char* name : {"string", "int", "Key"}) if (SearchCombo::Item(name, key == name)) key = name;
                    SearchCombo::End();
                }
            }
            ImGui::TextDisabled("%s", Get(key.empty() ? "editor.vs.ui.type_items" : "editor.vs.ui.type_values").c_str());
            EditType("value", value, innerWidth);
            ImGui::Unindent(indent);
            type = key.empty() ? value + "[]" : "Dictionary<" + key + ", " + value + ">";
        }
        ImGui::PopID();
        return type != before;
    }

    // A variable's type, for the field of its starting value. nullptr: there is no such type.
    const ScriptFieldType* StartType(const std::string& name) {
        static std::map<std::string, std::optional<ScriptFieldType>> types;
        const auto known = types.find(name);
        const std::optional<ScriptFieldType>& type = known != types.end() ? known->second : types.emplace(name, LuaScriptCompiler::ParseFieldType(name)).first->second;
        return type ? &*type : nullptr;
    }

    // Whether a slot is a list of tag names: a string[] called "requiredTags".
    bool IsTagList(const SlotDef& slot) {
        return VS::TypesFit("string[]", slot.type) && slot.type != "any" && slot.name.ends_with('s')
            && ScriptIntellisense::StringKindOfParam({}, slot.name.substr(0, slot.name.size() - 1)) == ScriptIntellisense::StringKind::Tag;
    }

    // The picked tags, each with a button that takes it out, and a dropdown
    // with the project's other tags. True if it changed.
    bool EditTagList(VS::Input& input) {
        const VS::TextList* picked = std::get_if<VS::TextList>(&input);
        std::vector<std::string> tags = picked ? picked->texts : std::vector<std::string>();
        const std::size_t before = tags.size();

        // Also those the project doesn't have (any more), or they couldn't be removed.
        std::size_t removed = tags.size();
        for (std::size_t i = 0; i < tags.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("x")) removed = i;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", Get("editor.tooltip.tag_delete").c_str());
            ImGui::SameLine();
            ImGui::TextUnformatted(tags[i].c_str());
            ImGui::PopID();
        }
        if (removed < tags.size()) tags.erase(tags.begin() + static_cast<std::ptrdiff_t>(removed));

        std::vector<std::string> others;
        for (const auto& [name, id] : TagRegistry::GetAllOfKind(TagRegistry::TagKind::NORMAL))
            if (std::ranges::find(tags, name) == tags.end()) others.push_back(name);

        ImGui::SetNextItemWidth(220.0f);
        ImGui::BeginDisabled(others.empty());
        if (SearchCombo::Begin("##tags", Get(others.empty() ? "tags.none_available" : "tags.add_placeholder").c_str())) {
            for (const std::string& name : others) if (SearchCombo::Item(name)) tags.push_back(name);
            SearchCombo::End();
        }
        ImGui::EndDisabled();

        if (tags.size() == before) return false;
        input = tags.empty() ? VS::Input() : VS::Input(VS::TextList{std::move(tags)});
        return true;
    }

    // The types a slot takes, one by one: "Entity|Vector3" -> Entity, Vector3.
    std::vector<std::string> SplitTypes(const std::string& types) {
        std::vector<std::string> list;
        for (std::size_t begin = 0; begin <= types.size();) {
            const std::size_t end = std::min(types.find('|', begin), types.size());
            std::string type = types.substr(begin, end - begin);
            while (type.ends_with('?')) type.pop_back();
            if (!type.empty()) list.push_back(std::move(type));
            begin = end + 1;
        }
        return list;
    }

    // The type a slot takes: that of the variable beside it, if it goes by one.
    std::string WantedType(const VS::Graph& graph, const VS::Block& block, const SlotDef& slot) {
        if (slot.sameTypeAs >= 0 && static_cast<std::size_t>(slot.sameTypeAs) < block.inputs.size())
            if (std::string type = VS::InputType(graph, block.inputs[slot.sameTypeAs]); !type.empty()) return type;
        return slot.type;
    }

    // Event and loop values in reach, then variables, that fit the slot.
    std::vector<std::pair<std::string, VS::Input>> FittingValues(const VS::Graph& graph, const VS::Block& block, const std::size_t index, const SlotDef& slot) {
        std::vector<std::pair<std::string, VS::Input>> values;
        if (slot.kind == SlotKind::Value)
            for (const VS::LocalRef& local : graph.ReachableValues(block.id)) values.emplace_back(ParameterName(local.name), local);
        for (const VS::Variable& variable : graph.variables) values.emplace_back(variable.name, VS::VariableRef{variable.id});
        std::erase_if(values, [&](const auto& value) { return !VS::InputFits(graph, block, index, value.second); });
        return values;
    }

    // A block for a slot. "Rigidbody of" comes with "this entity" in it.
    BlockId CreatePicked(VS::Graph& graph, const VS::BlockPick& pick) {
        const BlockId id = CreateFromPalette(graph, PaletteKey(*pick.def, pick.choice), {});
        const VS::Block* block = graph.FindBlock(id);
        for (std::size_t i = 0; block && i < block->inputs.size(); ++i) {
            const std::optional<SlotDef> slot = VS::SlotOf(graph, *block, i);
            if (!slot || slot->type != "Entity" || slot->optional || !std::holds_alternative<std::monostate>(block->inputs[i])) continue;
            const std::vector<VS::BlockPick> usual = VS::UsualBlocks(slot->type);
            if (usual.size() == 1) graph.Attach(graph.CreateBlock(usual.front().def->key), {id, VS::Place::Kind::Input, i});
        }
        return id;
    }

    // The blocks whose value fits, those that might only fit last.
    std::vector<VS::BlockPick> FindBlocksFor(const std::string& wanted, const std::string& search) {
        std::vector<VS::BlockPick> picks;
        for (const BlockDef* each : VS::BlocksByPriority()) {
            const BlockDef& def = *each;
            const VS::ChoiceDef* choice = nullptr;
            if (def.kind != BlockKind::Expression || !MatchesSearch(def, search, choice)) continue;
            if (const VS::BlockPick found{&def, choice}; choice && VS::TypesFit(found.Gives(), wanted)) picks.push_back(found);
            else if (const std::optional<VS::BlockPick> pick = choice ? std::nullopt : VS::PickThatGives(def, wanted)) picks.push_back(*pick);
        }
        std::ranges::stable_partition(picks, [](const VS::BlockPick& pick) { return pick.Gives() != "any"; });
        return picks;
    }
}

// ============================================================================
// Files
// ============================================================================

void VisualScriptEditor::Open(const fs::path& absolutePath, const bool dockBesideLast) {
    const fs::path path = absolutePath.lexically_normal();
    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;
        document->focusRequested = true;
        return;
    }

    // The engine's blocks come from the scripting API.
    LevelSystem::EnsureScriptingInitialized();

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;
    document->dockBesideLast = dockBesideLast;
    document->focusRequested = dockBesideLast;
    document->loadFailed = !VS::LoadFile(path, document->graph);
    document->committed = document->graph;
    document->committedText = document->savedText = GraphText(document->graph);

    // The top left block goes to the top left of the canvas.
    ImVec2 corner(FLT_MAX, FLT_MAX);
    for (const VS::Block& block : document->graph.blocks | std::views::values)
        if (!document->graph.PlaceOf(block.id)) corner = ImVec2(std::min(corner.x, block.position.x), std::min(corner.y, block.position.y));
    if (corner.x != FLT_MAX) document->pan = ImVec2(40.0f - corner.x, 40.0f - corner.y);

    Recompile(*document);
    documents.push_back(std::move(document));
    openFilesChanged = true;
}

void VisualScriptEditor::Draw() {
    // By index: nothing drawn here opens another file, but stay safe if it ever does.
    for (std::size_t i = 0; i < documents.size(); ++i) DrawDocumentWindow(*documents[i]);

    std::erase_if(documents, [this](const std::unique_ptr<Document>& document) {
        if (document->open) return false;
        if (lastFocused == document.get()) lastFocused = nullptr;
        openFilesChanged = true;
        return true;
    });
}

void VisualScriptEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();
    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != oldPath) continue;
        document->path = newAbsolutePath.lexically_normal();
        openFilesChanged = true;
    }
}

std::vector<fs::path> VisualScriptEditor::OpenFiles() const {
    std::vector<fs::path> files;
    for (const std::unique_ptr<Document>& document : documents) files.push_back(document->path);
    return files;
}

bool VisualScriptEditor::TakeOpenFilesChanged() { return std::exchange(openFilesChanged, false); }

bool VisualScriptEditor::Save(Document& document) {
    CommitChange(document);
    if (!VS::SaveFile(document.path, document.graph)) {
        document.saveError = Get("editor.vs.ui.save_failed");
        return false;
    }
    document.saveError.clear();
    document.savedText = document.committedText;
    return true;
}

// ============================================================================
// Changes
// ============================================================================

void VisualScriptEditor::Recompile(Document& document) {
    document.compiled = VS::Compile(document.graph);
    document.typeProblems.clear();
    document.typeCheckStale = true;
    document.typeCheckDue = ImGui::GetTime() + TYPE_CHECK_DELAY;
}

void VisualScriptEditor::CommitChange(Document& document) {
    if (!document.touched) return;
    document.touched = false;
    document.graph.MatchCalls();

    std::string text = GraphText(document.graph);
    if (text == document.committedText) return;

    document.undo.push_back(std::move(document.committed));
    if (document.undo.size() > MAX_UNDO) document.undo.erase(document.undo.begin());
    document.redo.clear();
    document.committed = document.graph;
    document.committedText = std::move(text);
}

void VisualScriptEditor::Restore(Document& document, std::vector<VS::Graph>& from, std::vector<VS::Graph>& to) {
    if (from.empty()) return;
    to.push_back(document.graph);
    document.graph = std::move(from.back());
    from.pop_back();

    // Ids stay used up, or a copy made before the undo could name a new block.
    document.graph.nextBlockId = std::max(document.graph.nextBlockId, to.back().nextBlockId);
    document.graph.nextVariableId = std::max(document.graph.nextVariableId, to.back().nextVariableId);

    document.committed = document.graph;
    document.committedText = GraphText(document.graph);
    Recompile(document);
}

void VisualScriptEditor::UpdateTypeCheck(Document& document) {
    if (document.typeCheck.valid() && document.typeCheck.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::vector<ScriptTypeCheck::Problem> problems = document.typeCheck.get();
        if (!document.typeCheckStale) document.typeProblems = std::move(problems);
    }

    if (document.typeCheckDue < 0.0 || ImGui::GetTime() < document.typeCheckDue || document.typeCheck.valid()) return;
    document.typeCheckDue = -1.0;
    document.typeCheckStale = false;
    if (!document.compiled.Succeeded()) return;

    LuaScriptCompiler::Result script = LuaScriptCompiler::Compile(document.compiled.source, LuaScriptCompiler::Target::Editor);
    if (!script.Succeeded()) {
        for (const LuaScriptCompiler::Diagnostic& error : script.errors) document.typeProblems.push_back({error.line, error.message});
        return;
    }
    document.typeCheck = std::async(std::launch::async, [script = std::move(script)] { return ScriptTypeCheck::Check(script); });
}

// ============================================================================
// Window
// ============================================================================

void VisualScriptEditor::DrawDocumentWindow(Document& document) {
    ImGui::SetNextWindowSize(ImVec2(1050.0f, 680.0f), ImGuiCond_FirstUseEver);

    // Docked files share their tab bar with the ones opened after them.
    if (document.dockBesideLast) {
        document.dockBesideLast = false;
        if (lastFocused && lastFocused != &document && lastFocused->open && lastFocused->dockId != 0)
            ImGui::SetNextWindowDockID(lastFocused->dockId, ImGuiCond_Always);
    }
    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    const bool dirty = !document.loadFailed && (document.touched || document.committedText != document.savedText);
    const std::string title = document.path.filename().string() + (dirty ? " *" : "") + "###VisualScript" + std::to_string(document.id);

    bool windowOpen = true;
    const bool visible = ImGui::Begin(title.c_str(), &windowOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    document.dockId = ImGui::GetWindowDockID();

    if (visible && document.loadFailed) {
        ImGui::TextWrapped("%s", Get("editor.vs.ui.load_failed").c_str());
        if (ImGui::Button(Get("common.close").c_str())) document.open = false;
    }
    else if (visible) {
        UpdateTypeCheck(document);
        DrawToolbar(document);

        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const std::size_t problemCount = document.compiled.problems.size() + document.typeProblems.size();
        const float problemsHeight = problemCount == 0 ? 0.0f
            : std::min(static_cast<float>(problemCount), 5.0f) * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y * 2.0f;
        const float height = std::max(80.0f, ImGui::GetContentRegionAvail().y - (problemsHeight > 0.0f ? problemsHeight + spacing : 0.0f));

        if (ImGui::BeginChild("##palette", ImVec2(document.paletteWidth, height), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX)) DrawPalette(document);
        document.paletteWidth = ImGui::GetWindowWidth();
        document.paletteMin = ImGui::GetWindowPos();
        document.paletteMax = Add(document.paletteMin, ImGui::GetWindowSize());
        ImGui::EndChild();

        ImGui::SameLine();
        const float room = ImGui::GetContentRegionAvail().x;
        if (document.showCode) {
            constexpr float MIN_WIDTH = 120.0f; // of the canvas and of the code
            const float gap = ImGui::GetStyle().ItemSpacing.x, both = std::max(room - gap, MIN_WIDTH * 2.0f);
            float code = std::clamp(document.codeWidth > 0.0f ? document.codeWidth : std::floor(room * 0.38f), MIN_WIDTH, both - MIN_WIDTH);
            float canvas = both - code;

            // A child window can't be resized by its left side, so the space between the two is dragged.
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float middle = std::floor(at.x + canvas + gap * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32_BLACK_TRANS); // only seen under the mouse, like the block list's
            if (ImGui::SplitterBehavior(ImRect(middle - 1.0f, at.y, middle + 1.0f, at.y + height), ImGui::GetID("##resize_code"), ImGuiAxis_X,
                                        &canvas, &code, MIN_WIDTH, MIN_WIDTH, gap * 0.5f)) document.codeWidth = code;
            ImGui::PopStyleColor();

            DrawCanvas(document, ImVec2(canvas, height));
            ImGui::SameLine();
            DrawCode(document, ImVec2(code, height));
        }
        else DrawCanvas(document, ImVec2(std::max(60.0f, room), height));
        if (problemsHeight > 0.0f) DrawProblems(document, problemsHeight);

        DrawSlotPopup(document);
        DrawParameterPopup(document);
        DrawBlockMenu(document);
        DrawAddMenu(document);
        HandleKeys(document);

        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            lastFocused = &document;
            // The map's shortcuts stop while text is typed; Delete or Ctrl+Z
            // here must not reach the level either.
            ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
        }

        // An undo step ends when nothing is being held, typed or picked.
        if (document.touched) {
            Recompile(document);
            const bool popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
            if (document.action == Action::None && !ImGui::IsAnyItemActive() && !popup) {
                CommitChange(document);
                Recompile(document); // it may have changed calls
            }
        }
    }
    ImGui::End();

    if (!windowOpen) {
        if (dirty) document.closePromptRequested = true;
        else document.open = false;
    }
    DrawClosePrompt(document);
}

void VisualScriptEditor::DrawToolbar(Document& document) {
    const bool dirty = document.committedText != document.savedText || document.touched;
    if (IconButton("save", ICON_FA_FLOPPY_DISK, "S", Get("common.save") + " (Ctrl+S)", true, dirty)) Save(document);
    ImGui::SameLine();
    if (IconButton("undo", ICON_FA_ROTATE_LEFT, "<", Get("editor.vs.ui.undo") + " (Ctrl+Z)", !document.undo.empty())) Restore(document, document.undo, document.redo);
    ImGui::SameLine();
    if (IconButton("redo", ICON_FA_ROTATE_RIGHT, ">", Get("editor.vs.ui.redo") + " (Ctrl+Y)", !document.redo.empty())) Restore(document, document.redo, document.undo);
    ImGui::SameLine();
    if (IconButton("code", ICON_FA_CODE, "{}", Get("editor.vs.ui.show_code"), true, document.showCode)) document.showCode = !document.showCode;
    ImGui::SameLine();
    if (IconButton("copy", ICON_FA_COPY, "C", Get("editor.vs.ui.copy_code"), document.compiled.Succeeded())) ImGui::SetClipboardText(document.compiled.source.c_str());
    ImGui::SameLine();
    if (IconButton("frame", ICON_FA_EXPAND, "[]", MapEditorInternal::FormatKeyBinds(Get("editor.vs.ui.show_all")))) document.view = Document::View::All;
    ImGui::SameLine();
    if (IconButton("arrange", ICON_FA_BROOM, "=", Get("editor.vs.ui.arrange"))) document.arrange = true;
    ImGui::SameLine();
    const std::string percent = std::to_string(static_cast<int>(std::lround(document.zoom * 100.0f))) + "%";
    if (ImGui::Button((percent + "###zoom").c_str(), ImVec2(ImGui::CalcTextSize("000%").x + ImGui::GetStyle().FramePadding.x * 2.0f, 0.0f))) document.view = Document::View::FullSize;
    ImGuiDrawFunctions::Tooltip(Get("editor.vs.ui.reset_zoom").c_str());
    ImGui::SameLine();
    (void)IconButton("help", ICON_FA_CIRCLE_QUESTION, "?", MapEditorInternal::FormatKeyBinds(Get("editor.vs.ui.help")));

    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", AssetBrowser::ToAssetReference(document.path, AssetKind::Script).c_str());

    std::error_code ec;
    if (!document.saveError.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ERROR_COLOR), "%s", document.saveError.c_str());
    else if (fs::exists(fs::path(document.path).replace_extension(".lua"), ec))
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ERROR_COLOR), "%s", Get("editor.vs.ui.lua_wins").c_str());
}

// ============================================================================
// Palette
// ============================================================================

void VisualScriptEditor::DrawPalette(Document& document) {
    if (!ImGui::BeginTabBar("##tabs")) return;

    if (ImGui::BeginTabItem(Get("editor.vs.ui.blocks").c_str(), nullptr, document.focusSearch ? ImGuiTabItemFlags_SetSelected : 0)) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (std::exchange(document.focusSearch, false)) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##search", Get("editor.vs.ui.search").c_str(), &document.paletteSearch);

        if (ImGui::BeginChild("##blocks")) {
            std::string picked;
            bool pulled = false;
            const auto row = [&](const BlockDef& def, const VS::ChoiceDef* choice) {
                bool dragged = false;
                if (BlockRow(def, choice, dragged)) picked = PaletteKey(def, choice);
                if (dragged && document.action == Action::None) {
                    picked = PaletteKey(def, choice);
                    pulled = true;
                }
            };

            if (!document.paletteSearch.empty()) {
                const VS::ChoiceDef* choice = nullptr;
                for (const BlockDef* def : VS::BlocksByPriority())
                    if (MatchesSearch(*def, document.paletteSearch, choice)) row(*def, choice);
            }
            else for (const Folder& folder : PaletteFolders()) DrawFolder(folder, true, row);

            TakeBlock(document, picked, pulled);
        }
        ImGui::EndChild();
        ImGui::EndTabItem();
    }

    if (ImGui::BeginTabItem(Get("editor.vs.ui.variables").c_str())) {
        if (ImGui::BeginChild("##variables")) DrawVariables(document);
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void VisualScriptEditor::DrawVariables(Document& document) {
    for (const char* key : THIS_BLOCKS) {
        const BlockDef* def = VS::FindBlockDef(key);
        if (!def) continue;
        bool dragged = false;
        const bool clicked = BlockRow(*def, nullptr, dragged);
        const bool pulled = dragged && document.action == Action::None;
        if (clicked || pulled) TakeBlock(document, def->key, pulled);
    }
    ImGui::Separator();

    if (ImGui::Button(Get("editor.vs.ui.add_variable").c_str(), ImVec2(-FLT_MIN, 0.0f))) {
        std::string name = "value";
        for (int i = 2; std::ranges::find(document.graph.variables, name, &VS::Variable::name) != document.graph.variables.end(); ++i) name = "value" + std::to_string(i);
        document.graph.CreateVariable(name, "number", 0.0, true);
        document.touched = true;
    }
    if (document.graph.variables.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", Get("editor.vs.ui.variables_hint").c_str());
        ImGui::PopTextWrapPos();
    }

    VS::VariableId removed = VS::INVALID_ID;
    for (VS::Variable& variable : document.graph.variables) {
        ImGui::PushID(static_cast<int>(variable.id));
        ImGui::Separator();

        // The handle that is dragged into a slot.
        const float frame = ImGui::GetFrameHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##drag", ImVec2(frame, frame));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f) && document.action == Action::None) {
            document.action = Action::Value;
            document.draggedValue = VS::VariableRef{variable.id};
            document.draggedText = variable.name;
        }
        ImGuiDrawFunctions::Tooltip(Get("editor.vs.ui.drag_variable").c_str());
        ImGui::GetWindowDrawList()->AddCircleFilled(Add(at, ImVec2(frame * 0.5f, frame * 0.5f)), frame * 0.3f, Shade(CategoryColor("variable"), 0.2f));

        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - frame * 1.4f - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::InputText("##name", &variable.name)) document.touched = true;
        ImGui::SameLine();
        if (IconButton("delete", ICON_FA_TRASH, "X", Get("common.delete"))) removed = variable.id;

        if (EditType("type", variable.type, -FLT_MIN)) {
            const std::string valueType = VS::InputType(document.graph, VS::VariableRef{variable.id});
            if (valueType == "number") variable.defaultValue = 0.0;
            else if (valueType == "boolean") variable.defaultValue = false;
            else if (valueType == "string") variable.defaultValue = std::string();
            else variable.defaultValue = {};
            variable.startsAs.reset();
            document.touched = true;
        }

        if (double* number = std::get_if<double>(&variable.defaultValue)) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputDouble("##default", number, 0.0, 0.0, "%.10g")) document.touched = true;
        }
        else if (bool* value = std::get_if<bool>(&variable.defaultValue)) {
            if (ImGui::Checkbox(Get("editor.vs.ui.starts_true").c_str(), value)) document.touched = true;
        }
        else if (std::string* text = std::get_if<std::string>(&variable.defaultValue)) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##default", text)) document.touched = true;
        }
        else if (const ScriptFieldType* type = StartType(variable.type); type && HoldsScriptReferences(*type)) {
            // Objects and assets: a script has no level to pick them from.
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", Get(variable.isPublic ? "editor.vs.ui.fill_in_inspector" : "editor.vs.ui.starts_empty").c_str());
            ImGui::PopTextWrapPos();
        }
        else if (type) {
            ScriptValue value = variable.startsAs && ScriptValueFits(*variable.startsAs, *type) ? *variable.startsAs : EmptyScriptValue(*type);
            const bool holdsMore = !type->arguments.empty();
            if (holdsMore) ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
            if (ImGuiDrawFunctions::DrawScriptValue(*type, holdsMore ? Get("editor.vs.ui.starts_as") + "###start" : "##start", value)) {
                variable.startsAs = std::move(value);
                document.touched = true;
            }
        }

        if (ImGui::Checkbox(Get("editor.vs.ui.public").c_str(), &variable.isPublic)) document.touched = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.vs.ui.public_tooltip").c_str());
        if (variable.isPublic) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputTextWithHint("##tooltip", Get("editor.vs.ui.tooltip").c_str(), &variable.tooltip)) document.touched = true;
            ImGuiDrawFunctions::Tooltip(Get("editor.vs.ui.tooltip_tooltip").c_str());
        }
        ImGui::PopID();
    }

    if (removed != VS::INVALID_ID) {
        document.graph.DeleteVariable(removed);
        document.touched = true;
    }
}

// ============================================================================
// Block layout and drawing
// ============================================================================

const VisualScriptEditor::BlockBox& VisualScriptEditor::Measure(Document& document, const BlockId id) {
    if (const auto known = document.boxes.find(id); known != document.boxes.end()) return known->second;

    const VS::Block& block = *document.graph.FindBlock(id);
    const BlockDef* def = VS::FindBlockDef(block.def);
    const float zoom = document.zoom;
    const float fontSize = FONT_SIZE * zoom;
    const auto textSize = [fontSize](const std::string& text) { return ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text.c_str()); };

    BlockBox box;
    const auto addText = [&](const std::string& text) {
        const std::size_t begin = text.find_first_not_of(' '), end = text.find_last_not_of(' ');
        if (begin == std::string::npos) return;
        Item item;
        item.text = text.substr(begin, end - begin + 1);
        item.size = textSize(item.text);
        box.items.push_back(std::move(item));
    };
    const auto addSlot = [&](const std::size_t index) {
        const std::optional<SlotDef> slot = VS::SlotOf(document.graph, block, index);
        const VS::Input input = index < block.inputs.size() ? block.inputs[index] : VS::Input();
        Item item;
        item.kind = Item::Kind::Slot;
        item.index = index;

        const VS::BlockRef* plugged = std::get_if<VS::BlockRef>(&input);
        if (plugged && document.graph.FindBlock(plugged->id)) {
            item.child = plugged->id;
            item.size = Measure(document, plugged->id).size;
        }
        else {
            item.text = InputText(document.graph, slot ? &*slot : nullptr, input);
            const std::string* typed = std::get_if<std::string>(&input);
            item.isHint = typed && typed->empty() && slot && slot->kind == SlotKind::Value;
            if (item.isHint) item.text = ParameterName(slot->name);
            const ImVec2 size = textSize(item.text.empty() ? (slot ? ParameterName(slot->name) : "?") : item.text);
            item.size = ImVec2(std::max(size.x + 14.0f * zoom, 26.0f * zoom), size.y + 4.0f * zoom);
        }
        box.items.push_back(std::move(item));
    };

    if (!def) addText("? " + block.def);
    else {
        const std::string text = VS::DisplayText(*def);
        std::vector<bool> placed(std::max(VS::SlotCount(document.graph, block), block.inputs.size()), false);
        std::size_t begin = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '{') continue;
            const std::size_t end = text.find('}', i);
            if (end == std::string::npos || end == i + 1 || !std::ranges::all_of(text.substr(i + 1, end - i - 1), [](const char c) { return c >= '0' && c <= '9'; })) continue;
            const std::size_t index = std::strtoul(text.c_str() + i + 1, nullptr, 10);
            if (index >= placed.size() || placed[index]) continue;
            addText(text.substr(begin, i - begin));
            addSlot(index);
            placed[index] = true;
            i = end;
            begin = end + 1;
        }
        addText(text.substr(begin));
        // A function's arguments, more values, or slots a translation left out.
        for (std::size_t i = 0; i < placed.size(); ++i) {
            if (placed[i]) continue;
            if (def->inPairs && i % 2 == 1) addText("=");
            addSlot(i);
            if (def->inPairs && i % 2 == 0) box.items.back().newRow = true;
        }

        const std::vector<VS::ValueDef> values = VS::ValuesOf(block);
        for (std::size_t i = 0; i < values.size(); ++i) {
            Item value;
            value.kind = Item::Kind::Value;
            value.index = i;
            value.text = ParameterName(values[i].name);
            value.size = Add(textSize(value.text), ImVec2(16.0f * zoom, 4.0f * zoom));
            box.items.push_back(std::move(value));
        }
        if (block.def == "function.define" || def->inPairs || (!def->slots.empty() && def->slots.back().variadic)) {
            Item add;
            add.newRow = def->inPairs;
            add.kind = Item::Kind::AddInput;
            add.text = "+";
            add.size = ImVec2(textSize("+").x + 10.0f * zoom, fontSize + 4.0f * zoom);
            box.items.push_back(std::move(add));
        }
    }

    // Rows, each as high as its highest item.
    const bool expression = def && def->kind == BlockKind::Expression;
    const float padY = (expression ? PAD_Y * 0.6f : PAD_Y) * zoom;
    float x = PAD_X * zoom, y = padY, rowHeight = fontSize + 4.0f * zoom, width = 40.0f * zoom;
    std::size_t rowBegin = 0;
    const auto endRow = [&](const std::size_t rowEnd) {
        for (std::size_t i = rowBegin; i < rowEnd; ++i) box.items[i].pos.y = y + (rowHeight - box.items[i].size.y) * 0.5f;
        y += rowHeight;
        rowBegin = rowEnd;
    };
    for (std::size_t i = 0; i < box.items.size(); ++i) {
        Item& item = box.items[i];
        if (i > rowBegin && (item.newRow || x + item.size.x > WRAP_WIDTH * zoom)) {
            endRow(i);
            y += 3.0f * zoom;
            x = PAD_X * 2.0f * zoom;
            rowHeight = fontSize + 4.0f * zoom;
        }
        item.pos.x = x;
        rowHeight = std::max(rowHeight, item.size.y);
        x += item.size.x + ITEM_GAP * zoom;
        width = std::max(width, x - ITEM_GAP * zoom + PAD_X * zoom);
    }
    endRow(box.items.size());
    box.headHeight = y + padY;

    float bottom = box.headHeight;
    if (def && !def->bodies.empty()) {
        for (std::size_t i = 0; i < def->bodies.size(); ++i) {
            BodyBox body;
            if (i > 0) {
                body.label = Get("editor.vs.body." + block.def + "." + std::to_string(i));
                body.labelY = bottom;
                bottom += BODY_BAR * zoom;
            }
            body.y = bottom;
            float bodyWidth = 0.0f;
            body.height = std::max(EMPTY_BODY * zoom, ChainHeight(document, i < block.bodies.size() ? block.bodies[i] : VS::INVALID_ID, bodyWidth));
            bottom += body.height;
            box.bodies.push_back(std::move(body));
        }
        bottom += FOOT * zoom;
        width = std::max(width, 120.0f * zoom);
    }
    box.size = ImVec2(width, bottom);
    return document.boxes[id] = std::move(box);
}

float VisualScriptEditor::ChainHeight(Document& document, const BlockId first, float& width) {
    float height = 0.0f;
    for (const VS::Block* block = document.graph.FindBlock(first); block; block = document.graph.FindBlock(block->nextId)) {
        const BlockBox& box = Measure(document, block->id);
        height += box.size.y;
        width = std::max(width, box.size.x);
    }
    return height;
}

void VisualScriptEditor::DrawChain(Document& document, ImDrawList* drawList, const BlockId first, ImVec2 pos, const bool live) {
    const int outside = document.disabledDepth;
    for (const VS::Block* block = document.graph.FindBlock(first); block; block = document.graph.FindBlock(block->nextId)) {
        const BlockDef* def = VS::FindBlockDef(block->def);
        DrawBlock(document, drawList, block->id, pos, false, live);
        pos.y += document.boxes.at(block->id).size.y;
        if (block->disabled && def && def->kind == BlockKind::Hat) ++document.disabledDepth; // and all that's under it
    }
    document.disabledDepth = outside;
}

// `live`: takes part in clicking and dropping (the dragged blocks don't).
void VisualScriptEditor::DrawBlock(Document& document, ImDrawList* drawList, const BlockId id, const ImVec2 pos, const bool inSlot, const bool live) {
    const VS::Block& block = *document.graph.FindBlock(id);
    const BlockDef* def = VS::FindBlockDef(block.def);
    const BlockBox& box = document.boxes.at(id);
    const float zoom = document.zoom;
    const ImVec2 end = Add(pos, box.size);

    const bool expression = def && def->kind == BlockKind::Expression;
    const bool hat = def && def->kind == BlockKind::Hat;
    if (block.disabled) ++document.disabledDepth;
    const ImU32 color = document.disabledDepth > 0 ? IM_COL32(78, 80, 84, 255) : def ? CategoryColor(def->category) : IM_COL32(110, 50, 50, 255);
    const ImU32 fill = inSlot ? Shade(color, 0.12f) : color;
    const float rounding = (expression ? 10.0f : ROUNDING) * zoom;

    if (live) {
        document.hits.push_back({Hit::Kind::Block, id, 0, pos, ImVec2(end.x, pos.y + box.headHeight)});
        if (!inSlot && (!expression || def->isCall)) document.gaps.push_back({{id, VS::Place::Kind::Under, 0}, ImVec2(pos.x, end.y), box.size.x});
    }

    // The head, then a bar down the left of each body, else bars and the foot.
    const ImU32 border = Shade(color, -0.35f);
    drawList->AddRectFilled(pos, ImVec2(end.x, pos.y + box.headHeight), fill, rounding, box.bodies.empty() ? 0 : ImDrawFlags_RoundCornersTop | ImDrawFlags_RoundCornersBottomRight);
    if (hat) drawList->AddRectFilled(pos, ImVec2(end.x, pos.y + 3.0f * zoom), Shade(color, 0.4f), rounding, ImDrawFlags_RoundCornersTop);
    drawList->AddRect(pos, ImVec2(end.x, pos.y + box.headHeight), border, rounding);

    for (std::size_t i = 0; i < box.bodies.size(); ++i) {
        const BodyBox& body = box.bodies[i];
        if (!body.label.empty()) {
            const ImVec2 min(pos.x, pos.y + body.labelY), max(end.x, pos.y + body.y);
            drawList->AddRectFilled(min, max, fill);
            drawList->AddText(ImGui::GetFont(), FONT_SIZE * zoom, ImVec2(min.x + PAD_X * zoom, min.y + (max.y - min.y - FONT_SIZE * zoom) * 0.5f), IM_COL32_WHITE, body.label.c_str());
            if (live) document.hits.push_back({Hit::Kind::Block, id, 0, min, max});
        }

        const ImVec2 min(pos.x, pos.y + body.y), max(pos.x + BODY_INDENT * zoom, pos.y + body.y + body.height);
        drawList->AddRectFilled(min, max, fill);
        if (live) {
            document.hits.push_back({Hit::Kind::Block, id, 0, min, max});
            document.gaps.push_back({{id, VS::Place::Kind::Body, i}, ImVec2(max.x, min.y), box.size.x - BODY_INDENT * zoom});
        }
        DrawChain(document, drawList, i < block.bodies.size() ? block.bodies[i] : VS::INVALID_ID, ImVec2(max.x, min.y), live);
    }
    if (!box.bodies.empty()) {
        const ImVec2 min(pos.x, end.y - FOOT * zoom);
        drawList->AddRectFilled(min, end, fill, rounding, ImDrawFlags_RoundCornersBottom);
        if (live) document.hits.push_back({Hit::Kind::Block, id, 0, min, end});
    }

    for (const Item& item : box.items) {
        const ImVec2 min = Add(pos, item.pos), max = Add(min, item.size);
        const auto text = [&](const std::string& content, const ImU32 textColor) {
            const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(FONT_SIZE * zoom, FLT_MAX, 0.0f, content.c_str());
            drawList->AddText(ImGui::GetFont(), FONT_SIZE * zoom, ImVec2(min.x + (item.size.x - size.x) * 0.5f, min.y + (item.size.y - size.y) * 0.5f), textColor, content.c_str());
        };

        switch (item.kind) {
            case Item::Kind::Text:
                text(item.text, IM_COL32_WHITE);
                break;

            case Item::Kind::Slot: {
                if (live) document.hits.push_back({Hit::Kind::Slot, id, item.index, min, max});
                if (item.child != VS::INVALID_ID) {
                    DrawBlock(document, drawList, item.child, min, true, live);
                    break;
                }

                const std::optional<SlotDef> slot = VS::SlotOf(document.graph, block, item.index);
                const VS::Input input = item.index < block.inputs.size() ? block.inputs[item.index] : VS::Input();
                const bool reference = IsReference(input);
                const ImU32 background = reference ? Shade(CategoryColor(std::holds_alternative<VS::VariableRef>(input) ? "variable" : "event"), 0.15f)
                                       : slot && slot->kind == SlotKind::Choice ? Shade(fill, -0.25f)
                                       : item.text.empty() ? Shade(fill, -0.45f) : IM_COL32(236, 236, 240, 255);
                drawList->AddRectFilled(min, max, background, item.size.y * 0.5f);
                if (item.text.empty()) text(slot ? ParameterName(slot->name) : "?", IM_COL32(255, 255, 255, 130));
                else text(item.text, reference || (slot && slot->kind == SlotKind::Choice) ? IM_COL32_WHITE : item.isHint ? IM_COL32(125, 125, 135, 255) : IM_COL32(25, 25, 30, 255));
                break;
            }

            case Item::Kind::Value:
                if (live) document.hits.push_back({Hit::Kind::Value, id, item.index, min, max});
                drawList->AddRectFilled(min, max, Shade(fill, 0.25f), item.size.y * 0.5f);
                text(item.text, IM_COL32_WHITE);
                break;

            case Item::Kind::AddInput:
                if (live) document.hits.push_back({Hit::Kind::AddInput, id, 0, min, max});
                drawList->AddRectFilled(min, max, Shade(fill, -0.25f), 4.0f * zoom);
                text(item.text, IM_COL32_WHITE);
                break;
        }
    }

    // What's wrong with it, and the selection.
    const auto outline = [&](const ImU32 outlineColor) {
        drawList->AddRect(Subtract(pos, ImVec2(1.5f, 1.5f)), Add(end, ImVec2(1.5f, 1.5f)), outlineColor, rounding, 0, std::max(1.5f, 2.0f * zoom));
    };
    const bool typeProblem = std::ranges::any_of(document.typeProblems, [&](const ScriptTypeCheck::Problem& problem) {
        const std::size_t line = static_cast<std::size_t>(std::max(problem.line, 1)) - 1;
        return line < document.compiled.lineBlocks.size() && document.compiled.lineBlocks[line] == id;
    });
    if (typeProblem || std::ranges::find(document.compiled.problems, id, &VS::Problem::block) != document.compiled.problems.end()) outline(ERROR_COLOR);
    if (document.IsSelected(id)) outline(ImGui::ColorConvertFloat4ToU32(EditorStyle::AccentShade(0.4f)));
    if (block.disabled) --document.disabledDepth;
}

// ============================================================================
// Canvas
// ============================================================================

const VisualScriptEditor::Hit* VisualScriptEditor::HitAt(const Document& document, const ImVec2 mouse, const bool slotsOnly) {
    for (const Hit& hit : document.hits | std::views::reverse)
        if ((!slotsOnly || hit.kind == Hit::Kind::Slot) && Contains(hit.min, hit.max, mouse)) return &hit;
    return nullptr;
}

// Where the dragged blocks would go if they were dropped now.
std::optional<VS::Place> VisualScriptEditor::DropPlace(const Document& document, ImVec2* linePos, float* lineWidth, const Hit** slot) {
    const VS::Block* block = document.graph.FindBlock(document.dragged);
    const BlockDef* def = block ? VS::FindBlockDef(block->def) : nullptr;
    const ImVec2 mouse = ImGui::GetMousePos();
    if (!def || def->kind == BlockKind::Hat || !Contains(document.canvasMin, document.canvasMax, mouse)) return std::nullopt;

    // Into the innermost slot under the mouse that takes it.
    if (def->kind == BlockKind::Expression && block->nextId == VS::INVALID_ID) {
        for (const Hit& hit : document.hits | std::views::reverse) {
            if (hit.kind != Hit::Kind::Slot || !Contains(hit.min, hit.max, mouse)) continue;
            if (!VS::InputFits(document.graph, *document.graph.FindBlock(hit.block), hit.index, VS::BlockRef{block->id})) continue;
            if (slot) *slot = &hit;
            return VS::Place{hit.block, VS::Place::Kind::Input, hit.index};
        }
    }

    // Or into the nearest gap.
    if (def->kind != BlockKind::Statement && !def->isCall) return std::nullopt;
    const ImVec2 corner = Subtract(mouse, document.grab);
    const Gap* best = nullptr;
    float bestDistance = SNAP_DISTANCE * std::max(document.zoom, 0.6f);
    for (const Gap& gap : document.gaps) {
        const float distance = std::hypot((gap.pos.x - corner.x) * 0.6f, gap.pos.y - corner.y);
        if (distance >= bestDistance) continue;
        bestDistance = distance;
        best = &gap;
    }
    if (!best) return std::nullopt;
    if (linePos) *linePos = best->pos;
    if (lineWidth) *lineWidth = best->width;
    return best->place;
}

void VisualScriptEditor::DrawCanvas(Document& document, const ImVec2 size) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("##canvas", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();

    document.canvasMin = ImGui::GetWindowPos();
    document.canvasMax = Add(document.canvasMin, ImGui::GetWindowSize());
    ImGui::InvisibleButton("##surface", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(1.0f, ImGui::GetContentRegionAvail().y)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool leftClicked = ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    if (const VS::Block* target = document.graph.FindBlock(document.centerOn)) {
        // The outermost block's position is the only one that is known up front.
        BlockId root = target->id;
        while (const std::optional<VS::Place> place = document.graph.PlaceOf(root)) root = place->owner;
        const Vector2 at = document.graph.FindBlock(root)->position;
        document.pan = ImVec2(size.x * 0.3f / document.zoom - at.x, size.y * 0.25f / document.zoom - at.y);
        document.centerOn = VS::INVALID_ID;
    }

    drawList->AddRectFilled(document.canvasMin, document.canvasMax, ImGui::GetColorU32(ImGuiCol_FrameBg, 0.45f));
    const float step = GRID * document.zoom;
    if (step >= 12.0f) {
        const ImU32 dot = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.35f);
        for (float x = document.canvasMin.x + std::fmod(document.pan.x * document.zoom, step); x < document.canvasMax.x; x += step)
            for (float y = document.canvasMin.y + std::fmod(document.pan.y * document.zoom, step); y < document.canvasMax.y; y += step)
                drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + 1.5f, y + 1.5f), dot);
    }

    document.boxes.clear();
    document.hits.clear();
    document.gaps.clear();
    document.disabledDepth = 0;
    if (document.action == Action::Blocks && !document.graph.FindBlock(document.dragged)) document.action = Action::None;
    std::erase_if(document.selection, [&](const BlockId id) { return !document.graph.FindBlock(id); });
    if (!document.IsSelected(document.selected)) document.selected = document.selection.empty() ? VS::INVALID_ID : document.selection.back();

    std::vector<BlockId> placed;
    for (const VS::Block& block : document.graph.blocks | std::views::values) {
        if (block.nextId != VS::INVALID_ID) placed.push_back(block.nextId);
        for (const BlockId body : block.bodies) if (body != VS::INVALID_ID) placed.push_back(body);
        for (const VS::Input& input : block.inputs) if (const VS::BlockRef* plugged = std::get_if<VS::BlockRef>(&input)) placed.push_back(plugged->id);
    }
    std::ranges::sort(placed);

    const auto drawRoot = [&](const BlockId id, const ImVec2 pos, const bool live) {
        float width = 0.0f;
        ChainHeight(document, id, width);
        DrawChain(document, drawList, id, pos, live);
    };
    for (const VS::Block& block : document.graph.blocks | std::views::values) {
        if (std::ranges::binary_search(placed, block.id) || (document.action == Action::Blocks && block.id == document.dragged)) continue;
        drawRoot(block.id, ImVec2(document.canvasMin.x + (block.position.x + document.pan.x) * document.zoom,
                                  document.canvasMin.y + (block.position.y + document.pan.y) * document.zoom), true);
    }

    if (document.arrange) ArrangeBlocks(document);
    ApplyView(document);
    HandleMouse(document, hovered, leftClicked);

    if (document.action == Action::Select) {
        const ImVec2 from(document.canvasMin.x + (document.boxStart.x + document.pan.x) * document.zoom, document.canvasMin.y + (document.boxStart.y + document.pan.y) * document.zoom);
        const ImVec2 to = ImGui::GetMousePos(), min(std::min(from.x, to.x), std::min(from.y, to.y)), max(std::max(from.x, to.x), std::max(from.y, to.y));
        const ImVec4 accent = EditorStyle::AccentShade(0.4f);
        drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(ImVec4(accent.x, accent.y, accent.z, 0.15f)));
        drawList->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(accent));
    }
    if (document.action == Action::Move && Contains(document.paletteMin, document.paletteMax, ImGui::GetMousePos()))
        ImGui::SetTooltip("%s", Get("editor.vs.ui.drop_to_delete").c_str());

    // What is being dragged is drawn over everything, also outside the canvas.
    if (document.action == Action::Blocks) {
        ImVec2 line;
        float lineWidth = 0.0f;
        const Hit* slot = nullptr;
        if (const std::optional<VS::Place> place = DropPlace(document, &line, &lineWidth, &slot)) {
            if (slot) drawList->AddRect(slot->min, slot->max, DROP_COLOR, (slot->max.y - slot->min.y) * 0.5f, 0, 3.0f);
            else drawList->AddRectFilled(ImVec2(line.x, line.y - 2.0f), ImVec2(line.x + lineWidth, line.y + 3.0f), DROP_COLOR, 2.0f);
        }
        const ImVec2 mouse = ImGui::GetMousePos();
        drawList = ImGui::GetForegroundDrawList();
        drawRoot(document.dragged, Subtract(mouse, document.grab), false);
        if (Contains(document.paletteMin, document.paletteMax, mouse)) ImGui::SetTooltip("%s", Get("editor.vs.ui.drop_to_delete").c_str());
    }
    else if (document.action == Action::Value) {
        const ImVec2 mouse = ImGui::GetMousePos();
        for (const Hit& hit : document.hits | std::views::reverse) {
            if (hit.kind != Hit::Kind::Slot || !Contains(hit.min, hit.max, mouse)) continue;
            if (VS::InputFits(document.graph, *document.graph.FindBlock(hit.block), hit.index, document.draggedValue))
                drawList->AddRect(hit.min, hit.max, DROP_COLOR, (hit.max.y - hit.min.y) * 0.5f, 0, 3.0f);
            break;
        }
        const ImVec2 textSize = ImGui::CalcTextSize(document.draggedText.c_str());
        const ImVec2 min(mouse.x - textSize.x * 0.5f - 8.0f, mouse.y - textSize.y * 0.5f - 3.0f), max(min.x + textSize.x + 16.0f, min.y + textSize.y + 6.0f);
        const ImU32 color = CategoryColor(std::holds_alternative<VS::VariableRef>(document.draggedValue) ? "variable" : "event");
        ImGui::GetForegroundDrawList()->AddRectFilled(min, max, Shade(color, 0.15f), textSize.y * 0.5f + 3.0f);
        ImGui::GetForegroundDrawList()->AddText(ImVec2(min.x + 8.0f, min.y + 3.0f), IM_COL32_WHITE, document.draggedText.c_str());
    }
    else if (hovered && document.action == Action::None) {
        // What's wrong with the block under the mouse, or what it does.
        if (const Hit* hit = HitAt(document, ImGui::GetMousePos(), false); hit && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
            std::string problems;
            for (const VS::Problem& problem : document.compiled.problems) if (problem.block == hit->block) problems += (problems.empty() ? "" : "\n") + problem.message;
            const VS::Block* block = document.graph.FindBlock(hit->block);
            const BlockDef* def = block ? VS::FindBlockDef(block->def) : nullptr;
            const VS::ChoiceDef* choice = block ? VS::PickedChoice(*block) : nullptr;
            const std::string doc = choice && !choice->doc.empty() ? choice->doc : def ? def->doc : std::string();
            // Which slot it is: only an empty one has its name in it.
            std::string slotText;
            if (const std::optional<SlotDef> slot = block && hit->kind == Hit::Kind::Slot ? VS::SlotOf(document.graph, *block, hit->index) : std::nullopt; slot && slot->kind == SlotKind::Value)
                slotText = ParameterName(slot->name) + ": " + WantedType(document.graph, *block, *slot);
            if (!problems.empty() || !doc.empty() || !slotText.empty()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
                if (!slotText.empty()) ImGui::TextDisabled("%s", slotText.c_str());
                if (!problems.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ERROR_COLOR), "%s", problems.c_str());
                if (!doc.empty()) ImGui::TextUnformatted(doc.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }
    }

    ImGui::EndChild();
}

void VisualScriptEditor::HandleMouse(Document& document, const bool hovered, const bool leftClicked) {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    if (document.action != Action::None && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) CancelDrag(document);
    if (document.action == Action::None) document.autoPan = false;

    if (hovered && io.MouseWheel != 0.0f) {
        const Vector2 under = document.ToCanvas(mouse);
        const float before = document.zoom;
        document.zoom = std::clamp(document.zoom * std::pow(1.12f, io.MouseWheel), MIN_ZOOM, MAX_ZOOM);
        document.grab = ImVec2(document.grab.x * document.zoom / before, document.grab.y * document.zoom / before);
        document.pan = ImVec2((mouse.x - document.canvasMin.x) / document.zoom - under.x, (mouse.y - document.canvasMin.y) / document.zoom - under.y);
    }

    // The middle button pans, and so does moving the mouse with the map's Hold to Pan key down.
    const ImGuiID surface = ImGui::GetItemID();
    const bool typing = ImGui::IsAnyItemActive() && ImGui::GetActiveID() != surface;
    document.keyPanning = !typing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && (document.keyPanning || hovered)
                       && MapEditorInternal::GetKeyBind(MapEditorInternal::KEYBIND_PAN_HOLD);
    // Space would also press the button that was clicked last.
    if (hovered && !typing) ImGui::SetKeyOwner(ImGuiKey_Space, surface);

    document.panning = document.keyPanning || (ImGui::IsMouseDown(ImGuiMouseButton_Middle) && (document.panning || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))));
    if (document.panning) {
        document.pan = Add(document.pan, ImVec2(io.MouseDelta.x / document.zoom, io.MouseDelta.y / document.zoom));
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }

    // A right-click also counts while a popup is open, and on the menu itself: it opens again at the mouse.
    const bool menuHovered = std::exchange(document.menuHovered, false) && Contains(document.canvasMin, document.canvasMax, mouse);
    const bool canOpenMenu = hovered || menuHovered || ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (canOpenMenu && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && document.action == Action::None) {
        const Hit* hit = HitAt(document, mouse, false);
        if (!hit) document.Select(VS::INVALID_ID);
        else if (!document.IsSelected(hit->block)) document.Select(hit->block);
        else document.selected = hit->block;
        const Vector2 at = document.ToCanvas(mouse);
        document.addPosition = ImVec2(at.x, at.y);
        document.menuSlot.reset();
        if (hit && hit->kind == Hit::Kind::Slot) document.menuSlot = VS::Place{hit->block, VS::Place::Kind::Input, hit->index};
        else if (hit) document.menuSlot = document.graph.PlaceOf(hit->block); // what it is plugged into
        (hit ? document.openBlockMenu : document.openAddMenu) = true;
    }

    if (leftClicked && document.action == Action::None && !document.panning) {
        const Hit* hit = HitAt(document, mouse, false);
        document.pressed = hit ? std::optional(*hit) : std::nullopt;
        document.pressPos = mouse;
        document.boxStart = document.ToCanvas(mouse);
        document.action = Action::Pressed;
    }

    if (document.action == Action::Pressed && std::hypot(mouse.x - document.pressPos.x, mouse.y - document.pressPos.y) > 4.0f) {
        if (!document.pressed || io.KeyCtrl) {
            document.boxBase = io.KeyCtrl ? document.selection : std::vector<BlockId>();
            document.action = Action::Select;
        }
        else if (document.pressed->kind == Hit::Kind::Value) {
            const VS::Block& block = *document.graph.FindBlock(document.pressed->block);
            const std::string name = VS::ValuesOf(block)[document.pressed->index].name;
            document.draggedValue = VS::LocalRef{block.id, name};
            document.draggedText = ParameterName(name);
            document.action = Action::Value;
        }
        else if (VS::Block& block = *document.graph.FindBlock(document.pressed->block); document.pressed->kind == Hit::Kind::Slot
                 && document.pressed->index < block.inputs.size() && IsReference(block.inputs[document.pressed->index])) {
            // Out of the slot: into another one, or let go anywhere else to take it away.
            VS::Input& input = block.inputs[document.pressed->index];
            const std::optional<SlotDef> slot = VS::SlotOf(document.graph, block, document.pressed->index);
            document.draggedText = InputText(document.graph, slot ? &*slot : nullptr, input);
            document.draggedValue = std::exchange(input, slot ? slot->defaultInput : VS::Input());
            document.action = Action::Value;
            document.touched = true;
        }
        else {
            const BlockId id = document.pressed->block;
            if (document.selection.size() > 1 && document.IsSelected(id)) return StartSelectionDrag(document);
            // The first area drawn for a block is its head, which starts at its corner.
            const auto head = std::ranges::find_if(document.hits, [id](const Hit& hit) { return hit.kind == Hit::Kind::Block && hit.block == id; });
            if (head != document.hits.end()) StartBlockDrag(document, id, Subtract(document.pressPos, head->min));
            else document.action = Action::None;
        }
    }

    // At the edge of the canvas the view moves along. Not on the way in from the block list.
    if (document.action != Action::None && document.action != Action::Pressed && !document.panning) {
        constexpr float EDGE = 28.0f, SPEED = 700.0f; // pixels, and per second
        const auto push = [](const float at, const float min, const float max) { return at < min + EDGE ? 1.0f : at > max - EDGE ? -1.0f : 0.0f; };
        const ImVec2 way(push(mouse.x, document.canvasMin.x, document.canvasMax.x), push(mouse.y, document.canvasMin.y, document.canvasMax.y));
        if (!Contains(document.canvasMin, document.canvasMax, mouse)) {}
        else if (way.x == 0.0f && way.y == 0.0f) document.autoPan = true;
        else if (document.autoPan) document.pan = Add(document.pan, ImVec2(way.x * SPEED * io.DeltaTime / document.zoom, way.y * SPEED * io.DeltaTime / document.zoom));
    }

    if (document.action == Action::Select) {
        const Vector2 to = document.ToCanvas(mouse), from = document.boxStart;
        const auto screen = [&](const float x, const float y) {
            return ImVec2(document.canvasMin.x + (x + document.pan.x) * document.zoom, document.canvasMin.y + (y + document.pan.y) * document.zoom);
        };
        const ImVec2 min = screen(std::min(from.x, to.x), std::min(from.y, to.y)), max = screen(std::max(from.x, to.x), std::max(from.y, to.y));

        // A block counts by its head: a box inside an if only takes what is in there.
        std::vector<BlockId> found = document.boxBase, stacked = StackedBlocks(document), seen;
        for (const Hit& hit : document.hits) {
            if (hit.kind != Hit::Kind::Block || std::ranges::find(seen, hit.block) != seen.end()) continue;
            seen.push_back(hit.block);
            if (hit.max.x < min.x || hit.min.x > max.x || hit.max.y < min.y || hit.min.y > max.y) continue;
            if (std::ranges::find(stacked, hit.block) != stacked.end() && std::ranges::find(found, hit.block) == found.end()) found.push_back(hit.block);
        }
        document.Select(std::move(found));
    }
    if (document.action == Action::Move) {
        const Vector2 to = document.ToCanvas(mouse);
        for (const BlockId id : document.moving)
            if (VS::Block* block = document.graph.FindBlock(id)) block->position = block->position + (to - document.movedTo);
        document.movedTo = to;
    }

    if (document.action == Action::None || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;

    // Let go.
    const Action finished = document.action;
    if (finished == Action::Blocks) DropBlocks(document);
    else if (finished == Action::Value) DropValue(document);
    else if (finished == Action::Move) {
        if (Contains(document.paletteMin, document.paletteMax, mouse)) DeleteSelection(document);
        document.touched = true;
    }
    else if (finished == Action::Pressed && io.KeyCtrl) {
        if (document.pressed) document.ToggleSelected(document.pressed->block);
    }
    else if (finished == Action::Pressed) {
        document.Select(document.pressed ? document.pressed->block : VS::INVALID_ID);
        if (document.pressed && document.pressed->kind == Hit::Kind::Slot) {
            document.slotBlock = document.pressed->block;
            document.slotIndex = document.pressed->index;
            document.openSlotPopup = !FillSlot(document, document.slotBlock, document.slotIndex);
        }
        else if (document.pressed && document.pressed->kind == Hit::Kind::Value && document.graph.FindBlock(document.pressed->block)->def == "function.define") {
            document.slotBlock = document.pressed->block;
            document.slotIndex = document.pressed->index;
            document.openParameterPopup = true;
        }
        else if (document.pressed && document.pressed->kind == Hit::Kind::AddInput) {
            VS::Block& block = *document.graph.FindBlock(document.pressed->block);
            if (block.def == "function.define") {
                document.graph.AddParameter(block.id);
                document.slotBlock = block.id; // to name it
                document.slotIndex = block.parameters.size() - 1;
                document.openParameterPopup = true;
            }
            else if (VS::FindBlockDef(block.def)->inPairs) block.inputs.resize(block.inputs.size() + 2);
            else block.inputs.emplace_back(std::string());
            document.touched = true;
        }
    }
    document.action = Action::None;
}

bool VisualScriptEditor::FillSlot(Document& document, const BlockId id, const std::size_t index) {
    const VS::Block* block = document.graph.FindBlock(id);
    const std::optional<SlotDef> slot = block ? VS::SlotOf(document.graph, *block, index) : std::nullopt;
    if (!slot || slot->kind != SlotKind::Value) return false;
    if (index < block->inputs.size() && !std::holds_alternative<std::monostate>(block->inputs[index])) return false;

    const std::vector<std::string> types = SplitTypes(WantedType(document.graph, *block, *slot));
    if (types.size() != 1) return false;
    if (LuaScriptCompiler::SplitContainerType(types.front())) return false; // mostly a variable; a new list is in the popup
    const std::vector<VS::BlockPick> usual = VS::UsualBlocks(types.front());
    if (usual.size() != 1) return false;

    // A vector is always made of its numbers. For the rest a value there is
    // may be what's wanted, or one typed in.
    if (usual.front().def->category != "vector") {
        if (types.front() == "number" || types.front() == "string" || (types.front() == "boolean" && slot->optional)) return false;
        if (!FittingValues(document.graph, *block, index, *slot).empty()) return false;
    }
    document.graph.Attach(CreatePicked(document.graph, usual.front()), {id, VS::Place::Kind::Input, index});
    document.touched = true;
    return true;
}

void VisualScriptEditor::StartBlockDrag(Document& document, const BlockId id, const ImVec2 grab) {
    document.graph.Detach(id, ImGui::GetIO().KeyAlt); // Alt: leaves the blocks under it behind
    document.dragged = id;
    document.grab = grab;
    document.Select(id);
    document.action = Action::Blocks;
    document.touched = true;
}

void VisualScriptEditor::StartSelectionDrag(Document& document) {
    // Rows of blocks right under each other stay together.
    const std::vector<BlockId> blocks = SelectedBlocks(document);
    const auto isPicked = [&](const BlockId id) { return std::ranges::find(blocks, id) != blocks.end(); };
    std::vector<Row> rows;
    for (const BlockId id : blocks) {
        const std::optional<VS::Place> place = document.graph.PlaceOf(id);
        if (place && place->kind == VS::Place::Kind::Under && isPicked(place->owner)) continue;
        Row row{id, id};
        while (isPicked(document.graph.FindBlock(row.last)->nextId)) row.last = document.graph.FindBlock(row.last)->nextId;
        rows.push_back(row);
    }
    if (rows.empty()) {
        document.action = Action::None;
        return;
    }

    // They all stay where they are on the canvas.
    std::vector<std::pair<BlockId, Vector2>> positions;
    for (const Row& row : rows)
        for (const BlockId id : {row.first, document.graph.FindBlock(row.last)->nextId})
            if (id != VS::INVALID_ID) positions.emplace_back(id, document.PositionOf(id));
    for (const Row& row : rows) document.graph.DetachRange(row.first, row.last);
    for (const auto& [id, position] : positions) document.graph.FindBlock(id)->position = position;
    document.touched = true;

    document.moving.clear();
    for (const Row& row : rows) document.moving.push_back(row.first);
    document.movedTo = document.boxStart;
    document.action = Action::Move;

    // One row can go into a place like a single block.
    if (rows.size() == 1) {
        const Vector2 at = positions.front().second;
        document.dragged = rows.front().first;
        document.grab = ImVec2((document.boxStart.x - at.x) * document.zoom, (document.boxStart.y - at.y) * document.zoom);
        document.action = Action::Blocks;
    }
}

// Escape: everything is back where it was, a block from the list is gone.
void VisualScriptEditor::CancelDrag(Document& document) {
    document.cancelledAt = ImGui::GetFrameCount();
    if (document.action == Action::Select) document.Select(document.boxBase);
    else if (document.touched) {
        const BlockId nextBlockId = document.graph.nextBlockId;
        document.graph = document.committed;
        document.graph.nextBlockId = nextBlockId;
        document.boxes.clear(); // of blocks that are gone
        document.hits.clear();
        document.gaps.clear();
    }
    document.action = Action::None;
}

void VisualScriptEditor::TakeBlock(Document& document, const std::string& paletteKey, const bool pulled) {
    if (paletteKey.empty()) return;
    if (pulled) {
        StartNewBlock(document, paletteKey);
        return;
    }

    // Clicked: into the middle of the canvas.
    const ImVec2 middle((document.canvasMin.x + document.canvasMax.x) * 0.5f, (document.canvasMin.y + document.canvasMax.y) * 0.4f);
    document.Select(CreateFromPalette(document.graph, paletteKey, document.ToCanvas(middle)));
    document.touched = true;
}

void VisualScriptEditor::StartNewBlock(Document& document, const std::string& def) {
    const BlockId id = CreateFromPalette(document.graph, def, {});
    if (id != VS::INVALID_ID) StartBlockDrag(document, id, ImVec2(16.0f * document.zoom, 12.0f * document.zoom));
}

void VisualScriptEditor::DropBlocks(Document& document) {
    const ImVec2 mouse = ImGui::GetMousePos();
    document.touched = true;

    // Back onto the palette: thrown away, with everything under it.
    if (Contains(document.paletteMin, document.paletteMax, mouse)) {
        while (document.graph.FindBlock(document.dragged)) {
            const BlockId below = document.graph.FindBlock(document.dragged)->nextId;
            document.graph.DeleteBlock(document.dragged);
            document.dragged = below;
        }
        return;
    }

    const auto toCanvas = [&](const ImVec2 p) {
        return Vector2((p.x - document.canvasMin.x) / document.zoom - document.pan.x, (p.y - document.canvasMin.y) / document.zoom - document.pan.y);
    };
    const Hit* slot = nullptr;
    if (const std::optional<VS::Place> place = DropPlace(document, nullptr, nullptr, &slot)) {
        const Vector2 beside = slot ? toCanvas(ImVec2(slot->min.x + 20.0f, slot->max.y + 30.0f)) : Vector2();
        if (VS::Block* replaced = document.graph.FindBlock(document.graph.Attach(document.dragged, *place))) replaced->position = beside;
        return;
    }

    // Loose. Let go outside the canvas, it stays where it can be seen.
    ImVec2 corner = Subtract(mouse, document.grab);
    corner.x = std::clamp(corner.x, document.canvasMin.x + 4.0f, std::max(document.canvasMin.x + 4.0f, document.canvasMax.x - 40.0f));
    corner.y = std::clamp(corner.y, document.canvasMin.y + 4.0f, std::max(document.canvasMin.y + 4.0f, document.canvasMax.y - 20.0f));
    document.graph.FindBlock(document.dragged)->position = toCanvas(corner);
}

void VisualScriptEditor::DropValue(Document& document) {
    const Hit* hit = HitAt(document, ImGui::GetMousePos(), true);
    if (!hit || !Contains(document.canvasMin, document.canvasMax, ImGui::GetMousePos())) return;

    VS::Block& block = *document.graph.FindBlock(hit->block);
    if (!VS::InputFits(document.graph, block, hit->index, document.draggedValue)) return;
    if (hit->index >= block.inputs.size()) block.inputs.resize(hit->index + 1);

    // A block that was there becomes loose.
    if (const VS::BlockRef* plugged = std::get_if<VS::BlockRef>(&block.inputs[hit->index]))
        if (VS::Block* loose = document.graph.FindBlock(plugged->id))
            loose->position = {(hit->min.x + 20.0f - document.canvasMin.x) / document.zoom - document.pan.x,
                               (hit->max.y + 30.0f - document.canvasMin.y) / document.zoom - document.pan.y};
    block.inputs[hit->index] = document.draggedValue;
    document.touched = true;
}

// ============================================================================
// Keys and menus
// ============================================================================

namespace {
    // Copied blocks are text, so they can go into another open file.
    void CopyBlocks(const VS::Graph& copy) {
        if (copy.blocks.empty()) return;
        nlohmann::json json = VS::ToJson(copy);
        json[CLIPBOARD_MARK] = true;
        ImGui::SetClipboardText(json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
    }

    bool PastableBlocks(VS::Graph& copy) {
        const char* text = ImGui::GetClipboardText();
        if (!text || *text != '{') return false;
        const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
        return json.is_object() && json.contains(CLIPBOARD_MARK) && VS::FromJson(json, copy) && !copy.blocks.empty();
    }
}

void VisualScriptEditor::Document::Select(const BlockId id) {
    selected = id;
    selection.clear();
    if (id != VS::INVALID_ID) selection.push_back(id);
}

void VisualScriptEditor::Document::Select(std::vector<BlockId> ids) {
    selection = std::move(ids);
    selected = selection.empty() ? VS::INVALID_ID : selection.front();
}

void VisualScriptEditor::Document::ToggleSelected(const BlockId id) {
    if (std::erase(selection, id) == 0) selection.push_back(id);
    selected = selection.empty() ? VS::INVALID_ID : selection.back();
}

bool VisualScriptEditor::Document::IsSelected(const BlockId id) const { return std::ranges::find(selection, id) != selection.end(); }

Vector2 VisualScriptEditor::Document::ToCanvas(const ImVec2 screen) const {
    return {(screen.x - canvasMin.x) / zoom - pan.x, (screen.y - canvasMin.y) / zoom - pan.y};
}

Vector2 VisualScriptEditor::Document::PositionOf(const BlockId id) const {
    // The first area drawn for a block starts at its corner.
    for (const Hit& hit : hits) if (hit.kind == Hit::Kind::Block && hit.block == id) return ToCanvas(hit.min);
    const VS::Block* block = graph.FindBlock(id);
    return block ? block->position : Vector2();
}

std::vector<BlockId> VisualScriptEditor::SelectedBlocks(const Document& document) {
    std::vector<BlockId> inside;
    for (const BlockId id : document.selection)
        for (const BlockId each : document.graph.Contents(id, false)) if (each != id) inside.push_back(each);

    std::vector<BlockId> blocks;
    for (const BlockId id : document.selection)
        if (document.graph.FindBlock(id) && std::ranges::find(inside, id) == inside.end()) blocks.push_back(id);
    return blocks;
}

std::vector<BlockId> VisualScriptEditor::StackedBlocks(const Document& document) {
    std::vector<BlockId> plugged, blocks;
    for (const VS::Block& block : document.graph.blocks | std::views::values)
        for (const VS::Input& input : block.inputs)
            if (const VS::BlockRef* ref = std::get_if<VS::BlockRef>(&input)) plugged.push_back(ref->id);
    for (const BlockId id : document.graph.blocks | std::views::keys)
        if (std::ranges::find(plugged, id) == plugged.end()) blocks.push_back(id);
    return blocks;
}

VS::Graph VisualScriptEditor::CopySelection(const Document& document) {
    VS::Graph copy = document.graph.Copy(SelectedBlocks(document));
    for (VS::Block& block : copy.blocks | std::views::values) block.position = document.PositionOf(block.id);
    return copy;
}

void VisualScriptEditor::CopyToClipboard(const Document& document) { CopyBlocks(CopySelection(document)); }

void VisualScriptEditor::Paste(Document& document, const VS::Graph& copy, const Vector2 position, const bool sameGraph) {
    document.Select(document.graph.PasteAll(copy, position, sameGraph));
    document.touched = true;
}

void VisualScriptEditor::DeleteSelection(Document& document) {
    for (const BlockId id : SelectedBlocks(document)) document.graph.DeleteBlock(id);
    document.Select(VS::INVALID_ID);
    document.touched = true;
}

// Plugged in blocks can't be: their slot would have nothing in it.
bool VisualScriptEditor::CanDisable(const Document& document, bool* allDisabled) {
    const std::vector<BlockId> stacked = StackedBlocks(document);
    bool any = false, all = true;
    for (const BlockId id : document.selection) {
        const VS::Block* block = document.graph.FindBlock(id);
        if (!block || std::ranges::find(stacked, id) == stacked.end()) continue;
        any = true;
        all = all && block->disabled;
    }
    if (allDisabled) *allDisabled = any && all;
    return any;
}

void VisualScriptEditor::ToggleDisabled(Document& document) {
    bool allDisabled = false;
    if (!CanDisable(document, &allDisabled)) return;
    const std::vector<BlockId> stacked = StackedBlocks(document);
    for (const BlockId id : document.selection)
        if (std::ranges::find(stacked, id) != stacked.end()) document.graph.FindBlock(id)->disabled = !allDisabled;
    document.touched = true;
}

void VisualScriptEditor::ApplyView(Document& document) {
    using View = Document::View;
    const View view = std::exchange(document.view, View::Keep);
    if (view == View::Keep) return;

    const ImVec2 size = Subtract(document.canvasMax, document.canvasMin);
    Vector2 middle = document.ToCanvas(ImVec2(document.canvasMin.x + size.x * 0.5f, document.canvasMin.y + size.y * 0.5f));
    float zoom = 1.0f;

    if (view != View::FullSize) {
        std::vector<BlockId> wanted;
        if (view == View::Selection)
            for (const BlockId id : document.selection)
                for (const BlockId each : document.graph.Contents(id, false)) wanted.push_back(each);

        ImVec2 min(FLT_MAX, FLT_MAX), max(-FLT_MAX, -FLT_MAX);
        for (const Hit& hit : document.hits) {
            if (hit.kind != Hit::Kind::Block || (!wanted.empty() && std::ranges::find(wanted, hit.block) == wanted.end())) continue;
            min = ImVec2(std::min(min.x, hit.min.x), std::min(min.y, hit.min.y));
            max = ImVec2(std::max(max.x, hit.max.x), std::max(max.y, hit.max.y));
        }
        if (min.x > max.x) return;

        const Vector2 from = document.ToCanvas(min), to = document.ToCanvas(max);
        middle = {(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f};
        zoom = std::clamp(0.9f * std::min(size.x / std::max(1.0f, to.x - from.x), size.y / std::max(1.0f, to.y - from.y)), MIN_ZOOM, 1.0f);
    }
    document.zoom = zoom;
    document.pan = ImVec2(size.x * 0.5f / zoom - middle.x, size.y * 0.5f / zoom - middle.y);
}

// Lines the loose blocks up in columns, about where they were.
void VisualScriptEditor::ArrangeBlocks(Document& document) {
    document.arrange = false;
    if (document.action != Action::None) return;

    struct Stack { VS::Block* block; float width, height; };
    std::vector<Stack> stacks;
    for (VS::Block& block : document.graph.blocks | std::views::values) {
        if (document.graph.PlaceOf(block.id)) continue;
        float width = 0.0f;
        const float height = ChainHeight(document, block.id, width);
        stacks.push_back({&block, width / document.zoom, height / document.zoom});
    }
    if (stacks.empty()) return;
    std::ranges::stable_sort(stacks, {}, [](const Stack& stack) { return stack.block->position.x; });
    float top = FLT_MAX;
    for (const Stack& stack : stacks) top = std::min(top, stack.block->position.y);

    constexpr float GAP_X = 48.0f, GAP_Y = 32.0f;
    float left = stacks.front().block->position.x;
    for (std::size_t begin = 0; begin < stacks.size();) {
        // What starts left of the middle of the column's first stack is in the column.
        const float limit = stacks[begin].block->position.x + std::max(stacks[begin].width * 0.5f, 60.0f);
        std::size_t end = begin + 1;
        while (end < stacks.size() && stacks[end].block->position.x < limit) ++end;

        std::ranges::stable_sort(stacks.begin() + static_cast<std::ptrdiff_t>(begin), stacks.begin() + static_cast<std::ptrdiff_t>(end), {},
                                 [](const Stack& stack) { return stack.block->position.y; });
        float y = top, width = 0.0f;
        for (; begin < end; ++begin) {
            stacks[begin].block->position = {left, y};
            y += stacks[begin].height + GAP_Y;
            width = std::max(width, stacks[begin].width);
        }
        left += width + GAP_X;
    }
    document.touched = true;
    document.view = Document::View::All;
}

void VisualScriptEditor::HandleKeys(Document& document) {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || document.action != Action::None) return;

    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) Save(document);

    // The rest belongs to a text field while one is being typed in.
    if (ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
        CommitChange(document);
        Restore(document, document.undo, document.redo);
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
        CommitChange(document);
        Restore(document, document.redo, document.undo);
    }

    const bool selected = !document.selection.empty();
    if (selected && io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false))) CopyToClipboard(document);
    if (selected && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X, false)))) return DeleteSelection(document);

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) document.Select(StackedBlocks(document));
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_E, false)) ToggleDisabled(document);
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) document.focusSearch = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && document.cancelledAt != ImGui::GetFrameCount()) document.Select(VS::INVALID_ID);

    // The map's own keys for this.
    const bool all = MapEditorInternal::GetKeyBind(MapEditorInternal::KEYBIND_FRAME_MAP), some = MapEditorInternal::GetKeyBind(MapEditorInternal::KEYBIND_FOCUS_SELECTION);
    if (!std::exchange(document.viewKeyDown, all || some) && (all || some) && !io.KeyCtrl && !io.KeyAlt)
        document.view = some && selected ? Document::View::Selection : Document::View::All;

    const bool mouseInside = Contains(document.canvasMin, document.canvasMax, io.MousePos);
    const ImVec2 target = mouseInside ? io.MousePos : Add(document.canvasMin, ImVec2(80.0f, 80.0f));
    const Vector2 at = document.ToCanvas(target);

    if (selected && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) Paste(document, CopySelection(document), at, true);
    if (VS::Graph copy; io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && PastableBlocks(copy)) {
        // The clipboard doesn't say which file it came from: treat it as another one.
        Paste(document, copy, at, false);
    }
}

void VisualScriptEditor::DrawSlotPopup(Document& document) {
    if (document.openSlotPopup) {
        document.openSlotPopup = false;
        document.slotSearch.clear();

        // Renaming a function renames it where it's called.
        document.renaming.clear();
        const VS::Block* function = document.graph.FindBlock(document.slotBlock);
        if (function && function->def == "function.define" && document.graph.FindFunction(VS::FunctionName(*function)) == function)
            for (const VS::Block& block : document.graph.blocks | std::views::values)
                if (block.def == "function.call" && VS::FunctionName(block) == VS::FunctionName(*function)) document.renaming.emplace_back(block.id, 0);
        ImGui::OpenPopup("##slot");
    }
    if (!ImGui::BeginPopup("##slot")) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    VS::Block* block = document.graph.FindBlock(document.slotBlock);
    const std::optional<SlotDef> slot = block ? VS::SlotOf(document.graph, *block, document.slotIndex) : std::nullopt;
    if (!slot) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    if (document.slotIndex >= block->inputs.size()) block->inputs.resize(document.slotIndex + 1);
    VS::Input& input = block->inputs[document.slotIndex];
    const VS::BlockRef* pluggedRef = std::get_if<VS::BlockRef>(&input);
    const BlockId plugged = pluggedRef ? pluggedRef->id : VS::INVALID_ID;
    const auto set = [&](VS::Input value) {
        input = std::move(value);
        document.touched = true;
        ImGui::CloseCurrentPopup();
    };

    if (slot->kind == SlotKind::Choice) {
        const VS::Choice* current = std::get_if<VS::Choice>(&input);
        for (const VS::ChoiceDef& choice : slot->choices)
            if (ImGui::Selectable((VS::ChoiceText(choice) + "##" + choice.key).c_str(), current && current->key == choice.key)) {
                set(VS::Choice{choice.key});
                // A 0 typed in for < means nothing to AND. Plugged in blocks stay, marked if they don't fit.
                for (std::size_t i = 0; i < block->inputs.size(); ++i)
                    if (const std::optional<SlotDef> other = VS::SlotOf(document.graph, *block, i); other && other->kind == SlotKind::Value
                        && !std::holds_alternative<VS::BlockRef>(block->inputs[i]) && !IsReference(block->inputs[i])
                        && !VS::InputFits(document.graph, *block, i, block->inputs[i])) block->inputs[i] = other->defaultInput;
            }
        ImGui::EndPopup();
        return;
    }

    if (slot->kind == SlotKind::Name) {
        if (!std::holds_alternative<std::string>(input)) input = std::string();

        // Which of the script's functions to run.
        if (block->def == "function.call") {
            bool any = false;
            for (const VS::Block& function : document.graph.blocks | std::views::values) {
                if (function.def != "function.define") continue;
                any = true;
                const std::string name = VS::FunctionName(function);
                ImGui::PushID(static_cast<int>(function.id));
                if (ImGui::Selectable(name.c_str(), name == VS::FunctionName(*block))) set(name);
                ImGui::PopID();
            }
            if (!any) ImGui::TextDisabled("%s", Get("editor.vs.ui.no_functions").c_str());
            ImGui::EndPopup();
            return;
        }

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::InputText("##name", &std::get<std::string>(input), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) ImGui::CloseCurrentPopup();
        if (ImGui::IsItemEdited()) {
            document.touched = true;
            for (const auto& [id, index] : document.renaming)
                if (VS::Block* call = document.graph.FindBlock(id)) call->inputs[index] = input;
        }
        if (!VS::IsIdentifier(std::get<std::string>(input))) ImGui::TextDisabled("%s", Get("editor.vs.ui.name_hint").c_str());
        ImGui::EndPopup();
        return;
    }

    const std::string wanted = WantedType(document.graph, *block, *slot);
    ImGui::TextDisabled("%s: %s", ParameterName(slot->name).c_str(), wanted.c_str());

    if (slot->kind == SlotKind::Value && IsTagList(*slot)) {
        if (EditTagList(input)) document.touched = true;
    }
    else if (slot->kind == SlotKind::Value) {
        // A value typed in, of each kind the slot takes.
        const std::vector<std::string> types = SplitTypes(wanted);
        struct Literal { const char* type; const char* label; VS::Input start; };
        const Literal literals[] = {{"number", "editor.vs.ui.number", 0.0}, {"string", "editor.vs.ui.text", std::string()}, {"boolean", "editor.vs.ui.yes_no", true}};

        std::vector<const Literal*> usable;
        for (const Literal& literal : literals) if (VS::TypesFit(literal.type, wanted)) usable.push_back(&literal);

        const bool isLiteral = std::holds_alternative<double>(input) || std::holds_alternative<bool>(input) || std::holds_alternative<std::string>(input);
        if (isLiteral && (ImGui::IsWindowAppearing() || std::exchange(document.focusLiteral, false))) ImGui::SetKeyboardFocusHere();
        // A dictionary's key is mostly text: a blank one can be typed in right away.
        const bool isKey = VS::FindBlockDef(block->def)->inPairs && document.slotIndex % 2 == 0;
        if (isKey && std::holds_alternative<std::monostate>(input)) input = std::string();
        if (std::string* key = isKey ? std::get_if<std::string>(&input) : nullptr) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::InputText("##key", key, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) ImGui::CloseCurrentPopup();
            if (ImGui::IsItemEdited()) document.touched = true;
        }
        else if (isLiteral) {
            if (EditLiteral(input, wanted)) document.touched = true;
            if (std::holds_alternative<double>(input) && ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter)) ImGui::CloseCurrentPopup();
        }
        else for (const std::string& type : types) {
            if (VS::EnumValueNames(type).empty()) continue;
            if (EditLiteral(input, type)) document.touched = true;
            break;
        }

        if (!usable.empty() && (usable.size() > 1 || !isLiteral)) {
            for (std::size_t i = 0; i < usable.size(); ++i) {
                if (i > 0) ImGui::SameLine();
                if (ImGui::SmallButton(Get(usable[i]->label).c_str())) {
                    input = usable[i]->start;
                    document.focusLiteral = !std::holds_alternative<bool>(input);
                    document.touched = true;
                }
            }
        }
    }

    const std::vector<std::pair<std::string, VS::Input>> values = FittingValues(document.graph, *block, document.slotIndex, *slot);
    if (!values.empty()) ImGui::SeparatorText(Get("editor.vs.ui.values").c_str());
    for (std::size_t i = 0; i < values.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(values[i].first.c_str(), input == values[i].second)) set(values[i].second);
        ImGui::PopID();
    }
    if (slot->kind == SlotKind::Variable && values.empty()) ImGui::TextDisabled("%s", Get("editor.vs.ui.no_variables").c_str());

    // The usual blocks for it, or all that fit when searching.
    if (slot->kind == SlotKind::Value) {
        ImGui::SeparatorText(Get("editor.vs.ui.blocks").c_str());
        const bool canType = VS::TypesFit("number|string|boolean", wanted) || !VS::EnumValueNames(SplitTypes(wanted + "|any").front()).empty();
        if (ImGui::IsWindowAppearing() && !canType) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(300.0f);
        const bool entered = ImGui::InputTextWithHint("##search", Get("editor.vs.ui.search").c_str(), &document.slotSearch, ImGuiInputTextFlags_EnterReturnsTrue);

        std::vector<VS::BlockPick> picks;
        if (!document.slotSearch.empty()) picks = FindBlocksFor(wanted, document.slotSearch);
        else for (const std::string& type : SplitTypes(wanted)) for (const VS::BlockPick& pick : VS::UsualBlocks(type)) picks.push_back(pick);

        std::optional<VS::BlockPick> picked;
        const float rows = static_cast<float>(std::min<std::size_t>(picks.size(), 10));
        if (!picks.empty() && ImGui::BeginChild("##blocks", ImVec2(300.0f, rows * ImGui::GetTextLineHeightWithSpacing()))) {
            for (std::size_t i = 0; i < picks.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                bool dragged = false;
                if (BlockRow(*picks[i].def, picks[i].choice, dragged) || (entered && !picked)) picked = picks[i];
                ImGui::PopID();
            }
        }
        if (!picks.empty()) ImGui::EndChild();
        if (picked) set(VS::BlockRef{CreatePicked(document.graph, *picked)});
    }

    if (document.slotIndex >= VS::SlotCount(document.graph, *block)) {
        ImGui::Separator();
        const bool pairs = VS::FindBlockDef(block->def)->inPairs;
        if (ImGui::Selectable(Get(pairs ? "editor.vs.ui.remove_entry" : "editor.vs.ui.remove_value").c_str())) {
            // An entry goes with its key and its value.
            const std::size_t first = pairs ? document.slotIndex / 2 * 2 : document.slotIndex, end = std::min(first + (pairs ? 2 : 1), block->inputs.size());
            for (std::size_t i = first; i < end; ++i)
                if (const VS::BlockRef* other = std::get_if<VS::BlockRef>(&block->inputs[i]); other && other->id != plugged)
                    if (VS::Block* loose = document.graph.FindBlock(other->id)) {
                        const Vector2 at = document.PositionOf(other->id);
                        loose->position = {at.x + 20.0f, at.y + 80.0f};
                    }
            block->inputs.erase(block->inputs.begin() + static_cast<std::ptrdiff_t>(first), block->inputs.begin() + static_cast<std::ptrdiff_t>(end));
            document.touched = true;
            ImGui::CloseCurrentPopup();
        }
    }
    else if (slot->optional && !std::holds_alternative<std::monostate>(input)) {
        ImGui::Separator();
        if (ImGui::Selectable(Get("editor.vs.ui.leave_empty").c_str())) set({});
    }

    // The block that was in the slot becomes loose, a bit below.
    if (VS::Block* loose = document.graph.FindBlock(plugged); loose && !document.graph.PlaceOf(plugged)) {
        const Vector2 at = document.PositionOf(plugged);
        loose->position = {at.x + 20.0f, at.y + 40.0f};
    }
    ImGui::EndPopup();
}

void VisualScriptEditor::DrawParameterPopup(Document& document) {
    VS::Block* function = document.graph.FindBlock(document.slotBlock);
    if (document.openParameterPopup) {
        document.openParameterPopup = false;
        ImGui::OpenPopup("##parameter");

        // Renaming it renames it where the function uses it.
        document.renaming.clear();
        if (function && document.slotIndex < function->parameters.size()) {
            const VS::Input use = VS::LocalRef{function->id, function->parameters[document.slotIndex].name};
            for (const VS::Block& block : document.graph.blocks | std::views::values)
                for (std::size_t i = 0; i < block.inputs.size(); ++i)
                    if (block.inputs[i] == use) document.renaming.emplace_back(block.id, i);
        }
    }
    if (!ImGui::BeginPopup("##parameter")) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (!function || document.slotIndex >= function->parameters.size()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    VS::Parameter& parameter = function->parameters[document.slotIndex];

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::InputText("##name", &parameter.name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) ImGui::CloseCurrentPopup();
    if (ImGui::IsItemEdited()) {
        document.touched = true;
        for (const auto& [id, index] : document.renaming)
            if (VS::Block* user = document.graph.FindBlock(id)) user->inputs[index] = VS::LocalRef{function->id, parameter.name};
    }
    if (!VS::IsIdentifier(parameter.name)) ImGui::TextDisabled("%s", Get("editor.vs.ui.name_hint").c_str());

    if (EditType("type", parameter.type, 220.0f, true)) document.touched = true;

    ImGui::Separator();
    if (ImGui::Selectable(Get("editor.vs.ui.remove_parameter").c_str())) {
        document.graph.RemoveParameter(function->id, document.slotIndex);
        document.touched = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void VisualScriptEditor::DrawBlockMenu(Document& document) {
    if (document.openBlockMenu) {
        document.openBlockMenu = false;
        ImGui::OpenPopup("##block");
    }
    if (!ImGui::BeginPopup("##block")) return;
    document.menuHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (const VS::Block* block = document.graph.FindBlock(document.selected)) {
        const Vector2 at(document.addPosition.x, document.addPosition.y);
        const VS::Block* function = block->def == "function.call" ? document.graph.FindFunction(VS::FunctionName(*block)) : nullptr;
        if (function && ImGui::MenuItem(Get("editor.vs.ui.go_to_function").c_str())) document.Select(document.centerOn = function->id);

        const std::optional<VS::Place>& menuSlot = document.menuSlot;
        const VS::Block* owner = menuSlot && menuSlot->kind == VS::Place::Kind::Input ? document.graph.FindBlock(menuSlot->owner) : nullptr;
        if (owner && ImGui::MenuItem(Get("editor.vs.ui.change_value").c_str())) {
            document.slotBlock = owner->id;
            document.slotIndex = menuSlot->index;
            document.openSlotPopup = true;
        }

        if (ImGui::MenuItem(Get("editor.vs.ui.cut").c_str(), "Ctrl+X")) {
            CopyToClipboard(document);
            DeleteSelection(document);
        }
        if (ImGui::MenuItem(Get("editor.vs.ui.copy").c_str(), "Ctrl+C")) CopyToClipboard(document);
        if (VS::Graph copy; PastableBlocks(copy) && ImGui::MenuItem(Get("editor.vs.ui.paste").c_str(), "Ctrl+V")) Paste(document, copy, at, false);
        if (ImGui::MenuItem(Get("editor.vs.ui.duplicate").c_str(), "Ctrl+D")) {
            Paste(document, CopySelection(document), {at.x + 24.0f, at.y + 24.0f}, true);
        }
        ImGui::Separator();
        bool allDisabled = false;
        if (CanDisable(document, &allDisabled) && ImGui::MenuItem(Get(allDisabled ? "editor.vs.ui.enable" : "editor.vs.ui.disable").c_str(), "Ctrl+E")) ToggleDisabled(document);
        if (ImGui::MenuItem(Get("common.delete").c_str(), "Delete")) DeleteSelection(document);
    }
    else ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void VisualScriptEditor::DrawAddMenu(Document& document) {
    if (document.openAddMenu) {
        document.openAddMenu = false;
        document.addSearch.clear();
        ImGui::OpenPopup("##add");
    }
    ImGui::SetNextWindowSize(ImVec2(340.0f, 380.0f), ImGuiCond_Always);
    if (!ImGui::BeginPopup("##add")) return;
    document.menuHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (VS::Graph copy; PastableBlocks(copy) && ImGui::Selectable(Get("editor.vs.ui.paste").c_str())) {
        Paste(document, copy, {document.addPosition.x, document.addPosition.y}, false);
        ImGui::CloseCurrentPopup();
    }

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool entered = ImGui::InputTextWithHint("##search", Get("editor.vs.ui.search").c_str(), &document.addSearch, ImGuiInputTextFlags_EnterReturnsTrue);

    std::string picked;
    if (ImGui::BeginChild("##results")) {
        const auto row = [&](const BlockDef& def, const VS::ChoiceDef* choice) {
            bool dragged = false;
            if (BlockRow(def, choice, dragged) || (entered && picked.empty())) picked = PaletteKey(def, choice);
        };
        const VS::ChoiceDef* choice = nullptr;
        if (document.addSearch.empty()) for (const Folder& folder : PaletteFolders()) DrawFolder(folder, true, row);
        else for (const BlockDef* def : VS::BlocksByPriority())
            if (MatchesSearch(*def, document.addSearch, choice)) row(*def, choice);
    }
    ImGui::EndChild();

    if (!picked.empty()) {
        document.Select(CreateFromPalette(document.graph, picked, {document.addPosition.x, document.addPosition.y}));
        document.touched = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ============================================================================
// Code, problems, closing
// ============================================================================

void VisualScriptEditor::DrawCode(Document& document, const ImVec2 size) {
    if (ImGui::BeginChild("##code", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImFont* font = MapEditorInternal::scriptEditorFont;
        if (font) ImGui::PushFont(font, 0.0f);

        const std::string& source = document.compiled.source;
        std::size_t begin = 0;
        for (std::size_t line = 0; line < document.compiled.lineBlocks.size() && begin < source.size(); ++line) {
            const std::size_t end = std::min(source.find('\n', begin), source.size());
            const BlockId id = document.compiled.lineBlocks[line];

            char number[16];
            snprintf(number, sizeof(number), "%4d  ", static_cast<int>(line) + 1);
            ImGui::PushID(static_cast<int>(line));
            const std::string text = number + source.substr(begin, end - begin);
            const ImVec2 at = ImGui::GetCursorPos();
            if (ImGui::Selectable("##line", id != VS::INVALID_ID && document.IsSelected(id), 0,
                                  ImVec2(std::max(ImGui::CalcTextSize(text.c_str()).x, ImGui::GetContentRegionAvail().x), 0.0f)) && id != VS::INVALID_ID)
                document.Select(document.centerOn = id);
            ImGui::SetCursorPos(at);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopID();
            begin = end + 1;
        }
        if (font) ImGui::PopFont();
    }
    ImGui::EndChild();
}

void VisualScriptEditor::DrawProblems(Document& document, const float height) {
    if (ImGui::BeginChild("##problems", ImVec2(0.0f, height), ImGuiChildFlags_Borders)) {
        int row = 0;
        const auto problem = [&](const std::string& message, const BlockId id) {
            ImGui::PushID(row++);
            const std::string line = message.substr(0, message.find('\n'));
            if (ImGui::Selectable(line.c_str()) && document.graph.FindBlock(id)) document.Select(document.centerOn = id);
            ImGui::PopID();
        };
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ERROR_COLOR));
        for (const VS::Problem& each : document.compiled.problems) problem(each.message, each.block);
        for (const ScriptTypeCheck::Problem& each : document.typeProblems) {
            const std::size_t line = static_cast<std::size_t>(std::max(each.line, 1)) - 1;
            problem(each.message, line < document.compiled.lineBlocks.size() ? document.compiled.lineBlocks[line] : VS::INVALID_ID);
        }
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void VisualScriptEditor::DrawClosePrompt(Document& document) {
    const std::string popup = Get("editor.script_editor.unsaved.title") + "###VisualScriptClose" + std::to_string(document.id);
    if (document.closePromptRequested) {
        document.closePromptRequested = false;
        ImGui::OpenPopup(popup.c_str());
    }
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    std::string message = Get("editor.script_editor.unsaved.message");
    if (const std::size_t at = message.find("%s"); at != std::string::npos) message.replace(at, 2, document.path.filename().string());
    ImGui::TextUnformatted(message.c_str());

    if (ImGui::Button(Get("editor.script_editor.unsaved.save").c_str())) {
        if (Save(document)) document.open = false; // a failed save keeps the window, with the error
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("editor.script_editor.unsaved.dont_save").c_str())) {
        document.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("editor.script_editor.unsaved.cancel").c_str())) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
