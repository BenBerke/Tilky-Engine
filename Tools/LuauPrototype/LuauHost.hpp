#ifndef TILKY_LUAU_PROTOTYPE_HOST_HPP
#define TILKY_LUAU_PROTOTYPE_HOST_HPP

#include "Headers/Objects/Level.hpp"

#include <map>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

struct lua_State;

// PROTOTYPE (see README.md). Runs Tilky scripts in a Luau VM, with Entity,
// Transform and Vector3 bound straight to the engine, no sol2. Only what the
// benchmark scripts use is bound; anything else raises an error that says so.
//
// This header names no Lua type but lua_State, so a file may include it next
// to the engine's Lua 5.4 / sol2 headers.
class LuauHost {
public:
    struct EntityField { ID id; };
    using FieldValue = std::variant<double, bool, std::string, EntityField>;

    enum class Mode { Interpreter, Native };

    LuauHost() = default;
    ~LuauHost();
    LuauHost(const LuauHost&) = delete;
    LuauHost& operator=(const LuauHost&) = delete;

    // False when Native was asked for and this machine can't do it.
    bool Initialize(Mode mode);

    // `source` is LuaScriptCompiler's output. Runs the script's top level,
    // then puts `fields` over its public defaults.
    bool AddScript(ID owner, const std::string& source, const std::string& chunkName,
                   const std::map<std::string, FieldValue>& fields, std::string* error = nullptr);

    void Start();
    void Update();      // every script's Update, then FixedUpdate as often as due
    void FlushDestroys();

    // Runs one chunk on its own; "" or the error. For the semantic checks.
    std::string Run(const std::string& source, ID entity = INVALID_ID);

    // "" if Luau accepts the source, else its error.
    static std::string CheckSyntax(const std::string& source);

    [[nodiscard]] int ErrorCount() const { return errors; }

private:
    struct Instance {
        ID owner = INVALID_ID;
        int thread = -1;
        int start = -1;
        int update = -1;
        int fixedUpdate = -1;
        bool dead = false;
    };

    void Call(Instance& instance, int function, const char* what);
    void WriteGameTime() const;

    lua_State* L = nullptr;
    Mode mode = Mode::Interpreter;
    std::vector<Instance> instances;
    std::unordered_map<std::string, int> loadedScripts; // source -> the loaded chunk
    float accumulator = 0.0f;
    int gameTime = -1;
    int errors = 0;
};

#endif // TILKY_LUAU_PROTOTYPE_HOST_HPP
