#include "ui/browser/Phrases.h"

#include "core/Edit.h"
#include "core/MidiFile.h"
#include "core/Music.h"
#include "core/TempoMap.h"
#include "ui/View.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::ui::browser {

namespace {

constexpr int kKick = 36, kSnare = 38, kClosedHat = 42, kOpenHat = 46;     // General MIDI
constexpr Tick kLongestClip = kTicksPerBeat * 32, kLongestFile = kTicksPerBeat * 64;

struct Step { double beat; double length; int pitch; int velocity; };

// The notes of the key that phrases are made of.
struct Tones {
    int root;                                       // within half an octave of C, so that sounds stay in their range
    int third;
    explicit Tones(const Key& key) : root(key.root > 6 ? key.root - 12 : key.root), third(inScale(key.root + 3, key.root, key.scale) ? 3 : 4) {}
};

Device builtin(std::string_view type, std::string_view preset = {}) {
    const auto* spec = findDeviceSpec(type);
    if (spec == nullptr) return {};
    const auto it = std::find_if(spec->presets.begin(), spec->presets.end(), [&](const DevicePreset& p) { return p.name == preset; });
    return makeDevice(*spec, it == spec->presets.end() ? nullptr : &*it);
}

Project emptySong(const Project& song, Tick at) {
    Project p = Project::createEmpty();
    p.tempo.front().bpm = std::clamp(TempoMap(song).bpmAt(static_cast<double>(at)), 70.0, 170.0);
    p.key = song.key;
    // Samplers name their sounds by id. New ids must not meet the old ones.
    p.media = song.media;
    p.nextId = std::max(p.nextId, song.nextId);
    return p;
}

// A track that plays these notes through these devices, in signal order.
void addPart(Project& p, std::vector<Device> devices, const std::vector<Step>& steps) {
    const auto track = edit::addTrack(p, {});
    if (!track) return;
    Track* t = p.editTrack(*track);
    for (auto& d : devices) {
        if (d.type.empty()) continue;
        d.id = p.makeId<DeviceId>();
        t->devices.emplace_back(std::move(d));
    }
    double beats = 0.0;
    std::vector<Note> notes;
    for (const auto& s : steps) {
        Note n;
        n.start = beatsToTicks(s.beat);
        n.length = beatsToTicks(s.length);
        n.pitch = static_cast<std::uint8_t>(std::clamp(s.pitch, 0, 127));
        n.velocity = static_cast<std::uint8_t>(s.velocity);
        notes.push_back(n);
        beats = std::max(beats, s.beat + s.length);
    }
    if (const auto clip = edit::addMidiClip(p, *track, 0, beatsToTicks(beats))) (void)edit::editNotes(p, *clip, [&](MidiContent& m) { return edit::addNotes(m, notes); });
}

// ---------------------------------------------------------------------------------------- patterns
std::vector<Step> beat() {
    std::vector<Step> out{{0, 0.25, kKick, 112}, {1.5, 0.25, kKick, 92}, {2, 0.25, kKick, 112}, {1, 0.25, kSnare, 108}, {3, 0.25, kSnare, 110}, {3.5, 0.5, kOpenHat, 84}};
    for (int i = 0; i < 7; ++i) out.push_back({i * 0.5, 0.25, kClosedHat, i % 2 == 0 ? 88 : 66});
    return out;
}
std::vector<Step> bassLine(const Tones& k) {
    const int c = 36 + k.root;
    return {{0, 0.7, c, 108}, {1, 0.4, c, 92}, {1.5, 0.4, c + 12, 100}, {2, 0.45, c + 7, 96}, {2.5, 1.3, c, 108}};
}
std::vector<Step> melody(const Tones& k) {
    const int c = 60 + k.root;
    return {{0, 0.5, c, 104}, {0.5, 0.45, c + k.third, 92}, {1, 0.45, c + 7, 98}, {1.5, 1.5, c + 12, 108}};
}
std::vector<Step> chord(const Tones& k, double beats, int octave = 0) {
    const int c = 48 + k.root + 12 * octave;
    return {{0, beats, c, 90}, {0, beats, c + 7, 82}, {0, beats, c + 12, 88}, {0, beats, c + 12 + k.third, 88}, {0, beats, c + 19, 84}};
}
std::vector<Step> brokenChord(const Tones& k) {
    const int c = 48 + k.root;
    std::vector<Step> out;
    double at = 0.0;
    for (const int interval : {0, 7, 12, 12 + k.third, 19, 24}) {
        out.push_back({at, 3.0 - at, c + interval, 94});
        at += 0.375;
    }
    return out;
}
std::vector<Step> plucks(const Tones& k) {
    const int c = 60 + k.root;
    return {{0, 0.45, c, 104}, {0.5, 0.45, c + 7, 92}, {1, 0.45, c + 12, 100}, {1.5, 0.45, c + 7, 90}, {2, 1.0, c + 12 + k.third, 106}};
}
std::vector<Step> stabs(const Tones& k) {
    std::vector<Step> out;
    for (const auto& [at, length] : {std::pair{0.0, 0.4}, std::pair{0.75, 0.4}, std::pair{1.5, 1.4}})
        for (auto s : chord(k, length)) {
            s.beat = at;
            s.velocity = std::min(127, s.velocity + 14);
            out.push_back(s);
        }
    return out;
}

bool isOneOf(std::string_view text, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), text) != list.end(); }

