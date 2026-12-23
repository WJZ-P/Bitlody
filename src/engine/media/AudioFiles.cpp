#include "engine/media/AudioFiles.h"

#include "dsp/Analysis.h"
#include "engine/MediaPool.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <new>
#include <optional>
#include <regex>
#include <string>
#include <vector>

namespace bitlody::engine {

namespace {

constexpr int kPiece = 65536;       // frames

// How many beats a file lasts at a tempo, if that is a number a loop would have.
std::optional<double> loopBeats(double seconds, double bpm, double tolerance) {
    const double beats = seconds * bpm / 60.0;
    for (const double n : {2.0, 3.0, 4.0, 6.0, 8.0, 12.0, 16.0, 24.0, 32.0, 48.0, 64.0, 96.0, 128.0})
        if (std::abs(beats - n) < tolerance * n) return n;
    return std::nullopt;
}

double fromMetadata(const juce::AudioFormatReader& reader, double seconds) {
    const auto number = [&](const char* key) { return reader.metadataValues.getValue(key, {}).getDoubleValue(); };
    using Wav = juce::WavAudioFormat;
    using Aiff = juce::AiffAudioFormat;
    if (number(Wav::acidOneShot) != 0.0 || number(Aiff::appleOneShot) != 0.0) return 0.0;
    // The number of beats is exact, the tempo next to it is often rounded.
    for (const auto* key : {Wav::acidBeats, Aiff::appleBeats}) {
        const double bpm = number(key) > 0.0 ? number(key) * 60.0 / seconds : 0.0;
        if (bpm >= 30.0 && bpm <= 400.0) return bpm;
    }
    const double bpm = number(Wav::acidTempo);
    return bpm >= 30.0 && bpm <= 400.0 ? bpm : 0.0;
}

double fromName(const std::string& name, double seconds) {
    static const std::regex labelled(R"((?:^|[^0-9.,])(\d{2,3}(?:[.,]\d{1,2})?)[ _-]?bpm)", std::regex::icase);
    static const std::regex labelledBefore(R"(bpm[ _-]?(\d{2,3}(?:[.,]\d{1,2})?)(?![0-9]))", std::regex::icase);
    static const std::regex plain(R"((?:^|[ _.()\[\]-])(\d{2,3})(?=$|[ _.()\[\]-]))");
    const auto valueOf = [](const std::smatch& m) { return juce::String(m[1].str()).replaceCharacter(',', '.').getDoubleValue(); };
    std::smatch m;
    if (std::regex_search(name, m, labelled) || std::regex_search(name, m, labelledBefore)) {
        const double bpm = valueOf(m);
        // Single hits carry the tempo of their sample pack as well.
        return bpm >= 30.0 && seconds * bpm / 60.0 > 1.9 ? bpm : 0.0;
    }
    for (auto i = std::sregex_iterator(name.begin(), name.end(), plain); i != std::sregex_iterator(); ++i)
        if (const double bpm = valueOf(*i); bpm >= 60.0 && bpm <= 200.0 && loopBeats(seconds, bpm, 0.004)) return bpm;
    return 0.0;
}

double fromSound(const AudioData& audio) {
    if (audio.seconds() < 1.5 || audio.seconds() > 60.0) return 0.0;
    dsp::AnalysisOptions options;
    options.loudnessInterval = 0.0;
    options.harmony = false;
    const auto report = dsp::analyse(audio, options);
    if (report.bpm <= 0.0 || report.bpmConfidence < 0.5) return 0.0;
    const auto beats = loopBeats(audio.seconds(), report.bpm, 0.02);
    return beats ? *beats * 60.0 / audio.seconds() : 0.0;
}

}  // namespace

std::unique_ptr<juce::AudioFormatReader> openAudioFile(const juce::File& file) {
    if (!file.existsAsFile()) return nullptr;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader) reader.reset(formats.createReaderFor(file.createInputStream()));
    if (!reader || reader->numChannels == 0 || reader->lengthInSamples <= 0 || !(reader->sampleRate > 0.0)) return nullptr;
    return reader;
}

