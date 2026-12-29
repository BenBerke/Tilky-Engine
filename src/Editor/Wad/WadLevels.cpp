#include "Headers/Editor/Wad/WadLevels.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/WadReader.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Map/MapTopology.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/TagRegistry.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace WadLevels {
    namespace {
        // ── The map as Doom stores it ───────────────────────────────────────

        struct DVertex { float x = 0, y = 0; };
        struct DLine { int v1 = 0, v2 = 0, flags = 0, special = 0, tag = 0, front = -1, back = -1; };
        struct DSide { float xoff = 0, yoff = 0; std::string upper, lower, middle; int sector = 0; };
        struct DSector { float floor = 0, ceiling = 0; std::string floorFlat, ceilingFlat; float light = 0; int special = 0, tag = 0; };
        struct DThing { float x = 0, y = 0, angle = 0; int type = 0, flags = 0; };

        struct DoomMap {
            std::vector<DVertex> vertices;
            std::vector<DLine> lines;
            std::vector<DSide> sides;
            std::vector<DSector> sectors;
            std::vector<DThing> things;
        };

        // Doom's linedef flags.
        constexpr int ML_BLOCKING = 1, ML_BLOCKMONSTERS = 2, ML_TWOSIDED = 4, ML_DONTPEGTOP = 8, ML_DONTPEGBOTTOM = 16,
                      ML_SECRET = 32, ML_SOUNDBLOCK = 64, ML_DONTDRAW = 128;
        // Doom's thing flags.
        constexpr int MTF_EASY = 1, MTF_NORMAL = 2, MTF_HARD = 4, MTF_AMBUSH = 8, MTF_NOTSINGLE = 16;

        int16_t S16(const uint8_t* p) { return static_cast<int16_t>(p[0] | (p[1] << 8)); }
        uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
        int32_t S32(const uint8_t* p) { return static_cast<int32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24)); }

        std::string Name8(const uint8_t* p) {
            std::string name;
            for (int i = 0; i < 8 && p[i] != 0; ++i) name += static_cast<char>(std::toupper(p[i]));
            return name;
        }

        bool IsMapName(const std::string& name) {
            if (name.size() == 4 && name[0] == 'E' && name[2] == 'M' && std::isdigit(static_cast<unsigned char>(name[1])) &&
                std::isdigit(static_cast<unsigned char>(name[3])))
                return true;
            return name.size() == 5 && name.rfind("MAP", 0) == 0 && std::isdigit(static_cast<unsigned char>(name[3])) &&
                   std::isdigit(static_cast<unsigned char>(name[4]));
        }

        // The lump `offset` places after the map marker `marker`, if it has the expected name.
        int MapLump(const Wad::File& wad, const int marker, const int offset, const char* name) {
            const int index = marker + offset;
            if (index >= static_cast<int>(wad.Lumps().size()) || wad.Lumps()[index].name != name) return -1;
            return index;
        }

        bool ReadMap(const Wad::File& wad, const std::string& mapName, DoomMap& map, std::string& error) {
            int marker = -1;
            for (int i = static_cast<int>(wad.Lumps().size()) - 1; i >= 0; --i)
                if (wad.Lumps()[i].name == mapName) { marker = i; break; }
            if (marker < 0) { error = "no map " + mapName; return false; }
            if (MapLump(wad, marker, 1, "TEXTMAP") >= 0) {
                error = mapName + " is a UDMF map (text format), which the converter can't read yet";
                return false;
            }
            if (MapLump(wad, marker, 11, "BEHAVIOR") >= 0) {
                error = mapName + " is a Hexen-format map, which the converter can't read yet";
                return false;
            }

            const int things = MapLump(wad, marker, 1, "THINGS"), lines = MapLump(wad, marker, 2, "LINEDEFS");
            const int sides = MapLump(wad, marker, 3, "SIDEDEFS"), vertices = MapLump(wad, marker, 4, "VERTEXES");
            const int sectors = MapLump(wad, marker, 8, "SECTORS");
            if (things < 0 || lines < 0 || sides < 0 || vertices < 0 || sectors < 0) {
                error = mapName + " isn't a Doom-format map (Hexen and UDMF maps aren't supported)";
                return false;
            }

            const auto each = [&](const int lump, const std::size_t size, const auto& read) {
                const std::uint32_t bytes = wad.Lumps()[lump].size;
                const uint8_t* data = wad.Data(lump);
                for (std::size_t at = 0; at + size <= bytes; at += size) read(data + at);
            };
            each(vertices, 4, [&](const uint8_t* p) { map.vertices.push_back({static_cast<float>(S16(p)), static_cast<float>(S16(p + 2))}); });
            each(lines, 14, [&](const uint8_t* p) {
                DLine line;
                line.v1 = U16(p);
                line.v2 = U16(p + 2);
                line.flags = U16(p + 4);
                line.special = U16(p + 6);
                line.tag = U16(p + 8);
                line.front = U16(p + 10) == 0xFFFF ? -1 : U16(p + 10);
                line.back = U16(p + 12) == 0xFFFF ? -1 : U16(p + 12);
                map.lines.push_back(line);
            });
            each(sides, 30, [&](const uint8_t* p) {
                DSide side;
                side.xoff = S16(p);
                side.yoff = S16(p + 2);
                side.upper = Name8(p + 4);
                side.lower = Name8(p + 12);
                side.middle = Name8(p + 20);
                side.sector = U16(p + 28);
                map.sides.push_back(side);
            });
            each(sectors, 26, [&](const uint8_t* p) {
                DSector sector;
                sector.floor = S16(p);
                sector.ceiling = S16(p + 2);
                sector.floorFlat = Name8(p + 4);
                sector.ceilingFlat = Name8(p + 12);
                sector.light = S16(p + 20);
                sector.special = U16(p + 22);
                sector.tag = U16(p + 24);
                map.sectors.push_back(sector);
            });
            each(things, 10, [&](const uint8_t* p) {
                DThing thing;
                thing.x = S16(p);
                thing.y = S16(p + 2);
                thing.angle = S16(p + 4);
                thing.type = U16(p + 6);
                thing.flags = U16(p + 8);
                map.things.push_back(thing);
            });

            // Out-of-range references would crash everything after this.
            const auto bad = [&](const std::string& what) { error = mapName + ": " + what; return false; };
            for (const DLine& line : map.lines) {
                if (line.v1 >= static_cast<int>(map.vertices.size()) || line.v2 >= static_cast<int>(map.vertices.size()))
                    return bad("a linedef uses a vertex that isn't there");
                if (line.front >= static_cast<int>(map.sides.size()) || line.back >= static_cast<int>(map.sides.size()))
                    return bad("a linedef uses a sidedef that isn't there");
            }
            for (const DSide& side : map.sides)
                if (side.sector >= static_cast<int>(map.sectors.size())) return bad("a sidedef uses a sector that isn't there");
            return true;
        }

        // Doom draws a sector whose outline doesn't close (its BSP never needs
        // it to); Tilky makes sectors from closed loops of walls. Each break in
        // a sector's outline gets a line across it, from where the outline
        // stops to where it carries on (nearest first, up to `maxGap` apart),
        // with the sector on its front like the lines either side. Two such
        // lines across the same gap from both sides become one two-sided line.
        std::vector<std::string> CloseSectorGaps(DoomMap& map, const float maxGap) {
            std::vector<std::string> closed;
            struct NewLine { int from, to, sector, side; };
            std::vector<NewLine> added;
            for (std::size_t s = 0; s < map.sectors.size(); ++s) {
                // The outline with the sector on the right of each line (Doom's front).
                std::map<int, int> balance; // out minus in
                std::map<int, int> sideNear;
                int lineCount = 0;
                for (const DLine& line : map.lines) {
                    const int fs = line.front >= 0 ? map.sides[line.front].sector : -1;
                    const int bs = line.back >= 0 ? map.sides[line.back].sector : -1;
                    if ((fs == static_cast<int>(s)) == (bs == static_cast<int>(s))) continue;
                    const bool front = fs == static_cast<int>(s);
                    const int from = front ? line.v1 : line.v2, to = front ? line.v2 : line.v1;
                    ++balance[from];
                    --balance[to];
                    ++lineCount;
                    sideNear[from] = sideNear[to] = front ? line.front : line.back;
                }
                // One or two lines can't hold a room: a Doom trick sector (stairs
                // builders, sound and light tricks), left as it is.
                if (lineCount < 3) continue;
                std::vector<int> ends, starts; // outline stops here / carries on from here
                for (const auto& [v, b] : balance) {
                    for (int k = 0; k < -b; ++k) ends.push_back(v);
                    for (int k = 0; k < b; ++k) starts.push_back(v);
                }
                for (const int end : ends) {
                    int best = -1;
                    float bestDistance = maxGap;
                    for (std::size_t k = 0; k < starts.size(); ++k) {
                        if (starts[k] < 0) continue;
                        const float dx = map.vertices[starts[k]].x - map.vertices[end].x, dy = map.vertices[starts[k]].y - map.vertices[end].y;
                        const float distance = std::sqrt(dx * dx + dy * dy);
                        if (distance <= bestDistance) { bestDistance = distance; best = static_cast<int>(k); }
                    }
                    if (best < 0) continue;
                    // Never on top of a two-sided line: that would split what's on either side.
                    const int a1 = end, a2 = starts[best];
                    if (std::ranges::any_of(map.lines, [&](const DLine& l) {
                            return l.back >= 0 && ((l.v1 == a1 && l.v2 == a2) || (l.v1 == a2 && l.v2 == a1));
                        }))
                        continue;
                    added.push_back({end, starts[best], static_cast<int>(s), sideNear[end]});
                    closed.push_back("closed a " + std::to_string(static_cast<int>(bestDistance + 0.5f)) + "-unit gap in sector " + std::to_string(s));
                    starts[best] = -1;
                }
            }
            std::vector<bool> used(added.size(), false);
            for (std::size_t i = 0; i < added.size(); ++i) {
                if (used[i]) continue;
                // On top of a one-sided line (E4M1's closets): that line gets a back side.
                bool merged = false;
                for (DLine& existing : map.lines) {
                    const bool same = (existing.v1 == added[i].from && existing.v2 == added[i].to) ||
                                      (existing.v1 == added[i].to && existing.v2 == added[i].from);
                    if (!same || existing.back >= 0) continue;
                    DSide back = map.sides[added[i].side];
                    back.upper = back.lower = back.middle = "-";
                    back.sector = added[i].sector;
                    map.sides.push_back(back);
                    existing.back = static_cast<int>(map.sides.size()) - 1;
                    existing.flags |= ML_TWOSIDED | ML_BLOCKING;
                    merged = true;
                    break;
                }
                if (merged) continue;
                DLine line;
                line.v1 = added[i].from;
                line.v2 = added[i].to;
                line.flags = ML_BLOCKING;
                DSide side = map.sides[added[i].side];
                side.upper = side.lower = "-";
                side.sector = added[i].sector;
                map.sides.push_back(side);
                line.front = static_cast<int>(map.sides.size()) - 1;
                for (std::size_t j = i + 1; j < added.size(); ++j)
                    if (!used[j] && added[j].from == added[i].to && added[j].to == added[i].from) {
                        DSide back = map.sides[added[j].side];
                        back.upper = back.lower = back.middle = "-";
                        back.sector = added[j].sector;
                        map.sides.back().middle = "-";
                        map.sides.push_back(back);
                        line.back = static_cast<int>(map.sides.size()) - 1;
                        line.flags = ML_TWOSIDED;
                        used[j] = true;
                        break;
                    }
                map.lines.push_back(line);
            }
            return closed;
        }

        // Wall texture names in TEXTURE1 then TEXTURE2 order, with their heights.
        struct TextureInfo {
            std::vector<std::string> order;
            std::map<std::string, int> height;
        };

        TextureInfo ReadTextureInfo(const Wad::File& wad) {
            TextureInfo info;
            for (const char* lumpName : {"TEXTURE1", "TEXTURE2"}) {
                const int lump = wad.Find(lumpName);
                if (lump < 0) continue;
                const uint8_t* data = wad.Data(lump);
                const std::uint32_t size = wad.Lumps()[lump].size;
                if (size < 4) continue;
                const int count = S32(data);
                for (int i = 0; i < count && 4 + 4 * (i + 1) <= static_cast<int>(size); ++i) {
                    const int offset = S32(data + 4 + 4 * i);
                    if (offset < 0 || offset + 16 > static_cast<int>(size)) continue;
                    const std::string name = Name8(data + offset);
                    if (info.height.contains(name)) continue;
                    info.order.push_back(name);
                    info.height[name] = S16(data + offset + 14);
                }
            }
            return info;
        }

        // Flat names in F_START ... F_END order (the order animations run in).
        std::vector<std::string> ReadFlatOrder(const Wad::File& wad) {
            std::vector<std::string> order;
            bool inside = false;
            for (const Wad::Lump& lump : wad.Lumps()) {
                if (lump.name == "F_START" || lump.name == "FF_START") { inside = true; continue; }
                if (lump.name == "F_END" || lump.name == "FF_END") { inside = false; continue; }
                if (inside && lump.size == 4096) order.push_back(lump.name);
            }
            return order;
        }

        // A WAD lump name as the import wrote its file (see WadImport's SafeFileName).
        std::string SafeFileName(const std::string& name) {
            std::string safe;
            for (const char c : name) {
                const bool bad = static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
                safe += bad ? '^' : c;
            }
            while (!safe.empty() && (safe.back() == '.' || safe.back() == ' ')) safe.back() = '_';
            if (safe.empty()) safe = "_";
            std::string upper = safe;
            std::ranges::transform(upper, upper.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
            static const std::vector<std::string> kDeviceNames = {
                "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
            };
            if (std::ranges::find(kDeviceNames, upper) != kDeviceNames.end()) safe += '_';
            return safe;
        }

        Vector2 ToTilky(const DVertex& v) { return {-v.x, v.y}; }

        // >0: `p` is on the left of a -> b, as plotted with x right and y up.
        float Cross(const Vector2 a, const Vector2 b, const Vector2 p) {
            return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        }

        // ── UMAPINFO ────────────────────────────────────────────────────────
        // The per-map info lump of Doom ports (an add-on WAD's next map,
        // music, sky...). Parsed into {"MAP01": {"next": [["MAP02"]], ...}}:
        // key lower case, one entry per time the key is given, each the list
        // of its comma-separated values (strings, or numbers).

        json ParseUmapinfo(const std::string& text, std::string& error) {
            struct Token {
                enum Kind { Word, Text, Number, Symbol, End } kind = End;
                std::string value;
            };
            std::size_t at = 0;
            const auto next = [&]() -> Token {
                while (at < text.size()) {
                    const char c = text[at];
                    if (std::isspace(static_cast<unsigned char>(c))) { ++at; continue; }
                    if (text.compare(at, 2, "//") == 0) { while (at < text.size() && text[at] != '\n') ++at; continue; }
                    if (text.compare(at, 2, "/*") == 0) {
                        const std::size_t end = text.find("*/", at + 2);
                        at = end == std::string::npos ? text.size() : end + 2;
                        continue;
                    }
                    break;
                }
                if (at >= text.size()) return {};
                const char c = text[at];
                if (c == '"') {
                    std::string value;
                    for (++at; at < text.size() && text[at] != '"'; ++at) {
                        if (text[at] == '\\' && at + 1 < text.size()) ++at;
                        value += text[at];
                    }
                    ++at;
                    return {Token::Text, value};
                }
                if (std::isdigit(static_cast<unsigned char>(c)) || ((c == '-' || c == '+' || c == '.') && at + 1 < text.size() &&
                                                                    std::isdigit(static_cast<unsigned char>(text[at + 1])))) {
                    const std::size_t start = at++;
                    while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '.')) ++at;
                    return {Token::Number, text.substr(start, at - start)};
                }
                if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                    const std::size_t start = at;
                    while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_')) ++at;
                    return {Token::Word, text.substr(start, at - start)};
                }
                ++at;
                return {Token::Symbol, std::string(1, c)};
            };
            const auto lower = [](std::string value) {
                std::ranges::transform(value, value.begin(), [](const unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                return value;
            };
            const auto upper = [](std::string value) {
                std::ranges::transform(value, value.begin(), [](const unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
                return value;
            };

            json maps = json::object();
            Token token = next();
            while (token.kind != Token::End) {
                if (token.kind != Token::Word || lower(token.value) != "map") { error = "expected 'map', found '" + token.value + "'"; return maps; }
                const Token name = next();
                if (name.kind != Token::Word && name.kind != Token::Text) { error = "a map has no name"; return maps; }
                json& entry = maps[upper(name.value)];
                if (!entry.is_object()) entry = json::object();
                if (const Token open = next(); open.value != "{") { error = upper(name.value) + ": expected '{'"; return maps; }

                token = next();
                while (token.kind != Token::End && token.value != "}") {
                    if (token.kind != Token::Word) { error = upper(name.value) + ": unexpected '" + token.value + "'"; return maps; }
                    const std::string key = lower(token.value);
                    if (const Token equals = next(); equals.value != "=") { error = upper(name.value) + ": expected '=' after " + key; return maps; }
                    json values = json::array();
                    for (;;) {
                        const Token value = next();
                        if (value.kind == Token::Number) {
                            try { values.push_back(std::stod(value.value)); }
                            catch (...) { values.push_back(value.value); }
                        }
                        else if (value.kind == Token::Text || value.kind == Token::Word) values.push_back(value.value);
                        else { error = upper(name.value) + ": " + key + " has no value"; return maps; }
                        token = next();
                        if (token.value != ",") break;
                    }
                    entry[key].push_back(std::move(values));
                }
                if (token.kind == Token::End) { error = upper(name.value) + ": missing '}'"; return maps; }
                token = next();
            }
            return maps;
        }

        // UMAPINFO's actor names (bossaction) as Doom thing numbers.
        int UmapinfoThingNumber(std::string name) {
            std::ranges::transform(name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            static const std::map<std::string, int> kThings = {
                {"zombieman", 3004}, {"shotgunguy", 9}, {"chaingunguy", 65}, {"wolfensteinss", 84}, {"doomimp", 3001},
                {"demon", 3002}, {"spectre", 58}, {"lostsoul", 3006}, {"cacodemon", 3005}, {"hellknight", 69},
                {"baronofhell", 3003}, {"arachnotron", 68}, {"painelemental", 71}, {"revenant", 66}, {"fatso", 67},
                {"archvile", 64}, {"spidermastermind", 7}, {"cyberdemon", 16}, {"bossbrain", 88}, {"commanderkeen", 72},
            };
            const auto it = kThings.find(name);
            return it != kThings.end() ? it->second : -1;
        }

        // ── The converter ───────────────────────────────────────────────────

        // Doom's 35 tics a second.
        constexpr float TIC = 1.0f / 35.0f;

        class Converter {
        public:
            Converter(const Wad::File& wad, const json& recipe, const std::string& mapName, const Options& options, MapResult& result)
            : wad(wad), recipe(recipe), mapName(mapName), options(options), result(result) {}

            void Run();

        private:
            const Wad::File& wad;
            const json& recipe;
            const std::string mapName;
            const Options& options;
            MapResult& result;

            DoomMap map;
            TextureInfo textures;
            std::vector<std::string> flatOrder;
            Level level;

            std::vector<std::vector<ID>> lineWalls;   // per Doom linedef: the walls made from it
            std::vector<ID> lineLinedef;              // per Doom linedef: the Tilky linedef made from it, or INVALID_ID
            std::vector<std::vector<ID>> sectorParts; // per Doom sector: its Tilky sectors
            std::map<ID, int> tilkyToDoom;
            std::map<int, std::vector<ID>> teleportDestinations; // per Doom sector
            std::map<std::string, int> skipped;
            ID exitEntity = INVALID_ID, secretExitEntity = INVALID_ID;
            int nextDispatchNumber = 1;
            std::set<std::string> missingTextures;
            // Per "<WAD folder>/<kind>": upper-case file name -> Assets-relative
            // path, found anywhere below it (the import may sort into subfolders).
            mutable std::map<std::string, std::map<std::string, std::string>> artIndex;
            std::set<std::string> missingLevels; // game WAD levels an add-on's exits lead to that don't exist
            // This map's entry of the recipe's "maps", with the WAD's UMAPINFO
            // laid over it (see BuildMapInfo).
            json mapInfo = json::object();

            void BuildMapInfo();

            // ── Small helpers ──

            void Skip(const std::string& what) { ++skipped[what]; }
            void Warn(const std::string& what) { result.warnings.push_back(what); }

            const json& Section(const char* name) const {
                static const json empty = json::object();
                const auto it = recipe.find(name);
                return it != recipe.end() && it->is_object() ? *it : empty;
            }

            std::string Str(const json& object, const char* key, const std::string& fallback = {}) const {
                const auto it = object.find(key);
                return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
            }
            float Num(const json& object, const char* key, const float fallback) const {
                const auto it = object.find(key);
                return it != object.end() && it->is_number() ? it->get<float>() : fallback;
            }
            bool Bool(const json& object, const char* key, const bool fallback = false) const {
                const auto it = object.find(key);
                return it != object.end() && it->is_boolean() ? it->get<bool>() : fallback;
            }

            std::string Sound(const char* key) const { return Str(Section("sounds"), key); }

            TagId Tag(const std::string& name) const { return name.empty() ? 0 : TagRegistry::GetOrCreate(name); }
            TagId TagOf(const char* role, const char* fallback) const { return Tag(Str(Section("tags"), role, fallback)); }

            std::string LevelName(const std::string& map) const {
                return options.levelPrefix.empty() ? map : options.levelPrefix + " " + map;
            }

            // An exit's level for the map `next`: this WAD's level of it; for
            // an add-on WAD, the game WAD's level of a map it doesn't have;
            // anything else (the kit's menu) as it is.
            std::string ExitLevel(const std::string& next) {
                if (options.ownMaps.empty()) return wad.Find(next) >= 0 ? LevelName(next) : next;
                if (std::ranges::find(options.ownMaps, next) != options.ownMaps.end()) return LevelName(next);
                if (!IsMapName(next) || wad.Find(next) < 0) return next;

                const std::string name = options.baseLevelPrefix.empty() ? next : options.baseLevelPrefix + " " + next;
                if (!fs::exists(ProjectManager::GetAssetsPath() / options.baseLevelsFolder / (name + ".bson")) && missingLevels.insert(name).second)
                    Warn("the exit to " + next + " leads to the game WAD's level " + name + ", which isn't in " + options.baseLevelsFolder +
                         " (turn the game WAD's maps into levels to make it)");
                return name;
            }

            // Every file under `<folder>/<kind>`, at any depth, read once.
            // Where a name is there twice (an import before sorting, then a
            // sorted one), the deeper file wins: it is the newer layout.
            const std::map<std::string, std::string>& ArtIndex(const std::string& folder, const char* kind) const {
                const std::string key = folder + "/" + kind;
                if (const auto found = artIndex.find(key); found != artIndex.end()) return found->second;

                std::map<std::string, std::string>& index = artIndex[key];
                std::map<std::string, int> depth;
                const fs::path root = ProjectManager::GetAssetsPath() / fs::path(std::u8string(key.begin(), key.end()));
                std::error_code ec;
                for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                    if (!it->is_regular_file(ec)) continue;
                    const std::u8string name8 = it->path().filename().u8string();
                    std::string name(name8.begin(), name8.end());
                    std::ranges::transform(name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    const std::u8string relative8 = it->path().lexically_relative(root).generic_u8string();
                    const std::string relative(relative8.begin(), relative8.end());
                    const int level = static_cast<int>(std::ranges::count(relative, '/'));
                    const auto [old, added] = depth.try_emplace(name, level);
                    if (!added) {
                        if (level < old->second || (level == old->second && key + "/" + relative > index[name])) continue;
                        old->second = level;
                    }
                    index[name] = key + "/" + relative;
                }
                return index;
            }

            // `<folder>/<kind>/.../<NAME><extension>` from the first WAD folder
            // that has it with any of `extensions` (an add-on's own folder, then
            // its game WAD's); empty when none does.
            std::string FindArt(const char* kind, const std::string& name, const std::initializer_list<const char*> extensions) const {
                std::vector<const std::string*> folders = {&options.wadFolder};
                for (const std::string& folder : options.fallbackWadFolders) folders.push_back(&folder);
                for (const std::string* folder : folders) {
                    const std::map<std::string, std::string>& index = ArtIndex(*folder, kind);
                    for (const char* extension : extensions) {
                        std::string file = SafeFileName(name) + extension;
                        std::ranges::transform(file, file.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
                        if (const auto found = index.find(file); found != index.end()) return found->second;
                    }
                }
                return {};
            }

            std::string WallTexture(const std::string& name) {
                if (name.empty() || name == "-") return {};
                const std::string path = FindArt("Walls", name, {".png"});
                if (!path.empty()) return path;
                if (missingTextures.insert(name).second) Warn("texture " + name + " isn't in " + options.wadFolder + "/Walls");
                return options.wadFolder + "/Walls/" + SafeFileName(name) + ".png";
            }
            std::string FlatTexture(const std::string& name) {
                const std::string path = FindArt("Flats", name, {".png"});
                if (!path.empty()) return path;
                if (missingTextures.insert(name).second) Warn("flat " + name + " isn't in " + options.wadFolder + "/Flats");
                return options.wadFolder + "/Flats/" + SafeFileName(name) + ".png";
            }

            bool IsSkyFlat(const std::string& flat) const { return flat == Str(recipe, "skyFlat", "F_SKY1"); }

            static Event MakeEvent(EventPayload payload, std::vector<DirectCall> calls, const uint32_t maxTriggers = 0) {
                Event event;
                event.payload = std::move(payload);
                event.useTag = false;
                event.calls = std::move(calls);
                event.maxTriggers = maxTriggers;
                return event;
            }
            static Dispatch MakeDispatch(const std::string& name, DispatchPayload payload, const float delay = 0.0f) {
                Dispatch dispatch;
                dispatch.payload = std::move(payload);
                dispatch.name = name;
                dispatch.useTag = false;
                dispatch.delay = delay;
                return dispatch;
            }
            static DirectCall Call(const CallTarget target, const ID id, const std::string& dispatch) {
                DirectCall call;
                call.target = target;
                call.targetID = id;
                call.dispatch = dispatch;
                return call;
            }
            static DirectCall CallSelf(const std::string& dispatch) { return Call(CallTarget::SELF, INVALID_ID, dispatch); }

            SectorFloor& FloorOf(const ID sectorID) { return level.GetSector(sectorID)->floors.front(); }

            // The Tilky sectors of Doom sectors with this tag.
            std::vector<ID> TaggedSectors(const int tag) const {
                std::vector<ID> out;
                if (tag == 0) return out;
                for (std::size_t s = 0; s < map.sectors.size(); ++s)
                    if (map.sectors[s].tag == tag)
                        for (const ID id : sectorParts[s]) out.push_back(id);
                return out;
            }

            // ── Stages ──
            void BuildGeometry();
            void MapSectors();
            void SetSectorLooks();
            void SetWallTextures();
            void ApplyAnimations();
            void SectorTypes();
            void LineSpecials();
            void PlaceThings();
            void MakeExits();
            void BossDeaths();
            void WorldSettings();
            void CheckScripts();

            // Specials
            struct Trigger {
                char kind = 'W'; // W, S, G or D
                bool repeat = false;
                bool monsters = false;
                bool monstersOnly = false;
                bool player = true;
            };
            std::optional<Trigger> ParseTrigger(const std::string& text) const;
            // Adds the dispatches `action` needs to the sectors and returns the calls that run them.
            std::vector<DirectCall> BuildAction(const json& action, int lineIndex, const std::vector<ID>& targets, const std::string& label);
            void AddTrigger(int lineIndex, const Trigger& trigger, std::vector<DirectCall> calls, bool isExit, bool frontOnly);
            std::vector<ID> ManualDoorSectors(int lineIndex) const;
            bool LineIsDoomFront(const Wall& wall, int lineIndex, bool& frontIsTilkyFront) const;

            // MapQueries::FindSectorContainingPoint's full scan (the smallest
            // sector containing the point wins, the first of equal ones), with
            // a bounding-box test first: an add-on WAD's map can have thousands
            // of sectors, asked about once for every wall. Same answers.
            struct SectorBox { float minX, minY, maxX, maxY, area; };
            mutable std::vector<SectorBox> sectorBoxes;
            mutable const Sector* boxedSectors = nullptr; // what sectorBoxes were made from
            int FindSector(Vector2 point) const;
            std::string NewDispatchName(const std::string& label) { return label + " " + std::to_string(nextDispatchNumber++); }

            // One door (lift) dispatch per kind of door on a sector, so a door's
            // lines on both sides drive the same door and its Toggle works. A
            // different door on the same sector (special 1 and 31 are both
            // "Door") gets a name of its own.
            std::string SharedDispatch(SectorFloor& floor, const std::string& label, const DispatchPayload& payload) {
                for (int n = 1;; ++n) {
                    const std::string name = n == 1 ? label : label + " " + std::to_string(n);
                    const auto it = std::ranges::find_if(floor.dispatches, [&](const Dispatch& d) { return d.name == name; });
                    if (it == floor.dispatches.end()) {
                        floor.dispatches.push_back(MakeDispatch(name, payload));
                        return name;
                    }
                    if (it->payload == payload) return name;
                }
            }

            std::vector<DirectCall> DoorAction(const json& action, const std::vector<ID>& targets, const std::string& label);
            std::vector<DirectCall> FloorAction(const json& action, int lineIndex, const std::vector<ID>& targets, const std::string& label, bool ceiling);
            std::vector<DirectCall> LiftAction(const json& action, int lineIndex, const std::vector<ID>& targets, const std::string& label);
            std::vector<DirectCall> CrusherAction(const json& action, const std::vector<ID>& targets);
            std::vector<DirectCall> StairsAction(const json& action, const std::vector<ID>& targets, const std::string& label);
            std::vector<DirectCall> LightAction(const json& action, const std::vector<ID>& targets, const std::string& label);
            std::vector<DirectCall> DonutAction(const json& action, const std::vector<ID>& targets, const std::string& label);
            void TeleportLine(int lineIndex, const Trigger& trigger, const json& action);
            void ScrollLine(int lineIndex, const json& action);
            void TextureChange(const json& action, int lineIndex, ID target, float destination, bool ceiling, std::vector<DispatchFlow>& flows, std::vector<Dispatch>& extra, const std::string& name);

            std::vector<int> DoomNeighbours(int sector) const;
            std::optional<int> DoomSectorOf(ID tilkySector) const {
                const auto it = tilkyToDoom.find(tilkySector);
                if (it == tilkyToDoom.end()) return std::nullopt;
                return it->second;
            }
            float ShortestLowerTexture(int doomSector) const;
            void ApplySectorPreset(ID sectorID, const std::string& preset, bool wholeSector);
            bool HasPreset(ID sectorID, const std::string& preset) const;
        };

        // ── Geometry ────────────────────────────────────────────────────────

        void Converter::BuildGeometry() {
            lineWalls.assign(map.lines.size(), {});
            lineLinedef.assign(map.lines.size(), INVALID_ID);

            for (std::size_t i = 0; i < map.lines.size(); ++i) {
                const DLine& line = map.lines[i];
                const Vector2 a = ToTilky(map.vertices[line.v1]), b = ToTilky(map.vertices[line.v2]);
                if (std::abs(a.x - b.x) < 0.001f && std::abs(a.y - b.y) < 0.001f) continue;
                if (line.front < 0) { Warn("linedef " + std::to_string(i) + " has no front sidedef: left out"); continue; }

                const DSide& front = map.sides[line.front];
                const DSide* back = line.back >= 0 ? &map.sides[line.back] : nullptr;
                const std::string name = "L" + std::to_string(i);

                // Both sides the same sector: no wall to draw. A line inside a room
                // only matters for its special or for blocking, as a linedef.
                if (back != nullptr && back->sector == front.sector && front.middle == "-" && back->middle == "-") {
                    if (line.special == 0 && (line.flags & ML_BLOCKING) == 0) continue;
                    Linedef linedef(a, b);
                    linedef.id = level.nextLinedefID++;
                    linedef.name = name;
                    if ((line.flags & ML_BLOCKING) != 0) linedef.collisionFilter = CollisionFilter{CollisionFilterMode::IGNORE_TAGS, {}};
                    linedef.blocksPathfinders = (line.flags & ML_BLOCKMONSTERS) != 0;
                    lineLinedef[i] = linedef.id;
                    level.linedefs.push_back(linedef);
                    continue;
                }

                Wall wall(a, b, {1, 1, 1, 1});
                wall.id = level.nextWallID++;
                wall.name = name;
                wall.SetFlag(Wall::WallFlag::BLOCKS_PATHFINDERS, (line.flags & ML_BLOCKMONSTERS) != 0);
                wall.SetFlag(Wall::WallFlag::BLOCKS_SOUND, (line.flags & ML_SOUNDBLOCK) != 0);
                // Doom's "never on the automap". Tilky's nearest: off the map until seen.
                if ((line.flags & ML_DONTDRAW) != 0) wall.automap |= WALL_AUTOMAP_SECRET;
                // Built a -> b, Doom's front is on the left (Cross > 0): see LineIsDoomFront.
                // A one-sided line has nothing behind it.
                if (back == nullptr) wall.SetFlag(Wall::WallFlag::FRONT_VOID, true);
                level.walls.push_back(wall);
            }

            if (!MapTopology::RebuildSectorsFromWalls(level)) throw std::runtime_error("the walls couldn't be made into sectors");

            for (const Wall& wall : level.walls) {
                const int index = std::atoi(wall.name.c_str() + 1);
                if (index >= 0 && index < static_cast<int>(lineWalls.size())) lineWalls[index].push_back(wall.id);
            }
        }

        int Converter::FindSector(const Vector2 point) const {
            // Made again whenever the sectors change (they are built once, in BuildGeometry).
            if (boxedSectors != level.sectors.data() || sectorBoxes.size() != level.sectors.size()) {
                sectorBoxes.clear();
                sectorBoxes.reserve(level.sectors.size());
                for (const Sector& sector : level.sectors) {
                    SectorBox box{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                                  Geometry::PolygonAreaAbs(sector.vertices)};
                    // Holes lie inside the outline, so the outline bounds the sector.
                    for (const Vector2& v : sector.vertices) {
                        box.minX = std::min(box.minX, v.x);
                        box.minY = std::min(box.minY, v.y);
                        box.maxX = std::max(box.maxX, v.x);
                        box.maxY = std::max(box.maxY, v.y);
                    }
                    sectorBoxes.push_back(box);
                }
                boxedSectors = level.sectors.data();
            }

            constexpr float SLACK = 0.01f; // a point on the outline still gets the exact test
            int best = -1;
            float bestArea = std::numeric_limits<float>::max();
            for (int i = 0; i < static_cast<int>(sectorBoxes.size()); ++i) {
                const SectorBox& box = sectorBoxes[i];
                if (point.x < box.minX - SLACK || point.x > box.maxX + SLACK || point.y < box.minY - SLACK || point.y > box.maxY + SLACK) continue;
                if (box.area >= bestArea) continue; // can't win
                if (!Geometry::IsPointInPolygon(level.sectors[i].vertices, level.sectors[i].innerLoops, point)) continue;
                best = i;
                bestArea = box.area;
            }
            return best;
        }

        // Whether the Doom front sidedef faces the wall's front sector (Tilky's
        // front is where Cross < 0, see BuildGeometry's FRONT_VOID).
        bool Converter::LineIsDoomFront(const Wall& wall, const int lineIndex, bool& frontIsTilkyFront) const {
            const DLine& line = map.lines[lineIndex];
            const Vector2 a = ToTilky(map.vertices[line.v1]), b = ToTilky(map.vertices[line.v2]);
            // A point on the Doom front side: Doom's front is right of v1 -> v2,
            // which is the left once x is mirrored.
            const Vector2 middle = (a + b) * 0.5f;
            const Vector2 dir = (b - a) / std::max(0.001f, std::sqrt((b - a).x * (b - a).x + (b - a).y * (b - a).y));
            const Vector2 frontPoint = {middle.x - dir.y, middle.y + dir.x};
            // The engine's own rule (EventSystem's OnWallFront): the front is the
            // side its front sector is on, found by a probe off the normal side.
            const Vector2 wallMiddle = (wall.start + wall.end) * 0.5f;
            const int probe = FindSector(wallMiddle + wall.normal * 0.01f);
            const ID probeSector = probe >= 0 ? level.sectors[probe].id : INVALID_ID;
            const bool frontIsNormalSide = probeSector != wall.backSector || wall.backSector == INVALID_ID;
            frontIsTilkyFront = (Cross(wall.start, wall.end, frontPoint) >= 0.0f) == frontIsNormalSide;
            return true;
        }

        void Converter::MapSectors() {
            std::map<ID, std::map<int, int>> votes;
            for (std::size_t i = 0; i < map.lines.size(); ++i) {
                const DLine& line = map.lines[i];
                for (const ID wallID : lineWalls[i]) {
                    const Wall* wall = MapQueries::GetWallByID(level, wallID);
                    if (wall == nullptr) continue;
                    bool frontIsTilkyFront = true;
                    LineIsDoomFront(*wall, static_cast<int>(i), frontIsTilkyFront);
                    const ID doomFrontSide = frontIsTilkyFront ? wall->frontSector : wall->backSector;
                    const ID doomBackSide = frontIsTilkyFront ? wall->backSector : wall->frontSector;
                    if (doomFrontSide != INVALID_ID) votes[doomFrontSide][map.sides[line.front].sector]++;
                    if (doomBackSide != INVALID_ID && line.back >= 0) votes[doomBackSide][map.sides[line.back].sector]++;
                }
            }

            sectorParts.assign(map.sectors.size(), {});
            int mixed = 0;
            for (const Sector& sector : level.sectors) {
                const auto it = votes.find(sector.id);
                if (it == votes.end()) {
                    // Enclosed by walls whose faces all belong elsewhere: use the sector under its middle.
                    Warn("Tilky sector " + std::to_string(sector.id) + " has no Doom sector; it gets the first one's");
                    tilkyToDoom[sector.id] = 0;
                    sectorParts[0].push_back(sector.id);
                    continue;
                }
                int best = -1, bestCount = 0;
                for (const auto& [s, n] : it->second) if (n > bestCount) { best = s; bestCount = n; }
                if (it->second.size() > 1) ++mixed;
                tilkyToDoom[sector.id] = best;
                sectorParts[best].push_back(sector.id);
            }
            if (mixed > 0) Warn(std::to_string(mixed) + " sectors had walls of more than one Doom sector (unclosed or overlapping sectors in the map)");
            for (std::size_t s = 0; s < map.sectors.size(); ++s)
                if (sectorParts[s].empty()) Warn("Doom sector " + std::to_string(s) + " didn't become a sector");
        }

        void Converter::SetSectorLooks() {
            // Sectors a door line opens from its back: shut now, open later.
            std::set<int> manualDoors;
            for (const DLine& line : map.lines)
                if (line.special != 0 && line.back >= 0) {
                    const auto it = Section("lineSpecials").find(std::to_string(line.special));
                    if (it != Section("lineSpecials").end() && Str(*it, "trigger").starts_with("D")) manualDoors.insert(map.sides[line.back].sector);
                }

            for (Sector& sector : level.sectors) {
                const int doomIndex = tilkyToDoom[sector.id];
                const DSector& d = map.sectors[doomIndex];
                sector.name = "S" + std::to_string(tilkyToDoom[sector.id]);
                sector.light = {d.light, d.light, d.light};
                SectorFloor& floor = sector.floors.front();
                floor.floor.height = d.floor;
                // The loader refuses floor >= ceiling: a shut door gets a hair of room.
                floor.ceiling.height = std::max(d.ceiling, d.floor + 0.01f);
                floor.floor.texture = SurfaceTexture{};
                floor.ceiling.texture = SurfaceTexture{};
                // Hidden: white, alpha 0, on every frame (an empty one if untextured).
                constexpr Vector4 HIDDEN = {1.0f, 1.0f, 1.0f, 0.0f};
                if (IsSkyFlat(d.floorFlat)) floor.floor.texture.SetColor(HIDDEN);
                else floor.floor.texture.Set(FlatTexture(d.floorFlat));
                if (IsSkyFlat(d.ceilingFlat)) floor.ceiling.texture.SetColor(HIDDEN); // the sky shows through
                else floor.ceiling.texture.Set(FlatTexture(d.ceilingFlat));
                // A sky sector with no height that nothing opens is Doom's way of
                // cutting the sky off at a map's edge: Doom draws sky from its
                // floor up, so its floor goes too and the sky shows behind it.
                if (IsSkyFlat(d.ceilingFlat) && d.ceiling <= d.floor && d.tag == 0 && !manualDoors.contains(doomIndex))
                    floor.floor.texture.SetColor(HIDDEN);

                // Liquids by their flat: splashes and no blood stains (LiquidSplashes.lua).
                for (const auto& [prefix, tags] : Section("flatTags").items())
                    if (d.floorFlat.rfind(prefix, 0) == 0 && tags.is_array())
                        for (const json& tag : tags)
                            if (tag.is_string()) floor.tagIds.push_back(Tag(tag.get<std::string>()));
            }
        }

        void Converter::SetWallTextures() {
            const auto setPiece = [&](WallSurface& surface, const std::string& texture, const DSide& side, const WallTextureAnchor anchor,
                                      const float extraU) {
                surface = WallSurface{};
                const std::string path = WallTexture(texture);
                if (path.empty()) return;
                TextureFrame frame;
                frame.texture = path;
                frame.textureOffset = {side.xoff + extraU, side.yoff};
                surface.texture.frames.push_back(frame);
                surface.anchor = anchor;
            };

            for (std::size_t i = 0; i < map.lines.size(); ++i) {
                const DLine& line = map.lines[i];
                const Vector2 la = ToTilky(map.vertices[line.v1]), lb = ToTilky(map.vertices[line.v2]);
                for (const ID wallID : lineWalls[i]) {
                    Wall* wall = MapQueries::GetWallByID(level, wallID);
                    if (wall == nullptr) continue;
                    wall->color = {1, 1, 1, 1};
                    wall->top = wall->bottom = wall->middle = WallSurface{};

                    bool frontIsTilkyFront = true;
                    LineIsDoomFront(*wall, static_cast<int>(i), frontIsTilkyFront);

                    // U starts at the end on the viewer's left (Rendering.vs.glsl): seen
                    // from the side the wall's normal (-dir.y, dir.x) points to, the
                    // start, else the end. A piece of a split linedef carries on from
                    // where the whole line's texture would be there.
                    const auto extraU = [&](const bool doomFrontSide) {
                        const Vector2 middle = (la + lb) * 0.5f;
                        const Vector2 d = lb - la;
                        const float length = std::max(0.001f, std::sqrt(d.x * d.x + d.y * d.y));
                        const Vector2 dir = d / length;
                        const Vector2 sidePoint = doomFrontSide ? Vector2{middle.x - dir.y, middle.y + dir.x} : Vector2{middle.x + dir.y, middle.y - dir.x};
                        const auto origin = [&](const Vector2 s, const Vector2 e) {
                            const Vector2 v = e - s;
                            const Vector2 normal = {-v.y, v.x};
                            const float side = (sidePoint.x - s.x) * normal.x + (sidePoint.y - s.y) * normal.y;
                            return side > 0.0f ? s : e;
                        };
                        const Vector2 lineOrigin = origin(la, lb);
                        const Vector2 pieceOrigin = origin(wall->start, wall->end);
                        const Vector2 gap = pieceOrigin - lineOrigin;
                        return std::sqrt(gap.x * gap.x + gap.y * gap.y);
                    };

                    const bool upperUnpegged = (line.flags & ML_DONTPEGTOP) != 0, lowerUnpegged = (line.flags & ML_DONTPEGBOTTOM) != 0;
                    const DSide& front = map.sides[line.front];
                    if (line.back < 0) {
                        setPiece(wall->top, front.middle, front, lowerUnpegged ? WallTextureAnchor::BottomEdge : WallTextureAnchor::TopEdge, extraU(true));
                        continue;
                    }
                    const DSide& back = map.sides[line.back];
                    const DSector& fs = map.sectors[front.sector];
                    const DSector& bs = map.sectors[back.sector];
                    const bool bothSky = IsSkyFlat(fs.ceilingFlat) && IsSkyFlat(bs.ceilingFlat);

                    // Upper: seen from the side with the higher ceiling.
                    {
                        const DSide* side = fs.ceiling > bs.ceiling ? &front : bs.ceiling > fs.ceiling ? &back : nullptr;
                        if (side == nullptr || side->upper == "-") {
                            const DSide* other = side == &front ? &back : &front;
                            if (other->upper != "-") side = other;
                        }
                        // Between two sky ceilings Doom draws sky, not the upper texture:
                        // the top piece goes, the step below it stays.
                        if (bothSky) wall->top.texture.SetColor({1.0f, 1.0f, 1.0f, 0.0f});
                        if (side != nullptr && !bothSky)
                            setPiece(wall->top, side->upper, *side, upperUnpegged ? WallTextureAnchor::TopEdge : WallTextureAnchor::BottomEdge,
                                     extraU(side == &front));
                    }
                    // Lower: seen from the side with the lower floor.
                    {
                        const DSide* side = fs.floor < bs.floor ? &front : bs.floor < fs.floor ? &back : nullptr;
                        if (side == nullptr || side->lower == "-") {
                            const DSide* other = side == &front ? &back : &front;
                            if (other->lower != "-") side = other;
                        }
                        if (side != nullptr)
                            setPiece(wall->bottom, side->lower, *side, lowerUnpegged ? WallTextureAnchor::SectorCeiling : WallTextureAnchor::TopEdge,
                                     extraU(side == &front));
                    }
                    // Middle (grates, bars): both sides see it.
                    {
                        const DSide& side = front.middle != "-" ? front : back;
                        setPiece(wall->middle, side.middle, side, lowerUnpegged ? WallTextureAnchor::BottomEdge : WallTextureAnchor::TopEdge,
                                 extraU(&side == &front));
                        wall->SetFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION, (line.flags & ML_BLOCKING) != 0);
                    }
                    (void)frontIsTilkyFront;
                }
            }
        }

        // Doom's animated flats and walls: every texture in a range shows the
        // range in turn, starting from itself.
        void Converter::ApplyAnimations() {
            const auto& animations = recipe.find("animations");
            if (animations == recipe.end() || !animations->is_array()) return;

            struct Range { std::vector<std::string> names; float duration; };
            std::map<std::string, std::pair<const Range*, int>> wallFrames, flatFrames; // texture -> range, index
            std::vector<Range> ranges;
            ranges.reserve(animations->size());
            for (const json& animation : *animations) {
                const bool flat = Bool(animation, "flat");
                const std::string first = Str(animation, "first"), last = Str(animation, "last");
                const std::vector<std::string>& order = flat ? flatOrder : textures.order;
                const auto a = std::ranges::find(order, first), b = std::ranges::find(order, last);
                if (a == order.end() || b == order.end() || b < a) continue; // not in this WAD
                ranges.push_back({std::vector<std::string>(a, b + 1), Num(animation, "tics", 8.0f) * TIC});
            }
            for (const Range& range : ranges) {
                const bool flat = std::ranges::find(flatOrder, range.names.front()) != flatOrder.end() &&
                                  std::ranges::find(textures.order, range.names.front()) == textures.order.end();
                for (int i = 0; i < static_cast<int>(range.names.size()); ++i)
                    (flat ? flatFrames : wallFrames)[range.names[i]] = {&range, i};
            }

            const auto animate = [&](SurfaceTexture& texture, const std::map<std::string, std::pair<const Range*, int>>& frames, const bool flat) {
                if (texture.frames.size() != 1) return;
                const std::string path = texture.frames[0].texture;
                const std::string stem = fs::path(path).stem().string();
                const auto it = frames.find(stem);
                if (it == frames.end()) return;
                const TextureFrame base = texture.frames[0];
                const Range& range = *it->second.first;
                texture.frames.clear();
                for (std::size_t k = 0; k < range.names.size(); ++k) {
                    TextureFrame frame = base;
                    const std::string& name = range.names[(it->second.second + k) % range.names.size()];
                    frame.texture = flat ? FlatTexture(name) : WallTexture(name);
                    frame.duration = range.duration;
                    texture.frames.push_back(frame);
                }
                texture.animation = TextureAnimationMode::Loop;
            };

            for (Sector& sector : level.sectors)
                for (SectorFloor& floor : sector.floors) {
                    animate(floor.floor.texture, flatFrames, true);
                    animate(floor.ceiling.texture, flatFrames, true);
                }
            for (Wall& wall : level.walls)
                for (WallSurface* surface : {&wall.top, &wall.middle, &wall.bottom}) animate(surface->texture, wallFrames, false);
        }

        // ── Sector types ────────────────────────────────────────────────────

        bool Converter::HasPreset(const ID sectorID, const std::string& preset) const {
            const Sector* sector = level.GetSector(sectorID);
            if (sector == nullptr) return false;
            if (sector->presetLink.preset == preset) return true;
            for (const SectorFloor& floor : sector->floors) if (floor.presetLink.preset == preset) return true;
            return false;
        }

        void Converter::ApplySectorPreset(const ID sectorID, const std::string& preset, const bool wholeSector) {
            Sector* sector = level.GetSector(sectorID);
            if (sector == nullptr || preset.empty()) return;
            const SectorPreset::Data* data = SectorPreset::Get(preset);
            if (data == nullptr) { Skip("missing preset " + preset); return; }
            // A sector takes one preset of its own plus one per floor: scripts and
            // light need the sector's, events and tags fit the floor's.
            const bool needsSector = (data->parts & (SECTOR_PRESET_SCRIPTS | SECTOR_PRESET_LIGHT)) != 0;
            const int target = needsSector || wholeSector ? SectorPreset::kWholeSector : 0;
            if (target == SectorPreset::kWholeSector && sector->presetLink.IsLinked() && sector->presetLink.preset != preset) {
                Warn("sector " + sector->name + " already follows " + sector->presetLink.preset + ": " + preset + " left out");
                return;
            }
            if (target == 0 && sector->floors.front().presetLink.IsLinked() && sector->floors.front().presetLink.preset != preset) {
                if (!sector->presetLink.IsLinked() && !needsSector) {
                    SectorPreset::Apply(*sector, SectorPreset::kWholeSector, preset, *data);
                    SectorPreset::MarkSecretWalls(level, sectorID, *data);
                    return;
                }
                Warn("sector " + sector->name + " already follows two presets: " + preset + " left out");
                return;
            }
            // Applying replaces the parts it holds: keep what is there already.
            SectorFloor& floor = sector->floors.front();
            const std::vector<Event> events = floor.events;
            const std::vector<Dispatch> dispatches = floor.dispatches;
            const std::vector<uint16_t> tags = floor.tagIds;
            SectorPreset::Apply(*sector, target, preset, *data);
            SectorPreset::MarkSecretWalls(level, sectorID, *data);
            SectorFloor& after = sector->floors.front();
            for (const Event& event : events) after.events.push_back(event);
            for (const Dispatch& dispatch : dispatches) after.dispatches.push_back(dispatch);
            for (const uint16_t tag : tags)
                if (std::ranges::find(after.tagIds, tag) == after.tagIds.end()) after.tagIds.push_back(tag);
        }

        void Converter::SectorTypes() {
            const json& types = Section("sectorTypes");
            for (Sector& sector : level.sectors) {
                const int special = map.sectors[tilkyToDoom[sector.id]].special;
                if (special == 0) continue;
                const auto it = types.find(std::to_string(special));
                if (it == types.end()) { Skip("sector type " + std::to_string(special)); continue; }
                const json& type = *it;

                if (const std::string preset = Str(type, "preset"); !preset.empty()) ApplySectorPreset(sector.id, preset, false);

                if (const auto light = type.find("light"); light != type.end() && light->is_object()) {
                    PayloadDispatchSectorLightEffect effect;
                    const std::string kind = Str(*light, "type", "strobe");
                    effect.type = kind == "flicker" ? PayloadDispatchSectorLightEffect::FLICKER
                                : kind == "glow" ? PayloadDispatchSectorLightEffect::GLOW
                                : kind == "fireFlicker" ? PayloadDispatchSectorLightEffect::FIRE_FLICKER
                                : PayloadDispatchSectorLightEffect::STROBE;
                    effect.dimMode = PayloadDispatchSectorLightEffect::LOWEST_NEIGHBOR;
                    effect.brightTime = Num(*light, "brightTics", 5.0f) * TIC;
                    effect.dimTime = Num(*light, "dimTics", 15.0f) * TIC;
                    effect.speed = Num(*light, "speed", 280.0f);
                    effect.interval = Num(*light, "intervalTics", 4.0f) * TIC;
                    effect.sync = Bool(*light, "sync");
                    SectorFloor& floor = sector.floors.front();
                    floor.events.push_back(MakeEvent(PayloadOnStart{}, {CallSelf("Light Effect")}));
                    floor.dispatches.push_back(MakeDispatch("Light Effect", effect));
                }

                // Doom's 10 and 14: a door that shuts (opens) on its own after a while.
                if (const auto door = type.find("door"); door != type.end() && door->is_object()) {
                    PayloadDispatchSectorDoor payload;
                    payload.type = Str(*door, "type") == "open" ? PayloadDispatchSectorDoor::OPEN_STAY : PayloadDispatchSectorDoor::CLOSE_STAY;
                    payload.openSound = Sound("doorOpen");
                    payload.closeSound = Sound("doorClose");
                    payload.pathfindersCanOpen = false;
                    PayloadTimer timer;
                    timer.firstDelay = Num(*door, "afterSeconds", 30.0f);
                    timer.interval = 100000.0f;
                    SectorFloor& floor = sector.floors.front();
                    floor.events.push_back(MakeEvent(timer, {CallSelf("Timed Door")}, 1));
                    floor.dispatches.push_back(MakeDispatch("Timed Door", payload));
                }

                // Exit Damage Floor (type 11): where the level goes after.
                if (Bool(type, "exitLevel")) {
                    const std::string next = Str(mapInfo, "next");
                    for (SectorScript& script : sector.scripts)
                        if (!next.empty()) script.publicValues["level"] = ScriptValue{ExitLevel(next)};
                }
            }
        }

        // ── Line specials ───────────────────────────────────────────────────

        std::optional<Converter::Trigger> Converter::ParseTrigger(const std::string& text) const {
            if (text.size() != 2) return std::nullopt;
            Trigger trigger;
            trigger.kind = text[0];
            if (std::string_view("WSGD").find(trigger.kind) == std::string_view::npos) return std::nullopt;
            if (text[1] != '1' && text[1] != 'R') return std::nullopt;
            trigger.repeat = text[1] == 'R';
            return trigger;
        }

        std::vector<int> Converter::DoomNeighbours(const int sector) const {
            std::set<int> out;
            for (const DLine& line : map.lines) {
                if (line.front < 0 || line.back < 0) continue;
                const int a = map.sides[line.front].sector, b = map.sides[line.back].sector;
                if (a == sector && b != sector) out.insert(b);
                if (b == sector && a != sector) out.insert(a);
            }
            return {out.begin(), out.end()};
        }

        // Doom's raiseToTexture: the shortest lower texture on the sector's two-sided lines.
        float Converter::ShortestLowerTexture(const int doomSector) const {
            int shortest = 32000;
            for (const DLine& line : map.lines) {
                if (line.front < 0 || line.back < 0) continue;
                if (map.sides[line.front].sector != doomSector && map.sides[line.back].sector != doomSector) continue;
                for (const int side : {line.front, line.back}) {
                    const auto it = textures.height.find(map.sides[side].lower);
                    if (it != textures.height.end()) shortest = std::min(shortest, it->second);
                }
            }
            return shortest == 32000 ? 0.0f : static_cast<float>(shortest);
        }

        std::vector<ID> Converter::ManualDoorSectors(const int lineIndex) const {
            const DLine& line = map.lines[lineIndex];
            if (line.back < 0) return {};
            return sectorParts[map.sides[line.back].sector];
        }

        // Doom's texture (and type) change: from the line's front sector, or
        // from the neighbour whose floor is where the move ends ("numeric").
        void Converter::TextureChange(const json& action, const int lineIndex, const ID target, const float destination, const bool ceiling,
                                      std::vector<DispatchFlow>& flows, std::vector<Dispatch>& extra, const std::string& name) {
            const std::string change = Str(action, "change");
            if (change.empty()) return;
            const std::string model = Str(action, "model", "trigger");
            std::optional<int> modelSector;
            if (model == "trigger" && lineIndex >= 0 && map.lines[lineIndex].front >= 0) modelSector = map.sides[map.lines[lineIndex].front].sector;
            else if (model == "numeric") {
                if (const std::optional<int> self = DoomSectorOf(target))
                    for (const int n : DoomNeighbours(*self))
                        if (std::abs((ceiling ? map.sectors[n].ceiling : map.sectors[n].floor) - destination) < 0.5f) { modelSector = n; break; }
            }
            if (!modelSector) return;
            const DSector& m = map.sectors[*modelSector];

            PayloadDispatchSectorSetTexture texture;
            texture.surface = ceiling ? SectorSurfacePick::CEILING : SectorSurfacePick::FLOOR;
            texture.texture = FlatTexture(ceiling ? m.ceilingFlat : m.floorFlat);
            const bool atEnd = Bool(action, "changeAtEnd");
            extra.push_back(MakeDispatch(name + " Texture", texture));
            (void)atEnd;
            flows.push_back({CallSelf(name + " Texture"), 0.0f, FlowAlways{}});

            if (change == "textureAndType") {
                // Damage stops (or starts) with the model's type: the Hurts tag.
                const TagId hurts = TagOf("hurts", "Hurts");
                const bool modelHurts = Section("sectorTypes").contains(std::to_string(m.special)) &&
                                        Bool(Section("sectorTypes")[std::to_string(m.special)], "damage");
                PayloadDispatchChangeTag tag;
                tag.tag = hurts;
                tag.remove = !modelHurts;
                extra.push_back(MakeDispatch(name + " Type", tag));
                flows.push_back({CallSelf(name + " Type"), 0.0f, FlowAlways{}});
                if (modelHurts && !HasPreset(target, Str(Section("sectorTypes")[std::to_string(m.special)], "preset"))) {
                    // The damage events have to be there to be switched on.
                    ApplySectorPreset(target, Str(Section("sectorTypes")[std::to_string(m.special)], "preset"), false);
                    auto& tags = FloorOf(target).tagIds;
                    std::erase(tags, hurts);
                }
            }
        }

        std::vector<DirectCall> Converter::DoorAction(const json& action, const std::vector<ID>& targets, const std::string& label) {
            std::vector<DirectCall> calls;
            const std::string type = Str(action, "type", "openWaitClose");
            const bool blaze = Bool(action, "blaze");
            const std::string key = Str(action, "key");
            PayloadDispatchSectorDoor door;
            door.type = type == "openStay" ? PayloadDispatchSectorDoor::OPEN_STAY
                      : type == "closeStay" ? PayloadDispatchSectorDoor::CLOSE_STAY
                      : type == "closeWaitOpen" ? PayloadDispatchSectorDoor::CLOSE_WAIT_OPEN
                      : PayloadDispatchSectorDoor::OPEN_WAIT_CLOSE;
            door.openSpeed = door.closeSpeed = Num(action, "speed", blaze ? 280.0f : 70.0f);
            door.wait = Num(action, "waitTics", type == "closeWaitOpen" ? 1050.0f : 150.0f) * TIC;
            door.lip = 4.0f;
            door.openSound = Sound(blaze ? "blazeOpen" : "doorOpen");
            door.closeSound = Sound(blaze ? "blazeClose" : "doorClose");
            door.pathfindersCanOpen = Bool(action, "monstersOpen");
            door.retrigger = Bool(action, "manual") ? PayloadDispatchSectorDoor::TOGGLE : PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN;
            if (!key.empty()) {
                const json& keys = Section("keys");
                const json& entry = keys.contains(key) ? keys[key] : json::object();
                door.locked = true;
                door.requiredTag = Tag(Str(entry, "tag", key));
                door.lockedSound = Sound("locked");
                door.lockedMessage = Str(entry, Bool(action, "manual") ? "doorMessage" : "switchMessage", Str(entry, "doorMessage"));
                // White for 2 seconds, whatever the project's template says.
                door.overrideLockedDuration = door.overrideLockedColor = true;
            }
            for (const ID target : targets) {
                const std::string name = SharedDispatch(FloorOf(target), label, door);
                calls.push_back(Call(CallTarget::SECTOR, target, name));
            }
            return calls;
        }

        std::vector<DirectCall> Converter::FloorAction(const json& action, const int lineIndex, const std::vector<ID>& targets,
                                                       const std::string& label, const bool ceiling) {
            std::vector<DirectCall> calls;
            const std::string to = Str(action, "to");
            const float offset = Num(action, "offset", 0.0f);
            const float speed = Num(action, "speed", 35.0f);

            for (const ID target : targets) {
                const std::optional<int> self = DoomSectorOf(target);
                if (!self) continue;
                const DSector& d = map.sectors[*self];
                PayloadDispatchSectorMoveToHeight move;
                move.ceiling = ceiling;
                move.speed = speed;
                move.height = offset;
                move.collisionType = Bool(action, "crush") ? SECTOR_FORCE_MOVE : ceiling ? SECTOR_RETRACT : SECTOR_DONT_MOVE;

                // Where it ends, worked out now for texture changes and the modes Tilky lacks.
                std::optional<float> destination;
                const auto extreme = [&](const bool ceilings, const bool highest) -> std::optional<float> {
                    std::optional<float> best;
                    for (const int n : DoomNeighbours(*self)) {
                        const float h = ceilings ? map.sectors[n].ceiling : map.sectors[n].floor;
                        if (!best || (highest ? h > *best : h < *best)) best = h;
                    }
                    return best;
                };
                if (to == "lowestNeighborFloor") { move.mode = SectorHeightMode::LOWEST_NEIGHBOR_FLOOR; destination = extreme(false, false); }
                else if (to == "highestNeighborFloor") { move.mode = SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR; destination = extreme(false, true); }
                else if (to == "nextHigherNeighborFloor") {
                    move.mode = SectorHeightMode::NEXT_HIGHER_NEIGHBOR_FLOOR;
                    for (const int n : DoomNeighbours(*self))
                        if (map.sectors[n].floor > d.floor && (!destination || map.sectors[n].floor < *destination)) destination = map.sectors[n].floor;
                    if (!destination) destination = d.floor;
                }
                else if (to == "lowestNeighborCeiling") { move.mode = SectorHeightMode::LOWEST_NEIGHBOR_CEILING; destination = extreme(true, false); }
                else if (to == "highestNeighborCeiling") { move.mode = SectorHeightMode::HIGHEST_NEIGHBOR_CEILING; destination = extreme(true, true); }
                else if (to == "relative") { move.mode = SectorHeightMode::RELATIVE_OFFSET; destination = (ceiling ? d.ceiling : d.floor) + offset; }
                else if (to == "floor") { move.mode = SectorHeightMode::ABSOLUTE_HEIGHT; move.height = d.floor + offset; destination = move.height; }
                else if (to == "ceiling") { move.mode = SectorHeightMode::ABSOLUTE_HEIGHT; move.height = d.ceiling + offset; destination = move.height; }
                else if (to == "shortestLowerTexture") {
                    move.mode = SectorHeightMode::RELATIVE_OFFSET;
                    move.height = ShortestLowerTexture(*self);
                    destination = d.floor + move.height;
                }
                else if (to == "lowestNeighborCeilingCapped") {
                    // Doom's raiseFloor: the lowest neighbour ceiling, never above its own ceiling.
                    const std::optional<float> lowest = extreme(true, false);
                    move.mode = SectorHeightMode::ABSOLUTE_HEIGHT;
                    move.height = std::min(lowest.value_or(d.ceiling), d.ceiling) + offset;
                    destination = move.height;
                }
                else if (to == "highestNeighborFloorAbove") {
                    // Doom's lowerFloor/raise to highest neighbour floor, plus `offset` only if it isn't the own floor.
                    move.mode = SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR;
                    const std::optional<float> highest = extreme(false, true);
                    if (highest && *highest == d.floor) move.height = 0.0f;
                    destination = highest ? *highest + move.height : d.floor;
                }
                else { Skip("floor move to '" + to + "'"); continue; }

                const std::string name = NewDispatchName(label);
                Dispatch dispatch = MakeDispatch(name, move);
                std::vector<Dispatch> extra;
                if (destination) TextureChange(action, lineIndex, target, *destination, ceiling, dispatch.flows, extra, name);
                else if (!Str(action, "change").empty()) Skip("texture change after a move to '" + to + "'");
                SectorFloor& floor = FloorOf(target);
                floor.dispatches.push_back(dispatch);
                for (Dispatch& e : extra) floor.dispatches.push_back(std::move(e));
                if (!Bool(action, "silent")) floor.dispatches.push_back(MakeDispatch(name, PayloadDispatchPlaySound{Sound("floorMove"), 1.0f, 1.0f}));
                calls.push_back(Call(CallTarget::SECTOR, target, name));
            }
            return calls;
        }

        std::vector<DirectCall> Converter::LiftAction(const json& action, const int lineIndex, const std::vector<ID>& targets, const std::string& label) {
            std::vector<DirectCall> calls;
            const std::string type = Str(action, "type", "downWaitUp");
            for (const ID target : targets) {
                const std::string name = label;
                SectorFloor& floor = FloorOf(target);
                if (type == "stop") {
                    PayloadDispatchSectorStopMovement stop;
                    stop.surface = SectorSurfacePick::FLOOR;
                    floor.dispatches.push_back(MakeDispatch(name, stop));
                    calls.push_back(Call(CallTarget::SECTOR, target, name));
                    continue;
                }
                PayloadDispatchSectorLift lift;
                lift.type = type == "perpetual" ? PayloadDispatchSectorLift::PERPETUAL : PayloadDispatchSectorLift::DOWN_WAIT_UP;
                lift.speed = Num(action, "speed", 140.0f);
                lift.wait = Num(action, "waitTics", 105.0f) * TIC;
                lift.startSound = Sound("liftStart");
                lift.stopSound = Sound("liftStop");
                lift.retrigger = PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN;
                if (type == "downWaitUp") {
                    // Doom: down to the lowest neighbour floor (or its own, if lower), back up to where it was.
                    if (const std::optional<int> self = DoomSectorOf(target)) {
                        float low = map.sectors[*self].floor;
                        for (const int n : DoomNeighbours(*self)) low = std::min(low, map.sectors[n].floor);
                        lift.lowMode = PayloadDispatchSectorLift::FIXED_LOW;
                        lift.lowHeight = low;
                    }
                }
                calls.push_back(Call(CallTarget::SECTOR, target, SharedDispatch(floor, name, lift)));
                (void)lineIndex;
            }
            return calls;
        }

        std::vector<DirectCall> Converter::CrusherAction(const json& action, const std::vector<ID>& targets) {
            std::vector<DirectCall> calls;
            const std::string preset = Str(Section("presets"), "crusher");
            const std::string op = Str(action, "op", "start");
            const std::string dispatch = op == "stop" ? "Stop Crusher" : op == "lowerAndCrush" ? "Lower And Crush"
                                       : op == "raiseFloor" ? "Raise Floor And Crush" : op == "once" ? "Crush Once" : "Start Crusher";
            for (const ID target : targets) {
                if (!HasPreset(target, preset)) ApplySectorPreset(target, preset, true);
                Sector* sector = level.GetSector(target);
                if (sector == nullptr) continue;
                for (SectorScript& script : sector->scripts) {
                    if (script.fileName != Str(Section("scripts"), "crusher", "Scripts/World/Crusher")) continue;
                    if (op == "stop") continue;
                    const float speed = Num(action, "speed", 35.0f);
                    if (op == "raiseFloor") script.publicValues["floorSpeed"] = ScriptValue{speed};
                    else {
                        script.publicValues["downSpeed"] = ScriptValue{speed};
                        script.publicValues["upSpeed"] = ScriptValue{speed};
                    }
                    // Doom's fast crushers don't slow down on what they squeeze.
                    if (Bool(action, "fast")) script.publicValues["crushSlowdown"] = ScriptValue{1.0f};
                    if (Bool(action, "silent")) {
                        script.publicValues["moveSound"] = ScriptValue{std::string{}};
                        script.publicValues["endSound"] = ScriptValue{Sound("liftStop")};
                    }
                }
                calls.push_back(Call(CallTarget::SECTOR, target, dispatch));
            }
            return calls;
        }

        std::vector<DirectCall> Converter::StairsAction(const json& action, const std::vector<ID>& targets, const std::string& label) {
            std::vector<DirectCall> calls;
            PayloadDispatchSectorRaiseStairs stairs;
            stairs.stepHeight = Num(action, "step", 8.0f);
            stairs.speed = Num(action, "speed", 8.75f);
            stairs.collision = SECTOR_DONT_MOVE;
            for (const ID target : targets) {
                const std::string name = NewDispatchName(label);
                FloorOf(target).dispatches.push_back(MakeDispatch(name, stairs));
                FloorOf(target).dispatches.push_back(MakeDispatch(name, PayloadDispatchPlaySound{Sound("floorMove"), 1.0f, 1.0f}));
                calls.push_back(Call(CallTarget::SECTOR, target, name));
            }
            return calls;
        }

        std::vector<DirectCall> Converter::LightAction(const json& action, const std::vector<ID>& targets, const std::string& label) {
            std::vector<DirectCall> calls;
            const std::string to = Str(action, "to");
            for (const ID target : targets) {
                const std::string name = NewDispatchName(label);
                if (to == "strobe") {
                    PayloadDispatchSectorLightEffect effect;
                    effect.type = PayloadDispatchSectorLightEffect::STROBE;
                    effect.dimMode = PayloadDispatchSectorLightEffect::LOWEST_NEIGHBOR;
                    effect.brightTime = 5.0f * TIC;
                    effect.dimTime = 35.0f * TIC;
                    FloorOf(target).dispatches.push_back(MakeDispatch(name, effect));
                }
                else {
                    PayloadDispatchSectorSetLight light;
                    light.speed = 0.0f;
                    if (to == "brightestNeighbor") light.mode = PayloadDispatchSectorSetLight::BRIGHTEST_NEIGHBOR;
                    else if (to == "darkestNeighbor") light.mode = PayloadDispatchSectorSetLight::DARKEST_NEIGHBOR;
                    else {
                        const float value = Num(action, "value", 255.0f);
                        light.light = {value, value, value};
                    }
                    FloorOf(target).dispatches.push_back(MakeDispatch(name, light));
                }
                calls.push_back(Call(CallTarget::SECTOR, target, name));
            }
            return calls;
        }

        // Doom's donut: the tagged sector (the pillar) lowers, and the ring
        // around it rises to the floor outside the ring, taking its flat.
        std::vector<DirectCall> Converter::DonutAction(const json& action, const std::vector<ID>& targets, const std::string& label) {
            std::vector<DirectCall> calls;
            std::set<int> done;
            for (const ID target : targets) {
                const std::optional<int> pillar = DoomSectorOf(target);
                if (!pillar || !done.insert(*pillar).second) continue;
                const std::vector<int> ring = DoomNeighbours(*pillar);
                if (ring.empty()) continue;
                const int ringSector = ring.front();
                std::optional<int> outside;
                for (const int n : DoomNeighbours(ringSector)) if (n != *pillar) { outside = n; break; }
                if (!outside) continue;
                const float height = map.sectors[*outside].floor;
                const float speed = Num(action, "speed", 17.5f);
                const std::string name = NewDispatchName(label);

                for (const ID part : sectorParts[ringSector]) {
                    PayloadDispatchSectorMoveToHeight raise;
                    raise.mode = SectorHeightMode::ABSOLUTE_HEIGHT;
                    raise.height = height;
                    raise.speed = speed;
                    raise.collisionType = SECTOR_DONT_MOVE;
                    PayloadDispatchSectorSetTexture texture;
                    texture.texture = FlatTexture(map.sectors[*outside].floorFlat);
                    FloorOf(part).dispatches.push_back(MakeDispatch(name, raise));
                    FloorOf(part).dispatches.push_back(MakeDispatch(name, texture));
                    calls.push_back(Call(CallTarget::SECTOR, part, name));
                }
                for (const ID part : sectorParts[*pillar]) {
                    PayloadDispatchSectorMoveToHeight lower;
                    lower.mode = SectorHeightMode::ABSOLUTE_HEIGHT;
                    lower.height = height;
                    lower.speed = speed;
                    FloorOf(part).dispatches.push_back(MakeDispatch(name, lower));
                    FloorOf(part).dispatches.push_back(MakeDispatch(name, PayloadDispatchPlaySound{Sound("floorMove"), 1.0f, 1.0f}));
                    calls.push_back(Call(CallTarget::SECTOR, part, name));
                }
            }
            return calls;
        }

        void Converter::ScrollLine(const int lineIndex, const json& action) {
            const float speed = Num(action, "speed", 35.0f);
            for (const ID wallID : lineWalls[lineIndex]) {
                Wall* wall = MapQueries::GetWallByID(level, wallID);
                if (wall == nullptr) continue;
                for (WallSurface* piece : {&wall->top, &wall->middle, &wall->bottom})
                    for (TextureFrame& frame : piece->texture.frames) frame.offsetPerSecond.x = speed;
            }
        }

        std::vector<DirectCall> Converter::BuildAction(const json& action, const int lineIndex, const std::vector<ID>& targets, const std::string& label) {
            const std::string kind = Str(action, "action");
            if (kind == "door") return DoorAction(action, targets, label);
            if (kind == "floor") return FloorAction(action, lineIndex, targets, label, false);
            if (kind == "ceiling") return FloorAction(action, lineIndex, targets, label, true);
            if (kind == "lift") return LiftAction(action, lineIndex, targets, label);
            if (kind == "crusher") return CrusherAction(action, targets);
            if (kind == "stairs") return StairsAction(action, targets, label);
            if (kind == "light") return LightAction(action, targets, label);
            if (kind == "donut") return DonutAction(action, targets, label);
            Skip("action '" + kind + "'");
            return {};
        }

        void Converter::AddTrigger(const int lineIndex, const Trigger& trigger, std::vector<DirectCall> calls, const bool isExit, const bool frontOnly) {
            const DLine& line = map.lines[lineIndex];
            TagFilter filter;
            filter.tagType = TagType::INCLUDE;
            if (!trigger.monstersOnly) filter.tags.push_back(TagOf("player", "Player"));
            if (trigger.monsters || trigger.monstersOnly) filter.tags.push_back(TagOf("monster", "Enemy"));
            const uint32_t maxTriggers = trigger.repeat ? 0 : 1;

            // Linedefs (both sides one sector): walked over, or used.
            if (lineLinedef[lineIndex] != INVALID_ID) {
                Linedef* linedef = level.GetLinedef(lineLinedef[lineIndex]);
                if (linedef == nullptr) return;
                if (trigger.kind == 'W') {
                    PayloadLineEntityCross cross;
                    cross.filter = filter;
                    if (frontOnly) {
                        // A linedef's front is its normal side; FORWARD ends on the other side.
                        const Vector2 a = ToTilky(map.vertices[line.v1]), b = ToTilky(map.vertices[line.v2]);
                        const Vector2 middle = (a + b) * 0.5f, d = b - a;
                        const Vector2 doomFront = {middle.x - d.y * 0.01f, middle.y + d.x * 0.01f};
                        const bool doomFrontOnNormal = (doomFront.x - linedef->start.x) * linedef->normal.x +
                                                       (doomFront.y - linedef->start.y) * linedef->normal.y > 0.0f;
                        cross.direction = doomFrontOnNormal ? PayloadLineEntityCross::FORWARD : PayloadLineEntityCross::BACKWARD;
                    }
                    linedef->events.push_back(MakeEvent(cross, calls, maxTriggers));
                }
                else {
                    PayloadReceiveRay ray;
                    ray.filter = filter;
                    ray.rayType = trigger.kind == 'G' ? RayType::BULLET : RayType::INTERACT;
                    linedef->events.push_back(MakeEvent(ray, calls, maxTriggers));
                }
                return;
            }

            for (const ID wallID : lineWalls[lineIndex]) {
                Wall* wall = MapQueries::GetWallByID(level, wallID);
                if (wall == nullptr) continue;
                bool frontIsTilkyFront = true;
                LineIsDoomFront(*wall, lineIndex, frontIsTilkyFront);
                std::vector<DirectCall> wallCalls = calls;

                if (trigger.kind == 'W') {
                    PayloadLineEntityCross cross;
                    cross.filter = filter;
                    // FORWARD: from the wall's front sector into its back one.
                    if (frontOnly) cross.direction = frontIsTilkyFront ? PayloadLineEntityCross::FORWARD : PayloadLineEntityCross::BACKWARD;
                    wall->events.push_back(MakeEvent(cross, wallCalls, maxTriggers));
                    continue;
                }

                // S and G lines flip their switch texture: SW1 <-> SW2, on any piece.
                std::vector<std::pair<WallPiece, std::pair<std::string, std::string>>> switches;
                const auto checkPiece = [&](const WallSurface& surface, const WallPiece piece) {
                    if (surface.texture.frames.empty()) return;
                    const std::string stem = fs::path(surface.texture.frames[0].texture).stem().string();
                    const auto& pairs = recipe.find("switches");
                    if (pairs == recipe.end() || !pairs->is_array()) return;
                    for (const json& pair : *pairs) {
                        if (!pair.is_array() || pair.size() != 2) continue;
                        const std::string a = pair[0].get<std::string>(), b = pair[1].get<std::string>();
                        if (stem == a) switches.push_back({piece, {a, b}});
                        else if (stem == b) switches.push_back({piece, {b, a}});
                    }
                };
                checkPiece(wall->top, WallPiece::TOP);
                checkPiece(wall->middle, WallPiece::MIDDLE);
                checkPiece(wall->bottom, WallPiece::BOTTOM);
                if (!switches.empty() && trigger.kind != 'D') {
                    const std::string press = "Switch " + std::to_string(lineIndex);
                    for (const auto& [piece, names] : switches) {
                        PayloadDispatchLineSetTexture on{piece, WallTexture(names.second)};
                        wall->dispatches.push_back(MakeDispatch(press, on));
                        if (trigger.repeat) {
                            PayloadDispatchLineSetTexture off{piece, WallTexture(names.first)};
                            wall->dispatches.push_back(MakeDispatch(press + " Back", off, 35.0f * TIC));
                        }
                    }
                    wall->dispatches.push_back(MakeDispatch(press, PayloadDispatchPlaySound{Sound(isExit ? "switchExit" : "switchOn"), 1.0f, 1.0f}));
                    wallCalls.insert(wallCalls.begin(), CallSelf(press));
                    if (trigger.repeat) {
                        wall->dispatches.push_back(MakeDispatch(press + " Back", PayloadDispatchPlaySound{Sound("switchOn"), 1.0f, 1.0f}, 35.0f * TIC));
                        wallCalls.insert(wallCalls.begin() + 1, CallSelf(press + " Back"));
                    }
                }

                PayloadReceiveRay ray;
                ray.filter = filter;
                ray.rayType = trigger.kind == 'G' ? RayType::BULLET : RayType::INTERACT;
                // Doom only uses a line from its front (a one-sided line has no other side anyway).
                if (line.back >= 0) {
                    ray.side = frontIsTilkyFront ? LineSide::FRONT : LineSide::BACK;
                    // An open door is still used by pressing on it, as in Doom.
                    ray.throughOpenings = true;
                }
                wall->events.push_back(MakeEvent(ray, wallCalls, maxTriggers));
            }
        }

        void Converter::TeleportLine(const int lineIndex, const Trigger& trigger, const json& action) {
            const DLine& line = map.lines[lineIndex];
            // Doom: the first teleport destination in a sector with the line's tag.
            ID destination = INVALID_ID;
            for (std::size_t s = 0; s < map.sectors.size() && destination == INVALID_ID; ++s)
                if (map.sectors[s].tag == line.tag && line.tag != 0) {
                    const auto it = teleportDestinations.find(static_cast<int>(s));
                    if (it != teleportDestinations.end() && !it->second.empty()) destination = it->second.front();
                }
            if (destination == INVALID_ID) { Warn("teleport line " + std::to_string(lineIndex) + " (tag " + std::to_string(line.tag) + ") has no destination"); return; }

            PayloadDispatchLineTeleportEntity teleport;
            teleport.target = TeleportTarget::ENTITY;
            teleport.targetID = destination;
            teleport.facing = TeleportFacing::TARGET;
            teleport.stopVelocity = true;
            teleport.sound = Bool(action, "silent") ? std::string{} : Sound("teleport");
            const std::string name = "Teleport";

            if (lineLinedef[lineIndex] != INVALID_ID) {
                if (Linedef* linedef = level.GetLinedef(lineLinedef[lineIndex])) linedef->dispatches.push_back(MakeDispatch(name, teleport));
            }
            for (const ID wallID : lineWalls[lineIndex])
                if (Wall* wall = MapQueries::GetWallByID(level, wallID)) wall->dispatches.push_back(MakeDispatch(name, teleport));
            AddTrigger(lineIndex, trigger, {CallSelf(name)}, false, true);
        }

        void Converter::LineSpecials() {
            const json& specials = Section("lineSpecials");
            for (std::size_t i = 0; i < map.lines.size(); ++i) {
                const DLine& line = map.lines[i];
                if (line.special == 0) continue;
                const int index = static_cast<int>(i);
                const auto it = specials.find(std::to_string(line.special));
                if (it == specials.end() || !it->is_object()) { Skip("line special " + std::to_string(line.special)); continue; }
                const json& special = *it;
                const std::string kind = Str(special, "action");

                if (kind == "scroll") { ScrollLine(index, special); continue; }

                std::optional<Trigger> trigger = ParseTrigger(Str(special, "trigger"));
                if (!trigger) { Skip("line special " + std::to_string(line.special) + " (no trigger)"); continue; }
                trigger->monsters = Bool(special, "monsters");
                trigger->monstersOnly = Bool(special, "monstersOnly");

                if (kind == "teleport") { TeleportLine(index, *trigger, special); continue; }

                if (kind == "exit") {
                    const ID exit = Str(special, "type") == "secret" ? secretExitEntity : exitEntity;
                    if (exit == INVALID_ID) { Warn("exit line " + std::to_string(i) + ": the map has no next level"); continue; }
                    AddTrigger(index, *trigger, {Call(CallTarget::ENTITY, exit, "Exit")}, true, false);
                    continue;
                }

                const std::vector<ID> targets = trigger->kind == 'D' ? ManualDoorSectors(index) : TaggedSectors(line.tag);
                if (targets.empty()) {
                    Warn("line " + std::to_string(i) + " (special " + std::to_string(line.special) + "): " +
                         (trigger->kind == 'D' ? std::string("a door line with no back side") : "no sector has tag " + std::to_string(line.tag)) +
                         ", so it does nothing (in Doom too)");
                    continue;
                }
                const std::string label = Str(special, "label", "Special " + std::to_string(line.special));
                std::vector<DirectCall> calls = BuildAction(special, index, targets, label);
                if (calls.empty()) continue;
                AddTrigger(index, *trigger, std::move(calls), false, false);
            }
        }

        // ── Things ──────────────────────────────────────────────────────────

        void Converter::PlaceThings() {
            const json& things = Section("things");
            const TagId easy = Tag(Str(Section("tags"), "easy", "Easy")), normal = Tag(Str(Section("tags"), "normal", "Normal")),
                        hard = Tag(Str(Section("tags"), "hard", "Hard"));
            bool playerPlaced = false;

            for (const DThing& thing : map.things) {
                const auto it = things.find(std::to_string(thing.type));
                if (it == things.end() || !it->is_object()) { Skip("thing type " + std::to_string(thing.type)); continue; }
                const json& entry = *it;
                if (Bool(entry, "skip")) continue;
                // Doom spawns the player start whatever its flags say.
                const int skills = thing.flags & (MTF_EASY | MTF_NORMAL | MTF_HARD);
                if (!Bool(entry, "player")) {
                    if ((thing.flags & MTF_NOTSINGLE) != 0) continue; // multiplayer only
                    if (skills == 0) continue;                         // on no skill at all
                }

                const float x = -thing.x, z = thing.y;
                const int sectorIndex = FindSector({x, z});
                if (sectorIndex < 0) { Warn("thing " + std::to_string(thing.type) + " at " + std::to_string(static_cast<int>(thing.x)) + "," + std::to_string(static_cast<int>(thing.y)) + " is outside the map"); continue; }
                const float floorHeight = level.sectors[sectorIndex].floors.front().floor.height;

                // Doom's angle: 0 east, counter-clockwise. x is mirrored.
                const float a = thing.angle * Constants::DegToRad;
                const float yaw = std::atan2(-std::cos(a), std::sin(a)) * Constants::RadToDeg;

                if (Bool(entry, "player")) {
                    if (playerPlaced) continue;
                    const std::string playerName = Str(recipe, "playerEntity", "Player");
                    for (Entity& e : level.entities) {
                        if (e.name != playerName) continue;
                        if (auto* transform = e.GetComponent<ComponentTransform>()) {
                            transform->position = {x, floorHeight, z};
                            transform->rotation = Quaternion::FromEulerDegrees(0.0f, yaw, 0.0f);
                        }
                        playerPlaced = true;
                    }
                    if (!playerPlaced) Warn("the base level has no entity named " + playerName + " to move to the player start");
                    playerPlaced = true;
                    continue;
                }

                const std::string prefab = Str(entry, "prefab");
                if (prefab.empty()) { Skip("thing type " + std::to_string(thing.type) + " (no prefab)"); continue; }
                const ID id = Prefab::Instantiate(level, prefab);
                if (id == INVALID_ID) { Skip("missing prefab " + prefab); continue; }
                Entity* entity = level.GetEntity(id);
                auto* transform = entity->GetComponent<ComponentTransform>();
                transform->position = {x, floorHeight, z};
                transform->rotation = Quaternion::FromEulerDegrees(0.0f, yaw, 0.0f);
                level.PlaceEntityDescendants(id);

                if (skills != (MTF_EASY | MTF_NORMAL | MTF_HARD)) {
                    if ((skills & MTF_EASY) != 0) entity->tagIds.push_back(easy);
                    if ((skills & MTF_NORMAL) != 0) entity->tagIds.push_back(normal);
                    if ((skills & MTF_HARD) != 0) entity->tagIds.push_back(hard);
                }
                if ((thing.flags & MTF_AMBUSH) != 0)
                    if (auto* ai = entity->GetComponent<ComponentMonsterAI>()) ai->ambush = true;
                if (Bool(entry, "teleportDestination")) teleportDestinations[tilkyToDoom[level.sectors[sectorIndex].id]].push_back(id);
            }
            if (!playerPlaced) Warn("the map has no player 1 start");
        }

        // ── Exits, boss deaths, world ───────────────────────────────────────

        void Converter::MakeExits() {
            const json& info = mapInfo;
            const std::string script = Str(Section("scripts"), "levelExit", "Scripts/Level Logic/LevelExit");
            const TagId intermission = Tag(Str(Section("tags"), "intermission", "Intermission"));

            const auto make = [&](const std::string& name, const std::string& next) -> ID {
                if (next.empty()) return INVALID_ID;
                const ID id = level.CreateEntity(false);
                Entity* entity = level.GetEntity(id);
                entity->name = name;
                if (auto* transform = entity->GetComponent<ComponentTransform>()) transform->position = {0, -1000, 0};
                ComponentScript& exit = entity->AddScript();
                exit.fileName = script;
                exit.enabled = true;
                // A map of this WAD by its level name; anything else (the kit's menu) as it is.
                exit.publicValues["level"] = ScriptValue{ExitLevel(next)};
                PayloadDispatchEntityCallFunction call;
                call.functionName = "Exit";
                Dispatch dispatch = MakeDispatch("Exit", call);
                DirectCall show;
                show.target = CallTarget::TAGGED;
                show.targetTag = intermission;
                show.dispatch = "Show";
                dispatch.flows.push_back({show, 0.0f, FlowAlways{}});
                entity->dispatches.push_back(dispatch);
                return id;
            };
            exitEntity = make("Exit", Str(info, "next"));
            secretExitEntity = make("Secret Exit", Str(info, "secret"));
            if (exitEntity == INVALID_ID) Warn(mapName + " has no next level in the recipe or the WAD's UMAPINFO: its exits do nothing");
        }

        void Converter::BossDeaths() {
            const auto deaths = mapInfo.find("bossDeaths");
            if (deaths == mapInfo.end() || !deaths->is_array()) return;
            const std::string prefab = Str(Section("prefabs"), "bossDeath", "Prefabs/Level Logic/Boss Death.prefab");

            int n = 1;
            for (const json& death : *deaths) {
                const std::string signal = "Boss Death " + std::to_string(n++);
                const ID id = Prefab::Instantiate(level, prefab);
                if (id == INVALID_ID) { Skip("missing prefab " + prefab); return; }
                Entity* watcher = level.GetEntity(id);
                if (auto* transform = watcher->GetComponent<ComponentTransform>()) transform->position = {0, -1000, 0};
                for (ComponentScript* script : watcher->GetScripts()) {
                    script->publicValues["enemy"] = ScriptValue{Str(death, "enemy")};
                    script->publicValues["signal"] = ScriptValue{signal};
                }

                PayloadLuaSignal heard;
                heard.name = signal;
                if (Bool(death, "exit")) {
                    if (Entity* exit = level.GetEntity(exitEntity)) exit->events.push_back(MakeEvent(heard, {CallSelf("Exit")}, 1));
                    continue;
                }
                const auto action = death.find("action");
                if (action == death.end()) continue;
                const std::vector<ID> targets = TaggedSectors(static_cast<int>(Num(death, "tag", 666.0f)));
                const std::vector<DirectCall> calls = BuildAction(*action, -1, targets, signal);
                // The signal is heard where the calls start: the first target sector.
                if (!targets.empty()) {
                    SectorFloor& floor = FloorOf(targets.front());
                    floor.events.push_back(MakeEvent(heard, calls, 1));
                }
            }
        }

        void Converter::WorldSettings() {
            const json& info = mapInfo;

            if (const std::string sky = Str(info, "sky"); !sky.empty()) {
                level.sky.mode = SkyMode::Cylinder;
                level.sky.texture = WallTexture(sky);
            }
            if (const std::string music = Str(info, "music"); !music.empty()) {
                // The import writes MUS as .mid, MIDI and Ogg as they are.
                const std::string track = FindArt("Music", music, {".mid", ".ogg", ".mp3"});
                if (!track.empty()) level.worldSettings.music.tracks = {track};
                else Warn("music " + music + " isn't in " + options.wadFolder + "/Music");
            }
        }

        // Kit scripts the level uses (directly or through prefabs and presets)
        // that this project doesn't have: they would do nothing in play.
        void Converter::CheckScripts() {
            std::set<std::string> known, missing;
            const auto check = [&](const std::string& fileName) {
                if (fileName.empty() || known.contains(fileName) || missing.contains(fileName)) return;
                std::error_code ec;
                const fs::path path = ProjectManager::GetAssetsPath() / (fileName + ".lua");
                (fs::exists(path, ec) ? known : missing).insert(fileName);
            };
            for (Entity& entity : level.entities)
                for (const ComponentScript* script : entity.GetScripts()) check(script->fileName);
            for (const Sector& sector : level.sectors)
                for (const SectorScript& script : sector.scripts) check(script.fileName);
            for (const std::string& fileName : missing) Warn("missing script " + fileName + ".lua: what uses it does nothing");
        }

        // The recipe's entry for this map, then what the WAD's UMAPINFO says
        // about it (an add-on WAD's maps are seldom in the recipe):
        //   next -> next, nextsecret -> secret, music -> music, skytexture -> sky,
        //   endgame / endpic / endbunny / endcast -> next = the recipe's
        //   "endLevel" (the kit's menu), bossaction -> bossDeaths (any
        //   bossaction replaces the recipe's, as in Doom ports).
        // Other keys (level name, intermission text...) are listed as skipped.
        void Converter::BuildMapInfo() {
            const json& maps = Section("maps");
            if (const auto entry = maps.find(mapName); entry != maps.end() && entry->is_object()) mapInfo = *entry;

            const int lump = wad.Find("UMAPINFO");
            if (lump < 0) return;
            std::string parseError;
            const json parsed = ParseUmapinfo(std::string(reinterpret_cast<const char*>(wad.Data(lump)), wad.Lumps()[lump].size), parseError);
            if (!parseError.empty()) Warn("UMAPINFO: " + parseError + " (read up to there)");
            const auto ours = parsed.find(mapName);
            if (ours == parsed.end()) return;

            const auto first = [](const json& occurrence) -> std::string {
                return !occurrence.empty() && occurrence[0].is_string() ? occurrence[0].get<std::string>() : std::string{};
            };
            const auto upper = [](std::string value) {
                std::ranges::transform(value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
                return value;
            };
            const auto isTrue = [&](const json& occurrence) {
                const std::string value = upper(first(occurrence));
                return value == "TRUE" || (!occurrence.empty() && occurrence[0].is_number() && occurrence[0].get<double>() != 0);
            };

            bool endsGame = false;
            std::optional<json> bossDeaths;
            for (auto it = ours->begin(); it != ours->end(); ++it) {
                const std::string& key = it.key();
                const json& last = it.value().back();
                if (key == "next") mapInfo["next"] = upper(first(last));
                else if (key == "nextsecret") mapInfo["secret"] = upper(first(last));
                else if (key == "music") mapInfo["music"] = upper(first(last));
                else if (key == "skytexture") mapInfo["sky"] = upper(first(last));
                else if (key == "endpic") endsGame = endsGame || !first(last).empty();
                else if (key == "endgame" || key == "endbunny" || key == "endcast") endsGame = endsGame || isTrue(last);
                else if (key == "bossaction") {
                    bossDeaths = json::array();
                    for (const json& occurrence : it.value()) {
                        if (upper(first(occurrence)) == "CLEAR") { bossDeaths = json::array(); continue; }
                        if (occurrence.size() != 3 || !occurrence[1].is_number() || !occurrence[2].is_number()) {
                            Warn("UMAPINFO bossaction " + occurrence.dump() + " isn't thing, line special, tag");
                            continue;
                        }
                        const int thing = UmapinfoThingNumber(first(occurrence));
                        const json& things = Section("things");
                        const auto thingEntry = thing >= 0 ? things.find(std::to_string(thing)) : things.end();
                        const std::string prefab = thingEntry != things.end() ? Str(*thingEntry, "prefab") : std::string{};
                        const int special = static_cast<int>(occurrence[1].get<double>());
                        const json& specials = Section("lineSpecials");
                        const auto action = specials.find(std::to_string(special));
                        if (prefab.empty() || action == specials.end()) {
                            Skip("UMAPINFO bossaction " + first(occurrence) + " / line special " + std::to_string(special));
                            continue;
                        }
                        json death = {{"enemy", fs::path(prefab).stem().string()}, {"tag", occurrence[2].get<double>()}};
                        if (Str(*action, "action") == "exit") death["exit"] = true;
                        else death["action"] = *action;
                        bossDeaths->push_back(std::move(death));
                    }
                }
                else Skip("UMAPINFO " + key);
            }
            if (endsGame) mapInfo["next"] = Str(recipe, "endLevel", "Main Menu");
            if (bossDeaths) mapInfo["bossDeaths"] = std::move(*bossDeaths);
        }

        void Converter::Run() {
            std::string error;
            if (!ReadMap(wad, mapName, map, error)) throw std::runtime_error(error);
            BuildMapInfo();
            for (const std::string& gap : CloseSectorGaps(map, Num(recipe, "closeGapsUpTo", 64.0f))) Warn(gap);
            textures = ReadTextureInfo(wad);
            flatOrder = ReadFlatOrder(wad);

            // The base level: interface, player, lighting and sound settings.
            const std::string base = Str(recipe, "baseLevel");
            if (!base.empty()) {
                if (!LevelSerialization::LoadLevelFromFile(ProjectManager::GetAssetsPath() / base, level, nullptr, &error))
                    throw std::runtime_error("the base level " + base + " didn't load: " + error);
            }
            level.walls.clear();
            level.sectors.clear();
            level.linedefs.clear();
            level.comments.clear();
            level.nextWallID = 0;
            level.nextLinedefID = 0;
            level.name = LevelName(mapName);

            LevelManager::ScopedCurrentLevel scope(level);

            // Only the base level's player comes along: anything else in it (a
            // test enemy, say) would turn up at the same spot in every map.
            {
                const std::string playerName = Str(recipe, "playerEntity", "Player");
                std::vector<ID> others;
                for (const Entity& entity : level.entities)
                    if (entity.name != playerName) others.push_back(entity.id);
                for (const ID id : others) {
                    if (const Entity* entity = level.GetEntity(id)) Skip("base level entity " + entity->name);
                    level.DestroyEntity(id);
                }
            }

            BuildGeometry();
            MapSectors();
            SetSectorLooks();
            SetWallTextures();
            ApplyAnimations();
            MapQueries::RebuildSectorRuntimeLinks(level);
            PlaceThings();
            SectorTypes();
            MakeExits();
            LineSpecials();
            BossDeaths();
            WorldSettings();
            CheckScripts();

            MapQueries::ApplyHeightModes(level);
            Prefab::RefreshAllOverrides(level);
            SectorPreset::RefreshAll(level);

            const std::string file = options.levelsFolder + "/" + level.name + ".bson";
            fs::create_directories((ProjectManager::GetAssetsPath() / file).parent_path());
            if (!LevelSerialization::SaveLevelToFile(ProjectManager::GetAssetsPath() / file, level, nullptr, &error))
                throw std::runtime_error("couldn't save " + file + ": " + error);

            result.levelFile = file;
            result.sectors = static_cast<int>(level.sectors.size());
            result.walls = static_cast<int>(level.walls.size());
            result.linedefs = static_cast<int>(level.linedefs.size());
            result.entities = static_cast<int>(level.entities.size());
            for (const auto& [what, count] : skipped) result.skipped.push_back(count > 1 ? what + " (x" + std::to_string(count) + ")" : what);
        }
    }

    fs::path RecipePath() { return ProjectManager::GetProjectFolder() / "WadLevels.json"; }

    bool Available() {
        std::error_code ec;
        return !ProjectManager::GetProjectFolder().empty() && fs::exists(RecipePath(), ec);
    }

    std::vector<std::string> MapNames(const Wad::File& wad) {
        std::vector<std::string> names;
        const auto& lumps = wad.Lumps();
        for (std::size_t i = 0; i + 1 < lumps.size(); ++i)
            // UDMF maps (TEXTMAP) are listed too, so the report says why they weren't converted.
            if (IsMapName(lumps[i].name) && (lumps[i + 1].name == "THINGS" || lumps[i + 1].name == "TEXTMAP") &&
                std::ranges::find(names, lumps[i].name) == names.end())
                names.push_back(lumps[i].name);
        return names;
    }

    json LoadRecipe(const fs::path& path, std::string& error) {
        std::ifstream in(path, std::ios::binary);
        if (!in) { error = "can't open " + path.string(); return nullptr; }
        try {
            json recipe = json::parse(in, nullptr, true, true);
            if (!recipe.is_object()) { error = path.string() + " isn't a JSON object"; return nullptr; }
            return recipe;
        }
        catch (const std::exception& e) {
            error = path.string() + ": " + e.what();
            return nullptr;
        }
    }

    MapResult ConvertMap(const Wad::File& wad, const json& recipe, const std::string& map, const Options& options) {
        MapResult result;
        result.map = map;
        try {
            Converter converter(wad, recipe, map, options, result);
            converter.Run();
        }
        catch (const std::exception& e) {
            result.error = e.what();
            result.levelFile.clear();
        }
        return result;
    }

    std::string Report(const std::vector<MapResult>& results) {
        std::ostringstream out;
        for (const MapResult& r : results) {
            out << r.map;
            if (!r.error.empty()) { out << ": NOT CONVERTED: " << r.error << "\n\n"; continue; }
            out << " -> " << r.levelFile << " (" << r.sectors << " sectors, " << r.walls << " walls, " << r.linedefs << " linedefs, "
                << r.entities << " entities)\n";
            for (const std::string& s : r.skipped) out << "  skipped: " << s << "\n";
            for (const std::string& w : r.warnings) out << "  warning: " << w << "\n";
            out << "\n";
        }
        return out.str();
    }
}
