#ifndef TILKY_ENGINE_LUAUBIND_HPP
#define TILKY_ENGINE_LUAUBIND_HPP

// The layer between C++ and the Luau VM that runs the game's scripts.
//
// - Vector3 is Luau's own vector: a value, never allocated, never changed in
//   place. Every other C++ type handed to scripts is a tagged userdata made
//   by state_view::new_usertype.
// - A member access is a table lookup by the name's number (its atom), called
//   straight from the VM (lua_registeruserdatadirectaccess).
// - A C++ exception thrown by a bound function becomes a script error at the
//   script's line. Arguments of the wrong type are errors that name them.
//
// Values held from C++ (object, table, protected_function, environment) are
// registry references to the main Lua thread; they must not outlive the state.

#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Headers/Math/Vector/Vector3.hpp"

namespace luau {
    // ---- Tags and small types -----------------------------------------------

    struct lua_nil_t {};
    inline constexpr lua_nil_t lua_nil{};
    struct create_t {};
    inline constexpr create_t create{};
    struct metatable_key_t {};
    inline constexpr metatable_key_t metatable_key{};

    enum class type : int {
        none = LUA_TNONE,
        lua_nil = LUA_TNIL,
        boolean = LUA_TBOOLEAN,
        lightuserdata = LUA_TLIGHTUSERDATA,
        number = LUA_TNUMBER,
        vector = LUA_TVECTOR,
        string = LUA_TSTRING,
        table = LUA_TTABLE,
        function = LUA_TFUNCTION,
        userdata = LUA_TUSERDATA,
        thread = LUA_TTHREAD,
    };

    // "number", "Vector3"... for error messages.
    std::string type_name(lua_State* L, type kind);

    enum class meta_function { index, new_index, addition, subtraction, multiplication, division, unary_minus, equal_to, to_string };
    const char* metamethod_name(meta_function function);

    class protected_function_result;
    class load_result;

    // A script error: thrown by bound functions, and what a failed call gives.
    class error : public std::runtime_error {
    public:
        explicit error(const std::string& message) : std::runtime_error(message) {}
        error(const protected_function_result& result); // NOLINT: `const error e = result;`
        error(const load_result& result);               // NOLINT
    };

    struct this_state {
        lua_State* L;
        operator lua_State*() const { return L; } // NOLINT
        [[nodiscard]] lua_State* lua_state() const { return L; }
    };

    // A nil or missing argument or field.
    template<typename T>
    class optional : public std::optional<T> {
    public:
        optional() = default;
        optional(std::nullopt_t) {}                                 // NOLINT
        optional(lua_nil_t) {}                                      // NOLINT
        optional(const T& value) : std::optional<T>(value) {}       // NOLINT
        optional(T&& value) : std::optional<T>(std::move(value)) {} // NOLINT
    };

    // What a bound function returns when it left its result on the stack itself
    // (a cached wrapper), or nil.
    struct stack_result {
        bool pushed = false;
        stack_result(lua_nil_t) {} // NOLINT
        explicit stack_result(const bool pushed) : pushed(pushed) {}
    };

    template<typename Container> struct as_table_t { Container values; };
    template<typename Container>
    as_table_t<std::decay_t<Container>> as_table(Container&& values) { return {std::forward<Container>(values)}; }

    namespace detail {
        template<typename T> inline constexpr bool is_optional = false;
        template<typename T> inline constexpr bool is_optional<std::optional<T>> = true;
        template<typename T> inline constexpr bool is_optional<optional<T>> = true;
        template<typename T> inline constexpr bool is_tuple = false;
        template<typename... T> inline constexpr bool is_tuple<std::tuple<T...>> = true;

        template<typename T>
        concept functor = requires { &std::remove_cvref_t<T>::operator(); };
        template<typename T>
        concept function_like = functor<T> || std::is_member_function_pointer_v<std::remove_cvref_t<T>> ||
                                (std::is_pointer_v<std::decay_t<T>> && std::is_function_v<std::remove_pointer_t<std::decay_t<T>>>);

        bool is_luau_exception(const std::exception& e);
        [[noreturn]] void raise(lua_State* L, const std::string& message);

        // Runs `body`, turning a C++ exception into a script error at the
        // script's line. Script errors pass through.
        template<typename Body>
        int protect(lua_State* L, Body&& body) {
            std::string message;
            try { return body(); }
            catch (const std::exception& e) {
                if (is_luau_exception(e)) throw;
                message = e.what();
            }
            raise(L, message);
        }
    }

    // ---- Usertypes ------------------------------------------------------------

    namespace detail {
        struct member {
            virtual ~member() = default;
            virtual void get(lua_State* L) = 0;            // self at 1; pushes one value
            virtual bool set(lua_State*) { return false; } // self at 1, value at 3; false if read-only
            virtual int call(lua_State*) { return -1; }    // self at 1, arguments after it; -1 if not a function
            std::string name;
        };

        struct type_data {
            int tag = 0;
            std::string name;
            std::vector<member*> by_atom;
            std::vector<std::unique_ptr<member>> members;

            // A type whose members are decided at run time (a Behaviour: the
            // other script's fields). Key at 2, value at 3. Set these before
            // new_usertype.
            void (*dynamic_get)(lua_State* L) = nullptr; // pushes one value
            void (*dynamic_set)(lua_State* L) = nullptr;

