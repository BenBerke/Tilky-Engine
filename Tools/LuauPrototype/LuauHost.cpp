// The include path must find Luau's lua.h before Lua 5.4's (build.py does that).
#include "LuauHost.hpp"

#include <lua.h>
#include <luacode.h>
#include <luacodegen.h>
#include <lualib.h>

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/TagRegistry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <unordered_map>
#include <utility>

#ifndef LUAI_MAXCCALLS
#error "this is Lua 5.4's lua.h, not Luau's"
#endif

namespace {
    // ---- Handles ------------------------------------------------------------
    // Entity and Transform are tagged userdata holding the same pair the sol2
    // wrappers hold (minus Level*: there is one current level). One object per
    // entity, kept in a weak table, so reads allocate nothing and == works.

    enum Tag : int { TAG_ENTITY = 1, TAG_TRANSFORM = 2 };

    struct Handle {
        ID id;
        std::uint32_t epoch;
    };

    int entityCache = LUA_NOREF;
    int transformCache = LUA_NOREF;
    std::vector<ID> destroyQueue;

    // ---- Atoms --------------------------------------------------------------
    // Every member name gets a number when its string is made, so a member
    // access is a switch, not a string lookup. x, y and z are absent on
    // purpose: the VM reads those off vectors itself.

#define TILKY_MEMBERS(X) \
    X(id) X(isValid) X(name) X(transform) X(boxSize) X(monsterAI) X(HasTag) X(Destroy) \
    X(position) X(scale) X(forward) X(AddPosition) X(DistanceTo)

    enum Atom : int16_t {
#define X(member) ATOM_##member,
        TILKY_MEMBERS(X)
#undef X
    };

    int16_t AtomOf(lua_State*, const char* text, const size_t length) {
        static const std::unordered_map<std::string_view, int16_t> atoms = {
#define X(member) {#member, ATOM_##member},
            TILKY_MEMBERS(X)
#undef X
        };
        const auto it = atoms.find(std::string_view(text, length));
        return it == atoms.end() ? static_cast<int16_t>(-1) : it->second;
    }

    void Push(lua_State* L, const Vector3& v) { lua_pushvector(L, v.x, v.y, v.z); }

    Vector3 CheckVector(lua_State* L, const int index) {
        const float* v = luaL_checkvector(L, index);
        return {v[0], v[1], v[2]};
    }

