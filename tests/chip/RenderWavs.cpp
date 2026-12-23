// Hidden tool: test_chip "[.wav]" writes every preset as a WAV file for listening and analysis, to the
// folder in the environment variable BITLODY_WAV_DIR or else to <temp>/bitlody-chip.
//
// Synths: C3 (0-1 s), C4 (1.5-2.5 s), C5 (3-4 s), the chord C4 E4 G4 C5 (4.5-6 s), the tail until 8 s;
// basses play an octave or two lower. Drums: two bars of a groove (0-4 s), then every pad on its own,
// half a second apart (4.5-12.5 s).
#include "chip/Support.h"
#include "devices/chip/ChipInstruments.h"

#include <catch_amalgamated.hpp>
#include <juce_core/juce_core.h>

#include <cstddef>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

void writeWav(const juce::File& file, const Stereo& audio) {
    file.deleteFile();                          // or the stream would append to it
    juce::FileOutputStream out(file);
    REQUIRE(out.openedOk());
    const int size = static_cast<int>(audio.size() * 8), rate = static_cast<int>(kRate);
    out.write("RIFF", 4); out.writeInt(36 + size); out.write("WAVEfmt ", 8); out.writeInt(16);
    out.writeShort(3); out.writeShort(2);       // 32-bit float, stereo
    out.writeInt(rate); out.writeInt(rate * 8); out.writeShort(8); out.writeShort(32);
    out.write("data", 4); out.writeInt(size);
    for (std::size_t i = 0; i < audio.size(); ++i) {
        out.writeFloat(audio.left[i]);
        out.writeFloat(audio.right[i]);
    }
}

double playSynth(Player& p, bool bass) {
    const int c = bass ? 36 : 60;
    p.note(c - 12, 0.0, 1.0);
    p.note(c, 1.5, 1.0);
    p.note(c + 12, 3.0, 1.0);
    p.chord({c, c + 4, c + 7, c + 12}, 4.5, 1.5);
    return 8.0;
}

double playDrums(Player& p) {
    for (int step = 0; step < 32; ++step) {
        const double at = step * 0.125;
        const int beat = step % 16;
        if (beat == 0 || beat == 6 || beat == 8 || beat == 14) p.note(36, at, 0.1);
        if (beat == 4 || beat == 12) p.note(38, at, 0.1);
        if (step % 2 == 0) p.note(beat == 14 ? 46 : 42, at, 0.1, step % 4 == 0 ? 100 : 75);
        if (step >= 16) p.note(70, at, 0.1, 70);
        if (step > 28) p.note(step == 29 ? 48 : step == 30 ? 45 : 41, at, 0.1);
    }
    double at = 4.5;
    for (const auto& pad : drumPads()) { p.note(pad.note, at, 0.1); at += 0.5; }
    return at + 1.0;
}

}  // namespace

TEST_CASE("write presets as WAV", "[.wav]") {
    const auto wanted = juce::SystemStats::getEnvironmentVariable("BITLODY_WAV_DIR", {});
    const auto folder = wanted.isNotEmpty() ? juce::File::getCurrentWorkingDirectory().getChildFile(wanted) : juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-chip");
    REQUIRE(folder.createDirectory());
    for (const auto& spec : {chipSynthSpec(), fmSynthSpec(), drumMachineSpec()}) {
        int number = 0;
        for (const auto& preset : spec.presets) {
            Player p(spec, &preset);
            const double seconds = spec.type == "drums" ? playDrums(p) : playSynth(p, preset.category == "Bass");
            const auto name = juce::String(spec.type) + "-" + juce::String(++number).paddedLeft('0', 2) + "-" + juce::String(preset.name);
            writeWav(folder.getChildFile(juce::File::createLegalFileName(name).replace(" ", "_") + ".wav"), p.run(seconds));
        }
    }
}
