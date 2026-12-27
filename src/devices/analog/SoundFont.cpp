// "soundfont": plays .sf2 files. TinySoundFont reads the file, chooses the samples of a note and runs their
// envelopes and LFOs. The voices are rendered here instead of by tsf_render_float(), because that function
// interpolates linearly and changes levels in steps of 64 frames.
//
// Files are shared: ten tracks with the same SoundFont hold it in memory once.
#include "devices/analog/SoundFont.h"

#include "devices/analog/Common.h"
#include "devices/analog/Instruments.h"
#include "devices/analog/SampleData.h"
#include "devices/analog/VoiceFilter.h"
#include "dsp/Voices.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

// tsf takes its memory from operator new, so that the tests see it if it ever allocates on the audio thread.
// The size of a block is written in front of it, because realloc has to know it.
constexpr std::size_t kBlockHeader = alignof(std::max_align_t);

void* fontAllocate(std::size_t size) noexcept {
    auto* block = static_cast<unsigned char*>(::operator new(size + kBlockHeader, std::nothrow));
    if (!block) return nullptr;
    std::memcpy(block, &size, sizeof size);
    return block + kBlockHeader;
}
void fontFree(void* memory) noexcept {
    if (memory) ::operator delete(static_cast<unsigned char*>(memory) - kBlockHeader);
}
void* fontReallocate(void* memory, std::size_t size) noexcept {
    void* moved = fontAllocate(size);
    if (!moved || !memory) return moved;
    std::size_t old = 0;
    std::memcpy(&old, static_cast<unsigned char*>(memory) - kBlockHeader, sizeof old);
    std::memcpy(moved, memory, std::min(old, size));
    fontFree(memory);
    return moved;
}

}  // namespace

#define TSF_MALLOC fontAllocate
#define TSF_REALLOC fontReallocate
#define TSF_FREE fontFree
#define TSF_NO_STDIO
#define TSF_IMPLEMENTATION
#include <tsf.h>