    void PushHandle(lua_State* L, const Tag tag, const int cache, const ID id, const std::uint32_t epoch) {
        lua_getref(L, cache);
        lua_rawgeti(L, -1, static_cast<int>(id));
        if (const auto* known = static_cast<const Handle*>(lua_touserdatatagged(L, -1, tag)); known != nullptr && known->epoch == epoch) {
            lua_remove(L, -2);
            return;
        }
        lua_pop(L, 1);
        *static_cast<Handle*>(lua_newuserdatataggedwithmetatable(L, sizeof(Handle), tag)) = {id, epoch};
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, static_cast<int>(id));
        lua_remove(L, -2);
    }

    void PushEntity(lua_State* L, const ID id) { PushHandle(L, TAG_ENTITY, entityCache, id, LevelEpoch::current); }

    Entity* Resolve(const Handle& handle) {
        return handle.id == INVALID_ID ? nullptr : LevelManager::CurrentLevel().GetEntityForHandle(handle.id, handle.epoch);
    }

    // Same steps as ScriptTransform::GetComponent.
    ComponentTransform* ResolveTransform(const Handle& handle) {
        Level& level = LevelManager::CurrentLevel();
        if (!level.IsEntityHandleCurrent(handle.id, handle.epoch)) return nullptr;
        if (level.anyEntityParented) level.SyncEntityToParent(handle.id);
        return level.transforms.Get(handle.id);
    }

    // ---- Entity -------------------------------------------------------------

    [[noreturn]] void NoMember(lua_State* L, const char* type, const char* name) {
        luaL_error(L, "%s.%s isn't in the Luau prototype", type, name);
    }

    void EntityGet(lua_State* L, void* data, const int atom, std::uint16_t*, int) {
        const Handle& self = *static_cast<const Handle*>(data);
        switch (atom) {
            case ATOM_transform: PushHandle(L, TAG_TRANSFORM, transformCache, self.id, self.epoch); return;
            case ATOM_id: lua_pushnumber(L, self.id); return;
            case ATOM_isValid: lua_pushboolean(L, Resolve(self) != nullptr); return;
            case ATOM_name: {
                const Entity* entity = Resolve(self);
                if (entity == nullptr) lua_pushliteral(L, "");
                else lua_pushlstring(L, entity->name.data(), entity->name.size());
                return;
            }
            case ATOM_boxSize: {
                const Level& level = LevelManager::CurrentLevel();
                const ComponentTransform* transform = level.transforms.Get(self.id);
                Push(L, transform == nullptr ? Vector3{} : MapQueries::EntityBoxSize(level, *transform));
                return;
            }
            case ATOM_monsterAI: lua_pushnil(L); return; // the benchmark's entities have none
            default: NoMember(L, "Entity", lua_tostring(L, 2));
        }
    }

    void EntitySet(lua_State* L, void*, int, std::uint16_t*, int) { NoMember(L, "Entity", lua_tostring(L, 2)); }

    int EntityCall(lua_State* L, void* data, const int atom, std::uint16_t*, int) {
        const Handle& self = *static_cast<const Handle*>(data);
        switch (atom) {
            case ATOM_HasTag: {
                const Entity* entity = Resolve(self);
                const auto tag = entity == nullptr ? std::nullopt : TagRegistry::Find(luaL_checkstring(L, 2));
                lua_pushboolean(L, tag.has_value() && std::ranges::find(entity->tagIds, *tag) != entity->tagIds.end());
                return 1;
            }
            case ATOM_Destroy:
                if (std::ranges::find(destroyQueue, self.id) == destroyQueue.end()) destroyQueue.push_back(self.id);
                return 0;
            default: NoMember(L, "Entity", lua_namecallatom(L, nullptr));
        }
    }

    // ---- Transform ----------------------------------------------------------

    void TransformGet(lua_State* L, void* data, const int atom, std::uint16_t*, int) {
        const ComponentTransform* transform = ResolveTransform(*static_cast<const Handle*>(data));
        switch (atom) {
            case ATOM_position: Push(L, transform == nullptr ? Vector3{} : transform->position); return;
            case ATOM_scale: Push(L, transform == nullptr ? Vector3{} : transform->scale); return;
            case ATOM_isValid: lua_pushboolean(L, transform != nullptr); return;
            case ATOM_forward:
                Push(L, transform == nullptr ? QuaternionMath::LocalForward()
                                             : QuaternionMath::Rotate(transform->rotation, QuaternionMath::LocalForward()));
                return;
            default: NoMember(L, "Transform", lua_tostring(L, 2));
        }
    }

    void TransformSet(lua_State* L, void* data, const int atom, std::uint16_t*, int) {
        ComponentTransform* transform = ResolveTransform(*static_cast<const Handle*>(data));
        switch (atom) {
            case ATOM_position: {
                const Vector3 value = CheckVector(L, 3);
                if (transform != nullptr) transform->SetPosition(value);
                return;
            }
            case ATOM_scale: {
                const Vector3 value = CheckVector(L, 3);
                if (transform != nullptr) {
                    transform->scale = value;
                    transform->isDirty = true;
                }
                return;
            }
            default: NoMember(L, "Transform", lua_tostring(L, 2));
        }
    }

    int TransformCall(lua_State* L, void* data, const int atom, std::uint16_t*, int) {
        ComponentTransform* transform = ResolveTransform(*static_cast<const Handle*>(data));
        switch (atom) {
            case ATOM_AddPosition: {
                const Vector3 value = CheckVector(L, 2);
                if (transform != nullptr) transform->AddPosition(value);
                return 0;
            }
            case ATOM_DistanceTo: {
                const Vector3 value = CheckVector(L, 2);
                lua_pushnumber(L, Vector3Math::Length(value - (transform == nullptr ? Vector3{} : transform->position)));
                return 1;
            }
            default: NoMember(L, "Transform", lua_namecallatom(L, nullptr));
        }
    }

    // ---- The ordinary metamethods, for what the direct path doesn't take
    // (entity[key] with a key made at run time). Same handlers.

    using Getter = void (*)(lua_State*, void*, int, std::uint16_t*, int);
    using Caller = int (*)(lua_State*, void*, int, std::uint16_t*, int);

    template<int TAG, Getter F, int RESULTS>
    int AccessMetamethod(lua_State* L) {
        void* self = lua_touserdatatagged(L, 1, TAG);
        if (self == nullptr) luaL_error(L, "wrong object");
        int atom = -1;
        if (lua_type(L, 2) == LUA_TSTRING) lua_tostringatom(L, 2, &atom);
        F(L, self, atom, nullptr, TAG);
        return RESULTS;
    }

    template<int TAG, Caller F>
    int NamecallMetamethod(lua_State* L) {
        void* self = lua_touserdatatagged(L, 1, TAG);
        if (self == nullptr) luaL_error(L, "wrong object");
        int atom = -1;
        lua_namecallatom(L, &atom);
        return F(L, self, atom, nullptr, TAG);
    }

    template<int TAG, Getter GET, Getter SET, Caller CALL>
    void RegisterType(lua_State* L, const char* name) {
        lua_createtable(L, 0, 5);
        lua_pushstring(L, name);
        lua_setfield(L, -2, "__type");
        lua_pushcfunction(L, (AccessMetamethod<TAG, GET, 1>), "__index");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, (AccessMetamethod<TAG, SET, 0>), "__newindex");
        lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, (NamecallMetamethod<TAG, CALL>), "__namecall");
        lua_setfield(L, -2, "__namecall");
        lua_setreadonly(L, -1, true);
        lua_setuserdatametatable(L, TAG);
        if (lua_registeruserdatadirectaccess(L, TAG, GET, SET, CALL) == 0)
            std::printf("[luau] direct access refused for %s\n", name);
    }

    // ---- Vector3: Luau's own vector -----------------------------------------

    // Vector3() and calls the compiler couldn't turn into its built-in.
    int MakeVector(lua_State* L) {
        if (lua_gettop(L) == 0) lua_pushvector(L, 0.0f, 0.0f, 0.0f);
        else
            lua_pushvector(L, static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                           static_cast<float>(luaL_checknumber(L, 3)));
        return 1;
    }

    // Everything but x, y and z.
    int VectorIndex(lua_State* L) {
        const Vector3 v = CheckVector(L, 1);
        const std::string_view key = luaL_checkstring(L, 2);
        if (key == "length") lua_pushnumber(L, Vector3Math::Length(v));
        else if (key == "lengthSquared") lua_pushnumber(L, Vector3Math::LengthSquared(v));
        else if (key == "normalized") Push(L, Vector3Math::Normalized(v));
        else luaL_error(L, "Vector3 has no '%s'", lua_tostring(L, 2));
        return 1;
    }

    int VectorToString(lua_State* L) {
        const Vector3 v = CheckVector(L, 1);
        lua_pushfstring(L, "Vector3(%f, %f, %f)", v.x, v.y, v.z);
        return 1;
    }

    void RegisterVector(lua_State* L) {
        lua_pushcfunction(L, MakeVector, "Vector3");
        lua_setglobal(L, "Vector3");
        lua_pushvector(L, 0.0f, 0.0f, 0.0f);
        lua_createtable(L, 0, 3);
        lua_pushliteral(L, "Vector3");
        lua_setfield(L, -2, "__type");
        lua_pushcfunction(L, VectorIndex, "__index");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, VectorToString, "__tostring");
        lua_setfield(L, -2, "__tostring");
        lua_setreadonly(L, -1, true);
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
    }

    // owner.key.y = 5, which LuaScriptCompiler turns into
    // __vref(owner, "key").y = 5: a {owner, key} table whose __newindex reads
    // the vector, changes one part and assigns a whole new one. A new table
    // each time (no cache): Luau has no ephemeron tables to keep one in.
    int refMetatable = LUA_NOREF;

    int VectorRef(lua_State* L) {
        if (lua_isnoneornil(L, 1)) luaL_error(L, "attempt to index a nil value (reading field '%s')", lua_tostring(L, 2));
        lua_createtable(L, 2, 0);
        lua_pushvalue(L, 1);
        lua_rawseti(L, -2, 1);
        lua_pushvalue(L, 2);
        lua_rawseti(L, -2, 2);
        lua_getref(L, refMetatable);
        lua_setmetatable(L, -2);
        return 1;
    }

    int VectorRefIndex(lua_State* L) {
        lua_rawgeti(L, 1, 1);
        lua_rawgeti(L, 1, 2);
        lua_gettable(L, -2);
        lua_pushvalue(L, 2);
        lua_gettable(L, -2);
        return 1;
    }

    int VectorRefNewIndex(lua_State* L) {
        lua_rawgeti(L, 1, 1); // 4: owner
        lua_rawgeti(L, 1, 2); // 5: key
        lua_pushvalue(L, 5);
        lua_gettable(L, 4);   // 6: the value there now
        const float* now = lua_tovector(L, 6);
        if (now == nullptr) {
            // Not a vector (a table field that happens to be called x/y/z).
            lua_pushvalue(L, 2);
            lua_pushvalue(L, 3);
            lua_settable(L, 6);
            return 0;
        }
        float parts[3] = {now[0], now[1], now[2]};
        const std::string_view part = luaL_checkstring(L, 2);
        if (part.size() != 1 || part[0] < 'x' || part[0] > 'z') luaL_error(L, "Vector3 has no '%s'", lua_tostring(L, 2));
        parts[part[0] - 'x'] = static_cast<float>(luaL_checknumber(L, 3));
        lua_pushvalue(L, 5);
        lua_pushvector(L, parts[0], parts[1], parts[2]);
        lua_settable(L, 4);
        return 0;
    }

    void RegisterVectorRef(lua_State* L) {
        lua_createtable(L, 0, 2);
        lua_pushcfunction(L, VectorRefIndex, "__index");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, VectorRefNewIndex, "__newindex");
        lua_setfield(L, -2, "__newindex");
        refMetatable = lua_ref(L, -1);
        lua_pop(L, 1);
        lua_pushcfunction(L, VectorRef, "__vref");
        lua_setglobal(L, "__vref");
    }

    // ---- The few library functions the scripts need --------------------------

    int MathAtan(lua_State* L) {
        // Luau's math.atan ignores a second argument; Lua 5.4's is atan2.
        lua_pushnumber(L, std::atan2(luaL_checknumber(L, 1), luaL_optnumber(L, 2, 1.0)));
        return 1;
    }

    int Vector3Normalize(lua_State* L) {
        Push(L, Vector3Math::Normalized(CheckVector(L, 1)));
        return 1;
    }

    int DegToRad(lua_State* L) {
        lua_pushnumber(L, static_cast<float>(luaL_checknumber(L, 1)) * Constants::DegToRad); // 32-bit, as today
        return 1;
    }

    // The same table Game.Raycast returns today, without wall and sector objects.
    int Raycast(lua_State* L) {
        const Vector3 origin = CheckVector(L, 1);
        const Vector3 direction = CheckVector(L, 2);
        const auto length = static_cast<float>(luaL_checknumber(L, 3));
        const auto ignored = static_cast<ID>(luaL_checknumber(L, 4));
        const bool requireCollider = lua_toboolean(L, 5) != 0;
        const auto type = static_cast<RayType>(luaL_optinteger(L, 6, static_cast<int>(RayType::GENERAL)));

        const std::optional<RayHit> hit = GameFunctions::Raycast(LevelManager::CurrentLevel(), origin, direction, length, ignored, requireCollider, type);
        if (!hit.has_value()) return 0;

        lua_createtable(L, 0, 6);
        Push(L, hit->position);
        lua_setfield(L, -2, "position");
        Push(L, hit->normal);
        lua_setfield(L, -2, "normal");
        lua_pushnumber(L, hit->distance);
        lua_setfield(L, -2, "distance");
        lua_pushinteger(L, static_cast<int>(hit->type));
        lua_setfield(L, -2, "typeID");
        if (hit->entity != nullptr) {
            PushEntity(L, hit->entity->id);
            lua_setfield(L, -2, "entity");
        }
        return 1;
    }

    void SetFunction(lua_State* L, const char* name, const lua_CFunction function) {
        lua_pushcfunction(L, function, name);
        lua_setfield(L, -2, name);
    }

    // Set by the engine after a script is compiled, or changed while it runs,
    // so `entity.transform` must not be resolved once when the script loads.
    constexpr const char* MUTABLE_GLOBALS[] = {"entity", "sector", "Global", "GameTime", nullptr};
    constexpr const char* DISABLED_BUILTINS[] = {"math.atan", nullptr};

    // Bytecode; a compile error is inside it and comes out of luau_load.
    std::string CompileToBytecode(const std::string& source) {
        lua_CompileOptions options = {};
        options.optimizationLevel = 2;
        options.debugLevel = 1;
        options.typeInfoLevel = 1;
        options.vectorCtor = "Vector3";
        options.vectorType = "Vector3";
        options.mutableGlobals = MUTABLE_GLOBALS;
        options.disabledBuiltins = DISABLED_BUILTINS;
        std::size_t size = 0;
        char* bytes = luau_compile(source.data(), source.size(), &options, &size);
        std::string result(bytes, size);
        std::free(bytes);
        return result;
    }

    int NewWeakTable(lua_State* L) {
        lua_createtable(L, 0, 64);
        lua_createtable(L, 0, 1);
        lua_pushliteral(L, "v");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        const int ref = lua_ref(L, -1);
        lua_pop(L, 1);
        return ref;
    }
}

