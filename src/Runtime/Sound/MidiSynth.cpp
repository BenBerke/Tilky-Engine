//
// Created by berke on 12/4/2026.
//
// TinySoundFont's two single-file libraries are implemented in this
// translation unit only. stb_vorbis (implemented in SoundDecoders.cpp) is
// declared first so .sf3 SoundFonts, whose samples are Vorbis, load too.

#include "Headers/Runtime/Sound/MidiSynth.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Project/ProjectManager.hpp"

#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>

#define TSF_IMPLEMENTATION
#include <tsf.h>

#define TML_IMPLEMENTATION
#include <tml.h>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;

namespace {
    constexpr int SOUNDFONT_SAMPLE_RATE = 44100;

    // tml_load_memory's list, freed with the object.
    struct Song {
        tml_message* first = nullptr;
        unsigned lengthMs = 0;

        Song() = default;
        Song(const Song&) = delete;
        Song& operator=(const Song&) = delete;
        ~Song() { tml_free(first); }
    };

    bool LoadSong(const std::vector<unsigned char>& bytes, Song& song, std::string& error) {
        if (bytes.empty() || bytes.size() > static_cast<size_t>(INT_MAX)) {
            error = "the file is empty or too big";
            return false;
        }

        song.first = tml_load_memory(bytes.data(), static_cast<int>(bytes.size()));
        if (song.first == nullptr) {
            error = "not a valid MIDI file";
            return false;
        }

        // The last message's time, the end-of-track included: where the song ends.
        unsigned length = 0;
        tml_get_info(song.first, nullptr, nullptr, nullptr, nullptr, &length);
        song.lengthMs = length;

        if (song.lengthMs == 0) {
            error = "it has no notes in it";
            return false;
        }

        return true;
    }

    // Where a bank comes from: the project's file in Assets, or the engine's default.
    fs::path ResolveBank(const std::string& projectFile, const char* engineDefault) {
        if (!projectFile.empty()) return ProjectManager::GetAssetsPath() / fs::path(projectFile);
        return ProjectManager::FindAssetPath(engineDefault);
    }

    // The loaded banks, kept between renders (a SoundFont takes a moment to
    // load) until ReleaseBanks. TinySoundFont's copies share one reference
    // count that isn't atomic, so tsf_copy / tsf_close happen under the lock.
    std::mutex bankMutex;
    fs::path soundFontPath;
    tsf* soundFont = nullptr;
    fs::path oplBankPath;
    std::shared_ptr<const OplMidi::Bank> oplBank;

    // Caller holds bankMutex.
    bool EnsureSoundFont(const fs::path& path, std::string& error) {
        if (soundFont != nullptr && soundFontPath == path) return true;

        if (soundFont != nullptr) tsf_close(soundFont);
        soundFont = nullptr;
        soundFontPath.clear();

        std::vector<unsigned char> bytes;
        if (!AssetFS::ReadFile(path, bytes) || bytes.empty() || bytes.size() > static_cast<size_t>(INT_MAX)) {
            error = "couldn't read the SoundFont " + path.generic_string();
            return false;
        }

        soundFont = tsf_load_memory(bytes.data(), static_cast<int>(bytes.size()));
        if (soundFont == nullptr) {
            error = "not a valid SoundFont (.sf2 or .sf3): " + path.generic_string();
            return false;
        }

        soundFontPath = path;
        spdlog::info("Loaded MIDI SoundFont {}", path.generic_string());
        return true;
    }

    // Caller holds bankMutex.
    bool EnsureOplBank(const fs::path& path, std::string& error) {
        if (oplBank != nullptr && oplBankPath == path) return true;

        oplBank.reset();
        oplBankPath.clear();

        std::vector<unsigned char> bytes;
        if (!AssetFS::ReadFile(path, bytes)) {
            error = "couldn't read the OPL instrument bank " + path.generic_string();
            return false;
        }

        std::string bankError;
        oplBank = OplMidi::LoadBank(bytes, bankError);
        if (oplBank == nullptr) {
            error = bankError + ": " + path.generic_string();
            return false;
        }

        oplBankPath = path;
        spdlog::info("Loaded MIDI OPL bank {}", path.generic_string());
        return true;
    }

