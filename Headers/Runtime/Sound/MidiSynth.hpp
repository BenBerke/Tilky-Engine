//
// Created by berke on 12/4/2026.
//

#ifndef TILKY_ENGINE_MIDISYNTH_HPP
#define TILKY_ENGINE_MIDISYNTH_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Headers/Runtime/Sound/SoundDecoders.hpp"

struct tml_message; // TinySoundFont's tml.h

// .mid / .midi files are sounds like any other: SoundDecoders hands their
// bytes here and gets the whole song back as 16-bit stereo PCM. Which synth
// plays them is a project setting (ProjectManager::GetMidiSettings):
// - OPL: an FM chip (ymfm's YMF262) driven like Doom's DMX driver, with a
//   GENMIDI instrument bank (default: Freedoom's).
// - SoundFont: TinySoundFont with an .sf2 / .sf3 (default: GeneralUser GS).
//   A song that would clip is turned down as a whole.
// The song ends at its last MIDI event (the end-of-track), so loops are
// seamless; notes still sounding then are cut.
namespace MidiSynth {
    // ".mid" or ".midi", any case.
    [[nodiscard]] bool IsMidiExtension(const std::string& extension);

    // Safe on any thread.
    bool Render(const std::vector<unsigned char>& midiBytes, SoundDecoders::PCM& out, std::string& error);

    // Length without rendering: frames at the rate Render would use.
    bool ReadInfo(const std::vector<unsigned char>& midiBytes, SoundDecoders::Info& out, std::string& error);

    // The song rendered a piece at a time as it plays (music streaming): the
    // same sound as Render, except that a SoundFont song too loud for 16 bits
    // is turned down from the moment it first gets too loud instead of as a
    // whole. Null with `error` set if it can't be read.
    std::unique_ptr<SoundDecoders::Stream> OpenStream(const std::vector<unsigned char>& midiBytes, std::string& error);

    // Frees the loaded instrument banks (a SoundFont is tens of MB). The
    // next Render loads them again. Called once a batch of loads is done.
    // A playing stream keeps its own.
    void ReleaseBanks();
}

// The OPL half, used by MidiSynth.
namespace OplMidi {
    // Output rate of the YMF262 at its 14.318 MHz clock.
    inline constexpr int SAMPLE_RATE = 49716;

    // A GENMIDI lump ("#OPL_II#" + 175 instruments). Null if it isn't one.
    struct Bank;
    std::shared_ptr<const Bank> LoadBank(const std::vector<unsigned char>& bytes, std::string& error);

    // Renders the parsed song (TinySoundFont's tml message list) to
    // interleaved stereo at SAMPLE_RATE, `lengthMs` long.
    void Render(const Bank& bank, const tml_message* firstMessage, unsigned lengthMs, std::vector<int16_t>& out);

    // The same chip, fed one message at a time (MidiSynth's stream).
    class Renderer {
    public:
        explicit Renderer(std::shared_ptr<const Bank> bank);
        ~Renderer();
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        void Event(const tml_message& message);
        // Interleaved stereo at SAMPLE_RATE.
        void Generate(int16_t* out, std::size_t frames);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}

#endif //TILKY_ENGINE_MIDISYNTH_HPP
