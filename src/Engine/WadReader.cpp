#include "Headers/Engine/WadReader.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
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
        if (!wad.IsIwad()) return "editor.wad_import.error.pwad";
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

        // Draws a Doom picture (patch) into `indices` (-1 = empty) at (originX, originY).
        // Returns false if the patch data is malformed.
        bool DrawPatch(const std::uint8_t* patch, const std::uint32_t size, const int originX, const int originY,
                       const int width, const int height, std::vector<int>& indices) {
            if (size < 8) return false;

            const int patchWidth = ReadS16(patch);
            if (patchWidth <= 0 || 8 + static_cast<std::uint32_t>(patchWidth) * 4 > size) return false;

            for (int x = 0; x < patchWidth; ++x) {
                const int column = originX + x;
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
                const std::string name = LumpName(data + 4 + i * 8);
                int patch = wad.FindBetween(name, kPatchMarkers);
                if (patch < 0) patch = wad.Find(name);
                patchLumps.push_back(patch);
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
                    if (!DrawPatch(wad.Data(patchLump), wad.Lumps()[patchLump].size, originX, originY, width, height, indices))
                        warnings.push_back("texture " + name + ": patch " + wad.Lumps()[patchLump].name + " is damaged");
                }

                walls.push_back(ToImage(name, width, height, indices, palette));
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
            if (const auto it = byName.find(lump.name); it != byName.end()) flats[it->second] = std::move(image);
            else {
                byName[lump.name] = flats.size();
                flats.push_back(std::move(image));
            }
        }

        return flats;
    }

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