            [[nodiscard]] member* find(const int atom) const {
                return atom >= 0 && static_cast<std::size_t>(atom) < by_atom.size() ? by_atom[atom] : nullptr;
            }
            void add(const std::string& memberName, std::unique_ptr<member> value);
        };

        type_data& new_type_data();

        template<typename T>
        type_data& type_of() {
            static type_data& data = new_type_data();
            return data;
        }

        // (Re)makes the type's metatable in this state.
        void create_metatable(lua_State* L, type_data& type, const std::string& name);

        // Userdata is only 8-byte aligned; types that need more start at the
        // first aligned address inside a slightly larger block.
        template<typename T>
        inline constexpr std::size_t storage_size = alignof(T) > 8 ? sizeof(T) + alignof(T) - 8 : sizeof(T);

        template<typename T>
        T* aligned(void* block) {
            if constexpr (alignof(T) > 8) {
                const auto address = reinterpret_cast<std::uintptr_t>(block);
                return reinterpret_cast<T*>((address + alignof(T) - 1) & ~static_cast<std::uintptr_t>(alignof(T) - 1));
            }
            else return static_cast<T*>(block);
        }
    }

    // A type whose pushes go through a cache specialises this with
    // `static void push(lua_State*, const T&)`; see LuaWrapperCache.
    template<typename T> struct custom_push { static constexpr bool none = true; };

    // ---- Stack access ---------------------------------------------------------

    // push / check / get for one C++ type. `check` is strict (what is<T>() and
    // overloads ask); `accepts` is what an argument of that type takes.
    template<typename T, typename = void>
    struct stack_traits {
        static_assert(std::is_class_v<T>, "no Luau conversion for this type");

        static void push_new(lua_State* L, const T& value) {
            void* block = lua_newuserdatataggedwithmetatable(L, detail::storage_size<T>, detail::type_of<T>().tag);
            new (detail::aligned<T>(block)) T(value);
        }
        static void push(lua_State* L, const T& value) {
            if constexpr (requires { custom_push<T>::none; }) push_new(L, value);
            else custom_push<T>::push(L, value);
        }
        static bool check(lua_State* L, const int index) { return lua_userdatatag(L, index) == detail::type_of<T>().tag; }
        static bool accepts(lua_State* L, const int index) { return check(L, index); }
        static T& get(lua_State* L, const int index) { return *detail::aligned<T>(lua_touserdata(L, index)); }
        static const char* name() { return detail::type_of<T>().name.c_str(); }
    };

    template<>
    struct stack_traits<Vector3> {
        static void push(lua_State* L, const Vector3& v) { lua_pushvector(L, v.x, v.y, v.z); }
        static bool check(lua_State* L, const int index) { return lua_isvector(L, index); }
        static bool accepts(lua_State* L, const int index) { return check(L, index); }
        static Vector3 get(lua_State* L, const int index) {
            const float* v = lua_tovector(L, index);
            return v == nullptr ? Vector3{0.0f, 0.0f, 0.0f} : Vector3{v[0], v[1], v[2]};
        }
        static const char* name() { return "Vector3"; }
    };

    template<>
    struct stack_traits<bool> {
        static void push(lua_State* L, const bool value) { lua_pushboolean(L, value); }
        static bool check(lua_State* L, const int index) { return lua_isboolean(L, index); }
        // A bool left out is false.
        static bool accepts(lua_State* L, const int index) { return lua_type(L, index) <= LUA_TBOOLEAN; }
        static bool get(lua_State* L, const int index) { return lua_toboolean(L, index) != 0; }
        static const char* name() { return "boolean"; }
    };

    // Every script number is a double. It is<int>() only when it is whole; as
    // an argument it is rounded.
    template<typename T>
    struct stack_traits<T, std::enable_if_t<(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) || std::is_enum_v<T>>> {
        static void push(lua_State* L, const T value) { lua_pushnumber(L, static_cast<double>(value)); }
        static bool check(lua_State* L, const int index) {
            if (lua_type(L, index) != LUA_TNUMBER) return false;
            if constexpr (std::is_floating_point_v<T>) return true;
            else {
                const double value = lua_tonumber(L, index);
                return std::floor(value) == value;
            }
        }
        static bool accepts(lua_State* L, const int index) { return lua_type(L, index) == LUA_TNUMBER; }
        static T get(lua_State* L, const int index) {
            const double value = lua_tonumber(L, index);
            if constexpr (std::is_floating_point_v<T>) return static_cast<T>(value);
            else {
                // Out of range (or nan) would be undefined behaviour.
                if (!(value > -9.2e18 && value < 1.8446744073709550e19)) return static_cast<T>(0);
                if (value >= 9.2e18) return static_cast<T>(static_cast<std::uint64_t>(value));
                return static_cast<T>(std::llround(value));
            }
        }
        static const char* name() { return "number"; }
    };

