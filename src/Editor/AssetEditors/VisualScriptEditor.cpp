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
#include "Headers/Editor/VS/VSFile.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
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
            {"vector", "vector"}, {"Vector2", "vector"}, {"Vector3", "vector"}, {"Vector4", "vector"},
            {"Entity", "entity"}, {"Behaviour", "entity"},
            {"Transform", "component"}, {"Sprite", "component"}, {"AudioSource", "component"}, {"PlayerController", "component"}, {"Camera", "component"},
            {"Collider", "component"}, {"Rigidbody", "component"}, {"Model", "component"}, {"Flipbook", "component"}, {"Pathfinder", "component"},
            {"MonsterAI", "component"}, {"ParticleEmitter", "component"},
            {"UI", "ui"}, {"UITransform", "ui"}, {"UISprite", "ui"}, {"UIText", "ui"}, {"UIButton", "ui"}, {"Game.MessageBox", "ui"},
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
    constexpr const char* SECTIONS[] = {"event", "flow", "function", "variable", "logic", "math", "text", "vector",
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

        for (const BlockDef& def : defs) {
            if (std::ranges::find(THIS_BLOCKS, def.key) != std::end(THIS_BLOCKS)) continue;
            Folder* folder = &*std::ranges::find(folders, SectionOf(def), &Folder::name);
            const std::string prefix = def.key.substr(0, def.key.find('.'));
            const bool ofType = prefix == "get" || prefix == "set" || (prefix == "call" && def.category != "flow");

            if (!def.group.empty()) folder = &folder->Sub(def.group);
            else if (ofType) {
                if (def.category != "Entity") folder = &folder->Sub(def.category); // has a header of its own
                if (counts[def.category] >= SPLIT_TYPE_AT) folder = &folder->Sub(prefix);
            }
            folder->blocks.push_back(&def);
        }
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

    // What a slot shows when no block is plugged in. Empty: nothing is there.
    std::string InputText(const VS::Graph& graph, const SlotDef* slot, const VS::Input& input) {
        if (const double* number = std::get_if<double>(&input)) return NumberText(*number);
        if (const bool* value = std::get_if<bool>(&input)) return Get(*value ? "editor.vs.ui.true" : "editor.vs.ui.false");
        if (const VS::EnumValue* value = std::get_if<VS::EnumValue>(&input)) return value->value;
        if (const VS::LocalRef* local = std::get_if<VS::LocalRef>(&input)) return ParameterName(local->name);

        if (const std::string* text = std::get_if<std::string>(&input)) {
            if (slot && slot->kind == SlotKind::Name) return *text;
            std::string line = text->substr(0, text->find('\n'));
            if (line.size() > 40) {
                std::size_t end = 37;
                while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xC0) == 0x80) --end; // not inside a UTF-8 character
                line.resize(end);
            }
            return "\"" + line + (line.size() < text->size() ? "..." : "") + "\"";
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
    if (!document.graph.FindBlock(document.selected)) document.selected = VS::INVALID_ID;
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

    if (ImGui::BeginTabItem(Get("editor.vs.ui.blocks").c_str())) {
        ImGui::SetNextItemWidth(-FLT_MIN);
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
                for (const BlockDef& def : VS::AllBlockDefs())
                    if (MatchesSearch(def, document.paletteSearch, choice)) row(def, choice);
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

        ImGui::SetNextItemWidth(-FLT_MIN);
        if (SearchCombo::Begin("##type", variable.type.c_str())) {
            for (const std::string& type : LuaScriptCompiler::FieldTypeNames()) {
                if (type == "enum" || !SearchCombo::Item(type, type == variable.type)) continue;
                variable.type = type;
                const std::string valueType = VS::InputType(document.graph, VS::VariableRef{variable.id});
                if (valueType == "number") variable.defaultValue = 0.0;
                else if (valueType == "boolean") variable.defaultValue = false;
                else if (valueType == "string") variable.defaultValue = std::string();
                else variable.defaultValue = {};
                document.touched = true;
            }
            SearchCombo::End();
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

        if (ImGui::Checkbox(Get("editor.vs.ui.public").c_str(), &variable.isPublic)) document.touched = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.vs.ui.public_tooltip").c_str());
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
            if (const std::optional<SlotDef> slot = VS::SlotOf(document.graph, block, i); slot && block.def == "function.call") addText(ParameterName(slot->name));
            addSlot(i);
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
        if (block.def == "function.define" || (!def->slots.empty() && def->slots.back().variadic)) {
            Item add;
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
        if (i > rowBegin && x + item.size.x > WRAP_WIDTH * zoom) {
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
    for (const VS::Block* block = document.graph.FindBlock(first); block; block = document.graph.FindBlock(block->nextId)) {
        DrawBlock(document, drawList, block->id, pos, false, live);
        pos.y += document.boxes.at(block->id).size.y;
    }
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
    const ImU32 color = def ? CategoryColor(def->category) : IM_COL32(110, 50, 50, 255);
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
                else text(item.text, reference || (slot && slot->kind == SlotKind::Choice) ? IM_COL32_WHITE : IM_COL32(25, 25, 30, 255));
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
    if (document.selected == id) outline(ImGui::ColorConvertFloat4ToU32(EditorStyle::AccentShade(0.4f)));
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
    if (document.action == Action::Blocks && !document.graph.FindBlock(document.dragged)) document.action = Action::None;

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

    HandleMouse(document, hovered, leftClicked);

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
            if (!problems.empty() || !doc.empty()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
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
    const auto onCanvas = [&](const ImVec2 p) {
        return ImVec2((p.x - document.canvasMin.x) / document.zoom - document.pan.x, (p.y - document.canvasMin.y) / document.zoom - document.pan.y);
    };

    if (hovered && io.MouseWheel != 0.0f && document.action == Action::None) {
        const ImVec2 under = onCanvas(mouse);
        document.zoom = std::clamp(document.zoom * std::pow(1.12f, io.MouseWheel), MIN_ZOOM, MAX_ZOOM);
        document.pan = ImVec2((mouse.x - document.canvasMin.x) / document.zoom - under.x, (mouse.y - document.canvasMin.y) / document.zoom - under.y);
    }

    // Middle and right drags pan. A right click that didn't move opens a menu.
    const bool surfaceHeld = ImGui::IsItemActive();
    if (surfaceHeld && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f))) {
        document.pan = Add(document.pan, ImVec2(io.MouseDelta.x / document.zoom, io.MouseDelta.y / document.zoom));
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) document.rightMoved = true;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) document.rightMoved = false;
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !document.rightMoved && document.action == Action::None) {
        const Hit* hit = HitAt(document, mouse, false);
        document.selected = hit ? hit->block : VS::INVALID_ID;
        document.addPosition = onCanvas(mouse);
        (hit ? document.openBlockMenu : document.openAddMenu) = true;
    }

    if (leftClicked && document.action == Action::None) {
        const Hit* hit = HitAt(document, mouse, false);
        document.pressed = hit ? std::optional(*hit) : std::nullopt;
        document.pressPos = mouse;
        document.action = Action::Pressed;
    }

    if (document.action == Action::Pressed && std::hypot(mouse.x - document.pressPos.x, mouse.y - document.pressPos.y) > 4.0f) {
        if (!document.pressed) document.action = Action::Pan;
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
            // The first area drawn for a block is its head, which starts at its corner.
            const auto head = std::ranges::find_if(document.hits, [id](const Hit& hit) { return hit.kind == Hit::Kind::Block && hit.block == id; });
            if (head != document.hits.end()) StartBlockDrag(document, id, Subtract(document.pressPos, head->min));
            else document.action = Action::None;
        }
    }
    if (document.action == Action::Pan) document.pan = Add(document.pan, ImVec2(io.MouseDelta.x / document.zoom, io.MouseDelta.y / document.zoom));

    if (document.action == Action::None || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;

    // Let go.
    const Action finished = document.action;
    if (finished == Action::Blocks) DropBlocks(document);
    else if (finished == Action::Value) DropValue(document);
    else if (finished == Action::Pressed) {
        document.selected = document.pressed ? document.pressed->block : VS::INVALID_ID;
        if (document.pressed && document.pressed->kind == Hit::Kind::Slot) {
            document.slotBlock = document.pressed->block;
            document.slotIndex = document.pressed->index;
            document.openSlotPopup = true;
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
            else block.inputs.emplace_back(std::string());
            document.touched = true;
        }
    }
    document.action = Action::None;
}

void VisualScriptEditor::StartBlockDrag(Document& document, const BlockId id, const ImVec2 grab) {
    document.graph.Detach(id, ImGui::GetIO().KeyAlt); // Alt: leaves the blocks under it behind
    document.dragged = id;
    document.grab = grab;
    document.selected = id;
    document.action = Action::Blocks;
    document.touched = true;
}

void VisualScriptEditor::TakeBlock(Document& document, const std::string& paletteKey, const bool pulled) {
    if (paletteKey.empty()) return;
    if (pulled) {
        StartNewBlock(document, paletteKey);
        return;
    }

    // Clicked: into the middle of the canvas.
    const ImVec2 middle((document.canvasMin.x + document.canvasMax.x) * 0.5f, (document.canvasMin.y + document.canvasMax.y) * 0.4f);
    document.selected = CreateFromPalette(document.graph, paletteKey, {(middle.x - document.canvasMin.x) / document.zoom - document.pan.x,
                                                                       (middle.y - document.canvasMin.y) / document.zoom - document.pan.y});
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
        document.selected = VS::INVALID_ID;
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
    void CopyBlocks(const VS::Graph& graph, const BlockId id) {
        if (!graph.FindBlock(id)) return;
        nlohmann::json json = VS::ToJson(graph.Copy(id));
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

    const VS::Block* selected = document.graph.FindBlock(document.selected);
    if (selected && io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false))) CopyBlocks(document.graph, selected->id);
    if (selected && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X, false)))) {
        document.graph.DeleteBlock(selected->id);
        document.selected = VS::INVALID_ID;
        document.touched = true;
        return;
    }

    const bool mouseInside = Contains(document.canvasMin, document.canvasMax, io.MousePos);
    const ImVec2 target = mouseInside ? io.MousePos : Add(document.canvasMin, ImVec2(80.0f, 80.0f));
    const Vector2 at((target.x - document.canvasMin.x) / document.zoom - document.pan.x, (target.y - document.canvasMin.y) / document.zoom - document.pan.y);

    if (selected && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
        document.selected = document.graph.Paste(document.graph.Copy(selected->id), at, true);
        document.touched = true;
    }
    if (VS::Graph copy; io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && PastableBlocks(copy)) {
        // The clipboard doesn't say which file it came from: treat it as another one.
        document.selected = document.graph.Paste(copy, at, false);
        document.touched = true;
    }
}

