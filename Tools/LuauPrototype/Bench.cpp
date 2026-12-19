// Benchmarks Tilky scripts in the engine as it is today (the real
// LuaScriptSystem: Lua 5.4 + sol2) against the Luau prototype, on the same
// engine objects in one process. See README.md.
//
// usage: luau_bench <project.tilky> <level name> <kit scripts dir> <bench scripts dir>
//        luau_bench <project.tilky> <level name> --try <script> [frames]
// --try runs one script on one entity, in every VM (a .luau file only in Luau).
// The project must be a COPY: this writes scripts into its Assets.
#include <SDL3/SDL.h>

#include "LuauHost.hpp"

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/TagRegistry.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
    using Fields = std::map<std::string, LuauHost::FieldValue>;
    struct Attachment {
        ID entity;
        std::string script; // a file in Assets/Scripts/LuauBench, without .lua
        Fields fields;
    };

    int failures = 0;
    fs::path benchFolder;

    void Check(const char* what, const bool ok, const std::string& detail = "") {
        std::printf("  %s  %s%s%s\n", ok ? "ok  " : "FAIL", what, detail.empty() ? "" : " - ", detail.c_str());
        if (!ok) ++failures;
    }

    std::string ReadText(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }

    void WriteScript(const std::string& name, const std::string& text) {
        std::ofstream(benchFolder / (name + ".lua"), std::ios::binary) << text;
    }

    LuaScriptCompiler::Result Compile(const std::string& source) {
        return LuaScriptCompiler::Compile(source, LuaScriptCompiler::Target::Editor);
    }

    double Now() {
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    double Median(std::vector<double> values) {
        std::ranges::sort(values);
        return values[values.size() / 2];
    }

    // ---- The two sides behind one interface ---------------------------------

    struct Side {
        virtual ~Side() = default;
        virtual void Start(Level& level) = 0;
        virtual void Frame(Level& level) = 0;
        virtual void Flush(Level& level) = 0;
        virtual int Errors() { return 0; }
    };

    struct Current final : Side {
        LuaScriptSystem scripts;
        Level* started = nullptr;

        Current(Level& level, const std::vector<Attachment>& attachments) {
            scripts.Initialize();
            for (const Attachment& a : attachments) {
                ComponentScript& script = level.GetEntity(a.entity)->AddScript();
                script.fileName = "Scripts/LuauBench/" + a.script;
                script.enabled = true;
                scripts.ReconcileScriptPublicValues(script); // the declared fields, with their types
                for (const auto& [name, value] : a.fields) {
                    const auto it = script.publicValues.find(name);
                    if (it == script.publicValues.end()) {
                        Check("public field exists", false, name);
                        continue;
                    }
                    if (const auto* number = std::get_if<double>(&value)) {
                        if (std::holds_alternative<int>(it->second)) it->second = static_cast<int>(*number);
                        else it->second = static_cast<float>(*number);
                    }
                    else if (const auto* entity = std::get_if<LuauHost::EntityField>(&value)) it->second = EntityRefValue{entity->id};
                }
            }
        }
        ~Current() override {
            if (started != nullptr) scripts.Stop(*started);
            scripts.Shutdown();
        }
        void Start(Level& level) override {
            started = &level;
            scripts.Start(level);
        }
        void Frame(Level& level) override { scripts.Update(level); }
        void Flush(Level& level) override { scripts.FlushPendingDestroys(level); }
    };

    struct Luau final : Side {
        LuauHost host;

        Luau(const LuauHost::Mode mode, const std::vector<Attachment>& attachments) {
            if (!host.Initialize(mode)) {
                Check("native code is supported here", false);
                return;
            }
            for (const Attachment& a : attachments) {
                const LuaScriptCompiler::Result compiled = Compile(ReadText(benchFolder / (a.script + ".lua")));
                if (!compiled.Succeeded()) Check("LuaScriptCompiler", false, compiled.errors[0].message);
                host.AddScript(a.entity, compiled.luaSource, a.script + ".lua", a.fields);
            }
        }
        void Start(Level&) override { host.Start(); }
        void Frame(Level&) override { host.Update(); }
        void Flush(Level&) override { host.FlushDestroys(); }
        int Errors() override { return host.ErrorCount(); }
    };

    enum Which { CURRENT, INTERPRETER, NATIVE, SIDES };
    constexpr const char* NAMES[SIDES] = {"Lua 5.4 + sol2", "Luau", "Luau native"};

    std::unique_ptr<Side> MakeSide(const int which, Level& level, const std::vector<Attachment>& attachments) {
        if (which == CURRENT) return std::make_unique<Current>(level, attachments);
        return std::make_unique<Luau>(which == NATIVE ? LuauHost::Mode::Native : LuauHost::Mode::Interpreter, attachments);
    }

    // ---- Levels -------------------------------------------------------------

    fs::path levelFile;
    Vector3 spawnPoint;

    // The real level's walls and sectors, without its entities.
    std::unique_ptr<Level> EmptyLevel() {
        auto level = std::make_unique<Level>();
        std::string error;
        if (!LevelSerialization::LoadLevelFromFile(levelFile, *level, nullptr, &error)) {
            std::printf("level: %s\n", error.c_str());
            std::exit(3);
        }
        LevelManager::ScopedCurrentLevel scope(*level);
        for (const ComponentPlayerController& player : level->playerControllers.components)
            if (const ComponentTransform* transform = level->transforms.Get(player.ownerID)) spawnPoint = transform->position;
        std::vector<ID> all;
        for (const Entity& entity : level->entities) all.push_back(entity.id);
        for (const ID id : all) level->DestroyEntity(id);
        for (Sector& sector : level->sectors) sector.scripts.clear();
        return level;
    }

    ID Spawn(Level& level, const Vector3& position) {
        const ID id = level.CreateEntity(false);
        level.transforms.Get(id)->SetPosition(position);
        return id;
    }

    // ---- Whole scripts ------------------------------------------------------

    struct Snapshot {
        std::vector<std::pair<ID, Vector3>> entities;
    };

    struct Outcome {
        std::vector<double> frameTimes;
        std::vector<Snapshot> history; // every 10th frame
        int errors = 0;
    };

    Outcome Play(const int which, const int frames, const std::function<std::vector<Attachment>(Level&)>& build) {
        const std::unique_ptr<Level> level = EmptyLevel();
        LevelManager::ScopedCurrentLevel scope(*level);
        GameTime::deltaTime = GameTime::unscaledDeltaTime = 1.0f / 60.0f;
        const std::unique_ptr<Side> side = MakeSide(which, *level, build(*level));
        side->Start(*level);

        Outcome outcome;
        for (int frame = 0; frame < frames; ++frame) {
            const double from = Now();
            side->Frame(*level);
            outcome.frameTimes.push_back(Now() - from);
            side->Flush(*level);
            if (frame % 10 != 9) continue;
            Snapshot snapshot;
            for (const Entity& entity : level->entities) snapshot.entities.emplace_back(entity.id, level->transforms.Get(entity.id)->position);
            outcome.history.push_back(std::move(snapshot));
        }
        outcome.errors = side->Errors();
        return outcome;
    }

    void CompareRuns(const char* title, const int frames, const std::function<std::vector<Attachment>(Level&)>& build,
                     const bool timed = true) {
        std::printf("\n%s\n", title);
        std::vector<double> times[SIDES];
        Outcome reference;
        for (int round = 0; round < (timed ? 7 : 1); ++round)
            for (int which = 0; which < SIDES; ++which) {
                Outcome outcome = Play(which, frames, build);
                times[which].push_back(Median(outcome.frameTimes));
                if (round > 0) continue;
                if (which == CURRENT) {
                    reference = std::move(outcome);
                    continue;
                }

                // Same entities alive, at the same places, all the way through.
                bool same = outcome.history.size() == reference.history.size();
                double worst = 0.0;
                for (std::size_t i = 0; same && i < reference.history.size(); ++i) {
                    const auto& a = reference.history[i].entities;
                    const auto& b = outcome.history[i].entities;
                    same = a.size() == b.size();
                    for (std::size_t j = 0; same && j < a.size(); ++j) {
                        same = a[j].first == b[j].first;
                        worst = std::max({worst, std::abs(static_cast<double>(a[j].second.x - b[j].second.x)),
                                          std::abs(static_cast<double>(a[j].second.y - b[j].second.y)),
                                          std::abs(static_cast<double>(a[j].second.z - b[j].second.z))});
                    }
                }
                double moved = 0.0;
                if (!reference.history.empty() && reference.history[0].entities.size() == reference.history.back().entities.size())
                    for (std::size_t j = 0; j < reference.history[0].entities.size(); ++j) {
                        const Vector3 d = reference.history.back().entities[j].second - reference.history[0].entities[j].second;
                        moved = std::max(moved, std::sqrt(static_cast<double>(d.x * d.x + d.y * d.y + d.z * d.z)));
                    }
                char detail[160];
                std::snprintf(detail, sizeof(detail), "%zu -> %zu entities, largest difference %.6f units, furthest move %.1f, %d errors",
                              reference.history[0].entities.size(), reference.history.back().entities.size(), worst, moved, outcome.errors);
                Check((std::string(NAMES[which]) + " plays out the same").c_str(), same && worst < 0.01 && outcome.errors == 0, detail);
            }
        if (!timed) return;
        const double base = Median(times[CURRENT]);
        for (int which = 0; which < SIDES; ++which)
            std::printf("  %-16s %9.1f us/frame   %.2fx\n", NAMES[which], Median(times[which]), base / Median(times[which]));
    }

    // ---- Single operations --------------------------------------------------

    struct Micro {
        const char* name;
        const char* body; // run in a loop; e, t, p, q, r, n and f exist
    };

    constexpr Micro MICROS[] = {
        {"(empty loop)", ""},
        {"entity.transform", "r = entity.transform"},
        {"t.position", "r = t.position"},
        {"entity.transform.position.x", "r = entity.transform.position.x"},
        {"t.position = p", "t.position = p"},
        {"t.position.y = 5", "t.position.y = 5"},
        {"e.isValid", "r = e.isValid"},
        {"e.boxSize", "r = e.boxSize"},
        {"e:HasTag(\"Enemy\")", "r = e:HasTag(\"Enemy\")"},
        {"t:DistanceTo(q)", "r = t:DistanceTo(q)"},
        {"GameTime.deltaTime", "r = GameTime.deltaTime"},
        {"Vector3(i, 2, 3)", "r = Vector3(i, 2, 3)"},
        {"p = p + q", "p = p + q"},
        {"p.x (a local)", "n = n + p.x"},
        {"q.length", "r = q.length"},
        {"mathT.Vector3Normalize(q)", "r = mathT.Vector3Normalize(q)"},
        {"Lua function call", "n = f(n, i)"},
        {"pure maths", "n = (n * 1.000001 + i % 7) / 1.5"},
    };
    constexpr int LOOPS = 100000;

    void CompareMicros() {
        std::printf("\nOne operation, ns (the empty loop is taken off the rest)\n");
        std::printf("  %-28s %15s %10s %12s\n", "", NAMES[CURRENT], NAMES[INTERPRETER], NAMES[NATIVE]);
        double empty[SIDES] = {};
        for (const Micro& micro : MICROS) {
            WriteScript("Micro", "local N = " + std::to_string(LOOPS) + "\n"
                        "local function f(a, b) if a > b then return a - b end return a + b end\n"
                        "function Update()\n"
                        "    local e, t, p, q, r, n = entity, entity.transform, Vector3(1, 2, 3), Vector3(0.25, 0.5, 0.75), nil, 1\n"
                        "    for i = 1, N do " + std::string(micro.body) + " end\n"
                        "    Global.sink = {r, n, p, t, e, f}\n"
                        "end\n");
            double cost[SIDES];
            for (int which = 0; which < SIDES; ++which) {
                const Outcome outcome = Play(which, 25, [](Level& level) {
                    return std::vector<Attachment>{{Spawn(level, spawnPoint), "Micro", {}}};
                });
                if (outcome.errors > 0) Check(micro.name, false, NAMES[which]);
                cost[which] = Median(outcome.frameTimes) * 1000.0 / LOOPS;
            }
            const bool isEmpty = micro.body[0] == '\0';
            if (isEmpty) std::copy(std::begin(cost), std::end(cost), std::begin(empty));
            else for (int which = 0; which < SIDES; ++which) cost[which] -= empty[which];
            std::printf("  %-28s %15.1f %10.1f %12.1f\n", micro.name, cost[CURRENT], cost[INTERPRETER], cost[NATIVE]);
        }
    }

    // ---- Does it behave, and will the kit port ------------------------------

    void CheckSemantics() {
        std::printf("\nBehaviour\n");
        const std::unique_ptr<Level> level = EmptyLevel();
        LevelManager::ScopedCurrentLevel scope(*level);
        const ID id = Spawn(*level, {10.0f, 20.0f, 30.0f});

        for (const auto mode : {LuauHost::Mode::Interpreter, LuauHost::Mode::Native}) {
            level->transforms.Get(id)->SetPosition({10.0f, 20.0f, 30.0f});
            level->transforms.Get(id)->scale = {1.0f, 1.0f, 1.0f};
            LuauHost host;
            if (!host.Initialize(mode)) continue;
            const std::string suffix = mode == LuauHost::Mode::Native ? " (native)" : "";
            const auto passes = [&](const char* what, const char* source) {
                const LuaScriptCompiler::Result compiled = Compile(source);
                const std::string error = compiled.Succeeded() ? host.Run(compiled.luaSource, id) : compiled.errors[0].message;
                Check((what + suffix).c_str(), error.empty(), error);
            };
            const auto raises = [&](const char* what, const char* source, const char* expected) {
                const std::string error = host.Run(Compile(source).luaSource, id);
                Check((what + suffix).c_str(), error.find(expected) != std::string::npos, error.empty() ? "no error" : error);
            };
            passes("entity.transform is one object", "assert(entity.transform == entity.transform) local s = {} s[entity] = 1 assert(s[entity] == 1)");
            passes("transform.position.y = 5 writes through", "entity.transform.position.y = 5 local p = entity.transform.position assert(p.x == 10 and p.y == 5 and p.z == 30)");
            passes("nested writes keep their own target", "entity.transform.position.x = (function() entity.transform.scale.x = 7 return 3 end)() assert(entity.transform.position.x == 3 and entity.transform.scale.x == 7)");
            passes("plain table vector fields", "local t = {at = Vector3(1, 2, 3)} t.at.y = 9 assert(t.at == Vector3(1, 9, 3))");
            passes("Vector3 arithmetic, ==, length", "local v = Vector3(3, 0, 4) assert(v.length == 5 and -v == Vector3(-3, 0, -4) and 2 * v == v + v and v / 2 == Vector3(1.5, 0, 2) and Vector3() == v - v)");
            passes("member names made at run time", "local key = 'trans' .. 'form' assert(entity[key] == entity.transform)");
            passes("two-argument math.atan", "assert(math.abs(math.atan(1, -1) - 2.356194) < 1e-5 and math.abs(math.atan(1) - 0.785398) < 1e-5)");
            raises("local vector parts can't be assigned", "local v = Vector3(1, 2, 3)\nv.x = 5", "check:2:");
            raises("unknown members raise", "\nlocal x = entity.trasnform", "check:2:");
            raises("library tables are read-only", "math.sin = nil", "readonly");
            passes("no dofile / loadfile / load", "assert(dofile == nil and loadfile == nil and load == nil)");
        }
        Check("scripts can't see each other's globals", [&] {
            LuauHost host;
            host.Initialize(LuauHost::Mode::Interpreter);
            return host.Run("leak = 1", id).empty() && host.Run("assert(leak == nil)", id).empty();
        }());
    }

    int TryScript(const fs::path& file, const int frames) {
        const std::string source = ReadText(file);
        if (source.empty()) {
            std::printf("can't read %s\n", file.string().c_str());
            return 1;
        }
        WriteScript("Try", source);
        for (int which = file.extension() == ".luau" ? INTERPRETER : CURRENT; which < SIDES; ++which) {
            std::printf("\n---- %s ----\n", NAMES[which]);
            ID id = INVALID_ID;
            const Outcome outcome = Play(which, frames, [&id](Level& level) {
                id = Spawn(level, spawnPoint + Vector3(0.0f, 24.0f, 0.0f));
                return std::vector<Attachment>{{id, "Try", {}}};
            });
            std::printf("[%d frames, median %.2f us per frame", frames, Median(outcome.frameTimes));
            const auto& last = outcome.history.back().entities;
            const auto it = std::ranges::find(last, id, &std::pair<ID, Vector3>::first);
            if (it == last.end()) std::printf(", the entity was destroyed]\n");
            else std::printf(", ended at %.3f, %.3f, %.3f]\n", it->second.x, it->second.y, it->second.z);
            if (outcome.errors > 0) std::printf("[%d errors]\n", outcome.errors);
        }
        return 0;
    }

    void CheckKitSyntax(const fs::path& scripts) {
        std::printf("\nKit scripts through LuaScriptCompiler, then Luau's compiler\n");
        int total = 0, accepted = 0;
        for (const auto& entry : fs::recursive_directory_iterator(scripts)) {
            if (entry.path().extension() != ".lua" || entry.path().parent_path() == benchFolder) continue;
            ++total;
            const LuaScriptCompiler::Result compiled = Compile(ReadText(entry.path()));
            const std::string error = compiled.Succeeded() ? LuauHost::CheckSyntax(compiled.luaSource) : "Tilky: " + compiled.errors[0].message;
            if (error.empty()) ++accepted;
            else std::printf("  %s: %s\n", entry.path().filename().string().c_str(), error.c_str());
        }
        std::printf("  %d of %d compile\n", accepted, total);
    }
}

