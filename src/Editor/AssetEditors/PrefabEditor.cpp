#include "Headers/Editor/AssetEditors/PrefabEditor.hpp"

#include <algorithm>

#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/Widgets/ComponentClipboard.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Prefab.hpp"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;

    // An entity row dragged onto another. Its own type: what takes the
    // Hierarchy's rows looks them up in the open level.
    constexpr const char* PREFAB_ENTITY_PAYLOAD = "TILKY_PREFAB_ENTITY";

    struct PrefabEntityPayload {
        int documentID = 0;
        ID entityID = INVALID_ID;
    };

    constexpr ImVec4 PREFAB_UNSAVED_COLOR = {1.0f, 0.75f, 0.3f, 1.0f};
    constexpr ImVec4 PREFAB_ERROR_COLOR = {1.0f, 0.4f, 0.4f, 1.0f};

    bool CtrlSPressed() {
        return ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false);
    }

    nlohmann::json Snapshot(const Level& prefab) {
        return LevelSerialization::EntitiesToJson(prefab, prefab.WithEntityDescendants({Prefab::RootOf(prefab).id}));
    }

    // A prefab only has its own entities, so a script field can only point at
    // those or their components. Anything else (an entity, wall or
    // sector dropped in from the open level) would mean nothing - or the
    // wrong thing - in the level an instance ends up in, so it's cleared.
    void ClearOutsideReferences(Level& prefab) {
        const auto outside = [&prefab](const ID id) { return prefab.GetEntity(id) == nullptr; };

        const auto clear = [&outside](ScriptValue& value) {
            if (auto* entityRef = std::get_if<EntityRefValue>(&value)) {
                if (outside(entityRef->entityId)) entityRef->entityId = INVALID_ID;
            }
            else if (auto* componentRef = std::get_if<ComponentRefValue>(&value)) {
                if (outside(componentRef->entityId)) *componentRef = ComponentRefValue{INVALID_ID, componentRef->componentType};
            }
            else if (auto* behaviourRef = std::get_if<BehaviourRefValue>(&value)) {
                if (outside(behaviourRef->entityId)) *behaviourRef = BehaviourRefValue{};
            }
            else if (auto* wallRef = std::get_if<WallRefValue>(&value)) *wallRef = WallRefValue{};
            else if (auto* sectorRef = std::get_if<SectorRefValue>(&value)) *sectorRef = SectorRefValue{};
        };

        for (ComponentScript& script : prefab.scripts.components)
            for (auto& [name, value] : script.publicValues) ForEachScriptValue(value, clear);
    }
}

PrefabEditor::PrefabEditor() {
    Prefab::SetOpenLevels([this] { return OpenLevels(); }, [this](const std::string& reference) { OnInstancesSynced(reference); });
}

void PrefabEditor::Open(const fs::path& absolutePath) {
    const fs::path path = absolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;
        document->focusRequested = true;
        return;
    }

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;

    if (LevelSerialization::LoadPrefabFromFile(path, document->prefab, &document->loadError)) {
        Prefab::SyncAllInstances(document->prefab); // of the prefabs inside it
        document->selected = Prefab::RootOf(document->prefab).id;
        document->saved = Snapshot(document->prefab);
    }

    documents.push_back(std::move(document));
}

void PrefabEditor::Draw() {
    for (const std::unique_ptr<Document>& document : documents) DrawDocument(*document);

    std::erase_if(documents, [](const std::unique_ptr<Document>& document) {
        if (!document->open) ComponentClipboard::ForgetOrigin(document->prefab);
        return !document->open;
    });
}

void PrefabEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents)
        if (document->path == oldPath) document->path = newAbsolutePath.lexically_normal();
}

void PrefabEditor::EditOpenPrefabs(const std::function<void(Level&)>& edit) {
    for (const std::unique_ptr<Document>& document : documents) {
        if (!document->loadError.empty()) continue;

        const bool dirty = IsDirty(*document);
        edit(document->prefab);
        if (!dirty) document->saved = Snapshot(document->prefab); // so did its file
    }
}

std::vector<Level*> PrefabEditor::OpenLevels() {
    std::vector<Level*> levels;

    // Not CurrentLevel: that can be the prefab being drawn.
    if (LevelManager::currentLevelIndex >= 0 && LevelManager::currentLevelIndex < static_cast<int>(LevelManager::loadedLevels.size()))
        levels.push_back(&LevelManager::loadedLevels[LevelManager::currentLevelIndex]);
    if (Level* layout = MapEditorInternal::UIEditedLayout()) levels.push_back(layout);

    for (const std::unique_ptr<Document>& document : documents) {
        if (!document->loadError.empty()) continue;
        document->cleanBeforeSync = !IsDirty(*document);
        levels.push_back(&document->prefab);
    }
    return levels;
}

