//
// Created by berke on 10/31/2026.
//
// The decoder libraries are single files: their implementations live in
// this translation unit only.

#include "Headers/Runtime/Sound/SoundDecoders.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Runtime/Sound/MidiSynth.hpp"

#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>

#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>

// stb_vorbis is a .c file; its macros (L, C, R...) stay in here.
#include <stb_vorbis.c>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>

namespace {
    std::string Lower(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // Read through std::filesystem so paths with any characters work; the
    // libraries' own file opening uses the narrow C runtime.
    bool ReadFile(const std::filesystem::path& path, std::vector<unsigned char>& bytes, std::string& error) {
        if (!AssetFS::ReadFile(path, bytes)) {
            error = "couldn't open the file";
            return false;
        }

        if (bytes.empty()) {
            error = "the file is empty";
            return false;
        }

        return true;
    }

    bool DecodeMP3(const std::vector<unsigned char>& bytes, SoundDecoders::PCM& out, std::string& error) {
        drmp3_config config{};
        drmp3_uint64 frames = 0;
        drmp3_int16* samples = drmp3_open_memory_and_read_pcm_frames_s16(bytes.data(), bytes.size(), &config, &frames, nullptr);
        if (!samples) {
            error = "not a valid MP3";
            return false;
        }

        out.channels = static_cast<int>(config.channels);
        out.sampleRate = static_cast<int>(config.sampleRate);
        out.samples.assign(samples, samples + frames * config.channels);
        drmp3_free(samples, nullptr);
        return true;
    }

    bool DecodeFLAC(const std::vector<unsigned char>& bytes, SoundDecoders::PCM& out, std::string& error) {
        unsigned int channels = 0, sampleRate = 0;
        drflac_uint64 frames = 0;
        drflac_int16* samples = drflac_open_memory_and_read_pcm_frames_s16(bytes.data(), bytes.size(), &channels, &sampleRate, &frames, nullptr);
        if (!samples) {
            error = "not a valid FLAC";
            return false;
        }

        out.channels = static_cast<int>(channels);
        out.sampleRate = static_cast<int>(sampleRate);
        out.samples.assign(samples, samples + frames * channels);
        drflac_free(samples, nullptr);
        return true;
    }

    bool DecodeOGG(const std::vector<unsigned char>& bytes, SoundDecoders::PCM& out, std::string& error) {
        int channels = 0, sampleRate = 0;
        short* samples = nullptr;
        const int frames = stb_vorbis_decode_memory(bytes.data(), static_cast<int>(bytes.size()), &channels, &sampleRate, &samples);
        if (frames < 0 || !samples) {
            error = "not a valid OGG Vorbis";
            return false;
        }

        out.channels = channels;
        out.sampleRate = sampleRate;
        out.samples.assign(samples, samples + static_cast<size_t>(frames) * static_cast<size_t>(channels));
        std::free(samples);
        return true;
    }
}

namespace SoundDecoders {
    bool IsCompressedExtension(const std::string& extension) {
        const std::string lower = Lower(extension);
        return lower == ".mp3" || lower == ".ogg" || lower == ".flac" || MidiSynth::IsMidiExtension(lower);
    }

    bool Decode(const std::filesystem::path& path, PCM& out, std::string& error) {
        std::vector<unsigned char> bytes;
        if (!ReadFile(path, bytes, error)) return false;

        const std::string extension = Lower(path.extension().string());
        out = {};

        bool ok = false;
        if (extension == ".mp3") ok = DecodeMP3(bytes, out, error);
        else if (extension == ".flac") ok = DecodeFLAC(bytes, out, error);
        else if (extension == ".ogg") ok = DecodeOGG(bytes, out, error);
        else if (MidiSynth::IsMidiExtension(extension)) ok = MidiSynth::Render(bytes, out, error);
        else error = "not an MP3, OGG, FLAC or MIDI file";

        if (ok && out.samples.empty()) {
            error = "it has no sound in it";
            return false;
        }

        return ok;
    }

    bool ReadInfo(const std::filesystem::path& path, Info& out, std::string& error) {
        std::vector<unsigned char> bytes;
        if (!ReadFile(path, bytes, error)) return false;

        const std::string extension = Lower(path.extension().string());
        out = {};

        if (extension == ".mp3") {
            drmp3 mp3;
            if (!drmp3_init_memory(&mp3, bytes.data(), bytes.size(), nullptr)) {
                error = "not a valid MP3";
                return false;
            }
            out.channels = static_cast<int>(mp3.channels);
            out.sampleRate = static_cast<int>(mp3.sampleRate);
            out.frames = drmp3_get_pcm_frame_count(&mp3);
            drmp3_uninit(&mp3);
            return true;
        }

        if (extension == ".flac") {
            drflac* flac = drflac_open_memory(bytes.data(), bytes.size(), nullptr);
            if (flac == nullptr) {
                error = "not a valid FLAC";
                return false;
            }
            out.channels = static_cast<int>(flac->channels);
            out.sampleRate = static_cast<int>(flac->sampleRate);
            out.frames = flac->totalPCMFrameCount;
            drflac_close(flac);
            return true;
        }

        if (extension == ".ogg") {
            int vorbisError = 0;
            stb_vorbis* vorbis = stb_vorbis_open_memory(bytes.data(), static_cast<int>(bytes.size()), &vorbisError, nullptr);
            if (vorbis == nullptr) {
                error = "not a valid OGG Vorbis";
                return false;
            }
            const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
            out.channels = info.channels;
            out.sampleRate = static_cast<int>(info.sample_rate);
            out.frames = stb_vorbis_stream_length_in_samples(vorbis);
            stb_vorbis_close(vorbis);
            return true;
        }

        if (MidiSynth::IsMidiExtension(extension)) return MidiSynth::ReadInfo(bytes, out, error);

        if (extension == ".wav") {
            // RIFF chunks: "fmt " has the format, "data" the samples.
            const auto u16 = [&](const size_t at) { return static_cast<std::uint32_t>(bytes[at] | bytes[at + 1] << 8); };
            const auto u32 = [&](const size_t at) { return u16(at) | u16(at + 2) << 16; };
            const auto is = [&](const size_t at, const char* id) { return std::equal(id, id + 4, bytes.begin() + static_cast<std::ptrdiff_t>(at)); };

            if (bytes.size() < 12 || !is(0, "RIFF") || !is(8, "WAVE")) {
                error = "not a valid WAV";
                return false;
            }

            std::uint32_t blockAlign = 0;
            std::uint64_t dataSize = 0;
            bool foundData = false;

            for (size_t position = 12; position + 8 <= bytes.size();) {
                const size_t body = position + 8;
                const std::uint64_t length = u32(position + 4);

                if (is(position, "fmt ") && length >= 16 && body + 16 <= bytes.size()) {
                    out.channels = static_cast<int>(u16(body + 2));
                    out.sampleRate = static_cast<int>(u32(body + 4));
                    blockAlign = u16(body + 12);
                }
                else if (is(position, "data")) {
                    dataSize = std::min<std::uint64_t>(length, bytes.size() - body);
                    foundData = true;
                }

                position = body + static_cast<size_t>(length + (length & 1));
            }

            if (out.sampleRate <= 0 || blockAlign == 0 || !foundData) {
                error = "not a valid WAV";
                return false;
            }

            out.frames = dataSize / blockAlign;
            return true;
        }

        error = "not a WAV, MP3, OGG, FLAC or MIDI file";
        return false;
    }
}
