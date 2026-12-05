//
// Created by berke on 12/4/2026.
//
// MIDI on an emulated OPL3 (ymfm's YMF262), played the way Doom's DMX sound
// driver plays it: GENMIDI instruments (one or two 2-operator voices each),
// DMX's volume curve, fixed-pitch percussion on channel 10. 18 voices (the
// OPL3's two banks), each voice its own OPL channel.

#include "Headers/Runtime/Sound/MidiSynth.hpp"

#include <ymfm_opl.h>
#include <tml.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace OplMidi {
    struct Operator {
        std::uint8_t tremolo = 0;  // register 0x20: AM, vibrato, sustain, KSR, multiplier
        std::uint8_t attack = 0;   // 0x60
        std::uint8_t sustain = 0;  // 0x80
        std::uint8_t waveform = 0; // 0xE0
        std::uint8_t scale = 0;    // 0x40 top two bits: key scale level
        std::uint8_t level = 0;    // 0x40 low six bits: attenuation
    };

    struct Voice {
        Operator modulator;
        std::uint8_t feedback = 0; // 0xC0: feedback and connection (bit 0 = additive)
        Operator carrier;
        std::int16_t noteOffset = 0;
    };

    struct Instrument {
        std::uint16_t flags = 0;
        std::uint8_t fineTune = 128; // the second voice's detune, 128 = none
        std::uint8_t fixedNote = 0;
        Voice voices[2];
    };

    struct Bank {
        std::array<Instrument, 175> instruments; // 128 melodic, then percussion for keys 35-81
    };
}

namespace {
    using namespace OplMidi;

    constexpr std::uint16_t FLAG_FIXED_PITCH = 0x0001;
    constexpr std::uint16_t FLAG_DOUBLE_VOICE = 0x0004;

    constexpr int INSTRUMENT_COUNT = 175;
    constexpr size_t HEADER_SIZE = 8;
    constexpr size_t INSTRUMENT_SIZE = 36;

    constexpr int FIRST_PERCUSSION_KEY = 35;
    constexpr int LAST_PERCUSSION_KEY = 81;
    constexpr int PERCUSSION_CHANNEL = 9;

    constexpr int VOICE_COUNT = 18;

    // Operator register offsets of the 9 channels in one bank; the carrier
    // is the modulator + 3.
    constexpr std::uint16_t MODULATOR_OFFSETS[9] = {0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12};

    // DMX's MIDI volume (0-127) to loudness (0-127) curve.
    constexpr std::uint8_t VOLUME_CURVE[128] = {
        0, 1, 3, 5, 6, 8, 10, 11, 13, 14, 16, 17, 19, 20, 22, 23,
        25, 26, 27, 29, 30, 32, 33, 34, 36, 37, 39, 41, 43, 45, 47, 49,
        50, 52, 54, 55, 57, 59, 60, 61, 63, 64, 66, 67, 68, 69, 71, 72,
        73, 74, 75, 76, 77, 79, 80, 81, 82, 83, 84, 84, 85, 86, 87, 88,
        89, 90, 91, 92, 92, 93, 94, 95, 96, 96, 97, 98, 99, 99, 100, 101,
        101, 102, 103, 103, 104, 105, 105, 106, 107, 107, 108, 109, 109, 110, 110, 111,
        112, 112, 113, 113, 114, 114, 115, 115, 116, 117, 117, 118, 118, 119, 119, 120,
        120, 121, 121, 122, 122, 123, 123, 123, 124, 124, 125, 125, 126, 126, 127, 127,
    };

    Operator ReadOperator(const unsigned char* p) {
        return Operator{p[0], p[1], p[2], p[3], static_cast<std::uint8_t>(p[4] & 0xC0), static_cast<std::uint8_t>(p[5] & 0x3F)};
    }

    struct Channel {
        int program = 0;
        int volume = 100;
        int expression = 127;
        int pan = 64;
        int bend = 0;               // -8192..8191
        float bendRange = 2.0f;     // semitones at full bend
        bool sustain = false;
        int rpnMsb = 127, rpnLsb = 127;
    };

    struct OplVoice {
        bool keyOn = false;         // false: free (maybe still ringing out its release)
        bool held = false;          // released while the sustain pedal was down
        int channel = 0;
        int key = 0;                // the MIDI key that started it
        int velocity = 0;
        const Instrument* instrument = nullptr;
        int part = 0;               // which of the instrument's two voices
        std::uint64_t age = 0;      // when it last started or stopped
        std::uint8_t regB0 = 0;     // block + F-number high bits, without key-on
    };

    class ChipInterface : public ymfm::ymfm_interface {};