namespace bitlody {

namespace {

// --------------------------------------------------------------------------------------- reading files
// A SoundFont is a RIFF file: a table of contents (the chunks below) and one long block of samples. Broken
// files are common, and TinySoundFont trusts every index it finds, so everything is checked beforehand.
struct Chunk {
    juce::int64 start = 0;
    std::uint32_t size = 0;
    int records(int recordSize) const noexcept { return static_cast<int>(size) / recordSize; }
};
constexpr int kPhdr = 38, kPbag = 4, kPmod = 10, kPgen = 4, kInst = 22, kIbag = 4, kImod = 10, kIgen = 4, kShdr = 46;    // bytes per record

Error invalid(const juce::File& file, const std::string& why) {
    return makeError("invalid_file", "\"" + file.getFileName().toStdString() + "\" is not a SoundFont that can be played: " + why, "Use a SoundFont 2 file (.sf2).");
}

Result<std::map<std::string, Chunk>> findChunks(const juce::File& file, juce::FileInputStream& in) {
    const auto name = [&] {
        char id[5] = {};
        in.read(id, 4);
        return std::string(id);
    };
    const juce::int64 length = in.getTotalLength();
    in.setPosition(0);
    if (length < 12 || name() != "RIFF") return invalid(file, "it has no RIFF header.");
    in.readInt();
    if (name() != "sfbk") return invalid(file, "it is a RIFF file of another kind.");
    std::map<std::string, Chunk> chunks;
    for (juce::int64 at = 12; at + 8 <= length;) {
        in.setPosition(at);
        const std::string id = name();
        const auto size = static_cast<std::uint32_t>(in.readInt());
        const juce::int64 end = at + 8 + size;
        if (end > length) return invalid(file, "it ends too early, the download may be incomplete.");
        const std::string list = id == "LIST" && size >= 4 ? name() : std::string();
        if (list == "sdta" || list == "pdta")
            for (juce::int64 inner = at + 12; inner + 8 <= end;) {
                in.setPosition(inner);
                const std::string innerId = name();
                const auto innerSize = static_cast<std::uint32_t>(in.readInt());
                if (inner + 8 + innerSize > end) return invalid(file, "the table \"" + innerId + "\" is too long.");
                if (!chunks.emplace(innerId, Chunk{inner + 8, innerSize}).second) return invalid(file, "it has the table \"" + innerId + "\" twice.");
                inner += 8 + innerSize + (innerSize & 1u);
            }
        at = end + (size & 1u);
    }
    return chunks;
}

std::vector<std::uint8_t> readChunk(juce::FileInputStream& in, const Chunk& c) {
    std::vector<std::uint8_t> bytes(c.size);
    in.setPosition(c.start);
    in.read(bytes.data(), static_cast<int>(c.size));
    return bytes;
}
int word(const std::vector<std::uint8_t>& b, std::size_t at) noexcept { return b[at] | b[at + 1] << 8; }

// Empty when TinySoundFont can load the file safely, otherwise what is wrong with it.
std::string findDefect(juce::FileInputStream& in, const std::map<std::string, Chunk>& chunks) {
    struct Table { const char* id; int recordSize, minimum; };
    for (const Table& t : {Table{"phdr", kPhdr, 2}, {"pbag", kPbag, 1}, {"pmod", kPmod, 1}, {"pgen", kPgen, 1}, {"inst", kInst, 2}, {"ibag", kIbag, 1}, {"imod", kImod, 1}, {"igen", kIgen, 1}, {"shdr", kShdr, 1}}) {
        const auto it = chunks.find(t.id);
        if (it == chunks.end() || it->second.records(t.recordSize) < t.minimum) return std::string("the table \"") + t.id + "\" is missing.";
        if (it->second.size % static_cast<std::uint32_t>(t.recordSize) != 0) return std::string("the table \"") + t.id + "\" is damaged.";
    }
    const auto samples = chunks.find("smpl");
    if (samples == chunks.end() || samples->second.size < 2) return "it contains no samples.";

    // Every record points to the first of its records in the next table; the last one is only an end mark.
    const auto ordered = [&](const char* table, int recordSize, int offset, int limit) {
        const auto bytes = readChunk(in, chunks.at(table));
        int last = 0;
        for (int i = 0; i < chunks.at(table).records(recordSize); ++i) {
            const int index = word(bytes, static_cast<std::size_t>(i * recordSize + offset));
            if (index < last || index > limit) return false;
            last = index;
        }
        return true;
    };
    if (!ordered("phdr", kPhdr, 24, chunks.at("pbag").records(kPbag) - 1) || !ordered("pbag", kPbag, 0, chunks.at("pgen").records(kPgen))
        || !ordered("inst", kInst, 20, chunks.at("ibag").records(kIbag) - 1) || !ordered("ibag", kIbag, 0, chunks.at("igen").records(kIgen)))
        return "its presets are damaged.";
    // The generators that choose an instrument (41) or a sample (53) contain its number.
    const auto refersTo = [&](const char* table, int generator, int count) {
        const auto bytes = readChunk(in, chunks.at(table));
        for (std::size_t i = 0; i + 4 <= bytes.size(); i += 4)
            if (word(bytes, i) == generator && word(bytes, i + 2) >= count) return false;
        return true;
    };
    if (!refersTo("pgen", 41, chunks.at("inst").records(kInst) - 1)) return "it refers to instruments that do not exist.";
    if (!refersTo("igen", 53, chunks.at("shdr").records(kShdr))) return "it refers to samples that do not exist.";
    const auto headers = readChunk(in, chunks.at("shdr"));
    for (std::size_t i = 0; i + kShdr <= headers.size(); i += kShdr)
        if (word(headers, i + 44) & 0x10) return "its samples are compressed (SF3), which is not supported.";
    return {};
}

juce::File fileAt(const std::string& path) {
    const auto name = juce::String::fromUTF8(path.data(), static_cast<int>(path.size()));
    return juce::File::isAbsolutePath(name) ? juce::File(name) : juce::File::getCurrentWorkingDirectory().getChildFile(name);
}

// Names are plain bytes of unknown encoding; what is not UTF-8 is taken for Latin-1.
std::string presetName(const char* bytes) {
    std::string raw(bytes, std::find(bytes, bytes + 20, '\0'));
    if (!juce::CharPointer_UTF8::isValidString(raw.data(), static_cast<int>(raw.size()))) {
        juce::String text;
        for (const char c : raw) text += static_cast<juce::juce_wchar>(static_cast<unsigned char>(c));
        raw = text.toStdString();
    }
    return juce::String::fromUTF8(raw.data(), static_cast<int>(raw.size())).trim().toStdString();
}

}  // namespace

Result<std::vector<SoundFontPreset>> listSoundFontPresets(const std::string& path) {
    const juce::File file = fileAt(path);
    juce::FileInputStream in(file);
    if (!in.openedOk()) return makeError("not_found", "The SoundFont \"" + path + "\" cannot be opened.", "Give the absolute path of an existing .sf2 file.");
    const auto chunks = findChunks(file, in);
    if (!chunks) return chunks.error();
    // A readable program list alone is not enough for switching away from a working instrument.
    if (const std::string defect = findDefect(in, *chunks); !defect.empty()) return invalid(file, defect);
    const auto table = chunks->find("phdr");
    if (table == chunks->end() || table->second.records(kPhdr) < 2) return invalid(file, "it lists no presets.");
    const auto bytes = readChunk(in, table->second);
    std::vector<SoundFontPreset> list;
    for (int i = 0; i + 1 < table->second.records(kPhdr); ++i) {
        const auto at = static_cast<std::size_t>(i * kPhdr);
        list.push_back({word(bytes, at + 22), word(bytes, at + 20), presetName(reinterpret_cast<const char*>(bytes.data() + at))});
    }
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return std::pair(a.bank, a.program) < std::pair(b.bank, b.program); });
    return list;
}

namespace analog {

namespace {

enum class P : int {
    transpose, fine, velocity, attack, release, cutoff,
    mode, voices, glide, bendRange, wheelVibrato, width, gain,
    count
};

constexpr int kMaxNotes = 64;           // keys that sound at the same time
constexpr int kMaxVoices = 256;         // samples that sound at the same time; a note often needs two or more
constexpr float kLevelDb = -9.0f;       // samples in SoundFonts are normalised; this leaves room for chords

// ----------------------------------------------------------------------------------- one file in memory
// tsf counts its copies without protection, so copies are made and closed under one lock. Normal threads only.
std::mutex& fontLock() {
    static std::mutex lock;
    return lock;
}
struct CloseFont {
    void operator()(tsf* f) const noexcept {
        const std::lock_guard<std::mutex> guard(fontLock());
        tsf_close(f);
    }
};
using FontPtr = std::unique_ptr<tsf, CloseFont>;

// The frames that a region plays. A loop is written out for a while beyond its end and playing jumps back
// from there, so that reading between the frames never has to look around the corner.
struct Wave {
    std::shared_ptr<const SampleData> data;     // null: nothing to play
    double first = 0.0;                         // which frame of the file it begins with
    double loopStart = 0.0, loopEnd = 0.0;      // in its own frames; equal: no loop
};

struct FontFile {
    struct Region { const Wave *pressed = nullptr, *released = nullptr; };      // some loops end with the key

    FontPtr tsf;                                // everything but the frames
    std::map<std::array<unsigned int, 3>, Wave> waves;
    std::vector<std::vector<Region>> regions;   // of each preset, in the order of tsf

