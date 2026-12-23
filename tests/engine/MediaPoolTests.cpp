// The media folder of a song: import, storing, moving, waveform overviews, and writing audio files.
#include "EngineRig.h"
#include "engine/MediaPool.h"

#include <catch_amalgamated.hpp>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

AudioData sine(double hz, double seconds, double rate = 48000.0, int channels = 2) {
    AudioData a = AudioData::silence(channels, static_cast<std::int64_t>(seconds * rate), rate);
    for (std::size_t c = 0; c < a.channels.size(); ++c)
        for (std::size_t i = 0; i < a.channels[c].size(); ++i) a.channels[c][i] = static_cast<float>((c == 0 ? 0.5 : -0.25) * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    return a;
}

double largestError(const AudioData& a, const AudioData& b) {
    double worst = 0.0;
    for (int c = 0; c < a.numChannels(); ++c)
        for (std::int64_t i = 0; i < std::min(a.frames(), b.frames()); ++i) worst = std::max(worst, std::abs(static_cast<double>(a.channel(c)[i]) - b.channel(c)[i]));
    return worst;
}

// For what writeAudioFile() does not offer.
void writeWith(juce::AudioFormat&& format, const AudioData& audio, const juce::File& file, const std::unordered_map<juce::String, juce::String>& metadata = {}) {
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(file);
    const auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(audio.sampleRate).withNumChannels(audio.numChannels()).withBitsPerSample(24).withMetadataValues(metadata));
    REQUIRE(writer != nullptr);
    std::vector<const float*> channels;
    for (const auto& c : audio.channels) channels.push_back(c.data());
    REQUIRE(writer->writeFromFloatArrays(channels.data(), audio.numChannels(), static_cast<int>(audio.frames())));
}

// There is no MP3 encoder here, but the format is simple enough to write a tone by hand: in every granule one
// line of the spectrum is not zero.
void writeMp3(const juce::File& file, int frameCount) {
    constexpr int kFrameBytes = 104;            // 32 kbps, 44.1 kHz, mono
    juce::MemoryOutputStream all;
    for (int f = 0; f < frameCount; ++f) {
        std::vector<int> bits;
        const auto put = [&](unsigned value, int count) {
            while (count-- > 0) bits.push_back(static_cast<int>((value >> count) & 1u));
        };
        put(0xfffb10c0u, 32);
        put(0, 9 + 5 + 4);                      // no bit reservoir, private bits, scale factors sent each time
        for (int granule = 0; granule < 2; ++granule) {
            put(13, 12);                        // length of the granule in bits
            put(11, 9);                         // pairs of lines
            put(204, 8);                        // gain
            put(0, 4 + 1);                      // no scale factors, long window
            put(1, 5), put(1, 5), put(1, 5);    // Huffman table 1
            put(0, 4 + 3 + 3);
        }
        for (int granule = 0; granule < 2; ++granule) {
            put(0x3ff, 10);                     // ten pairs of zeros, up to line 19
            put(1, 2), put(0, 1);               // line 20 is +1, 21 is 0
        }
        bits.resize(kFrameBytes * 8, 0);
        for (std::size_t i = 0; i < bits.size(); i += 8) {
            int byte = 0;
            for (std::size_t b = 0; b < 8; ++b) byte = byte * 2 + bits[i + b];
            all.writeByte(static_cast<char>(byte));
        }
    }
    REQUIRE(file.replaceWithData(all.getData(), all.getDataSize()));
}

int filesIn(const juce::File& folder) { return folder.getNumberOfChildFiles(juce::File::findFiles); }

}  // namespace

