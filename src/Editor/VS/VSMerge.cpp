#include "Headers/Editor/VS/VSMerge.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <ranges>

#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"

namespace VS {
namespace {
    // Stands for the dropdown in a name.
    constexpr char kHole = '\x01';

    // One entry of a word list. The word is how it is written in a name, in
    // lower case without spaces; "" is the name without any of the words.
    struct Word {
        std::string word, label;
    };

    // Names that differ only in one of these words are one block.
    struct WordList {
        std::string id; // in the merged block's key: never change one
        std::vector<Word> words;
        std::vector<std::string> owners = {}; // BlockDef::category; empty: all
    };

    // The first list that finds at least two blocks for a name gets them.
    const std::vector<WordList>& WordLists() {
        static const std::vector<WordList> lists = {
            {"direction", {{"north", "North"}, {"northeast", "North East"}, {"east", "East"}, {"southeast", "South East"},
                           {"south", "South"}, {"southwest", "South West"}, {"west", "West"}, {"northwest", "North West"}}},
            {"part", {{"top", "Top"}, {"middle", "Middle"}, {"bottom", "Bottom"}, {"upperlower", "Upper / Lower"}}},
            {"plane", {{"floor", "Floor"}, {"ceiling", "Ceiling"}}, {"SectorFloor", "Sector"}},
            {"component", {{"transform", "Transform"}, {"sprite", "Sprite"}, {"audiosource", "Audio Source"}, {"playercontroller", "Player Controller"},
                           {"camera", "Camera"}, {"collider", "Collider"}, {"rigidbody", "Rigidbody"}, {"model", "Model"}, {"flipbook", "Flipbook"},
                           {"pathfinder", "Pathfinder"}, {"monsterai", "Monster AI"}, {"particleemitter", "Particle Emitter"},
                           {"uitransform", "UI Transform"}, {"uisprite", "UI Sprite"}, {"uitext", "UI Text"}, {"uibutton", "UI Button"}, {"script", "Script"}}, {"Entity"}},
            {"press", {{"", "editor.vs.choice.held"}, {"down", "editor.vs.choice.pressed"}, {"up", "editor.vs.choice.released"}}, {"Input"}},
            {"mouse", {{"left", "Left"}, {"middle", "Middle"}, {"right", "Right"}, {"back", "Back"}, {"forward", "Forward"}}, {"Input"}},
            {"state", {{"normal", "Normal"}, {"hover", "Hover"}, {"hovered", "Hovered"}, {"pressed", "Pressed"}, {"disabled", "Disabled"}, {"click", "Click"}}, {"UIButton"}},
            {"space", {{"", "editor.vs.choice.world"}, {"local", "Local"}}, {"Transform"}},
            {"clock", {{"", "editor.vs.choice.scaled"}, {"unscaled", "Unscaled"}, {"fixed", "Fixed"}}, {"GameTime"}},
            {"dimensions", {{"", "3D"}, {"2d", "2D"}}},
            {"contact", {{"enter", "Enter"}, {"", "editor.vs.choice.stay"}, {"exit", "Exit"}}, {"event"}},
            {"movement", {{"arrived", "Arrived"}, {"blocked", "Blocked"}, {"stuck", "Stuck"}, {"startedmoving", "Started Moving"}, {"stoppedmoving", "Stopped Moving"}}, {"event"}},
            {"pointer", {{"click", "Click"}, {"release", "Release"}}, {"event"}},
            {"enabling", {{"enable", "Enable"}, {"disable", "Disable"}}, {"event"}},
            {"sight", {{"spotted", "Spotted"}, {"lost", "Lost"}}, {"event"}},
            {"saving", {{"save", "Save"}, {"load", "Load"}}, {"event"}},
            {"attack", {{"melee", "Melee"}, {"missile", "Missile"}}},
            {"pose", {{"walk", "Walk"}, {"attack", "Attack"}, {"die", "Die"}, {"pain", "Pain"}}, {"MonsterAI"}},
            {"valuetype", {{"number", "Number"}, {"text", "Text"}, {"bool", "Bool"}, {"vector3", "Vector3"}}, {"Saving"}},
            {"member", {{"floor", "Floor"}, {"vertex", "Vertex"}, {"wall", "Wall"}, {"entity", "Entity"}, {"neighbor", "Neighbor"}, {"tag", "Tag"}}, {"Sector"}},
            {"box", {{"background", "Background"}, {"shadow", "Shadow"}, {"outline", "Outline"}}, {"Game.MessageBox"}},
            {"playback", {{"play", "Play"}, {"start", "Start"}, {"pause", "Pause"}, {"resume", "Resume"}, {"stop", "Stop"}}},
            {"limit", {{"min", "Min"}, {"max", "Max"}}},
            {"reach", {{"reference", "Reference"}, {"max", "Max"}}, {"AudioSource"}},
            {"end", {{"start", "Start"}, {"end", "End"}}},
            {"cone", {{"inner", "Inner"}, {"outer", "Outer"}}},
            {"facing", {{"front", "Front"}, {"back", "Back"}}},
            {"axis", {{"x", "X"}, {"y", "Y"}, {"z", "Z"}, {"w", "W"}}},
            {"heading", {{"forward", "Forward"}, {"right", "Right"}, {"up", "Up"}}},
            {"vertical", {{"up", "Up"}, {"down", "Down"}}},
            {"clip", {{"near", "Near"}, {"far", "Far"}}},
            {"angle", {{"yaw", "Yaw"}, {"pitch", "Pitch"}}, {"Camera"}},
            {"affix", {{"prefix", "Prefix"}, {"suffix", "Suffix"}}, {"UIText"}},
            {"fade", {{"in", "In"}, {"out", "Out"}}},
            {"edit", {{"add", "Add"}, {"remove", "Remove"}, {"set", "Set"}}},
        };
        return lists;
    }