    void ApplySoundFontMessage(tsf* synth, const tml_message& message) {
        const int channel = message.channel & 0x0F;
        switch (message.type) {
            case TML_PROGRAM_CHANGE:
                tsf_channel_set_presetnumber(synth, channel, static_cast<unsigned char>(message.program) & 0x7F, channel == 9);
                break;
            case TML_NOTE_ON:
                tsf_channel_note_on(synth, channel, static_cast<unsigned char>(message.key) & 0x7F,
                                    static_cast<float>(static_cast<unsigned char>(message.velocity) & 0x7F) / 127.0f);
                break;
            case TML_NOTE_OFF:
                tsf_channel_note_off(synth, channel, static_cast<unsigned char>(message.key) & 0x7F);
                break;
            case TML_PITCH_BEND:
                tsf_channel_set_pitchwheel(synth, channel, message.pitch_bend);
                break;
            case TML_CONTROL_CHANGE:
                tsf_channel_midi_control(synth, channel, static_cast<unsigned char>(message.control) & 0x7F,
                                         static_cast<unsigned char>(message.control_value) & 0x7F);
                break;
            default: break;
        }
    }

    // A SoundFont copy set up for one song, as RenderSoundFont uses it. Null
    // with `error` set if the SoundFont can't be loaded.
    tsf* MakeSoundFontSynth(const fs::path& bankPath, std::string& error) {
        tsf* synth = nullptr;
        {
            std::lock_guard lock(bankMutex);
            if (!EnsureSoundFont(bankPath, error)) return nullptr;
            synth = tsf_copy(soundFont);
        }
        if (synth == nullptr) {
            error = "out of memory";
            return nullptr;
        }

        tsf_set_output(synth, TSF_STEREO_INTERLEAVED, SOUNDFONT_SAMPLE_RATE, 0.0f);
        tsf_channel_set_bank_preset(synth, 9, 128, 0); // General MIDI drums
        return synth;
    }

    void CloseSoundFontSynth(tsf* synth) {
        std::lock_guard lock(bankMutex);
        tsf_close(synth);
    }

    // MidiSynth::OpenStream's song: the messages played as the frames reach them.
    class MidiStream final : public SoundDecoders::Stream {
    public:
        std::unique_ptr<Song> song;
        const tml_message* next = nullptr;
        std::uint64_t frame = 0;
        std::uint64_t totalFrames = 0;

        tsf* soundFontSynth = nullptr;                // one of these two
        std::unique_ptr<OplMidi::Renderer> oplSynth;

        // SoundFont: rendered in the same pieces RenderSoundFont uses (its
        // output depends on where each tsf_render_float call starts), kept in
        // `mix` until read; and the gain that keeps it under full scale,
        // lowered for good the first time a sample would clip.
        std::vector<float> mix;
        size_t mixRead = 0; // frames of `mix` already handed out
        float gain = 1.0f;

        ~MidiStream() override {
            if (soundFontSynth != nullptr) CloseSoundFontSynth(soundFontSynth);
        }

        size_t Read(int16_t* out, const size_t frames) override {
            if (soundFontSynth != nullptr) return ReadSoundFont(out, frames);

            size_t done = 0;
            while (done < frames && frame < totalFrames) {
                while (next != nullptr && MessageFrame(*next) <= frame) {
                    if (soundFontSynth != nullptr) ApplySoundFontMessage(soundFontSynth, *next);
                    else oplSynth->Event(*next);
                    next = next->next;
                }

                const std::uint64_t until = next != nullptr ? MessageFrame(*next) : totalFrames;
                const size_t count = static_cast<size_t>(std::min<std::uint64_t>(frames - done, until - frame));
                oplSynth->Generate(out + done * 2, count);

                done += count;
                frame += count;
            }
            return done;
        }