    const Region& region(int preset, const tsf_region* r) const noexcept {
        const auto p = static_cast<std::size_t>(preset);
        return regions[p][static_cast<std::size_t>(r - tsf->presets[p].regions)];
    }
};

// Generators can move the borders of a sample anywhere; keep them inside the recording. And times that depend
// on the key can grow to centuries, more than tsf can count in frames; keep them below an hour (in timecents).
void tidy(tsf_region& r, unsigned int frames) noexcept {
    const auto shorten = [&](float& time, float perKey) {
        if (perKey != 0.0f) time = std::min(time, 14000.0f - std::max(perKey * static_cast<float>(60 - r.lokey), perKey * static_cast<float>(60 - r.hikey)));
    };
    for (tsf_envelope* e : {&r.ampenv, &r.modenv}) {
        shorten(e->hold, e->keynumToHold);
        shorten(e->decay, e->keynumToDecay);
    }
    r.end = std::min(r.end, frames);
    r.offset = std::min(r.offset, r.end);
    if (r.loop_mode != TSF_LOOPMODE_NONE) {
        r.loop_end = std::min(r.loop_end, r.end > 0 ? r.end - 1 : 0);
        if (r.loop_start >= r.loop_end || r.offset > r.loop_end) r.loop_mode = TSF_LOOPMODE_NONE;
    }
    if (r.sample_rate < 400 || r.sample_rate > 400000) r.sample_rate = 44100;
    if (r.pitch_keycenter < 0 || r.pitch_keycenter > 127) r.pitch_keycenter = 60;
    r.attenuation *= 4.0f;      // hardware and FluidSynth take 0.4 of the written value and files are balanced for that, tsf a tenth
}

// Frames of the sample per frame of output on the highest key of a region, at 44.1 kHz.
double highestSpeed(const tsf_region& r) noexcept {
    const auto semitones = [&](int key) { return (key + r.transpose + r.tune / 100.0 - r.pitch_keycenter) * r.pitch_keytrack / 100.0; };
    return std::exp2((std::max(semitones(r.lokey), semitones(r.hikey)) + std::max(0, r.modEnvToPitch) / 100.0) / 12.0) * r.sample_rate / 44100.0;
}

// Cuts the block of frames into waves, at lower sample rates too where regions are played much faster than
// they were recorded.
void cutWaves(FontFile& file, const float* frames) {
    struct Plan { unsigned int first = 0; double speed = 0.0; };
    std::map<std::array<unsigned int, 3>, Plan> plans;
    const auto plan = [&](const tsf_region& r, bool loop) {
        const std::array<unsigned int, 3> key = {r.end, loop ? r.loop_start : 0, loop ? r.loop_end + 1 : 0};
        const unsigned int first = loop ? std::min(r.offset, r.loop_start) : r.offset;
        auto [it, fresh] = plans.try_emplace(key, Plan{first, 0.0});
        it->second.first = std::min(it->second.first, first);
        it->second.speed = std::max(it->second.speed, highestSpeed(r));
        return &file.waves[key];
    };
    file.regions.resize(static_cast<std::size_t>(file.tsf->presetNum));
    for (int p = 0; p < file.tsf->presetNum; ++p) {
        const tsf_preset& preset = file.tsf->presets[p];
        for (int i = 0; i < preset.regionNum; ++i) {
            const tsf_region& r = preset.regions[i];
            FontFile::Region found;
            found.pressed = found.released = plan(r, r.loop_mode != TSF_LOOPMODE_NONE);
            if (r.loop_mode == TSF_LOOPMODE_SUSTAIN) found.released = plan(r, false);
            file.regions[static_cast<std::size_t>(p)].push_back(found);
        }
    }
    for (auto& [key, wave] : file.waves) {
        const auto [end, loopStart, loopEnd] = key;
        const auto& [first, speed] = plans.at(key);
        int copies = 0;
        for (double s = speed; s > 1.8 && copies < SampleData::kCopies; s *= 0.5) ++copies;
        // How far the filters of the slowest copy reach.
        const unsigned int margin = loopEnd > 0 ? 64u << copies : 0;
        const unsigned int direct = (loopEnd > 0 ? loopEnd : end) - first, count = direct + 2 * margin;
        auto audio = std::make_shared<AudioData>(AudioData::silence(1, count, 44100.0));
        std::copy_n(frames + first, direct, audio->channels[0].begin());
        for (unsigned int i = direct; i < count; ++i) audio->channels[0][i] = frames[loopStart + (first + i - loopStart) % (loopEnd - loopStart)];
        wave.data = SampleData::build(std::move(audio), false, copies);
        wave.first = first;
        if (loopEnd > 0) {
            wave.loopStart = static_cast<double>(loopStart - first + margin);
            wave.loopEnd = static_cast<double>(loopEnd - first + margin);
        }
    }
}

Result<std::shared_ptr<const FontFile>> openFont(const juce::File& file) {
    static std::map<juce::String, std::weak_ptr<const FontFile>> open;
    static std::mutex lock;
    const std::lock_guard<std::mutex> guard(lock);
    const juce::String key = file.getFullPathName() + "|" + juce::String(file.getSize()) + "|" + juce::String(file.getLastModificationTime().toMilliseconds());
    if (const auto it = open.find(key); it != open.end())
        if (auto font = it->second.lock()) return font;

    juce::FileInputStream in(file);
    if (!in.openedOk()) return makeError("not_found", "The SoundFont \"" + file.getFullPathName().toStdString() + "\" cannot be opened.", "Check that the file still exists.");
    const auto chunks = findChunks(file, in);
    if (!chunks) return chunks.error();
    if (const std::string defect = findDefect(in, *chunks); !defect.empty()) return invalid(file, defect);

    in.setPosition(0);
    juce::BufferedInputStream buffered(in, 1 << 16);    // tsf reads a few bytes at a time
    tsf_stream stream{};
    stream.data = static_cast<juce::InputStream*>(&buffered);
    stream.read = [](void* data, void* to, unsigned int size) { return static_cast<juce::InputStream*>(data)->read(to, static_cast<int>(size)); };
    stream.skip = [](void* data, unsigned int count) {
        auto& from = *static_cast<juce::InputStream*>(data);
        return from.setPosition(from.getPosition() + count) ? 1 : 0;
    };
    auto font = std::make_shared<FontFile>();
    font->tsf.reset(tsf_load(&stream));
    if (!font->tsf) return invalid(file, "it does not fit into memory or its structure is unusual.");
    for (int p = 0; p < font->tsf->presetNum; ++p)
        for (int i = 0; i < font->tsf->presets[p].regionNum; ++i) tidy(font->tsf->presets[p].regions[i], chunks->at("smpl").size / 2);
    cutWaves(*font, font->tsf->fontSamples);
    fontFree(font->tsf->fontSamples);
    font->tsf->fontSamples = nullptr;

    for (auto it = open.begin(); it != open.end();) it = it->second.expired() ? open.erase(it) : std::next(it);
    open[key] = font;
    return std::shared_ptr<const FontFile>(font);
}

// ----------------------------------------------------------------------------------- one playing copy
class FontNote;

// The voices of one player for one file. Used by the audio thread only, once it is built.
class FontPlayer {
public:
    // Null when there is no memory left.
    static std::shared_ptr<FontPlayer> create(std::shared_ptr<const FontFile> file, double sampleRate) {
        auto player = std::make_shared<FontPlayer>();
        {
            const std::lock_guard<std::mutex> guard(fontLock());
            player->font_.reset(tsf_copy(file->tsf.get()));
        }
        if (!player->font_ || !tsf_set_max_voices(player->font_.get(), kMaxVoices)) return nullptr;
        player->file_ = std::move(file);
        player->prepare(sampleRate);
        return player;
    }
    void prepare(double sampleRate) noexcept {
        tsf_set_output(font_.get(), TSF_MONO, static_cast<int>(std::lround(sampleRate)), 0.0f);
        rate_ = static_cast<float>(sampleRate);
        silence();
    }
    void silence() noexcept {
        for (int i = 0; i < top_; ++i)
            if (active(i)) end(i);
        top_ = 0;
    }