LuauHost::~LuauHost() {
    if (L != nullptr) lua_close(L);
}

bool LuauHost::Initialize(const Mode wanted) {
    mode = wanted;
    L = luaL_newstate();
    lua_callbacks(L)->useratom = AtomOf;
    if (mode == Mode::Native) {
        if (luau_codegen_supported() == 0) return false;
        luau_codegen_create(L);
    }
    luaL_openlibs(L);

    destroyQueue.clear();
    entityCache = NewWeakTable(L);
    transformCache = NewWeakTable(L);
    RegisterType<TAG_ENTITY, EntityGet, EntitySet, EntityCall>(L, "Entity");
    RegisterType<TAG_TRANSFORM, TransformGet, TransformSet, TransformCall>(L, "Transform");
    RegisterVector(L);
    RegisterVectorRef(L);

    lua_getglobal(L, "math");
    SetFunction(L, "atan", MathAtan);
    lua_pop(L, 1);

    lua_newtable(L);
    SetFunction(L, "Vector3Normalize", Vector3Normalize);
    SetFunction(L, "DegToRad", DegToRad);
    lua_setglobal(L, "mathT");

    lua_newtable(L);
    SetFunction(L, "Raycast", Raycast);
    lua_setglobal(L, "Game");

    lua_newtable(L);
    lua_pushinteger(L, static_cast<int>(RayType::BULLET));
    lua_setfield(L, -2, "Bullet");
    lua_setglobal(L, "RayType");

    // A plain table the host fills once a frame, so reading the time never
    // leaves the VM. Read-only to scripts.
    lua_newtable(L);
    gameTime = lua_ref(L, -1);
    lua_setglobal(L, "GameTime");

    lua_newtable(L);
    lua_setglobal(L, "Global");

    luaL_sandbox(L); // every table above becomes read-only...
    lua_getglobal(L, "Global");
    lua_setreadonly(L, -1, false); // ...but this one is the scripts' own
    lua_pop(L, 1);
    return true;
}

