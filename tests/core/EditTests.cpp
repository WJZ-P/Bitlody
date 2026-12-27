#include "core/Automation.h"
#include "core/Document.h"
#include "core/Edit.h"
#include "core/Music.h"
#include "core/ProjectJson.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::edit;
using Catch::Approx;

// Shared with DiffTests.cpp.
namespace bitlody::testing {
Project sampleSong();
std::string problemsIn(const Project& project);
Result<void> randomEdit(Project& project, std::mt19937& random);
}  // namespace bitlody::testing

using namespace bitlody::testing;

namespace {

Tick beats(double b) { return beatsToTicks(b); }

Note note(int pitch, double start, double length, int velocity = 100) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.velocity = static_cast<std::uint8_t>(velocity);
    n.start = beats(start);
    n.length = beats(length);
    return n;
}

DeviceRole roleOf(const Device& d) { return d.type == "arp" ? DeviceRole::noteEffect : d.type == "synth" ? DeviceRole::instrument : DeviceRole::audioEffect; }

Device device(const std::string& type) {
    Device d;
    d.type = d.name = type;
    d.params["amount"] = 0.5;
    return d;
}

// Cutoff from 20 to 20000 Hz, logarithmic: a scale where plain and normalised values differ a lot.
ValueScale hertz() {
    return {[](double v) { return std::log(v / 20.0) / std::log(1000.0); }, [](double n) { return 20.0 * std::pow(1000.0, n); }};
}
ValueScale scaleOf(const Device*, const std::string& param) { return param == "cutoff" ? hertz() : ValueScale{}; }

std::string json(const Project& p, bool withNextId = true) {
    Json j = projectToJson(p);
    if (!withNextId) j.erase("nextId");
    return j.dump();
}

template <class T>
T must(Result<T> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
    return std::move(*r);
}
void must(Result<void> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
}

// "start-length" of every clip on a track, in beats.
std::string clipsOn(const Project& p, TrackId track) {
    std::string s;
    for (const auto& c : p.findTrack(track)->clips) s += (s.empty() ? "" : " ") + c->id.str() + ":" + beatsText(c->start) + "+" + beatsText(c->length);
    return s;
}

using Heard = std::vector<std::tuple<int, double, double>>;
// What a track plays: pitch, song position and length in beats, by time.
Heard heardOn(const Project& p, TrackId track) {
    Heard out;
    for (const auto& c : p.findTrack(track)->clips)
        if (!c->muted) visitClipNotes(*c, [&](const Note& n, Tick s, Tick l) { if (!n.muted) out.emplace_back(n.pitch, ticksToBeats(s), ticksToBeats(l)); });
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::tie(std::get<1>(a), std::get<0>(a)) < std::tie(std::get<1>(b), std::get<0>(b)); });
    return out;
}

// A song with one instrument track ("Lead") and one audio track ("Vox"), and a 10 s file with 120 BPM.
struct Small {
    Project p = Project::createEmpty();
    TrackId lead, vox;
    MediaId file;
    Small() {
        lead = must(addTrack(p, {TrackType::instrument, "Lead"}));
        vox = must(addTrack(p, {TrackType::audio, "Vox"}));
        file = p.makeId<MediaId>();
        Media m;
        m.id = file;
        m.name = "take";
        m.file = "take.wav";
        m.sampleRate = 48000.0;
        m.frames = 480000;
        p.media.push_back(m);
    }
    ClipId midi(double start, double length, std::vector<Note> notes = {}) {
        const ClipId id = must(addMidiClip(p, lead, beats(start), beats(length)));
        if (!notes.empty()) must(editNotes(p, id, [&](MidiContent& m) { return addNotes(m, notes); }));
        return id;
    }
    ClipId audio(double start, double length = 0.0, StretchMode mode = StretchMode::off, double offset = 0.0) {
        NewAudioClip o;
        o.media = file;
        o.start = beats(start);
        o.length = beats(length);
        o.stretch = mode;
        o.bpm = mode == StretchMode::off ? 0.0 : 120.0;
        o.offsetSeconds = offset;
        return must(addAudioClip(p, vox, o));
    }
    const Clip& clip(ClipId id) const { return *p.findClip(id); }
};

}  // namespace

// ------------------------------------------------------------------------------------- test support
namespace bitlody::testing {

Project sampleSong() {
    Project p = Project::createEmpty();
    p.name = "Sample";
    const TrackId group = must(addTrack(p, {TrackType::group, "Band"}));
    const TrackId lead = must(addTrack(p, {TrackType::instrument, "Lead", -1, group}));
    const TrackId bass = must(addTrack(p, {TrackType::instrument, "Bass", -1, group}));
    const TrackId vox = must(addTrack(p, {TrackType::audio, "Vox"}));
    const TrackId reverb = must(addTrack(p, {TrackType::fxReturn, "Reverb"}));
    must(setSend(p, lead, {reverb, -12.0, false, true}));

    Media m;
    m.id = p.makeId<MediaId>();
    m.name = "loop";
    m.file = "loop.wav";
    m.frames = 48000 * 8;
    m.bpm = 120.0;
    p.media.push_back(m);

    for (const TrackId t : {lead, bass}) {
        must(addDevice(p, t, device("synth"), roleOf));
        must(addDevice(p, t, device("filter"), roleOf));
        const ClipId clip = must(addMidiClip(p, t, 0, beats(4), "Riff"));
        must(editNotes(p, clip, [](MidiContent& c) {
            c.controls.push_back({0, 1, 64});
            return addNotes(c, {note(60, 0, 1), note(64, 1, 1), note(67, 2, 0.5), note(60, 3, 1)});
        }));
        must(copyClips(p, {{clip, {}, beats(8)}}, true));
    }
    NewAudioClip audio;
    audio.media = m.id;
    must(addAudioClip(p, vox, audio));
    audio.start = beats(20);
    audio.stretch = StretchMode::off;
    must(addAudioClip(p, vox, audio));

    const Device& filter = *p.findTrack(lead)->devices.back();
    const LaneId cutoff = must(ensureLane(p, lead, {filter.id, "cutoff"}));
    must(replacePoints(p, cutoff, 0, beats(16), {{0, 200.0, 0.5}, {beats(6), 8000.0}, {beats(12), 500.0, 0.0, true}, {beats(16), 1000.0}}, hertz()));
    must(addPoint(p, must(ensureLane(p, lead, {{}, "volume"})), {beats(2), -6.0}));
    must(setTempo(p, beats(8), 90.0, true));
    must(setTempo(p, beats(16), 140.0));
    must(setMeter(p, beats(16), 3, 4));
    must(addMarker(p, 0, "Intro", beats(8)));
    must(addMarker(p, beats(8), "Drop"));
    p.midiMap.push_back({"Launchkey", 1, 74, lead, {filter.id, "cutoff"}, 0.2, 0.9});
    p.midiMap.push_back({"", 0, 7, bass, {{}, "volume"}});
    p.midiMap.push_back({"", 0, 91, lead, {{}, "send:" + reverb.str()}});
    p.normalise();
    return p;
}

// Empty when everything the model promises holds.
std::string problemsIn(const Project& p) {
    std::string out;
    const auto problem = [&](const std::string& text) { out += text + "; "; };

    std::set<std::uint32_t> ids;
    const auto see = [&](std::uint32_t id, const char* kind) {
        if (id == 0) problem(std::string(kind) + " without id");
        if (!ids.insert(id).second) problem(std::string(kind) + " id used twice: " + std::to_string(id));
        if (id >= p.nextId) problem(std::string(kind) + " id not below nextId");
    };
    std::unordered_map<std::uint32_t, const void*> links;
    std::set<const void*> contents;
    std::set<TrackId> openGroups;
    bool returnsBegan = false;

    const auto checkTrack = [&](const Track& t) {
        see(t.id.value, "track");
        const std::string where = " on " + t.id.str();
        int instruments = 0;
        DeviceRole last = DeviceRole::noteEffect;
        for (const auto& d : t.devices) {
            see(d->id.value, "device");
            if (roleOf(*d) < last) problem("device order" + where);
            last = roleOf(*d);
            instruments += last == DeviceRole::instrument;
        }
        if (instruments > 1) problem("two instruments" + where);
        Tick free = 0;
        for (const auto& c : t.clips) {
            see(c->id.value, "clip");
            if (c->start < free) problem("clip " + c->id.str() + " overlaps or is out of order" + where);
            if (c->length < 1) problem("clip without length" + where);
            free = c->end();
            if (t.type != (c->type == ClipType::midi ? TrackType::instrument : TrackType::audio)) problem("clip on the wrong track" + where);
            if (c->offset < 0 || c->audio.offsetSeconds < 0.0) problem("negative offset" + where);
            if (c->audio.fadeIn < 0 || c->audio.fadeOut < 0 || c->audio.fadeIn + c->audio.fadeOut > c->length) problem("fades too long" + where);
            if (c->type == ClipType::audio && !p.findMedia(c->audio.media)) problem("missing media" + where);
            if (c->linkGroup != 0) {
                const auto [it, isNew] = links.emplace(c->linkGroup, c->midi.id());
                if (!isNew && it->second != c->midi.id()) problem("linked clips differ" + where);
            }
            if (!contents.insert(c->midi.id()).second) {
                if (c->linkGroup == 0 && !c->midi->notes.empty()) problem("unlinked clips share notes" + where);
                continue;
            }
            const auto& notes = c->midi->notes;
            if (!std::is_sorted(notes.begin(), notes.end(), noteOrder)) problem("notes out of order" + where);
            for (const auto& n : notes) {
                see(n.id.value, "note");
                if (n.start < 0 || n.length < 1 || n.pitch > 127 || n.velocity < 1 || n.velocity > 127 || n.chance > 100) problem("bad note" + where);
            }
        }
        const auto hasTarget = [&](const ParamRef& target) {
            if (target.device) return std::any_of(t.devices.begin(), t.devices.end(), [&](const auto& d) { return d->id == target.device; });
            return target.param.rfind("send:", 0) != 0 || std::any_of(t.sends.begin(), t.sends.end(), [&](const auto& s) { return target.param == "send:" + s.target.str(); });
        };
        std::set<std::pair<DeviceId, std::string>> automated;
        for (const auto& l : t.automation) {
            see(l->id.value, "lane");
            if (!automated.emplace(l->target.device, l->target.param).second) problem("two lanes for one parameter" + where);
            if (!std::is_sorted(l->points.begin(), l->points.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; })) problem("points out of order" + where);
            for (const auto& q : l->points)
                if (q.pos < 0 || !std::isfinite(q.value) || std::abs(q.curve) > 1.0) problem("bad point" + where);
            if (!hasTarget(l->target)) problem("automation without target" + where);
        }
        for (const auto& m : p.midiMap)
            if (m.track == t.id && !hasTarget(m.target)) problem("MIDI mapping without target" + where);
    };
    for (const auto& t : p.tracks) {
        checkTrack(*t);
        // Groups come before their members, and a group that was left is not entered again.
        while (!openGroups.empty() && t->parent && openGroups.count(t->parent) == 0) { problem("track order at " + t->id.str()); break; }
        std::set<TrackId> chain;
        for (TrackId g = t->parent; g; g = p.findTrack(g)->parent) {
            if (p.findTrack(g) == nullptr || p.findTrack(g)->type != TrackType::group) { problem("bad parent of " + t->id.str()); break; }
            if (!chain.insert(g).second) { problem("groups inside each other"); break; }
            if (openGroups.count(g) == 0) problem("track order at " + t->id.str());
        }
        openGroups = chain;
        if (t->type == TrackType::group) openGroups.insert(t->id);
        if (t->type == TrackType::fxReturn) returnsBegan = true;
        else if (returnsBegan) problem("track behind the returns");
        for (const auto& s : t->sends)
            if (!p.findTrack(s.target) || p.findTrack(s.target)->type != TrackType::fxReturn) problem("send to nowhere");
    }
    checkTrack(*p.master);
    for (const auto& t : p.tracks)
        for (const auto& s : t->sends)
            if (t->type == TrackType::fxReturn && !canSendTo(p, t->id, s.target)) problem("feedback loop through " + t->id.str());
    for (const auto& m : p.midiMap)
        if (!p.findTrack(m.track)) problem("MIDI mapping without track");
    for (const auto& m : p.markers) see(m.id.value, "marker");
    for (const auto& m : p.media) see(m.id.value, "media");

    Project normal = p;
    normal.normalise();
    if (projectToJson(normal) != projectToJson(p)) problem("normalise() still changes something");
    return out;
}