    // Bank and program, or the closest thing the file has.
    int presetFor(int bank, int program) const noexcept {
        for (const auto& [b, p] : {std::pair(bank, program), std::pair(bank, 0), std::pair(0, program)})
            if (const int i = tsf_get_presetindex(font_.get(), b, p); i >= 0) return i;
        return 0;
    }
    bool has(int bank, int program) const noexcept { return tsf_get_presetindex(font_.get(), bank, program) >= 0; }
    // How long the slowest region of a preset sounds after the key was let go.
    double releaseSeconds(int preset) const noexcept {
        const tsf_preset& p = font_->presets[preset];
        float longest = 0.0f;
        for (int i = 0; i < p.regionNum; ++i) longest = std::max(longest, p.regions[i].ampenv.release);
        return longest;
    }

    bool sounding() const noexcept { return sounding_ > 0; }
    // Starts a key and gives its voices to `note`; returns how many there are.
    int play(FontNote& note, int preset, int key, float velocity, float releaseScale, int framesToTick) noexcept;
    void release(const FontNote& note) noexcept;
    void hurry(const FontNote* note) noexcept;          // fades within 10 ms; null = everything
    void tick() noexcept;
    void render(float* left, float* right, int n) noexcept;

private:
    struct Voice {
        FontNote* note = nullptr;                       // null once another note has taken its place
        const Wave* wave = nullptr;
        SampleData::View view;
        double position = 0.0;                          // in the wave
        double speed = 0.0, speedStep = 0.0;            // frames of the wave per frame
        float cents = 0.0f, shift = 0.0f;               // pitch of the key, and what it is moved by now
        Ramp gain;
        bool used = false;                              // counted in sounding_
        bool leaving = false;                           // fades within 10 ms
        bool over = false;                              // the sample has ended, but the filter may ring
        bool filtered = false;
        VoiceFilter filter;
    };
    tsf_voice& voice(int i) const noexcept { return font_->voices[i]; }
    bool active(int i) const noexcept { return voices_[static_cast<std::size_t>(i)].used; }
    void end(int i) noexcept;
    void leave(int i) noexcept;
    void makeRoom() noexcept;
    void update(int i, int frames) noexcept;

    FontPtr font_;
    std::shared_ptr<const FontFile> file_;
    std::array<Voice, kMaxVoices> voices_;
    int sounding_ = 0, top_ = 0;                        // voices in use; all of them are below top_
    float rate_ = 48000.0f;
};

// What a note needs to know about the device.
struct Shared {
    explicit Shared(const std::vector<ParamSpec>& specs) : params(specs) {}

    ParamBank<P> params;
    Controllers controllers;
    FontPlayer* player = nullptr;
    int preset = 0;
    float msPerTick = 0.333f, lastPitch = -1.0f, shift = 0.0f;      // shift: semitones that all notes are moved by
    int framesToTick = kTick;
};

// A key. Its voices live in the FontPlayer.
class FontNote {
public:
    void attach(Shared& shared) noexcept { s_ = &shared; }