struct Pattern { std::vector<Step> steps; double tail; std::string note; };

Pattern patternFor(const Catalogue::Sound& s, const Tones& k, bool chinese) {
    const auto say = [chinese](const char* en, const char* zh) { return std::string(chinese ? zh : en); };
    const std::string& c = s.category;
    if (s.type == "drums") return {beat(), 0.5, say("Beat", "鼓点")};
    if (c == "Bass") return {bassLine(k), 0.5, say("Line from ", "低音 ") + noteName(36 + k.root)};
    if (isOneOf(c, {"Pad", "Strings", "Organ", "Texture"})) return {chord(k, 4.0), 1.6, say("Chord on ", "和弦 ") + noteName(48 + k.root)};
    if (c == "Brass") return {stabs(k), 0.8, say("Chords on ", "和弦 ") + noteName(48 + k.root)};
    if (isOneOf(c, {"Keys", "Guitar", "Orchestral", "World"})) return {brokenChord(k), 1.2, say("Broken chord on ", "分解和弦 ") + noteName(48 + k.root)};
    if (isOneOf(c, {"Pluck", "Bell", "Mallet", "Synth"})) return {plucks(k), 1.2, say("Notes from ", "音符 ") + noteName(60 + k.root)};
    // These do something on their own as long as a key is held.
    if (c == "Arp" && s.type != "chip") return {chord(k, 4.0, 1), 0.8, say("Held chord on ", "按住和弦 ") + noteName(60 + k.root)};
    if (isOneOf(c, {"Arp", "FX", "Effect"})) return {{{0, 3.0, 60 + k.root, 104}}, 1.2, noteName(60 + k.root)};
    if (s.type == "sampler") return {{{0, 2.0, 60, 104}}, 0.8, noteName(60)};
    return {melody(k), 0.6, say("Melody from ", "旋律 ") + noteName(60 + k.root)};
}

// ------------------------------------------------------------------------------------- MIDI sounds
std::vector<Device> soundFor(const MidiPart& part) {
    if (part.drums) return {builtin("drums", "Acoustic")};
    struct Family { int last; const char *type, *preset; };
    static constexpr Family kFamilies[] = {{7, "poly", "Electric Piano"}, {15, "fm", "Vibraphone"}, {23, "poly", "Drawbar Organ"}, {31, "pluck", "Steel Guitar"}, {39, "poly", "Deep House Bass"}, {55, "poly", "Analog Strings"},
                                           {63, "poly", "Soft Brass"}, {79, "poly", "Soft Lead"}, {87, "poly", "Mono Square"}, {103, "poly", "Warm Pad"}, {127, "pluck", "Nylon Guitar"}};
    for (const auto& f : kFamilies)
        if (part.program <= f.last) return {builtin(f.type, f.preset)};
    return {builtin("poly", "Electric Piano")};
}

}  // namespace

Phrase phraseFor(const Catalogue::Sound& sound, const Project& song, Tick at, bool chinese) {
    Phrase out;
    out.project = emptySong(song, at);
    Project& p = out.project;
    const Tones k(song.key);
    if (sound.kind == DeviceKind::instrument) {
        const Pattern pattern = patternFor(sound, k, chinese);
        addPart(p, {sound.device}, pattern.steps);
        out.tailSeconds = pattern.tail;
        out.note = pattern.note;
        return out;
    }
    const auto say = [chinese](const char* en, const char* zh) { return std::string(chinese ? zh : en); };
    if (sound.kind == DeviceKind::noteEffect) {
        addPart(p, {sound.device, builtin("poly", "Tropical Pluck")}, chord(k, 4.0, 1));
        out.note = say("Held chord", "按住和弦");
        return out;
    }
    const auto* spec = findDeviceSpec(sound.type);
    const std::string group = spec != nullptr ? spec->category : std::string();
    if (group == "Dynamics" || sound.type == "stutter" || sound.type == "crusher") {
        addPart(p, {builtin("drums", "909"), sound.device}, beat());
        out.note = say("With a beat", "用鼓点试");
        out.tailSeconds = 0.5;
    } else if (group == "Distortion") {
        addPart(p, {builtin("poly", "Deep House Bass"), sound.device}, bassLine(k));
        out.note = say("With a bass", "用低音试");
    } else if (group == "Delay & Reverb") {
        addPart(p, {builtin("poly", "Tropical Pluck"), sound.device}, {{0, 0.3, 60 + k.root, 108}, {0.75, 0.3, 67 + k.root, 98}, {1.5, 0.3, 72 + k.root, 106}});
        out.note = say("With plucked notes", "用拨奏试");
        out.tailSeconds = 2.6;
    } else {
        addPart(p, {builtin("poly", "Classic Saw"), sound.device}, chord(k, 4.0));
        out.note = say("With a chord", "用和弦试");
    }
    return out;
}