void readAudio(juce::AudioFormatReader& reader, const AudioSink& fn) {
    const int channels = reader.numChannels > 1 ? 2 : 1;
    juce::AudioBuffer<float> buffer(channels, kPiece);
    for (std::int64_t at = 0; at < reader.lengthInSamples; at += kPiece) {
        const int n = static_cast<int>(std::min<std::int64_t>(kPiece, reader.lengthInSamples - at));
        if (!reader.read(buffer.getArrayOfWritePointers(), channels, at, n)) buffer.clear();       // a damaged part stays silent
        if (!fn(buffer.getReadPointer(0), buffer.getReadPointer(channels - 1), n)) return;
    }
}

std::shared_ptr<AudioData> decodeAudio(juce::AudioFormatReader& reader) {
    if (samplesIn(reader) > kMostSamples) return nullptr;
    try {
        auto audio = std::make_shared<AudioData>();
        audio->sampleRate = reader.sampleRate;
        audio->channels.resize(reader.numChannels > 1 ? 2 : 1);
        for (auto& c : audio->channels) c.reserve(static_cast<std::size_t>(reader.lengthInSamples));
        readAudio(reader, [&](const float* l, const float* r, int frames) {
            audio->channels.front().insert(audio->channels.front().end(), l, l + frames);
            if (audio->channels.size() > 1) audio->channels.back().insert(audio->channels.back().end(), r, r + frames);
            return true;
        });
        return audio;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

double loopTempo(juce::AudioFormatReader& reader, const juce::String& name, const AudioData* measured) {
    const double seconds = static_cast<double>(reader.lengthInSamples) / reader.sampleRate;
    double bpm = fromMetadata(reader, seconds);
    if (bpm <= 0.0) bpm = fromName(name.toStdString(), seconds);
    if (bpm <= 0.0 && measured != nullptr) bpm = fromSound(*measured);
    return bpm > 0.0 ? std::round(bpm * 1000.0) / 1000.0 : 0.0;
}

}  // namespace bitlody::engine

// ----------------------------------------------------------------------------------------- writing
namespace bitlody {

namespace {

struct FileFormat {
    const char* id;
    enum class Codec { wav, flac, ogg } codec;
    int bits;
};
constexpr std::array<FileFormat, 5> kFormats = {{
    {"wav16", FileFormat::Codec::wav, 16},
    {"wav24", FileFormat::Codec::wav, 24},
    {"wav32", FileFormat::Codec::wav, 32},
    {"flac", FileFormat::Codec::flac, 24},
    {"ogg", FileFormat::Codec::ogg, 32},
}};
constexpr int kOggQuality = 7;      // 224 kbps, see juce::OggVorbisAudioFormat::getQualityOptions()

// Rounds to a fixed number of bits, for JUCE's writers left-aligned in 32. 16 bits get triangular dither: the
// rounding error of quiet passages then sounds like faint noise instead of distortion.
class Quantiser {
public:
    explicit Quantiser(int bits) : top_(std::ldexp(1.0, bits - 1)), shift_(32 - bits), dither_(bits <= 16) {}
    int next(float sample) noexcept {
        double x = std::isfinite(sample) ? static_cast<double>(sample) * top_ : 0.0;
        if (dither_ && x != 0.0) x += random() - random();      // digital silence stays silent
        const auto value = static_cast<std::int64_t>(std::llround(std::clamp(x, -top_, top_ - 1.0)));
        return static_cast<int>(value * (std::int64_t{1} << shift_));
    }

private:
    double random() noexcept {      // 0..1, always the same sequence, so that the same audio gives the same file
        state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state_ >> 32) * (1.0 / 4294967296.0);
    }
    double top_;
    int shift_;
    bool dither_;
    std::uint64_t state_ = 0x853c49e6748fea9bull;
};

bool writeSamples(juce::AudioFormatWriter& writer, const AudioData& audio, int bits) {
    constexpr int kPiece = 16384;
    const auto channels = static_cast<std::size_t>(audio.numChannels());
    std::vector<std::vector<int>> pieces(channels, std::vector<int>(kPiece));
    std::vector<const int*> pointers(channels + 1, nullptr);
    std::vector<Quantiser> quantisers(channels, Quantiser(bits));
    for (std::size_t c = 0; c < channels; ++c) pointers[c] = pieces[c].data();
    for (std::int64_t at = 0; at < audio.frames(); at += kPiece) {
        const auto n = static_cast<std::size_t>(std::min<std::int64_t>(kPiece, audio.frames() - at));
        for (std::size_t c = 0; c < channels; ++c) {
            const float* from = audio.channels[c].data() + at;
            if (writer.isFloatingPoint()) std::memcpy(pieces[c].data(), from, n * sizeof(float));       // JUCE passes the bits of floats as ints
            else for (std::size_t i = 0; i < n; ++i) pieces[c][i] = quantisers[c].next(from[i]);
        }
        if (!writer.write(pointers.data(), static_cast<int>(n))) return false;
    }
    return true;
}

// A file that remembers whether everything has reached the disk, also what was written while closing it.
class CheckedFile final : public juce::OutputStream {
public:
    CheckedFile(const juce::File& file, bool& ok) : file_(file), ok_(ok) { ok_ = file_.openedOk(); }
    ~CheckedFile() override { flush(); }
    void flush() override {
        file_.flush();
        ok_ = ok_ && file_.getStatus().wasOk();
    }
    bool setPosition(juce::int64 position) override { return file_.setPosition(position); }
    juce::int64 getPosition() override { return file_.getPosition(); }
    bool write(const void* data, size_t bytes) override {
        const bool written = file_.write(data, bytes);
        ok_ = ok_ && written;
        return written;
    }

private:
    juce::FileOutputStream file_;
    bool& ok_;
};

}  // namespace

Result<void> writeAudioFile(const AudioData& audio, const juce::File& file, const std::string& format) {
    const auto wanted = std::find_if(kFormats.begin(), kFormats.end(), [&](const FileFormat& f) { return format == f.id; });
    if (wanted == kFormats.end()) return makeError("invalid_params", "\"" + format + "\" is not an audio format Bitlody can write.", "Use one of wav16, wav24, wav32, flac, ogg.");
    if (audio.numChannels() == 0) return makeError("invalid_params", "There is no audio to write.");
    const auto path = file.getFullPathName().toStdString();
    const auto failed = [&](const std::string& why) { return makeError("write_failed", "Could not write " + path + ": " + why, "Check that the folder is writable and that there is space on the disk."); };

    std::unique_ptr<juce::AudioFormat> codec;
    switch (wanted->codec) {
        case FileFormat::Codec::wav: codec = std::make_unique<juce::WavAudioFormat>(); break;
        case FileFormat::Codec::flac: codec = std::make_unique<juce::FlacAudioFormat>(); break;
        case FileFormat::Codec::ogg: codec = std::make_unique<juce::OggVorbisAudioFormat>(); break;
    }
    if (wanted->codec != FileFormat::Codec::wav && !codec->getPossibleSampleRates().contains(juce::roundToInt(audio.sampleRate)))
        return makeError("invalid_params", format + " files cannot have a sample rate of " + std::to_string(juce::roundToInt(audio.sampleRate)) + " Hz.", "Use 44100 or 48000 Hz, or write a wav file.");

    if (!file.getParentDirectory().createDirectory()) return failed("the folder cannot be created.");
    const juce::TemporaryFile temporary(file);          // an existing file survives when something goes wrong
    bool ok = false;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<CheckedFile>(temporary.getFile(), ok);
    if (!ok) return failed("the file cannot be created.");
    const int quality = wanted->codec == FileFormat::Codec::ogg ? kOggQuality : wanted->codec == FileFormat::Codec::flac ? 5 : 0;
    auto writer = codec->createWriterFor(stream, juce::AudioFormatWriterOptions{}
                                                     .withSampleRate(audio.sampleRate)
                                                     .withNumChannels(audio.numChannels())
                                                     .withBitsPerSample(wanted->bits)
                                                     .withQualityOptionIndex(quality));
    if (!writer) return failed("the encoder does not accept this audio.");
    const bool written = writeSamples(*writer, audio, wanted->bits);
    writer.reset();                                     // completes the header and closes the file
    if (!written || !ok) return failed("the disk may be full.");
    if (!temporary.overwriteTargetFileWithTemporary()) return failed("the file is in use by another program.");
    return {};
}

}  // namespace bitlody