void PrefabEditor::OnInstancesSynced(const std::string& reference) {
    for (const std::unique_ptr<Document>& document : documents) {
        if (!document->loadError.empty() || !document->cleanBeforeSync) continue;

        // This prefab itself, changed from a level: show the new version.
        if (const Level* prefab = Prefab::Get(reference); prefab != nullptr && ReferenceOf(*document) == reference) document->prefab = *prefab;
        document->saved = Snapshot(document->prefab);
    }
}

bool PrefabEditor::IsDirty(const Document& document) {
    return document.loadError.empty() && Snapshot(document.prefab) != document.saved;
}

std::string PrefabEditor::ReferenceOf(const Document& document) {
    return AssetBrowser::ToAssetReference(document.path, AssetKind::Prefab);
}

void PrefabEditor::DrawDocument(Document& document) {
    const std::string title = Get("prefab_editor.title") + ": " + document.path.filename().string() +
                              (IsDirty(document) ? "*" : "") + "###PrefabWindow" + std::to_string(document.id);

    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    bool windowOpen = true;

    if (!document.loadError.empty()) {
        ImGui::SetNextWindowSize(ImVec2(340, 0), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title.c_str(), &windowOpen)) {
            ImGui::TextColored(PREFAB_ERROR_COLOR, "%s", Get("prefab_editor.load_failed").c_str());
            ImGui::TextWrapped("%s", document.loadError.c_str());
            if (ImGui::Button(Get("common.close").c_str())) windowOpen = false;
        }
        ImGui::End();

        if (!windowOpen) document.open = false;
        return;
    }

    {
        // The inspector works on "the current level": make that the prefab
        // while it draws, so every component editor edits the prefab's entity.
        LevelManager::ScopedCurrentLevel prefabScope(document.prefab);

        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 42.0f, ImGui::GetFontSize() * 40.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title.c_str(), &windowOpen)) {
            DrawToolbar(document);

            ImGui::BeginChild("##PrefabEntities", ImVec2(ImGui::GetFontSize() * 14.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
            DrawEntityList(document);
            ImGui::EndChild();
            RunListAction(document);

            ImGui::SameLine();
            DrawInspector(document);
        }
        ImGui::End();

        // Children follow what was moved.
        document.prefab.UpdateEntityParenting(true);
    }

    if (document.saveRequested) {
        document.saveRequested = false;
        Save(document);
    }

    if (!windowOpen) {
        if (IsDirty(document)) document.closePromptRequested = true;
        else document.open = false;
    }

    DrawClosePrompt(document);
}

void PrefabEditor::DrawInspector(Document& document) {
    Entity* entity = document.prefab.GetEntity(document.selected);
    if (entity == nullptr) {
        entity = &document.prefab.entities.front();
        document.selected = entity->id;
    }

    ImGuiDrawFunctions::EntityInspectorState& inspector = document.inspector;
    inspector.embedded = true;
    inspector.allowDelete = false;
    inspector.allowSnapToFloor = false;
    inspector.allowSnapToWall = false;

    constexpr bool draggable = true;
    ImGui::PushID(static_cast<int>(document.selected));
    ImGuiDrawFunctions::DrawEntityEditor(*entity, inspector, nullptr, draggable);
    ImGui::PopID();

    // Of an instance inside this prefab. Can take entities away.
    ImGuiDrawFunctions::RunPrefabAction();
}

void PrefabEditor::DrawEntityList(Document& document) {
    if (ImGui::Button(Get("prefab_editor.add_child").c_str()))
        document.listAction = {ListAction::Kind::AddChild, INVALID_ID, document.selected, {}};
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", Get("editor.tooltip.prefab_editor.add_child").c_str());
    ImGui::Separator();

    DrawEntityRow(document, Prefab::RootOf(document.prefab).id);

    // Keys for the selected one, while the list has them.
    if (!ImGui::IsWindowFocused() || ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) document.listAction = {ListAction::Kind::Delete, document.selected, INVALID_ID, {}};
    if (MapEditorInternal::GetKeyBindDown(MapEditorInternal::KEYBIND_RENAME)) BeginRename(document, document.selected);
}