    struct text_traits {
        static bool check(lua_State* L, const int index) { return lua_type(L, index) == LUA_TSTRING; }
        static bool accepts(lua_State* L, const int index) { return lua_isstring(L, index) != 0; } // a number is fine too
        static const char* name() { return "string"; }
        static std::string_view view(lua_State* L, const int index) {
            std::size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            return text == nullptr ? std::string_view{} : std::string_view(text, length);
        }
    };
    template<>
    struct stack_traits<std::string> : text_traits {
        static void push(lua_State* L, const std::string& value) { lua_pushlstring(L, value.data(), value.size()); }
        static std::string get(lua_State* L, const int index) { return std::string(view(L, index)); }
    };
    template<>
    struct stack_traits<std::string_view> : text_traits {
        static void push(lua_State* L, const std::string_view value) { lua_pushlstring(L, value.data(), value.size()); }
        static std::string_view get(lua_State* L, const int index) { return view(L, index); }
    };
    template<>
    struct stack_traits<const char*> : text_traits {
        static void push(lua_State* L, const char* value) { lua_pushstring(L, value); }
        static const char* get(lua_State* L, const int index) { return lua_tostring(L, index); }
    };

    template<>
    struct stack_traits<lua_nil_t> {
        static void push(lua_State* L, lua_nil_t) { lua_pushnil(L); }
        static bool check(lua_State* L, const int index) { return lua_isnoneornil(L, index); }
        static bool accepts(lua_State* L, const int index) { return check(L, index); }
        static lua_nil_t get(lua_State*, int) { return {}; }
        static const char* name() { return "nil"; }
    };

    namespace detail {
        // String literals and char* are text.
        template<typename T>
        using stored_t = std::conditional_t<std::is_array_v<std::remove_cvref_t<T>> || std::is_same_v<std::decay_t<T>, char*>,
                                            const char*, std::remove_cvref_t<T>>;
    }

    namespace stack {
        template<typename T> int push(lua_State* L, T&& value);
        template<typename T> bool check(lua_State* L, const int index) { return stack_traits<T>::check(L, index); }
        template<typename T> decltype(auto) get(lua_State* L, const int index) { return stack_traits<T>::get(L, index); }
        // A new userdata, past any cache.
        template<typename T> void push_new(lua_State* L, const T& value) { stack_traits<T>::push_new(L, value); }
    }

    template<typename T>
    struct stack_traits<T, std::enable_if_t<detail::is_optional<T>>> {
        using value_type = typename T::value_type;
        static void push(lua_State* L, const T& value) {
            if (value.has_value()) stack::push(L, *value);
            else lua_pushnil(L);
        }
        static bool check(lua_State* L, const int index) { return lua_isnoneornil(L, index) || stack_traits<value_type>::check(L, index); }
        static bool accepts(lua_State* L, const int index) { return lua_isnoneornil(L, index) || stack_traits<value_type>::accepts(L, index); }
        static T get(lua_State* L, const int index) {
            if (lua_isnoneornil(L, index) || !stack_traits<value_type>::accepts(L, index)) return T{};
            return T(value_type(stack_traits<value_type>::get(L, index)));
        }
        static const char* name() { return stack_traits<value_type>::name(); }
    };

    template<typename T>
    struct stack_traits<std::vector<T>> {
        static void push(lua_State* L, const std::vector<T>& values) {
            lua_createtable(L, static_cast<int>(values.size()), 0);
            int index = 0;
            for (const T& value : values) {
                stack::push(L, value);
                lua_rawseti(L, -2, ++index);
            }
        }
        // As an argument: a list of T. Anything else in it (or a name instead
        // of a number as a key) is a mistake, not something to skip.
        static bool check(lua_State* L, const int index) {
            if (!lua_istable(L, index)) return false;
            const int at = lua_absindex(L, index);
            lua_pushnil(L);
            while (lua_next(L, at) != 0) {
                const bool fits = lua_type(L, -2) == LUA_TNUMBER && stack_traits<T>::check(L, -1);
                lua_pop(L, fits ? 1 : 2);
                if (!fits) return false;
            }
            return true;
        }
        static bool accepts(lua_State* L, const int index) { return check(L, index); }
        static std::vector<T> get(lua_State* L, const int index) {
            std::vector<T> values;
            const int at = lua_absindex(L, index);
            values.reserve(static_cast<std::size_t>(lua_objlen(L, at)));
            lua_pushnil(L);
            while (lua_next(L, at) != 0) {
                values.push_back(stack_traits<T>::get(L, -1));
                lua_pop(L, 1);
            }
            return values;
        }
        static const char* name() {
            static const std::string text = std::string("list of ") + stack_traits<T>::name() + "s";
            return text.c_str();
        }
    };
    template<typename Container>
    struct stack_traits<as_table_t<Container>> {
        static void push(lua_State* L, const as_table_t<Container>& table) { stack_traits<Container>::push(L, table.values); }
    };

    // ---- References -------------------------------------------------------------

    class reference {
    public:
        reference() = default;
        reference(lua_nil_t) : kind(LUA_TNIL) {} // NOLINT
        // An argument that wasn't passed is nil.
        reference(lua_State* state, const int index) : L(lua_mainthread(state)), kind(std::max(lua_type(state, index), static_cast<int>(LUA_TNIL))) {
            if (kind > LUA_TNIL) ref = lua_ref(state, index);
        }
        reference(const reference& other) : L(other.L), kind(other.kind) {
            if (other.ref <= LUA_REFNIL) return;
            lua_getref(L, other.ref);
            ref = lua_ref(L, -1);
            lua_pop(L, 1);
        }
        reference(reference&& other) noexcept
            : L(other.L), ref(std::exchange(other.ref, LUA_NOREF)), kind(std::exchange(other.kind, static_cast<int>(LUA_TNONE))) {}
        reference& operator=(reference other) noexcept {
            std::swap(L, other.L);
            std::swap(ref, other.ref);
            std::swap(kind, other.kind);
            return *this;
        }
        ~reference() {
            if (ref > LUA_REFNIL) lua_unref(L, ref);
        }