// One random operation with random, often nonsensical arguments.
Result<void> randomEdit(Project& p, std::mt19937& random) {
    const auto below = [&](int n) { return n <= 0 ? 0 : static_cast<int>(random() % static_cast<unsigned>(n)); };
    const auto chance = [&](int percent) { return below(100) < percent; };
    const auto time = [&](int most) { return static_cast<Tick>(below(most * 4)) * kTicks16th + (chance(20) ? below(200) : 0); };
    const auto track = [&]() -> TrackId { return chance(2) || p.tracks.empty() ? TrackId(9999) : p.tracks[static_cast<std::size_t>(below(static_cast<int>(p.tracks.size())))]->id; };
    const auto trackOf = [&](TrackType type) {
        std::vector<TrackId> all;
        for (const auto& t : p.tracks)
            if (t->type == type) all.push_back(t->id);
        return all.empty() || chance(3) ? track() : all[static_cast<std::size_t>(below(static_cast<int>(all.size())))];
    };
    const auto tracks = [&] {
        std::vector<TrackId> out;
        for (int i = 0, n = 1 + below(3); i < n; ++i) out.push_back(track());
        return out;
    };
    const auto clip = [&]() -> ClipId {
        std::vector<ClipId> all;
        for (const auto& t : p.tracks)
            for (const auto& c : t->clips) all.push_back(c->id);
        return all.empty() || chance(2) ? ClipId(9999) : all[static_cast<std::size_t>(below(static_cast<int>(all.size())))];
    };
    const auto clips = [&] {
        std::set<ClipId> out;
        for (int i = 0, n = 1 + below(4); i < n; ++i) out.insert(clip());
        return std::vector<ClipId>(out.begin(), out.end());
    };
    const auto deviceId = [&]() -> DeviceId {
        std::vector<DeviceId> all;
        for (const auto& t : p.tracks)
            for (const auto& d : t->devices) all.push_back(d->id);
        return all.empty() || chance(2) ? DeviceId(9999) : all[static_cast<std::size_t>(below(static_cast<int>(all.size())))];
    };
    const auto lane = [&]() -> LaneId {
        std::vector<LaneId> all;
        for (const auto& t : p.tracks)
            for (const auto& l : t->automation) all.push_back(l->id);
        return all.empty() || chance(2) ? LaneId(9999) : all[static_cast<std::size_t>(below(static_cast<int>(all.size())))];
    };
    const auto drop = [](const auto& r) -> Result<void> { return r ? Result<void>() : Result<void>(r.error()); };
    const auto notes = [&](auto&& fn) -> Result<void> {
        const ClipId id = clip();
        NoteIds which;
        if (const Clip* c = p.findClip(id); c && !chance(30))
            for (const auto& n : c->midi->notes)
                if (chance(50)) which.push_back(n.id);
        return editNotes(p, id, [&](MidiContent& m) -> Result<void> {
            if (m.notes.size() > 400) m.notes.resize(100);      // keeps chopping from growing without end
            return drop(fn(m, which));
        });
    };

    switch (below(62)) {
        case 0: return drop(addTrack(p, {static_cast<TrackType>(below(5)), "", below(12) - 1, chance(40) ? trackOf(TrackType::group) : TrackId{}}));
        case 1: return p.tracks.size() < 6 ? Result<void>() : removeTracks(p, {track()}, chance(50) ? GroupMembers::keep : GroupMembers::remove);
        case 2: case 3: return moveTracks(p, tracks(), below(14) - 1, chance(50) ? trackOf(TrackType::group) : TrackId{});
        case 4: return p.tracks.size() > 14 ? removeTracks(p, tracks()) : drop(duplicateTracks(p, tracks()));
        case 5: return drop(groupTracks(p, tracks()));
        case 6: return setSend(p, track(), {trackOf(TrackType::fxReturn), below(30) - 20.0, chance(50), chance(50)});
        case 7: return removeSend(p, track(), trackOf(TrackType::fxReturn));
        case 8: case 9: return drop(addMidiClip(p, trackOf(TrackType::instrument), time(40), time(8), "New"));
        case 10: {
            NewAudioClip o;
            o.media = p.media.front().id;
            o.start = time(40);
            o.length = chance(50) ? 0 : time(8);
            o.offsetSeconds = below(10);
            if (chance(70)) o.stretch = static_cast<StretchMode>(below(3));
            return drop(addAudioClip(p, trackOf(TrackType::audio), o));
        }
        case 11: case 12: case 13: case 14: {
            const auto targets = shiftedTargets(p, clips(), time(20) - beats(10), chance(30) ? below(5) - 2 : 0);
            if (!targets) return targets.error();
            return chance(50) ? moveClips(p, *targets) : drop(copyClips(p, *targets, chance(50)));
        }
        case 15: return removeClips(p, {clip()});
        case 16: case 17: {
            const Clip* c = p.findClip(clip());
            return c ? drop(splitClip(p, c->id, c->start + time(6))) : Result<void>();
        }
        case 18: case 19: case 20: {
            const Clip* c = p.findClip(clip());
            const Edge edge = chance(50) ? Edge::start : Edge::end;
            return c ? drop(resizeClip(p, c->id, edge, (edge == Edge::start ? c->start : c->end()) + time(8) - beats(4))) : Result<void>();
        }
        case 21: return setClipLoop(p, clip(), chance(70), chance(50) ? time(4) : 0);
        case 22: return drop(joinClips(p, clips()));
        case 23: return makeUnique(p, clips());
        case 24: case 25: {
            ClipChanges c;
            if (chance(30)) c.name = "Renamed";
            if (chance(20)) c.muted = chance(50);
            if (chance(50)) {
                if (chance(50)) c.stretch = static_cast<StretchMode>(below(3));
                if (chance(50)) c.bpm = 60.0 + below(100);
                if (chance(50)) c.reversed = chance(50);
                if (chance(50)) c.fadeIn = time(4);
                if (chance(50)) c.fadeOut = time(4);
                if (chance(50)) c.gainDb = below(40) - 30.0;
            }
            return setClips(p, {clip()}, c);
        }
        case 26: return makeRoom(p, track(), time(40), time(40));
        case 27: case 28: return notes([&](MidiContent& m, const NoteIds&) { return addNotes(m, {note(below(140), below(16) * 0.5, 0.5, below(140))}); });
        case 29: return notes([&](MidiContent& m, const NoteIds& w) { return removeNotes(m, w); });
        case 30: return notes([&](MidiContent& m, const NoteIds& w) { return moveNotes(m, w, {time(8) - beats(4), below(60) - 30}); });
        case 31: return notes([&](MidiContent& m, const NoteIds& w) { return resizeNotes(m, w, chance(50) ? Edge::start : Edge::end, time(4) - beats(2)); });
        case 32: return notes([&](MidiContent& m, const NoteIds& w) { return rampVelocity(m, w, below(200) - 20, below(200) - 20); });
        case 33: return notes([&](MidiContent& m, const NoteIds& w) { Quantize q; q.grid = 60 << below(4); q.triplets = chance(30); q.strength = below(5) / 4.0; q.swing = below(3) / 2.0; q.end = chance(50); q.start = chance(80); q.origin = below(500) - 250; return quantizeNotes(m, w, q); });
        case 34: return notes([&](MidiContent& m, const NoteIds& w) { return humanizeNotes(m, w, {40, 20, 0.3, static_cast<std::uint32_t>(random())}); });
        case 35: return notes([&](MidiContent& m, const NoteIds& w) { return transposeInScale(m, w, below(80) - 40, {below(12), chance(95) ? "minor" : "nonsense"}); });
        case 36: return notes([&](MidiContent& m, const NoteIds& w) { return snapNotesToScale(m, w, {below(12), "major_pentatonic"}); });
        case 37: return notes([&](MidiContent& m, const NoteIds& w) { return legatoNotes(m, w, below(100) - 50); });
        case 38: return notes([&](MidiContent& m, const NoteIds& w) { return strumNotes(m, w, below(100) - 50); });
        case 39: return notes([&](MidiContent& m, const NoteIds& w) { return stretchNotes(m, w, below(5) / 2.0); });
        case 40: return notes([&](MidiContent& m, const NoteIds& w) { return reverseNotes(m, w); });
        case 41: return notes([&](MidiContent& m, const NoteIds& w) { return invertNotes(m, w); });
        case 42: return notes([&](MidiContent& m, const NoteIds& w) { return chopNotes(m, w, below(5)); });
        case 43: return notes([&](MidiContent& m, const NoteIds& w) { return glueNotes(m, w, below(400)); });
        case 44: return notes([&](MidiContent& m, const NoteIds& w) { return removeOverlaps(m, w); });
        case 45: return notes([&](MidiContent& m, const NoteIds& w) { return cropNotes(m, w, time(3), time(16)); });
        case 46: { static const char* const types[] = {"arp", "synth", "filter", "delay"}; return drop(addDevice(p, track(), device(types[below(4)]), roleOf, below(6) - 1)); }
        case 47: return removeDevice(p, deviceId());
        case 48: return moveDevice(p, deviceId(), roleOf, chance(50) ? TrackId{} : track(), below(6) - 1);
        case 49: return drop(duplicateDevice(p, deviceId(), roleOf, chance(50) ? TrackId{} : track()));
        case 50: {
            const DeviceId d = deviceId();
            const Track* owner = nullptr;
            static_cast<void>(p.findDevice(d, &owner));
            const auto id = owner && chance(70) ? ensureLane(p, owner->id, {d, "cutoff"}) : ensureLane(p, track(), {{}, chance(50) ? "pan" : "volume"});
            if (!id) return id.error();
            return drop(addPoint(p, *id, {time(30), 100.0 + below(500), below(3) - 1.0, chance(20)}));
        }
        case 51: {
            const AutomationLane* l = p.findLane(lane());
            if (!l) return {};
            const Tick a = time(30), b = a + time(10);
            const auto scale = scaleOf(nullptr, l->target.param);
            switch (below(5)) {
                case 0: return removeLane(p, l->id);
                case 1: return replacePoints(p, l->id, a, b, {{a, 300.0 + below(100)}, {(a + b) / 2, 5000.0, 0.5}}, scale);
                case 2: return drop(movePoints(p, l->id, {below(4), below(4)}, time(10) - beats(5), below(20) / 10.0 - 1.0, scale));
                case 3: return removePoints(p, l->id, {below(4)});
                default: return drop(chance(50) ? addPointOnCurve(p, l->id, a, scale) : simplifyPoints(p, l->id, 0.05, scale));
            }
        }
        case 52: return chance(60) ? setTempo(p, time(30), 40.0 + below(200), chance(30)) : chance(50) ? removeTempo(p, p.tempo.back().pos) : moveTempo(p, p.tempo.back().pos, time(30));
        case 53: return chance(60) ? drop(setMeter(p, time(30), 1 + below(9), 4 << below(3))) : removeMeter(p, p.meters.back().pos);
        case 54: return p.markers.size() < 8 ? drop(addMarker(p, time(30), "M", chance(50) ? time(8) : 0)) : removeMarkers(p, {p.markers.front().id});
        case 55: case 56: {
            // What the mixer and the inspector set directly.
            Track* t = p.editTrack(chance(10) ? p.master->id : track());
            if (!t) return makeError("not_found", "no track");
            if (chance(40)) t->volumeDb = below(30) - 20.0;
            if (chance(30)) t->pan = below(21) / 10.0 - 1.0;
            if (chance(20)) t->mute = chance(50);
            if (chance(20)) t->name = "Name " + std::to_string(below(100));
            if (chance(20)) t->color = below(16);
            if (chance(10)) t->locked = chance(50);
            return {};
        }
        case 57: {
            const DeviceId d = deviceId();
            if (auto r = setDeviceParams(p, d, {{chance(50) ? "amount" : "cutoff", below(100) / 100.0}}); !r) return r;
            if (chance(30)) p.editDevice(d)->enabled = chance(50);
            if (chance(30)) p.editDevice(d)->state.edit()[chance(50) ? "wave" : "mode"] = below(8);
            return {};
        }
        case 58: {
            const DeviceId d = deviceId();
            const Track* owner = nullptr;
            if (!p.findDevice(d, &owner)) return makeError("not_found", "no device");
            p.midiMap.push_back({"", 0, below(128), owner->id, {d, chance(50) ? "amount" : "cutoff"}, below(5) / 10.0, 1.0});
            return {};
        }
        case 59: {
            if (chance(50)) p.key = {below(12), chance(50) ? "minor" : "dorian"};
            else p.swing = below(10) / 10.0;
            return {};
        }
        case 60: return notes([&](MidiContent& m, const NoteIds&) { return replaceControls(m, 1 + below(2), time(3), time(3) + beats(4), {{beats(3), 1, below(128)}}); });
        default: {
            const Tick a = time(24), length = time(8) + 1;
            if (p.contentEnd() > beats(80) || chance(40)) return deleteTime(p, a, a + length, scaleOf);
            return chance(50) ? insertTime(p, a, length, scaleOf) : duplicateTime(p, a, a + length, 1 + below(2), scaleOf);
        }
    }
}

}  // namespace bitlody::testing

// ------------------------------------------------------------------------------------------ tracks
TEST_CASE("edit: new tracks get names, colours and a sensible place") {
    Project p = Project::createEmpty();
    const TrackId a = must(addTrack(p, {}));
    const TrackId r = must(addTrack(p, {TrackType::fxReturn}));
    const TrackId b = must(addTrack(p, {TrackType::instrument}));
    CHECK(p.findTrack(a)->name == "Instrument 1");
    CHECK(p.findTrack(b)->name == "Instrument 2");
    CHECK(p.findTrack(r)->name == "Return 1");
    CHECK(p.trackIndex(r) == 2);                    // returns stay last
    CHECK(p.findTrack(a)->color == 0);
    CHECK(p.findTrack(b)->color == 2);              // 0 and 1 are in use

    const TrackId first = must(addTrack(p, {TrackType::audio, "Vox", 0}));
    CHECK(p.trackIndex(first) == 0);
    p.editTrack(b)->name = "Bass";
    CHECK(defaultTrackName(p, TrackType::instrument) == "Instrument 3");
    CHECK(defaultTrackName(p, TrackType::audio, true) == "音频 2");
    p.editTrack(b)->name = "Instrument 3";
    CHECK(defaultTrackName(p, TrackType::instrument) == "Instrument 4");

    for (int i = 0; i < 20; ++i) must(addTrack(p, {}));
    for (const auto& t : p.tracks) CHECK(t->color < 15);

    CHECK(addTrack(p, {TrackType::master}).error().code == "invalid_params");
    CHECK(addTrack(p, {TrackType::audio, "", -1, a}).error().code == "wrong_type");
    CHECK(addTrack(p, {TrackType::audio, "", -1, TrackId(999)}).error().code == "not_found");
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: groups stay together in the track list") {
    Project p = Project::createEmpty();
    const TrackId a = must(addTrack(p, {TrackType::instrument, "A"})), b = must(addTrack(p, {TrackType::instrument, "B"}));
    const TrackId c = must(addTrack(p, {TrackType::instrument, "C"})), d = must(addTrack(p, {TrackType::instrument, "D"}));
    const TrackId r = must(addTrack(p, {TrackType::fxReturn, "R"}));
    const auto order = [&] {
        std::string s;
        for (const auto& t : p.tracks) s += t->name + (t->parent ? "(" + p.findTrack(t->parent)->name + ") " : " ");
        return s;
    };
    const TrackId g = must(groupTracks(p, {c, a}, "G"));
    CHECK(order() == "G A(G) C(G) B D R ");
    CHECK(p.findTrack(g)->type == TrackType::group);

    must(moveTracks(p, {b}, 2, g));                 // in front of C
    CHECK(order() == "G A(G) B(G) C(G) D R ");
    must(moveTracks(p, {g}, -1));                   // the group takes its members along, but stays before the returns
    CHECK(order() == "D G A(G) B(G) C(G) R ");
    must(moveTracks(p, {d, a}, 5, {}));             // out of the group, keeping their order
    CHECK(order() == "G B(G) C(G) D A R ");
    must(moveTracks(p, {a}, 1));                    // an index inside of a group it does not belong to: behind it
    CHECK(order() == "G B(G) C(G) A D R ");

    const TrackId outer = must(groupTracks(p, {g, a}, "O"));
    CHECK(order() == "O G(O) B(G) C(G) A(O) D R ");
    const TrackId inner = must(groupTracks(p, {b}, "I"));
    CHECK(p.findTrack(inner)->parent == g);
    CHECK(moveTracks(p, {g}, 0, inner).error().code == "not_possible");
    CHECK(moveTracks(p, {r}, 0, outer).error().code == "not_possible");
    CHECK(groupTracks(p, {r, a}).error().code == "not_possible");
    CHECK(moveTracks(p, {p.master->id}, 0).error().code == "wrong_type");

    must(removeTracks(p, {g}, GroupMembers::keep));
    CHECK(order() == "O I(O) B(I) C(O) A(O) D R ");
    must(removeTracks(p, {outer}));
    CHECK(order() == "D R ");
    CHECK(removeTracks(p, {}).error().code == "invalid_params");
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: removing a track removes what refers to it") {
    Project p = Project::createEmpty();
    const TrackId a = must(addTrack(p, {TrackType::instrument, "A"})), kick = must(addTrack(p, {TrackType::instrument, "Kick"}));
    const TrackId r = must(addTrack(p, {TrackType::fxReturn, "R"})), r2 = must(addTrack(p, {TrackType::fxReturn, "R2"}));
    must(setSend(p, a, {r, -6.0}));
    must(setSend(p, a, {r2, -9.0}));
    must(ensureLane(p, a, {{}, "send:" + r.str()}));
    must(ensureLane(p, a, {{}, "send:" + r2.str()}));
    Device comp = device("compressor");
    comp.state = Cow<Json>(Json{{"sidechain", kick.str()}, {"other", 1}});
    const DeviceId d = must(addDevice(p, a, comp, roleOf));
    for (const auto& target : {ParamRef{{}, "send:" + r.str()}, ParamRef{{}, "send:" + r2.str()}, ParamRef{d, "ratio"}, ParamRef{{}, "pan"}}) p.midiMap.push_back({"", 0, 20, a, target});
    p.midiMap.push_back({"", 0, 21, kick, {{}, "volume"}});

    must(removeTracks(p, {r, kick}));
    REQUIRE(p.midiMap.size() == 3);
    CHECK(p.midiMap[0].target.param == "send:" + r2.str());
    const Track& t = *p.findTrack(a);
    REQUIRE(t.sends.size() == 1);
    CHECK(t.sends[0].target == r2);
    REQUIRE(t.automation.size() == 1);
    CHECK(t.automation[0]->target.param == "send:" + r2.str());
    CHECK_FALSE(p.findDevice(d)->state->contains("sidechain"));
    CHECK(p.findDevice(d)->state->contains("other"));
}