Result<Phrase> phraseOfClip(const Project& song, ClipId id, bool chinese) {
    const Track* owner = nullptr;
    const auto found = edit::requireClip(song, id, &owner);
    if (!found) return found.error();
    Phrase out;
    out.project = emptySong(song, (*found)->start);
    Project& p = out.project;
    p.tempo.front().bpm = TempoMap(song).bpmAt(static_cast<double>((*found)->start));       // a recording has to fit exactly
    p.swing = song.swing;
    Clip clip = **found;
    clip.muted = false;
    clip.start = 0;
    clip.length = std::min(clip.length, kLongestClip);
    if (clip.type == ClipType::audio) {
        if (const auto media = edit::requireMedia(song, clip.audio.media); !media) return media.error();
    }
    edit::NewTrack options;
    options.type = clip.type == ClipType::audio ? TrackType::audio : TrackType::instrument;
    const auto track = edit::addTrack(p, options);
    if (!track) return track.error();
    bool plays = clip.type == ClipType::audio;
    for (const auto& d : owner->devices) {
        const auto* spec = findDeviceSpec(d->type);
        if (spec == nullptr || (spec->kind == DeviceKind::audioEffect && !d->enabled)) continue;
        plays |= spec->kind == DeviceKind::instrument;
        Device copy = *d;
        copy.id = p.makeId<DeviceId>();
        p.editTrack(*track)->devices.emplace_back(std::move(copy));
    }
    if (!plays) {
        Device stand = builtin("poly", "Electric Piano");
        stand.id = p.makeId<DeviceId>();
        auto& chain = p.editTrack(*track)->devices;
        const auto firstEffect = std::find_if(chain.begin(), chain.end(), [](const Cow<Device>& d) { const auto* s = findDeviceSpec(d->type); return s != nullptr && s->kind == DeviceKind::audioEffect; });
        chain.insert(firstEffect, Cow<Device>(std::move(stand)));
        out.note = chinese ? "用内置电钢琴代替插件" : "With a built-in piano instead of the plug-in";
    }
    if (const auto placedClip = edit::placeClip(p, *track, std::move(clip)); !placedClip) return placedClip.error();
    return out;
}

Result<Phrase> phraseOfMidiFile(const juce::File& file, bool chinese) {
    juce::MemoryBlock bytes;
    if (!file.loadFileAsData(bytes)) return makeError("not_found", chinese ? "读不了这个文件。" : "This file cannot be read.");
    const auto midi = midiFileFromBytes({static_cast<const char*>(bytes.getData()), bytes.getSize()});
    if (!midi) return midi.error();
    Phrase out;
    out.project = Project::createEmpty();
    MidiImport options;
    options.markers = false;
    options.chinese = chinese;
    options.devices = soundFor;
    if (const auto tracks = addMidiFile(out.project, *midi, options); !tracks) return tracks.error();
    const Tick end = out.project.contentEnd();
    if (end > kLongestFile)
        for (auto& t : out.project.tracks) {
            const TrackId id = t->id;
            if (auto r = edit::makeRoom(out.project, id, kLongestFile, end); !r) return r.error();
        }
    out.note = chinese ? "用内置音色播放" : "With built-in sounds";
    return out;
}

Phrase loopInTempo(const juce::File& file, const SampleFacts& facts, const Project& song, Tick at) {
    Phrase out;
    out.project = emptySong(song, at);
    out.project.tempo.front().bpm = TempoMap(song).bpmAt(static_cast<double>(at));
    out.tailSeconds = 0.0;
    Media media;
    media.id = out.project.makeId<MediaId>();
    media.name = fromJuce(file.getFileNameWithoutExtension());
    media.file = fromJuce(file.getFullPathName());
    media.sampleRate = facts.sampleRate;
    media.channels = std::min(2, facts.channels);
    media.frames = static_cast<std::int64_t>(std::llround(facts.seconds * facts.sampleRate));
    media.bpm = facts.bpm;
    out.project.media.push_back(media);
    edit::NewTrack options;
    options.type = TrackType::audio;
    const auto track = edit::addTrack(out.project, options);
    if (!track) return out;
    edit::NewAudioClip clip;
    clip.media = media.id;
    clip.stretch = StretchMode::stretch;
    clip.bpm = facts.bpm;
    (void)edit::addAudioClip(out.project, *track, clip);
    return out;
}

}  // namespace bitlody::ui::browser