    class Player {
    public:
        explicit Player(const Bank& bank) : bank(bank), chip(chipInterface) {
            chip.reset();
            Write(0x105, 0x01); // OPL3 mode
            Write(0x104, 0x00); // no 4-operator channels
            Write(0x01, 0x20);  // waveform select
            Write(0x08, 0x00);
            Write(0xBD, 0x00);  // no rhythm mode

            for (int v = 0; v < VOICE_COUNT; ++v) {
                Write(RegisterFor(v, 0xB0), 0x00);
                Write(OperatorRegister(v, 0x40, false), 0x3F);
                Write(OperatorRegister(v, 0x40, true), 0x3F);
            }
        }

        void Event(const tml_message& message) {
            const int channel = message.channel & 0x0F;
            const int key = static_cast<unsigned char>(message.key) & 0x7F;
            const int value = static_cast<unsigned char>(message.velocity) & 0x7F;

            switch (message.type) {
                case TML_NOTE_ON:
                    if (value == 0) NoteOff(channel, key);
                    else NoteOn(channel, key, value);
                    break;
                case TML_NOTE_OFF: NoteOff(channel, key); break;
                case TML_PROGRAM_CHANGE: channels[channel].program = static_cast<unsigned char>(message.program) & 0x7F; break;
                case TML_PITCH_BEND:
                    channels[channel].bend = static_cast<int>(message.pitch_bend) - 8192;
                    UpdateChannelVoices(channel, false, true, false);
                    break;
                case TML_CONTROL_CHANGE: Controller(channel, static_cast<unsigned char>(message.control) & 0x7F, value); break;
                default: break;
            }
        }

        void Generate(std::vector<int16_t>& out, size_t frames) {
            const size_t start = out.size();
            out.resize(start + frames * 2);
            Generate(out.data() + start, frames);
        }

        // Interleaved stereo straight into `out`.
        void Generate(int16_t* out, size_t frames) {
            std::array<ymfm::ymf262::output_data, 256> buffer;
            while (frames > 0) {
                const size_t count = std::min(frames, buffer.size());
                chip.generate(buffer.data(), static_cast<std::uint32_t>(count));
                for (size_t i = 0; i < count; ++i) {
                    *out++ = static_cast<int16_t>(buffer[i].data[0]);
                    *out++ = static_cast<int16_t>(buffer[i].data[1]);
                }
                frames -= count;
            }
        }

    private:
        const Bank& bank;
        ChipInterface chipInterface;
        ymfm::ymf262 chip;
        std::array<Channel, 16> channels{};
        std::array<OplVoice, VOICE_COUNT> voices{};
        std::uint64_t clock = 0;

        void Write(const std::uint16_t reg, const std::uint8_t value) {
            if (reg & 0x100) {
                chip.write(2, static_cast<std::uint8_t>(reg & 0xFF));
                chip.write(3, value);
            }
            else {
                chip.write(0, static_cast<std::uint8_t>(reg));
                chip.write(1, value);
            }
        }

        static std::uint16_t RegisterFor(const int voice, const std::uint16_t base) {
            return static_cast<std::uint16_t>((voice >= 9 ? 0x100 : 0) | (base + voice % 9));
        }

        static std::uint16_t OperatorRegister(const int voice, const std::uint16_t base, const bool carrier) {
            return static_cast<std::uint16_t>((voice >= 9 ? 0x100 : 0) | (base + MODULATOR_OFFSETS[voice % 9] + (carrier ? 3 : 0)));
        }

        void Controller(const int channel, const int control, const int value) {
            Channel& state = channels[channel];
            switch (control) {
                case 7: state.volume = value; UpdateChannelVoices(channel, true, false, false); break;
                case 11: state.expression = value; UpdateChannelVoices(channel, true, false, false); break;
                case 10: state.pan = value; UpdateChannelVoices(channel, false, false, true); break;
                case 64:
                    state.sustain = value >= 64;
                    if (!state.sustain) {
                        for (int v = 0; v < VOICE_COUNT; ++v)
                            if (voices[v].keyOn && voices[v].held && voices[v].channel == channel) KeyOff(v);
                    }
                    break;
                case 101: state.rpnMsb = value; break;
                case 100: state.rpnLsb = value; break;
                case 6: // data entry: RPN 0,0 is the pitch bend range
                    if (state.rpnMsb == 0 && state.rpnLsb == 0) state.bendRange = static_cast<float>(value);
                    break;
                case 38:
                    if (state.rpnMsb == 0 && state.rpnLsb == 0) state.bendRange = std::floor(state.bendRange) + static_cast<float>(value) / 100.0f;
                    break;
                case 121: // reset all controllers
                    state.expression = 127;
                    state.bend = 0;
                    state.sustain = false;
                    state.rpnMsb = state.rpnLsb = 127;
                    UpdateChannelVoices(channel, true, true, false);
                    break;
                case 120: case 123: // all sound off, all notes off
                    for (int v = 0; v < VOICE_COUNT; ++v)
                        if (voices[v].keyOn && voices[v].channel == channel) KeyOff(v);
                    break;
                default: break;
            }
        }

