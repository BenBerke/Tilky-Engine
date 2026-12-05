#ifndef TILKY_ENGINE_WADREADER_HPP
#define TILKY_ENGINE_WADREADER_HPP

// Reads a Doom-format WAD: tells what it is (commercial, free or unknown)
// and decodes its walls (TEXTURE1/TEXTURE2 composites) and flats to RGBA.
//
// The editor's WAD import uses it, and an exported game uses it once at
// startup to rebuild art from the player's own WAD (WadRebuild). Nothing
// here may ever run per frame. No engine dependencies.

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Wad {
    using Md5 = std::array<std::uint8_t, 16>;

    Md5 ComputeMd5(const void* data, std::size_t size);
    std::string ToHex(const Md5& digest);

    struct Lump {
        std::string name; // upper case, at most 8 characters
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };

    class File {
    public:
        bool Open(const std::filesystem::path& path, std::string& error);

        [[nodiscard]] bool IsIwad() const { return iwad; }
        [[nodiscard]] const std::vector<Lump>& Lumps() const { return lumps; }
        [[nodiscard]] const std::vector<std::uint8_t>& Bytes() const { return bytes; }
        [[nodiscard]] const Md5& FileMd5() const { return md5; }

        // The LAST lump with this name (what Doom's W_CheckNumForName finds), or -1.
        [[nodiscard]] int Find(const std::string& name) const;
        // Same, only among lumps strictly between the two markers (any of the pairs).
        [[nodiscard]] int FindBetween(const std::string& name, const std::vector<std::pair<std::string, std::string>>& markers) const;

        [[nodiscard]] const std::uint8_t* Data(int lump) const { return bytes.data() + lumps[lump].offset; }

    private:
        std::vector<std::uint8_t> bytes;
        std::vector<Lump> lumps;
        Md5 md5{};
        bool iwad = false;
    };

    // ---- What a WAD is ----

    enum class Status {
        Commercial, // id Software's (or another known commercial) game: never shipped with a game
        Free,       // known free to redistribute (Freedoom)
        Unknown,    // the user decides; restricted unless they say otherwise
    };

    struct Identity {
        Status status = Status::Unknown;
        std::string gameName; // "The Ultimate Doom", "Freedoom: Phase 2"... empty when unknown
    };

    Identity Identify(const File& wad);

    // Why this WAD can't be imported yet (a PWAD, or not a Doom-format IWAD),
    // as a localisation key; empty when it can.
    std::string UnsupportedReasonKey(const File& wad);

    // ---- Pictures ----

    struct Image {
        std::string name;  // lump / texture name as the WAD spells it
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> rgba; // width * height * 4, rows top to bottom
    };

    // Every wall texture in TEXTURE1 then TEXTURE2 (the first of a name wins,
    // as in Doom), composed from its patches. Gaps are alpha 0. Warnings
    // (missing patches...) are appended to `warnings`.
    std::vector<Image> DecodeWalls(const File& wad, std::vector<std::string>& warnings);

    // Every flat between F_START and F_END (the last of a name wins).
    std::vector<Image> DecodeFlats(const File& wad, std::vector<std::string>& warnings);

    // MD5 of the decoded picture (size and pixels), hex. Two WAD versions
    // whose picture hashes match have the same art, whatever else differs.
    std::string PixelHash(const Image& image);
    std::string PixelHash(int width, int height, const std::uint8_t* rgba);

    // The picture as an uncompressed PNG: fast to write and to load.
    std::vector<std::uint8_t> EncodeStoredPng(const Image& image);
}

#endif // TILKY_ENGINE_WADREADER_HPP