    // Blocks that belong together without their names saying so.
    struct Family {
        std::string owner; // BlockDef::category
        std::string id;    // in the merged block's key: never change one
        std::string text;  // with kHole
        std::vector<Word> members; // member names, as in the API
    };

    std::vector<Family> Families() {
        const std::string hole(1, kHole);
        std::vector<Family> families = {
            {"Debug", "log", hole, {{"Print", "Print"}, {"LogInfo", "Log Info"}, {"LogWarning", "Log Warning"}, {"LogError", "Log Error"}, {"LogCritical", "Log Critical"}}},
            {"PlayerController", "speed", hole + " Speed", {{"speed", "Walk"}, {"runningSpeed", "Run"}, {"strafeSpeed", "Strafe"}, {"runningStrafeSpeed", "Run Strafe"}}},
            {"Rigidbody", "push", "Add " + hole, {{"AddVelocity", "Velocity"}, {"AddImpulse", "Impulse"}}},
            {"MonsterAI", "missiledistance", "Missile Distance " + hole, {{"missileDistanceOffset", "Offset"}, {"missileDistanceScale", "Scale"}, {"missileDistanceCap", "Cap"}}},
            {"Sector", "close", "Move " + hole, {{"MoveFloorToCeiling", "Floor To Ceiling"}, {"MoveCeilingToFloor", "Ceiling To Floor"}}},
            {"Sector", "closeovertime", "Move " + hole + " Over Time", {{"MoveFloorToCeilingOverTime", "Floor To Ceiling"}, {"MoveCeilingToFloorOverTime", "Ceiling To Floor"}}},

            {"Sector", "moving", "Is " + hole + " Moving", {{"IsMoving", "Any"}, {"IsFloorMoving", "Floor"}, {"IsCeilingMoving", "Ceiling"}}},
            {"Sector", "distance", hole + " To Sector", {{"DistanceToSector", "Distance"}, {"DistanceToSectorSquared", "Distance Squared"}}},
            {"Input", "pointer", "Get Mouse " + hole, {{"GetMousePosition", "Position"}, {"GetMouseDelta", "Delta"}}},
            {"Vector2", "length", hole, {{"length", "Length"}, {"lengthSquared", "Length Squared"}}},
            {"Vector3", "length", hole, {{"length", "Length"}, {"lengthSquared", "Length Squared"}}},

            {"mathT", "random", "Random " + hole, {{"RandomF", "Number"}, {"Random", "Integer"}}},
            {"mathT", "cycle", hole, {{"Repeat", "Repeat"}, {"PingPong", "Ping Pong"}}},
            {"mathT", "constant", hole, {{"Pi", "Pi"}, {"Tau", "Tau"}, {"HalfPi", "Half Pi"}, {"E", "E"}, {"Sqrt2", "Sqrt 2"}, {"Infinity", "Infinity"}, {"NegativeInfinity", "-Infinity"},
                                         {"Epsilon", "Epsilon"}, {"MaxInteger", "Max Integer"}, {"MinInteger", "Min Integer"}}},
            {"mathT", "function", hole, {{"Abs", "Abs"}, {"Sign", "Sign"}, {"Floor", "Floor"}, {"Ceil", "Ceil"}, {"Trunc", "Trunc"}, {"Frac", "Frac"}, {"Sqrt", "Sqrt"}, {"Exp", "Exp"},
                                         {"Log10", "Log10"}, {"Log2", "Log2"}, {"Clamp01", "Clamp01"}, {"DegToRad", "Deg To Rad"}, {"RadToDeg", "Rad To Deg"}, {"NormalizeAngle", "Normalize Angle"}}},
            {"mathT", "trigonometry", hole, {{"Sin", "Sin"}, {"Cos", "Cos"}, {"Tan", "Tan"}, {"Asin", "Asin"}, {"Acos", "Acos"}, {"Sinh", "Sinh"}, {"Cosh", "Cosh"}, {"Tanh", "Tanh"}}},
            {"mathT", "interpolate", hole, {{"Lerp", "Lerp"}, {"LerpClamped", "Lerp Clamped"}, {"SmoothStep", "Smooth Step"}, {"LerpAngle", "Lerp Angle"}}},
            {"mathT", "movetowards", hole, {{"MoveTowards", "Move Towards"}, {"MoveTowardsAngle", "Move Towards Angle"}}},
            {"mathT", "modulo", hole, {{"Mod", "Mod"}, {"Fmod", "Fmod"}}},
            {"mathT", "is", "Is " + hole, {{"IsNaN", "NaN"}, {"IsInfinite", "Infinite"}, {"IsFinite", "Finite"}}},
            {"mathT", "randompoint", "Random " + hole, {{"RandomOnUnitCircle", "On Unit Circle"}, {"RandomInsideUnitCircle", "Inside Unit Circle"},
                                                        {"RandomOnUnitSphere", "On Unit Sphere"}, {"RandomInsideUnitSphere", "Inside Unit Sphere"}}},
        };

        // The same functions for each size of vector; what a size doesn't have is left out.
        for (const std::string size : {"Vector2", "Vector3", "Vector4"}) {
            const auto add = [&](const std::string& id, const std::vector<Word>& members) {
                Family family{"mathT", size + "." + id, size + " " + hole, {}};
                for (const Word& member : members) family.members.push_back({size + member.word, member.label});
                families.push_back(std::move(family));
            };
            add("combine", {{"Add", "Add"}, {"Sub", "Subtract"}, {"Mul", "Multiply"}, {"Div", "Divide"}, {"Min", "Min"}, {"Max", "Max"},
                            {"Reflect", "Reflect"}, {"Project", "Project"}, {"ProjectOnPlane", "Project On Plane"}});
            add("change", {{"Normalize", "Normalize"}, {"Negate", "Negate"}, {"Perpendicular", "Perpendicular"}});
            add("measure", {{"Length", "Length"}, {"LengthSquared", "Length Squared"}, {"ToAngle", "To Angle"}});
            add("compare", {{"Distance", "Distance"}, {"DistanceSquared", "Distance Squared"}, {"Dot", "Dot"}, {"Cross", "Cross"}, {"Angle", "Angle"}, {"SignedAngle", "Signed Angle"}});
            add("scale", {{"Scale", "Scale"}, {"ClampLength", "Clamp Length"}, {"Rotate", "Rotate"}});
        }
        return families;
    }