    // ---- Called by the voice pool
    void start(int pitch, float velocity, bool legato) noexcept {
        const auto& p = s_->params;
        const float key = static_cast<float>(std::clamp(pitch + p.whole(P::transpose), 0, 127));
        const bool glides = p[P::glide] > 0.0f && s_->lastPitch >= 0.0f && (legato || static_cast<PlayMode>(p.whole(P::mode)) != PlayMode::legato);
        if (legato && active()) {
            slide_ = glides ? slide_ : key - key_;
        } else {
            if (active()) player_->hurry(this);
            player_ = s_->player;
            voices_ = 0;
            loudness_ = 0.0f;
            if (!player_) return;
            key_ = key;
            slide_ = glides ? s_->lastPitch - key : 0.0f;
            swell_ = p[P::attack] > 0.0f ? 0.0f : 1.0f;
            voices_ = player_->play(*this, s_->preset, static_cast<int>(key), 1.0f - p.percent(P::velocity) * (1.0f - velocity), p.percent(P::release), s_->framesToTick);
        }
        goal_ = key - key_;
        glideTicks_ = glides ? std::max(1, static_cast<int>(p[P::glide] / s_->msPerTick)) : 0;
        s_->lastPitch = key;
    }
    void release() noexcept { if (active()) player_->release(*this); }
    void kill() noexcept { abandon(); }
    bool active() const noexcept { return voices_ > 0; }
    float loudness() const noexcept { return loudness_; }