TEST_CASE("Audio files of all formats can be imported") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    const AudioData audio = sine(441.0, 1.5);
    struct Case { std::string format; juce::String name; double tolerance; };
    for (const auto& c : std::vector<Case>{{"wav16", "a.wav", 6.0e-5}, {"wav24", "b.WAV", 2.0e-7}, {"wav32", "c.wav", 0.0}, {"flac", "d.flac", 2.0e-7}, {"ogg", "e.ogg", 0.02}, {"aiff", "f.aif", 2.0e-7}}) {
        INFO(c.format);
        const auto source = folder / c.name;
        if (c.format == "aiff") writeWith(juce::AiffAudioFormat(), audio, source);
        else REQUIRE(writeAudioFile(audio, source, c.format));
        const auto media = pool.import(source);
        REQUIRE(media);
        CHECK(media->name == source.getFileNameWithoutExtension().toStdString());
        CHECK(media->sampleRate == 48000.0);
        CHECK(media->channels == 2);
        CHECK(media->frames == 72000);
        CHECK(media->bpm == 0.0);
        CHECK_FALSE(media->id);
        CHECK(pool.fileOf(*media).getParentDirectory() == folder / "Media");
        CHECK(pool.fileOf(*media).getFileName().startsWith(source.getFileNameWithoutExtension() + "-"));
        const auto loaded = pool.load(*media);
        REQUIRE(loaded);
        REQUIRE(loaded->frames() == 72000);
        CHECK(loaded->numChannels() == 2);
        CHECK(largestError(audio, *loaded) <= c.tolerance);
    }
    CHECK(filesIn(folder / "Media") == 6);

    writeMp3(folder / "tone.mp3", 80);
    const auto media = pool.import(folder / "tone.mp3");
    REQUIRE(media);
    CHECK(media->sampleRate == 44100.0);
    CHECK(media->channels == 1);
    CHECK_THAT(static_cast<double>(media->frames), WithinAbs(80.0 * 1152.0, 2400.0));
    const auto loaded = pool.load(*media);
    REQUIRE(loaded);
    double energy = 0.0;
    int crossings = 0;
    for (std::int64_t i = 20000; i < 60000; ++i) {
        energy += static_cast<double>(loaded->channel(0)[i]) * loaded->channel(0)[i];
        crossings += loaded->channel(0)[i - 1] < 0.0f && loaded->channel(0)[i] >= 0.0f;
    }
    CHECK(energy / 40000.0 > 1.0e-6);
    CHECK_THAT(crossings * 44100.0 / 40000.0, WithinAbs(20.5 * 44100.0 / 1152.0, 60.0));
}

TEST_CASE("The media folder keeps every recording once") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    REQUIRE((folder / "one").createDirectory());
    REQUIRE((folder / "two").createDirectory());
    REQUIRE(writeAudioFile(sine(300.0, 0.5), folder / "one/Kick.wav", "wav24"));
    REQUIRE(writeAudioFile(sine(400.0, 0.5), folder / "two/Kick.wav", "wav24"));
    const auto a = pool.import(folder / "one/Kick.wav"), again = pool.import(folder / "one/Kick.wav"), b = pool.import(folder / "two/Kick.wav");
    REQUIRE((a && again && b));
    CHECK(a->file == again->file);
    CHECK(a->file != b->file);
    CHECK(b->name == "Kick");
    CHECK(filesIn(folder / "Media") == 2);
    // Imported from the folder of another song: the name does not grow.
    MediaPool other;
    other.setFolder(folder / "Other", false);
    const auto c = other.import(pool.fileOf(*a));
    REQUIRE(c);
    CHECK(c->file == a->file);
    CHECK(c->name == "Kick");
}

TEST_CASE("Files that cannot be imported say why") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    REQUIRE((folder / "text.wav").replaceWithText("This is not a sound."));
    const auto text = pool.import(folder / "text.wav");
    REQUIRE_FALSE(text);
    CHECK(text.error().code == "unsupported_format");
    CHECK(text.error().message.find("text.wav") != std::string::npos);
    CHECK(text.error().hint.find(".flac") != std::string::npos);
    const auto missing = pool.import(folder / "missing.wav");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().code == "not_found");
    CHECK(filesIn(folder / "Media") == 0);
    // The folder cannot be created because there is a file in its place.
    REQUIRE((folder / "blocked").replaceWithText("x"));
    REQUIRE(writeAudioFile(sine(300.0, 0.1), folder / "ok.wav", "wav16"));
    pool.setFolder(folder / "blocked", false);
    const auto blocked = pool.import(folder / "ok.wav");
    REQUIRE_FALSE(blocked);
    CHECK(blocked.error().code == "write_failed");
    CHECK_FALSE(pool.store(sine(300.0, 0.1), "x"));
    CHECK(pool.load({MediaId(1), "gone", "gone.wav"}) == nullptr);
}