    // "get.Sprite.color" -> "get", "color".
    std::string Prefix(const BlockDef& def) { return def.key.substr(0, def.key.find('.')); }
    std::string MemberName(const BlockDef& def) { return def.key.substr(def.key.rfind('.') + 1); }

    // Blocks with the same shape can stand in for each other.
    std::string Shape(const BlockDef& def) {
        std::string shape = Prefix(def) + "|" + def.category + "|" + def.group + "|" + std::to_string(static_cast<int>(def.kind)) + (def.isCall ? "c" : "")
                          + (def.returnsSeveral ? "s" : "") + std::to_string(def.firstArgument);
        for (const SlotDef& slot : def.slots) shape += slot.variadic ? "*" : slot.optional ? "?" : ".";
        for (const ValueDef& value : def.values) shape += "|" + value.name + ":" + value.type;
        return shape;
    }

    std::string Squeezed(const std::string& text) {
        std::string result;
        for (const char c : text) if (c != ' ') result += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        return result;
    }

    // The name with the longest of the list's words that is in it, as whole
    // words, replaced by the hole.
    struct Found {
        std::size_t word;
        std::string text;
    };
    std::optional<Found> FindWord(const std::string& name, const WordList& list) {
        std::vector<std::size_t> starts = {0};
        for (std::size_t i = 0; i < name.size(); ++i) if (name[i] == ' ') starts.push_back(i + 1);
        starts.push_back(name.size() + 1);

        std::optional<Found> best;
        for (std::size_t from = 0; from + 1 < starts.size(); ++from)
            for (std::size_t to = from + 1; to < starts.size(); ++to) {
                const std::string part = Squeezed(name.substr(starts[from], starts[to] - 1 - starts[from]));
                const auto word = std::ranges::find(list.words, part, &Word::word);
                if (part.empty() || word == list.words.end() || (best && list.words[best->word].word.size() >= part.size())) continue;
                best = Found{static_cast<std::size_t>(word - list.words.begin()),
                             name.substr(0, starts[from]) + kHole + name.substr(starts[to] - 1)};
            }
        return best;
    }