    private:
        [[nodiscard]] std::uint64_t MessageFrame(const tml_message& message) const {
            return std::min<std::uint64_t>(static_cast<std::uint64_t>(message.time) * static_cast<std::uint64_t>(sampleRate) / 1000, totalFrames);
        }

        // `frame` counts frames rendered into `mix`, ahead of what was read.
        size_t ReadSoundFont(int16_t* out, const size_t frames) {
            size_t done = 0;
            while (done < frames) {
                const size_t waiting = mix.size() / 2 - mixRead;
                if (waiting > 0) {
                    const size_t count = std::min(waiting, frames - done);
                    for (size_t i = 0; i < count * 2; ++i) {
                        const float sample = mix[mixRead * 2 + i];
                        const float level = std::abs(sample) * gain;
                        if (level > 0.98f) gain *= 0.98f / level;
                        out[done * 2 + i] = static_cast<int16_t>(std::lround(std::clamp(sample * gain * 32767.0f, -32768.0f, 32767.0f)));
                    }
                    mixRead += count;
                    done += count;
                    continue;
                }

                if (frame >= totalFrames) break;

                while (next != nullptr && MessageFrame(*next) <= frame) {
                    ApplySoundFontMessage(soundFontSynth, *next);
                    next = next->next;
                }

                const std::uint64_t until = next != nullptr ? MessageFrame(*next) : totalFrames;
                const int count = static_cast<int>(std::min<std::uint64_t>(until - frame, 4096));
                mix.assign(static_cast<size_t>(count) * 2, 0.0f);
                tsf_render_float(soundFontSynth, mix.data(), count, 0);
                mixRead = 0;
                frame += static_cast<std::uint64_t>(count);
            }
            return done;
        }
    };

    bool RenderSoundFont(const Song& song, const fs::path& bankPath, SoundDecoders::PCM& out, std::string& error) {
        tsf* synth = MakeSoundFontSynth(bankPath, error);
        if (synth == nullptr) return false;

        const std::uint64_t totalFrames = static_cast<std::uint64_t>(song.lengthMs) * SOUNDFONT_SAMPLE_RATE / 1000;
        // Rendered in float, so a song too loud for 16 bits can be turned
        // down as a whole below instead of clipping.
        std::vector<float> mix(static_cast<size_t>(totalFrames) * 2, 0.0f);

        std::uint64_t frame = 0;
        const auto renderTo = [&](const std::uint64_t target) {
            while (frame < target) {
                const int count = static_cast<int>(std::min<std::uint64_t>(target - frame, 4096));
                tsf_render_float(synth, mix.data() + frame * 2, count, 0);
                frame += static_cast<std::uint64_t>(count);
            }
        };

        for (const tml_message* message = song.first; message != nullptr; message = message->next) {
            renderTo(std::min<std::uint64_t>(static_cast<std::uint64_t>(message->time) * SOUNDFONT_SAMPLE_RATE / 1000, totalFrames));
            ApplySoundFontMessage(synth, *message);
        }
        renderTo(totalFrames);
        CloseSoundFontSynth(synth);

        float peak = 0.0f;
        for (const float sample : mix) peak = std::max(peak, std::abs(sample));
        const float scale = 32767.0f * (peak > 0.98f ? 0.98f / peak : 1.0f);

        out.samples.resize(mix.size());
        for (size_t i = 0; i < mix.size(); ++i)
            out.samples[i] = static_cast<int16_t>(std::lround(std::clamp(mix[i] * scale, -32768.0f, 32767.0f)));

        out.channels = 2;
        out.sampleRate = SOUNDFONT_SAMPLE_RATE;
        return true;
    }