TEST_CASE("The tempo of loops is found out") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    const auto bpmOf = [&](const juce::String& name, double seconds) {
        REQUIRE(writeAudioFile(sine(200.0, seconds), folder / name, "wav16"));
        const auto media = pool.import(folder / name);
        REQUIRE(media);
        return media->bpm;
    };
    CHECK(bpmOf("Break 140bpm.wav", 4.0 * 60.0 / 140.0) == 140.0);
    CHECK(bpmOf("bpm 92,5 Rhodes.wav", 8.0 * 60.0 / 92.5) == 92.5);
    CHECK(bpmOf("LoopKit_174_Am.wav", 16.0 * 60.0 / 174.0) == 174.0);
    CHECK(bpmOf("Snare 174 bpm.wav", 0.3) == 0.0);          // a single hit
    CHECK(bpmOf("Room 101.wav", 3.3) == 0.0);               // 101 is not its tempo: it does not last a whole number of beats

    // From the data that loop libraries write into their files.
    using Wav = juce::WavAudioFormat;
    writeWith(Wav(), sine(200.0, 8.0 * 60.0 / 97.0), folder / "tagged.wav", {{Wav::acidOneShot, "0"}, {Wav::acidBeats, "8"}, {Wav::acidDenominator, "4"}, {Wav::acidNumerator, "4"}, {Wav::acidTempo, "96.5"}});
    writeWith(Wav(), sine(200.0, 2.0), folder / "hit.wav", {{Wav::acidOneShot, "1"}, {Wav::acidBeats, "4"}, {Wav::acidDenominator, "4"}, {Wav::acidNumerator, "4"}, {Wav::acidTempo, "120"}});
    const auto tagged = pool.import(folder / "tagged.wav"), hit = pool.import(folder / "hit.wav");
    REQUIRE((tagged && hit));
    CHECK_THAT(tagged->bpm, WithinAbs(97.0, 0.01));
    CHECK(hit->bpm == 0.0);

    // By listening: four bars of drums at 125 bpm.
    AudioData drums = AudioData::silence(1, static_cast<std::int64_t>(16.0 * 0.48 * 48000.0), 48000.0);
    std::uint32_t seed = 1;
    for (int eighth = 0; eighth < 32; ++eighth) {
        const auto from = static_cast<std::size_t>(eighth * 0.24 * 48000.0);
        const double level = eighth % 2 == 0 ? 0.8 : 0.3, decay = eighth % 2 == 0 ? 0.05 : 0.015;
        for (std::size_t i = 0; i < 9000 && from + i < drums.channels[0].size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            const double t = static_cast<double>(i) / 48000.0, hiss = static_cast<double>(seed) / 2147483648.0 - 1.0;
            const double body = eighth % 4 == 0 ? std::sin(2.0 * std::numbers::pi * 60.0 * t) : hiss;
            drums.channels[0][from + i] += static_cast<float>(level * body * std::exp(-t / decay));
        }
    }
    REQUIRE(writeAudioFile(drums, folder / "drums.wav", "wav16"));
    const auto heard = pool.import(folder / "drums.wav");
    REQUIRE(heard);
    CHECK_THAT(heard->bpm, WithinAbs(125.0, 0.05));
}

TEST_CASE("Audio made by the program is stored without loss") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    AudioData audio = sine(100.0, 0.25, 44100.0, 1);
    audio.channels[0][5] = 1.7f;                            // above full scale
    const auto media = pool.store(audio, "Bounce: \"a/b\" 鼓");
    REQUIRE(media);
    CHECK(media->name == "Bounce: \"a/b\" 鼓");
    CHECK(media->sampleRate == 44100.0);
    CHECK(media->channels == 1);
    CHECK(media->frames == 11025);
    CHECK(pool.fileOf(*media).existsAsFile());
    CHECK(juce::File::createLegalFileName(pool.fileOf(*media).getFileName()) == pool.fileOf(*media).getFileName());
    const auto loaded = pool.load(*media);
    REQUIRE(loaded);
    CHECK(loaded->channels == audio.channels);
    CHECK(pool.store(audio, "Bounce: \"a/b\" 鼓")->file == media->file);
    CHECK(pool.store({}, "nothing").error().code == "invalid_params");
}

