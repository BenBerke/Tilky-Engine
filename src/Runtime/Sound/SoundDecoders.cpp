//
// Created by berke on 10/31/2026.
//
// The decoder libraries are single files: their implementations live in
// this translation unit only.

#include "Headers/Runtime/Sound/SoundDecoders.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Runtime/Sound/MidiSynth.hpp"

#include <SDL3/SDL.h>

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

    // The streams keep the file's bytes: the decoders read from them.
    class Mp3Stream final : public SoundDecoders::Stream {
    public:
        std::vector<unsigned char> bytes;
        drmp3 mp3{};
        bool open = false;

        ~Mp3Stream() override {
            if (open) drmp3_uninit(&mp3);
        }

        size_t Read(int16_t* out, const size_t frames) override {
            return static_cast<size_t>(drmp3_read_pcm_frames_s16(&mp3, frames, out));
        }
    };

    class FlacStream final : public SoundDecoders::Stream {
    public:
        std::vector<unsigned char> bytes;
        drflac* flac = nullptr;

        ~FlacStream() override {
            if (flac != nullptr) drflac_close(flac);
        }

        size_t Read(int16_t* out, const size_t frames) override {
            return static_cast<size_t>(drflac_read_pcm_frames_s16(flac, frames, out));
        }
    };

    class OggStream final : public SoundDecoders::Stream {
    public:
        std::vector<unsigned char> bytes;
        stb_vorbis* vorbis = nullptr;

        ~OggStream() override {
            if (vorbis != nullptr) stb_vorbis_close(vorbis);
        }

        size_t Read(int16_t* out, const size_t frames) override {
            size_t done = 0;
            while (done < frames) {
                const int got = stb_vorbis_get_samples_short_interleaved(
                    vorbis, channels, out + done * static_cast<size_t>(channels), static_cast<int>((frames - done) * static_cast<size_t>(channels)));
                if (got <= 0) break;
                done += static_cast<size_t>(got);
            }
            return done;
        }
    };

    // WAV is decoded whole (it is PCM already) and handed out in pieces.
    class PcmStream final : public SoundDecoders::Stream {
    public:
        std::vector<int16_t> samples;
        size_t frame = 0;

        size_t Read(int16_t* out, const size_t frames) override {
            const size_t total = samples.size() / static_cast<size_t>(channels);
            const size_t count = std::min(frames, total - frame);
            std::copy_n(samples.data() + frame * static_cast<size_t>(channels), count * static_cast<size_t>(channels), out);
            frame += count;
            return count;
        }
    };

    bool OpenWav(const std::vector<unsigned char>& bytes, PcmStream& stream, std::string& error) {
        SDL_IOStream* io = SDL_IOFromConstMem(bytes.data(), bytes.size());
        SDL_AudioSpec spec{};
        Uint8* data = nullptr;
        Uint32 length = 0;
        if (io == nullptr || !SDL_LoadWAV_IO(io, true, &spec, &data, &length)) {
            error = std::string("not a valid WAV: ") + SDL_GetError();
            return false;
        }

        // Any WAV sample format becomes 16-bit.
        const SDL_AudioSpec target{SDL_AUDIO_S16, spec.channels, spec.freq};
        Uint8* converted = nullptr;
        int convertedLength = 0;
        const bool ok = SDL_ConvertAudioSamples(&spec, data, static_cast<int>(length), &target, &converted, &convertedLength);
        SDL_free(data);
        if (!ok) {
            error = std::string("couldn't convert the WAV: ") + SDL_GetError();
            return false;
        }

        stream.channels = spec.channels;
        stream.sampleRate = spec.freq;
        stream.samples.assign(reinterpret_cast<const int16_t*>(converted),
                              reinterpret_cast<const int16_t*>(converted) + convertedLength / static_cast<int>(sizeof(int16_t)));
        SDL_free(converted);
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

    std::unique_ptr<Stream> OpenStream(const std::filesystem::path& path, std::string& error) {
        std::vector<unsigned char> bytes;
        if (!ReadFile(path, bytes, error)) return nullptr;

        const std::string extension = Lower(path.extension().string());
        std::unique_ptr<Stream> stream;

        if (extension == ".mp3") {
            auto mp3 = std::make_unique<Mp3Stream>();
            mp3->bytes = std::move(bytes);
            mp3->open = drmp3_init_memory(&mp3->mp3, mp3->bytes.data(), mp3->bytes.size(), nullptr);
            if (!mp3->open) error = "not a valid MP3";
            else {
                mp3->channels = static_cast<int>(mp3->mp3.channels);
                mp3->sampleRate = static_cast<int>(mp3->mp3.sampleRate);
                stream = std::move(mp3);
            }
        }
        else if (extension == ".flac") {
            auto flac = std::make_unique<FlacStream>();
            flac->bytes = std::move(bytes);
            flac->flac = drflac_open_memory(flac->bytes.data(), flac->bytes.size(), nullptr);
            if (flac->flac == nullptr) error = "not a valid FLAC";
            else {
                flac->channels = static_cast<int>(flac->flac->channels);
                flac->sampleRate = static_cast<int>(flac->flac->sampleRate);
                stream = std::move(flac);
            }
        }
        else if (extension == ".ogg") {
            auto ogg = std::make_unique<OggStream>();
            ogg->bytes = std::move(bytes);
            int vorbisError = 0;
            ogg->vorbis = stb_vorbis_open_memory(ogg->bytes.data(), static_cast<int>(ogg->bytes.size()), &vorbisError, nullptr);
            if (ogg->vorbis == nullptr) error = "not a valid OGG Vorbis";
            else {
                const stb_vorbis_info info = stb_vorbis_get_info(ogg->vorbis);
                ogg->channels = info.channels;
                ogg->sampleRate = static_cast<int>(info.sample_rate);
                stream = std::move(ogg);
            }
        }
        else if (MidiSynth::IsMidiExtension(extension)) stream = MidiSynth::OpenStream(bytes, error);
        else if (extension == ".wav") {
            auto wav = std::make_unique<PcmStream>();
            if (OpenWav(bytes, *wav, error)) stream = std::move(wav);
        }
        else error = "not a WAV, MP3, OGG, FLAC or MIDI file";

        if (stream != nullptr && (stream->channels < 1 || stream->channels > 2 || stream->sampleRate <= 0)) {
            error = std::to_string(stream->channels) + " channels; use mono or stereo";
            return nullptr;
        }

        return stream;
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