    // ---- Called by the device and the player
    void tick() noexcept {
        if (glideTicks_ > 0) slide_ += (goal_ - slide_) / static_cast<float>(glideTicks_--);
        else slide_ = goal_;
        const float attack = s_->params[P::attack];
        swell_ = attack > 0.0f ? std::min(1.0f, swell_ + s_->msPerTick / attack) : 1.0f;
        loudness_ = 0.0f;
    }
    // Leaves its voices to fade by themselves.
    void abandon() noexcept {
        if (active()) player_->hurry(this);
        voices_ = 0;
    }
    float shift() const noexcept { return slide_ + s_->shift; }
    float swell() const noexcept { return swell_ * swell_; }
    void heard(float level) noexcept { loudness_ = std::max(loudness_, level); }
    void voiceEnded() noexcept { --voices_; }
    void forget() noexcept { voices_ = 0; }

private:
    Shared* s_ = nullptr;
    FontPlayer* player_ = nullptr;
    int voices_ = 0, glideTicks_ = 0;
    float key_ = 60.0f, slide_ = 0.0f, goal_ = 0.0f, swell_ = 1.0f, loudness_ = 0.0f;
};

void FontPlayer::end(int i) noexcept {
    Voice& x = voices_[static_cast<std::size_t>(i)];
    if (x.note) x.note->voiceEnded();
    x.note = nullptr;
    x.used = false;
    --sounding_;
    voice(i).playingPreset = -1;
}

void FontPlayer::leave(int i) noexcept {
    voices_[static_cast<std::size_t>(i)].leaving = true;
    tsf_voice_endquick(font_.get(), &voice(i));
}

// Voices that will be needed soon have to be free by then: tsf would cut off others with a click.
void FontPlayer::makeRoom() noexcept {
    int staying = 0;
    for (int i = 0; i < top_; ++i) staying += active(i) && !voices_[static_cast<std::size_t>(i)].leaving ? 1 : 0;
    for (; staying > kMaxVoices - 48; --staying) {
        int oldest = -1;
        for (int i = 0; i < top_; ++i)
            if (active(i) && !voices_[static_cast<std::size_t>(i)].leaving && (oldest < 0 || voice(i).playIndex < voice(oldest).playIndex)) oldest = i;
        leave(oldest);
    }
}

int FontPlayer::play(FontNote& note, int preset, int key, float velocity, float releaseScale, int framesToTick) noexcept {
    makeRoom();
    velocity = std::clamp(velocity, 0.004f, 1.0f);
    const unsigned int index = font_->voicePlayIndex;
    tsf_note_on(font_.get(), preset, key, velocity + 0.0004f);      // tsf rounds down to a MIDI velocity
    int count = 0;
    for (int i = 0; i < kMaxVoices; ++i) {
        tsf_voice& v = voice(i);
        if (v.playingPreset == -1 || v.playIndex != index) continue;
        Voice& x = voices_[static_cast<std::size_t>(i)];
        const tsf_region& region = *v.region;
        if (x.used) end(i);                                         // tsf took it from another note
        x.wave = file_->region(preset, v.region).pressed;
        if (!x.wave->data) {
            v.playingPreset = -1;
            continue;
        }
        x.position = region.offset - x.wave->first;
        v.playingPreset = preset;
        x.used = true;
        ++sounding_;
        top_ = std::max(top_, i + 1);
        x.note = &note;
        x.leaving = x.over = false;
        x.cents = static_cast<float>(v.pitchInputTimecents);
        x.speed = x.speedStep = 0.0;
        x.gain.snap(0.0f);
        x.filtered = region.initialFilterFc < 13500 || region.modEnvToFilterFc != 0 || region.modLfoToFilterFc != 0;
        if (x.filtered) x.filter.configure(FilterType::low, false);
        v.noteGainDB += 20.0f * std::log10(velocity);               // SoundFonts expect 40 log10 of the velocity, tsf gives half of that
        v.ampenv.parameters.release *= releaseScale;
        ++count;
        update(i, std::max(8, framesToTick));                       // samples that begin at full level get a short ramp
    }
    return count;
}

void FontPlayer::release(const FontNote& note) noexcept {
    for (int i = 0; i < top_; ++i) {
        Voice& x = voices_[static_cast<std::size_t>(i)];
        tsf_voice& v = voice(i);
        if (!active(i) || x.note != &note || v.ampenv.segment >= TSF_SEGMENT_RELEASE) continue;
        tsf_voice_end(font_.get(), &v);
        const Wave* after = file_->region(v.playingPreset, v.region).released;
        if (after == x.wave) continue;
        // Both waves are the same up to the end of the loop; from here on what follows it is played.
        const double length = x.wave->loopEnd - x.wave->loopStart, position = x.position + x.wave->first, loopEnd = v.region->loop_end + 1.0;
        x.position = position - after->first - (position >= loopEnd ? length * std::floor((position - loopEnd) / length + 1.0) : 0.0);
        x.wave = after;
        x.view = after->data->viewFor(x.speed);
    }
}

void FontPlayer::hurry(const FontNote* note) noexcept {
    for (int i = 0; i < top_; ++i) {
        Voice& x = voices_[static_cast<std::size_t>(i)];
        if (!active(i) || (note && x.note != note)) continue;
        if (!x.leaving) leave(i);
        x.note = nullptr;
    }
}

void FontPlayer::tick() noexcept {
    for (int i = 0; i < top_; ++i) {
        if (!active(i)) continue;
        tsf_voice& v = voice(i);
        Voice& x = voices_[static_cast<std::size_t>(i)];
        if (v.ampenv.segment == TSF_SEGMENT_DONE || (x.over && x.gain.value < 1.0e-6f)) {
            end(i);
            continue;
        }
        if (x.over) {
            x.gain.to(0.0f, kTick);
            continue;
        }
        tsf_voice_envelope_process(&v.ampenv, kTick, rate_);
        tsf_voice_envelope_process(&v.modenv, kTick, rate_);
        tsf_voice_lfo_process(&v.modlfo, kTick);
        tsf_voice_lfo_process(&v.viblfo, kTick);
        update(i, kTick);
    }
    while (top_ > 0 && !active(top_ - 1)) --top_;
}

// Works out where a voice should be `frames` from now.
void FontPlayer::update(int i, int frames) noexcept {
    tsf_voice& v = voice(i);
    Voice& x = voices_[static_cast<std::size_t>(i)];
    const tsf_region& region = *v.region;
    if (x.note) x.shift = x.note->shift();
    const float lfo = v.modlfo.level, envelope = v.modenv.level;
    const float cents = x.cents + 100.0f * x.shift + lfo * static_cast<float>(region.modLfoToPitch) + v.viblfo.level * static_cast<float>(region.vibLfoToPitch) + envelope * static_cast<float>(region.modEnvToPitch);
    const double speed = std::min(64.0, static_cast<double>(std::exp2(cents / 1200.0f)) * v.pitchOutputFactor);
    if (x.speed == 0.0) x.speed = speed;
    x.speedStep = (speed - x.speed) / frames;
    x.view = x.wave->data->viewFor(std::max(speed, x.speed));

    if (x.filtered) {
        const float corner = static_cast<float>(region.initialFilterFc) + lfo * static_cast<float>(region.modLfoToFilterFc) + envelope * static_cast<float>(region.modEnvToFilterFc);
        // Resonance is given in tenths of a dB above a Butterworth filter, whose peak VoiceFilter raises by up to 24.6 dB.
        x.filter.glideTo(tsf_cents2Hertz(std::min(corner, 13500.0f)), std::clamp(static_cast<float>(region.initialFilterQ) / 246.0f, 0.0f, 1.0f), 0.0f, rate_, frames);
    }
    float gain = tsf_decibelsToGain(v.noteGainDB + lfo * static_cast<float>(region.modLfoToVolume) * 0.1f) * v.ampenv.level;
    if (x.note) {
        gain *= x.note->swell();
        x.note->heard(gain);
    }
    x.gain.to(gain, frames);
}

void FontPlayer::render(float* left, float* right, int n) noexcept {
    for (int i = 0; i < top_; ++i) {
        Voice& x = voices_[static_cast<std::size_t>(i)];
        if (!active(i)) continue;
        const tsf_voice& v = voice(i);
        const Wave& w = *x.wave;
        const double end = w.data->frames(), length = w.loopEnd - w.loopStart;
        std::array<float, kTick> wave{};
        for (int k = 0; k < n && !x.over; ++k) {
            if (x.position >= end) {
                x.over = true;
                break;
            }
            const float edge = length > 0.0 ? 1.0f : static_cast<float>(std::min(1.0, (end - x.position) / (32.0 * x.speed)));     // no click where a recording was cut off
            wave[static_cast<std::size_t>(k)] = edge * w.data->read(x.view, x.position).left;
            x.speed += x.speedStep;
            x.position += x.speed;
            if (length > 0.0 && x.position >= w.loopEnd) x.position -= length * std::floor((x.position - w.loopStart) / length);
        }
        if (x.filtered) x.filter.process(wave.data(), nullptr, n);
        for (int k = 0; k < n; ++k) {
            const float s = x.gain.next() * wave[static_cast<std::size_t>(k)];
            left[k] += v.panFactorLeft * s;
            right[k] += v.panFactorRight * s;
        }
    }
}

// --------------------------------------------------------------------------------------------- device
struct Program {
    std::uint32_t serial = 0;
    std::shared_ptr<FontPlayer> player;                 // null: silence
    int preset = 0;
    std::vector<std::shared_ptr<FontPlayer>> keepAlive; // may still be fading when this program takes over
};

const std::vector<ParamSpec>& paramSpecs();

class SoundFontDevice final : public DeviceProcessor {
    using Pool = dsp::VoicePool<FontNote, kMaxNotes>;

public:
    SoundFontDevice() : shared_(paramSpecs()) {
        for (auto& n : pool_.voices) n.attach(shared_);
        prepare(48000.0, 512);
    }

    void prepare(double sampleRate, int) override {
        const std::lock_guard<std::mutex> lock(loading_);
        sampleRate_ = sampleRate;
        shared_.msPerTick = static_cast<float>(1000.0 * kTick / sampleRate);
        shared_.params.prepare(sampleRate);
        shared_.controllers.prepare(sampleRate);
        reset();
        takeProgram();                                  // no audio is running, so this is allowed here
        if (player_) player_->prepare(sampleRate);
    }