TEST_CASE("edit: duplicated tracks are independent and refer to each other") {
    Project p = Project::createEmpty();
    const TrackId g = must(addTrack(p, {TrackType::group, "Drums"}));
    const TrackId kick = must(addTrack(p, {TrackType::instrument, "Kick 2", -1, g})), bass = must(addTrack(p, {TrackType::instrument, "Bass", -1, g}));
    const TrackId other = must(addTrack(p, {TrackType::instrument, "Other"})), r = must(addTrack(p, {TrackType::fxReturn, "R"}));
    must(setSend(p, bass, {r, -6.0}));
    const DeviceId filter = must(addDevice(p, bass, device("filter"), roleOf));
    Device comp = device("compressor");
    comp.state = Cow<Json>(Json{{"sidechain", kick.str()}});
    must(addDevice(p, bass, comp, roleOf));
    must(addPoint(p, must(ensureLane(p, bass, {filter, "cutoff"})), {0, 500.0}));
    must(ensureLane(p, bass, {{}, "send:" + r.str()}));
    const ClipId clip = must(addMidiClip(p, bass, 0, beats(4)));
    must(editNotes(p, clip, [](MidiContent& m) { return addNotes(m, {note(36, 0, 1)}); }));
    must(copyClips(p, {{clip, {}, beats(4)}, {clip, other, beats(4)}}, true));
    p.editTrack(bass)->armed = true;

    const auto copies = must(duplicateTracks(p, {g, bass}));          // bass is part of the group: copied once
    REQUIRE(copies.size() == 1);
    CHECK(problemsIn(p) == "");
    REQUIRE(p.tracks.size() == 8);
    CHECK(p.trackIndex(copies[0]) == 3);
    const Track& g2 = *p.tracks[3];
    const Track& kick2 = *p.tracks[4];
    const Track& bass2 = *p.tracks[5];
    CHECK(g2.name == "Drums 2");
    CHECK(kick2.name == "Kick 2");
    CHECK(kick2.parent == g2.id);
    CHECK(bass2.sends[0].target == r);                                 // the return was not copied
    CHECK_FALSE(bass2.armed);
    CHECK(bass2.automation[0]->target.device == bass2.devices[0]->id);
    CHECK(bass2.automation[1]->target.param == "send:" + r.str());
    CHECK((*bass2.devices[1]->state)["sidechain"] == kick2.id.str());

    // Linked clips: linked in the copy, but not with the original.
    REQUIRE(bass2.clips.size() == 2);
    CHECK(bass2.clips[0]->midi.same(bass2.clips[1]->midi));
    CHECK(bass2.clips[0]->linkGroup != p.findClip(clip)->linkGroup);
    must(editNotes(p, bass2.clips[0]->id, [](MidiContent& m) { return transposeNotes(m, {}, 12); }));
    CHECK(p.findClip(clip)->midi->notes[0].pitch == 36);

    // A clip whose partners were not copied stands alone; a copied return is used by the copied track.
    const auto two = must(duplicateTracks(p, {other, r}));
    CHECK(p.findTrack(two[0])->clips[0]->linkGroup == 0);
    must(setSend(p, other, {r, -3.0}));
    must(ensureLane(p, other, {{}, "send:" + r.str()}));
    const auto three = must(duplicateTracks(p, {other, r}));
    CHECK(p.findTrack(three[0])->sends[0].target == three[1]);
    CHECK(p.findTrack(three[0])->automation[0]->target.param == "send:" + three[1].str());
    CHECK(p.findTrack(two[0])->name == "Other 2");
    CHECK(p.findTrack(three[0])->name == "Other 3");
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: neighbouring tracks are duplicated as a block") {
    Project p = Project::createEmpty();
    const TrackId a = must(addTrack(p, {TrackType::instrument, "A"})), b = must(addTrack(p, {TrackType::instrument, "B"}));
    must(addTrack(p, {TrackType::instrument, "Kick 808"}));
    must(duplicateTracks(p, {b, a}));
    std::string order;
    for (const auto& t : p.tracks) order += t->name + ", ";
    CHECK(order == "A, B, A 2, B 2, Kick 808, ");
    must(duplicateTracks(p, {p.tracks[4]->id}));
    CHECK(p.tracks[5]->name == "Kick 808 2");
}

TEST_CASE("edit: sends") {
    Project p = Project::createEmpty();
    const TrackId a = must(addTrack(p, {TrackType::instrument, "A"})), r = must(addTrack(p, {TrackType::fxReturn, "R"})), r2 = must(addTrack(p, {TrackType::fxReturn, "R2"}));
    must(setSend(p, a, {r, 99.0}));
    CHECK(p.findTrack(a)->sends[0].levelDb == 12.0);
    must(setSend(p, a, {r, -6.0, true, false}));
    REQUIRE(p.findTrack(a)->sends.size() == 1);
    CHECK(p.findTrack(a)->sends[0].preFader);
    CHECK(setSend(p, a, {a, 0.0}).error().code == "wrong_type");
    CHECK(setSend(p, p.master->id, {r, 0.0}).error().code == "wrong_type");
    must(setSend(p, r, {r2, 0.0}));
    CHECK(setSend(p, r2, {r, 0.0}).error().code == "not_possible");   // feedback
    CHECK(setSend(p, r, {r, 0.0}).error().code == "not_possible");
    CHECK(canSendTo(p, a, r));
    CHECK(canSendTo(p, r, r2));                                       // it is there already
    CHECK_FALSE(canSendTo(p, r2, r));
    CHECK_FALSE(canSendTo(p, a, a));
    CHECK_FALSE(canSendTo(p, p.master->id, r));
    must(ensureLane(p, a, {{}, "send:" + r.str()}));
    CHECK(ensureLane(p, a, {{}, "send:" + r2.str()}).error().code == "not_found");
    must(removeSend(p, a, r));
    CHECK(p.findTrack(a)->sends.empty());
    CHECK(p.findTrack(a)->automation.empty());
    CHECK(removeSend(p, a, r).error().code == "not_found");
}

// ------------------------------------------------------------------------------------------- clips
TEST_CASE("edit: the clip placed last wins") {
    Small s;
    const ClipId under = s.midi(0, 8, {note(60, 0, 1), note(62, 3, 2), note(64, 6, 1)});
    const ClipId top = s.midi(2, 2);
    // Split in two: the left part keeps the id, the right part starts at beat 4 with its content in place.
    REQUIRE(s.p.findTrack(s.lead)->clips.size() == 3);
    CHECK(s.clip(under).length == beats(2));
    const Clip& right = *s.p.findTrack(s.lead)->clips[2];
    CHECK(right.start == beats(4));
    CHECK(right.offset == beats(4));
    CHECK(heardOn(s.p, s.lead) == Heard{{60, 0, 1}, {64, 6, 1}});
    CHECK(problemsIn(s.p) == "");

    s.midi(1, 2);                                   // trims both neighbours
    CHECK(s.clip(under).length == beats(1));
    CHECK(s.clip(top).start == beats(3));
    CHECK(s.clip(top).length == beats(1));
    CHECK(s.clip(top).offset == beats(1));
    s.midi(0, 8);                                   // removes everything
    CHECK(s.p.findTrack(s.lead)->clips.size() == 1);
    CHECK(addMidiClip(s.p, s.vox, 0, beats(1)).error().code == "wrong_type");
    CHECK(addMidiClip(s.p, s.lead, -1, beats(1)).error().code == "out_of_range");
    CHECK(addMidiClip(s.p, s.lead, 0, 0).error().code == "invalid_params");
    CHECK(addMidiClip(s.p, s.lead, kMaxPosition, 1).error().code == "out_of_range");
}

TEST_CASE("edit: moving and copying clips") {
    Small s;
    const TrackId second = must(addTrack(s.p, {TrackType::instrument, "Second", 1}));
    const ClipId a = s.midi(4, 4, {note(60, 0, 1)}), b = s.midi(8, 4, {note(62, 0, 1)}), c = s.midi(12, 4);
    // Moving neighbours together does not make them cut each other.
    must(moveClips(s.p, must(shiftedTargets(s.p, {a, b}, beats(2)))));
    CHECK(clipsOn(s.p, s.lead) == a.str() + ":6+4 " + b.str() + ":10+4 " + c.str() + ":14+2");
    // Limited as a whole at the start of the song.
    const auto targets = must(shiftedTargets(s.p, {b, a}, -beats(100), 1));
    CHECK(targets[0].start == beats(4));
    CHECK(targets[1].start == 0);
    CHECK(targets[0].track == second);
    must(moveClips(s.p, targets));
    CHECK(clipsOn(s.p, second) == a.str() + ":0+4 " + b.str() + ":4+4");
    CHECK(shiftedTargets(s.p, {a}, 0, 1).error().code == "wrong_type");     // the audio track
    CHECK(shiftedTargets(s.p, {a}, 0, 9).error().code == "out_of_range");
    CHECK(moveClips(s.p, {{a, {}, 0}, {a, {}, beats(1)}}).error().code == "invalid_params");
    CHECK(moveClips(s.p, {{a, s.vox, 0}}).error().code == "wrong_type");
    CHECK(moveClips(s.p, {{ClipId(777), {}, 0}}).error().code == "not_found");

    const auto copies = must(copyClips(s.p, {{a, {}, beats(8)}, {a, s.lead, 0}}));
    CHECK(copies.size() == 2);
    CHECK(s.clip(copies[0]).linkGroup == 0);
    CHECK(s.clip(copies[0]).midi->notes[0].id != s.clip(a).midi->notes[0].id);
    must(editNotes(s.p, a, [](MidiContent& m) { return transposeNotes(m, {}, 5); }));
    CHECK(s.clip(copies[0]).midi->notes[0].pitch == 60);

    const auto linked = must(copyClips(s.p, {{a, {}, beats(20)}, {a, {}, beats(24)}}, true));
    CHECK(isLinked(s.p, s.clip(a)));
    must(editNotes(s.p, linked[1], [](MidiContent& m) { return transposeNotes(m, {}, 1); }));
    CHECK(s.clip(a).midi->notes[0].pitch == 66);
    CHECK(s.clip(linked[0]).midi.same(s.clip(a).midi));
    must(makeUnique(s.p, {linked[0]}));
    must(editNotes(s.p, linked[0], [](MidiContent& m) { return transposeNotes(m, {}, 1); }));
    CHECK(s.clip(a).midi->notes[0].pitch == 66);
    CHECK_FALSE(isLinked(s.p, s.clip(linked[0])));
    CHECK(problemsIn(s.p) == "");
    must(removeClips(s.p, {a, linked[1]}));
    CHECK(s.p.findClip(a) == nullptr);
    CHECK(removeClips(s.p, {a}).error().code == "not_found");
}

TEST_CASE("edit: splitting and resizing MIDI clips keeps the notes in place") {
    Small s;
    const ClipId id = s.midi(4, 8, {note(60, 0, 1), note(62, 2, 3), note(64, 4, 1), note(65, 7, 1)});
    const Heard before = heardOn(s.p, s.lead);
    const ClipId right = must(splitClip(s.p, id, beats(8)));
    CHECK(s.clip(id).length == beats(4));
    CHECK(s.clip(right).start == beats(8));
    CHECK(heardOn(s.p, s.lead) == Heard{{60, 4, 1}, {62, 6, 2}, {64, 8, 1}, {65, 11, 1}});   // the long note ends at the cut
    CHECK(splitClip(s.p, id, beats(4)).error().code == "out_of_range");
    CHECK(splitClip(s.p, id, beats(8)).error().code == "out_of_range");
    must(removeClips(s.p, {right}));
    CHECK(must(resizeClip(s.p, id, Edge::end, beats(12))) == beats(12));
    CHECK(heardOn(s.p, s.lead) == before);          // nothing was lost

    CHECK(must(resizeClip(s.p, id, Edge::start, beats(6))) == beats(6));
    CHECK(s.clip(id).offset == beats(2));
    CHECK(heardOn(s.p, s.lead) == Heard{{62, 6, 3}, {64, 8, 1}, {65, 11, 1}});
    CHECK(must(resizeClip(s.p, id, Edge::start, 0)) == beats(4));                              // the content begins here
    CHECK(heardOn(s.p, s.lead) == before);
    CHECK(must(resizeClip(s.p, id, Edge::start, beats(50))) == beats(12) - kShortest);
    CHECK(s.clip(id).length == kShortest);
    CHECK(must(resizeClip(s.p, id, Edge::end, 0)) == s.clip(id).start + kShortest);

    const ClipId next = s.midi(20, 4);
    must(resizeClip(s.p, id, Edge::end, beats(22)));   // pushes into the next clip and wins
    CHECK(s.clip(next).start == beats(22));
    CHECK(s.clip(next).offset == beats(2));
    CHECK(problemsIn(s.p) == "");
}