int main(const int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool tryScript = argc >= 5 && std::string(argv[3]) == "--try";
    if (argc != 5 && !tryScript) {
        std::printf("usage: luau_bench <project.tilky> <level> <kit scripts dir> <bench scripts dir>\n"
                    "       luau_bench <project.tilky> <level> --try <script> [frames]\n");
        return 1;
    }
    if (tryScript) spdlog::set_level(spdlog::level::warn);
    if (!ProjectManager::LoadProjectMetaData(argv[1])) return 2;
    TagRegistry::LoadFromProjectSettings(fs::path(argv[1]).parent_path() / "ProjectSettings.json");
    levelFile = ProjectManager::GetAssetsPath() / "Levels" / (std::string(argv[2]) + ".bson");
    benchFolder = ProjectManager::GetAssetsPath() / "Scripts" / "LuauBench";
    fs::create_directories(benchFolder);
    if (tryScript) return TryScript(argv[4], std::max(10, argc > 5 ? std::atoi(argv[5]) : 300));
    const fs::path kit = argv[3];
    WriteScript("Projectile", ReadText(kit / "Combat" / "Projectile.lua"));
    WriteScript("Launcher", ReadText(fs::path(argv[4]) / "Launcher.lua"));
    WriteScript("Empty", "function Update() end\n");

    CheckSemantics();
    CheckKitSyntax(kit);

    constexpr int COUNT = 200;
    const auto projectiles = [](const double homing, const double tracerTics, const double speed) {
        return [=](Level& level) {
            const Vector3 at = spawnPoint + Vector3(0.0f, 24.0f, 0.0f);
            const ID target = Spawn(level, at + Vector3(40.0f, 0.0f, 25.0f));
            const ID launcher = Spawn(level, at);
            std::vector<Attachment> result = {{launcher, "Launcher", {{"count", static_cast<double>(COUNT)}, {"targetEntity", LuauHost::EntityField{target}}}}};
            for (int i = 0; i < COUNT; ++i)
                result.push_back({Spawn(level, at), "Projectile", {{"speed", speed}, {"homing", homing}, {"tracerTics", tracerTics}, {"lifetime", 100.0}}});
            return result;
        };
    };
    CompareRuns("200 scripts with an empty Update", 300, [](Level& level) {
        std::vector<Attachment> result;
        for (int i = 0; i < COUNT; ++i) result.push_back({Spawn(level, spawnPoint), "Empty", {}});
        return result;
    });
    CompareRuns("Projectile.lua x200, straight", 300, projectiles(0.0, 0.0, 8.0));
    CompareRuns("Projectile.lua x200, homing", 300, projectiles(90.0, 0.0, 8.0));
    CompareRuns("Projectile.lua x200, tracer (also FixedUpdate)", 300, projectiles(16.875, 4.0, 8.0));
    CompareRuns("Projectile.lua x200, fast: they hit walls and are destroyed", 120, projectiles(0.0, 0.0, 700.0), false);
    CompareMicros();

    std::printf("\n%d checks failed\n", failures);
    return failures == 0 ? 0 : 1;
}