    bool RenderOpl(const Song& song, const fs::path& bankPath, SoundDecoders::PCM& out, std::string& error) {
        std::shared_ptr<const OplMidi::Bank> bank;
        {
            std::lock_guard lock(bankMutex);
            if (!EnsureOplBank(bankPath, error)) return false;
            bank = oplBank;
        }

        OplMidi::Render(*bank, song.first, song.lengthMs, out.samples);
        out.channels = 2;
        out.sampleRate = OplMidi::SAMPLE_RATE;
        return true;
    }
}

namespace MidiSynth {
    bool IsMidiExtension(const std::string& extension) {
        std::string lower = extension;
        std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return lower == ".mid" || lower == ".midi";
    }

    bool Render(const std::vector<unsigned char>& midiBytes, SoundDecoders::PCM& out, std::string& error) {
        Song song;
        if (!LoadSong(midiBytes, song, error)) return false;

        const ProjectManager::MidiSettings settings = ProjectManager::GetMidiSettings();
        out = {};

        if (settings.synth == ProjectManager::MIDI_SYNTH_SOUNDFONT)
            return RenderSoundFont(song, ResolveBank(settings.soundFont, ProjectManager::DEFAULT_MIDI_SOUNDFONT), out, error);

        return RenderOpl(song, ResolveBank(settings.oplBank, ProjectManager::DEFAULT_MIDI_OPL_BANK), out, error);
    }

    std::unique_ptr<SoundDecoders::Stream> OpenStream(const std::vector<unsigned char>& midiBytes, std::string& error) {
        auto song = std::make_unique<Song>();
        if (!LoadSong(midiBytes, *song, error)) return nullptr;

        const ProjectManager::MidiSettings settings = ProjectManager::GetMidiSettings();
        auto stream = std::make_unique<MidiStream>();
        stream->channels = 2;

        if (settings.synth == ProjectManager::MIDI_SYNTH_SOUNDFONT) {
            stream->soundFontSynth = MakeSoundFontSynth(ResolveBank(settings.soundFont, ProjectManager::DEFAULT_MIDI_SOUNDFONT), error);
            if (stream->soundFontSynth == nullptr) return nullptr;
            stream->sampleRate = SOUNDFONT_SAMPLE_RATE;
        }
        else {
            std::shared_ptr<const OplMidi::Bank> bank;
            {
                std::lock_guard lock(bankMutex);
                if (!EnsureOplBank(ResolveBank(settings.oplBank, ProjectManager::DEFAULT_MIDI_OPL_BANK), error)) return nullptr;
                bank = oplBank;
            }
            stream->oplSynth = std::make_unique<OplMidi::Renderer>(std::move(bank));
            stream->sampleRate = OplMidi::SAMPLE_RATE;
        }

        stream->totalFrames = static_cast<std::uint64_t>(song->lengthMs) * static_cast<std::uint64_t>(stream->sampleRate) / 1000;
        stream->next = song->first;
        stream->song = std::move(song);
        return stream;
    }

    bool ReadInfo(const std::vector<unsigned char>& midiBytes, SoundDecoders::Info& out, std::string& error) {
        Song song;
        if (!LoadSong(midiBytes, song, error)) return false;

        const bool soundFontSynth = ProjectManager::GetMidiSettings().synth == ProjectManager::MIDI_SYNTH_SOUNDFONT;
        out.channels = 2;
        out.sampleRate = soundFontSynth ? SOUNDFONT_SAMPLE_RATE : OplMidi::SAMPLE_RATE;
        out.frames = static_cast<std::uint64_t>(song.lengthMs) * static_cast<std::uint64_t>(out.sampleRate) / 1000;
        return true;
    }

    void ReleaseBanks() {
        std::lock_guard lock(bankMutex);
        if (soundFont != nullptr) tsf_close(soundFont);
        soundFont = nullptr;
        soundFontPath.clear();
        oplBank.reset();
        oplBankPath.clear();
    }
}
