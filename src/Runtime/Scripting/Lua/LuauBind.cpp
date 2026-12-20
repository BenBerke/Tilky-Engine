#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include <luacode.h>
#include <Luau/CodeGen.h>

// Luau's own structures, for shared_upvalue and first_parameter. It is pinned
// (External/luau), and a change in them stops this from compiling.
#include <lobject.h>
#include <lstate.h>
#include <lapi.h>
#include <lfunc.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <typeinfo>
#include <unordered_map>

namespace luau {
    std::string type_name(lua_State* L, const type kind) {
        if (kind == type::none) return "no value";
        return kind == type::vector ? "Vector3" : lua_typename(L, static_cast<int>(kind));
    }

    const char* metamethod_name(const meta_function function) {
        switch (function) {
            case meta_function::index: return "__index";
            case meta_function::new_index: return "__newindex";
            case meta_function::addition: return "__add";
            case meta_function::subtraction: return "__sub";
            case meta_function::multiplication: return "__mul";
            case meta_function::division: return "__div";
            case meta_function::unary_minus: return "__unm";
            case meta_function::equal_to: return "__eq";
            case meta_function::to_string: return "__tostring";
        }
        return "";
    }

    error::error(const protected_function_result& result) : std::runtime_error(result.error_message()) {}
    error::error(const load_result& result) : std::runtime_error(result.error_message()) {}

    std::string protected_function_result::error_message() const {
        if (values.empty()) return "unknown error";
        const object& value = values[0];
        // Not luaL_tolstring: a __tostring could raise, outside any call.
        if (value.get_type() == type::string || value.get_type() == type::number) return value.as<std::string>();
        return "error object is a " + type_name(L, value.get_type()) + " value";
    }

    environment::environment(lua_State* state, create_t, const table& globals) {
        lua_createtable(state, 0, 16);
        lua_createtable(state, 0, 1);
        globals.push(state);
        lua_setfield(state, -2, "__index");
        lua_setreadonly(state, -1, true);
        lua_setmetatable(state, -2);
        // The VM's fast paths need to know nothing replaced the built-ins.
        // The globals are read-only (state::sandbox), so nothing can.
        lua_setsafeenv(state, -1, true);
        *static_cast<reference*>(this) = reference(state, -1);
        lua_pop(state, 1);
    }

    namespace detail {
        // Luau's exceptions are private to it. Only asked while an error is
        // already being handled.
        bool is_luau_exception(const std::exception& e) { return std::strstr(typeid(e).name(), "lua_exception") != nullptr; }

        void raise(lua_State* L, const std::string& message) {
            // The line of the script's code, past any engine function in between
            // (__vref sets properties itself).
            lua_Debug at;
            int level = 1;
            while (level < 4 && lua_getinfo(L, level, "l", &at) != 0 && at.currentline <= 0) ++level;
            luaL_where(L, level);
            lua_pushlstring(L, message.data(), message.size());
            lua_concat(L, 2);
            lua_error(L);
        }

        namespace {
            // A deque: type_of keeps references. Types live as long as the
            // program; each state makes its own metatables for them.
            std::deque<type_data>& types() {
                static std::deque<type_data> all(1); // tag 0 is plain userdata
                return all;
            }
            type_data& type_at(const int tag) { return types()[static_cast<std::size_t>(tag)]; }

            struct name_hash {
                using is_transparent = void;
                std::size_t operator()(const std::string_view name) const { return std::hash<std::string_view>{}(name); }
            };

            // The number of a name. Luau keeps 15 bits of it; the engine's names
            // are numbered when they're registered, before any script's.
            int atom_of(const std::string_view name) {
                static std::unordered_map<std::string, int, name_hash, std::equal_to<>> atoms;
                if (const auto it = atoms.find(name); it != atoms.end()) return it->second;
                if (atoms.size() >= 32767) return -1;
                return atoms.emplace(std::string(name), static_cast<int>(atoms.size())).first->second;
            }

            int16_t assign_atom(lua_State*, const char* text, const size_t length) {
                return static_cast<int16_t>(atom_of({text, length}));
            }