void VisualScriptEditor::DrawSlotPopup(Document& document) {
    if (document.openSlotPopup) {
        document.openSlotPopup = false;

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

    std::string wanted = slot->type;
    if (slot->sameTypeAs >= 0)
        if (const std::string type = VS::InputType(document.graph, block->inputs[slot->sameTypeAs]); !type.empty()) wanted = type;
    ImGui::TextDisabled("%s: %s", ParameterName(slot->name).c_str(), wanted.c_str());

    if (slot->kind == SlotKind::Value) {
        // A value typed in, of each kind the slot takes.
        const std::vector<std::string> types = SplitTypes(wanted);
        struct Literal { const char* type; const char* label; VS::Input start; };
        const Literal literals[] = {{"number", "editor.vs.ui.number", 0.0}, {"string", "editor.vs.ui.text", std::string()}, {"boolean", "editor.vs.ui.yes_no", true}};

        std::vector<const Literal*> usable;
        for (const Literal& literal : literals) if (VS::TypesFit(literal.type, wanted)) usable.push_back(&literal);

        const bool isLiteral = std::holds_alternative<double>(input) || std::holds_alternative<bool>(input) || std::holds_alternative<std::string>(input);
        if (isLiteral && (ImGui::IsWindowAppearing() || std::exchange(document.focusLiteral, false))) ImGui::SetKeyboardFocusHere();
        if (isLiteral) {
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

    // Event and loop values in reach, then variables.
    std::vector<std::pair<std::string, VS::Input>> values;
    if (slot->kind == SlotKind::Value)
        for (const VS::LocalRef& local : document.graph.ReachableValues(block->id)) values.emplace_back(ParameterName(local.name), local);
    for (const VS::Variable& variable : document.graph.variables) values.emplace_back(variable.name, VS::VariableRef{variable.id});
    std::erase_if(values, [&](const auto& value) { return !VS::InputFits(document.graph, *block, document.slotIndex, value.second); });

    if (!values.empty()) ImGui::SeparatorText(Get("editor.vs.ui.values").c_str());
    for (std::size_t i = 0; i < values.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(values[i].first.c_str(), input == values[i].second)) set(values[i].second);
        ImGui::PopID();
    }
    if (slot->kind == SlotKind::Variable && values.empty()) ImGui::TextDisabled("%s", Get("editor.vs.ui.no_variables").c_str());

    if (document.slotIndex >= VS::SlotCount(document.graph, *block)) {
        ImGui::Separator();
        if (ImGui::Selectable(Get("editor.vs.ui.remove_value").c_str())) {
            block->inputs.erase(block->inputs.begin() + static_cast<std::ptrdiff_t>(document.slotIndex));
            document.touched = true;
            ImGui::CloseCurrentPopup();
        }
    }
    else if (slot->optional && !std::holds_alternative<std::monostate>(input)) {
        ImGui::Separator();
        if (ImGui::Selectable(Get("editor.vs.ui.leave_empty").c_str())) set({});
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

    ImGui::SetNextItemWidth(220.0f);
    if (SearchCombo::Begin("##type", parameter.type.c_str())) {
        std::vector<std::string> types = LuaScriptCompiler::FieldTypeNames();
        types.insert(types.begin(), "any");
        for (const std::string& type : types) {
            if (type == "enum" || !SearchCombo::Item(type, type == parameter.type)) continue;
            parameter.type = type;
            document.touched = true;
        }
        SearchCombo::End();
    }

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
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (const VS::Block* block = document.graph.FindBlock(document.selected)) {
        const BlockId id = block->id;
        if (ImGui::MenuItem(Get("editor.vs.ui.duplicate").c_str(), "Ctrl+D")) {
            document.selected = document.graph.Paste(document.graph.Copy(id), {document.addPosition.x + 24.0f, document.addPosition.y + 24.0f}, true);
            document.touched = true;
        }
        if (ImGui::MenuItem(Get("editor.vs.ui.copy").c_str(), "Ctrl+C")) CopyBlocks(document.graph, id);
        ImGui::Separator();
        if (ImGui::MenuItem(Get("common.delete").c_str(), "Delete")) {
            document.graph.DeleteBlock(id);
            document.selected = VS::INVALID_ID;
            document.touched = true;
        }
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
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (VS::Graph copy; PastableBlocks(copy) && ImGui::Selectable(Get("editor.vs.ui.paste").c_str())) {
        document.selected = document.graph.Paste(copy, {document.addPosition.x, document.addPosition.y}, false);
        document.touched = true;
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
        else for (const BlockDef& def : VS::AllBlockDefs())
            if (MatchesSearch(def, document.addSearch, choice)) row(def, choice);
    }
    ImGui::EndChild();

    if (!picked.empty()) {
        document.selected = CreateFromPalette(document.graph, picked, {document.addPosition.x, document.addPosition.y});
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
            if (ImGui::Selectable("##line", id != VS::INVALID_ID && id == document.selected, 0,
                                  ImVec2(std::max(ImGui::CalcTextSize(text.c_str()).x, ImGui::GetContentRegionAvail().x), 0.0f)) && id != VS::INVALID_ID)
                document.selected = document.centerOn = id;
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
            if (ImGui::Selectable(line.c_str()) && document.graph.FindBlock(id)) document.selected = document.centerOn = id;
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