        void push(lua_State* to) const {
            if (ref > LUA_REFNIL) lua_getref(to, ref);
            else lua_pushnil(to);
        }
        void push() const { push(L); }

        [[nodiscard]] bool valid() const { return kind > LUA_TNIL; }
        [[nodiscard]] type get_type() const { return static_cast<type>(kind); }
        [[nodiscard]] lua_State* lua_state() const { return L; }

        template<typename T> [[nodiscard]] bool is() const {
            if (L == nullptr) return false;
            push(L);
            const bool result = stack::check<T>(L, -1);
            lua_pop(L, 1);
            return result;
        }
        // A value of another type gives an empty T.
        template<typename T> [[nodiscard]] T as() const {
            if constexpr (std::is_base_of_v<reference, T>) return T(*this);
            else {
                if (L == nullptr) return T{};
                push(L);
                if (!stack_traits<T>::accepts(L, -1)) {
                    lua_pop(L, 1);
                    return T{};
                }
                T result = stack::get<T>(L, -1);
                lua_pop(L, 1);
                return result;
            }
        }

    protected:
        lua_State* L = nullptr;
        int ref = LUA_NOREF;
        int kind = LUA_TNONE;
    };

    class object : public reference {
    public:
        using reference::reference;
        object() = default;
        object(const reference& other) : reference(other) {}       // NOLINT
        object(reference&& other) : reference(std::move(other)) {} // NOLINT
    };

    // One field of a table, read or written when used.
    template<typename Key> class field;

    class table : public reference {
    public:
        using reference::reference;
        table() = default;
        table(lua_State* state, create_t) {
            lua_createtable(state, 0, 0);
            *static_cast<reference*>(this) = reference(state, -1);
            lua_pop(state, 1);
        }
        table(const reference& other) : reference(other) {}       // NOLINT
        table(reference&& other) : reference(std::move(other)) {} // NOLINT

        template<typename Key> auto operator[](Key&& key) const {
            return field<detail::stored_t<Key>>(*this, std::forward<Key>(key));
        }
        template<typename T, typename Key> [[nodiscard]] T get(Key&& key) const { return (*this)[std::forward<Key>(key)].template get<T>(); }
        template<typename T, typename Key> [[nodiscard]] T get_or(Key&& key, T fallback) const {
            return (*this)[std::forward<Key>(key)].template get_or<T>(std::move(fallback));
        }
        template<typename Key, typename Value> void set(Key&& key, Value&& value) const {
            (*this)[std::forward<Key>(key)] = std::forward<Value>(value);
        }
        template<typename Key, typename Value> void raw_set(Key&& key, Value&& value) const {
            push(L);
            stack::push(L, std::forward<Key>(key));
            stack::push(L, std::forward<Value>(value));
            lua_rawset(L, -3);
            lua_pop(L, 1);
        }
        template<typename Function> void set_function(const std::string& name, Function&& function) const;