        void NoteOn(const int channel, const int key, const int velocity) {
            int instrumentIndex = channels[channel].program;
            if (channel == PERCUSSION_CHANNEL) {
                if (key < FIRST_PERCUSSION_KEY || key > LAST_PERCUSSION_KEY) return;
                instrumentIndex = 128 + key - FIRST_PERCUSSION_KEY;
            }

            const Instrument& instrument = bank.instruments[static_cast<size_t>(instrumentIndex)];
            const int parts = (instrument.flags & FLAG_DOUBLE_VOICE) ? 2 : 1;

            for (int part = 0; part < parts; ++part) {
                const int v = AllocateVoice();
                OplVoice& voice = voices[v];
                voice.keyOn = true;
                voice.held = false;
                voice.channel = channel;
                voice.key = key;
                voice.velocity = velocity;
                voice.instrument = &instrument;
                voice.part = part;
                voice.age = ++clock;

                ProgramVoice(v);
                SetVolume(v);
                SetFrequency(v, true);
            }
        }

        void NoteOff(const int channel, const int key) {
            for (int v = 0; v < VOICE_COUNT; ++v) {
                OplVoice& voice = voices[v];
                if (!voice.keyOn || voice.held || voice.channel != channel || voice.key != key) continue;

                if (channels[channel].sustain) voice.held = true;
                else KeyOff(v);
            }
        }

        void KeyOff(const int v) {
            OplVoice& voice = voices[v];
            voice.keyOn = false;
            voice.held = false;
            voice.age = ++clock;
            Write(RegisterFor(v, 0xB0), voice.regB0);
        }

        // A free voice, the one that stopped longest ago so recent releases
        // ring out; with none free, the oldest sounding one.
        int AllocateVoice() {
            int best = -1;
            for (int v = 0; v < VOICE_COUNT; ++v)
                if (!voices[v].keyOn && (best < 0 || voices[v].age < voices[best].age)) best = v;

            if (best < 0) {
                best = 0;
                for (int v = 1; v < VOICE_COUNT; ++v)
                    if (voices[v].age < voices[best].age) best = v;
                KeyOff(best);
            }

            return best;
        }

        void WriteOperator(const int v, const Operator& op, const bool carrier) {
            Write(OperatorRegister(v, 0x20, carrier), op.tremolo);
            Write(OperatorRegister(v, 0x60, carrier), op.attack);
            Write(OperatorRegister(v, 0x80, carrier), op.sustain);
            Write(OperatorRegister(v, 0xE0, carrier), op.waveform);
        }

        void ProgramVoice(const int v) {
            const Voice& data = voices[v].instrument->voices[voices[v].part];
            // Silence first so the new instrument doesn't click in at the old level.
            Write(OperatorRegister(v, 0x40, true), 0x3F);
            WriteOperator(v, data.modulator, false);
            WriteOperator(v, data.carrier, true);
            Write(OperatorRegister(v, 0x40, false), static_cast<std::uint8_t>(data.modulator.scale | data.modulator.level));
            SetPan(v);
        }

        void SetPan(const int v) {
            const Voice& data = voices[v].instrument->voices[voices[v].part];
            const int pan = channels[voices[v].channel].pan;
            const std::uint8_t sides = pan < 48 ? 0x10 : pan > 80 ? 0x20 : 0x30; // A = left, B = right
            Write(RegisterFor(v, 0xC0), static_cast<std::uint8_t>((data.feedback & 0x0F) | sides));
        }

        void SetVolume(const int v) {
            const OplVoice& voice = voices[v];
            const Channel& channel = channels[voice.channel];
            const Voice& data = voice.instrument->voices[voice.part];

            const int channelVolume = std::clamp(channel.volume * channel.expression / 127, 0, 127);
            const int midiVolume = 2 * (VOLUME_CURVE[channelVolume] + 1);
            const int fullVolume = (VOLUME_CURVE[voice.velocity] * midiVolume) >> 9;
            const int carrierLevel = 0x3F - std::clamp(fullVolume, 0, 0x3F);

            Write(OperatorRegister(v, 0x40, true), static_cast<std::uint8_t>(carrierLevel | data.carrier.scale));

            // Additive (non-modulated) voices: the modulator is heard too.
            if ((data.feedback & 0x01) && data.modulator.level != 0x3F) {
                const int modulatorLevel = std::max<int>(data.modulator.level, carrierLevel);
                Write(OperatorRegister(v, 0x40, false), static_cast<std::uint8_t>(modulatorLevel | data.modulator.scale));
            }
        }