    void setState(const Json& state, const DeviceHost& host) override {
        const std::lock_guard<std::mutex> lock(loading_);
        const auto report = [&](const std::string& message) { if (host.report) host.report("SoundFont: " + message); };
        const auto number = [&](const char* key, int high) {
            const auto it = state.is_object() ? state.find(key) : state.end();
            const double value = it != state.end() && it->is_number() ? it->get<double>() : 0.0;
            return std::isfinite(value) ? static_cast<int>(std::clamp(value, 0.0, static_cast<double>(high))) : 0;
        };
        std::string path;
        if (state.is_object())
            if (const auto it = state.find("file"); it != state.end() && it->is_string()) path = it->get<std::string>();

        if (path.empty()) {
            player_ = nullptr;
            path_.clear();
        } else if (MediaId::parse(path)) {
            player_ = nullptr;
            report("\"" + path + "\" is a media id. Media are decoded audio, so give the path of the .sf2 file instead.");
        } else if (path != path_ || !player_) {
            player_ = nullptr;
            path_ = path;
            const auto font = openFont(fileAt(path));
            if (!font) report(font.error().message);
            else if (!(player_ = FontPlayer::create(*font, sampleRate_))) report("not enough memory for \"" + path + "\".");
        }

        const int bank = number("bank", 16383), program = number("program", 127);
        auto next = std::make_unique<Program>();
        next->serial = ++serial_;
        next->player = player_;
        if (player_) {
            next->preset = player_->presetFor(bank, program);
            release_.store(player_->releaseSeconds(next->preset), std::memory_order_relaxed);
            if (!player_->has(bank, program)) report("there is no program " + std::to_string(program) + " in bank " + std::to_string(bank) + ", the closest one is used.");
        }
        // The audio thread may use any program since the one it took last.
        const std::uint32_t inUse = inUse_.load(std::memory_order_acquire);
        recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const auto& r) { return r.first < inUse; }), recent_.end());
        for (const auto& r : recent_) next->keepAlive.push_back(r.second);
        if (player_) recent_.emplace_back(serial_, player_);
        programs_.publish(std::move(next));
    }

    void setParam(int index, float value) override {
        shared_.params.set(index, value);
        if (index == static_cast<int>(P::release)) releaseScale_.store(0.01 * value, std::memory_order_relaxed);
    }
    double tailSeconds() const noexcept override { return release_.load(std::memory_order_relaxed) * releaseScale_.load(std::memory_order_relaxed); }

    void reset() noexcept override {
        if (shared_.player) shared_.player->silence();
        if (fading_) fading_->silence();
        fading_ = nullptr;
        for (auto& n : pool_.voices) n.forget();
        pool_.killAll();
        shared_.controllers.reset();
        shared_.lastPitch = -1.0f;
        clock_.reset();
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        takeProgram();
        clock_.run(
            events, info.frames, [&] { return !sounding(); }, [&](int) { tick(); },
            [&](const Event& e) {
                shared_.framesToTick = clock_.framesToNextTick();
                shared_.controllers.handle(e);
                pool_.handle(e);
            },
            [&](int at, int n) { render(left + at, right + at, n); });
        publishVisuals(visuals, left, right, info.frames, pool_.activeCount());
    }

private:
    bool sounding() const noexcept { return (shared_.player && shared_.player->sounding()) || fading_; }

    // Switches to the newest program as soon as the file before the current one has faded.
    void takeProgram() noexcept {
        if (fading_) return;
        const Program* next = programs_.current();
        if (next == program_ || !next) return;
        program_ = next;
        shared_.preset = next->preset;
        inUse_.store(next->serial, std::memory_order_release);
        if (next->player.get() == shared_.player) return;       // only another program: notes that sound go on
        for (auto& n : pool_.voices) n.abandon();
        if (shared_.player && shared_.player->sounding()) {
            fading_ = shared_.player;
            fading_->hurry(nullptr);
        }
        shared_.player = next->player.get();
    }

    void tick() noexcept {
        const bool silent = !sounding();
        auto& p = shared_.params;
        p.tick();
        if (silent) p.snap();
        shared_.controllers.tick(silent);
        pool_.setMode(static_cast<Pool::Mode>(p.whole(P::mode)));
        pool_.setPolyphony(p.whole(P::voices));
        shared_.shift = p[P::fine] * 0.01f + shared_.controllers.bend() * p[P::bendRange] + shared_.controllers.vibrato() * p[P::wheelVibrato] * 0.01f;
        for (auto& n : pool_.voices)
            if (n.active()) n.tick();
        if (shared_.player) shared_.player->tick();
        if (fading_) {
            fading_->tick();
            if (!fading_->sounding()) fading_ = nullptr;
        }
        tone_.tick(p[P::cutoff], static_cast<float>(sampleRate_), silent);
        output_.tick(p[P::gain] + kLevelDb, p.percent(P::width), shared_.controllers, 1.0f, silent);
    }

    void render(float* left, float* right, int n) noexcept {
        std::fill_n(left, n, 0.0f);
        std::fill_n(right, n, 0.0f);
        if (shared_.player) shared_.player->render(left, right, n);
        if (fading_) fading_->render(left, right, n);
        tone_.process(left, right, n);
        output_.process(left, right, n);
    }

    // ---- Normal threads
    std::mutex loading_;
    std::string path_;
    std::shared_ptr<FontPlayer> player_;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<FontPlayer>>> recent_;     // serial of the program, its player
    std::uint32_t serial_ = 0;
    double sampleRate_ = 48000.0;
    // ---- Between the threads
    Handover<Program> programs_;
    std::atomic<std::uint32_t> inUse_{0};
    std::atomic<double> release_{0.0}, releaseScale_{1.0};          // for tailSeconds()
    // ---- Audio thread
    const Program* program_ = nullptr;
    FontPlayer* fading_ = nullptr;
    Shared shared_;
    Pool pool_;
    TickClock clock_;
    ToneControl tone_;
    OutputStage output_;
};