    // The name a hole is left out of: "Get Key \x01" -> "Get Key".
    std::string WithoutHole(const std::string& text) {
        const std::size_t at = text.find(kHole);
        std::string name = text.substr(0, at) + text.substr(at + 1);
        if (const std::size_t twice = name.find("  "); twice != std::string::npos) name.erase(twice, 1);
        if (name.starts_with(' ')) name.erase(0, 1);
        if (name.ends_with(' ')) name.pop_back();
        return name;
    }

    struct Member {
        std::size_t def;
        std::string label;
    };

    class Merger {
    public:
        Merger(std::vector<BlockDef>& defs, std::unordered_map<std::string, MergedInto>& merged) : defs(defs), merged(merged), gone(defs.size(), false) {}

        void MergeFamilies() {
            for (const Family& family : Families())
                for (const char* prefix : {"get", "set", "call"}) {
                    std::vector<Member> members;
                    std::string shape;
                    for (const Word& name : family.members)
                        for (std::size_t i = 0; i < defs.size(); ++i) {
                            if (gone[i] || defs[i].key != std::string(prefix) + "." + family.owner + "." + name.word) continue;
                            if (members.empty()) shape = Shape(defs[i]);
                            if (Shape(defs[i]) == shape) members.push_back({i, name.label});
                        }
                    Merge(members, std::string(prefix) + "." + family.owner + ".{" + family.id + "}", family.text);
                }
        }

        void MergeWords() {
            for (const WordList& list : WordLists()) {
                struct Group {
                    std::string text;
                    std::map<std::size_t, std::size_t> members; // word -> def, so choices are in the list's order
                };
                std::map<std::string, Group> groups;

                const auto candidates = [&](const auto& visit) {
                    for (std::size_t i = 0; i < defs.size(); ++i)
                        if (!gone[i] && !IsSpecial(defs[i]) && (list.owners.empty() || std::ranges::find(list.owners, defs[i].category) != list.owners.end())) visit(i);
                };
                candidates([&](const std::size_t i) {
                    const std::optional<Found> found = FindWord(defs[i].textName, list);
                    if (!found) return;
                    Group& group = groups[Shape(defs[i]) + "|" + found->text];
                    group.text = found->text;
                    group.members.emplace(found->word, i);
                });

                if (const auto none = std::ranges::find(list.words, "", &Word::word); none != list.words.end())
                    for (auto& [key, group] : groups)
                        candidates([&](const std::size_t i) {
                            if (defs[i].textName == WithoutHole(group.text) && key == Shape(defs[i]) + "|" + group.text)
                                group.members.emplace(static_cast<std::size_t>(none - list.words.begin()), i);
                        });

                for (const Group& group : groups | std::views::values) {
                    std::vector<Member> members;
                    for (const auto& [word, def] : group.members) members.push_back({def, list.words[word].label});

                    std::string name = Squeezed(group.text);
                    name.replace(name.find(kHole), 1, "{" + list.id + "}");
                    const BlockDef& first = defs[members.front().def];
                    Merge(members, Prefix(first) + "." + (first.kind == BlockKind::Hat ? "" : first.category + ".") + name, group.text);
                }
            }
        }