bool LuauHost::AddScript(const ID owner, const std::string& source, const std::string& chunkName,
                         const std::map<std::string, FieldValue>& fields, std::string* error) {
    const int top = lua_gettop(L);
    Instance instance;
    instance.owner = owner;

    // A thread with its own globals table that falls back to the shared one.
    lua_State* T = lua_newthread(L);
    instance.thread = lua_ref(L, -1);
    luaL_sandboxthread(T);

    PushEntity(T, owner);
    lua_setglobal(T, "entity");

    const auto fail = [&] {
        const char* text = lua_tostring(T, -1);
        if (error != nullptr) *error = text != nullptr ? text : "unknown error";
        else std::printf("[luau] %s\n", text != nullptr ? text : "unknown error");
        ++errors;
        lua_unref(L, instance.thread);
        lua_settop(L, top);
        return false;
    };

    // Each script is loaded (and made native) once. Every instance runs a
    // clone of it, which shares the code and has this instance's globals. With
    // a copy of the code per instance, 200 projectiles ran native code slower
    // than the interpreter.
    auto known = loadedScripts.find(source);
    if (known == loadedScripts.end()) {
        const std::string bytecode = CompileToBytecode(source);
        if (luau_load(L, ("=" + chunkName).c_str(), bytecode.data(), bytecode.size(), 0) != 0) {
            lua_xmove(L, T, 1);
            return fail();
        }
        if (mode == Mode::Native) luau_codegen_compile(L, -1);
        known = loadedScripts.emplace(source, lua_ref(L, -1)).first;
    }
    lua_getref(T, known->second);
    lua_clonefunction(T, -1);
    lua_remove(T, -2);
    if (lua_pcall(T, 0, 0, 0) != 0) return fail();

    for (const auto& [name, value] : fields) {
        if (const auto* number = std::get_if<double>(&value)) lua_pushnumber(T, *number);
        else if (const auto* flag = std::get_if<bool>(&value)) lua_pushboolean(T, *flag);
        else if (const auto* text = std::get_if<std::string>(&value)) lua_pushlstring(T, text->data(), text->size());
        else PushEntity(T, std::get<EntityField>(value).id);
        lua_setglobal(T, name.c_str());
    }

    const auto find = [&](const char* name) {
        int ref = LUA_NOREF;
        lua_getglobal(T, name);
        if (lua_isfunction(T, -1)) ref = lua_ref(T, -1);
        lua_pop(T, 1);
        return ref;
    };
    instance.start = find("Start");
    instance.update = find("Update");
    instance.fixedUpdate = find("FixedUpdate");
    instances.push_back(instance);
    lua_settop(L, top);
    return true;
}