void PrefabEditor::BeginRename(Document& document, const ID entityID) {
    const Entity* entity = document.prefab.GetEntity(entityID);
    if (entity == nullptr) return;

    document.renaming = entityID;
    document.renameText = entity->name;
    document.renameActive = false;
}

void PrefabEditor::DrawEntityRow(Document& document, const ID entityID) {
    Entity* entity = document.prefab.GetEntity(entityID);
    if (entity == nullptr) return;

    const bool root = entityID == Prefab::RootOf(document.prefab).id;
    const std::vector<ID> children = document.prefab.GetEntityChildren(entityID);

    ImGui::PushID(static_cast<int>(entityID));

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
    if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    if (document.selected == entityID) flags |= ImGuiTreeNodeFlags_Selected;

    const bool renaming = document.renaming == entityID;
    if (renaming) flags |= ImGuiTreeNodeFlags_AllowOverlap;

    // Coloured: from a prefab inside this one.
    const bool linked = Prefab::IsLinked(document.prefab, *entity);
    if (linked) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::OverrideText());
    else if (!entity->HasFlag(Entity::EntityFlag::ENABLED)) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool colored = linked || !entity->HasFlag(Entity::EntityFlag::ENABLED);

    const bool open = ImGui::TreeNodeEx("##Row", flags, "%s", renaming ? "" : entity->name.c_str());
    if (colored) ImGui::PopStyleColor();

    if (!renaming) {
        // On release, so dragging a row onto a field doesn't change what's shown.
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen() &&
            ImGui::GetDragDropPayload() == nullptr) document.selected = entityID;

        if (!root && ImGui::BeginDragDropSource()) {
            const PrefabEntityPayload payload{document.id, entityID};
            ImGui::SetDragDropPayload(PREFAB_ENTITY_PAYLOAD, &payload, sizeof(payload));
            ImGui::TextUnformatted(entity->name.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            // Another window's rows, or one onto its own child, don't highlight.
            const ImGuiPayload* dragged = ImGui::GetDragDropPayload();
            if (dragged != nullptr && dragged->IsDataType(PREFAB_ENTITY_PAYLOAD)) {
                const PrefabEntityPayload moved = *static_cast<const PrefabEntityPayload*>(dragged->Data);
                if (moved.documentID == document.id && document.prefab.CanParentEntity(moved.entityID, entityID) &&
                    ImGui::AcceptDragDropPayload(PREFAB_ENTITY_PAYLOAD) != nullptr)
                    document.listAction = {ListAction::Kind::Move, moved.entityID, entityID, {}};
            }
            else if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Prefab)))
                document.listAction = {ListAction::Kind::AddPrefab, INVALID_ID, entityID,
                                       AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Prefab)};
            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem("##RowMenu")) {
            document.selected = entityID;
            if (ImGui::MenuItem(Get("prefab_editor.add_child").c_str())) document.listAction = {ListAction::Kind::AddChild, INVALID_ID, entityID, {}};
            if (ImGui::MenuItem(Get("prefab_editor.rename").c_str())) BeginRename(document, entityID);
            if (ImGui::MenuItem(Get("prefab_editor.duplicate").c_str(), nullptr, false, !root))
                document.listAction = {ListAction::Kind::Duplicate, entityID, INVALID_ID, {}};
            ImGui::Separator();
            if (ImGui::MenuItem(Get("common.delete").c_str(), nullptr, false, !root)) document.listAction = {ListAction::Kind::Delete, entityID, INVALID_ID, {}};
            ImGui::EndPopup();
        }
    }
    else {
        ImGui::SameLine();
        if (!document.renameActive) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##Rename", &document.renameText, ImGuiInputTextFlags_AutoSelectAll);

        if (ImGui::IsItemActive()) document.renameActive = true;
        else if (document.renameActive) {
            // Escape has put the old name back in the field.
            if (!document.renameText.empty()) entity->name = document.renameText;
            document.renaming = INVALID_ID;
        }
    }

    if (open) {
        for (const ID child : children) DrawEntityRow(document, child);
        ImGui::TreePop();
    }

    ImGui::PopID();
}