        std::vector<BlockDef> Result() {
            std::vector<BlockDef> result;
            for (std::size_t i = 0; i < defs.size(); ++i) {
                if (const auto here = made.find(i); here != made.end()) result.push_back(std::move(here->second));
                if (!gone[i]) result.push_back(std::move(defs[i]));
            }
            return result;
        }

    private:
        std::vector<BlockDef>& defs;
        std::unordered_map<std::string, MergedInto>& merged;
        std::vector<bool> gone;
        std::map<std::size_t, BlockDef> made; // where its first member was

        // `entity` and the like: the script's own, not something's property.
        static bool IsSpecial(const BlockDef& def) { return def.key.starts_with("global."); }

        void Merge(const std::vector<Member>& members, const std::string& key, const std::string& text) {
            if (members.size() < 2) return;

            BlockDef block = defs[members.front().def];
            const bool variadic = !block.slots.empty() && block.slots.back().variadic;
            // At the end, so what's saved for the other slots stays where it is; but a variadic slot has to be the last.
            const std::size_t at = block.slots.size() - (variadic ? 1 : 0);

            // Sin takes radians, Asin a value: a name that isn't right for all of them isn't shown.
            for (std::size_t i = static_cast<std::size_t>(block.firstArgument); i < at; ++i) {
                const std::string first = block.slots[i].name;
                if (std::ranges::all_of(members, [&](const Member& member) { return defs[member.def].slots[i].name == first; })) continue;
                const std::string hole = " {" + std::to_string(i) + "}", named = " " + LuaScriptCompiler::DisplayNameFromIdentifier(first) + hole;
                if (const std::size_t found = block.textArguments.find(named); found != std::string::npos) block.textArguments.replace(found, named.size(), hole);
                block.slots[i].name = "value";
            }

            SlotDef dropdown{.name = "option", .kind = SlotKind::Choice};
            for (const Member& member : members) {
                const BlockDef& def = defs[member.def];
                ChoiceDef choice{.key = MemberName(def), .text = member.label, .code = def.code};
                choice.gives = def.type;
                choice.doc = def.doc;
                for (const SlotDef& slot : def.slots) choice.types.push_back(slot.type);
                choice.types.insert(choice.types.begin() + static_cast<std::ptrdiff_t>(at), std::string());

                merged[def.key] = {key, at, choice.key};
                dropdown.choices.push_back(std::move(choice));
                gone[member.def] = true;
            }
            dropdown.defaultInput = Choice{dropdown.choices.front().key};

            block.key = key;
            block.code = "%" + std::to_string(at);
            block.slots.insert(block.slots.begin() + static_cast<std::ptrdiff_t>(at), std::move(dropdown));
            block.textName = text;
            block.textName.replace(block.textName.find(kHole), 1, "{" + std::to_string(at) + "}");
            if (variadic) {
                const std::string old = "{" + std::to_string(at) + "}";
                if (const std::size_t found = block.textArguments.find(old); found != std::string::npos)
                    block.textArguments.replace(found, old.size(), "{" + std::to_string(at + 1) + "}");
            }

            std::size_t first = members.front().def;
            for (const Member& member : members) first = std::min(first, member.def);
            made.emplace(first, std::move(block));
        }
    };
}

std::vector<BlockDef> MergeAlike(std::vector<BlockDef> defs, std::unordered_map<std::string, MergedInto>& merged) {
    Merger merger(defs, merged);
    merger.MergeFamilies();
    merger.MergeWords();
    return merger.Result();
}
}
