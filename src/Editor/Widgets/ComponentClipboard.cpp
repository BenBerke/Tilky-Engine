#include "Headers/Editor/Widgets/ComponentClipboard.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Objects/UILayouts.hpp"

namespace ComponentClipboard {
    namespace {
        struct CopiedComponent {
            nlohmann::json fields;
            const Level* level = nullptr; // where its references mean something, nullptr = nowhere any more
            std::uint64_t layout = 0;     // that level's UI layout ID, 0 = not a layout
            // A Flipbook's Sprite or a Model Animation's Model: which of the
            // owner's it was, -1 = none (its first one).
            int drivenIndex = -1;
        };

        // By CMP_* and, for scripts, file.
        std::map<std::pair<int, std::string>, CopiedComponent> copiedComponents;

        template<typename Storage>
        auto* Find(Storage& storage, const std::uint64_t instanceID) { return storage.GetInstance(instanceID); }
        ComponentScript* Find(ScriptComponentStorage& storage, const std::uint64_t instanceID) { return storage.GetByID(instanceID); }
        const ComponentScript* Find(const ScriptComponentStorage& storage, const std::uint64_t instanceID) { return storage.GetByID(instanceID); }

        // Calls f(component) with the component, if it exists.
        template<typename LevelType, typename F>
        void With(LevelType& level, const int componentType, const std::uint64_t instanceID, F&& f) {
            switch (componentType) {
#define TILKY_CLIPBOARD_CASE(Type, Bit, Storage, LabelKey) \
                case Bit: if (auto* component = Find(level.Storage, instanceID)) f(*component); break;
                TILKY_COMPONENTS(TILKY_CLIPBOARD_CASE)
#undef TILKY_CLIPBOARD_CASE
                default: break;
            }
        }

        template<typename T>
        std::pair<int, std::string> KeyOf(const int componentType, const T& component) {
            if constexpr (std::is_same_v<T, ComponentScript>) return {componentType, component.fileName};
            else return {componentType, {}};
        }

        // The component of its own entity that this one drives: its instance
        // ID, or nullptr for types that drive none.
        template<typename T>
        auto* DrivenID(T& component) {
            using Type = std::remove_const_t<T>;
            if constexpr (std::is_same_v<Type, ComponentFlipbook>) return &component.spriteInstanceID;
            else if constexpr (std::is_same_v<Type, ComponentModelAnimation>) return &component.modelInstanceID;
            else return static_cast<ComponentInstanceID*>(nullptr);
        }

        // What it can choose from on `ownerID`, in the entity's order.
        template<typename T>
        const std::vector<ComponentInstanceID>& DrivenChoices(const Level& level, const ID ownerID) {
            if constexpr (std::is_same_v<T, ComponentModelAnimation>) return level.models.InstancesOf(ownerID);
            else return level.ui_transforms.Has(ownerID) ? level.ui_sprites.InstancesOf(ownerID) : level.sprites.InstancesOf(ownerID);
        }

        // Entities, components, sectors and walls of another level: none of
        // them exist here, and their IDs would name something else.
        template<typename T>
        void ClearReferences(T& component) {
            EntityTransfer::ReferenceVisitor visitor;
            visitor.entity = [](ID& id) { id = INVALID_ID; };
            visitor.component = [](int, ID& owner, std::uint64_t& instance) {
                owner = INVALID_ID;
                instance = 0;
            };
            visitor.sector = visitor.wall = visitor.linedef = [](ID& id) { id = INVALID_ID; };

            EntityTransfer::Bundle bundle;
            const auto visit = [&](std::vector<T>& list) {
                list.push_back(std::move(component));
                EntityTransfer::VisitBundle(bundle, visitor);
                component = std::move(list.front());
            };

#define TILKY_CLIPBOARD_VISIT(Type, Bit, Storage, LabelKey) if constexpr (std::is_same_v<T, Type>) visit(bundle.Storage);
            TILKY_COMPONENTS(TILKY_CLIPBOARD_VISIT)
#undef TILKY_CLIPBOARD_VISIT
        }
    }

    void Copy(const Level& level, const int componentType, const std::uint64_t instanceID) {
        With(level, componentType, instanceID, [&]<typename T>(const T& component) {
            CopiedComponent copied;
            copied.fields = LevelSerialization::ComponentFieldsToJson(component);
            copied.level = &level;
            copied.layout = UILayouts::IdOf(&level);

            if (const auto* driven = DrivenID(component)) {
                const std::vector<ComponentInstanceID>& choices = DrivenChoices<T>(level, component.ownerID);
                if (const auto it = std::ranges::find(choices, *driven); it != choices.end())
                    copied.drivenIndex = static_cast<int>(it - choices.begin());
            }

            copiedComponents[KeyOf(componentType, component)] = std::move(copied);
        });
    }

    bool CanPaste(const Level& level, const int componentType, const std::uint64_t instanceID) {
        bool result = false;
        With(level, componentType, instanceID, [&](const auto& component) {
            result = copiedComponents.contains(KeyOf(componentType, component));
        });
        return result;
    }

    bool Paste(Level& level, const int componentType, const std::uint64_t instanceID) {
        bool pasted = false;

        With(level, componentType, instanceID, [&]<typename T>(T& component) {
            const auto found = copiedComponents.find(KeyOf(componentType, component));
            if (found == copiedComponents.end()) return;
            const CopiedComponent& copied = found->second;

            // Starts from the target, for its IDs and runtime-only state.
            T updated = component;
            if (!LevelSerialization::ComponentFieldsFromJson(copied.fields, updated)) return;
            updated.takeFromLevelCopy = component.takeFromLevelCopy;

            if (copied.level != &level || copied.layout != UILayouts::IdOf(&level)) ClearReferences(updated);

            // The same one, counted on this entity.
            if (auto* driven = DrivenID(updated)) {
                const std::vector<ComponentInstanceID>& choices = DrivenChoices<T>(level, component.ownerID);
                *driven = copied.drivenIndex >= 0 && copied.drivenIndex < static_cast<int>(choices.size())
                    ? choices[copied.drivenIndex] : INVALID_COMPONENT_INSTANCE_ID;
            }

            if constexpr (std::is_same_v<T, ComponentTransform>) {
                updated.sectorIndex = component.sectorIndex;
                updated.isDirty = true;
            }

            if constexpr (std::is_same_v<T, ComponentCamera> || std::is_same_v<T, ComponentPlayerController>)
                updated.isActive = component.isActive;

            if constexpr (std::is_same_v<T, ComponentCollider>) {
                // Through the storage, which keeps colliders sorted by type and
                // active state. `component` can move with the first of these.
                const ColliderType type = updated.type;
                const bool isActive = updated.isActive;
                updated.type = component.type;
                updated.isActive = component.isActive;
                component = std::move(updated);
                level.colliders.SetType(instanceID, type);
                level.colliders.SetActive(instanceID, isActive);
            }
            else component = std::move(updated);

            pasted = true;
        });

        return pasted;
    }

    void ForgetOrigin(const Level& level) {
        for (auto& [key, copied] : copiedComponents)
            if (copied.level == &level) copied.level = nullptr;
    }
}