TEST_CASE("Saving a song under a name brings its files along") {
    const TempFolder folder;
    MediaPool pool;
    pool.setUnsavedRoot(folder / "Unsaved");
    const auto media = pool.store(sine(100.0, 0.25), "take");
    REQUIRE(media);
    const auto unsaved = pool.folder();
    CHECK(unsaved.isAChildOf(folder / "Unsaved"));
    const auto audio = pool.load(*media);
    // From the temporary folder they move.
    pool.setFolder(folder / "Song/Media", true);
    CHECK(pool.folderError().empty());
    CHECK(pool.fileOf(*media) == (folder / "Song/Media").getChildFile(juce::String::fromUTF8(media->file.c_str())));
    CHECK(pool.fileOf(*media).existsAsFile());
    CHECK_FALSE(unsaved.exists());
    CHECK(pool.load(*media) == audio);                      // still decoded

    // From a saved song only what is needed is copied, and the old song keeps its files.
    const auto second = pool.store(sine(200.0, 0.25), "unused");
    REQUIRE(second);
    pool.filesInUse = [&] { return std::vector<std::string>{media->file}; };
    pool.setFolder(folder / "Copy/Media", true);
    CHECK(filesIn(folder / "Copy/Media") == 1);
    CHECK(filesIn(folder / "Song/Media") == 2);
    CHECK(pool.load(*media) == audio);

    // Another song: nothing moves.
    pool.setFolder(folder / "Third/Media", false);
    CHECK_FALSE((folder / "Third").exists());
    CHECK(pool.load(*media) == nullptr);
    CHECK(filesIn(folder / "Copy/Media") == 1);
}

TEST_CASE("Files that could not be moved are still found") {
    const TempFolder folder;
    MediaPool pool;
    pool.setUnsavedRoot(folder / "Unsaved");
    const auto media = pool.store(sine(100.0, 0.25), "take");
    REQUIRE(media);
    REQUIRE((folder / "Media").replaceWithText("not a folder"));
    pool.setFolder(folder / "Media", true);
    CHECK_FALSE(pool.folderError().empty());
    CHECK(pool.fileOf(*media).existsAsFile());
    CHECK(pool.load(*media) != nullptr);
    // The next attempt works.
    REQUIRE((folder / "Media").deleteFile());
    pool.setFolder(folder / "Better", true);
    CHECK(pool.folderError().empty());
    CHECK(pool.fileOf(*media).getParentDirectory() == folder / "Better");
    CHECK(pool.fileOf(*media).existsAsFile());
}

TEST_CASE("A new song forgets the temporary folder of the one before") {
    const TempFolder folder;
    juce::File last;
    {
        MediaPool pool;
        pool.setUnsavedRoot(folder / "Unsaved");
        REQUIRE(pool.store(sine(100.0, 0.25), "take"));
        const auto first = pool.folder();
        CHECK(first.isDirectory());
        pool.setFolder({}, false);
        CHECK_FALSE(first.exists());
        CHECK(pool.folder() != first);
        REQUIRE(pool.store(sine(100.0, 0.25), "take"));
        last = pool.folder();
        CHECK(last.isDirectory());
    }
    CHECK_FALSE(last.exists());                             // the program has ended without saving
}

TEST_CASE("Waveform overviews arrive in the background") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    AudioData audio = AudioData::silence(2, 100000, 48000.0);
    for (std::size_t i = 0; i < 100000; ++i) {
        audio.channels[0][i] = i < 50000 ? 0.5f : -0.25f;
        audio.channels[1][i] = i == 70001 ? 1.5f : 0.0f;
    }
    const auto media = pool.store(audio, "steps");
    REQUIRE(media);
    int ready = 0;
    const auto connection = pool.peaksReady.connect([&] { ++ready; });
    CHECK(pool.peaks(*media) == nullptr);
    REQUIRE(waitFor([&] { return ready > 0; }));
    const auto peaks = pool.peaks(*media);
    REQUIRE(peaks);
    CHECK(peaks->channels == 2);
    CHECK(peaks->frames == 100000);
    CHECK(peaks->levels.size() > 8);
    const auto left = peaks->read(0, 0.0, 100000.0);
    CHECK(static_cast<int>(left.high) == 64);
    CHECK(static_cast<int>(left.low) == -32);
    CHECK(static_cast<int>(peaks->read(0, 1000.0, 1100.0).low) == 64);
    CHECK(static_cast<int>(peaks->read(1, 69000.0, 71000.0).high) == 127);
    CHECK(static_cast<int>(peaks->read(1, 0.0, 65000.0).high) == 0);
    CHECK(static_cast<int>(peaks->read(1, 72000.0, 90000.0).high) == 0);
    CHECK(static_cast<int>(peaks->read(0, 200000.0, 300000.0).high) == 0);
    CHECK(static_cast<int>(peaks->read(0, 99999.0, 1.0e9).low) == -32);
    CHECK(pool.peaksForFile(pool.fileOf(*media)) == peaks);
    CHECK(pool.peaksForFile(folder / "missing.wav") == nullptr);

    AudioDataPtr loaded;
    pool.loadAsync(*media, [&](AudioDataPtr a) { loaded = std::move(a); });
    REQUIRE(waitFor([&] { return loaded != nullptr; }));
    CHECK(loaded->channels == audio.channels);
}