        [[nodiscard]] std::size_t size() const {
            push(L);
            const int length = lua_objlen(L, -1);
            lua_pop(L, 1);
            return static_cast<std::size_t>(length);
        }
        template<typename Function> void for_each(Function&& function) const {
            push(L);
            const int at = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, at) != 0) {
                const object value(L, -1);
                lua_pop(L, 1);
                const object key(L, -1);
                function(key, value);
            }
            lua_pop(L, 1);
        }
    };

    // A script's own globals; names it doesn't have are read from `globals`.
    class environment : public table {
    public:
        using table::table;
        environment() = default;
        environment(lua_State* state, create_t, const table& globals);
    };

    class protected_function_result {
    public:
        protected_function_result(lua_State* L, const bool ok, const int count) : L(L), ok(ok) {
            values.reserve(static_cast<std::size_t>(count));
            for (int i = 0; i < count; ++i) values.emplace_back(L, i - count);
            lua_pop(L, count);
        }
        [[nodiscard]] bool valid() const { return ok; }
        [[nodiscard]] std::size_t return_count() const { return values.size(); }
        template<typename T> [[nodiscard]] T get(const std::size_t index = 0) const {
            return index < values.size() ? values[index].template as<T>() : object(lua_nil).template as<T>();
        }
        template<typename T> requires(!std::is_same_v<T, error> && !std::is_reference_v<T>)
        operator T() const { return get<T>(); } // NOLINT
        [[nodiscard]] std::string error_message() const;

    private:
        lua_State* L;
        bool ok;
        std::vector<object> values;
    };

    namespace detail {
        // The outermost call into a script that is running now, for the
        // watchdog (see state). Scripts only run on one thread.
        struct running_call {
            static inline int depth = 0;
            static inline std::atomic<std::uint64_t> id{0}; // odd while one runs
            running_call() { if (depth++ == 0) id.fetch_add(1, std::memory_order_relaxed); }
            ~running_call() { if (--depth == 0) id.fetch_add(1, std::memory_order_relaxed); }
            running_call(const running_call&) = delete;
            running_call& operator=(const running_call&) = delete;
        };
        class watchdog;
    }

    // Calls never throw: ask the result valid().
    class protected_function : public reference {
    public:
        using reference::reference;
        protected_function() = default;
        protected_function(const reference& other) : reference(other) {}       // NOLINT
        protected_function(reference&& other) : reference(std::move(other)) {} // NOLINT

        template<typename... Arguments>
        protected_function_result operator()(Arguments&&... arguments) const {
            const int base = lua_gettop(L);
            push(L);
            (stack::push(L, std::forward<Arguments>(arguments)), ...);
            return finish(base, sizeof...(Arguments));
        }
        [[nodiscard]] protected_function_result call(const std::vector<object>& arguments) const {
            const int base = lua_gettop(L);
            push(L);
            for (const object& argument : arguments) argument.push(L);
            return finish(base, static_cast<int>(arguments.size()));
        }

    private:
        [[nodiscard]] protected_function_result finish(const int base, const int count) const {
            const detail::running_call running;
            const bool ok = lua_pcall(L, count, LUA_MULTRET, 0) == LUA_OK;
            return {L, ok, lua_gettop(L) - base};
        }
    };
    using function = protected_function;

    template<typename T>
    struct stack_traits<T, std::enable_if_t<std::is_base_of_v<reference, T>>> {
        static void push(lua_State* L, const T& value) { value.push(L); }
        static bool check(lua_State* L, const int index) {
            if constexpr (std::is_base_of_v<table, T>) return lua_istable(L, index);
            else if constexpr (std::is_same_v<protected_function, T>) return lua_isfunction(L, index);
            else return true;
        }
        static bool accepts(lua_State* L, const int index) { return check(L, index); }
        static T get(lua_State* L, const int index) { return T(L, index); }
        static const char* name() {
            if constexpr (std::is_base_of_v<table, T>) return "table";
            else if constexpr (std::is_same_v<protected_function, T>) return "function";
            else return "value";
        }
    };

    class variadic_args {
    public:
        variadic_args(lua_State* L, const int first) : L(L), first(first), count(std::max(0, lua_gettop(L) - first + 1)) {}
        [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(count); }
        [[nodiscard]] lua_State* lua_state() const { return L; }
        [[nodiscard]] object operator[](const int index) const { return {L, first + index}; }
        template<typename T> [[nodiscard]] T get(const int index = 0) const { return (*this)[index].template as<T>(); }

        struct iterator {
            const variadic_args* args;
            int at;
            object operator*() const { return (*args)[at]; }
            iterator& operator++() { ++at; return *this; }
            bool operator!=(const iterator& other) const { return at != other.at; }
        };
        [[nodiscard]] iterator begin() const { return {this, 0}; }
        [[nodiscard]] iterator end() const { return {this, count}; }

    private:
        lua_State* L;
        int first;
        int count;
    };

    // ---- Calling C++ from a script ----------------------------------------------

    // Tried in order; the first whose arguments fit is called.
    template<typename... Functions> struct overload_set { std::tuple<Functions...> functions; };
    template<typename... Functions>
    overload_set<std::decay_t<Functions>...> overload(Functions&&... functions) {
        return {std::tuple<std::decay_t<Functions>...>(std::forward<Functions>(functions)...)};
    }

    struct no_setter {};
    template<typename Getter, typename Setter> struct property_t {
        Getter getter;
        Setter setter;
    };
    template<typename Getter>
    property_t<std::decay_t<Getter>, no_setter> property(Getter&& get) { return {std::forward<Getter>(get), {}}; }
    template<typename Getter, typename Setter>
    property_t<std::decay_t<Getter>, std::decay_t<Setter>> property(Getter&& get, Setter&& set) {
        return {std::forward<Getter>(get), std::forward<Setter>(set)};
    }
    template<typename Getter>
    property_t<std::decay_t<Getter>, no_setter> readonly_property(Getter&& get) { return {std::forward<Getter>(get), {}}; }

    namespace detail {
        template<typename T> inline constexpr bool is_property = false;
        template<typename G, typename S> inline constexpr bool is_property<property_t<G, S>> = true;
        template<typename T> inline constexpr bool is_overload = false;
        template<typename... F> inline constexpr bool is_overload<overload_set<F...>> = true;

        template<typename R, typename... A> struct signature { static constexpr std::size_t arity = sizeof...(A); };

        // `type` takes a member function's object first; `functor_type` is for
        // a lambda's operator(), whose object isn't an argument.
        template<typename F> struct signature_of;
        template<typename R, typename... A> struct signature_of<R (*)(A...)> { using type = signature<R, A...>; };
        template<typename R, typename... A> struct signature_of<R (*)(A...) noexcept> { using type = signature<R, A...>; };
#define TILKY_LUAU_MEMBER(QUALIFIERS, OBJECT)                              \
        template<typename R, typename C, typename... A>                    \
        struct signature_of<R (C::*)(A...) QUALIFIERS> {                   \
            using type = signature<R, OBJECT, A...>;                       \
            using functor_type = signature<R, A...>;                       \
        };
        TILKY_LUAU_MEMBER(, C&)
        TILKY_LUAU_MEMBER(const, const C&)
        TILKY_LUAU_MEMBER(noexcept, C&)
        TILKY_LUAU_MEMBER(const noexcept, const C&)
#undef TILKY_LUAU_MEMBER

        template<typename F> struct pick_signature { using type = typename signature_of<F>::type; };
        template<functor F> struct pick_signature<F> { using type = typename signature_of<decltype(&F::operator())>::functor_type; };
        template<typename F> using signature_t = typename pick_signature<F>::type;

        // Parameters that aren't one script argument.
        template<typename T> inline constexpr bool is_context = std::is_same_v<std::remove_cvref_t<T>, this_state>;
        template<typename T> inline constexpr bool is_rest = std::is_same_v<std::remove_cvref_t<T>, variadic_args>;

        template<typename T>
        struct argument {
            using traits = stack_traits<std::remove_cvref_t<T>>;
            using type = decltype(traits::get(std::declval<lua_State*>(), 0));
            static type get(lua_State* L, const int index) {
                if (!traits::accepts(L, index)) luaL_typeerrorL(L, index, traits::name());
                return traits::get(L, index);
            }
        };
        template<typename T> requires is_context<T>
        struct argument<T> {
            using type = this_state;
            static type get(lua_State* L, int) { return {L}; }
        };
        template<typename T> requires is_rest<T>
        struct argument<T> {
            using type = variadic_args;
            static type get(lua_State* L, const int index) { return {L, index}; }
        };

        // Stack index of script argument `n` (from 0). A setter's are self at
        // 1 and the value at 3, with the key between them.
        template<bool SETTER>
        constexpr int slot(const int n) { return n == 0 ? 1 : n + 1 + (SETTER ? 1 : 0); }

        template<typename... A>
        constexpr int script_arguments_before(const std::size_t position) {
            constexpr std::array<bool, sizeof...(A) + 1> counts = {!is_context<A>..., false};
            int before = 0;
            for (std::size_t i = 0; i < position; ++i) before += counts[i] ? 1 : 0;
            return before;
        }

        template<typename R>
        int push_result(lua_State* L, R&& value) {
            using V = std::remove_cvref_t<R>;
            if constexpr (std::is_same_v<V, stack_result>) {
                if (!value.pushed) lua_pushnil(L);
                return 1;
            }
            else if constexpr (is_tuple<V>) {
                std::apply([L](const auto&... part) { (stack::push(L, part), ...); }, value);
                return static_cast<int>(std::tuple_size_v<V>);
            }
            else {
                stack::push(L, std::forward<R>(value));
                return 1;
            }
        }

        template<bool SETTER, typename F, typename R, typename... A, std::size_t... I>
        int invoke_with(lua_State* L, F& function, signature<R, A...>, std::index_sequence<I...>) {
            // Braces: evaluated left to right, so the first bad argument is reported.
            std::tuple<typename argument<A>::type...> values{argument<A>::get(L, slot<SETTER>(script_arguments_before<A...>(I)))...};
            if constexpr (std::is_void_v<R>) {
                std::invoke(function, std::get<I>(values)...);
                return 0;
            }
            else return push_result(L, std::invoke(function, std::get<I>(values)...));
        }

        template<typename T>
        bool argument_fits(lua_State* L, const int index, const int given) {
            using V = std::remove_cvref_t<T>;
            if constexpr (is_context<T> || is_rest<T>) return true;
            else if (index > given) return is_optional<V> || std::is_same_v<V, object>;
            else return stack_traits<V>::check(L, index);
        }

        template<bool SETTER, typename R, typename... A, std::size_t... I>
        bool fits(lua_State* L, signature<R, A...>, std::index_sequence<I...>) {
            const int given = lua_gettop(L);
            if (!SETTER && !(is_rest<A> || ...) && given > script_arguments_before<A...>(sizeof...(A))) return false;
            return (argument_fits<A>(L, slot<SETTER>(script_arguments_before<A...>(I)), given) && ...);
        }

        template<bool SETTER, typename F>
        int invoke(lua_State* L, F& function) {
            if constexpr (is_overload<F>) {
                int results = -1;
                const auto attempt = [&](auto& candidate) {
                    using S = signature_t<std::remove_cvref_t<decltype(candidate)>>;
                    if (!fits<SETTER>(L, S{}, std::make_index_sequence<S::arity>{})) return false;
                    results = invoke<SETTER>(L, candidate);
                    return true;
                };
                const bool called = std::apply([&](auto&... candidates) { return (attempt(candidates) || ...); }, function.functions);
                if (!called) throw error("no version of this function takes these arguments");
                return results;
            }
            else {
                using S = signature_t<F>;
                return invoke_with<SETTER>(L, function, S{}, std::make_index_sequence<S::arity>{});
            }
        }

        template<typename F>
        inline constexpr bool is_stateless = std::is_empty_v<F> && std::is_default_constructible_v<F>;

        template<typename F>
        int closure(lua_State* L) {
            return protect(L, [L] {
                if constexpr (is_stateless<F>) {
                    F function{};
                    return invoke<false>(L, function);
                }
                else return invoke<false>(L, *aligned<F>(lua_touserdata(L, lua_upvalueindex(1))));
            });
        }

        template<typename F>
        void push_closure(lua_State* L, F function, const char* name) {
            if constexpr (is_stateless<F>) lua_pushcclosurek(L, closure<F>, name, 0, nullptr);
            else {
                void* block = lua_newuserdatadtor(L, storage_size<F>, [](lua_State*, void* data) { aligned<F>(data)->~F(); });
                new (aligned<F>(block)) F(std::move(function));
                lua_pushcclosurek(L, closure<F>, name, 1, nullptr);
            }
        }

        int call_member(lua_State* L); // upvalue 1: the member

        template<typename F>
        struct method final : member {
            F function;
            explicit method(F function) : function(std::move(function)) {}
            // entity.HasTag without a call: the function itself.
            void get(lua_State* L) override {
                lua_pushlightuserdata(L, static_cast<member*>(this));
                lua_pushcclosurek(L, call_member, name.c_str(), 1, nullptr);
            }
            int call(lua_State* L) override { return invoke<false>(L, function); }
        };

        template<typename G, typename S>
        struct accessor final : member {
            G getter;
            S setter;
            explicit accessor(property_t<G, S> property) : getter(std::move(property.getter)), setter(std::move(property.setter)) {}
            void get(lua_State* L) override { invoke<false>(L, getter); }
            bool set(lua_State* L) override {
                if constexpr (std::is_same_v<S, no_setter>) return false;
                else {
                    invoke<true>(L, setter);
                    return true;
                }
            }
        };

        template<typename T, typename V>
        struct data_member final : member {
            V T::* pointer;
            explicit data_member(V T::* pointer) : pointer(pointer) {}
            void get(lua_State* L) override { stack::push(L, argument<T>::get(L, 1).*pointer); }
            bool set(lua_State* L) override {
                argument<T>::get(L, 1).*pointer = argument<V>::get(L, 3);
                return true;
            }
        };

        template<typename G, typename S>
        std::unique_ptr<member> make_member(property_t<G, S> property) { return std::make_unique<accessor<G, S>>(std::move(property)); }
        template<typename T, typename V> requires(!std::is_function_v<V>)
        std::unique_ptr<member> make_member(V T::* pointer) { return std::make_unique<data_member<T, V>>(pointer); }
        template<typename F> requires(function_like<F> || is_overload<F>)
        std::unique_ptr<member> make_member(F function) { return std::make_unique<method<F>>(std::move(function)); }
    }

    namespace stack {
        template<typename T>
        int push(lua_State* L, T&& value) {
            using V = std::remove_cvref_t<T>;
            if constexpr (detail::is_overload<V> || detail::function_like<V>) detail::push_closure<std::decay_t<T>>(L, std::forward<T>(value), nullptr);
            else stack_traits<detail::stored_t<T>>::push(L, value);
            return 1;
        }
    }

    template<typename Function>
    void table::set_function(const std::string& name, Function&& function) const {
        push(L);
        detail::push_closure<std::decay_t<Function>>(L, std::forward<Function>(function), name.c_str());
        lua_setfield(L, -2, name.c_str());
        lua_pop(L, 1);
    }

    template<typename Key>
    class field {
    public:
        field(table owner, Key key) : owner(std::move(owner)), key(std::move(key)) {}
        field(const field&) = default;

        template<typename Value> requires(!std::is_same_v<std::remove_cvref_t<Value>, field>)
        const field& operator=(Value&& value) const { // NOLINT: writes the table
            lua_State* L = owner.lua_state();
            owner.push(L);
            if constexpr (std::is_same_v<Key, metatable_key_t>) {
                stack::push(L, std::forward<Value>(value));
                lua_setmetatable(L, -2);
            }
            else {
                push_key(L);
                stack::push(L, std::forward<Value>(value));
                lua_settable(L, -3);
            }
            lua_pop(L, 1);
            return *this;
        }
        const field& operator=(const field& other) const { return *this = other.read(); } // NOLINT

        template<typename T> requires(!std::is_reference_v<T>)
        operator T() const { return get<T>(); } // NOLINT
        template<typename T> [[nodiscard]] T get() const { return read().template as<T>(); }
        template<typename T> [[nodiscard]] bool is() const { return read().template is<T>(); }
        template<typename T> [[nodiscard]] T get_or(T fallback) const {
            const object value = read();
            return value.is<T>() ? value.as<T>() : fallback;
        }
        [[nodiscard]] type get_type() const { return read().get_type(); }
        [[nodiscard]] bool valid() const { return read().valid(); }
        template<typename Next> auto operator[](Next&& next) const { return table(read())[std::forward<Next>(next)]; }

        [[nodiscard]] object read() const {
            lua_State* L = owner.lua_state();
            owner.push(L);
            push_key(L);
            lua_gettable(L, -2);
            object value(L, -1);
            lua_pop(L, 2);
            return value;
        }

    private:
        table owner;
        Key key;

        void push_key(lua_State* L) const {
            if constexpr (std::is_same_v<Key, meta_function>) lua_pushstring(L, metamethod_name(key));
            else stack::push(L, key);
        }
    };

    template<typename Key>
    struct stack_traits<field<Key>> {
        static void push(lua_State* L, const field<Key>& value) { value.read().push(L); }
    };

    template<typename T>
    class usertype {
    public:
        explicit usertype(lua_State* L) : L(L) {}

        struct slot {
            lua_State* L;
            std::string name;
            template<typename V> void operator=(V&& value) const { usertype(L).set(name, std::forward<V>(value)); } // NOLINT
        };
        slot operator[](std::string name) const { return {L, std::move(name)}; }

        template<typename V> void set(const std::string& name, V&& value) const {
            detail::type_of<T>().add(name, detail::make_member(std::forward<V>(value)));
        }
        template<typename V> void set(const meta_function function, V&& value) const {
            lua_getuserdatametatable(L, detail::type_of<T>().tag);
            detail::push_closure<std::decay_t<V>>(L, std::forward<V>(value), metamethod_name(function));
            lua_setfield(L, -2, metamethod_name(function));
            lua_pop(L, 1);
        }

    private:
        lua_State* L;
    };

    // ---- The state ----------------------------------------------------------------

    class load_result {
    public:
        load_result(protected_function function, std::string message) : function(std::move(function)), message(std::move(message)) {}
        [[nodiscard]] bool valid() const { return function.valid(); }
        template<typename T> [[nodiscard]] T get() const { return T(function); }
        [[nodiscard]] const std::string& error_message() const { return message; }

    private:
        protected_function function;
        std::string message;
    };

    class state_view {
    public:
        state_view(lua_State* L) : L(L) {}                 // NOLINT
        state_view(const this_state state) : L(state.L) {} // NOLINT

        [[nodiscard]] lua_State* lua_state() const { return L; }
        operator lua_State*() const { return L; } // NOLINT
        [[nodiscard]] table globals() const { return {L, LUA_GLOBALSINDEX}; }
        [[nodiscard]] table create_table(const int listSize = 0, const int fieldCount = 0) const {
            lua_createtable(L, listSize, fieldCount);
            table result(L, -1);
            lua_pop(L, 1);
            return result;
        }
        template<typename... KeysAndValues>
        table create_named_table(const std::string& name, KeysAndValues&&... pairs) const {
            table result(L, create);
            set_pairs(result, std::forward<KeysAndValues>(pairs)...);
            globals()[name] = result;
            return result;
        }
        // A global table of name, value pairs.
        template<typename... NamesAndValues>
        table new_enum(const std::string& name, NamesAndValues&&... pairs) const {
            return create_named_table(name, std::forward<NamesAndValues>(pairs)...);
        }
        template<typename Key> auto operator[](Key&& key) const { return globals()[std::forward<Key>(key)]; }
        template<typename Function> void set_function(const std::string& name, Function&& function) const {
            globals().set_function(name, std::forward<Function>(function));
        }

        // `name`, then pairs of a member name (or meta_function) and what it is:
        // a function, an overload, a property or a pointer to a data member.
        template<typename T, typename... Members>
        usertype<T> new_usertype(const std::string& name, Members&&... members) const {
            detail::type_data& type = detail::type_of<T>();
            detail::create_metatable(L, type, name);
            if constexpr (!std::is_trivially_destructible_v<T>)
                lua_setuserdatadtor(L, type.tag, [](lua_State*, void* data) { detail::aligned<T>(data)->~T(); });
            const usertype<T> result(L);
            set_pairs(result, std::forward<Members>(members)...);
            return result;
        }

        // Compiles and runs engine code; throws if it fails.
        protected_function_result safe_script(const std::string& source, const std::string& chunkName) const;

    protected:
        lua_State* L;

    private:
        template<typename Target> static void set_pairs(const Target&) {}
        template<typename Target, typename Key, typename Value, typename... Rest>
        static void set_pairs(const Target& target, Key&& key, Value&& value, Rest&&... rest) {
            if constexpr (std::is_same_v<std::decay_t<Key>, meta_function>) target.set(key, std::forward<Value>(value));
            else target.set(std::string(key), std::forward<Value>(value));
            set_pairs(target, std::forward<Rest>(rest)...);
        }
    };

    class state : public state_view {
    public:
        state();
        ~state();
        state(const state&) = delete;
        state& operator=(const state&) = delete;
        state& operator=(state&& other) noexcept;

        // The libraries scripts get: base (without anything that loads code),
        // math, string, table, bit32 and utf8. From then on a script that
        // runs for 10 seconds without returning is stopped with an error.
        void open_libraries();

        // Makes the globals and every table in them read-only, except `open`.
        // Call once everything the engine offers is registered.
        void sandbox(const table& open) const;

    private:
        std::unique_ptr<detail::watchdog> guard;
    };

    template<typename T>
    object make_object(const state_view lua, T&& value) {
        lua_State* L = lua.lua_state();
        stack::push(L, std::forward<T>(value));
        object result(L, -1);
        lua_pop(L, 1);
        return result;
    }

    // ---- Compiling and loading -------------------------------------------------------

    // Bytecode for `source`. Names in `liveGlobals` are looked up whenever they
    // are used; any other global path (Component.Sprite, math.floor) is resolved
    // once, when the script loads. The engine's own live names are always in.
    // A source error is inside the bytecode, and comes out of `load`.
    std::string compile(const std::string& source, const std::vector<std::string>& liveGlobals = {});

    // "" or the source error, "line: message".
    std::string syntax_error(const std::string& source);

    // Loads bytecode. `chunkName` as in errors, e.g. "Scripts/Foo.lua".
    // A script that starts with --!native is turned into machine code.
    load_result load(lua_State* L, const std::string& bytecode, const std::string& chunkName);

    // The same code with globals of its own: cheap, so a script is loaded once
    // and every copy of it runs one of these.
    protected_function instantiate(const protected_function& script, const environment& environment);

    // The identity of upvalue `index` of the function at `function`: equal for
    // two functions that share one variable. nullptr when the function holds its
    // own copy, which Luau makes of locals that are never assigned again.
    const void* shared_upvalue(lua_State* L, int function, int index);

    // The name of a script function's first parameter; "" without one.
    std::string first_parameter(const protected_function& function);
}

#endif // TILKY_ENGINE_LUAUBIND_HPP
