#ifndef TILKY_ENGINE_WADREADER_HPP
#define TILKY_ENGINE_WADREADER_HPP

// Reads a Doom-format WAD: tells what it is (commercial, free or unknown)
// and decodes its walls (TEXTURE1/TEXTURE2 composites), flats, sprites and
// other pictures to RGBA, its sounds to WAV and its music to MIDI.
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
        std::uint8_t source = 0; // which file of a stack it came from (see File::AddOnTop): 0 = the first
    };

    // Bit `source` of a picture's or sound's `sources` mask.
    inline std::uint32_t SourceBit(const int source) { return 1u << (source < 31 ? source : 31); }

    class File {
    public:
        bool Open(const std::filesystem::path& path, std::string& error);

        [[nodiscard]] bool IsIwad() const { return iwad; }
        [[nodiscard]] const std::vector<Lump>& Lumps() const { return lumps; }
        [[nodiscard]] const std::vector<std::uint8_t>& Bytes() const { return bytes; }
        [[nodiscard]] const Md5& FileMd5() const { return md5; } // the first file's, in a stack

        // Loads `top`'s lumps after this file's, the way Doom loads an add-on
        // WAD (PWAD) over the game's WAD (IWAD): a lump of the same name in
        // `top` wins, marker sections of both count. Each lump keeps the
        // number of the file it came from (Lump::source).
        bool AddOnTop(const File& top, std::string& error);
        // How many files this one is made of (1 unless AddOnTop was used).
        [[nodiscard]] int SourceCount() const { return static_cast<int>(sourceMd5s.size()); }

        // The LAST lump with this name (what Doom's W_CheckNumForName finds), or -1.
        [[nodiscard]] int Find(const std::string& name) const;
        // Same, only among lumps strictly between the two markers (any of the pairs).
        [[nodiscard]] int FindBetween(const std::string& name, const std::vector<std::pair<std::string, std::string>>& markers) const;

        [[nodiscard]] const std::uint8_t* Data(int lump) const { return bytes.data() + lumps[lump].offset; }

    private:
        std::vector<std::uint8_t> bytes;
        std::vector<Lump> lumps;
        Md5 md5{};
        std::vector<Md5> sourceMd5s; // one per file in the stack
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

    // Why this WAD can't be imported (an IWAD that isn't in Doom's format),
    // as a localisation key; empty when it can. A PWAD is always accepted:
    // it's imported on top of an IWAD.
    std::string UnsupportedReasonKey(const File& wad);

    // ---- Pictures ----

    struct Image {
        std::string name;  // lump / texture name as the WAD spells it
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> rgba; // width * height * 4, rows top to bottom
        std::uint32_t sources = 0; // SourceBit of each file of a stack whose lumps drew it (the palette not counted)
    };

    // Every wall texture in TEXTURE1 then TEXTURE2 (the first of a name wins,
    // as in Doom), composed from its patches. Gaps are alpha 0. Warnings
    // (missing patches...) are appended to `warnings`.
    std::vector<Image> DecodeWalls(const File& wad, std::vector<std::string>& warnings);

    // Every flat between F_START and F_END (the last of a name wins).
    std::vector<Image> DecodeFlats(const File& wad, std::vector<std::string>& warnings);

    // Every sprite between S_START and S_END (SS_ too; the last of a name
    // wins), named by frame and rotation. A lump for two mirrored rotations
    // (TROOA2A8) gives two pictures: TROOA2 as stored and TROOA8 flipped.
    // Doom's picture offsets are not kept.
    std::vector<Image> DecodeSprites(const File& wad, std::vector<std::string>& warnings);

    // Every other picture outside the marker sections and levels: status
    // bar, menus, fonts, title and intermission screens...
    std::vector<Image> DecodeGraphics(const File& wad, std::vector<std::string>& warnings);

    // The patch names PNAMES lists (upper case), the wall pieces textures are
    // made of. An add-on WAD often keeps them outside P_START...P_END.
    std::vector<std::string> PatchNames(const File& wad);

    // ---- Pictures put together ----
    // What an FPS template's art is made of (see WadSwap): lumps placed on a
    // canvas of its own size, so the same file can be made again from any
    // version of the WAD.

    struct PictureHeader {
        int width = 0;
        int height = 0;
        int left = 0; // Doom's offsets: where the picture's origin is
        int top = 0;
    };

    // The size and offsets of the picture lump `lump` (the last of the name), if it is one.
    std::optional<PictureHeader> ReadPictureHeader(const File& wad, const std::string& lump);

    struct Layer {
        std::string lump;
        int x = 0; // the picture's top-left corner on the canvas (offsets not applied)
        int y = 0;
        bool flip = false; // mirrored left to right
        bool flat = false; // a flat (F_START ... F_END) instead of a picture
        bool tile = false; // a flat repeated over the whole canvas, starting at (x, y)
    };

    // A width x height picture (transparent where no layer draws) with the
    // layers drawn in order. Empty, with `error` set, if a lump is missing or damaged.
    std::optional<Image> Compose(const File& wad, const std::string& name, int width, int height,
                                 const std::vector<Layer>& layers, std::string& error);

    // ---- Sounds and music ----

    struct Audio {
        std::string name;      // lump name
        std::string extension; // ".wav", ".mid" or ".ogg"
        std::vector<std::uint8_t> bytes; // the whole file
        std::uint32_t sources = 0; // SourceBit of the file of a stack it came from
    };

    // The DS* sound effects as 8-bit mono WAVs (the PC speaker's DP* are left out).
    std::vector<Audio> DecodeSounds(const File& wad, std::vector<std::string>& warnings);

    // The D_* songs: MUS converted to MIDI; MIDI and Ogg as stored.
    std::vector<Audio> DecodeMusic(const File& wad, std::vector<std::string>& warnings);

    // MD5 of a decoded sound or song file, hex.
    std::string DataHash(const std::vector<std::uint8_t>& bytes);

    // MD5 of the decoded picture (size and pixels), hex. Two WAD versions
    // whose picture hashes match have the same art, whatever else differs.
    std::string PixelHash(const Image& image);
    std::string PixelHash(int width, int height, const std::uint8_t* rgba);

    // The picture as an uncompressed PNG: fast to write and to load.
    std::vector<std::uint8_t> EncodeStoredPng(const Image& image);
}

#endif // TILKY_ENGINE_WADREADER_HPP