            void get_member(lua_State* L, const type_data& type, const int atom) {
                member* found = type.find(atom);
                if (type.dynamic_get == nullptr && found == nullptr) {
                    lua_pushnil(L);
                    return;
                }
                protect(L, [&] {
                    if (type.dynamic_get != nullptr) type.dynamic_get(L);
                    else found->get(L);
                    return 1;
                });
            }

            void set_member(lua_State* L, const type_data& type, const int atom) {
                member* found = type.find(atom);
                const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
                if (type.dynamic_set == nullptr && found == nullptr) raise(L, type.name + " has no '" + key + "'");

                bool written = true;
                protect(L, [&] {
                    if (type.dynamic_set != nullptr) type.dynamic_set(L);
                    else written = found->set(L);
                    return 0;
                });
                if (!written) raise(L, type.name + "." + key + " is read-only");
            }

            int call_method(lua_State* L, const type_data& type, const int atom) {
                member* found = type.find(atom);
                const int results = found == nullptr ? -1 : protect(L, [&] { return found->call(L); });
                if (results < 0) luaL_error(L, "%s has no function '%s'", type.name.c_str(), lua_namecallatom(L, nullptr));
                return results;
            }

            // The VM's way in, for names written in a script...
            void direct_get(lua_State* L, void*, const int atom, std::uint16_t*, const int tag) { get_member(L, type_at(tag), atom); }
            void direct_set(lua_State* L, void*, const int atom, std::uint16_t*, const int tag) { set_member(L, type_at(tag), atom); }
            int direct_call(lua_State* L, void*, const int atom, std::uint16_t*, const int tag) { return call_method(L, type_at(tag), atom); }

            // ...and the same through the metatable, for names made at run time.
            const type_data& self_type(lua_State* L) {
                const int tag = lua_userdatatag(L, 1);
                if (tag <= 0) luaL_error(L, "wrong object");
                return type_at(tag);
            }
            int key_atom(lua_State* L) {
                int atom = -1;
                if (lua_type(L, 2) == LUA_TSTRING) lua_tostringatom(L, 2, &atom);
                return atom;
            }
            int index_metamethod(lua_State* L) {
                get_member(L, self_type(L), key_atom(L));
                return 1;
            }
            int newindex_metamethod(lua_State* L) {
                set_member(L, self_type(L), key_atom(L));
                return 0;
            }
            int namecall_metamethod(lua_State* L) {
                int atom = -1;
                lua_namecallatom(L, &atom);
                return call_method(L, self_type(L), atom);
            }
        }

        type_data& new_type_data() {
            type_data& type = types().emplace_back();
            type.tag = static_cast<int>(types().size()) - 1;
            if (type.tag >= LUA_UTAG_LIMIT) throw std::logic_error("too many script types for Luau's userdata tags");
            return type;
        }

        void type_data::add(const std::string& memberName, std::unique_ptr<member> value) {
            const int atom = atom_of(memberName);
            if (atom < 0) throw std::logic_error("too many script names");
            if (static_cast<std::size_t>(atom) >= by_atom.size()) by_atom.resize(static_cast<std::size_t>(atom) + 1, nullptr);
            value->name = memberName;
            by_atom[atom] = value.get();
            members.push_back(std::move(value));
        }

        void create_metatable(lua_State* L, type_data& type, const std::string& name) {
            type.name = name;
            type.members.clear();
            type.by_atom.clear();

            lua_createtable(L, 0, 12);
            lua_pushlstring(L, name.data(), name.size());
            lua_setfield(L, -2, "__type"); // typeof() and error messages
            lua_pushcfunction(L, index_metamethod, "__index");
            lua_setfield(L, -2, "__index");
            lua_pushcfunction(L, newindex_metamethod, "__newindex");
            lua_setfield(L, -2, "__newindex");
            // Without __namecall `behaviour:Fn()` reads Fn and calls it, which
            // is what a type with members of its own needs.
            const bool dynamic = type.dynamic_get != nullptr;
            if (!dynamic) {
                lua_pushcfunction(L, namecall_metamethod, "__namecall");
                lua_setfield(L, -2, "__namecall");
            }
            lua_setuserdatametatable(L, type.tag);
            if (!dynamic) lua_registeruserdatadirectaccess(L, type.tag, direct_get, direct_set, direct_call);
        }

