//
// Created by berke on 6/20/2026.
//

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaWrapperCache.hpp"
#include "Headers/Runtime/Sound/AudioSystem.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace {
    constexpr const char* COMPONENT_TYPE =
        "Transform|Sprite|AudioSource|PlayerController|Camera|Collider|Rigidbody|Model|Flipbook|ModelAnimation|Pathfinder|MonsterAI|ParticleEmitter|Light|UITransform|UISprite|UIText|UIButton|UIToggle";

    // One row per component Lua can add or remove. Its value in the Lua
    // `Component` table is its ComponentType. Script is left out: a script
    // needs a file, and its running instances belong to LuaScriptRuntime.
    // Which entities a component can be added to: world entities (with a
    // Transform), UI entities (with a UITransform), or either.
    enum class LuaComponentPlacement { World, UI, Any };

    struct LuaComponentKind {
        const char* name;
        ComponentType type;
        LuaComponentPlacement placement;
        // Adds a new one (Transform/UITransform: returns the existing one) and returns it.
        luau::object (*add)(Level&, Entity&, luau::state_view);
        // Removes every component of this type.
        bool (*removeAll)(Entity&);
        // If `component` is this kind's Lua object, removes that one component
        // and sets `matched`.
        bool (*removeOne)(Entity&, const luau::object& component, bool& matched);
        // The first one.
        luau::object (*get)(const ScriptEntity&, luau::state_view);
        // All of them, in order.
        luau::table (*getAll)(const ScriptEntity&, luau::state_view);
    };

    // Per-type extras when Lua adds or removes a component.
    template<typename T>
    void OnAdded(Level&, T&) {}

    // The game is already running when a script adds one, so its sound
    // source has to be made here instead of in AudioSystem::Start.
    void OnAdded(Level& level, ComponentAudioSource& audio) { AudioSystem::StartSource(level, audio); }

    // Starts unticked: a script switches to it by setting isActive = true.
    void OnAdded(Level&, ComponentCamera& camera) { camera.isActive = false; }

    // Shows the button's or toggle's look on its sprite straight away.
    void OnAdded(Level& level, ComponentUIButton& button) { UIButtonSystem::ApplyLook(level, button.ownerID); }
    void OnAdded(Level& level, ComponentUIToggle& toggle) { UIButtonSystem::ApplyLook(level, toggle.ownerID); }

    template<typename T>
    void OnRemoving(T&) {}

    // The sprite goes back to its own look. Removing the first button makes
    // the next one (if any) the working one; it shows from the next update.
    // The same for toggles, and a button left without its toggle.
    void ClearButtonLook(Level& level, const ID entityID) {
        if (ComponentUISprite* sprite = level.ui_sprites.Get(entityID)) {
            sprite->buttonTint = {1.0f, 1.0f, 1.0f, 1.0f};
            sprite->buttonTexture.clear();
        }
    }

    void OnRemoving(ComponentUIButton& button) {
        Level& level = LevelManager::CurrentLevel();
        if (level.ui_buttons.Get(button.ownerID) == &button && !level.ui_toggles.Has(button.ownerID)) ClearButtonLook(level, button.ownerID);
    }

    void OnRemoving(ComponentUIToggle& toggle) {
        Level& level = LevelManager::CurrentLevel();
        if (level.ui_toggles.Get(toggle.ownerID) == &toggle) ClearButtonLook(level, toggle.ownerID);
    }

    void OnRemoving(ComponentAudioSource& audio) { AudioSystem::DestroySource(audio); }

    // The Lua handle for one component. Transform/UITransform handles are
    // per entity; the others name an instance.
    template<typename T, typename Wrapper>
    Wrapper MakeWrapper(Level* level, const ID ownerID, const ComponentInstanceID instanceID) {
        if constexpr (IsSingleComponent<T>) return Wrapper{level, ownerID};
        else return Wrapper{level, ownerID, instanceID};
    }

    template<typename T, typename Wrapper>
    luau::object AddComponentOf(Level& level, Entity& entity, const luau::state_view lua) {
        T* component = entity.AddComponent<T>();
        OnAdded(level, *component);
        return luau::make_object(lua, MakeWrapper<T, Wrapper>(&level, entity.id, component->instanceID));
    }

    template<typename T>
    bool RemoveAllComponentsOf(Entity& entity) {
        for (T* component : entity.GetComponents<T>()) OnRemoving(*component);
        return entity.RemoveComponent<T>();
    }

    template<typename T, typename Wrapper>
    bool RemoveOneComponentOf(Entity& entity, const luau::object& object, bool& matched) {
        if (!object.is<Wrapper>()) return false;
        matched = true;

        const Wrapper wrapper = object.as<Wrapper>();
        if (wrapper.ownerID != entity.id) throw luau::error("RemoveComponent: that component belongs to another Entity");
        if (!wrapper.IsValid()) return false;

        if constexpr (IsSingleComponent<T>) {
            return RemoveAllComponentsOf<T>(entity);
        } else {
            T* component = entity.GetComponentInstance<T>(wrapper.instanceID);
            if (component == nullptr) return false;
            OnRemoving(*component);
            return entity.RemoveComponentInstance<T>(wrapper.instanceID);
        }
    }

    template<auto Getter>
    luau::object GetComponentOf(const ScriptEntity& entity, const luau::state_view lua) {
        return luau::make_object(lua, (entity.*Getter)());
    }

    template<typename T, typename Wrapper>
    luau::table GetAllComponentsOf(const ScriptEntity& self, luau::state_view lua) {
        luau::table result = lua.create_table();
        Entity* entity = self.GetEntity();
        if (entity == nullptr) return result;

        int index = 1;
        for (const T* component : entity->GetComponents<T>())
            result[index++] = MakeWrapper<T, Wrapper>(self.level, entity->id, component->instanceID);

        return result;
    }

    template<typename T, typename Wrapper, auto Getter>
    constexpr LuaComponentKind Kind(const char* name, const ComponentType type, const LuaComponentPlacement placement) {
        return {name, type, placement, &AddComponentOf<T, Wrapper>, &RemoveAllComponentsOf<T>,
                &RemoveOneComponentOf<T, Wrapper>, &GetComponentOf<Getter>, &GetAllComponentsOf<T, Wrapper>};
    }

    constexpr LuaComponentKind LUA_COMPONENT_KINDS[] = {
        Kind<ComponentTransform, ScriptTransform, &ScriptEntity::GetTransform>("Transform", CMP_TRANSFORM, LuaComponentPlacement::World),
        Kind<ComponentSprite, ScriptSprite, &ScriptEntity::GetSprite>("Sprite", CMP_SPRITE, LuaComponentPlacement::World),
        Kind<ComponentAudioSource, ScriptAudioSource, &ScriptEntity::GetAudioSource>("AudioSource", CMP_AUDIO_SOURCE, LuaComponentPlacement::World),
        Kind<ComponentPlayerController, ScriptPlayerController, &ScriptEntity::GetPlayerController>("PlayerController", CMP_PLAYER_CONTROLLER, LuaComponentPlacement::World),
        Kind<ComponentCamera, ScriptCamera, &ScriptEntity::GetCamera>("Camera", CMP_CAMERA, LuaComponentPlacement::World),
        Kind<ComponentCollider, ScriptCollider, &ScriptEntity::GetCollider>("Collider", CMP_COLLIDER, LuaComponentPlacement::World),
        Kind<ComponentRigidbody, ScriptRigidbody, &ScriptEntity::GetRigidbody>("Rigidbody", CMP_RIGIDBODY, LuaComponentPlacement::World),
        Kind<ComponentModel, ScriptModel, &ScriptEntity::GetModel>("Model", CMP_MODEL, LuaComponentPlacement::World),
        Kind<ComponentFlipbook, ScriptFlipbook, &ScriptEntity::GetFlipbook>("Flipbook", CMP_FLIPBOOK, LuaComponentPlacement::Any),
        Kind<ComponentModelAnimation, ScriptModelAnimation, &ScriptEntity::GetModelAnimation>("ModelAnimation", CMP_MODEL_ANIMATION, LuaComponentPlacement::World),
        Kind<ComponentPathfinder, ScriptPathfinder, &ScriptEntity::GetPathfinder>("Pathfinder", CMP_PATHFINDER, LuaComponentPlacement::World),
        Kind<ComponentMonsterAI, ScriptMonsterAI, &ScriptEntity::GetMonsterAI>("MonsterAI", CMP_MONSTER_AI, LuaComponentPlacement::World),
        Kind<ComponentParticleEmitter, ScriptParticleEmitter, &ScriptEntity::GetParticleEmitter>("ParticleEmitter", CMP_PARTICLE_EMITTER, LuaComponentPlacement::World),
        Kind<ComponentLight, ScriptLight, &ScriptEntity::GetLight>("Light", CMP_LIGHT, LuaComponentPlacement::World),
        Kind<ComponentUITransform, ScriptUITransform, &ScriptEntity::GetUITransform>("UITransform", CMP_UI_TRANSFORM, LuaComponentPlacement::UI),
        Kind<ComponentUISprite, ScriptUISprite, &ScriptEntity::GetUISprite>("UISprite", CMP_UI_SPRITE, LuaComponentPlacement::UI),
        Kind<ComponentUIText, ScriptUIText, &ScriptEntity::GetUIText>("UIText", CMP_UI_TEXT, LuaComponentPlacement::UI),
        Kind<ComponentUIButton, ScriptUIButton, &ScriptEntity::GetUIButton>("UIButton", CMP_UI_BUTTON, LuaComponentPlacement::UI),
        Kind<ComponentUIToggle, ScriptUIToggle, &ScriptEntity::GetUIToggle>("UIToggle", CMP_UI_TOGGLE, LuaComponentPlacement::UI),
    };

    // Takes a luau::object, not an int: sol would turn nil (a misspelled
    // Component.X) or a string into 0, which is Component.Transform.
    const LuaComponentKind& FindLuaComponentKind(const luau::object& value) {
        if (value.get_type() != luau::type::number)
            throw luau::error(std::string("Expected a Component value, e.g. Component.Sprite, got ") +
                             luau::type_name(value.lua_state(), value.get_type()));

        const int type = value.as<int>();

        static const std::unordered_map<int, const LuaComponentKind*> kindsByType = [] {
            std::unordered_map<int, const LuaComponentKind*> map;
            for (const LuaComponentKind& kind : LUA_COMPONENT_KINDS) map.emplace(kind.type, &kind);
            return map;
        }();

        const auto it = kindsByType.find(type);
        if (it == kindsByType.end())
            throw luau::error("Unknown component " + std::to_string(type) + " - use a value from the Component table, e.g. Component.Sprite");

        return *it->second;
    }

    void RegisterComponentMetadata() {
        std::vector<LuaBindingMetadata::EnumValueDoc> values;
        for (const LuaComponentKind& kind : LUA_COMPONENT_KINDS) values.push_back({kind.name, kind.type, {}});

        LuaBindingMetadata::RegisterType(LuaBindingMetadata::Enum(
            "Component", "Component types for Entity:AddComponent / Entity:RemoveComponent.", std::move(values)
        ));
    }

    // Registers Entity's documentation with LuaBindingMetadata (autocomplete
    // + LuaLS stub).
    void RegisterEntityMetadata() {
        LuaBindingMetadata::RegisterType({
            .name = "Entity",
            .doc = "Tilky's Entity facade - a safe handle to one entity. Never a raw entity ID.",
            .properties = {
                {.name = "id", .luaType = "integer", .readOnly = true, .doc = "Stable entity ID."},
                {.name = "isValid", .luaType = "boolean", .readOnly = true, .doc = "False once this Entity has been destroyed."},
                {.name = "name", .luaType = "string", .doc = "The Entity's display name."},
                {.name = "enabled", .luaType = "boolean", .doc = "Active state. False takes the entity out of the game: no scripts, drawing, physics, rays, sounds or events."},
                {.name = "state", .luaType = "integer", .doc = "Object State: a 32-bit whole number (-2147483648 to 2147483647) (set in the inspector under Information) that events read and Set Variable changes. Values outside are clamped."},
                {.name = "shaderMask", .luaType = "integer", .doc = "Shader Mask: 0 to 255, written for each of its pixels into the mask post shaders read with SurfaceMask(vUV). 0 = none. Values outside are clamped. Its sprite, model or (drawn under the post shaders) UI sprite."},
                {.name = "maskOnly", .luaType = "boolean", .doc = "Draw Only To Mask: not drawn, only writes its shaderMask, for a post shader to draw it from what's behind it."},
                {.name = "hasTransform", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Transform."},
                {.name = "transform", .luaType = "Transform?", .readOnly = true, .doc = "nil if this Entity has no Transform."},
                {.name = "hasSprite", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Sprite."},
                {.name = "sprite", .luaType = "Sprite?", .readOnly = true, .doc = "nil if this Entity has no Sprite."},
                {.name = "hasAudioSource", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has an AudioSource."},
                {.name = "audioSource", .luaType = "AudioSource?", .readOnly = true, .doc = "nil if this Entity has no AudioSource."},
                {.name = "hasPlayerController", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a PlayerController."},
                {.name = "playerController", .luaType = "PlayerController?", .readOnly = true, .doc = "nil if this Entity has no PlayerController."},
                {.name = "hasCamera", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Camera."},
                {.name = "camera", .luaType = "Camera?", .readOnly = true, .doc = "nil if this Entity has no Camera."},
                {.name = "hasCollider", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Collider."},
                {.name = "collider", .luaType = "Collider?", .readOnly = true, .doc = "nil if this Entity has no Collider."},
                {.name = "hasRigidbody", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Rigidbody."},
                {.name = "rigidbody", .luaType = "Rigidbody?", .readOnly = true, .doc = "nil if this Entity has no Rigidbody."},
                {.name = "hasModel", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Model."},
                {.name = "model", .luaType = "Model?", .readOnly = true, .doc = "nil if this Entity has no Model."},
                {.name = "hasFlipbook", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Flipbook."},
                {.name = "flipbook", .luaType = "Flipbook?", .readOnly = true, .doc = "nil if this Entity has no Flipbook."},
                {.name = "hasModelAnimation", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Model Animation."},
                {.name = "modelAnimation", .luaType = "ModelAnimation?", .readOnly = true, .doc = "nil if this Entity has no Model Animation."},
                {.name = "hasPathfinder", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Pathfinder."},
                {.name = "pathfinder", .luaType = "Pathfinder?", .readOnly = true, .doc = "nil if this Entity has no Pathfinder."},
                {.name = "hasMonsterAI", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Monster AI."},
                {.name = "hasParticleEmitter", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Particle Emitter."},
                {.name = "monsterAI", .luaType = "MonsterAI?", .readOnly = true, .doc = "nil if this Entity has no Monster AI."},
                {.name = "particleEmitter", .luaType = "ParticleEmitter?", .readOnly = true, .doc = "nil if this Entity has no Particle Emitter."},
                {.name = "hasLight", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a Light."},
                {.name = "light", .luaType = "Light?", .readOnly = true, .doc = "nil if this Entity has no Light."},
                {.name = "hasUITransform", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a UITransform."},
                {.name = "uiTransform", .luaType = "UITransform?", .readOnly = true, .doc = "nil if this Entity has no UITransform."},
                {.name = "hasUISprite", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a UISprite."},
                {.name = "uiSprite", .luaType = "UISprite?", .readOnly = true, .doc = "nil if this Entity has no UISprite."},
                {.name = "hasUIText", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a UIText."},
                {.name = "uiText", .luaType = "UIText?", .readOnly = true, .doc = "nil if this Entity has no UIText."},
                {.name = "hasUIButton", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a UIButton."},
                {.name = "uiButton", .luaType = "UIButton?", .readOnly = true, .doc = "nil if this Entity has no UIButton."},
                {.name = "hasUIToggle", .luaType = "boolean", .readOnly = true, .doc = "True if this Entity has a UIToggle."},
                {.name = "uiToggle", .luaType = "UIToggle?", .readOnly = true, .doc = "nil if this Entity has no UIToggle."},
                {.name = "hasScript", .luaType = "boolean", .readOnly = true, .doc = "True if any script is attached."},
                {.name = "tagCount", .luaType = "integer", .readOnly = true, .doc = "How many tags this Entity has."},
                {.name = "boxSize", .luaType = "Vector3", .readOnly = true,
                 .doc = "The box this Entity takes up in rays without requireCollider: width (x), height above its feet (y) and depth (z). Its widest Sprite as drawn (as deep as wide, up to the highest sprite's top; rays leave out the picture's transparent sides), else its Model (64 times the Transform's scale; rays hit the model's own surface instead), else 64 times the scale. Zero without a Transform."},
            },
            .methods = {
                {.name = "Destroy", .params = {}, .returnType = "", .doc = "Queues this Entity for destruction at the end of the current frame."},
                {.name = "GetScript", .params = {{"name", "string"}}, .returnType = "Behaviour", .doc = "Looks up an attached script by name."},
                {.name = "GetScriptById", .params = {{"instanceId", "integer"}}, .returnType = "Behaviour", .doc = "Looks up an attached script by its unique instance id."},
                {.name = "GetScripts", .params = {}, .returnType = "Behaviour[]", .doc = "Every script attached to this Entity."},
                {.name = "HasScriptNamed", .params = {{"name", "string"}}, .returnType = "boolean", .doc = "True if a script matching `name` is attached."},
                {.name = "HasTag", .params = {{"tag", "string"}}, .returnType = "boolean", .doc = "True if this Entity has the given tag."},
                {.name = "GetTag", .params = {{"index", "integer"}}, .returnType = "string", .doc = "The index-th tag, 1-based."},
                {.name = "AddTag", .params = {{"tag", "string"}}, .returnType = "boolean",
                 .doc = "Gives this Entity a tag from Project Settings > Tags. False if it already had it. An unknown tag or an Event Tag raises an error."},
                {.name = "RemoveTag", .params = {{"tag", "string"}}, .returnType = "boolean",
                 .doc = "Takes a tag away from this Entity. False if it didn't have it. An unknown tag or an Event Tag raises an error."},
                {.name = "GetSector", .params = {}, .returnType = "Sector?", .doc = "The sector this Entity is standing in, or nil (outside the map, or no Transform)."},
                {.name = "SetParent", .params = {{"parent", "Entity?"}, {"keepWorld", "boolean?"}}, .returnType = "boolean",
                 .doc = "Makes this Entity follow `parent`: it moves, turns and scales with it, and is disabled and destroyed with it. nil unparents. "
                        "keepWorld (default true) keeps it where it is; false makes its current position, rotation and scale count from the parent. "
                        "A UI Entity only goes under a UI Entity: its anchors are then fractions of the parent, and it moves, turns and fades with it. "
                        "False (nothing changed) when `parent` is this Entity or one of its children, or when only one of the two is a UI Entity."},
                {.name = "GetParent", .params = {}, .returnType = "Entity?", .doc = "The Entity this one follows, or nil."},
                {.name = "GetChildren", .params = {}, .returnType = "Entity[]", .doc = "The Entities whose parent is this one (not their children), in level order."},
                {.name = "AddComponent", .params = {{"component", "Component|string"}}, .returnType = std::string(COMPONENT_TYPE) + "|Behaviour",
                 .doc = "Adds a new component (e.g. Component.Sprite) after any it already has, and returns it. An Entity has only one Transform/UITransform: for those it returns the existing one. "
                        "A string adds that script (\"Imp\", \"Enemies/Imp\" or \"Scripts/Enemies/Imp\") and returns its Behaviour: OnEnable runs now, Start before its first Update."},
                {.name = "GetComponents", .params = {{"component", "Component"}}, .returnType = "table",
                 .doc = "Every component of that type on this Entity, in order (an empty table if none). entity.sprite etc. are the first one."},
                {.name = "RemoveComponent", .params = {{"component", "Component|" + std::string(COMPONENT_TYPE)}}, .returnType = "boolean",
                 .doc = "With a type (e.g. Component.Collider), removes every component of that type. With a component (e.g. entity.collider), removes just that one. False if there was nothing to remove."},
            }
        });
    }
}

// Registers ScriptEntity as the Lua-facing "Entity" type - Tilky's
// Entity facade. This never exposes raw entity IDs, component storages,
// or the owning Level - every accessor here is a null-checked {Level*, ID}
// handle, matching every other ScriptXxx wrapper in LuaWrappers.hpp.
void LuaScriptSystem::RegisterEntityBindings(luau::state& lua) {
    RegisterEntityMetadata();
    RegisterComponentMetadata();

    luau::table component = lua.create_named_table("Component");
    for (const LuaComponentKind& kind : LUA_COMPONENT_KINDS) component[kind.name] = static_cast<int>(kind.type);

    lua.new_usertype<ScriptEntity>(
        "Entity",

        "id",
        luau::property(&ScriptEntity::GetID),

        "isValid",
        luau::property(&ScriptEntity::IsValid),

        "name",
        luau::property(&ScriptEntity::GetName, &ScriptEntity::SetName),

        // Entity-level active state. See Entity::enabled - disabling a
        // Entity disables every attached script's ticking without
        // touching each script's own `enabled` flag.
        "enabled",
        luau::property(&ScriptEntity::GetEnabled, &ScriptEntity::SetEnabled),

        "state",
        luau::property(&ScriptEntity::GetState, &ScriptEntity::SetState),

        "shaderMask",
        luau::property(&ScriptEntity::GetShaderMask, &ScriptEntity::SetShaderMask),

        "maskOnly",
        luau::property(&ScriptEntity::GetMaskOnly, &ScriptEntity::SetMaskOnly),

        // Queues this Entity for destruction; the actual removal happens
        // once, after every script has finished running this frame.
        "Destroy",
        &ScriptEntity::Destroy,

        "hasTransform",
        luau::property(&ScriptEntity::HasTransform),

        "transform",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasTransform()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetTransform());
            }
        ),

        "hasSprite",
        luau::property(&ScriptEntity::HasSprite),

        "sprite",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasSprite()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetSprite());
            }
        ),

        "hasAudioSource",
        luau::property(&ScriptEntity::HasAudioSource),

        "audioSource",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasAudioSource()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetAudioSource());
            }
        ),

        // True if this Entity has ANY attached script. See GetScript /
        // HasScriptNamed below to look one up specifically.
        "hasScript",
        luau::property(&ScriptEntity::HasScript),

        // True if this Entity has an attached script matching `name`
        // (matches the final path segment of the script's asset id - see
        // ScriptEntity::HasScriptNamed).
        "HasScriptNamed",
        &ScriptEntity::HasScriptNamed,

        // Looks up an attached script (Behaviour) by name. Lua:
        //   local health = target:GetScript("Health")
        //   health.currentHealth = health.currentHealth - 25
        //   health:TakeDamage(25)
        // Calling a public function or reading/writing a public field on the
        // returned Behaviour needs no owner-ID or filename lookup - it is
        // forwarded straight into that script's own environment.
        "GetScript",
        // The same Behaviour object for the same script each time (see LuaWrapperCache).
        [](const ScriptEntity& entity, const std::string_view name, const luau::this_state state) {
            return LuaWrapperCache::Get(state, entity.GetScript(name));
        },

        // Unambiguous lookup by the script's globally-unique instance id -
        // what a serialized Behaviour-reference field resolves through.
        "GetScriptById",
        [](const ScriptEntity& entity, const ScriptInstanceID instanceId, const luau::this_state state) {
            return LuaWrapperCache::Get(state, entity.GetScriptById(instanceId));
        },

        // Every script attached to this Entity, as Behaviour references.
        "GetScripts",
        &ScriptEntity::GetScripts,

        "hasPlayerController",
        luau::property(&ScriptEntity::HasPlayerController),

        "playerController",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasPlayerController()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetPlayerController());
            }
        ),

        "hasCamera",
        luau::property(&ScriptEntity::HasCamera),

        "camera",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasCamera()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetCamera());
            }
        ),

        "hasCollider",
        luau::property(&ScriptEntity::HasCollider),

        "collider",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasCollider()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetCollider());
            }
        ),

        "hasRigidbody",
        luau::property(&ScriptEntity::HasRigidbody),

        "rigidbody",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasRigidbody()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetRigidbody());
            }
        ),

        "hasModel",
        luau::property(&ScriptEntity::HasModel),

        "model",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasModel()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetModel());
            }
        ),

        "hasFlipbook",
        luau::property(&ScriptEntity::HasFlipbook),

        "flipbook",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasFlipbook()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetFlipbook());
            }
        ),

        "hasModelAnimation",
        luau::property(&ScriptEntity::HasModelAnimation),

        "modelAnimation",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasModelAnimation()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetModelAnimation());
            }
        ),

        "hasPathfinder",
        luau::property(&ScriptEntity::HasPathfinder),

        "pathfinder",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasPathfinder()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetPathfinder());
            }
        ),

        "hasMonsterAI",
        luau::property(&ScriptEntity::HasMonsterAI),

        "hasParticleEmitter",
        luau::property(&ScriptEntity::HasParticleEmitter),

        "hasLight",
        luau::property(&ScriptEntity::HasLight),

        "monsterAI",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasMonsterAI()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetMonsterAI());
            }
        ),

        "light",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                const ScriptLight light = entity.GetLight();

                if (!light.IsValid()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, light);
            }
        ),

        "particleEmitter",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                const ScriptParticleEmitter emitter = entity.GetParticleEmitter();

                if (!emitter.IsValid()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, emitter);
            }
        ),

        "hasUITransform",
        luau::property(&ScriptEntity::HasUITransform),

        "uiTransform",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasUITransform()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetUITransform());
            }
        ),

        "hasUISprite",
        luau::property(&ScriptEntity::HasUISprite),

        "uiSprite",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasUISprite()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetUISprite());
            }
        ),

        "hasUIText",
        luau::property(&ScriptEntity::HasUIText),

        "uiText",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasUIText()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetUIText());
            }
        ),

        "hasUIButton",
        luau::property(&ScriptEntity::HasUIButton),

        "uiButton",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasUIButton()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetUIButton());
            }
        ),

        "hasUIToggle",
        luau::property(&ScriptEntity::HasUIToggle),

        "uiToggle",
        luau::property(
            [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
                if (!entity.HasUIToggle()) return luau::lua_nil;

                return LuaWrapperCache::Get(state, entity.GetUIToggle());
            }
        ),

        // Only tags from Project Settings - see ScriptEntity::AddTag.
        "tagCount",
        luau::property(&ScriptEntity::GetTagCount),

        "boxSize",
        luau::property([](const ScriptEntity& entity) -> Vector3 {
            const ComponentTransform* transform =
                entity.IsValid() ? entity.level->transforms.Get(entity.ownerID) : nullptr;
            if (transform == nullptr) return {0.0f, 0.0f, 0.0f};
            return MapQueries::EntityBoxSize(*entity.level, *transform);
        }),

        "HasTag",
        &ScriptEntity::HasTag,

        "GetTag",
        &ScriptEntity::GetTag,

        "AddTag",
        &ScriptEntity::AddTag,

        "RemoveTag",
        &ScriptEntity::RemoveTag,

        "SetParent",
        [](const ScriptEntity& entity, const luau::object parent, const luau::optional<bool> keepWorld) {
            Entity* self = entity.GetEntity();
            if (self == nullptr) return false;

            ID parentID = INVALID_ID;
            if (parent.is<ScriptEntity>()) {
                const ScriptEntity other = parent.as<ScriptEntity>();
                if (other.level != entity.level || other.GetEntity() == nullptr) return false;
                parentID = other.ownerID;
            }
            else if (parent.get_type() != luau::type::lua_nil && parent.get_type() != luau::type::none)
                throw luau::error("Entity:SetParent: parent must be an Entity or nil");

            // Both where they really are this frame before it's measured.
            entity.level->SyncEntityToParent(self->id);
            if (parentID != INVALID_ID) entity.level->SyncEntityToParent(parentID);

            return entity.level->SetEntityParent(self->id, parentID, keepWorld.value_or(true));
        },

        "GetParent",
        [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
            const Entity* self = entity.GetEntity();
            if (self == nullptr || self->parentID == INVALID_ID || entity.level->GetEntity(self->parentID) == nullptr)
                return luau::make_object(state, luau::lua_nil);
            return luau::make_object(state, ScriptEntity{entity.level, self->parentID});
        },

        "GetChildren",
        [](const ScriptEntity& entity, const luau::this_state state) {
            luau::table children = luau::state_view(state).create_table();
            if (entity.GetEntity() == nullptr) return children;

            int index = 1;
            for (const ID childID : entity.level->GetEntityChildren(entity.ownerID))
                children[index++] = ScriptEntity{entity.level, childID};
            return children;
        },

        // The sector whose entitiesInside lists this Entity - the same
        // membership Sector:ContainsEntity and OnEntityEnter use.
        "GetSector",
        [](const ScriptEntity& entity, const luau::this_state state) -> luau::object {
            const ComponentTransform* transform =
                entity.IsValid() ? entity.level->transforms.Get(entity.ownerID) : nullptr;

            if (transform == nullptr || transform->sectorIndex < 0 ||
                transform->sectorIndex >= static_cast<int>(entity.level->sectors.size()))
                return luau::make_object(state, luau::lua_nil);

            return luau::make_object(state, ScriptSector{
                entity.level, entity.level->sectors[transform->sectorIndex].id
            });
        },

        // World components can't go on a UI entity (one with a UITransform)
        // and UI components can't go on a world entity (one with a
        // Transform), same as in the editor. Flipbook goes on either. A
        // string is a script, which goes on either too.
        "AddComponent",
        [](const ScriptEntity& self, const luau::object& type, const luau::this_state state) -> luau::object {
            if (type.get_type() == luau::type::string) {
                const std::string name = type.as<std::string>();
                if (!self.IsValid()) return luau::make_object(state, luau::lua_nil);

                try {
                    return LuaScriptRuntime::AddEntityScript(*self.level, self.ownerID, name, state);
                }
                catch (const luau::error& error) {
                    // AddComponent("Sprite") most likely meant the component.
                    for (const LuaComponentKind& kind : LUA_COMPONENT_KINDS)
                        if (name == kind.name)
                            throw luau::error(std::string(error.what()) + " - for the " + name + " component, use Component." + name);
                    throw;
                }
            }

            const LuaComponentKind& kind = FindLuaComponentKind(type);

            Entity* entity = self.GetEntity();
            if (entity == nullptr) return luau::make_object(state, luau::lua_nil);

            if (kind.placement == LuaComponentPlacement::UI && entity->HasComponent<ComponentTransform>())
                throw luau::error(std::string("Can't add ") + kind.name + " to a world entity (it has a Transform)");

            if (kind.placement == LuaComponentPlacement::World && entity->HasComponent<ComponentUITransform>())
                throw luau::error(std::string("Can't add ") + kind.name + " to a UI entity (it has a UITransform)");

            return kind.add(*self.level, *entity, state);
        },

        "GetComponents",
        [](const ScriptEntity& self, const luau::object& type, const luau::this_state state) -> luau::table {
            return FindLuaComponentKind(type).getAll(self, state);
        },

        // A Component value removes every component of that type; a
        // component object removes just that one.
        "RemoveComponent",
        [](const ScriptEntity& self, const luau::object& typeOrComponent) -> bool {
            Entity* entity = self.GetEntity();

            if (typeOrComponent.get_type() == luau::type::number) {
                const LuaComponentKind& kind = FindLuaComponentKind(typeOrComponent);
                return entity != nullptr && kind.removeAll(*entity);
            }

            if (entity == nullptr) return false;

            for (const LuaComponentKind& kind : LUA_COMPONENT_KINDS) {
                bool matched = false;
                const bool removed = kind.removeOne(*entity, typeOrComponent, matched);
                if (matched) return removed;
            }

            throw luau::error(std::string("RemoveComponent expects a Component value (e.g. Component.Sprite) or a component, got ") +
                             luau::type_name(typeOrComponent.lua_state(), typeOrComponent.get_type()));
        }
    );
}
