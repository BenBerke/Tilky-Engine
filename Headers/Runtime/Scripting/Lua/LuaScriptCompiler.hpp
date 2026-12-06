#ifndef TILKY_ENGINE_LUASCRIPTCOMPILER_HPP
#define TILKY_ENGINE_LUASCRIPTCOMPILER_HPP

#include "Headers/Objects/ScriptPublicType.hpp"

#include <string>
#include <string_view>
#include <vector>

// Turns a Tilky script into plain Lua plus the data the engine needs about it.
// Runs on the source text only - the script is never executed.
//
// Declarations. A declaration keyword at the top level of a script declares a
// variable with a type:
//
//     public number speed = 15
//     public Entity player = nil
//     public range(0, 100) number health = 100      -- attributes go before the type
//     public enum(Idle, Patrol, Chase) mode = Patrol
//     hidden public number ammo = 5                -- other scripts can use it, the Inspector doesn't show it
//     expose number spread = 2                     -- the Inspector shows it, other scripts can't use it
//
// Grammar: <keyword> {<attribute>[(<args>)]} <Type>[(<args>)] <name> [= <literal>]
// The declaration is replaced by `name = <value>`, so the engine runs plain
// Lua. The keywords are `public` and `expose`, and there are no attributes yet; both are
// registries in LuaScriptCompiler.cpp (DeclarationKeywords, FieldAttributes),
// so adding one is one handler plus one table entry. `hidden` may only appear
// right before `public` on a variable; anything else is a compile error.
//
// Public functions. `ref:Fn(a)` passes the Behaviour handle as the first
// argument, so a function other scripts call needs a parameter for it.
// `public function` adds that parameter, and the script's own calls pass nil
// for it:
//
//     public function TakeDamage(amount)  ->  function TakeDamage(__self, amount)
//     TakeDamage(5)                       ->  TakeDamage(nil, 5)
//
// A public function can only be called by name: using it as a value
// (`pcall(TakeDamage, 5)`, `cb = TakeDamage`), redefining it or shadowing it
// with a local, parameter or loop variable is a compile error, since those
// would skip the rewrite. The first argument of an Invoke function is the one
// exception, see below.
//
// Invoked functions. The Invoke functions need a function value, and neither
// `ref:Fn` nor a public function is one, so as the first argument they get
// wrapped:
//
//     Invoke(ref:Fn, 1, a)      ->  Invoke(function(...) ref:Fn(...) end, 1, a)
//     Invoke(TakeDamage, 1, a)  ->  Invoke(function(...) TakeDamage(nil, ...) end, 1, a)
//
// Vector write-through. Vector properties (transform.position, ...) return
// copies, so `a.b.position.y = 50` would set .y on a temporary. That exact
// assignment form is rewritten to `__vref(a.b, "position").y = 50`, which
// writes the whole vector back through the property's setter; reading a
// vector into a variable still gives a copy. __vref is registered in
// RegisterVectorBindings.
//
// Directives. A line whose first non-blank character is `@` is a directive;
// any other line is never checked for one. Directive lines become empty lines.
//
//     @editor            -- lines up to @end only exist in the editor (and Play)
//     @export            -- lines up to @end only exist in the exported game
//     @end
//     @define NAME VALUE -- every later NAME in this script becomes VALUE
//
// Blocks don't nest. @define is a plain word swap for this script only: the
// whole identifier NAME, outside strings and comments, from the next line on.
// VALUE is the rest of the line (a trailing `--` comment is dropped). There
// are no macros and no conditions. A `@` line inside a long string or long
// comment is text, not a directive. Lines a block removes become empty lines.
//
// The output always has the same line count as the input, so Lua error
// messages point at the lines the user wrote.
namespace LuaScriptCompiler {
    // Which build a script is compiled for: decides which of the @editor /
    // @export blocks are kept.
    enum class Target { Editor, Export };

    // Name of the Lua global the vector write-through code calls.
    inline constexpr const char* kVectorRefFunction = "__vref";
    // Name of the hidden first parameter of every public function.
    inline constexpr const char* kSelfParameter = "__self";

    struct Diagnostic {
        int line = 0; // 1-based
        std::string message;
    };

    // One declaration as written, for editor tooling.
    struct DeclarationInfo {
        std::string keyword;  // "public" or "expose"
        std::string typeName; // as written: "number", "Entity", "enum", ...
        std::string luaType;  // the Lua usertype the value has at runtime ("Entity", "Vector3", ...), or empty
        std::string name;
        int line = 0;
        bool hidden = false;  // `hidden public`: reachable from scripts, not shown in the Inspector
    };

    struct Result {
        std::string luaSource;
        std::vector<ScriptPublicField> publicFields;
        std::vector<DeclarationInfo> declarations;
        std::vector<std::string> publicFunctions;
        std::vector<Diagnostic> errors;

        [[nodiscard]] bool Succeeded() const { return errors.empty(); }
    };

    [[nodiscard]] Result Compile(std::string_view source, Target target);

    // For the script editor's highlighting and autocomplete.
    [[nodiscard]] std::vector<std::string> DeclarationKeywordNames();
    [[nodiscard]] std::vector<std::string> FieldTypeNames();
    [[nodiscard]] std::vector<std::string> FieldAttributeNames();

    // "moveSpeed" -> "Move Speed", "jump_key" -> "Jump Key", "UIScale" -> "UI Scale".
    [[nodiscard]] std::string DisplayNameFromIdentifier(std::string_view identifier);
}

#endif //TILKY_ENGINE_LUASCRIPTCOMPILER_HPP