TEST_CASE("A file that is written over some time") {
    const TempFolder folder;
    MediaPool pool;
    pool.setUnsavedRoot(folder / "Unsaved");
    const auto file = pool.beginFile("Vocals: take/1");
    CHECK(file.existsAsFile());
    CHECK(pool.beginFile("Vocals: take/1") != file);
    // The song is saved while the recording runs: the file follows when it is complete.
    pool.setFolder(folder / "Song", true);
    CHECK(file.existsAsFile());
    REQUIRE(writeAudioFile(sine(100.0, 1.0), file, "wav32"));
    const auto media = pool.endFile(file, nullptr);
    REQUIRE(media);
    CHECK(media->frames == 48000);
    CHECK(media->name == "Vocals take1");
    CHECK(pool.fileOf(*media).getParentDirectory() == folder / "Song");
    CHECK(pool.fileOf(*media).existsAsFile());
    // Nothing was written.
    const auto empty = pool.beginFile("Empty");
    CHECK_FALSE(pool.endFile(empty, nullptr));
    CHECK_FALSE(empty.exists());
}

TEST_CASE("Many threads can ask for the same file") {
    const TempFolder folder;
    MediaPool pool;
    pool.setFolder(folder / "Media", false);
    const auto media = pool.store(sine(100.0, 3.0), "shared");
    REQUIRE(media);
    std::vector<AudioDataPtr> results(8);
    std::vector<std::thread> threads;
    for (auto& result : results) threads.emplace_back([&] { result = pool.load(*media); });
    for (auto& t : threads) t.join();
    REQUIRE(results[0]);
    for (const auto& r : results) CHECK(r == results[0]);
}

TEST_CASE("Audio files are written as asked for") {
    const TempFolder folder;
    MediaPool pool;
    AudioData audio = sine(1000.0, 0.5, 48000.0, 1);
    audio.channels[0][10] = 3.0f;
    audio.channels[0][11] = -3.0f;
    audio.channels[0][12] = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(writeAudioFile(audio, folder / "new/loud.wav", "wav24"));
    const auto loud = pool.loadFile(folder / "new/loud.wav");
    REQUIRE(loud);
    CHECK_THAT(loud->channel(0)[10], WithinAbs(1.0, 1.0e-6));
    CHECK(loud->channel(0)[11] == -1.0f);
    CHECK(loud->channel(0)[12] == 0.0f);

    // 16 bits: silence stays silent, and a tone below the last bit is still there thanks to the dither.
    AudioData quiet = AudioData::silence(1, 96000, 48000.0);
    for (std::size_t i = 48000; i < 96000; ++i) quiet.channels[0][i] = static_cast<float>(0.4 / 32768.0 * std::sin(2.0 * std::numbers::pi * 100.0 * static_cast<double>(i) / 48000.0));
    REQUIRE(writeAudioFile(quiet, folder / "quiet.wav", "wav16"));
    const auto read = pool.loadFile(folder / "quiet.wav");
    REQUIRE(read);
    CHECK(std::all_of(read->channel(0), read->channel(0) + 48000, [](float x) { return x == 0.0f; }));
    double product = 0.0, power = 0.0;
    for (std::size_t i = 48000; i < 96000; ++i) {
        product += static_cast<double>(read->channel(0)[i]) * quiet.channels[0][i];
        power += static_cast<double>(quiet.channels[0][i]) * quiet.channels[0][i];
    }
    CHECK_THAT(product / power, WithinAbs(1.0, 0.05));

    CHECK(writeAudioFile(audio, folder / "x.mp3", "mp3").error().code == "invalid_params");
    CHECK(writeAudioFile({}, folder / "x.wav", "wav16").error().code == "invalid_params");
    AudioData odd = sine(100.0, 0.1, 12345.0, 1);
    CHECK(writeAudioFile(odd, folder / "x.ogg", "ogg").error().code == "invalid_params");
    CHECK(writeAudioFile(odd, folder / "x.wav", "wav16"));
    REQUIRE((folder / "blocked").replaceWithText("x"));
    CHECK(writeAudioFile(audio, folder / "blocked/x.wav", "wav16").error().code == "write_failed");
    CHECK(filesIn(folder.file()) == 3);                     // no temporary files are left
}