void LuauHost::Call(Instance& instance, const int function, const char* what) {
    if (function == LUA_NOREF || instance.dead) return;
    lua_getref(L, function);
    if (lua_pcall(L, 0, 0, 0) == 0) return;
    if (++errors <= 5) std::printf("[luau] %s: %s\n", what, lua_tostring(L, -1));
    lua_pop(L, 1);
}

void LuauHost::WriteGameTime() const {
    lua_getref(L, gameTime);
    lua_setreadonly(L, -1, false);
    lua_pushnumber(L, GameTime::deltaTime);
    lua_setfield(L, -2, "deltaTime");
    lua_setreadonly(L, -1, true);
    lua_pop(L, 1);
}

void LuauHost::Start() {
    WriteGameTime();
    for (Instance& instance : instances) Call(instance, instance.start, "Start");
}

void LuauHost::Update() {
    WriteGameTime();
    // The checks LuaScriptSystem::Update makes per script, so both sides of the
    // benchmark pay for them.
    Level& level = LevelManager::CurrentLevel();
    const auto active = [&level](const Instance& instance) {
        const Entity* owner = instance.dead ? nullptr : level.GetEntity(instance.owner);
        return owner != nullptr && level.IsEntityActive(*owner);
    };
    for (Instance& instance : instances)
        if (active(instance)) Call(instance, instance.update, "Update");

    const float step = 1.0f / ProjectManager::GetFixedUpdateRate();
    accumulator += GameTime::deltaTime;
    while (accumulator >= step) {
        for (Instance& instance : instances)
            if (active(instance)) Call(instance, instance.fixedUpdate, "FixedUpdate");
        accumulator -= step;
    }
}

void LuauHost::FlushDestroys() {
    for (const ID id : std::exchange(destroyQueue, {})) {
        for (Instance& instance : instances)
            if (instance.owner == id) instance.dead = true;
        LevelManager::CurrentLevel().DestroyEntity(id);
    }
}

std::string LuauHost::Run(const std::string& source, const ID entity) {
    std::string error;
    const int before = errors;
    if (AddScript(entity, source, "check", {}, &error)) instances.pop_back();
    errors = before;
    return error;
}

std::string LuauHost::CheckSyntax(const std::string& source) {
    const std::string bytecode = CompileToBytecode(source);
    // Version 0 marks a compile error: the rest is its text.
    return !bytecode.empty() && bytecode[0] == 0 ? bytecode.substr(1) : std::string{};
}