TEST_CASE("edit: loops survive cutting and can be written out") {
    Small s;
    const ClipId id = s.midi(4, 2, {note(60, 0, 0.5), note(62, 1.5, 2)});
    must(setClipLoop(s.p, id, true));
    CHECK(s.clip(id).loopLength == beats(2));
    must(resizeClip(s.p, id, Edge::end, beats(11)));
    const Heard looped{{60, 4, 0.5}, {62, 5.5, 0.5}, {60, 6, 0.5}, {62, 7.5, 0.5}, {60, 8, 0.5}, {62, 9.5, 0.5}, {60, 10, 0.5}};
    CHECK(heardOn(s.p, s.lead) == looped);
    const ClipId right = must(splitClip(s.p, id, beats(7)));
    CHECK(s.clip(right).offset == beats(1));
    CHECK(heardOn(s.p, s.lead) == looped);
    must(resizeClip(s.p, id, Edge::start, beats(1)));      // loops have no beginning
    CHECK(s.clip(id).start == beats(1));
    CHECK(heardOn(s.p, s.lead).size() == looped.size() + 3);
    must(resizeClip(s.p, id, Edge::start, beats(4)));
    CHECK(heardOn(s.p, s.lead) == looped);

    const ClipId joined = must(joinClips(s.p, {right, id}));
    CHECK(joined == id);
    CHECK(s.p.findTrack(s.lead)->clips.size() == 1);
    CHECK_FALSE(s.clip(id).loop);
    CHECK(s.clip(id).midi->notes.size() == 7);
    CHECK(heardOn(s.p, s.lead) == looped);
    CHECK(problemsIn(s.p) == "");

    // Without a loop only the first pass is left; switched on again it remembers its length.
    const ClipId other = s.midi(20, 8, {note(60, 0, 1)});
    must(setClipLoop(s.p, other, true, beats(2)));
    must(setClipLoop(s.p, other, false));
    must(setClipLoop(s.p, other, true));
    CHECK(s.clip(other).loopLength == beats(2));
    const ClipId audio = s.audio(0, 4);
    must(setClipLoop(s.p, audio, true));
    CHECK(s.clip(audio).loopLength == beats(4));
    CHECK(s.clip(audio).loop);
}

TEST_CASE("edit: looping a trimmed clip repeats what is visible") {
    Small s;
    const ClipId id = s.midi(0, 8, {note(60, 0, 1), note(61, 3.5, 2), note(62, 4, 1), note(64, 6, 4)});
    const ClipId right = must(splitClip(s.p, id, beats(4)));
    must(setClipLoop(s.p, right, true));
    CHECK(s.clip(right).offset == 0);
    CHECK(s.clip(right).loopLength == beats(4));
    must(resizeClip(s.p, right, Edge::end, beats(12)));
    CHECK(heardOn(s.p, s.lead) == Heard{{60, 0, 1}, {61, 3.5, 0.5}, {62, 4, 1}, {64, 6, 2}, {62, 8, 1}, {64, 10, 2}});
    CHECK(problemsIn(s.p) == "");

    // A linked clip must not change its partners: there the whole content loops.
    const ClipId a = s.midi(20, 8, {note(60, 0, 1), note(62, 4, 1)});
    const ClipId b = must(splitClip(s.p, must(copyClips(s.p, {{a, {}, beats(40)}}, true))[0], beats(44)));
    must(setClipLoop(s.p, b, true));
    CHECK(s.clip(b).loopLength == beats(8));
    CHECK(s.clip(b).midi.same(s.clip(a).midi));
}

TEST_CASE("edit: joining clips") {
    Small s;
    const ClipId a = s.midi(0, 2, {note(60, 0, 4)}), b = s.midi(4, 2, {note(62, 1, 1)}), c = s.midi(8, 2, {note(64, 0, 1)});
    CHECK(joinClips(s.p, {a, c}).error().code == "not_possible");           // b lies between them
    CHECK(joinClips(s.p, {a, s.audio(0, 1)}).error().code == "wrong_type");
    ClipChanges mute;
    mute.muted = true;
    must(setClips(s.p, {b}, mute));
    const Heard before = heardOn(s.p, s.lead);
    const NoteId kept = s.clip(a).midi->notes[0].id;
    CHECK(must(joinClips(s.p, {c, b, a})) == a);
    CHECK(s.clip(a).length == beats(10));
    CHECK(heardOn(s.p, s.lead) == before);
    REQUIRE(s.clip(a).midi->notes.size() == 3);
    CHECK(s.clip(a).midi->notes[0].id == kept);
    CHECK(s.clip(a).midi->notes[1].muted);

    // The notes of a linked clip stay with its partner.
    const ClipId d = s.midi(20, 2, {note(60, 0, 1)});
    const ClipId e = must(copyClips(s.p, {{d, {}, beats(22)}}, true))[0];
    must(joinClips(s.p, {d}));
    CHECK(s.clip(d).linkGroup == 0);
    CHECK(s.clip(d).midi->notes[0].id != s.clip(e).midi->notes[0].id);
    CHECK(problemsIn(s.p) == "");
}

namespace {

using Values = std::vector<std::pair<double, int>>;     // song position in beats, value

Values valuesOf(const std::vector<ControlPoint>& controls, int kind) {
    Values out;
    for (const auto& c : controls)
        if (c.kind == kind) out.emplace_back(ticksToBeats(c.pos), c.value);
    return out;
}

std::vector<const Clip*> clipList(const Project& p, TrackId track) {
    std::vector<const Clip*> out;
    for (const auto& c : p.findTrack(track)->clips) out.push_back(&*c);
    return out;
}

// What a controller stands at while clips play, straight from the rule: the last value in the content of the clip
// that began last, or neutral.
int valueAt(const std::vector<const Clip*>& clips, int kind, Tick at) {
    const Clip* clip = nullptr;
    for (const Clip* c : clips)
        if (c->start <= at) clip = c;
    if (!clip || (at >= clip->end() && isPedal(kind))) return neutralValue(kind);
    Tick content = clip->offset + std::min(at, clip->end() - 1) - clip->start;
    if (clip->loop) content %= clip->loopLength;
    int value = neutralValue(kind);
    for (const auto& c : clip->midi->controls)
        if (c.kind == kind && c.pos <= content) value = c.value;
    return value;
}

}  // namespace

TEST_CASE("edit: controller data follows the window and the loop of a clip") {
    Clip c;
    c.start = beats(8);
    c.length = beats(5);
    c.offset = beats(1.5);
    c.loop = true;
    c.loopLength = beats(2);
    c.midi.edit().controls = {{0, 1, 10}, {beats(1), 1, 20}, {beats(1), 64, 127}, {beats(3), 1, 30}};
    CHECK(valuesOf(playedControls({&c}), 1) == Values{{8, 20}, {8.5, 10}, {9.5, 20}, {10.5, 10}, {11.5, 20}, {12.5, 10}});
    CHECK(valuesOf(playedControls({&c}), 64) == Values{{8, 127}, {8.5, 0}, {9.5, 127}, {10.5, 0}, {11.5, 127}, {12.5, 0}});
    c.loop = false;
    CHECK(valuesOf(playedControls({&c}), 1) == Values{{8, 20}, {9.5, 30}});
    CHECK(valuesOf(playedControls({&c}), 64) == Values{{8, 127}, {13, 0}});

    // Nothing remains for the next clip, and its own first value counts at once.
    Clip next;
    next.start = beats(16);
    next.midi.edit().controls = {{beats(1), 11, 50}, {beats(2), 11, 50}};
    CHECK(valuesOf(playedControls({&c, &next}), 1) == Values{{8, 20}, {9.5, 30}, {16, 0}});
    CHECK(valuesOf(playedControls({&c, &next}), 11) == Values{{17, 50}});
    next.midi.edit().controls = {{0, 1, 30}};
    CHECK(valuesOf(playedControls({&c, &next}), 1) == Values{{8, 20}, {9.5, 30}});

    // Registered parameters: only as they are written, and in this order.
    const std::vector<std::pair<int, int>> range{{101, 0}, {100, 0}, {6, 12}, {101, 127}, {100, 127}};
    next.midi.edit().controls.clear();
    for (const auto& [kind, value] : range) next.midi.edit().controls.push_back({beats(1), kind, value});
    const auto kinds = [&] {
        std::vector<std::pair<int, int>> out;
        for (const auto& k : playedControls({&next, &c}))
            if (isParameterMessage(k.kind)) out.emplace_back(k.kind, k.value);
        return out;
    };
    CHECK(kinds() == range);
    next.offset = beats(2);
    CHECK(kinds() == range);
    CHECK(playedControls({}).empty());
}

