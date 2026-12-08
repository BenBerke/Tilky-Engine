#include "Headers/Engine/WadReader.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace Wad {
    // ---- MD5 (RFC 1321) ----

    namespace {
        constexpr std::uint32_t kShift[64] = {
            7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
            5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
            4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
            6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
        };

        std::uint32_t RotateLeft(const std::uint32_t value, const std::uint32_t bits) {
            return (value << bits) | (value >> (32 - bits));
        }

        void Md5Block(std::uint32_t state[4], const std::uint8_t* block) {
            static const auto kTable = [] {
                std::array<std::uint32_t, 64> table{};
                for (int i = 0; i < 64; ++i)
                    table[i] = static_cast<std::uint32_t>(std::floor(std::fabs(std::sin(static_cast<double>(i + 1))) * 4294967296.0));
                return table;
            }();

            std::uint32_t words[16];
            for (int i = 0; i < 16; ++i)
                words[i] = static_cast<std::uint32_t>(block[i * 4]) | static_cast<std::uint32_t>(block[i * 4 + 1]) << 8 |
                           static_cast<std::uint32_t>(block[i * 4 + 2]) << 16 | static_cast<std::uint32_t>(block[i * 4 + 3]) << 24;

            std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3];

            for (int i = 0; i < 64; ++i) {
                std::uint32_t f;
                int g;
                if (i < 16) { f = (b & c) | (~b & d); g = i; }
                else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
                else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
                else { f = c ^ (b | ~d); g = (7 * i) % 16; }

                const std::uint32_t next = d;
                d = c;
                c = b;
                b = b + RotateLeft(a + f + kTable[i] + words[g], kShift[i]);
                a = next;
            }

            state[0] += a;
            state[1] += b;
            state[2] += c;
            state[3] += d;
        }
    }

    Md5 ComputeMd5(const void* data, const std::size_t size) {
        std::uint32_t state[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
        const auto* bytes = static_cast<const std::uint8_t*>(data);

        std::size_t done = 0;
        for (; done + 64 <= size; done += 64) Md5Block(state, bytes + done);

        std::uint8_t tail[128]{};
        const std::size_t rest = size - done;
        if (rest > 0) std::memcpy(tail, bytes + done, rest);
        tail[rest] = 0x80;

        const std::size_t tailSize = rest < 56 ? 64 : 128;
        const std::uint64_t bits = static_cast<std::uint64_t>(size) * 8;
        for (int i = 0; i < 8; ++i) tail[tailSize - 8 + i] = static_cast<std::uint8_t>(bits >> (8 * i));

        Md5Block(state, tail);
        if (tailSize == 128) Md5Block(state, tail + 64);

        Md5 digest{};
        for (int i = 0; i < 16; ++i) digest[i] = static_cast<std::uint8_t>(state[i / 4] >> (8 * (i % 4)));
        return digest;
    }

    std::string ToHex(const Md5& digest) {
        static constexpr char kDigits[] = "0123456789abcdef";
        std::string text;
        for (const std::uint8_t byte : digest) {
            text += kDigits[byte >> 4];
            text += kDigits[byte & 15];
        }
        return text;
    }

    // ---- Reading ----

    namespace {
        std::int16_t ReadS16(const std::uint8_t* p) { return static_cast<std::int16_t>(p[0] | p[1] << 8); }
        std::int32_t ReadS32(const std::uint8_t* p) {
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
                                             static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24);
        }

        std::string LumpName(const std::uint8_t* p) {
            std::string name;
            for (int i = 0; i < 8 && p[i] != 0; ++i) name += static_cast<char>(std::toupper(p[i]));
            return name;
        }
    }

    bool File::Open(const std::filesystem::path& path, std::string& error) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            error = "could not open the file";
            return false;
        }

        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        lumps.clear();

        if (bytes.size() < 12 || (std::memcmp(bytes.data(), "IWAD", 4) != 0 && std::memcmp(bytes.data(), "PWAD", 4) != 0)) {
            error = "not a WAD file";
            return false;
        }

        iwad = std::memcmp(bytes.data(), "IWAD", 4) == 0;
        const std::int32_t count = ReadS32(bytes.data() + 4);
        const std::int32_t directory = ReadS32(bytes.data() + 8);

        if (count < 0 || directory < 0 || static_cast<std::uint64_t>(directory) + static_cast<std::uint64_t>(count) * 16 > bytes.size()) {
            error = "the WAD's lump directory is damaged";
            return false;
        }

        lumps.reserve(count);
        for (std::int32_t i = 0; i < count; ++i) {
            const std::uint8_t* entry = bytes.data() + directory + i * 16;
            Lump lump;
            lump.offset = static_cast<std::uint32_t>(ReadS32(entry));
            lump.size = static_cast<std::uint32_t>(ReadS32(entry + 4));
            lump.name = LumpName(entry + 8);

            if (static_cast<std::uint64_t>(lump.offset) + lump.size > bytes.size()) {
                error = "lump " + lump.name + " lies outside the file";
                return false;
            }

            lumps.push_back(std::move(lump));
        }

        md5 = ComputeMd5(bytes.data(), bytes.size());
        sourceMd5s = {md5};
        return true;
    }

    bool File::AddOnTop(const File& top, std::string& error) {
        if (sourceMd5s.empty() || top.sourceMd5s.empty()) {
            error = "the WAD isn't open";
            return false;
        }
        if (sourceMd5s.size() + top.sourceMd5s.size() > 32) {
            error = "too many WADs on top of each other";
            return false;
        }

        const std::uint64_t base = bytes.size();
        if (base + top.bytes.size() > 0xFFFFFFFFull) {
            error = "the WADs are too big together";
            return false;
        }

        const auto shift = static_cast<std::uint8_t>(sourceMd5s.size());
        bytes.insert(bytes.end(), top.bytes.begin(), top.bytes.end());
        lumps.reserve(lumps.size() + top.lumps.size());
        for (Lump lump : top.lumps) {
            lump.offset += static_cast<std::uint32_t>(base);
            lump.source = static_cast<std::uint8_t>(lump.source + shift);
            lumps.push_back(std::move(lump));
        }
        sourceMd5s.insert(sourceMd5s.end(), top.sourceMd5s.begin(), top.sourceMd5s.end());
        return true;
    }

    int File::Find(const std::string& name) const {
        for (int i = static_cast<int>(lumps.size()) - 1; i >= 0; --i)
            if (lumps[i].name == name) return i;
        return -1;
    }

    int File::FindBetween(const std::string& name, const std::vector<std::pair<std::string, std::string>>& markers) const {
        int found = -1;
        std::string open; // the end marker we're inside, if any

        for (int i = 0; i < static_cast<int>(lumps.size()); ++i) {
            const std::string& lumpName = lumps[i].name;

            if (open.empty()) {
                for (const auto& [start, end] : markers)
                    if (lumpName == start) open = end;
                continue;
            }

            if (lumpName == open) {
                open.clear();
                continue;
            }

            if (lumpName == name) found = i;
        }

        return found;
    }

    // ---- Identify ----

    namespace {
        struct KnownWad {
            const char* md5;
            const char* name;
        };

        // Whole-file hashes, only to name the game in the notice. The ones
        // marked * were checked against real files on 2026-12-04.
        constexpr KnownWad kCommercialWads[] = {
            {"c4fe9fd920207691a9f493668e0a2083", "The Ultimate Doom"},        // * 1.9 / Steam
            {"1cd63c5ddff1bf8ce844237f580e9cf3", "Doom (registered)"},
            {"f0cefca49926d00903cf57551d901abe", "Doom (shareware)"},
            {"fb35c4a5a9fd49ec29ab6e900572c524", "Doom (BFG Edition)"},
            {"3b37188f6337f15718b617c16e6e7a9c", "Doom (2024 re-release)"},   // *
            {"25e1459ca71d321525f84628f45ca8cd", "Doom II"},                  // * 1.9 / Steam
            {"c3bea40570c23e511a7ed3ebcd9865f7", "Doom II (BFG Edition)"},
            {"64a4c88a871da67492aaa2020a068cd8", "Doom II (2024 re-release)"},// *
            {"4e158d9953c79ccf97bd0663244cc6b6", "Final Doom: TNT Evilution"}, // *
            {"ad7885c17a6b9b79b09d7a7634dd7e2c", "Final Doom: TNT Evilution (2024 re-release)"}, // *
            {"75c8cf89566741fa9d22447604053bd7", "Final Doom: The Plutonia Experiment"},         // *
            {"e47cf6d82a0ccedf8c1c16a284bb5937", "Final Doom: The Plutonia Experiment (2024 re-release)"}, // *
        };

        // id Software's flats, byte for byte the same in every Doom, Doom II
        // and Final Doom IWAD checked, old and re-released (2026-12-04).
        // They catch versions the hash list doesn't know.
        constexpr KnownWad kIdFlats[] = {
            {"4c4a08eca68a65bf505ced09386a8603", "FLOOR4_8"},
            {"10e0b6096750ed60a837d3b9a9a8cae8", "NUKAGE1"},
            {"faaec6dc3a8c1daaf4e8d47af95fe816", "FLAT5_4"},
            {"3cefcd3f3c47216a67f9e776a1c66369", "CEIL3_5"},
            {"649101fa74b71bac22c7c6446ffc308f", "FLOOR0_1"},
            {"f08ed463db37b979c466cb4944800a9c", "TLITE6_4"},
        };

        int CountIdFlats(const File& wad) {
            int matches = 0;
            for (const KnownWad& flat : kIdFlats) {
                const int lump = wad.Find(flat.name);
                if (lump < 0) continue;
                if (ToHex(ComputeMd5(wad.Data(lump), wad.Lumps()[lump].size)) == flat.md5) ++matches;
            }
            return matches;
        }
    }

    Identity Identify(const File& wad) {
        const std::string hash = ToHex(wad.FileMd5());

        for (const KnownWad& known : kCommercialWads)
            if (hash == known.md5) return {Status::Commercial, known.name};

        // id's own art wins over any marker: a WAD carrying it is commercial.
        if (CountIdFlats(wad) >= 3) {
            const bool doom2 = wad.Find("MAP01") >= 0;
            return {Status::Commercial, doom2 ? "Doom II (unknown version)" : "Doom (unknown version)"};
        }

        // Every Freedoom release carries a FREEDOOM lump.
        if (wad.Find("FREEDOOM") >= 0) return {Status::Free, wad.Find("E1M1") >= 0 ? "Freedoom: Phase 1" : "Freedoom: Phase 2"};

        return {Status::Unknown, ""};
    }

    std::string UnsupportedReasonKey(const File& wad) {
        if (!wad.IsIwad()) return {}; // imported on top of an IWAD, which has what it lacks
        if (wad.Find("PLAYPAL") < 0 || wad.Lumps()[wad.Find("PLAYPAL")].size < 768) return "editor.wad_import.error.not_doom_format";
        if (wad.Find("PNAMES") < 0 || wad.Find("TEXTURE1") < 0) return "editor.wad_import.error.not_doom_format";
        return {};
    }

    // ---- Pictures ----

    namespace {
        struct Palette {
            std::uint8_t rgb[256][3]{};
        };

        Palette ReadPalette(const File& wad) {
            Palette palette;
            const int lump = wad.Find("PLAYPAL");
            if (lump >= 0 && wad.Lumps()[lump].size >= 768) std::memcpy(palette.rgb, wad.Data(lump), 768);
            return palette;
        }

        const std::vector<std::pair<std::string, std::string>> kPatchMarkers = {
            {"P_START", "P_END"}, {"PP_START", "PP_END"}, {"P1_START", "P1_END"}, {"P2_START", "P2_END"}, {"P3_START", "P3_END"},
        };

        const std::vector<std::pair<std::string, std::string>> kFlatMarkers = {
            {"F_START", "F_END"}, {"FF_START", "FF_END"}, {"FF_START", "F_END"},
        };

        // The lump named `name` in its namespace (between `markers`), else
        // anywhere. In a stack a later file wins even when its lump is outside
        // the markers: an add-on WAD made for Doom itself (which looks
        // patches up by name only) often has no P_START.
        int FindInNamespace(const File& wad, const std::string& name, const std::vector<std::pair<std::string, std::string>>& markers) {
            const int inNamespace = wad.FindBetween(name, markers);
            const int anywhere = wad.Find(name);
            if (inNamespace < 0) return anywhere;
            if (anywhere >= 0 && wad.Lumps()[anywhere].source > wad.Lumps()[inNamespace].source) return anywhere;
            return inNamespace;
        }

        std::uint32_t LumpBit(const File& wad, const int lump) { return SourceBit(wad.Lumps()[lump].source); }

        // Draws a Doom picture (patch) into `indices` (-1 = empty) at (originX, originY),
        // mirrored left to right when `flip`. Returns false if the patch data is malformed.
        bool DrawPatch(const std::uint8_t* patch, const std::uint32_t size, const int originX, const int originY,
                       const int width, const int height, std::vector<int>& indices, const bool flip = false) {
            if (size < 8) return false;

            const int patchWidth = ReadS16(patch);
            if (patchWidth <= 0 || 8 + static_cast<std::uint32_t>(patchWidth) * 4 > size) return false;

            for (int x = 0; x < patchWidth; ++x) {
                const int column = originX + (flip ? patchWidth - 1 - x : x);
                if (column < 0 || column >= width) continue;

                std::uint32_t position = static_cast<std::uint32_t>(ReadS32(patch + 8 + x * 4));
                int lastTop = -1;

                // Posts: top, length, pad, pixels, pad; 0xFF ends the column.
                while (position < size && patch[position] != 0xFF) {
                    if (position + 3 > size) return false;

                    int top = patch[position];
                    const int length = patch[position + 1];
                    if (position + 3 + length > size) return false;

                    // DeePsea tall patches: a top not below the last one is relative to it.
                    if (top <= lastTop) top += lastTop;
                    lastTop = top;

                    for (int i = 0; i < length; ++i) {
                        const int row = originY + top + i;
                        if (row >= 0 && row < height) indices[row * width + column] = patch[position + 3 + i];
                    }

                    position += 4 + length;
                }
            }

            return true;
        }

        Image ToImage(const std::string& name, const int width, const int height, const std::vector<int>& indices, const Palette& palette) {
            Image image;
            image.name = name;
            image.width = width;
            image.height = height;
            image.rgba.resize(static_cast<std::size_t>(width) * height * 4);

            for (std::size_t i = 0; i < indices.size(); ++i) {
                std::uint8_t* out = image.rgba.data() + i * 4;
                if (indices[i] < 0) continue; // stays transparent black
                out[0] = palette.rgb[indices[i]][0];
                out[1] = palette.rgb[indices[i]][1];
                out[2] = palette.rgb[indices[i]][2];
                out[3] = 255;
            }

            return image;
        }
    }

    std::vector<Image> DecodeWalls(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Image> walls;
        const Palette palette = ReadPalette(wad);

        // PNAMES: patch number -> lump (patch namespace first, then anywhere, as Doom does).
        std::vector<int> patchLumps;
        {
            const int lump = wad.Find("PNAMES");
            if (lump < 0 || wad.Lumps()[lump].size < 4) return walls;

            const std::uint8_t* data = wad.Data(lump);
            const std::uint32_t size = wad.Lumps()[lump].size;
            const std::int32_t count = ReadS32(data);

            for (std::int32_t i = 0; i < count && 4 + static_cast<std::uint32_t>(i + 1) * 8 <= size; ++i) {
                patchLumps.push_back(FindInNamespace(wad, LumpName(data + 4 + i * 8), kPatchMarkers));
            }
        }

        std::unordered_set<std::string> seen;

        for (const char* listName : {"TEXTURE1", "TEXTURE2"}) {
            const int lump = wad.Find(listName);
            if (lump < 0) continue;

            const std::uint8_t* data = wad.Data(lump);
            const std::uint32_t size = wad.Lumps()[lump].size;
            if (size < 4) continue;

            const std::int32_t count = ReadS32(data);
            if (count < 0 || 4 + static_cast<std::uint64_t>(count) * 4 > size) {
                warnings.push_back(std::string(listName) + " is damaged");
                continue;
            }

            for (std::int32_t t = 0; t < count; ++t) {
                const std::uint32_t offset = static_cast<std::uint32_t>(ReadS32(data + 4 + t * 4));
                if (offset + 22 > size) {
                    warnings.push_back(std::string(listName) + ": texture " + std::to_string(t) + " lies outside the lump");
                    continue;
                }

                const std::uint8_t* texture = data + offset;
                const std::string name = LumpName(texture);
                const int width = ReadS16(texture + 12);
                const int height = ReadS16(texture + 14);
                const int patchCount = ReadS16(texture + 20);

                if (!seen.insert(name).second) continue; // Doom uses the first texture of a name
                if (width <= 0 || height <= 0 || patchCount < 0 || offset + 22 + static_cast<std::uint32_t>(patchCount) * 10 > size) {
                    warnings.push_back("texture " + name + " is damaged");
                    continue;
                }

                std::vector<int> indices(static_cast<std::size_t>(width) * height, -1);
                std::uint32_t sources = 0;

                for (int p = 0; p < patchCount; ++p) {
                    const std::uint8_t* entry = texture + 22 + p * 10;
                    const int originX = ReadS16(entry);
                    const int originY = ReadS16(entry + 2);
                    const int patchNumber = ReadS16(entry + 4);

                    if (patchNumber < 0 || patchNumber >= static_cast<int>(patchLumps.size()) || patchLumps[patchNumber] < 0) {
                        warnings.push_back("texture " + name + ": missing patch " + std::to_string(patchNumber));
                        continue;
                    }

                    const int patchLump = patchLumps[patchNumber];
                    sources |= LumpBit(wad, patchLump);
                    if (!DrawPatch(wad.Data(patchLump), wad.Lumps()[patchLump].size, originX, originY, width, height, indices))
                        warnings.push_back("texture " + name + ": patch " + wad.Lumps()[patchLump].name + " is damaged");
                }

                walls.push_back(ToImage(name, width, height, indices, palette));
                walls.back().sources = sources;
            }
        }

        return walls;
    }

    std::vector<Image> DecodeFlats(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Image> flats;
        const Palette palette = ReadPalette(wad);
        std::unordered_map<std::string, std::size_t> byName; // later flats of a name replace earlier ones

        std::string open;
        for (int i = 0; i < static_cast<int>(wad.Lumps().size()); ++i) {
            const Lump& lump = wad.Lumps()[i];

            if (open.empty()) {
                for (const auto& [start, end] : kFlatMarkers)
                    if (lump.name == start) open = end;
                continue;
            }

            if (lump.name == open || lump.name == "F_END" || lump.name == "FF_END") {
                open.clear();
                continue;
            }

            if (lump.size == 0) continue; // F1_START and other inner markers

            int width = 0, height = 0;
            if (lump.size == 4096) width = height = 64;
            else if (lump.size == 8192) { width = 64; height = 128; } // Heretic's tall flats
            else {
                const int side = static_cast<int>(std::lround(std::sqrt(static_cast<double>(lump.size))));
                if (side * side == static_cast<int>(lump.size)) width = height = side;
            }

            if (width == 0) {
                warnings.push_back("flat " + lump.name + " has an unknown size (" + std::to_string(lump.size) + " bytes)");
                continue;
            }

            std::vector<int> indices(static_cast<std::size_t>(width) * height);
            const std::uint8_t* data = wad.Data(i);
            for (std::size_t p = 0; p < indices.size(); ++p) indices[p] = data[p];

            Image image = ToImage(lump.name, width, height, indices, palette);
            image.sources = LumpBit(wad, i);
            if (const auto it = byName.find(lump.name); it != byName.end()) flats[it->second] = std::move(image);
            else {
                byName[lump.name] = flats.size();
                flats.push_back(std::move(image));
            }
        }

        return flats;
    }

    // ---- Sprites and other pictures ----

    namespace {
        const std::vector<std::pair<std::string, std::string>> kSpriteMarkers = {
            {"S_START", "S_END"}, {"SS_START", "SS_END"}, {"SS_START", "S_END"},
        };

        // A Doom picture's size, after checking every column ends inside the
        // lump: other data rarely passes, so it tells pictures from the rest.
        bool PictureSize(const std::uint8_t* data, const std::uint32_t size, int& width, int& height) {
            if (size < 8) return false;
            width = ReadS16(data);
            height = ReadS16(data + 2);
            if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return false;
            if (8 + static_cast<std::uint32_t>(width) * 4 > size) return false;

            const std::uint32_t columnsEnd = 8 + static_cast<std::uint32_t>(width) * 4;
            for (int x = 0; x < width; ++x) {
                std::uint32_t position = static_cast<std::uint32_t>(ReadS32(data + 8 + x * 4));
                if (position < columnsEnd || position >= size) return false;

                while (data[position] != 0xFF) {
                    if (position + 3 > size) return false;
                    const std::uint32_t length = data[position + 1];
                    if (position + 3 + length > size) return false;
                    position += 4 + length;
                    if (position >= size) return false; // no end mark
                }
            }
            return true;
        }

        // The picture at its own size; offsets are not kept.
        std::optional<Image> DecodePicture(const File& wad, const int lump, const std::string& name, const Palette& palette) {
            const std::uint8_t* data = wad.Data(lump);
            const std::uint32_t size = wad.Lumps()[lump].size;
            int width = 0, height = 0;
            if (!PictureSize(data, size, width, height)) return std::nullopt;

            std::vector<int> indices(static_cast<std::size_t>(width) * height, -1);
            if (!DrawPatch(data, size, 0, 0, width, height, indices)) return std::nullopt;
            Image image = ToImage(name, width, height, indices, palette);
            image.sources = LumpBit(wad, lump);
            return image;
        }

        Image Mirrored(const Image& image, const std::string& name) {
            Image mirrored = image;
            mirrored.name = name;
            for (int y = 0; y < image.height; ++y)
                for (int x = 0; x < image.width; ++x)
                    std::memcpy(mirrored.rgba.data() + (static_cast<std::size_t>(y) * image.width + x) * 4,
                                image.rgba.data() + (static_cast<std::size_t>(y) * image.width + (image.width - 1 - x)) * 4, 4);
            return mirrored;
        }

        // Later pictures of a name replace earlier ones, as Doom's lookups do.
        void AddByName(std::vector<Image>& images, std::unordered_map<std::string, std::size_t>& byName, Image image) {
            if (const auto it = byName.find(image.name); it != byName.end()) images[it->second] = std::move(image);
            else {
                byName[image.name] = images.size();
                images.push_back(std::move(image));
            }
        }

        bool StartsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

        bool IsMapMarker(const std::string& name) {
            const bool episodeMap = name.size() == 4 && name[0] == 'E' && std::isdigit(static_cast<unsigned char>(name[1])) && name[2] == 'M' &&
                                    std::isdigit(static_cast<unsigned char>(name[3]));
            const bool doom2Map = name.size() == 5 && StartsWith(name, "MAP") && std::isdigit(static_cast<unsigned char>(name[3])) &&
                                  std::isdigit(static_cast<unsigned char>(name[4]));
            return episodeMap || doom2Map;
        }

        // Lumps that are never pictures: game data, sounds, music, level parts.
        bool IsNeverPicture(const std::string& name) {
            static const std::unordered_set<std::string> kNames = {
                "PLAYPAL", "COLORMAP", "ENDOOM", "PNAMES", "TEXTURE1", "TEXTURE2", "GENMIDI", "DMXGUS", "DMXGUSC",
                "THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS", "NODES", "SECTORS", "REJECT", "BLOCKMAP",
                "BEHAVIOR", "SCRIPTS", "TEXTMAP", "ZNODES", "DIALOGUE", "ENDMAP", "FREEDOOM",
            };
            return kNames.contains(name) || IsMapMarker(name) || StartsWith(name, "D_") || StartsWith(name, "DS") || StartsWith(name, "DP") ||
                   StartsWith(name, "DEMO");
        }
    }

    std::vector<Image> DecodeSprites(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Image> sprites;
        std::unordered_map<std::string, std::size_t> byName;
        const Palette palette = ReadPalette(wad);

        std::string open;
        for (int i = 0; i < static_cast<int>(wad.Lumps().size()); ++i) {
            const Lump& lump = wad.Lumps()[i];

            if (open.empty()) {
                for (const auto& [start, end] : kSpriteMarkers)
                    if (lump.name == start) open = end;
                continue;
            }
            if (lump.name == open || lump.name == "S_END" || lump.name == "SS_END") {
                open.clear();
                continue;
            }
            if (lump.size == 0) continue;

            // NAMEf r: frame f at rotation r; NAMEfrFR also gives frame F at
            // rotation R, drawn mirrored.
            const std::string first = lump.name.size() >= 6 ? lump.name.substr(0, 6) : lump.name;
            std::optional<Image> image = DecodePicture(wad, i, first, palette);
            if (!image) {
                warnings.push_back("sprite " + lump.name + " is not a picture");
                continue;
            }

            if (lump.name.size() == 8) AddByName(sprites, byName, Mirrored(*image, lump.name.substr(0, 4) + lump.name.substr(6, 2)));
            AddByName(sprites, byName, std::move(*image));
        }

        return sprites;
    }

    std::vector<Image> DecodeGraphics(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Image> graphics;
        std::unordered_map<std::string, std::size_t> byName;
        const Palette palette = ReadPalette(wad);

        int depth = 0; // inside X_START ... X_END sections (sprites, flats, patches...)
        for (int i = 0; i < static_cast<int>(wad.Lumps().size()); ++i) {
            const Lump& lump = wad.Lumps()[i];
            const std::string& name = lump.name;

            if (name.size() > 6 && name.ends_with("_START")) { ++depth; continue; }
            if (name.size() > 4 && name.ends_with("_END")) { depth = std::max(0, depth - 1); continue; }
            // Level lumps are all in IsNeverPicture.
            if (depth > 0 || lump.size == 0 || IsNeverPicture(name)) continue;

            if (std::optional<Image> image = DecodePicture(wad, i, name, palette)) AddByName(graphics, byName, std::move(*image));
        }

        (void)warnings; // lumps that aren't pictures are simply other data
        return graphics;
    }

    std::vector<std::string> PatchNames(const File& wad) {
        std::vector<std::string> names;
        const int lump = wad.Find("PNAMES");
        if (lump < 0 || wad.Lumps()[lump].size < 4) return names;
        const std::uint8_t* data = wad.Data(lump);
        const std::uint32_t size = wad.Lumps()[lump].size;
        const std::int32_t count = ReadS32(data);
        for (std::int32_t i = 0; i < count && 4 + static_cast<std::uint32_t>(i + 1) * 8 <= size; ++i) names.push_back(LumpName(data + 4 + i * 8));
        return names;
    }

    // ---- Pictures put together ----

    std::optional<PictureHeader> ReadPictureHeader(const File& wad, const std::string& lump) {
        const int index = wad.Find(lump);
        if (index < 0) return std::nullopt;

        int width = 0, height = 0;
        if (!PictureSize(wad.Data(index), wad.Lumps()[index].size, width, height)) return std::nullopt;
        return PictureHeader{width, height, ReadS16(wad.Data(index) + 4), ReadS16(wad.Data(index) + 6)};
    }

    std::optional<Image> Compose(const File& wad, const std::string& name, const int width, const int height,
                                 const std::vector<Layer>& layers, std::string& error) {
        if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
            error = name + ": bad size " + std::to_string(width) + "x" + std::to_string(height);
            return std::nullopt;
        }

        std::vector<int> indices(static_cast<std::size_t>(width) * height, -1);
        std::uint32_t sources = 0;
        for (const Layer& layer : layers) {
            if (layer.flat) {
                const int lump = FindInNamespace(wad, layer.lump, kFlatMarkers);
                const std::uint32_t size = lump >= 0 ? wad.Lumps()[lump].size : 0;
                const int side = static_cast<int>(std::lround(std::sqrt(static_cast<double>(size))));
                if (lump < 0 || side <= 0 || static_cast<std::uint32_t>(side * side) != size) {
                    error = name + ": no flat " + layer.lump;
                    return std::nullopt;
                }
                sources |= LumpBit(wad, lump);
                const std::uint8_t* data = wad.Data(lump);
                // A tiled flat covers the canvas from (x, y); otherwise one copy at (x, y).
                for (int y = 0; y < height; ++y)
                    for (int x = 0; x < width; ++x) {
                        int fx = x - layer.x, fy = y - layer.y;
                        if (layer.tile) {
                            fx = ((fx % side) + side) % side;
                            fy = ((fy % side) + side) % side;
                        }
                        else if (fx < 0 || fy < 0 || fx >= side || fy >= side) continue;
                        indices[static_cast<std::size_t>(y) * width + x] = data[fy * side + (layer.flip ? side - 1 - fx : fx)];
                    }
                continue;
            }

            const int lump = wad.Find(layer.lump);
            int pictureWidth = 0, pictureHeight = 0;
            if (lump < 0 || !PictureSize(wad.Data(lump), wad.Lumps()[lump].size, pictureWidth, pictureHeight)) {
                error = name + ": no picture " + layer.lump;
                return std::nullopt;
            }
            sources |= LumpBit(wad, lump);
            if (!DrawPatch(wad.Data(lump), wad.Lumps()[lump].size, layer.x, layer.y, width, height, indices, layer.flip)) {
                error = name + ": " + layer.lump + " is damaged";
                return std::nullopt;
            }
        }

        Image image = ToImage(name, width, height, indices, ReadPalette(wad));
        image.sources = sources;
        return image;
    }

    // ---- Sounds and music ----

    namespace {
        void PutLe(std::vector<std::uint8_t>& out, const std::uint32_t value, const int bytes) {
            for (int i = 0; i < bytes; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }

        void PutBe(std::vector<std::uint8_t>& out, const std::uint32_t value, const int bytes) {
            for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }

        std::uint16_t ReadU16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }

        // A DMX sound lump (format 3) as an 8-bit mono WAV, without the 16
        // padding samples DMX keeps at each end.
        std::optional<std::vector<std::uint8_t>> DmxToWav(const std::uint8_t* data, const std::uint32_t size) {
            if (size < 8 || ReadU16(data) != 3) return std::nullopt;
            const std::uint32_t rate = ReadU16(data + 2);
            std::uint32_t count = static_cast<std::uint32_t>(ReadS32(data + 4));
            if (rate == 0) return std::nullopt;
            count = std::min(count, size - 8);

            const std::uint8_t* samples = data + 8;
            if (count > 32) {
                samples += 16;
                count -= 32;
            }

            std::vector<std::uint8_t> wav;
            wav.reserve(44 + count);
            wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
            PutLe(wav, 36 + count, 4);
            wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
            PutLe(wav, 16, 4);
            PutLe(wav, 1, 2);    // PCM
            PutLe(wav, 1, 2);    // mono
            PutLe(wav, rate, 4);
            PutLe(wav, rate, 4); // bytes per second
            PutLe(wav, 1, 2);    // block size
            PutLe(wav, 8, 2);    // bits
            wav.insert(wav.end(), {'d', 'a', 't', 'a'});
            PutLe(wav, count, 4);
            wav.insert(wav.end(), samples, samples + count);
            return wav;
        }

        // Doom's MUS music as a type 0 MIDI file, the way Chocolate Doom's
        // mus2mid does it: 140 ticks a second, MUS channel 15 is percussion.
        std::optional<std::vector<std::uint8_t>> MusToMidi(const std::uint8_t* data, const std::uint32_t size) {
            if (size < 16 || std::memcmp(data, "MUS\x1A", 4) != 0) return std::nullopt;
            std::uint32_t position = ReadU16(data + 6);
            if (position >= size) return std::nullopt;

            static constexpr std::uint8_t kControllers[15] = {0x00, 0x20, 0x01, 0x07, 0x0A, 0x0B, 0x5B, 0x5D,
                                                              0x40, 0x43, 0x78, 0x7B, 0x7E, 0x7F, 0x79};

            std::vector<std::uint8_t> track = {0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20}; // 120 bpm: 70 ticks a beat = 140 a second
            std::uint32_t delay = 0;
            int channelMap[16];
            std::fill(std::begin(channelMap), std::end(channelMap), -1);
            std::uint8_t volumes[16];
            std::fill(std::begin(volumes), std::end(volumes), 127);
            int nextChannel = 0;

            const auto putTime = [&](std::uint32_t value) {
                std::uint8_t groups[5];
                int count = 0;
                do {
                    groups[count++] = static_cast<std::uint8_t>(value & 0x7F);
                    value >>= 7;
                } while (value != 0 && count < 5);
                for (int i = count - 1; i >= 0; --i) track.push_back(static_cast<std::uint8_t>(groups[i] | (i > 0 ? 0x80 : 0)));
            };
            const auto event = [&](std::initializer_list<std::uint8_t> bytes) {
                putTime(delay);
                delay = 0;
                track.insert(track.end(), bytes);
            };
            const auto midiChannel = [&](const int mus) {
                if (mus == 15) return 9;
                if (channelMap[mus] < 0) {
                    channelMap[mus] = std::min(nextChannel++, 15);
                    if (nextChannel == 9) ++nextChannel;
                    event({static_cast<std::uint8_t>(0xB0 | channelMap[mus]), 0x7B, 0x00}); // all notes off, as mus2mid does
                }
                return channelMap[mus];
            };
            const auto read = [&](std::uint8_t& out) {
                if (position >= size) return false;
                out = data[position++];
                return true;
            };

            bool ended = false;
            while (!ended) {
                bool last = false;
                while (!ended && !last) {
                    std::uint8_t descriptor = 0;
                    if (!read(descriptor)) return std::nullopt;
                    last = (descriptor & 0x80) != 0;
                    const int type = (descriptor >> 4) & 7;
                    const int mus = descriptor & 15;
                    std::uint8_t a = 0, b = 0;

                    switch (type) {
                        case 0: { // release note
                            if (!read(a)) return std::nullopt;
                            const int channel = midiChannel(mus);
                            event({static_cast<std::uint8_t>(0x80 | channel), static_cast<std::uint8_t>(a & 0x7F), 0x00});
                            break;
                        }
                        case 1: { // play note
                            if (!read(a)) return std::nullopt;
                            if (a & 0x80) {
                                if (!read(b)) return std::nullopt;
                                volumes[mus] = static_cast<std::uint8_t>(b & 0x7F);
                            }
                            const int channel = midiChannel(mus);
                            event({static_cast<std::uint8_t>(0x90 | channel), static_cast<std::uint8_t>(a & 0x7F), volumes[mus]});
                            break;
                        }
                        case 2: { // pitch wheel
                            if (!read(a)) return std::nullopt;
                            const int channel = midiChannel(mus);
                            const int bend = a * 64;
                            event({static_cast<std::uint8_t>(0xE0 | channel), static_cast<std::uint8_t>(bend & 0x7F), static_cast<std::uint8_t>((bend >> 7) & 0x7F)});
                            break;
                        }
                        case 3: { // system event: a valueless controller
                            if (!read(a)) return std::nullopt;
                            if (a < 10 || a > 14) break;
                            const int channel = midiChannel(mus);
                            event({static_cast<std::uint8_t>(0xB0 | channel), kControllers[a], 0x00});
                            break;
                        }
                        case 4: { // change controller (0: instrument)
                            if (!read(a) || !read(b)) return std::nullopt;
                            const int channel = midiChannel(mus);
                            const std::uint8_t value = b > 127 ? 127 : b;
                            if (a == 0) event({static_cast<std::uint8_t>(0xC0 | channel), value});
                            else if (a < 10) event({static_cast<std::uint8_t>(0xB0 | channel), kControllers[a], value});
                            break;
                        }
                        case 5: break; // end of measure
                        case 6: ended = true; break;
                        default: return std::nullopt;
                    }
                }

                if (!ended) { // a delay follows the last event of a group
                    std::uint32_t time = 0;
                    std::uint8_t byte = 0;
                    do {
                        if (!read(byte)) return std::nullopt;
                        time = time * 128 + (byte & 0x7F);
                    } while (byte & 0x80);
                    delay += time;
                }
            }

            putTime(delay);
            track.insert(track.end(), {0xFF, 0x2F, 0x00});

            std::vector<std::uint8_t> midi = {'M', 'T', 'h', 'd'};
            PutBe(midi, 6, 4);
            PutBe(midi, 0, 2);  // one track
            PutBe(midi, 1, 2);
            PutBe(midi, 70, 2); // ticks per beat
            midi.insert(midi.end(), {'M', 'T', 'r', 'k'});
            PutBe(midi, static_cast<std::uint32_t>(track.size()), 4);
            midi.insert(midi.end(), track.begin(), track.end());
            return midi;
        }

        void AddAudio(std::vector<Audio>& list, std::unordered_map<std::string, std::size_t>& byName, Audio audio) {
            if (const auto it = byName.find(audio.name); it != byName.end()) list[it->second] = std::move(audio);
            else {
                byName[audio.name] = list.size();
                list.push_back(std::move(audio));
            }
        }
    }

    std::vector<Audio> DecodeSounds(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Audio> sounds;
        std::unordered_map<std::string, std::size_t> byName;

        for (int i = 0; i < static_cast<int>(wad.Lumps().size()); ++i) {
            const Lump& lump = wad.Lumps()[i];
            if (!StartsWith(lump.name, "DS") || lump.size == 0) continue;

            if (std::optional<std::vector<std::uint8_t>> wav = DmxToWav(wad.Data(i), lump.size))
                AddAudio(sounds, byName, {lump.name, ".wav", std::move(*wav), LumpBit(wad, i)});
            else warnings.push_back("sound " + lump.name + " is not a Doom sound");
        }
        return sounds;
    }

    std::vector<Audio> DecodeMusic(const File& wad, std::vector<std::string>& warnings) {
        std::vector<Audio> songs;
        std::unordered_map<std::string, std::size_t> byName;

        for (int i = 0; i < static_cast<int>(wad.Lumps().size()); ++i) {
            const Lump& lump = wad.Lumps()[i];
            if (!StartsWith(lump.name, "D_") || lump.size < 4) continue;

            const std::uint8_t* data = wad.Data(i);
            const std::uint32_t source = LumpBit(wad, i);
            if (std::memcmp(data, "MThd", 4) == 0) AddAudio(songs, byName, {lump.name, ".mid", {data, data + lump.size}, source});
            else if (std::memcmp(data, "OggS", 4) == 0) AddAudio(songs, byName, {lump.name, ".ogg", {data, data + lump.size}, source});
            else if (std::optional<std::vector<std::uint8_t>> midi = MusToMidi(data, lump.size))
                AddAudio(songs, byName, {lump.name, ".mid", std::move(*midi), source});
            else warnings.push_back("music " + lump.name + " is in a format the engine can't play");
        }
        return songs;
    }

    std::string DataHash(const std::vector<std::uint8_t>& bytes) { return ToHex(ComputeMd5(bytes.data(), bytes.size())); }

    // ---- Hash and PNG ----

    std::string PixelHash(const int width, const int height, const std::uint8_t* rgba) {
        const std::size_t pixelBytes = static_cast<std::size_t>(width) * height * 4;
        std::vector<std::uint8_t> bytes(8 + pixelBytes);
        for (int i = 0; i < 4; ++i) {
            bytes[i] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(width) >> (8 * i));
            bytes[4 + i] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(height) >> (8 * i));
        }
        if (pixelBytes > 0) std::memcpy(bytes.data() + 8, rgba, pixelBytes);
        return ToHex(ComputeMd5(bytes.data(), bytes.size()));
    }

    std::string PixelHash(const Image& image) { return PixelHash(image.width, image.height, image.rgba.data()); }

    namespace {
        std::uint32_t Crc32(const std::uint8_t* data, const std::size_t size, std::uint32_t crc = 0) {
            static const auto kTable = [] {
                std::array<std::uint32_t, 256> table{};
                for (std::uint32_t n = 0; n < 256; ++n) {
                    std::uint32_t c = n;
                    for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    table[n] = c;
                }
                return table;
            }();

            crc = ~crc;
            for (std::size_t i = 0; i < size; ++i) crc = kTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
            return ~crc;
        }

        void PutU32(std::vector<std::uint8_t>& out, const std::uint32_t value) {
            out.push_back(static_cast<std::uint8_t>(value >> 24));
            out.push_back(static_cast<std::uint8_t>(value >> 16));
            out.push_back(static_cast<std::uint8_t>(value >> 8));
            out.push_back(static_cast<std::uint8_t>(value));
        }

        void PutChunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& data) {
            PutU32(out, static_cast<std::uint32_t>(data.size()));
            const std::size_t typeAt = out.size();
            out.insert(out.end(), type, type + 4);
            out.insert(out.end(), data.begin(), data.end());
            PutU32(out, Crc32(out.data() + typeAt, 4 + data.size()));
        }
    }

    std::vector<std::uint8_t> EncodeStoredPng(const Image& image) {
        // Raw scanlines: filter byte 0, then the row.
        const std::size_t rowBytes = static_cast<std::size_t>(image.width) * 4;
        std::vector<std::uint8_t> raw;
        raw.reserve((rowBytes + 1) * image.height);
        for (int y = 0; y < image.height; ++y) {
            raw.push_back(0);
            raw.insert(raw.end(), image.rgba.begin() + y * rowBytes, image.rgba.begin() + (y + 1) * rowBytes);
        }

        // zlib stream of stored deflate blocks (at most 65535 bytes each).
        std::vector<std::uint8_t> zlib = {0x78, 0x01};
        std::size_t done = 0;
        do {
            const std::size_t length = std::min<std::size_t>(65535, raw.size() - done);
            const bool last = done + length == raw.size();
            zlib.push_back(last ? 1 : 0);
            zlib.push_back(static_cast<std::uint8_t>(length));
            zlib.push_back(static_cast<std::uint8_t>(length >> 8));
            zlib.push_back(static_cast<std::uint8_t>(~length));
            zlib.push_back(static_cast<std::uint8_t>(~length >> 8));
            zlib.insert(zlib.end(), raw.begin() + done, raw.begin() + done + length);
            done += length;
        } while (done < raw.size());

        std::uint32_t a = 1, b = 0;
        for (const std::uint8_t byte : raw) {
            a = (a + byte) % 65521;
            b = (b + a) % 65521;
        }
        PutU32(zlib, (b << 16) | a);

        std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        std::vector<std::uint8_t> header;
        PutU32(header, static_cast<std::uint32_t>(image.width));
        PutU32(header, static_cast<std::uint32_t>(image.height));
        header.insert(header.end(), {8, 6, 0, 0, 0}); // 8-bit RGBA, no interlace
        PutChunk(png, "IHDR", header);
        PutChunk(png, "IDAT", zlib);
        PutChunk(png, "IEND", {});
        return png;
    }
}