        int call_member(lua_State* L) {
            auto* found = static_cast<member*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
            return protect(L, [&] { return found->call(L); });
        }
    }

    // ---- The watchdog ------------------------------------------------------------------

    namespace detail {
        // Its own thread looks twice a second whether one call into the scripts
        // has been running all along. If so it sets Luau's interrupt, the one
        // callback that may be set from another thread, and the script's next
        // loop or call raises an error. Costs running scripts nothing.
        class watchdog {
        public:
            explicit watchdog(lua_State* L) : callbacks(lua_callbacks(L)), thread([this] { Run(); }) {}
            ~watchdog() {
                {
                    const std::lock_guard lock(mutex);
                    stopping = true;
                }
                wake.notify_all();
                thread.join();
            }

        private:
            static constexpr std::chrono::seconds LIMIT{10};
            static inline std::atomic<std::uint64_t> overdue{0};

            lua_Callbacks* callbacks;
            std::mutex mutex;
            std::condition_variable wake;
            bool stopping = false;
            std::thread thread; // last: it uses the others

            static void Interrupt(lua_State* L, const int gc) {
                if (gc >= 0) return; // the collector, not the script
                lua_callbacks(L)->interrupt = nullptr;
                if (running_call::id.load(std::memory_order_relaxed) != overdue.load()) return; // returned just in time
                luaL_where(L, 0); // the script itself: an interrupt is no function call of its own
                lua_pushfstring(L, "stopped: it ran for more than %d seconds without finishing. Is there a loop that never ends?",
                                static_cast<int>(LIMIT.count()));
                lua_concat(L, 2);
                lua_error(L);
            }

            void Run() {
                std::uint64_t seen = 0;
                auto since = std::chrono::steady_clock::now();
                std::unique_lock lock(mutex);
                while (!wake.wait_for(lock, std::chrono::milliseconds(500), [this] { return stopping; })) {
                    const std::uint64_t call = running_call::id.load(std::memory_order_relaxed);
                    const auto now = std::chrono::steady_clock::now();
                    if (call != seen || call % 2 == 0) {
                        seen = call;
                        since = now;
                    }
                    else if (now - since > LIMIT) {
                        overdue = call;
                        callbacks->interrupt = Interrupt;
                    }
                }
            }
        };
    }

    // ---- The state -------------------------------------------------------------------

    namespace {
        void open_library(lua_State* L, const lua_CFunction open, const char* name) {
            lua_pushcfunction(L, open, name);
            lua_pushstring(L, name);
            lua_call(L, 1, 0);
        }

        // math.atan(y, x) is atan2, as in Lua 5.4. Luau's own ignores x.
        int math_atan(lua_State* L) {
            lua_pushnumber(L, std::atan2(luaL_checknumber(L, 1), luaL_optnumber(L, 2, 1.0)));
            return 1;
        }
    }

    state::state() : state_view(luaL_newstate()) {
        lua_callbacks(L)->useratom = detail::assign_atom;
        if (Luau::CodeGen::isSupported()) Luau::CodeGen::create(L);
    }

    state::~state() {
        guard.reset(); // it writes to the Lua state
        if (L != nullptr) lua_close(L);
    }

    state& state::operator=(state&& other) noexcept {
        std::swap(L, other.L);
        std::swap(guard, other.guard);
        return *this;
    }

    void state::open_libraries() {
        open_library(L, luaopen_base, "");
        open_library(L, luaopen_math, LUA_MATHLIBNAME);
        open_library(L, luaopen_string, LUA_STRLIBNAME);
        open_library(L, luaopen_table, LUA_TABLIBNAME);
        open_library(L, luaopen_bit32, LUA_BITLIBNAME);
        open_library(L, luaopen_utf8, LUA_UTF8LIBNAME);

        // These would switch the fast paths off for a whole script, and scripts
        // have no use for them: each has its own globals already.
        for (const char* name : {"getfenv", "setfenv", "newproxy"}) {
            lua_pushnil(L);
            lua_setglobal(L, name);
        }
        lua_getglobal(L, "math");
        lua_pushcfunction(L, math_atan, "atan");
        lua_setfield(L, -2, "atan");
        lua_pop(L, 1);

        guard = std::make_unique<detail::watchdog>(L);
    }