void PrefabEditor::RunListAction(Document& document) {
    const ListAction action = std::move(document.listAction);
    document.listAction = {};

    Level& prefab = document.prefab;
    const ID rootID = Prefab::RootOf(prefab).id;
    const bool ui = prefab.ui_transforms.Has(rootID);

    // A new one stands where its parent does.
    const auto placeUnder = [&](const ID id, const ID parentID) {
        prefab.SetEntityParent(id, parentID, false);
        if (const ComponentTransform* transform = prefab.transforms.Get(id)) {
            prefab.SetEntityLocalTransform(id, {{0.0f, 0.0f, 0.0f}, Quaternion::Identity(), transform->scale});
            prefab.PlaceEntityDescendants(id);
        }
        document.selected = id;
    };

    switch (action.kind) {
        case ListAction::Kind::None: break;

        case ListAction::Kind::AddChild: {
            const ID parentID = prefab.GetEntity(action.parentID) != nullptr ? action.parentID : rootID;
            const ID id = prefab.CreateEntity(ui);
            prefab.GetEntity(id)->name = Get("prefab_editor.new_child");
            placeUnder(id, parentID);
            BeginRename(document, id);
            break;
        }

        case ListAction::Kind::AddPrefab: {
            const Level* added = Prefab::Get(action.prefab);
            if (added == nullptr) break;

            const bool containsItself = Prefab::Uses(action.prefab, ReferenceOf(document));
            if (containsItself || added->ui_transforms.Has(Prefab::RootOf(*added).id) != ui) {
                ImGuiDrawFunctions::ShowNotification(Get(containsItself ? "prefab_editor.contains_itself" : "prefab_editor.wrong_kind").c_str(), true);
                break;
            }

            if (const ID id = Prefab::Instantiate(prefab, action.prefab); id != INVALID_ID) placeUnder(id, action.parentID);
            break;
        }

        case ListAction::Kind::Move:
            prefab.SetEntityParent(action.entityID, action.parentID, true); // stays where it is
            break;

        case ListAction::Kind::Duplicate:
            if (action.entityID == rootID) break;
            if (const std::vector<ID> copies = prefab.CopyEntityWithChildren(action.entityID); !copies.empty()) document.selected = copies.front();
            break;

        case ListAction::Kind::Delete: {
            const Entity* entity = prefab.GetEntity(action.entityID);
            if (entity == nullptr || action.entityID == rootID) break; // a prefab always has its top entity
            const ID parentID = entity->parentID;
            prefab.DestroyEntityAndChildren(action.entityID);
            if (prefab.GetEntity(document.selected) == nullptr) document.selected = parentID;
            break;
        }
    }
}

void PrefabEditor::DrawToolbar(Document& document) {
    // Saved after the inspector is drawn: right now "the current level" is
    // the prefab itself, and saving updates the real level's instances.
    if (ImGui::Button(Get("common.save").c_str())) document.saveRequested = true;

    ImGui::SameLine();
    ImGui::TextDisabled("%s", ReferenceOf(document).c_str());

    if (IsDirty(document)) {
        ImGui::SameLine();
        ImGui::TextColored(PREFAB_UNSAVED_COLOR, "%s", Get("prefab_editor.unsaved").c_str());
    }

    if (!document.saveError.empty()) ImGui::TextColored(PREFAB_ERROR_COLOR, "%s", document.saveError.c_str());

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && CtrlSPressed()) document.saveRequested = true;

    ImGui::Separator();
}

void PrefabEditor::DrawClosePrompt(Document& document) {
    const std::string popupId = Get("prefab_editor.close_title") + "##PrefabClose" + std::to_string(document.id);

    if (document.closePromptRequested) {
        ImGui::OpenPopup(popupId.c_str());
        document.closePromptRequested = false;
    }

    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::TextUnformatted(Get("prefab_editor.close_prompt").c_str());
    ImGui::TextDisabled("%s", ReferenceOf(document).c_str());
    ImGui::Spacing();

    if (ImGui::Button(Get("common.save").c_str())) {
        // A failed save keeps the window open so the error can be read.
        if (Save(document)) document.open = false;
        ImGui::CloseCurrentPopup();
    }

    ImGui::SameLine();

    if (ImGui::Button(Get("prefab_editor.discard").c_str())) {
        document.open = false;
        ImGui::CloseCurrentPopup();
    }

    ImGui::SameLine();

    if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();

    ImGui::EndPopup();
}

bool PrefabEditor::Save(Document& document) {
    ClearOutsideReferences(document.prefab);

    if (std::string error; !LevelSerialization::SavePrefabToFile(document.path, document.prefab, &error)) {
        document.saveError = error;
        return false;
    }

    document.saveError.clear();
    document.saved = Snapshot(document.prefab);

    // Instances in the open level follow the new version straight away;
    // other levels pick it up when they're next loaded.
    if (LevelManager::HasCurrentLevel())
        Prefab::Replace(ReferenceOf(document), document.prefab, LevelManager::CurrentLevel());
    else Prefab::Invalidate(ReferenceOf(document));

    return true;
}