        void SetFrequency(const int v, const bool keyOn) {
            OplVoice& voice = voices[v];
            const Instrument& instrument = *voice.instrument;
            const Channel& channel = channels[voice.channel];

            int note = ((instrument.flags & FLAG_FIXED_PITCH) ? instrument.fixedNote : voice.key) +
                       instrument.voices[voice.part].noteOffset;
            // DMX folds notes into its 8 octaves...
            while (note < 0) note += 12;
            while (note > 95) note -= 12;
            // ...and its note 0 is C0 (16.35 Hz), MIDI note 12: GENMIDI banks
            // are tuned for that, so everything sounds an octave up from MIDI.
            double semitones = note + 12 + channel.bend / 8192.0 * channel.bendRange;
            if (voice.part == 1) semitones += (instrument.fineTune / 2 - 64) / 32.0;

            const double hertz = 440.0 * std::pow(2.0, (semitones - 69.0) / 12.0);

            // F-number = Hz * 2^(20 - block) / rate; the lowest block it fits in.
            int block = 0;
            double fnumber = hertz * static_cast<double>(1 << 20) / SAMPLE_RATE;
            while (fnumber >= 1023.5 && block < 7) {
                fnumber /= 2.0;
                ++block;
            }
            const int fnum = std::clamp(static_cast<int>(std::lround(fnumber)), 0, 1023);

            voice.regB0 = static_cast<std::uint8_t>((block << 2) | (fnum >> 8));
            Write(RegisterFor(v, 0xA0), static_cast<std::uint8_t>(fnum & 0xFF));
            Write(RegisterFor(v, 0xB0), static_cast<std::uint8_t>(voice.regB0 | (keyOn ? 0x20 : 0)));
        }

        void UpdateChannelVoices(const int channel, const bool volume, const bool pitch, const bool pan) {
            for (int v = 0; v < VOICE_COUNT; ++v) {
                if (!voices[v].keyOn || voices[v].channel != channel) continue;
                if (volume) SetVolume(v);
                if (pitch) SetFrequency(v, true);
                if (pan) SetPan(v);
            }
        }
    };
}

namespace OplMidi {
    std::shared_ptr<const Bank> LoadBank(const std::vector<unsigned char>& bytes, std::string& error) {
        if (bytes.size() < HEADER_SIZE + INSTRUMENT_COUNT * INSTRUMENT_SIZE || std::memcmp(bytes.data(), "#OPL_II#", 8) != 0) {
            error = "not a GENMIDI instrument bank";
            return nullptr;
        }

        auto bank = std::make_shared<Bank>();
        for (int i = 0; i < INSTRUMENT_COUNT; ++i) {
            const unsigned char* p = bytes.data() + HEADER_SIZE + static_cast<size_t>(i) * INSTRUMENT_SIZE;
            Instrument& instrument = bank->instruments[static_cast<size_t>(i)];
            instrument.flags = static_cast<std::uint16_t>(p[0] | p[1] << 8);
            instrument.fineTune = p[2];
            instrument.fixedNote = p[3];

            for (int part = 0; part < 2; ++part) {
                const unsigned char* v = p + 4 + part * 16;
                Voice& voice = instrument.voices[part];
                voice.modulator = ReadOperator(v);
                voice.feedback = v[6];
                voice.carrier = ReadOperator(v + 7);
                voice.noteOffset = static_cast<std::int16_t>(v[14] | v[15] << 8);
            }
        }

        return bank;
    }

    struct Renderer::Impl {
        std::shared_ptr<const Bank> bank;
        Player player;

        explicit Impl(std::shared_ptr<const Bank> bankIn) : bank(std::move(bankIn)), player(*bank) {}
    };

    Renderer::Renderer(std::shared_ptr<const Bank> bank) : impl(std::make_unique<Impl>(std::move(bank))) {}
    Renderer::~Renderer() = default;

    void Renderer::Event(const tml_message& message) { impl->player.Event(message); }
    void Renderer::Generate(int16_t* out, const size_t frames) { impl->player.Generate(out, frames); }

    void Render(const Bank& bank, const tml_message* firstMessage, const unsigned lengthMs, std::vector<int16_t>& out) {
        const auto player = std::make_unique<Player>(bank);
        const std::uint64_t totalFrames = static_cast<std::uint64_t>(lengthMs) * SAMPLE_RATE / 1000;

        out.clear();
        out.reserve(static_cast<size_t>(totalFrames) * 2);

        std::uint64_t frame = 0;
        for (const tml_message* message = firstMessage; message != nullptr; message = message->next) {
            const std::uint64_t at = std::min<std::uint64_t>(static_cast<std::uint64_t>(message->time) * SAMPLE_RATE / 1000, totalFrames);
            if (at > frame) {
                player->Generate(out, static_cast<size_t>(at - frame));
                frame = at;
            }
            player->Event(*message);
        }

        if (totalFrames > frame) player->Generate(out, static_cast<size_t>(totalFrames - frame));
    }
}
