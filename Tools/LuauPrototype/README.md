# Luau prototype

Step 1 of moving scripting from Lua 5.4 + sol2 to Luau: a Luau VM (0.751) with
`Entity`, `Transform` and `Vector3` bound by hand, and a benchmark that runs the
kit's `Projectile.lua` in it and in the real `LuaScriptSystem`, on the same engine
objects. Nothing in the engine's own build uses this folder.

- `LuauHost.cpp` - the VM, the bindings, loading and calling scripts
- `Bench.cpp` - behaviour checks, whole-script comparison, single operations
- `build.py` - links both against an engine build's objects

## Running it

From the repo root, in PowerShell:

    ./Tools/LuauPrototype/run.ps1 Playground.lua     # one script, in both VMs
    ./Tools/LuauPrototype/run.ps1                    # every check and benchmark
    ./Tools/LuauPrototype/run.ps1 -Rebuild           # after changing C++

The first run builds what is missing in %TEMP% (Luau 0.751, a Release engine without
LTO or Tracy) and copies the kit project there. It needs MSYS2 in `C:/msys64` and
vcpkg in the user folder. Scripts are read again on every run, so editing one needs
no rebuild. A path to any other script works too, and a number after it sets the
frames (300). There is no window: what you see is `print`, errors, the time per frame
and where the entity ended.

- `Playground.lua` - start here; lists what is bound
- `Orbit.lua` - mostly engine calls
- `VectorStress.lua` - mostly Vector3 maths
- `Sandbox.lua` - what each VM allows and refuses
- `LuauSyntax.luau` - types, `-=`, if-expressions, string interpolation. A `.luau`
  file runs only in Luau. Types are accepted, not checked.
- `Launcher.lua` - used by the benchmark

## Results (2026-12-19, Release, GCC 16, two runs)

Microseconds per frame for 200 scripts. Every run ended with the same entities at
the same positions as the current engine.

| | Lua 5.4 + sol2 | Luau | Luau native | interpreter speed-up |
|---|---|---|---|---|
| empty `Update` | 25-32 | 16-19 | 18-20 | 1.3-2.1x |
| Projectile, straight | 1799-2484 | 492-564 | 469-550 | 3.7-4.4x |
| Projectile, homing | 3228-4781 | 613-699 | 599-669 | 5.3-6.8x |
| Projectile, tracer | 1775-2831 | 504-721 | 479-686 | 3.5-3.9x |

Single operations, ns, second run: `entity.transform.position.x` 987 -> 102,
`t.position = p` 84 -> 21, `t.position.y = 5` 903 -> 375, `Vector3(i, 2, 3)` 288 -> 21,
`p + q` 299 -> 1.3, `e:HasTag()` 147 -> 82, `GameTime.deltaTime` 168 -> 4.

## What it showed

- The gain is the binding layer and native vectors. Native code adds only a few
  percent to these scripts, so it can come later or stay off.
- Load each script once and clone the function per instance. With a separate copy
  per instance, native code was slower than the interpreter.
- Globals the engine sets or changes (`entity`, `Global`, `GameTime`, later the
  Invoke functions) must be in the compiler's `mutableGlobals`.
- Luau's `math.atan` silently ignores a second argument, which the kit uses. It is
  replaced here, and its built-in version disabled in the compile options.
- `local v = Vector3(1, 2, 3); v.x = 5` is an error, as decided.
  `transform.position.y = 5` still works, through LuaScriptCompiler's `__vref`.
- All 44 kit scripts compile. That checks syntax only, not that they run.

## Not covered

Other components, sectors, walls, Behaviour references, Invoke, classes, saving,
`Vector2` / `Vector4`, the type checker, time limits for runaway scripts, MSVC,
Linux and macOS. Unbound members raise an error. Direct userdata access
(`lua_registeruserdatadirectaccess`) is marked experimental in Luau, so pin the version.
