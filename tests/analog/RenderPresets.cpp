// Renders every factory preset to a WAV file and prints its level, for tuning sounds by ear and by eye:
//
//     BITLODY_RENDER_DIR=/tmp/sounds test_analog "[render]"
//
// Not part of a normal test run. BITLODY_RENDER_ONLY limits it to devices or presets with this text in their name.
#include "Measure.h"
#include "Rig.h"
#include "SoundFontFile.h"

#include <catch_amalgamated.hpp>
#include <juce_core/juce_core.h>

#include <cstdio>
#include <cstring>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// What a musician would try first with such a sound; the last seconds are for the release.
double play(Rig& rig, const std::string& category) {
    if (category == "Bass") {
        double at = 0.0;
        for (const int p : {36, 36, 43, 34, 39, 31}) { rig.note(at, 0.42, p, 100); at += 0.5; }
        return at + 1.0;
    }
    if (category == "Pad" || category == "Strings" || category == "Choir") {
        rig.chord(0.0, 2.9, {48, 55, 60, 64, 67}, 90);
        rig.chord(3.0, 2.9, {45, 52, 57, 60, 64}, 90);
        return 8.0;
    }
    if (category == "FX") {
        rig.note(0.0, 3.5, 48, 100);
        return 6.0;
    }
    if (category == "Lead" || category == "Brass") {
        double at = 0.0;
        for (const int p : {60, 62, 64, 67, 72, 71, 67}) { rig.note(at, 0.26, p, 95); at += 0.25; }
        rig.note(at, 1.2, 69, 110);
        rig.control(at + 0.4, 1, 0.6);
        return at + 2.5;
    }
    double at = 0.0;
    for (const int p : {48, 55, 60, 64, 67, 72, 76, 79}) { rig.note(at, 0.3, p, 70 + static_cast<int>(at * 20)); at += 0.2; }
    rig.chord(at, 1.2, {48, 60, 64, 67}, 100);
    return at + 3.5;
}

void writeWav(const juce::File& file, const Audio& audio) {
    std::vector<float> frames(audio.left.size() * 2);
    for (std::size_t i = 0; i < audio.left.size(); ++i) {
        frames[2 * i] = audio.left[i];
        frames[2 * i + 1] = audio.right[i];
    }
    const auto bytes = static_cast<int>(frames.size() * sizeof(float)), rate = static_cast<int>(audio.sampleRate);
    juce::MemoryOutputStream out;
    out << "RIFF";
    out.writeInt(36 + bytes);
    out << "WAVEfmt ";
    out.writeInt(16);
    out.writeShort(3);                  // 32-bit float
    out.writeShort(2);
    out.writeInt(rate);
    out.writeInt(rate * 8);
    out.writeShort(8);
    out.writeShort(32);
    out << "data";
    out.writeInt(bytes);
    out.write(frames.data(), static_cast<std::size_t>(bytes));
    file.replaceWithData(out.getData(), out.getDataSize());
}

}  // namespace

TEST_CASE("render the factory presets", "[.][render]") {
    const juce::File folder(juce::SystemStats::getEnvironmentVariable("BITLODY_RENDER_DIR", juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-analog").getFullPathName()));
    const auto only = juce::SystemStats::getEnvironmentVariable("BITLODY_RENDER_ONLY", {});
    REQUIRE(folder.createDirectory().wasOk());
    std::printf("%-10s %-22s %-8s  chord: peak  rms   end | phrase: peak   rms  brightness Hz\n", "device", "preset", "category");
    for (const DeviceSpec& spec : analogDevices())
        for (const DevicePreset& preset : spec.presets) {
            const juce::String name = juce::String(spec.type) + " " + juce::String(preset.name);
            if (only.isNotEmpty() && !name.containsIgnoreCase(only)) continue;
            const juce::File font = folder.getChildFile("test.sf2");
            const auto prepare = [&](Rig& rig) {
                if (spec.type != "soundfont") return;
                const std::string bytes = FontWriter::write({fontTone(200, 60, 57, 60, true, 0.3f)}, {{"Saw", 0, 0, {{0}}}});
                font.replaceWithData(bytes.data(), bytes.size());
                rig.state({{"file", font.getFullPathName().toStdString()}});
            };
            Rig chord(spec.type, &preset);
            prepare(chord);
            chord.chord(0.0, 2.0, {48, 60, 64, 67}, 100);
            const Audio a = chord.render(6.0);
            Rig phrase(spec.type, &preset);
            prepare(phrase);
            const Audio b = phrase.render(play(phrase, preset.category));
            writeWav(folder.getChildFile(juce::File::createLegalFileName(name) + ".wav"), b);
            std::printf("%-10s %-22s %-8s        %6.1f %6.1f %6.1f        %6.1f %6.1f  %6.0f\n", spec.type.c_str(), preset.name.c_str(), preset.category.c_str(),
                        toDb(a.peak()), toDb(a.rms(0.0, 2.0)), toDb(a.peak(5.9, 6.0)), toDb(b.peak()), toDb(b.rms()), centroid(b.mono(), 48000, 0.3));
        }
}