    void state::sandbox(const table& open) const {
        luaL_sandbox(L);
        open.push(L);
        lua_setreadonly(L, -1, false);
        lua_pop(L, 1);
    }

    // ---- Compiling and loading ----------------------------------------------------------

    std::string compile(const std::string& source, const std::vector<std::string>& liveGlobals) {
        // Set per script or per frame, or tables with fields that are read
        // through a function (Game.levelName).
        std::vector<const char*> live = {
            "entity", "sector", "Global", "_G",
            "Invoke", "InvokeReal", "InvokeFrame", "InvokeRepeating", "CancelInvoke", "IsInvoking",
            "Game", "GameTime", "Cursor", "Renderer", "Input", "Music", "Audio", "UI", "World", "Saving", "Debug",
        };
        for (const std::string& name : liveGlobals) live.push_back(name.c_str());
        live.push_back(nullptr);
        static constexpr const char* disabled[] = {"math.atan", nullptr}; // ours, above

        lua_CompileOptions options = {};
        options.optimizationLevel = 2;
        options.debugLevel = 2; // local names: saved games find a script's locals by them
        options.vectorCtor = "Vector3";
        options.vectorType = "Vector3";
        options.mutableGlobals = live.data();
        options.disabledBuiltins = disabled;

        std::size_t size = 0;
        char* bytes = luau_compile(source.data(), source.size(), &options, &size);
        std::string bytecode(bytes, size);
        std::free(bytes);
        return bytecode;
    }

    std::string syntax_error(const std::string& source) {
        const std::string bytecode = compile(source);
        if (bytecode.empty() || bytecode[0] != 0) return {}; // version 0 marks an error
        return bytecode.substr(bytecode.size() > 1 && bytecode[1] == ':' ? 2 : 1);
    }

    load_result load(lua_State* L, const std::string& bytecode, const std::string& chunkName) {
        const int top = lua_gettop(L);
        if (luau_load(L, ("=" + chunkName).c_str(), bytecode.data(), bytecode.size(), 0) != 0) {
            const char* text = lua_tostring(L, -1);
            std::string message = text != nullptr ? text : "could not be loaded";
            lua_settop(L, top);
            return {protected_function{}, std::move(message)};
        }
        if (Luau::CodeGen::isSupported()) Luau::CodeGen::compile(L, -1, Luau::CodeGen::CodeGen_OnlyNativeModules);
        protected_function function(L, -1);
        lua_settop(L, top);
        return {std::move(function), {}};
    }

    protected_function instantiate(const protected_function& script, const environment& environment) {
        lua_State* L = script.lua_state();
        script.push(L);
        lua_clonefunction(L, -1);
        environment.push(L);
        lua_setfenv(L, -2);
        protected_function result(L, -1);
        lua_pop(L, 2);
        return result;
    }

    protected_function_result state_view::safe_script(const std::string& source, const std::string& chunkName) const {
        const load_result loaded = luau::load(L, compile(source), chunkName);
        if (!loaded.valid()) throw error(loaded);
        protected_function_result result = loaded.get<protected_function>()();
        if (!result.valid()) throw error(result);
        return result;
    }

    const void* shared_upvalue(lua_State* L, const int function, const int index) {
        const TValue* value = luaA_toobject(L, function);
        if (value == nullptr || !ttisfunction(value)) return nullptr;
        const Closure* closure = clvalue(value);
        if (closure->isC || index < 1 || index > closure->nupvalues) return nullptr;
        const TValue* slot = &closure->l.uprefs[index - 1];
        return ttisupval(slot) ? static_cast<const void*>(upvalue(slot)) : nullptr;
    }

    std::string first_parameter(const protected_function& function) {
        if (!function.valid()) return {};
        lua_State* L = function.lua_state();
        function.push(L);
        const Closure* closure = clvalue(luaA_toobject(L, -1));
        lua_pop(L, 1); // still referenced
        if (closure->isC || closure->l.p->numparams == 0) return {};
        const LocVar* local = luaF_findlocal(closure->l.p, 0, 0);
        return local != nullptr ? getstr(local->varname) : "";
    }
}