const std::vector<ParamSpec>& paramSpecs() {
    static const std::vector<ParamSpec> specs = [] {
        std::vector<ParamSpec> list(static_cast<std::size_t>(P::count));
        const auto add = [&](P p, ParamSpec spec) { list[static_cast<std::size_t>(p)] = std::move(spec); };
        const auto time = [](const char* id, const char* name, const char* zh, double max) {
            auto t = ParamSpec::linear(id, name, zh, 0, max, 0, "ms");
            t.curve = ParamSpec::Curve::square;
            return t;
        };
        add(P::transpose, ParamSpec::whole("transpose", "Transpose", "移调", -36, 36, 0, "st").in("Sound", "音色").tip("Moves the notes on the keyboard, so that other samples are chosen; affects new notes."));
        add(P::fine, ParamSpec::linear("fine", "Fine", "微调", -100, 100, 0, "ct").in("Sound", "音色").tip("Fine tuning in cents."));
        add(P::velocity, ParamSpec::percent("velocity", "Velocity", "力度", 100).in("Sound", "音色").tip("How much notes react to how hard they are played: 100% as the SoundFont intends, 0% always full force."));
        add(P::attack, time("attack", "Attack", "起音", 5000).in("Sound", "音色").tip("Fades notes in, on top of the attack of the SoundFont."));
        add(P::release, ParamSpec::percent("release", "Release", "释音", 100, 10, 500).in("Sound", "音色").tip("Length of the release relative to the SoundFont; affects new notes."));
        add(P::cutoff, ParamSpec::freq("cutoff", "Tone", "音色明暗", 200, 20000, 20000).in("Sound", "音色").tip("Low pass over everything, to darken bright SoundFonts; 20 kHz is off."));
        add(P::mode, ParamSpec::choice("mode", "Mode", "模式", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "演奏").tip("Poly plays chords; mono one note at a time; legato bends the sounding note to the next one when they overlap."));
        add(P::voices, ParamSpec::whole("voices", "Voices", "复音数", 1, kMaxNotes, 48).in("Voice", "演奏").tip("Most notes that sound at the same time in poly mode."));
        add(P::glide, time("glide", "Glide", "滑音", 2000).in("Voice", "演奏").tip("Time to slide from the previous note to the new one."));
        add(P::bendRange, ParamSpec::whole("bend_range", "Bend", "弯音范围", 0, 24, 2, "st").in("Voice", "演奏").tip("Range of the pitch wheel in both directions."));
        add(P::wheelVibrato, ParamSpec::linear("wheel_vibrato", "Vibrato", "调制轮颤音", 0, 100, 40, "ct").in("Voice", "演奏").tip("Depth of the vibrato that the modulation wheel adds."));
        add(P::width, ParamSpec::percent("width", "Width", "立体声宽度", 100, 0, 200).in("Output", "输出").tip("Stereo width: 0% mono, 100% as the SoundFont is, 200% extra wide."));
        add(P::gain, ParamSpec::db("gain", "Gain", "增益", -36, 24, 0).in("Output", "输出").tip("Output level of the instrument."));
        return list;
    }();
    return specs;
}

constexpr std::array<const char*, 47> kDrumNames = {     // General MIDI, keys 35 to 81
    "Kick 2", "Kick", "Side Stick", "Snare", "Clap", "Snare 2", "Low Tom 2", "Closed Hat", "Low Tom", "Pedal Hat", "Mid Tom 2", "Open Hat",
    "Mid Tom", "High Tom 2", "Crash", "High Tom", "Ride", "China", "Ride Bell", "Tambourine", "Splash", "Cowbell", "Crash 2", "Vibraslap",
    "Ride 2", "High Bongo", "Low Bongo", "Mute Conga", "Open Conga", "Low Conga", "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas",
    "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "High Block", "Low Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle"};

}  // namespace

DeviceSpec soundFontSpec() {
    DeviceSpec d;
    d.type = "soundfont";
    d.name = "SoundFont Player";
    d.nameZh = "SoundFont 播放器";
    d.kind = DeviceKind::instrument;
    d.category = "Sampler";
    d.categoryZh = "采样";
    d.icon = "piano-keys";
    d.help = "Plays SoundFont 2 files (.sf2): General MIDI collections with pianos, strings, guitars and drum kits, or single instruments. "
             "Choose a file, then a bank and program. Drum kits are in bank 128. Silent until a file is chosen.";
    d.params = paramSpecs();
    d.presets = {
        makePreset("Natural", "原声", "General", "通用", {}),
        makePreset("Soft Pad", "柔和铺底", "General", "通用", {{"attack", 600}, {"release", 300}, {"cutoff", 5000}, {"width", 130}, {"gain", 2}}),
        makePreset("Mellow Keys", "温润琴键", "General", "通用", {{"cutoff", 2800}, {"velocity", 80}, {"release", 130}, {"gain", 1}}),
        makePreset("Tight", "紧实", "General", "通用", {{"release", 35}, {"velocity", 70}}),
        makePreset("Mono Lead", "单音主音", "General", "通用", {{"mode", 2}, {"glide", 60}, {"wheel_vibrato", 50}, {"gain", 6}}),
    };
    d.stateHelp = "{\"file\": absolute path of an .sf2 file; \"bank\": 0..16383, 128 = drum kits (default 0); \"program\": 0..127, General MIDI order in most files, 0 = piano (default 0)}";
    d.noteNames = [](const Json& state) {
        std::vector<std::pair<int, std::string>> names;
        const auto bank = state.is_object() ? state.find("bank") : state.end();
        if (bank == state.end() || !bank->is_number() || bank->get<double>() != 128.0) return names;
        for (std::size_t i = 0; i < kDrumNames.size(); ++i) names.emplace_back(35 + static_cast<int>(i), kDrumNames[i]);
        return names;
    };
    d.create = [] { return std::make_unique<SoundFontDevice>(); };
    return d;
}

}  // namespace analog

}  // namespace bitlody