TEST_CASE("edit: joining and writing out loops keeps the controllers as they were heard") {
    const auto seed = GENERATE(range(1u, 41u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    const auto below = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    Small s;
    std::vector<ClipId> ids;
    Tick at = below(500);
    for (int i = 0; i < 3; ++i) {
        const ClipId id = s.midi(ticksToBeats(at), 1.0 + below(8), {note(60, 0, 1)});
        must(editNotes(s.p, id, [&](MidiContent& m) {
            for (int k = below(12); k > 0; --k) m.controls.push_back({below(4000), std::vector<int>{1, 7, 64, ControlPoint::pitchBend}[random() % 4], below(4) * 40});
            return Result<void>();
        }));
        Clip& c = *s.p.editClip(id);
        c.offset = below(2000);
        c.loop = below(2) == 0;
        c.loopLength = 100 + below(3000);
        c.muted = below(5) == 0;
        ids.push_back(id);
        at = c.end() + (below(2) == 0 ? 0 : below(3000));
    }
    const Project before = s.p;
    std::vector<const Clip*> heard = clipList(before, s.lead);
    if (std::any_of(heard.begin(), heard.end(), [](const Clip* c) { return !c->muted; }))
        heard.erase(std::remove_if(heard.begin(), heard.end(), [](const Clip* c) { return c->muted; }), heard.end());
    must(joinClips(s.p, ids));
    CHECK(problemsIn(s.p) == "");
    const auto joined = clipList(s.p, s.lead);
    REQUIRE(joined.size() == 1);
    const auto played = playedControls(heard);
    for (const int kind : {1, 7, 64, ControlPoint::pitchBend})
        for (Tick t = joined[0]->start; t < joined[0]->end() + 100; t += 7) {
            const int expected = valueAt(heard, kind, t);
            int sent = neutralValue(kind);
            for (const auto& c : played)
                if (c.kind == kind && c.pos <= t) sent = c.value;
            if (sent != expected) FAIL("controller " << kind << " is sent as " << sent << " at " << t << " instead of " << expected);
            if (valueAt(joined, kind, t) != expected) FAIL("controller " << kind << " at " << t << ": " << valueAt(joined, kind, t) << " instead of " << expected);
        }
}

TEST_CASE("edit: audio clips get their natural length") {
    Small s;                                        // 10 s of audio, song at 120 BPM
    CHECK(s.clip(s.audio(0)).length == beats(20));
    CHECK(s.clip(s.audio(0, 0, StretchMode::off, 4.0)).length == beats(12));
    CHECK(s.clip(s.audio(0, 0, StretchMode::stretch)).length == beats(20));
    must(setTempo(s.p, 0, 60.0));
    CHECK(s.clip(s.audio(0)).length == beats(10));                               // half as many beats in the same time
    CHECK(s.clip(s.audio(0, 0, StretchMode::repitch)).length == beats(20));      // follows the song

    must(setTempo(s.p, beats(4), 120.0));           // 4 s at 60, then 6 s at 120
    CHECK(s.clip(s.audio(0)).length == beats(16));

    s.p.media[0].bpm = 100.0;
    NewAudioClip o;
    o.media = s.file;
    const ClipId loop = must(addAudioClip(s.p, s.vox, o));
    CHECK(s.clip(loop).audio.stretch == StretchMode::stretch);
    CHECK(s.clip(loop).audio.bpm == 100.0);
    CHECK(s.clip(loop).length == beats(10.0 * 100.0 / 60.0));
    CHECK(s.clip(loop).name == "take");
    s.p.media[0].bpm = 0.0;
    o.stretch = StretchMode::stretch;
    CHECK(addAudioClip(s.p, s.vox, o).error().code == "invalid_params");         // no tempo
    o.stretch = StretchMode::off;
    o.offsetSeconds = 10.0;
    CHECK(addAudioClip(s.p, s.vox, o).error().code == "out_of_range");           // nothing left
    CHECK(addAudioClip(s.p, s.lead, o).error().code == "wrong_type");
    o.media = MediaId(999);
    CHECK(addAudioClip(s.p, s.vox, o).error().code == "not_found");
}

TEST_CASE("edit: resizing and splitting audio takes tempo and stretching into account") {
    Small s;
    must(setTempo(s.p, 0, 60.0));
    must(setTempo(s.p, beats(4), 120.0));
    const ClipId plain = s.audio(2, 8, StretchMode::off, 5.0);
    must(resizeClip(s.p, plain, Edge::start, beats(6)));             // 2 beats at 60 (2 s) + 2 beats at 120 (1 s)
    CHECK(s.clip(plain).audio.offsetSeconds == Approx(8.0));
    must(resizeClip(s.p, plain, Edge::start, beats(3)));
    CHECK(s.clip(plain).audio.offsetSeconds == Approx(6.0));
    // Pulled out as far as the file goes: 5 s before beat 2 would be before the song, so shift it first.
    must(moveClips(s.p, {{plain, {}, beats(20)}}));
    CHECK(s.clip(plain).audio.offsetSeconds == Approx(6.0));
    const Tick reached = must(resizeClip(s.p, plain, Edge::start, 0));
    CHECK(reached == beats(8));                                      // 6 s at 120 BPM = 12 beats
    CHECK(s.clip(plain).audio.offsetSeconds == Approx(0.0).margin(1e-9));

    s.p.tracks[1].edit().clips.clear();
    const ClipId stretched = s.audio(2, 8, StretchMode::stretch, 5.0);   // the file has 120 BPM: 0.5 s per beat, whatever the song does
    must(resizeClip(s.p, stretched, Edge::start, beats(6)));
    CHECK(s.clip(stretched).audio.offsetSeconds == Approx(7.0));
    const ClipId right = must(splitClip(s.p, stretched, beats(8)));
    CHECK(s.clip(right).audio.offsetSeconds == Approx(8.0));
    CHECK(s.clip(stretched).audio.offsetSeconds == Approx(7.0));
    CHECK(problemsIn(s.p) == "");
}

TEST_CASE("edit: reversed audio plays backwards from its offset") {
    Small s;                                        // 120 BPM: 0.5 s per beat
    const ClipId id = s.audio(20, 8, StretchMode::off, 2.0);     // hears 2 s .. 6 s
    ClipChanges reverse;
    reverse.reversed = true;
    must(setClips(s.p, {id}, reverse));
    CHECK(s.clip(id).audio.offsetSeconds == Approx(6.0));        // the same part, from its end
    must(resizeClip(s.p, id, Edge::start, beats(22)));
    CHECK(s.clip(id).audio.offsetSeconds == Approx(5.0));
    CHECK(must(resizeClip(s.p, id, Edge::start, 0)) == beats(12));       // up to the end of the file (10 s)
    CHECK(s.clip(id).audio.offsetSeconds == Approx(10.0));
    must(resizeClip(s.p, id, Edge::start, beats(20)));
    const ClipId right = must(splitClip(s.p, id, beats(24)));
    CHECK(s.clip(right).audio.offsetSeconds == Approx(4.0));
    must(removeClips(s.p, {right}));
    must(resizeClip(s.p, id, Edge::end, beats(28)));
    reverse.reversed = false;
    must(setClips(s.p, {id}, reverse));
    CHECK(s.clip(id).audio.offsetSeconds == Approx(2.0));

    AudioContent backwards;
    backwards.offsetSeconds = 3.0;
    backwards.reversed = true;
    CHECK(naturalLength(TempoMap(s.p), s.p.media[0], backwards, 0) == beats(6));
}

TEST_CASE("edit: fades are cut with the clip and never overlap") {
    Small s;
    const ClipId id = s.audio(0, 8);
    ClipChanges c;
    c.fadeIn = beats(3);
    c.fadeOut = beats(2);
    must(setClips(s.p, {id}, c));
    const ClipId right = must(splitClip(s.p, id, beats(2)));
    CHECK(s.clip(id).audio.fadeIn == beats(2));
    CHECK(s.clip(id).audio.fadeOut == 0);
    CHECK(s.clip(right).audio.fadeIn == beats(1));       // still reaches full level at beat 3
    CHECK(s.clip(right).audio.fadeOut == beats(2));
    ClipChanges longer;
    longer.fadeOut = beats(99);
    must(setClips(s.p, {right}, longer));
    CHECK(s.clip(right).audio.fadeOut == beats(5));      // up to the fade in
    must(resizeClip(s.p, right, Edge::end, beats(4)));
    CHECK(s.clip(right).audio.fadeIn + s.clip(right).audio.fadeOut == beats(2));
}

TEST_CASE("edit: changing the speed of an audio clip keeps what is heard") {
    Small s;
    const ClipId id = s.audio(0, 8);                // 4 s at 120 BPM
    ClipChanges c;
    c.stretch = StretchMode::stretch;
    CHECK(setClips(s.p, {id}, c).error().code == "invalid_params");
    c.bpm = 90.0;                                   // 4 s of a 90 BPM file are 6 beats
    must(setClips(s.p, {id}, c));
    CHECK(s.clip(id).length == beats(6));
    c = {};
    c.stretch = StretchMode::off;
    must(setClips(s.p, {id}, c));
    CHECK(s.clip(id).length == beats(8));

    s.audio(8, 2);                                  // a neighbour is not cut by a longer clip
    c = {};
    c.stretch = StretchMode::repitch;
    c.bpm = 180.0;
    must(setClips(s.p, {id}, c));
    CHECK(s.clip(id).length == beats(8));
    c = {};
    c.gainDb = 100.0;
    c.semitones = -99.0;
    must(setClips(s.p, {id}, c));
    CHECK(s.clip(id).audio.gainDb == 24.0);
    CHECK(s.clip(id).audio.semitones == -24.0);
    CHECK(setClips(s.p, {s.midi(0, 1)}, c).error().code == "wrong_type");
    c.gainDb = std::nan("");
    CHECK(setClips(s.p, {id}, c).error().code == "invalid_params");
}

TEST_CASE("edit: unstretched audio keeps its duration under another tempo") {
    Small s;
    const ClipId a = s.audio(0, 8), b = s.audio(8, 8), c = s.audio(40, 4, StretchMode::stretch);
    must(setTempo(s.p, 0, 60.0));                   // 4 s are 4 beats now
    CHECK(s.clip(a).length == beats(4));
    CHECK(s.clip(b).length == beats(4));
    CHECK(s.clip(b).start == beats(8));
    CHECK(s.clip(c).length == beats(4));            // musical length
    must(setTempo(s.p, 0, 240.0));                  // 4 s would be 16 beats: ends at the next clip
    CHECK(s.clip(a).length == beats(8));
    CHECK(s.clip(b).length == beats(16));
    must(setTempo(s.p, beats(100), 120.0));
    must(moveClips(s.p, {{b, {}, beats(100)}}));    // moved to a slower part of the song
    CHECK(s.clip(b).length == beats(8));
    must(removeTempo(s.p, beats(100)));
    CHECK(s.clip(b).length == beats(16));
}

TEST_CASE("edit: placing a ready-made clip") {
    Small s;
    Clip c;
    c.start = beats(2);
    c.length = beats(4);
    c.linkGroup = 5;
    c.midi.edit().notes = {note(64, 2, 1), note(60, 0, 1, 127)};
    c.midi.edit().notes[0].id = NoteId(1);          // from somewhere else
    const ClipId id = must(placeClip(s.p, s.lead, c));
    CHECK(s.clip(id).midi->notes[0].pitch == 60);
    CHECK(s.clip(id).linkGroup == 0);
    CHECK(problemsIn(s.p) == "");
    must(makeRoom(s.p, s.lead, beats(3), beats(4), {id}));
    CHECK(s.clip(id).length == beats(4));
    must(makeRoom(s.p, s.lead, beats(3), beats(4)));
    CHECK(s.p.findTrack(s.lead)->clips.size() == 2);
    c.type = ClipType::audio;
    CHECK(placeClip(s.p, s.vox, c).error().code == "not_found");   // no media
}

// ------------------------------------------------------------------------------------------- notes
namespace {

// Content from "pitch start length" triples; ids are 1, 2, 3...
MidiContent content(std::initializer_list<Note> notes) {
    MidiContent m;
    std::uint32_t id = 0;
    for (Note n : notes) {
        n.id = NoteId(++id);
        m.notes.push_back(n);
    }
    std::sort(m.notes.begin(), m.notes.end(), noteOrder);
    return m;
}

// "60@0+1" for pitch 60 at beat 0 with length 1.
std::string text(const MidiContent& m) {
    std::string s;
    for (const auto& n : m.notes) s += (s.empty() ? "" : " ") + std::to_string(n.pitch) + "@" + beatsText(n.start) + "+" + beatsText(n.length);
    return s;
}

std::vector<int> velocities(const MidiContent& m) {
    std::vector<int> v;
    for (const auto& n : m.notes) v.push_back(n.velocity);
    return v;
}

const Key kCMajor{0, "major"};

}  // namespace

TEST_CASE("edit: notes are added with checks and new ids") {
    Small s;
    const ClipId id = s.midi(0, 4, {note(64, 2, 1), note(60, 0, 1)});
    CHECK(text(*s.clip(id).midi) == "60@0+1 64@2+1");
    CHECK(s.clip(id).midi->notes[0].id);
    const auto add = [&](Note n) { return editNotes(s.p, id, [&](MidiContent& m) { return addNotes(m, {n}); }); };
    CHECK(add(note(128, 0, 1)).error().code == "out_of_range");
    CHECK(add(note(60, -1, 1)).error().code == "out_of_range");
    CHECK(add(note(60, 0, 0)).error().code == "out_of_range");
    Note known = note(60, 3, 1, 200);
    known.id = s.clip(id).midi->notes[0].id;
    CHECK(add(known).error().code == "invalid_params");
    known.id = s.p.makeId<NoteId>();
    must(add(known));
    CHECK(s.clip(id).midi->notes[2].id == known.id);
    CHECK(s.clip(id).midi->notes[2].velocity == 127);
    CHECK(editNotes(s.p, ClipId(999), [](MidiContent& m) { return removeNotes(m, {}); }).error().code == "not_found");
    CHECK(editNotes(s.p, s.audio(0, 1), [](MidiContent& m) { return removeNotes(m, {}); }).error().code == "wrong_type");
}

TEST_CASE("edit: a failed note operation changes nothing") {
    Small s;
    const ClipId id = s.midi(0, 4, {note(60, 0, 1)});
    const std::string before = json(s.p);
    CHECK(editNotes(s.p, id, [](MidiContent& m) -> Result<void> {
        must(transposeNotes(m, {}, 3));
        return moveNotes(m, {NoteId(999)}, {1, 1}) ? Result<void>() : makeError("nope", "no");
    }).error().code == "nope");
    CHECK(json(s.p) == before);
}

TEST_CASE("edit: moving notes keeps the selection together") {
    auto m = content({note(60, 1, 1), note(64, 2, 1), note(120, 3, 1)});
    auto moved = must(moveNotes(m, {}, {-beats(5), 24}));
    CHECK(moved.ticks == -beats(1));
    CHECK(moved.semitones == 7);
    CHECK(text(m) == "67@0+1 71@1+1 127@2+1");
    CHECK(must(transposeNotes(m, {NoteId(1), NoteId(2)}, -100)) == -67);
    CHECK(text(m) == "0@0+1 4@1+1 127@2+1");
    CHECK(moveNotes(m, {NoteId(9)}, {1, 0}).error().code == "not_found");
    MidiContent empty;
    CHECK(must(transposeNotes(empty, {}, 5)) == 5);
}

TEST_CASE("edit: resizing notes") {
    auto m = content({note(60, 1, 1), note(64, 2, 0.5)});
    must(resizeNotes(m, {}, Edge::end, beats(0.5)));
    CHECK(text(m) == "60@1+1.5 64@2+1");
    must(resizeNotes(m, {NoteId(1)}, Edge::start, -beats(5)));
    CHECK(text(m) == "60@0+2.5 64@2+1");
    must(resizeNotes(m, {}, Edge::end, -beats(2)));
    CHECK(m.notes[0].length == beats(0.5));
    CHECK(m.notes[1].length == kShortest);
    must(resizeNotes(m, {NoteId(1)}, Edge::start, beats(5)));
    CHECK(m.notes[0].start == beats(0.5) - kShortest);
    must(setNoteLength(m, {}, 7));
    must(resizeNotes(m, {}, Edge::end, -1));        // shorter than kShortest already: stays
    CHECK(m.notes[0].length == 7);
    CHECK(setNoteLength(m, {}, 0).error().code == "out_of_range");
}

TEST_CASE("edit: velocities") {
    auto m = content({note(60, 0, 1, 100), note(60, 1, 1, 50), note(60, 3, 1, 10), note(64, 4, 1, 90)});
    must(scaleVelocity(m, {}, 0.5, 20));
    CHECK(velocities(m) == std::vector<int>{70, 45, 25, 65});
    must(rampVelocity(m, {}, 0, 120));
    CHECK(velocities(m) == std::vector<int>{1, 30, 90, 120});
    must(rampVelocity(m, {NoteId(2)}, 77, 99));
    CHECK(m.notes[1].velocity == 77);
    must(setVelocity(m, {}, 500));
    CHECK(velocities(m) == std::vector<int>{127, 127, 127, 127});
    must(setChance(m, {NoteId(1)}, 150));
    must(setMuted(m, {NoteId(1)}, true));
    CHECK(m.notes[0].chance == 100);
    CHECK(m.notes[0].muted);
    CHECK_FALSE(m.notes[1].muted);
    CHECK(scaleVelocity(m, {}, std::nan("")).error().code == "invalid_params");
}

TEST_CASE("edit: quantizing") {
    const auto ticks = [](std::initializer_list<std::pair<Tick, Tick>> notes) {
        MidiContent m;
        std::uint32_t id = 0;
        for (const auto& [start, length] : notes) {
            Note n;
            n.id = NoteId(++id);
            n.start = start;
            n.length = length;
            m.notes.push_back(n);
        }
        return m;
    };
    const auto starts = [](const MidiContent& m) {
        std::vector<Tick> v;
        for (const auto& n : m.notes) v.push_back(n.start);
        return v;
    };
    auto m = ticks({{10, 100}, {230, 100}, {360, 100}, {601, 100}});
    must(quantizeNotes(m, {}, {}));
    CHECK(starts(m) == std::vector<Tick>{0, 240, 480, 720});         // 360 is half-way: later line
    CHECK(m.notes[0].length == 100);

    m = ticks({{10, 100}, {150, 100}, {330, 100}});
    Quantize q;
    q.triplets = true;                                                 // 160 ticks
    must(quantizeNotes(m, {}, q));
    CHECK(starts(m) == std::vector<Tick>{0, 160, 320});

    m = ticks({{40, 100}, {200, 100}});
    q = {};
    q.strength = 0.5;
    must(quantizeNotes(m, {}, q));
    CHECK(starts(m) == std::vector<Tick>{20, 220});

    m = ticks({{0, 100}, {250, 100}, {500, 100}, {730, 100}});
    q = {};
    q.swing = 1.0;                                                     // every second step half a step later
    must(quantizeNotes(m, {}, q));
    CHECK(starts(m) == std::vector<Tick>{0, 360, 480, 840});

    m = ticks({{250, 100}, {490, 200}, {700, 500}});
    q = {};
    q.start = false;
    q.end = true;
    must(quantizeNotes(m, {}, q));
    CHECK(starts(m) == std::vector<Tick>{250, 490, 700});
    CHECK(m.notes[0].end() == 480);                                    // 350 is nearer to 240, but that lies before the note
    CHECK(m.notes[1].end() == 720);
    CHECK(m.notes[2].end() == 1200);

    m = ticks({{130, 10}});
    q = {};
    q.end = true;
    must(quantizeNotes(m, {}, q));
    CHECK(m.notes[0].start == 240);
    CHECK(m.notes[0].length == 240);                                   // never empty

    m = ticks({{100, 100}});
    q = {};
    q.origin = 90 - 480;                                               // clip starts off the grid of the song
    must(quantizeNotes(m, {}, q));
    CHECK(m.notes[0].start == 90);
    q.start = false;
    CHECK(quantizeNotes(m, {}, q).error().code == "invalid_params");
    q.start = true;
    q.grid = 0;
    CHECK(quantizeNotes(m, {}, q).error().code == "invalid_params");
}

TEST_CASE("edit: humanizing is repeatable and stays within its limits") {
    MidiContent plain;
    for (int i = 0; i < 200; ++i) {
        plain.notes.push_back(note(60, i, 0.5));
        plain.notes.back().id = NoteId(static_cast<std::uint32_t>(i + 1));
    }
    auto a = plain, b = plain, c = plain, d = plain;
    must(humanizeNotes(a, {}, {20, 10, 0.2, 7}));
    must(humanizeNotes(b, {}, {20, 10, 0.2, 7}));
    must(humanizeNotes(c, {}, {20, 10, 0.2, 8}));
    must(humanizeNotes(d, {}, {20, 0, 0.0, 7}));
    CHECK(text(a) == text(b));
    CHECK(text(a) != text(c));
    double sum = 0.0;
    int differentVelocities = 0;
    for (std::size_t i = 0; i < a.notes.size(); ++i) {
        const Tick shift = a.notes[i].start - plain.notes[i].start;
        CHECK(std::abs(shift) <= 20);
        CHECK(a.notes[i].start == d.notes[i].start);                 // the amounts are independent
        CHECK(std::abs(a.notes[i].velocity - 100) <= 10);
        CHECK(a.notes[i].length >= beats(0.4));
        CHECK(a.notes[i].length <= beats(0.6));
        sum += static_cast<double>(shift);
        differentVelocities += a.notes[i].velocity != 100;
    }
    CHECK(std::abs(sum / 200.0) < 3.0);
    CHECK(differentVelocities > 150);
    // Pinned, because every platform has to give the same notes.
    std::string shifts;
    for (std::size_t i = 0; i < 6; ++i) shifts += std::to_string(a.notes[i].start - plain.notes[i].start) + "/" + std::to_string(a.notes[i].velocity) + "/" + std::to_string(a.notes[i].length) + " ";
    CHECK(shifts == "0/105/451 -4/95/486 16/104/500 8/98/458 17/95/510 1/97/496 ");
}

TEST_CASE("edit: pitch operations") {
    auto m = content({note(60, 0, 1), note(64, 1, 1), note(67, 2, 1)});
    CHECK(must(transposeInScale(m, {}, 2, kCMajor)) == 2);
    CHECK(text(m) == "64@0+1 67@1+1 71@2+1");
    CHECK(must(transposeInScale(m, {}, -9, kCMajor)) == -9);
    CHECK(text(m) == "48@0+1 52@1+1 55@2+1");
    CHECK(must(transposeInScale(m, {}, 1000, kCMajor)) == 42);         // the highest note gets to G9
    CHECK(m.notes[2].pitch == 127);
    CHECK(must(transposeInScale(m, {}, -1000, kCMajor)) == -70);
    CHECK(m.notes[0].pitch == 0);
    CHECK(transposeInScale(m, {}, 1, {0, "klingon"}).error().hint.find("dorian") != std::string::npos);

    m = content({note(61, 0, 1), note(66, 1, 1)});
    must(snapNotesToScale(m, {}, kCMajor));
    CHECK(text(m) == "60@0+1 65@1+1");
    CHECK(must(transposeInScale(m, {}, 1, {9, "minor"})) == 1);        // A minor has the same notes
    CHECK(text(m) == "62@0+1 67@1+1");

    m = content({note(60, 0, 1), note(64, 1, 1), note(72, 2, 1)});
    must(invertNotes(m, {}));
    CHECK(text(m) == "72@0+1 68@1+1 60@2+1");
    must(reverseNotes(m, {}));
    CHECK(text(m) == "60@0+1 68@1+1 72@2+1");
}

TEST_CASE("edit: legato, strumming and stretching") {
    auto m = content({note(60, 0, 0.1), note(64, 0.02, 0.1), note(62, 1, 3), note(65, 2, 0.25)});
    must(legatoNotes(m, {}));
    CHECK(text(m) == "60@0+1 64@0.02+0.98 62@1+1 65@2+0.25");         // the played chord stays a chord; the last note stays
    must(legatoNotes(m, {}, 48));
    CHECK(m.notes[2].length == beats(1) - 48);

    m = content({note(60, 0, 1), note(67, 0, 1), note(64, 0, 1), note(60, 2, 0.02)});
    must(strumNotes(m, {}, 24));
    CHECK(text(m) == "60@0+1 64@0.025+0.975 67@0.05+0.95 60@2+0.02");
    must(strumNotes(m, {}, -24));
    CHECK(text(m) == "67@0+1 64@0.025+0.975 60@0.05+0.95 60@2+0.02");

    m = content({note(60, 1, 1), note(62, 2, 1), note(64, 3, 0.5)});
    m.controls = {{beats(1), 1, 5}};
    must(stretchNotes(m, {}, 2.0));
    CHECK(text(m) == "60@2+2 62@4+2 64@6+1");
    CHECK(m.controls[0].pos == beats(2));
    must(stretchNotes(m, {NoteId(2), NoteId(3)}, 0.5));
    CHECK(text(m) == "60@2+2 62@4+1 64@5+0.5");                       // anchored at the first selected note
    CHECK(m.controls[0].pos == beats(2));
    must(stretchNotes(m, {NoteId(1)}, 3.0, beats(4)));
    CHECK(text(m) == "60@0+4 62@4+1 64@5+0.5");
    m = content({note(60, 0, 1.0 / 3), note(60, 1.0 / 3, 1.0 / 3), note(60, 2.0 / 3, 1.0 / 3)});
    must(stretchNotes(m, {}, 0.7));
    CHECK(m.notes[0].end() == m.notes[1].start);                      // rounding opens no gaps
    CHECK(m.notes[1].end() == m.notes[2].start);
    CHECK(stretchNotes(m, {}, 0.0).error().code == "out_of_range");
}

TEST_CASE("edit: chopping, gluing, overlaps and cropping") {
    auto m = content({note(60, 0, 1), note(64, 1, 1)});
    must(chopNotes(m, {NoteId(1)}, 3));
    CHECK(text(m) == "60@0+0.333 60@0.333+0.333 60@0.667+0.333 64@1+1");
    CHECK(m.notes[0].id == NoteId(1));
    CHECK_FALSE(m.notes[1].id);
    must(glueNotes(m, {}));
    CHECK(text(m) == "60@0+1 64@1+1");
    CHECK(m.notes[0].id == NoteId(1));
    CHECK(chopNotes(m, {}, 0).error().code == "out_of_range");
    auto tiny = content({note(60, 0, 1)});
    tiny.notes[0].length = 2;
    must(chopNotes(tiny, {}, 5));
    CHECK(tiny.notes.size() == 2);

    m = content({note(60, 0, 1), note(60, 1.5, 1), note(60, 4, 1), note(62, 1, 1)});
    must(glueNotes(m, {}));
    CHECK(m.notes.size() == 4);
    must(glueNotes(m, {}, beats(0.5)));
    CHECK(text(m) == "60@0+2.5 62@1+1 60@4+1");
    must(glueNotes(m, {NoteId(1), NoteId(3)}, beats(10)));
    CHECK(text(m) == "60@0+5 62@1+1");

    m = content({note(60, 0, 3), note(60, 1, 1), note(60, 1, 2), note(62, 0, 3)});
    must(removeOverlaps(m, {}));
    CHECK(text(m) == "60@0+1 62@0+3 60@1+2");

    m = content({note(60, 0, 1), note(61, 1, 2), note(62, 3, 2), note(63, 5, 1)});
    m.controls = {{0, 1, 1}, {beats(2), 1, 2}, {beats(4), 1, 3}};
    must(cropNotes(m, {}, beats(2), beats(4)));
    CHECK(text(m) == "61@2+1 62@3+1");
    CHECK(valuesOf(m.controls, 1) == Values{{2, 2}});
    CHECK(cropNotes(m, {}, 5, 5).error().code == "invalid_params");
    MidiContent end = m;
    must(cropNotes(end, {}, beats(3), beats(4)));   // what is in force at the start stays in force
    CHECK(text(end) == "62@3+1");
    CHECK(valuesOf(end.controls, 1) == Values{{3, 2}});
    must(cropNotes(end, {NoteId(3)}, beats(3), beats(3.5)));
    CHECK(text(end) == "62@3+0.5");
    CHECK(end.controls.size() == 1);
    must(removeNotes(m, {NoteId(2)}));
    CHECK(text(m) == "62@3+1");
    must(removeNotes(m, {}));
    CHECK(m.notes.empty());
}

TEST_CASE("edit: absurd amounts are limited or refused") {
    constexpr Tick most = std::numeric_limits<Tick>::max(), least = std::numeric_limits<Tick>::min();
    const Project song = sampleSong();
    const Track& lead = *song.tracks.at(1);
    REQUIRE(lead.name == "Lead");
    const ClipId clip = lead.clips.at(0)->id;
    const LaneId lane = lead.automation.at(0)->id;
    const auto notes = [&](Project& p, auto&& fn) { static_cast<void>(editNotes(p, clip, fn)); };
    const std::vector<std::function<void(Project&, Tick)>> calls{
        [&](Project& p, Tick t) { if (const auto targets = shiftedTargets(p, {clip}, t)) static_cast<void>(moveClips(p, *targets)); },
        [&](Project& p, Tick t) { static_cast<void>(moveClips(p, {{clip, {}, t}})); },
        [&](Project& p, Tick t) { static_cast<void>(resizeClip(p, clip, Edge::start, t)); },
        [&](Project& p, Tick t) { static_cast<void>(resizeClip(p, clip, Edge::end, t)); },
        [&](Project& p, Tick t) { static_cast<void>(splitClip(p, clip, t)); },
        [&](Project& p, Tick t) { static_cast<void>(setClipLoop(p, clip, true, t)); },
        [&](Project& p, Tick t) { static_cast<void>(makeRoom(p, lead.id, t, most)); },
        [&](Project& p, Tick t) { static_cast<void>(makeRoom(p, lead.id, least, t)); },
        [&](Project& p, Tick t) { static_cast<void>(insertTime(p, 0, t)); },
        [&](Project& p, Tick t) { static_cast<void>(insertTime(p, t, 1)); },
        [&](Project& p, Tick t) { static_cast<void>(deleteTime(p, beats(2), t)); },
        [&](Project& p, Tick t) { static_cast<void>(deleteTime(p, t, most)); },
        [&](Project& p, Tick t) { static_cast<void>(duplicateTime(p, 0, t, 1000)); },
        [&](Project& p, Tick t) { static_cast<void>(setTempo(p, t, 1.0e300)); },
        [&](Project& p, Tick t) { static_cast<void>(moveTempo(p, p.tempo.back().pos, t)); },
        [&](Project& p, Tick t) { static_cast<void>(setMeter(p, t, 7, 8)); },
        [&](Project& p, Tick t) { if (const auto m = addMarker(p, 0, "A", t)) static_cast<void>(setMarker(p, *m, {t, t, {}, {}})); },
        [&](Project& p, Tick t) { static_cast<void>(addPoint(p, lane, {t, 1.0})); },
        [&](Project& p, Tick t) { static_cast<void>(movePoints(p, lane, {0}, t, 1.0e300)); },
        [&](Project& p, Tick t) { static_cast<void>(replacePoints(p, lane, 0, t, {{0, 1.0}})); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return moveNotes(m, {}, {t, t > 0 ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min()}); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return resizeNotes(m, {}, Edge::start, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return resizeNotes(m, {}, Edge::end, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return setNoteLength(m, {}, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return quantizeNotes(m, {}, {t, true, 1.0, 1.0, true, true, t}); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return quantizeNotes(m, {}, {kTicks16th, false, 1.0, 0.0, true, false, t}); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return humanizeNotes(m, {}, {t, std::numeric_limits<int>::max(), 1.0e300, 1}); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return legatoNotes(m, {}, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return strumNotes(m, {}, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return stretchNotes(m, {}, 1000.0, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return glueNotes(m, {}, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return cropNotes(m, {}, t, most); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return cropNotes(m, {}, least, t); }); },
        [&](Project& p, Tick t) { notes(p, [&](MidiContent& m) { return replaceControls(m, 1, 0, t, {{0, 1, std::numeric_limits<int>::max()}}); }); },
        [&](Project& p, Tick t) { Clip c = *lead.clips.at(0); c.offset = c.loopLength = t; c.loop = true; c.audio.offsetSeconds = -1.0; static_cast<void>(placeClip(p, lead.id, c)); },
    };
    for (std::size_t i = 0; i < calls.size(); ++i)
        for (const Tick t : {least, -kMaxPosition, Tick{0}, kMaxPosition, kMaxPosition + 1, most}) {
            INFO("call " << i << " with " << t);
            Project p = song;
            calls[i](p, t);
            CHECK(problemsIn(p) == "");
        }
}

TEST_CASE("edit: controller data is replaced by kind and range") {
    MidiContent m;
    m.controls = {{0, 1, 10}, {beats(1), 1, 20}, {beats(1), 64, 127}, {beats(2), 1, 30}};
    must(replaceControls(m, 1, beats(1), beats(2), {{beats(1.5), 99, 500}}));
    REQUIRE(m.controls.size() == 4);
    CHECK(m.controls[1].kind == 64);
    CHECK(m.controls[2].kind == 1);
    CHECK(m.controls[2].value == 127);
    must(replaceControls(m, ControlPoint::pitchBend, 0, beats(1), {{0, 0, 16383}}));
    CHECK(m.controls[1].value == 16383);
    CHECK(replaceControls(m, 1, 0, beats(1), {{beats(1), 1, 1}}).error().code == "out_of_range");
    CHECK(replaceControls(m, 200, 0, beats(1), {}).error().code == "out_of_range");
}

// ----------------------------------------------------------------------------------------- devices
TEST_CASE("edit: device chains keep their order") {
    Project p = Project::createEmpty();
    const TrackId t = must(addTrack(p, {TrackType::instrument, "A"})), other = must(addTrack(p, {TrackType::instrument, "B"})), vox = must(addTrack(p, {TrackType::audio, "V"}));
    const auto chain = [&](TrackId id) {
        std::string s;
        for (const auto& d : p.findTrack(id)->devices) s += d->name + " ";
        return s;
    };
    const auto add = [&](TrackId id, const std::string& type, const std::string& name, int index = -1) {
        Device d = device(type);
        d.name = name;
        return addDevice(p, id, d, roleOf, index);
    };
    const DeviceId eq = must(add(t, "eq", "eq"));
    const DeviceId synth = must(add(t, "synth", "synth"));
    must(add(t, "delay", "delay", 0));              // asked for the front, but it is an audio effect
    must(add(t, "arp", "arp", 99));
    must(add(t, "arp", "chord", 0));
    CHECK(chain(t) == "chord arp synth delay eq ");
    must(ensureLane(p, t, {synth, "cutoff"}));
    must(ensureLane(p, t, {eq, "gain"}));
    p.midiMap.push_back({"", 0, 74, t, {synth, "cutoff"}});
    p.midiMap.push_back({"", 0, 75, t, {eq, "gain"}});

    const DeviceId organ = must(add(t, "synth", "organ"));
    CHECK(chain(t) == "chord arp organ delay eq ");
    CHECK(p.findDevice(synth) == nullptr);
    REQUIRE(p.findTrack(t)->automation.size() == 1);
    CHECK(p.findTrack(t)->automation[0]->target.device == eq);
    REQUIRE(p.midiMap.size() == 1);
    CHECK(p.midiMap[0].controller == 75);

    must(moveDevice(p, eq, roleOf, {}, 3));         // in front of the delay
    CHECK(chain(t) == "chord arp organ eq delay ");
    must(moveDevice(p, eq, roleOf, {}, -1));
    CHECK(chain(t) == "chord arp organ delay eq ");
    must(moveDevice(p, eq, roleOf, {}, 0));
    CHECK(chain(t) == "chord arp organ eq delay ");

    must(moveDevice(p, eq, roleOf, vox, 0));        // the automation goes along
    CHECK(chain(vox) == "eq ");
    CHECK(p.findTrack(t)->automation.empty());
    CHECK(p.findTrack(vox)->automation[0]->target.device == eq);
    CHECK(p.midiMap[0].track == vox);
    CHECK(moveDevice(p, organ, roleOf, vox, 0).error().code == "wrong_type");
    CHECK(add(vox, "arp", "x").error().code == "wrong_type");
    must(add(p.master->id, "limiter", "limiter"));
    CHECK(chain(p.master->id) == "limiter ");

    const DeviceId eq2 = must(duplicateDevice(p, eq, roleOf));
    CHECK(chain(vox) == "eq eq ");
    CHECK(p.findTrack(vox)->devices[1]->id == eq2);
    CHECK(p.findTrack(vox)->automation.size() == 1);
    CHECK(duplicateDevice(p, organ, roleOf).error().code == "not_possible");
    const DeviceId bell = must(add(other, "synth", "bell"));
    must(ensureLane(p, other, {bell, "cutoff"}));
    must(duplicateDevice(p, organ, roleOf, other)); // takes the place of the bell
    CHECK(chain(other) == "organ ");
    CHECK(p.findTrack(other)->automation.empty());
    must(removeDevice(p, eq));
    CHECK(p.findTrack(vox)->automation.empty());
    CHECK(p.midiMap.empty());
    CHECK(removeDevice(p, eq).error().code == "not_found");
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: chains can be put back into order") {
    Project p = Project::createEmpty();
    const TrackId t = must(addTrack(p, {})), other = must(addTrack(p, {}));
    must(addDevice(p, other, device("synth"), roleOf));
    const auto put = [&](const std::string& type, const std::string& name) {
        Device d = device(type);
        d.id = p.makeId<DeviceId>();
        d.name = name;
        p.editTrack(t)->devices.emplace_back(d);
        return d.id;
    };
    put("delay", "delay");
    const DeviceId old = put("synth", "old");
    put("eq", "eq");
    const DeviceId newer = put("synth", "new");
    put("arp", "arp");
    p.midiMap.push_back({"", 0, 1, t, {old, "x"}});
    p.midiMap.push_back({"", 0, 2, t, {newer, "x"}});
    const Project before = p;
    restoreChains(p, roleOf);
    std::string chain;
    for (const auto& d : p.findTrack(t)->devices) chain += d->name + " ";
    CHECK(chain == "arp new delay eq ");
    CHECK(p.midiMap.size() == 1);
    CHECK(p.tracks[1].same(before.tracks[1]));
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: device parameters") {
    Project p = Project::createEmpty();
    const TrackId t = must(addTrack(p, {}));
    const DeviceId d = must(addDevice(p, t, device("eq"), roleOf));
    must(setDeviceParams(p, d, {{"gain", -3.0}, {"freq", 5000.0}}));
    CHECK(p.findDevice(d)->params.at("freq") == 5000.0);
    CHECK(p.findDevice(d)->params.at("amount") == 0.5);
    CHECK(setDeviceParams(p, d, {{"gain", 1.0}, {"freq", std::nan("")}}).error().code == "invalid_params");
    CHECK(p.findDevice(d)->params.at("gain") == -3.0);
    Device plugin;
    plugin.type = "plugin";
    plugin.plugin.name = "Massive";
    const DeviceId x = must(addDevice(p, t, plugin, roleOf));
    CHECK(p.findDevice(x)->name == "Massive");
    must(setDeviceParams(p, x, {{"12", 1.5}}));
    CHECK(p.findDevice(x)->params.at("12") == 1.0);
}

// -------------------------------------------------------------------------------------- automation
namespace {

// Value of a lane as the engine computes it.
double valueAt(const std::vector<AutomationPoint>& points, double tick, const ValueScale& scale) {
    auto normal = points;
    if (scale.toNormal)
        for (auto& p : normal) p.value = scale.toNormal(p.value);
    const double v = automationAt(normal, tick, -1.0);
    return scale.fromNormal ? scale.fromNormal(v) : v;
}

const std::vector<AutomationPoint> kBumpy = {{beats(1), 200.0, 0.7}, {beats(3), 8000.0, -0.4}, {beats(5), 100.0, 0.0, true}, {beats(6), 1000.0}, {beats(6), 3000.0, 1.0}, {beats(9), 50.0}};

struct Lane {
    Project p = Project::createEmpty();
    TrackId track;
    LaneId id;
    explicit Lane(std::vector<AutomationPoint> points) {
        track = must(addTrack(p, {}));
        const DeviceId d = must(addDevice(p, track, device("filter"), roleOf));
        id = must(ensureLane(p, track, {d, "cutoff"}));
        p.editLane(id)->points = std::move(points);
    }
    const std::vector<AutomationPoint>& points() const { return p.findLane(id)->points; }
};

}  // namespace

TEST_CASE("edit: automation lanes are found or created") {
    Lane l({});
    const DeviceId d = l.p.findTrack(l.track)->devices[0]->id;
    CHECK(must(ensureLane(l.p, l.track, {d, "cutoff"})) == l.id);
    CHECK(must(ensureLane(l.p, l.track, {{}, "volume"})) != l.id);
    CHECK(ensureLane(l.p, l.track, {{}, "loudness"}).error().code == "not_found");
    const TrackId other = must(addTrack(l.p, {}));
    CHECK(ensureLane(l.p, other, {d, "cutoff"}).error().code == "not_possible");
    CHECK(ensureLane(l.p, l.track, {DeviceId(999), "cutoff"}).error().code == "not_found");
    must(removeLane(l.p, l.id));
    CHECK(removeLane(l.p, l.id).error().code == "not_found");
}

TEST_CASE("edit: automation points") {
    Lane l({});
    CHECK(must(addPoint(l.p, l.id, {beats(4), 400.0})) == 0);
    CHECK(must(addPoint(l.p, l.id, {beats(2), 200.0})) == 0);
    CHECK(must(addPoint(l.p, l.id, {beats(4), 500.0, 3.0})) == 1);
    REQUIRE(l.points().size() == 2);
    CHECK(l.points()[1].value == 500.0);
    CHECK(l.points()[1].curve == 1.0);
    CHECK(addPoint(l.p, l.id, {-1, 0.0}).error().code == "out_of_range");
    CHECK(addPoint(l.p, l.id, {0, std::nan("")}).error().code == "invalid_params");

    const LaneId volume = must(ensureLane(l.p, l.track, {{}, "volume"}));
    must(addPoint(l.p, volume, {0, 50.0}));
    CHECK(l.p.findLane(volume)->points[0].value == 12.0);      // core knows the range of the mixer

    // Moving: limited as a whole, points in the way go.
    Lane m({{beats(1), 0.2}, {beats(2), 0.6}, {beats(3), 0.9}, {beats(4), 0.1}, {beats(5), 0.5}});
    CHECK(must(movePoints(m.p, m.id, {1, 0}, beats(2.5), 0.9)) == std::vector<int>{1, 2});
    REQUIRE(m.points().size() == 4);
    CHECK(m.points()[1].pos == beats(3.5));
    CHECK(m.points()[1].value == Approx(0.6));                 // 0.6 only has 0.4 left to the top
    CHECK(m.points()[2].value == Approx(1.0));
    CHECK(must(movePoints(m.p, m.id, {3}, -beats(9), 0.0)) == std::vector<int>{0});
    CHECK(m.points()[0].pos == 0);
    CHECK(movePoints(m.p, m.id, {17}, 0, 0.0).error().code == "out_of_range");
    must(removePoints(m.p, m.id, {0, 2}));
    CHECK(m.points().size() == 2);

    // In plain units the distance depends on the scale: half of 20..20000 Hz is a factor of 31.6.
    Lane h({{0, 100.0}});
    must(movePoints(h.p, h.id, {0}, 0, 0.5, hertz()));
    CHECK(h.points()[0].value == Approx(100.0 * std::sqrt(1000.0)));
}

TEST_CASE("edit: a point put on a curve does not change it") {
    for (const auto& scale : {hertz(), ValueScale{}}) {
        Lane l(kBumpy);
        for (const Tick pos : {beats(0.5), beats(1.7), beats(2.4), beats(3.1), beats(5.5), beats(6), beats(7.3), beats(8.9), beats(20)}) {
            const int i = must(addPointOnCurve(l.p, l.id, pos, scale));
            CHECK(l.points()[static_cast<std::size_t>(i)].pos == pos);
        }
        CHECK(l.points().size() == kBumpy.size() + 8);        // one position had a point already
        for (Tick t = 0; t < beats(12); t += 37) CHECK(valueAt(l.points(), static_cast<double>(t), scale) == Approx(valueAt(kBumpy, static_cast<double>(t), scale)));
        for (const auto& p : l.points()) CHECK(std::abs(p.curve) <= 1.0);
    }
    Lane empty({});
    CHECK(addPointOnCurve(empty.p, empty.id, 0).error().code == "not_possible");
}

TEST_CASE("edit: replacing a range of automation leaves the rest alone") {
    const auto scale = hertz();
    for (const auto& [start, end] : std::vector<std::pair<double, double>>{{2, 4}, {1, 3}, {3, 5.5}, {5.2, 5.8}, {0, 2}, {6, 7}, {2, 2}}) {
        INFO("from " << start << " to " << end);
        Lane l(kBumpy);
        must(replacePoints(l.p, l.id, beats(start), beats(end), {{beats(start), 440.0}, {beats(end), 880.0}}, scale));
        for (Tick t = 0; t < beats(12); t += 37) {
            if (t >= beats(start) && t <= beats(end)) continue;
            if (t < beats(start) && start <= 1) continue;      // no points before the range
            CHECK(valueAt(l.points(), static_cast<double>(t), scale) == Approx(valueAt(kBumpy, static_cast<double>(t), scale)));
        }
        if (end > start) {
            CHECK(valueAt(l.points(), static_cast<double>(beats(start)), scale) == Approx(440.0));
            CHECK(valueAt(l.points(), static_cast<double>(beats(end)) - 0.001, scale) == Approx(880.0).epsilon(0.001));
        }
        std::map<Tick, int> perPosition;
        for (const auto& p : l.points()) CHECK(++perPosition[p.pos] <= 2);
    }
    // Nothing behind the range: the last new value stays. Nothing before it: the first one does.
    Lane l({{beats(2), 100.0}});
    must(replacePoints(l.p, l.id, beats(4), beats(8), {{beats(5), 200.0}, {beats(6), 300.0}}, scale));
    CHECK(valueAt(l.points(), static_cast<double>(beats(3.9)), scale) == Approx(100.0));
    CHECK(valueAt(l.points(), static_cast<double>(beats(4)), scale) == Approx(200.0));
    CHECK(valueAt(l.points(), static_cast<double>(beats(50)), scale) == Approx(300.0));
    must(replacePoints(l.p, l.id, 0, beats(3), {{beats(1), 777.0}}, scale));
    CHECK(valueAt(l.points(), 0.0, scale) == Approx(777.0));
    CHECK(valueAt(l.points(), static_cast<double>(beats(3.5)), scale) == Approx(100.0));
    const auto count = l.points().size();
    must(replacePoints(l.p, l.id, beats(5), beats(6), {}));
    CHECK(l.points().size() == count - 2);
    CHECK(replacePoints(l.p, l.id, beats(5), beats(6), {{0, 1.0}}).error().code == "out_of_range");
    CHECK(replacePoints(l.p, l.id, beats(5), beats(4), {}).error().code == "invalid_params");
}

TEST_CASE("edit: part of a curve") {
    const auto scale = hertz();
    for (const auto& [start, end] : std::vector<std::pair<double, double>>{{2, 4}, {0, 12}, {1, 3}, {5.5, 6}, {6, 9}, {0, 0.5}, {10, 11}}) {
        INFO("from " << start << " to " << end);
        const auto part = curvePart(kBumpy, beats(start), beats(end), scale);
        CHECK(part.front().pos == beats(start));
        CHECK(part.back().pos == beats(end));
        for (Tick t = beats(start); t < beats(end); t += 37) CHECK(valueAt(part, static_cast<double>(t), scale) == Approx(valueAt(kBumpy, static_cast<double>(t), scale)));
    }
    CHECK(curvePart(kBumpy, beats(2), beats(2), scale).size() == 1);
    CHECK(curvePart({}, 0, 10).empty());
}

TEST_CASE("edit: simplified automation stays within the tolerance") {
    const auto scale = hertz();
    std::vector<AutomationPoint> dense;
    for (int i = 0; i <= 2000; ++i) dense.push_back({i * 10, scale.fromNormal(0.5 + 0.4 * std::sin(i / 100.0))});
    for (const double tolerance : {0.05, 0.01, 0.001}) {
        const auto fewer = simplified(dense, tolerance, scale);
        CHECK(fewer.size() < dense.size() / 4);
        double worst = 0.0;
        for (const auto& p : dense) worst = std::max(worst, std::abs(scale.toNormal(p.value) - scale.toNormal(valueAt(fewer, static_cast<double>(p.pos), scale))));
        CHECK(worst <= tolerance + 1e-6);
        CHECK(worst > 0.0);
    }
    CHECK(simplified(dense, 0.05, scale).size() < 25);

    // Bends, steps and jumps are kept; superfluous steps are not.
    CHECK(simplified(kBumpy, 1.0, scale).size() == kBumpy.size());
    CHECK(simplified({{0, 0.0, 0.0, true}, {10, 0.0, 0.0, true}, {20, 1.0, 0.0, true}, {30, 1.0, 0.0, true}, {40, 0.0}}, 0.0).size() == 3);
    CHECK(simplified({{0, 0.0}, {10, 0.5}, {20, 1.0}, {30, 0.0}}, 0.0).size() == 3);

    Lane l(dense);
    const int removed = must(simplifyPoints(l.p, l.id, 0.01, scale));
    CHECK(static_cast<std::size_t>(removed) + l.points().size() == dense.size());
    CHECK(must(simplifyPoints(l.p, l.id, 0.0, scale)) == 0);
    CHECK(simplifyPoints(l.p, l.id, -1.0).error().code == "invalid_params");
}

// -------------------------------------------------------------------------------------------- song
TEST_CASE("edit: tempo and meter changes") {
    Project p = Project::createEmpty();
    must(setTempo(p, beats(8), 2000.0));
    must(setTempo(p, 0, 90.0, true));
    REQUIRE(p.tempo.size() == 2);
    CHECK(p.tempo[0].bpm == 90.0);
    CHECK(p.tempo[1].bpm == 999.0);
    must(moveTempo(p, beats(8), beats(16)));
    CHECK(p.tempo[1].pos == beats(16));
    CHECK(moveTempo(p, 0, beats(1)).error().code == "not_possible");
    CHECK(moveTempo(p, beats(3), beats(1)).error().hint.find("0, 16") != std::string::npos);
    CHECK(removeTempo(p, 0).error().code == "not_possible");
    must(removeTempo(p, beats(16)));
    CHECK(p.tempo.size() == 1);
    CHECK(setTempo(p, 0, 0.0).error().code == "invalid_params");
    CHECK(setTempo(p, -5, 100.0).error().code == "out_of_range");

    CHECK(must(setMeter(p, beats(17), 3, 4)) == beats(16));             // the bar around the position
    CHECK(must(setMeter(p, beats(22), 7, 8)) == beats(22));
    must(setMeter(p, 0, 5, 4));                                         // later changes stay on bar lines
    REQUIRE(p.meters.size() == 3);
    CHECK(p.meters[1].pos == beats(15));
    CHECK(p.meters[2].pos == beats(21));
    CHECK(setMeter(p, 0, 4, 3).error().code == "invalid_params");
    CHECK(removeMeter(p, beats(1)).error().code == "not_found");
    must(removeMeter(p, beats(15)));
    CHECK(p.meters.size() == 2);
    CHECK(problemsIn(p) == "");
}

TEST_CASE("edit: markers") {
    Project p = Project::createEmpty();
    const MarkerId b = must(addMarker(p, beats(8), "B")), a = must(addMarker(p, 0, "A", beats(8)));
    CHECK(p.markers[0].id == a);
    CHECK(p.markers[0].color != p.markers[1].color);
    MarkerChanges c;
    c.pos = beats(20);
    c.name = "Outro";
    must(setMarker(p, a, c));
    CHECK(p.markers[1].name == "Outro");
    CHECK(p.markers[1].length == beats(8));
    must(removeMarkers(p, {a, b}));
    CHECK(p.markers.empty());
    CHECK(removeMarkers(p, {a}).error().code == "not_found");
    CHECK(addMarker(p, 0, "x", -1).error().code == "out_of_range");
}

namespace {

// The song as a function of time: tempo, meter, automation and notes at a position. Used to check that
// moving time around moves everything alike.
struct Moment {
    double bpm = 0.0;
    int num = 0, den = 0;
    double cutoff = 0.0, volume = 0.0;
};

struct TimeSong {
    Small s;
    LaneId cutoff, volume;
    TimeSong() {
        s.midi(0, 16, {note(60, 0, 1), note(61, 5, 1), note(62, 9, 1), note(63, 14, 1)});
        s.audio(2, 10);
        must(setTempo(s.p, 0, 100.0, true));
        must(setTempo(s.p, beats(8), 180.0));
        must(setTempo(s.p, beats(20), 60.0));
        must(setMeter(s.p, beats(16), 3, 4));
        const DeviceId d = must(addDevice(s.p, s.lead, device("filter"), roleOf));
        cutoff = must(ensureLane(s.p, s.lead, {d, "cutoff"}));
        s.p.editLane(cutoff)->points = kBumpy;
        volume = must(ensureLane(s.p, s.p.master->id, {{}, "volume"}));
        s.p.editLane(volume)->points = {{beats(4), -6.0}, {beats(12), 0.0}};
        must(addMarker(s.p, 0, "All", beats(24)));
        must(addMarker(s.p, beats(4), "Inside", beats(4)));
        must(addMarker(s.p, beats(6), "Point"));
    }
    Moment at(double tick) const {
        const TempoMap map(s.p);
        const Meter m = map.meterAt(static_cast<Tick>(tick));
        return {map.bpmAt(tick), m.num, m.den, valueAt(s.p.findLane(cutoff)->points, tick, hertz()), valueAt(s.p.findLane(volume)->points, tick, {})};
    }
};

void checkSame(const Moment& a, const Moment& b) {
    CHECK(a.bpm == Approx(b.bpm));
    CHECK(a.num == b.num);
    CHECK(a.den == b.den);
    CHECK(a.cutoff == Approx(b.cutoff));
    CHECK(a.volume == Approx(b.volume));
}

std::string markersOf(const Project& p) {
    std::string s;
    for (const auto& m : p.markers) s += (s.empty() ? "" : " ") + m.name + "@" + beatsText(m.pos) + "+" + beatsText(m.length);
    return s;
}

}  // namespace

TEST_CASE("edit: inserted time moves everything behind it") {
    const TimeSong before;
    for (const double at : {0.0, 2.0, 6.0, 8.0, 9.0, 30.0}) {
        INFO("at beat " << at);
        TimeSong t;
        must(insertTime(t.s.p, beats(at), beats(4), scaleOf));
        CHECK(problemsIn(t.s.p) == "");
        for (Tick tick = 0; tick < beats(32); tick += 53) {
            INFO("beat " << ticksToBeats(tick));
            checkSame(t.at(static_cast<double>(tick < beats(at) ? tick : tick + beats(4))), before.at(static_cast<double>(tick)));
        }
        if (at > 0.0) CHECK(t.at(static_cast<double>(beats(at + 2))).cutoff == Approx(before.at(static_cast<double>(beats(at)) - 1e-6).cutoff).epsilon(1e-4));
        for (auto [pitch, start, length] : heardOn(before.s.p, before.s.lead)) {
            const auto now = heardOn(t.s.p, t.s.lead);
            CHECK(std::find(now.begin(), now.end(), std::tuple(pitch, start < at ? start : start + 4, length)) != now.end());
        }
    }
    TimeSong t;
    const auto tempoPoints = t.s.p.tempo.size();
    must(insertTime(t.s.p, beats(30), beats(4), scaleOf));
    CHECK(t.s.p.tempo.size() == tempoPoints);               // no useless entries
    CHECK(t.s.p.meters.size() == 2);
    CHECK(t.s.p.findLane(t.cutoff)->points.size() == kBumpy.size());
    must(insertTime(t.s.p, beats(6), beats(4), scaleOf));
    CHECK(markersOf(t.s.p) == "All@0+28 Inside@4+8 Point@10+0");
    CHECK(t.s.p.findTrack(t.s.lead)->clips.size() == 2);     // cut at the place
    CHECK(t.s.p.findTrack(t.s.lead)->clips[1]->start == beats(10));

    Project plain = Project::createEmpty();
    must(insertTime(plain, 0, beats(8)));
    CHECK(plain.tempo.size() == 1);
    CHECK(plain.meters.size() == 1);
    CHECK(insertTime(plain, 0, 0).error().code == "invalid_params");
    CHECK(insertTime(plain, 0, kMaxPosition + 1).error().code == "out_of_range");
}

TEST_CASE("edit: deleted time closes the gap") {
    const TimeSong before;
    for (const auto& [start, end] : std::vector<std::pair<double, double>>{{0, 4}, {2, 6}, {4, 8}, {6, 10}, {5, 25}, {40, 44}}) {
        INFO("from " << start << " to " << end);
        TimeSong t;
        must(deleteTime(t.s.p, beats(start), beats(end), scaleOf));
        CHECK(problemsIn(t.s.p) == "");
        const bool wholeBars = std::fmod(start, 4.0) == 0.0 && std::fmod(end, 4.0) == 0.0;
        for (Tick tick = 0; tick < beats(40); tick += 53) {
            if (tick >= beats(start) - 1 && tick < beats(end)) continue;       // a cut-off glide ends one tick early
            INFO("beat " << ticksToBeats(tick));
            const auto now = t.at(static_cast<double>(tick < beats(start) ? tick : tick - beats(end - start))), was = before.at(static_cast<double>(tick));
            CHECK(now.bpm == Approx(was.bpm));
            CHECK(now.cutoff == Approx(was.cutoff));
            CHECK(now.volume == Approx(was.volume));
            if (wholeBars) CHECK(now.num == was.num);
        }
        for (auto [pitch, from, length] : heardOn(before.s.p, before.s.lead)) {
            if (from + length > start && from < end) continue;
            const auto now = heardOn(t.s.p, t.s.lead);
            CHECK(std::find(now.begin(), now.end(), std::tuple(pitch, from < start ? from : from - (end - start), length)) != now.end());
        }
    }
    TimeSong t;
    must(deleteTime(t.s.p, beats(5), beats(7), scaleOf));
    CHECK(markersOf(t.s.p) == "All@0+22 Inside@4+2");
    must(deleteTime(t.s.p, 0, beats(1), scaleOf));
    CHECK(markersOf(t.s.p) == "All@0+21 Inside@3+2");
    CHECK(deleteTime(t.s.p, 5, 5).error().code == "invalid_params");
}

TEST_CASE("edit: duplicated time repeats everything") {
    const TimeSong before;
    for (const auto& [start, end] : std::vector<std::pair<double, double>>{{0, 4}, {4, 8}, {3, 11}, {8, 24}, {16, 22}}) {
        INFO("from " << start << " to " << end);
        TimeSong t;
        const double length = end - start;
        must(duplicateTime(t.s.p, beats(start), beats(end), 2, scaleOf));
        CHECK(problemsIn(t.s.p) == "");
        const auto notes = heardOn(t.s.p, t.s.lead);
        for (Tick tick = 0; tick < beats(32); tick += 53) {
            INFO("beat " << ticksToBeats(tick));
            const auto was = before.at(static_cast<double>(tick));
            const auto check = [&](double shift) {
                const auto now = t.at(static_cast<double>(tick + beats(shift)));
                if (tick != beats(end) - 1) CHECK(now.bpm == Approx(was.bpm));
                CHECK(now.cutoff == Approx(was.cutoff));
                CHECK(now.volume == Approx(was.volume));
            };
            if (tick < beats(end)) check(0.0);
            if (tick >= beats(start) && tick < beats(end)) { check(length); check(2 * length); }
            if (tick >= beats(end)) check(2 * length);
        }
        for (auto [pitch, from, l] : heardOn(before.s.p, before.s.lead))
            if (from >= start && from + l <= end)
                for (int i = 0; i <= 2; ++i) CHECK(std::find(notes.begin(), notes.end(), std::tuple(pitch, from + i * length, l)) != notes.end());
    }
    TimeSong t;
    must(duplicateTime(t.s.p, beats(4), beats(8), 1, scaleOf));
    CHECK(markersOf(t.s.p) == "All@0+28 Inside@4+4 Point@6+0 Inside@8+4 Point@10+0");
    CHECK(duplicateTime(t.s.p, 0, beats(4), 0).error().code == "out_of_range");
    CHECK(duplicateTime(t.s.p, 0, kMaxPosition, 1000).error().code == "out_of_range");

    // Linked clips stay linked.
    Small s;
    const ClipId a = s.midi(0, 4, {note(60, 0, 1)});
    must(copyClips(s.p, {{a, {}, beats(8)}}, true));
    must(duplicateTime(s.p, 0, beats(4)));
    REQUIRE(s.p.findTrack(s.lead)->clips.size() == 3);
    CHECK(s.p.findTrack(s.lead)->clips[1]->midi.same(s.clip(a).midi));
    CHECK(problemsIn(s.p) == "");
}

// -------------------------------------------------------------------------------- random operations
TEST_CASE("edit: random edits keep every promise of the model") {
    const auto seed = GENERATE(range(1u, 13u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Document doc(sampleSong());
    REQUIRE(problemsIn(doc.project()) == "");
    const std::string start = json(doc.project(), false);

    std::vector<std::string> states{start};
    int failures = 0;
    for (int i = 0; i < 250; ++i) {
        // An operation that fails must not have changed anything.
        Project trial = doc.project();
        const std::string before = json(trial);
        std::mt19937 same = random;
        const auto outcome = randomEdit(trial, random);
        if (!outcome) {
            ++failures;
            REQUIRE_FALSE(outcome.error().message.empty());
            REQUIRE(json(trial) == before);
            REQUIRE_FALSE(doc.edit({"random"}, [&](Project& p) { return randomEdit(p, same); }));
            continue;
        }
        INFO("operation " << i);
        REQUIRE(problemsIn(trial) == "");
        REQUIRE(doc.edit({"random"}, [&](Project& p) { return randomEdit(p, same); }));
        REQUIRE(json(doc.project()) == json(trial));
        states.push_back(json(doc.project(), false));
    }
    CHECK(failures > 5);
    REQUIRE(states.size() > 50);
    for (std::size_t i = states.size() - 1; i-- > 0;) {
        REQUIRE(doc.undo());
        REQUIRE(json(doc.project(), false) == states[i]);
    }
    for (std::size_t i = 1; i < states.size(); ++i) REQUIRE(doc.redo());
    CHECK(json(doc.project(), false) == states.back());
}
