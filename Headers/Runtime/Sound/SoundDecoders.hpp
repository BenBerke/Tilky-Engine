//
// Created by berke on 10/31/2026.
//

#ifndef TILKY_ENGINE_SOUNDDECODERS_HPP
#define TILKY_ENGINE_SOUNDDECODERS_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Decodes the compressed sound formats (MP3 with dr_mp3, OGG Vorbis with
// stb_vorbis, FLAC with dr_flac) to 16-bit PCM for an OpenAL buffer, and
// renders MIDI (.mid / .midi, see MidiSynth). WAV stays with SDL_LoadWAV in
// SoundManager.
namespace SoundDecoders {
    struct PCM {
        std::vector<int16_t> samples; // interleaved
        int channels = 0;
        int sampleRate = 0;
    };

    // ".mp3", ".ogg", ".flac", ".mid" or ".midi", any case.
    [[nodiscard]] bool IsCompressedExtension(const std::string& extension);

    // False with `error` set when the file can't be read or decoded.
    bool Decode(const std::filesystem::path& path, PCM& out, std::string& error);

    // Length and format without decoding the sound (headers, or an MP3 frame
    // scan). Any of .wav/.mp3/.ogg/.flac/.mid/.midi. Seconds = frames / sampleRate.
    struct Info {
        std::uint64_t frames = 0;
        int channels = 0;
        int sampleRate = 0;
    };
    bool ReadInfo(const std::filesystem::path& path, Info& out, std::string& error);

    // Music: a sound decoded a piece at a time while it plays, instead of all
    // at once when it loads (see SoundManager::PlayStreamOnSource).
    class Stream {
    public:
        virtual ~Stream() = default;

        // Up to `frames` frames of interleaved 16-bit PCM into `out`. Fewer
        // only at the end; 0 once it has ended.
        virtual std::size_t Read(int16_t* out, std::size_t frames) = 0;

        int channels = 0;
        int sampleRate = 0;
    };

    // Any of .wav/.mp3/.ogg/.flac/.mid/.midi, mono or stereo. Null with
    // `error` set when it can't be read. Safe on any thread.
    std::unique_ptr<Stream> OpenStream(const std::filesystem::path& path, std::string& error);
}

#endif //TILKY_ENGINE_SOUNDDECODERS_HPP
