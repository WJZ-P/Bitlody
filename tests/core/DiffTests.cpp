#include "core/Diff.h"
#include "core/Document.h"
#include "core/Edit.h"
#include "core/ProjectJson.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::edit;

// See EditTests.cpp.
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

Device device(const std::string& type, const std::string& name = {}) {
    Device d;
    d.type = type;
    d.name = name.empty() ? type : name;
    return d;
}

template <class T>
T must(Result<T> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
    return std::move(*r);
}
void must(Result<void> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
}

std::string json(const Project& p) {
    Json j = projectToJson(p);
    j.erase("nextId");
    return j.dump();
}

// The same song without any shared memory.
Project deepCopy(Project p) {
    std::map<const void*, Cow<MidiContent>> contents;           // linked clips go on sharing theirs
    const auto copyTrack = [&](const Cow<Track>& ref) {
        Track t = *ref;
        for (auto& c : t.clips) {
            const auto [it, isNew] = contents.try_emplace(c->midi.id());
            if (isNew) it->second = Cow<MidiContent>(MidiContent(*c->midi));
            c = Cow<Clip>(Clip(*c));
            c.edit().midi = it->second;
        }
        for (auto& d : t.devices) {
            d = Cow<Device>(Device(*d));
            d.edit().state = Cow<Json>(Json(*d->state));
            d.edit().pluginState = Cow<std::string>(std::string(*d->pluginState));
        }
        for (auto& l : t.automation) l = Cow<AutomationLane>(AutomationLane(*l));
        return Cow<Track>(std::move(t));
    };
    for (auto& t : p.tracks) t = copyTrack(t);
    p.master = copyTrack(p.master);
    p.viewState = Cow<Json>(Json(*p.viewState));
    return p;
}

TrackId trackNamed(const Project& p, const std::string& name) {
    for (const auto& t : p.tracks)
        if (t->name == name) return t->id;
    FAIL("no track " << name);
    return {};
}

// The sample song: a group "Band" with "Lead" and "Bass" (each with a synth, a filter and two linked clips
// "Riff" at beats 0 and 8), "Vox" with two audio clips, and the return "Reverb".
struct Sample {
    Project p = sampleSong();
    TrackId band = trackNamed(p, "Band"), lead = trackNamed(p, "Lead"), bass = trackNamed(p, "Bass"), vox = trackNamed(p, "Vox"), reverb = trackNamed(p, "Reverb");
    ClipId riff = clip(lead, 0), riff2 = clip(lead, 1), bassRiff = clip(bass, 0), take = clip(vox, 0), take2 = clip(vox, 1);
    DeviceId synth = device(lead, 0), filter = device(lead, 1), bassSynth = device(bass, 0), bassFilter = device(bass, 1);
    LaneId cutoff = p.findTrack(lead)->automation[0]->id, volume = p.findTrack(lead)->automation[1]->id;

    ClipId clip(TrackId t, std::size_t i) const { return p.findTrack(t)->clips.at(i)->id; }
    DeviceId device(TrackId t, std::size_t i) const { return p.findTrack(t)->devices.at(i)->id; }
};

}  // namespace

// ----------------------------------------------------------------------------------------- compare
TEST_CASE("diff: equal songs have no differences") {
    const Project p = sampleSong();
    CHECK(diffProjects(p, p).empty());
    const Project copy = deepCopy(p);
    REQUIRE_FALSE(copy.tracks[1].same(p.tracks[1]));
    CHECK(diffProjects(p, copy).empty());
    CHECK(diffProjects(p, copy).summary(p, copy) == "");
    CHECK(diffProjects(Project::createEmpty(), Project::createEmpty()).empty());

    // Session state is no part of the song.
    Project session = p;
    session.loop = {true, 960, 1920};
    session.viewState = Cow<Json>(Json{{"zoom", 2}});
    session.nextId += 5;
    session.tracks[1].edit().armed = true;
    session.tracks[0].edit().folded = true;
    session.tracks[2].edit().height = 40;
    CHECK(diffProjects(p, session).empty());
}

TEST_CASE("diff: changes are listed where they belong") {
    const Sample s;
    Project p = s.p;
    const TrackId added = must(addTrack(p, {TrackType::instrument, "New"}));
    const ClipId clip = must(addMidiClip(p, s.bass, beats(20), beats(4)));
    must(removeClips(p, {s.take2}));
    must(moveClips(p, {{s.riff2, {}, beats(12)}}));
    must(setDeviceParams(p, s.synth, {{"amount", 0.75}}));
    const DeviceId delay = must(addDevice(p, s.vox, device("delay"), roleOf));
    must(removeDevice(p, s.bassFilter));
    must(removeLane(p, s.volume));
    must(addPoint(p, s.cutoff, {beats(7), 300.0}));
    const LaneId pan = must(ensureLane(p, s.vox, {{}, "pan"}));
    p.editTrack(s.vox)->volumeDb = -3.0;

    const ProjectDiff d = diffProjects(s.p, p);
    CHECK(d.tracksAdded == std::vector{added});
    CHECK(d.tracksRemoved.empty());
    CHECK(d.tracksChanged == std::vector{s.vox});
    CHECK(d.clipsAdded == std::vector{clip});
    CHECK(d.clipsRemoved == std::vector{s.take2});
    CHECK(d.clipsChanged == std::vector{s.riff2});
    CHECK(d.devicesAdded == std::vector{delay});
    CHECK(d.devicesRemoved == std::vector{s.bassFilter});
    CHECK(d.devicesChanged == std::vector{s.synth});
    CHECK(d.lanesAdded == std::vector{pan});
    CHECK(d.lanesRemoved == std::vector{s.volume});
    CHECK(d.lanesChanged == std::vector{s.cutoff});
    CHECK(d.notes.empty());
    CHECK_FALSE(d.orderChanged);                     // a new track in between does not move the others
    CHECK_FALSE((d.tempoChanged || d.metersChanged || d.keyChanged || d.markersChanged || d.songInfoChanged));

    // The other way round it is the opposite.
    const ProjectDiff back = diffProjects(p, s.p);
    CHECK(back.tracksRemoved == d.tracksAdded);
    CHECK(back.clipsAdded == d.clipsRemoved);
    CHECK(back.devicesRemoved == d.devicesAdded);

    Project q = s.p;
    must(removeTracks(q, {s.lead}));
    const ProjectDiff gone = diffProjects(s.p, q);
    CHECK(gone.tracksRemoved == std::vector{s.lead});
    CHECK(gone.clipsRemoved.size() == 2);
    CHECK(gone.devicesRemoved.size() == 2);
    CHECK(gone.lanesRemoved.size() == 2);
    CHECK(gone.songInfoChanged);                     // its MIDI mappings went with it
}

TEST_CASE("diff: song properties") {
    const Sample s;
    const auto flags = [&](const std::function<void(Project&)>& change) {
        Project p = s.p;
        change(p);
        const ProjectDiff d = diffProjects(s.p, p);
        CHECK_FALSE(d.empty());
        return std::string(d.tempoChanged ? "tempo " : "") + (d.metersChanged ? "meters " : "") + (d.keyChanged ? "key " : "") + (d.markersChanged ? "markers " : "") + (d.songInfoChanged ? "info " : "") + (d.orderChanged ? "order " : "");
    };
    CHECK(flags([](Project& p) { p.tempo[0].bpm = 121.0; }) == "tempo ");
    CHECK(flags([](Project& p) { p.meters[0].num = 3; }) == "meters ");
    CHECK(flags([](Project& p) { p.key.scale = "minor"; }) == "key ");
    CHECK(flags([](Project& p) { p.markers[0].name = "Start"; }) == "markers ");
    CHECK(flags([](Project& p) { p.name = "Other"; }) == "info ");
    CHECK(flags([](Project& p) { p.swing = 0.5; }) == "info ");
    CHECK(flags([](Project& p) { p.media[0].bpm = 100.0; }) == "info ");
    CHECK(flags([](Project& p) { p.midiMap.pop_back(); }) == "info ");
    CHECK(flags([&](Project& p) { must(moveTracks(p, {s.bass}, 1, s.band)); }) == "order ");
}

TEST_CASE("diff: notes") {
    const Sample s;
    Project p = s.p;
    const auto& old = s.p.findClip(s.riff)->midi->notes;
    must(editNotes(p, s.riff, [&](MidiContent& m) {
        must(removeNotes(m, {old[0].id}));
        must(transposeNotes(m, {old[1].id}, 3));
        return addNotes(m, {note(72, 2, 1), note(74, 3, 1)});
    }));
    const ProjectDiff d = diffProjects(s.p, p);
    CHECK(d.clipsChanged.empty());
    REQUIRE(d.notes.size() == 2);                    // the linked clip has changed too
    CHECK(d.notes[0].clip == s.riff);
    CHECK(d.notes[1].clip == s.riff2);
    for (const auto& c : d.notes) {
        REQUIRE(c.added.size() == 2);
        REQUIRE(c.removed.size() == 1);
        REQUIRE(c.changed.size() == 1);
        CHECK(c.removed[0].id == old[0].id);
        CHECK(c.changed[0].first.pitch == 64);
        CHECK(c.changed[0].second.pitch == 67);
        CHECK(c.changed[0].first.id == c.changed[0].second.id);
    }

    // Unlinking gives the notes new ids, but it is the same music.
    Project unique = s.p;
    must(makeUnique(unique, {s.riff2}));
    const ProjectDiff u = diffProjects(s.p, unique);
    CHECK(u.notes.empty());
    CHECK(u.clipsChanged == std::vector{s.riff2});

    // Two equal notes, one of them removed and the other renumbered.
    Project twice = s.p;
    must(editNotes(twice, s.riff, [&](MidiContent& m) { return addNotes(m, {note(60, 0, 1)}); }));
    Project once = twice;
    must(makeUnique(once, {s.riff}));
    must(editNotes(once, s.riff, [&](MidiContent& m) { return removeNotes(m, {m.notes[0].id}); }));
    const ProjectDiff o = diffProjects(twice, once);
    REQUIRE(o.notes.size() == 1);
    CHECK(o.notes[0].added.empty());
    CHECK(o.notes[0].removed.size() == 1);

    Project controls = s.p;
    must(editNotes(controls, s.riff, [&](MidiContent& m) { return replaceControls(m, 1, 0, beats(4), {{0, 1, 10}}); }));
    CHECK(diffProjects(s.p, controls).notes.empty());
    CHECK(diffProjects(s.p, controls).clipsChanged.size() == 2);
}

TEST_CASE("diff: moving something to another track is a change") {
    const Sample s;
    Project p = s.p;
    must(moveClips(p, {{s.riff, s.bass, beats(30)}}));
    must(moveDevice(p, s.filter, roleOf, s.vox, 0));
    const ProjectDiff d = diffProjects(s.p, p);
    CHECK(d.clipsChanged == std::vector{s.riff});
    CHECK(d.devicesChanged == std::vector{s.filter});
    CHECK(d.lanesChanged == std::vector{s.cutoff});
    CHECK((d.clipsAdded.empty() && d.clipsRemoved.empty() && d.devicesAdded.empty() && d.devicesRemoved.empty() && d.lanesAdded.empty() && d.lanesRemoved.empty()));

    // In a chain only the device that was moved counts.
    Project chain = s.p;
    std::vector<DeviceId> ids;
    for (const char* name : {"A", "B", "C", "D"}) ids.push_back(must(addDevice(chain, s.vox, device("delay", name), roleOf)));
    Project moved = chain;
    must(moveDevice(moved, ids[3], roleOf, {}, 0));
    CHECK(diffProjects(chain, moved).devicesChanged == std::vector{ids[3]});
}

// ----------------------------------------------------------------------------------------- summary
TEST_CASE("diff: summaries say exactly what happened") {
    const Sample s;
    const std::string riff = "\"Riff\" (" + s.riff.str() + ")", riff2 = "\"Riff\" (" + s.riff2.str() + ")", take = "\"loop\" (" + s.take.str() + ")";
    Project before = s.p;
    std::string expected;
    std::function<void(Project&)> change;
    const auto check = [&](const std::string& text, const std::function<void(Project&)>& fn) {
        Project after = before;
        fn(after);
        CHECK(diffProjects(before, after).summary(before, after, 99) == text);
    };
    const auto notes = [&](auto&& fn) { return [&s, fn](Project& p) { must(editNotes(p, s.riff, fn)); }; };

    SECTION("notes") {
        const std::string in = " in " + riff + " and 1 linked clip";
        check("+2 notes" + in, notes([](MidiContent& m) { return addNotes(m, {note(72, 0, 1), note(74, 1, 1)}); }));
        check("-1 note" + in, notes([](MidiContent& m) { return removeNotes(m, {m.notes[0].id}); }));
        check("+1 note, -1 note, 1 note changed" + in, notes([](MidiContent& m) {
            must(removeNotes(m, {m.notes[0].id}));
            must(setVelocity(m, {m.notes[0].id}, 20));
            return addNotes(m, {note(72, 0, 1)});
        }));
        check("transposed 4 notes" + in + " by +12 semitones", notes([](MidiContent& m) { return transposeNotes(m, {}, 12); }));
        check("transposed 1 note" + in + " by -1 semitone", notes([](MidiContent& m) { return transposeNotes(m, {m.notes[1].id}, -1); }));
        check("pitch of 4 notes" + in, notes([](MidiContent& m) { return transposeInScale(m, {}, 1, {0, "major"}); }));
        check("moved 4 notes" + in + " by +0.25 beats", notes([](MidiContent& m) { return moveNotes(m, {}, {beats(0.25), 0}); }));
        check("timing of 2 notes" + in, notes([](MidiContent& m) {
            must(moveNotes(m, {m.notes[1].id}, {10, 0}));
            return moveNotes(m, {m.notes[2].id}, {20, 0});
        }));
        check("velocity of 4 notes" + in + " 100 -> 80", notes([](MidiContent& m) { return setVelocity(m, {}, 80); }));
        check("velocity of 4 notes" + in, notes([](MidiContent& m) { return rampVelocity(m, {}, 20, 90); }));
        check("length of 4 notes" + in, notes([](MidiContent& m) { return setNoteLength(m, {}, 100); }));
        check("chance of 1 note" + in, notes([](MidiContent& m) { return setChance(m, {m.notes[0].id}, 50); }));
        check("muted 1 note" + in, notes([](MidiContent& m) { return setMuted(m, {m.notes[0].id}, true); }));
        check("changed 4 notes" + in, notes([](MidiContent& m) { return moveNotes(m, {}, {beats(1), 1}); }));
        check("controllers in " + riff + " (0 values), controllers in " + riff2 + " (0 values)", notes([](MidiContent& m) { return replaceControls(m, 1, 0, beats(8), {}); }));
    }
    SECTION("clips") {
        const std::string next = "c" + std::to_string(before.nextId);
        check("added clip \"Fill\" (" + next + ") on \"Bass\" at bar 4", [&](Project& p) { must(addMidiClip(p, s.bass, beats(12), beats(4), "Fill")); });
        check("added clip " + next + " on \"Bass\" at 4.2.3", [&](Project& p) { must(addMidiClip(p, s.bass, beats(13.5), beats(1))); });
        check("removed 2 clips from \"Lead\"", [&](Project& p) { must(removeClips(p, {s.riff, s.riff2})); });
        check("removed clip " + take + " from \"Vox\"", [&](Project& p) { must(removeClips(p, {s.take})); });
        check("moved " + riff2 + " bar 3 -> bar 4", [&](Project& p) { must(moveClips(p, {{s.riff2, {}, beats(12)}})); });
        check("moved 2 clips by +4 beats", [&](Project& p) { must(moveClips(p, must(shiftedTargets(p, {s.riff, s.riff2}, beats(4))))); });
        check("moved " + riff + " to \"Bass\" at bar 6", [&](Project& p) { must(moveClips(p, {{s.riff, s.bass, beats(19)}})); });
        check("length of " + riff + " 4 -> 2.5 beats", [&](Project& p) { must(resizeClip(p, s.riff, Edge::end, beats(2.5))); });
        check("resized " + riff2 + " to 3.2.1 .. bar 4", [&](Project& p) { must(resizeClip(p, s.riff2, Edge::start, beats(9))); });
        check("looped " + riff + " every 2 beats", [&](Project& p) { must(setClipLoop(p, s.riff, true, beats(2))); });
        check("unlinked " + riff2, [&](Project& p) { must(makeUnique(p, {s.riff2})); });
        check("renamed clip \"Riff\" -> \"Hook\" (" + s.riff.str() + "), muted \"Hook\" (" + s.riff.str() + ")", [&](Project& p) { ClipChanges c; c.name = "Hook"; c.muted = true; must(setClips(p, {s.riff}, c)); });
        check("gain of " + take + " 0.0 -> -4.5 dB, fade-in of " + take + " 0 -> 1 beats", [&](Project& p) { ClipChanges c; c.gainDb = -4.5; c.fadeIn = beats(1); must(setClips(p, {s.take}, c)); });
        check("reversed " + take, [&](Project& p) { ClipChanges c; c.reversed = true; must(setClips(p, {s.take}, c)); });
        // The marks that a new link leaves on the original are not worth a word.
        must(makeUnique(before, {s.riff}));
        must(makeUnique(before, {s.riff2}));
        check("added clip \"Riff\" (c" + std::to_string(before.nextId + 1) + ") on \"Lead\" at bar 6 with 4 notes", [&](Project& p) { must(copyClips(p, {{s.riff, {}, beats(19)}}, true)); });
    }
    SECTION("tracks and mixer") {
        const std::string next = "t" + std::to_string(before.nextId);
        check("added instrument track \"Pad\" (" + next + ")", [](Project& p) { must(addTrack(p, {TrackType::instrument, "Pad"})); });
        check("removed instrument track \"Lead\" (" + s.lead.str() + ") with 2 clips and 8 notes, unmapped controller 74 to cutoff of \"filter\" on \"Lead\", unmapped controller 91 to the send to \"Reverb\" on \"Lead\"", [&](Project& p) { must(removeTracks(p, {s.lead})); });
        check("added 2 tracks: \"Lead 2\", \"Bass 2\"", [&](Project& p) { must(duplicateTracks(p, {s.lead, s.bass})); });
        check("moved track \"Vox\" (" + s.vox.str() + ")", [&](Project& p) { must(moveTracks(p, {s.vox}, 0)); });
        check("changed the order of the tracks", [&](Project& p) { must(moveTracks(p, {s.vox}, 0)); must(moveTracks(p, {s.bass}, 2, s.band)); });
        check("volume of \"Lead\" 0.0 -> -3.0 dB", [&](Project& p) { p.editTrack(s.lead)->volumeDb = -3.0; });
        check("volume of \"Lead\" 0.00 -> -0.04 dB", [&](Project& p) { p.editTrack(s.lead)->volumeDb = -0.04; });
        check("volume of \"Lead\" 0.0 -> -3.0 dB, pan of \"Lead\" 0.00 -> -0.25, muted \"Lead\", soloed \"Lead\"", [&](Project& p) { Track& t = *p.editTrack(s.lead); t.volumeDb = -3.0; t.pan = -0.25; t.mute = t.solo = true; });
        check("send of \"Lead\" to \"Reverb\" -12.0 -> -6.0 dB", [&](Project& p) { must(setSend(p, s.lead, {s.reverb, -6.0})); });
        check("added send of \"Bass\" to \"Reverb\" at -9.0 dB", [&](Project& p) { must(setSend(p, s.bass, {s.reverb, -9.0})); });
        check("moved \"Bass\" out of group \"Band\"", [&](Project& p) { must(moveTracks(p, {s.bass}, 3)); });
        check("locked \"Bass\"", [&](Project& p) { p.editTrack(s.bass)->locked = true; });
        check("renamed track \"Bass\" -> \"Sub\"", [&](Project& p) { p.editTrack(s.bass)->name = "Sub"; });
    }
    SECTION("devices and automation") {
        check("added \"delay\" (d" + std::to_string(before.nextId) + ") to \"Vox\"", [&](Project& p) { must(addDevice(p, s.vox, device("delay"), roleOf)); });
        check("replaced \"synth\" by \"Organ\" (d" + std::to_string(before.nextId) + ") on \"Bass\"", [&](Project& p) { must(addDevice(p, s.bass, device("synth", "Organ"), roleOf)); });
        check("removed \"filter\" (" + s.bassFilter.str() + ") from \"Bass\"", [&](Project& p) { must(removeDevice(p, s.bassFilter)); });
        check("amount of \"synth\" on \"Lead\" 0.50 -> 0.75", [&](Project& p) { must(setDeviceParams(p, s.synth, {{"amount", 0.75}})); });
        check("freq of \"synth\" on \"Lead\" set to 1200", [&](Project& p) { must(setDeviceParams(p, s.synth, {{"freq", 1200.0}})); });
        check("changed 4 parameters of \"synth\" on \"Lead\"", [&](Project& p) { must(setDeviceParams(p, s.synth, {{"a", 1}, {"b", 2}, {"c", 3}, {"amount", 0}})); });
        check("bypassed \"synth\" on \"Lead\"", [&](Project& p) { p.editDevice(s.synth)->enabled = false; });
        check("settings of \"synth\" on \"Lead\"", [&](Project& p) { p.editDevice(s.synth)->state.edit()["wave"] = 3; });
        check("moved \"filter\" from \"Bass\" to \"Vox\"", [&](Project& p) { must(moveDevice(p, s.bassFilter, roleOf, s.vox, 0)); });
        check("added automation of cutoff of \"filter\" on \"Bass\" (1 point)", [&](Project& p) { must(addPoint(p, must(ensureLane(p, s.bass, {s.bassFilter, "cutoff"})), {0, 1.0})); });
        check("automation of volume on \"Lead\" 1 -> 2 points", [&](Project& p) { must(addPoint(p, s.volume, {beats(9), 0.0})); });
        check("removed automation of volume on \"Lead\"", [&](Project& p) { must(removeLane(p, s.volume)); });
        check("added automation of the send to \"Reverb\" on \"Lead\" (0 points)", [&](Project& p) { must(ensureLane(p, s.lead, {{}, "send:" + s.reverb.str()})); });
    }
    SECTION("song") {
        check("added tempo 130 BPM at bar 2", [](Project& p) { must(setTempo(p, beats(4), 130.0)); });
        before.tempo.resize(1);
        before.meters.resize(1);
        check("tempo 120 BPM -> 128.5 BPM", [](Project& p) { p.tempo[0].bpm = 128.5; });
        check("meter 4/4 -> 7/8", [](Project& p) { p.meters[0] = {0, 7, 8}; });
        check("added tempo 90 BPM with a glide at bar 3", [](Project& p) { p.tempo.push_back({beats(8), 90.0, true}); });
        check("changed 2 tempo changes", [](Project& p) { p.tempo = {{0, 100.0}, {beats(4), 90.0}}; });
        check("key C major -> A minor", [](Project& p) { p.key = {9, "minor"}; });
        check("added marker \"Verse\"", [](Project& p) { must(addMarker(p, beats(4), "Verse")); });
        check("changed 2 markers: \"A\", \"B\"", [](Project& p) { p.markers[0].name = "A"; p.markers[1].name = "B"; });
        check("renamed song \"Sample\" -> \"Hit\", swing 0 -> 55 %", [](Project& p) { p.name = "Hit"; p.swing = 0.55; });
        check("mapped controller 11 to volume on \"Vox\"", [&](Project& p) { p.midiMap.push_back({"", 0, 11, s.vox, {{}, "volume"}}); });
        before.tempo.push_back({beats(16), 90.0});
        check("tempo at bar 5 90 BPM -> 95 BPM", [](Project& p) { p.tempo[1].bpm = 95.0; });
        check("tempo 90 BPM at bar 5 -> 90 BPM at bar 7", [](Project& p) { p.tempo[1].pos = beats(24); });
        check("removed tempo 90 BPM at bar 5", [](Project& p) { p.tempo.pop_back(); });
    }
}

TEST_CASE("diff: long summaries are cut") {
    const Sample s;
    Project p = s.p;
    for (const TrackId t : {s.lead, s.bass, s.vox}) {
        p.editTrack(t)->volumeDb = -6.0;
        p.editTrack(t)->mute = true;
    }
    const ProjectDiff d = diffProjects(s.p, p);
    CHECK(d.summary(s.p, p) == "volume of \"Lead\" 0.0 -> -6.0 dB, muted \"Lead\", volume of \"Bass\" 0.0 -> -6.0 dB, muted \"Bass\" and 2 more changes");
    CHECK(d.summary(s.p, p, 5) == "volume of \"Lead\" 0.0 -> -6.0 dB, muted \"Lead\", volume of \"Bass\" 0.0 -> -6.0 dB, muted \"Bass\", volume of \"Vox\" 0.0 -> -6.0 dB and 1 more change");
    CHECK(d.summary(s.p, p, 0) == "6 changes");
    CHECK(d.summary(s.p, p, -1) == "6 changes");
}

// ------------------------------------------------------------------------------------------- merge
namespace {

// A song and two versions of it, as with a proposal: theirs takes its new ids from another range.
struct Fork {
    Project base, mine, theirs;
    std::vector<std::string> conflicts;

    explicit Fork(const Project& p) : base(p), mine(p), theirs(p) { theirs.nextId += 10000; }

    Project merge() {
        conflicts.clear();
        Project out = must(mergeProjects(base, mine, theirs, &conflicts));
        restoreChains(out, roleOf);
        CHECK(problemsIn(out) == "");
        CHECK(out.nextId >= std::max(mine.nextId, theirs.nextId));
        return out;
    }
    std::string conflictText() const {
        std::string s;
        for (const auto& c : conflicts) s += c + "\n";
        return s;
    }
};

std::string pitches(const Project& p, ClipId id) {
    std::string s;
    for (const auto& n : p.findClip(id)->midi->notes) s += std::to_string(n.pitch) + "@" + beatsText(n.start) + " ";
    return s;
}

// "position+length" of all clips on a track.
std::string clipsOn(const Project& p, TrackId track) {
    std::string s;
    for (const auto& c : p.findTrack(track)->clips) s += (s.empty() ? "" : " ") + beatsText(c->start) + "+" + beatsText(c->length);
    return s;
}

std::string chain(const Project& p, TrackId track) {
    std::string s;
    for (const auto& d : p.findTrack(track)->devices) s += (s.empty() ? "" : " ") + d->name;
    return s;
}

std::string names(const Project& p) {
    std::string s;
    for (const auto& t : p.tracks) s += (s.empty() ? "" : " ") + t->name;
    return s;
}

}  // namespace

TEST_CASE("merge: changes in different places come together") {
    const Sample s;
    Fork f(s.p);
    f.mine.editTrack(s.lead)->volumeDb = -3.0;
    must(editNotes(f.mine, s.bassRiff, [](MidiContent& m) { return transposeNotes(m, {}, -12); }));
    must(addMarker(f.mine, beats(12), "Mine"));
    const TrackId mine = must(addTrack(f.mine, {TrackType::audio, "Mine"}));

    f.theirs.editTrack(s.lead)->pan = 0.5;
    must(setDeviceParams(f.theirs, s.filter, {{"amount", 0.9}}));
    must(setTempo(f.theirs, 0, 100.0));
    const TrackId theirs = must(addTrack(f.theirs, {TrackType::instrument, "Theirs", 1, s.band}));
    const ClipId clip = must(addMidiClip(f.theirs, theirs, 0, beats(4)));
    must(editNotes(f.theirs, clip, [](MidiContent& m) { return addNotes(m, {note(40, 0, 1)}); }));

    const Project p = f.merge();
    CHECK(f.conflicts.empty());
    CHECK(p.findTrack(s.lead)->volumeDb == -3.0);
    CHECK(p.findTrack(s.lead)->pan == 0.5);
    CHECK(pitches(p, s.bassRiff) == "48@0 52@1 55@2 48@3 ");
    CHECK(p.findDevice(s.filter)->params.at("amount") == 0.9);
    CHECK(p.tempo[0].bpm == 100.0);
    CHECK(p.markers.size() == 3);
    CHECK(names(p) == "Band Theirs Lead Bass Vox Mine Reverb");
    CHECK(p.findTrack(mine) != nullptr);
    CHECK(pitches(p, clip) == "40@0 ");
}

TEST_CASE("merge: parts that only one side changed stay the same objects") {
    const Sample s;
    Fork f(s.p);
    f.mine.editTrack(s.lead)->volumeDb = -3.0;
    must(editNotes(f.theirs, s.bassRiff, [](MidiContent& m) { return transposeNotes(m, {}, -12); }));
    const Project p = f.merge();
    CHECK(p.tracks[0].same(f.base.tracks[0]));
    CHECK(p.tracks[1].same(f.mine.tracks[1]));
    CHECK(p.tracks[2].same(f.theirs.tracks[2]));
    CHECK(p.master.same(f.base.master));
}

TEST_CASE("merge: theirs wins when the same field was changed twice") {
    const Sample s;
    Fork f(s.p);
    f.mine.editTrack(s.lead)->volumeDb = -3.0;
    f.theirs.editTrack(s.lead)->volumeDb = -6.0;
    f.mine.editTrack(s.bass)->volumeDb = f.theirs.editTrack(s.bass)->volumeDb = -1.0;        // agreed
    f.mine.key = {2, "minor"};
    f.theirs.key = {4, "dorian"};
    must(setDeviceParams(f.mine, s.synth, {{"amount", 0.1}, {"other", 1.0}}));
    must(setDeviceParams(f.theirs, s.synth, {{"amount", 0.2}}));
    must(moveClips(f.mine, {{s.riff2, {}, beats(12)}}));
    must(moveClips(f.theirs, {{s.riff2, {}, beats(16)}}));

    const Project p = f.merge();
    CHECK(p.findTrack(s.lead)->volumeDb == -6.0);
    CHECK(p.findTrack(s.bass)->volumeDb == -1.0);
    CHECK(p.key.root == 4);
    CHECK(p.key.scale == "dorian");
    CHECK(p.findDevice(s.synth)->params.at("amount") == 0.2);
    CHECK(p.findDevice(s.synth)->params.at("other") == 1.0);
    CHECK(p.findClip(s.riff2)->start == beats(16));
    CHECK(f.conflictText() ==
          "amount of device \"synth\" on \"Lead\": 0.2 instead of 0.1\n"
          "start of clip \"Riff\" (" + s.riff2.str() + "): 16 beats instead of 12 beats\n"
          "volume of \"Lead\" (" + s.lead.str() + "): -6 dB instead of -3 dB\n"
          "key of the song: E dorian instead of D minor\n");
}

TEST_CASE("merge: notes are merged one by one") {
    const Sample s;
    Fork f(s.p);
    const auto ids = [&] { std::vector<NoteId> v; for (const auto& n : s.p.findClip(s.riff)->midi->notes) v.push_back(n.id); return v; }();      // 60@0 64@1 67@2 60@3
    must(editNotes(f.mine, s.riff, [&](MidiContent& m) {
        must(transposeNotes(m, {ids[0], ids[1]}, 12));
        must(removeNotes(m, {ids[3]}));
        return addNotes(m, {note(80, 0.5, 0.5)});
    }));
    must(editNotes(f.theirs, s.riff, [&](MidiContent& m) {
        must(moveNotes(m, {ids[0]}, {beats(0.25), 0}));         // another field of a note that mine transposed
        must(setVelocity(m, {ids[2]}, 50));
        return addNotes(m, {note(90, 3.5, 0.5)});
    }));
    Project p = f.merge();
    CHECK(f.conflicts.empty());
    CHECK(pitches(p, s.riff) == "72@0.25 80@0.5 76@1 67@2 90@3.5 ");
    CHECK(p.findClip(s.riff)->midi.same(p.findClip(s.riff2)->midi));
    CHECK(p.findClip(s.riff)->midi->notes[3].velocity == 50);

    // The same note changed twice, and changed here but removed there.
    must(editNotes(f.theirs, s.riff, [&](MidiContent& m) {
        must(transposeNotes(m, {ids[0]}, 7));
        must(removeNotes(m, {ids[1]}));
        return setVelocity(m, {ids[3]}, 30);
    }));
    p = f.merge();
    CHECK(pitches(p, s.riff) == "67@0.25 80@0.5 67@2 60@3 90@3.5 ");
    CHECK(f.conflictText() == "3 notes in clip \"Riff\" (" + s.riff.str() + ") were changed on both sides\n");

    // Both write the same note: it is there once.
    Fork g(s.p);
    must(editNotes(g.mine, s.riff, [&](MidiContent& m) { return addNotes(m, {note(72, 2, 1, 90), note(74, 3, 1)}); }));
    must(editNotes(g.theirs, s.riff, [&](MidiContent& m) { return addNotes(m, {note(72, 2, 1, 70)}); }));
    p = g.merge();
    CHECK(pitches(p, s.riff) == "60@0 64@1 67@2 72@2 60@3 74@3 ");
    CHECK(p.findClip(s.riff)->midi->notes[3].velocity == 70);
    CHECK(g.conflicts.size() == 1);
}

TEST_CASE("merge: controllers") {
    const Sample s;
    Project p = s.p;
    const auto set = [&](Project& q, std::vector<ControlPoint> controls) { must(editNotes(q, s.bassRiff, [&](MidiContent& m) -> Result<void> { m.controls = std::move(controls); return {}; })); };
    const auto text = [&](const Project& q) {
        std::string t;
        for (const auto& c : q.findClip(s.bassRiff)->midi->controls) t += std::to_string(c.kind) + "=" + std::to_string(c.value) + "@" + beatsText(c.pos) + " ";
        return t;
    };
    // A registered parameter: the values have to arrive in this order.
    set(p, {{0, 101, 0}, {0, 100, 0}, {0, 6, 12}, {beats(1), 1, 10}, {beats(2), 1, 20}});
    Fork f(p);
    set(f.mine, {{0, 101, 0}, {0, 100, 0}, {0, 6, 12}, {beats(1), 1, 10}, {beats(2), 1, 99}});
    set(f.theirs, {{0, 101, 0}, {0, 100, 0}, {0, 6, 2}, {0, 128, 8192}, {beats(1), 1, 10}, {beats(2), 1, 20}});
    CHECK(text(f.merge()) == "101=0@0 100=0@0 6=2@0 128=8192@0 1=10@1 1=99@2 ");
    CHECK(f.conflicts.empty());

    // What theirs has drawn anew replaces what mine did there.
    set(f.mine, {{beats(1), 1, 11}, {beats(1.5), 1, 12}, {beats(2), 1, 13}, {beats(3), 1, 14}});
    set(f.theirs, {{0, 101, 0}, {0, 100, 0}, {0, 6, 12}, {beats(1), 1, 50}, {beats(2), 1, 60}});
    CHECK(text(f.merge()) == "1=50@1 1=60@2 1=14@3 ");
    CHECK(f.conflictText() == "controller 1 in clip \"Riff\" (" + s.bassRiff.str() + ") was changed on both sides (3 positions)\n");
}

TEST_CASE("merge: what was removed on one side and changed on the other") {
    const Sample s;
    const std::string gone = " was changed on one side and removed on the other: it is gone\n", stays = " was changed on one side and removed on the other: it stays\n";
    SECTION("untouched things go") {
        Fork f(s.p);
        must(removeClips(f.mine, {s.riff}));
        must(removeDevice(f.mine, s.bassFilter));
        must(removeTracks(f.theirs, {s.vox}));
        const Project p = f.merge();
        CHECK(f.conflicts.empty());
        CHECK(names(p) == "Band Lead Bass Reverb");
        CHECK(clipsOn(p, s.lead) == "8+4");
        CHECK(chain(p, s.bass) == "synth");
    }
    SECTION("theirs removes a clip that mine changed") {
        Fork f(s.p);
        must(moveClips(f.mine, {{s.riff, {}, beats(20)}}));
        must(removeClips(f.theirs, {s.riff}));
        CHECK(clipsOn(f.merge(), s.lead) == "8+4");
        CHECK(f.conflictText() == "clip \"Riff\" (" + s.riff.str() + ")" + gone);
    }
    SECTION("mine removes a clip that theirs changed") {
        Fork f(s.p);
        must(removeClips(f.mine, {s.riff}));
        must(moveClips(f.theirs, {{s.riff, {}, beats(20)}}));
        CHECK(clipsOn(f.merge(), s.lead) == "8+4 20+4");
        CHECK(f.conflictText() == "clip \"Riff\" (" + s.riff.str() + ")" + stays);
    }
    SECTION("theirs removes a track that mine worked on") {
        Fork f(s.p);
        must(editNotes(f.mine, s.bassRiff, [](MidiContent& m) { return transposeNotes(m, {}, 1); }));
        must(moveClips(f.mine, {{s.bassRiff, s.lead, beats(20)}}));     // off to a track that stays
        must(moveClips(f.mine, {{s.riff2, s.bass, beats(30)}}));        // onto the one that goes: back to its old track
        must(removeTracks(f.theirs, {s.bass}));
        const Project p = f.merge();
        CHECK(names(p) == "Band Lead Vox Reverb");
        CHECK(clipsOn(p, s.lead) == "0+4 20+4 30+4");
        CHECK(p.findClip(s.bassRiff)->start == beats(20));
        CHECK(f.conflictText() == "track \"Bass\" (" + s.bass.str() + ")" + gone);
    }
    SECTION("mine removes a track that theirs worked on") {
        Fork f(s.p);
        must(removeTracks(f.mine, {s.bass}));
        must(setDeviceParams(f.theirs, s.bassFilter, {{"amount", 1.0}}));
        const Project p = f.merge();
        CHECK(names(p) == "Band Lead Bass Vox Reverb");
        CHECK(chain(p, s.bass) == "synth filter");              // it comes back with everything on it
        CHECK(clipsOn(p, s.bass) == "0+4 8+4");
        CHECK(p.findDevice(s.bassFilter)->params.at("amount") == 1.0);
        CHECK(p.midiMap.size() == 2);                           // but not what mine removed elsewhere in the song
        CHECK(f.conflictText() == "track \"Bass\" (" + s.bass.str() + ")" + stays);
    }
    SECTION("a clip that theirs moved off a track that mine removed") {
        Fork f(s.p);
        must(removeTracks(f.mine, {s.bass}));
        must(moveClips(f.theirs, {{s.bassRiff, s.lead, beats(30)}}));
        const Project p = f.merge();
        CHECK(names(p) == "Band Lead Vox Reverb");
        CHECK(clipsOn(p, s.lead) == "0+4 8+4 30+4");
    }
    SECTION("a group goes, but a track that mine put into it stays") {
        Fork f(s.p);
        must(removeTracks(f.theirs, {s.band}));
        const TrackId pad = must(addTrack(f.mine, {TrackType::instrument, "Pad", -1, s.band}));
        const Project p = f.merge();
        CHECK(names(p) == "Pad Vox Reverb");
        CHECK_FALSE(p.findTrack(pad)->parent);
    }
}

TEST_CASE("merge: clips on top of each other") {
    const Sample s;
    Fork f(s.p);
    const ClipId mine = must(addMidiClip(f.mine, s.bass, beats(16), beats(8), "Mine"));
    const ClipId theirs = must(addMidiClip(f.theirs, s.bass, beats(18), beats(2), "Theirs"));
    Project p = f.merge();
    CHECK(clipsOn(p, s.bass) == "0+4 8+4 16+2 18+2 20+4");
    CHECK(p.findClip(mine)->length == beats(2));
    CHECK(p.findClip(theirs)->length == beats(2));
    CHECK(f.conflictText() == "clip \"Theirs\" (" + theirs.str() + ") has cut other clips on \"Bass\" from beat 18 to 20\n");

    // Longer in mine, moved in theirs: both, and what is there now gives way.
    Fork g(s.p);
    must(resizeClip(g.mine, s.riff, Edge::end, beats(6)));
    must(moveClips(g.theirs, {{s.riff, {}, beats(4)}}));
    p = g.merge();
    CHECK(p.findClip(s.riff)->start == beats(4));
    CHECK(p.findClip(s.riff)->length == beats(6));
    CHECK(clipsOn(p, s.lead) == "4+6 10+2");
    CHECK(g.conflicts.size() == 1);
}

TEST_CASE("merge: linked clips stay linked") {
    const Sample s;
    SECTION("edited by one, copied by the other") {
        for (const bool mineEdits : {true, false}) {
            Fork f(s.p);
            Project &edits = mineEdits ? f.mine : f.theirs, &copies = mineEdits ? f.theirs : f.mine;
            must(editNotes(edits, s.riff, [](MidiContent& m) { return transposeNotes(m, {}, 2); }));
            const ClipId copy = must(copyClips(copies, {{s.riff, s.bass, beats(20)}}, true)).front();
            const Project p = f.merge();
            CHECK(f.conflicts.empty());
            CHECK(p.findClip(copy)->midi.same(p.findClip(s.riff)->midi));
            CHECK(pitches(p, copy) == "62@0 66@1 69@2 62@3 ");
        }
    }
    SECTION("both make linked copies of a clip that had none") {
        Project single = s.p;
        must(removeClips(single, {s.riff2}));
        must(makeUnique(single, {s.riff}));
        Fork f(single);
        const ClipId a = must(copyClips(f.mine, {{s.riff, {}, beats(20)}}, true)).front();
        const ClipId b = must(copyClips(f.theirs, {{s.riff, {}, beats(30)}}, true)).front();
        must(editNotes(f.mine, a, [](MidiContent& m) { return transposeNotes(m, {}, 2); }));
        Project p = f.merge();
        CHECK(f.conflicts.empty());
        CHECK(isLinked(p, *p.findClip(a)));
        CHECK(p.findClip(a)->linkGroup == p.findClip(b)->linkGroup);
        must(editNotes(p, b, [](MidiContent& m) { return transposeNotes(m, {}, 1); }));
        CHECK(pitches(p, a) == "63@0 67@1 70@2 63@3 ");
    }
    SECTION("unlinked by one, edited by the other: the edit reaches both clips") {
        for (const bool mineUnlinks : {true, false}) {
            Fork f(s.p);
            const NoteId third = s.p.findClip(s.riff)->midi->notes[2].id;
            must(makeUnique(mineUnlinks ? f.mine : f.theirs, {s.riff2}));
            must(editNotes(mineUnlinks ? f.theirs : f.mine, s.riff, [&](MidiContent& m) {
                must(transposeNotes(m, {third}, 1));
                return addNotes(m, {note(90, 3, 0.5)});
            }));
            const Project p = f.merge();
            CHECK(f.conflicts.empty());
            CHECK(pitches(p, s.riff) == "60@0 64@1 68@2 60@3 90@3 ");
            CHECK(pitches(p, s.riff2) == "60@0 64@1 68@2 60@3 90@3 ");
            CHECK_FALSE(isLinked(p, *p.findClip(s.riff2)));
        }
    }
    SECTION("mine keeps only the linked copies of a clip, theirs works on it: it comes back with notes of its own") {
        Project single = s.p;
        must(removeClips(single, {s.riff2}));
        must(makeUnique(single, {s.riff}));
        Fork f(single);
        const ClipId a = must(copyClips(f.mine, {{s.riff, {}, beats(20)}}, true)).front();
        const ClipId b = must(copyClips(f.mine, {{s.riff, {}, beats(30)}}, true)).front();
        must(removeClips(f.mine, {s.riff}));
        f.theirs.editClip(s.riff)->color = 3;
        Project p = f.merge();
        CHECK(f.conflicts.size() == 1);
        must(editNotes(p, a, [](MidiContent& m) { return transposeNotes(m, {}, 2); }));
        CHECK(pitches(p, b) == "62@0 66@1 69@2 62@3 ");
        CHECK(pitches(p, s.riff) == "60@0 64@1 67@2 60@3 ");
    }
    SECTION("making a clip unique is taken back after more work") {
        Project linked = s.p;
        const ClipId partner = must(copyClips(linked, {{s.riff, s.bass, beats(20)}}, true)).front();
        Project unique = linked;
        must(makeUnique(unique, {s.riff}));
        for (const bool edited : {false, true})                 // the unique clip, or else its old partners
            for (const bool nowIsTheirs : {true, false}) {
                Project now = unique;
                must(editNotes(now, edited ? s.riff : partner, [](MidiContent& m) { return transposeNotes(m, {}, 2); }));
                Fork f(unique);
                f.mine = nowIsTheirs ? linked : now;
                f.theirs = nowIsTheirs ? now : linked;
                const Project p = f.merge();
                CHECK(isLinked(p, *p.findClip(s.riff)) != edited);
                CHECK(pitches(p, s.riff) == "62@0 66@1 69@2 62@3 ");
                CHECK(pitches(p, partner) == (edited ? "60@0 64@1 67@2 60@3 " : "62@0 66@1 69@2 62@3 "));
                CHECK(f.conflicts.size() == (edited ? 1u : 0u));
            }
        Fork twice(unique);                                     // it is taken back already
        twice.mine = linked;
        twice.theirs = linked;
        twice.theirs.author = "somebody";
        const Project p = twice.merge();
        CHECK(twice.conflicts.empty());
        CHECK(isLinked(p, *p.findClip(s.riff)));
    }
}

TEST_CASE("merge: device chains") {
    const Sample s;
    SECTION("effects of both, in order") {
        Fork f(s.p);
        must(addDevice(f.mine, s.lead, device("delay", "Mine"), roleOf));
        must(addDevice(f.theirs, s.lead, device("chorus", "Theirs"), roleOf, 1));
        must(moveDevice(f.theirs, s.bassFilter, roleOf, s.vox, 0));
        must(setDeviceParams(f.mine, s.bassFilter, {{"amount", 1.0}}));
        must(addPoint(f.mine, must(ensureLane(f.mine, s.bass, {s.bassFilter, "cutoff"})), {0, 500.0}));
        f.mine.midiMap.push_back({"", 0, 12, s.bass, {s.bassFilter, "amount"}});
        const Project p = f.merge();
        CHECK(f.conflicts.empty());
        CHECK(chain(p, s.lead) == "synth Theirs filter Mine");
        CHECK(chain(p, s.vox) == "filter");
        CHECK(p.findDevice(s.bassFilter)->params.at("amount") == 1.0);
        REQUIRE(p.findTrack(s.vox)->automation.size() == 1);    // the lane and the mapping follow the device
        CHECK(p.midiMap.back().track == s.vox);
    }
    SECTION("both replace the instrument: a track has only one") {
        Fork f(s.p);
        const DeviceId a = must(addDevice(f.mine, s.lead, device("synth", "Mine"), roleOf)), b = must(addDevice(f.theirs, s.lead, device("synth", "Theirs"), roleOf));
        must(ensureLane(f.mine, s.lead, {a, "cutoff"}));
        const Project p = f.merge();
        CHECK(chain(p, s.lead) == "Theirs filter");
        CHECK(p.findDevice(b) != nullptr);
        CHECK(f.conflictText() == "device \"Mine\" on \"Lead\" is gone: its place was taken on both sides\n");
    }
    SECTION("mine replaces the instrument that theirs works on") {
        Fork f(s.p);
        must(addDevice(f.mine, s.lead, device("synth", "Mine"), roleOf));
        must(setDeviceParams(f.theirs, s.synth, {{"amount", 1.0}}));
        const Project p = f.merge();
        CHECK(chain(p, s.lead) == "synth filter");
        CHECK(p.findDevice(s.synth)->params.at("amount") == 1.0);
        CHECK(f.conflicts.size() == 2);
    }
    SECTION("only mine replaces it") {
        Fork f(s.p);
        must(addDevice(f.mine, s.lead, device("synth", "Mine"), roleOf));
        must(setDeviceParams(f.theirs, s.filter, {{"amount", 1.0}}));
        CHECK(chain(f.merge(), s.lead) == "Mine filter");
        CHECK(f.conflicts.empty());
    }
    SECTION("different orders") {
        Project p = s.p;
        std::vector<DeviceId> d;
        for (const char* name : {"A", "B", "C"}) d.push_back(must(addDevice(p, s.vox, device("delay", name), roleOf)));
        Fork f(p);
        must(moveDevice(f.mine, d[2], roleOf, {}, 0));
        CHECK(chain(f.mine, s.vox) == "C A B");
        CHECK(chain((f.theirs.editTrack(s.vox)->volumeDb = -1.0, f.merge()), s.vox) == "C A B");
        must(moveDevice(f.theirs, d[0], roleOf, {}, 3));
        CHECK(chain(f.merge(), s.vox) == "B C A");
        CHECK(f.conflictText() == "the order of the devices on \"Vox\" was changed on both sides\n");
    }
    SECTION("states entry by entry") {
        Project p = s.p;
        p.editDevice(s.synth)->state = Cow<Json>(Json{{"wave", {1, 2, 3}}, {"pads", {{{"note", 36}}, {{"note", 38}}}}, {"old", 1}});
        Fork f(p);
        Json &m = f.mine.editDevice(s.synth)->state.edit(), &t = f.theirs.editDevice(s.synth)->state.edit();
        m["pads"][0]["gain"] = -3;
        m["mine"] = true;
        t["pads"][1]["note"] = 40;
        t["wave"] = {3, 2, 1};
        t.erase("old");
        Project merged = f.merge();
        CHECK(f.conflicts.empty());
        CHECK(*merged.findDevice(s.synth)->state == Json{{"wave", {3, 2, 1}}, {"pads", {{{"note", 36}, {"gain", -3}}, {{"note", 40}}}}, {"mine", true}});
        m["wave"] = {9, 9, 9};
        m["pads"][1]["note"] = 41;
        merged = f.merge();
        CHECK((*merged.findDevice(s.synth)->state)["wave"] == Json{3, 2, 1});
        CHECK((*merged.findDevice(s.synth)->state)["pads"][1]["note"] == 40);
        CHECK(f.conflictText() == "pads[1].note of device \"synth\" on \"Lead\" was changed on both sides\nwave of device \"synth\" on \"Lead\" was changed on both sides\n");
    }
    SECTION("entries of a state that come and go") {
        Project p = s.p;
        p.editDevice(s.synth)->state = Cow<Json>(Json{{"pads", {{"kick", {{"sample", "f1"}}}, {"snare", {{"sample", "f2"}}}, {"hat", {{"sample", "f3"}}}}}, {"old", 1}});
        Fork f(p);
        Json &m = f.mine.editDevice(s.synth)->state.edit(), &t = f.theirs.editDevice(s.synth)->state.edit();
        for (Json* side : {&m, &t}) {
            side->erase("old");
            (*side)["pads"]["ride"]["sample"] = "f4";
        }
        m["pads"]["clap"]["sample"] = "f5";
        m["pads"].erase("hat");
        t["pads"]["tom"]["sample"] = "f6";
        t["pads"].erase("snare");
        const auto pads = [&](const Project& q) {
            const Json& state = *q.findDevice(s.synth)->state;
            CHECK_FALSE(state.contains("old"));
            std::string text;
            for (const auto& pad : state["pads"].items()) text += pad.key() + ":" + pad.value()["sample"].get<std::string>() + " ";
            return text;
        };
        CHECK(pads(f.merge()) == "kick:f1 ride:f4 clap:f5 tom:f6 ");
        CHECK(f.conflicts.empty());

        t["pads"]["clap"]["sample"] = "f7";                     // added twice
        t["pads"]["hat"]["sample"] = "f8";                      // changed and removed
        m["pads"]["snare"]["sample"] = "f9";                    // removed and changed
        CHECK(pads(f.merge()) == "kick:f1 ride:f4 clap:f7 hat:f8 tom:f6 ");
        CHECK(f.conflictText() == "pads.clap of device \"synth\" on \"Lead\" was changed on both sides\npads.hat of device \"synth\" on \"Lead\" was changed on both sides\n"
                                  "pads.snare of device \"synth\" on \"Lead\" was changed on both sides\n");
    }
}

TEST_CASE("merge: automation") {
    const Sample s;
    Project p = s.p;
    must(replacePoints(p, s.volume, 0, beats(40), {{0, 0.0}, {beats(4), -6.0}, {beats(8), -3.0}, {beats(12), -9.0}, {beats(16), 0.0}}));
    const auto curve = [&](const Project& q) {
        std::string text;
        for (const auto& a : q.findLane(s.volume)->points) text += beatsText(a.pos) + ":" + numberText(a.value, 0) + " ";
        return text;
    };
    SECTION("points in different places") {
        Fork f(p);
        must(addPoint(f.mine, s.volume, {0, -20.0}));
        must(addPoint(f.mine, s.volume, {beats(30), -20.0}));
        must(removePoints(f.theirs, s.volume, {3}));
        const Project q = f.merge();
        CHECK(curve(q) == "0:-20 4:-6 8:-3 16:0 30:-20 ");
        CHECK(f.conflicts.empty());
    }
    SECTION("theirs draws a stretch anew: nothing of mine sticks out of it") {
        Fork f(p);
        must(addPoint(f.mine, s.volume, {beats(6), 12.0}));
        must(addPoint(f.mine, s.volume, {beats(16), -1.0}));
        must(replacePoints(f.theirs, s.volume, beats(4), beats(12), {{beats(4), -30.0}, {beats(9), -40.0}, {beats(12), -50.0}}));
        const Project q = f.merge();
        CHECK(curve(q).find("6:12") == std::string::npos);
        CHECK(q.findLane(s.volume)->points.back().value == -1.0);
        CHECK(f.conflictText() == "automation of volume on \"Lead\" was changed on both sides (1 position)\n");
    }
    SECTION("the same parameter automated twice") {
        Fork f(p);
        must(addPoint(f.mine, must(ensureLane(f.mine, s.bass, {{}, "pan"})), {0, -1.0}));
        must(addPoint(f.theirs, must(ensureLane(f.theirs, s.bass, {{}, "pan"})), {0, 1.0}));
        const Project q = f.merge();
        REQUIRE(q.findTrack(s.bass)->automation.size() == 1);
        CHECK(q.findTrack(s.bass)->automation[0]->points[0].value == 1.0);
        CHECK(f.conflictText() == "automation of pan on \"Bass\" was drawn on both sides\n");
    }
}

TEST_CASE("merge: references to what the other side removed") {
    const Sample s;
    Project p = s.p;
    const TrackId second = must(addTrack(p, {TrackType::fxReturn, "Delay"}));
    Fork f(p);
    must(setSend(f.mine, s.reverb, {second, -6.0}));
    must(setSend(f.theirs, second, {s.reverb, -6.0}));
    Project q = f.merge();
    CHECK(q.findTrack(s.reverb)->sends.empty());                // both together would be a feedback loop
    CHECK(q.findTrack(second)->sends.size() == 1);
    CHECK(f.conflicts.size() == 1);

    Fork g(p);
    Device comp = device("compressor");
    comp.state = Cow<Json>(Json{{"sidechain", s.bass.str()}});
    const DeviceId c = must(addDevice(g.mine, s.lead, comp, roleOf));
    must(setSend(g.mine, s.vox, {s.reverb, -6.0}));
    must(ensureLane(g.mine, s.vox, {{}, "send:" + s.reverb.str()}));
    must(removeTracks(g.theirs, {s.bass, s.reverb}));
    q = g.merge();
    CHECK_FALSE(q.findDevice(c)->state->contains("sidechain"));
    CHECK(q.findTrack(s.vox)->sends.empty());
    CHECK(q.findTrack(s.vox)->automation.empty());

    // A file that theirs took out of the song, but mine uses again.
    Project unused = s.p;
    must(removeClips(unused, {s.take, s.take2}));
    const MediaId file = unused.media[0].id;
    Fork h(unused);
    h.theirs.media.clear();
    h.mine.editTrack(s.lead)->volumeDb = -1.0;
    CHECK(h.merge().media.empty());
    NewAudioClip again;
    again.media = file;
    must(addAudioClip(h.mine, s.vox, again));
    CHECK(h.merge().media.size() == 1);
    h.mine = h.base;
    h.mine.editDevice(s.synth)->state.edit()["zones"] = {{{"sample", file.str()}}};
    CHECK(h.merge().media.size() == 1);
}

TEST_CASE("merge: the length of audio follows the merged tempo") {
    const Sample s;                                             // `take2` is unstretched, 8 s from beat 20, at 140 BPM
    const double seconds = [&] { const TempoMap t(s.p); const Clip& c = *s.p.findClip(s.take2); return t.ticksToSeconds(static_cast<double>(c.end())) - t.ticksToSeconds(static_cast<double>(c.start)); }();
    CHECK(seconds == Catch::Approx(8.0).margin(0.001));
    Fork f(s.p);
    NewAudioClip o;
    o.media = s.p.media[0].id;
    o.start = beats(60);
    o.stretch = StretchMode::off;
    const ClipId added = must(addAudioClip(f.mine, s.vox, o));
    must(resizeClip(f.mine, s.take2, Edge::end, beats(20) + beatsToTicks(140.0 / 60.0 * 5.0)));      // 5 s of it
    must(setTempo(f.theirs, beats(16), 70.0));
    const Project p = f.merge();
    CHECK(f.conflicts.empty());
    const TempoMap t(p);
    const auto lasts = [&](ClipId id) { const Clip& c = *p.findClip(id); return t.ticksToSeconds(static_cast<double>(c.end())) - t.ticksToSeconds(static_cast<double>(c.start)); };
    CHECK(lasts(added) == Catch::Approx(8.0).margin(0.001));
    CHECK(lasts(s.take2) == Catch::Approx(5.0).margin(0.001));
}

TEST_CASE("merge: things with the same number") {
    const Sample s;
    Fork f(s.p);
    f.theirs.nextId = f.base.nextId;                            // both take their ids from the same range
    must(addTrack(f.mine, {TrackType::instrument, "A"}));
    must(addTrack(f.theirs, {TrackType::instrument, "B"}));
    auto r = mergeProjects(f.base, f.mine, f.theirs);
    REQUIRE_FALSE(r);
    CHECK(r.error().code == "id_conflict");

    f.theirs = f.base;                                          // a marker and a track
    must(addMarker(f.theirs, 0, "M"));
    r = mergeProjects(f.base, f.mine, f.theirs);
    REQUIRE_FALSE(r);
    CHECK(r.error().code == "id_conflict");

    f.theirs = f.mine;                                          // the very same track
    f.theirs.editTrack(s.lead)->volumeDb = -1.0;
    CHECK(names(f.merge()) == "Band Lead Bass Vox A Reverb");

    // Notes: they get another number.
    f.mine = f.theirs = f.base;
    must(editNotes(f.mine, s.riff, [](MidiContent& m) { return addNotes(m, {note(70, 0, 1)}); }));
    must(editNotes(f.theirs, s.riff, [](MidiContent& m) { return addNotes(m, {note(80, 0, 1)}); }));
    must(editNotes(f.theirs, s.bassRiff, [](MidiContent& m) { return addNotes(m, {note(81, 0, 1)}); }));
    must(editNotes(f.mine, s.bassRiff, [](MidiContent& m) { return addNotes(m, {note(71, 0, 1)}); }));
    const Project p = f.merge();
    CHECK(pitches(p, s.riff) == "60@0 70@0 80@0 64@1 67@2 60@3 ");
    CHECK(pitches(p, s.bassRiff) == "60@0 71@0 81@0 64@1 67@2 60@3 ");

    CHECK(mergeProjects(f.base, f.mine, [] { Project other = Project::createEmpty(); other.master.edit().id = TrackId(77); return other; }()).error().code == "invalid_params");
}

TEST_CASE("merge: an earlier edit can be taken back while later work stays") {
    const Sample s;
    Project before = s.p;
    Project after = before;                                     // the edit: a new clip, a louder lead, a clip less
    const ClipId added = must(addMidiClip(after, s.bass, beats(16), beats(4), "AI"));
    after.editTrack(s.lead)->volumeDb = 3.0;
    after.editTrack(s.bass)->pan = 0.3;
    must(removeClips(after, {s.riff2}));
    Project now = after;                                        // later work
    must(moveClips(now, {{added, {}, beats(24)}}));
    now.editTrack(s.lead)->volumeDb = 1.0;
    must(addMidiClip(now, s.lead, beats(40), beats(4), "User"));

    std::vector<std::string> kept;
    const Project p = must(mergeProjects(after, before, now, &kept));
    CHECK(problemsIn(p) == "");
    CHECK(p.findTrack(s.lead)->volumeDb == 1.0);
    CHECK(p.findTrack(s.bass)->pan == 0.0);
    CHECK(clipsOn(p, s.lead) == "0+4 8+4 40+4");
    CHECK(clipsOn(p, s.bass) == "0+4 8+4 24+4");
    CHECK(kept.size() == 2);

    // The removed clip has come back and was changed since then: it is the same clip, not a second one.
    Project again = now;
    Clip back = *before.findClip(s.riff2);
    back.start = beats(12);
    again.editTrack(s.lead)->clips.insert(again.editTrack(s.lead)->clips.begin() + 1, Cow<Clip>(back));
    again.normalise();
    kept.clear();
    const Project q = must(mergeProjects(after, before, again, &kept));
    CHECK(problemsIn(q) == "");
    CHECK(clipsOn(q, s.lead) == "0+4 12+4 40+4");
    CHECK(kept.size() == 3);
}

// -------------------------------------------------------------------------------- random operations
namespace {

void randomEdits(Project& p, std::mt19937& random, int count) {
    for (int i = 0; i < count; ++i) static_cast<void>(randomEdit(p, random));
}

}  // namespace

TEST_CASE("merge: a change of one side only is that change") {
    const auto seed = GENERATE(range(1u, 41u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Project base = sampleSong();
    randomEdits(base, random, static_cast<int>(seed % 4) * 15);
    Project x = base;
    randomEdits(x, random, 5 + static_cast<int>(random() % 40));
    REQUIRE(problemsIn(x) == "");

    std::vector<std::string> conflicts;
    CHECK((json(must(mergeProjects(base, base, x, &conflicts))) == json(x)));
    CHECK((json(must(mergeProjects(base, x, base, &conflicts))) == json(x)));
    CHECK((json(must(mergeProjects(base, x, deepCopy(base), &conflicts))) == json(x)));
    CHECK((json(must(mergeProjects(base, x, x, &conflicts))) == json(x)));
    Project more = x;                                           // the same edits on both sides, and something else
    more.author = "somebody";
    for (auto& t : more.tracks)
        if (base.findTrack(t->id)) t.edit().midiInput = "keys";
    CHECK((json(must(mergeProjects(base, more, x, &conflicts))) == json(more)));
    CHECK((json(must(mergeProjects(base, x, more, &conflicts))) == json(more)));
    CHECK(conflicts.empty());
    CHECK(diffProjects(base, x).empty() == (json(base) == json(x)));
    CHECK(diffProjects(x, deepCopy(x)).empty());

    // Now with something small on the other side that the random edits never touch, so that nothing can be
    // taken over as a whole.
    const auto touch = [&](Project p) {
        p.author = "somebody";
        for (const auto& t : base.tracks)
            if (Track* own = p.editTrack(t->id)) own->midiInput = "keys";
        for (const auto& t : base.tracks)
            for (const auto& c : t->clips)
                if (Clip* own = p.editClip(c->id)) own->color = 7;
        for (const auto& t : base.tracks)
            for (const auto& d : t->devices)
                if (Device* own = p.editDevice(d->id)) own->params["touched"] = 1.0;
        return p;
    };
    const Project touched = touch(base);
    const std::string expected = json(touch(x));
    for (const bool xIsTheirs : {true, false}) {
        conflicts.clear();
        Project merged = must(xIsTheirs ? mergeProjects(base, touched, x, &conflicts) : mergeProjects(base, x, touched, &conflicts));
        restoreChains(merged, roleOf);
        INFO("x is theirs: " << xIsTheirs);
        CHECK(problemsIn(merged) == "");
        // Whatever x removed is either gone, or stays because the other side changed it.
        const bool removed = std::any_of(conflicts.begin(), conflicts.end(), [](const std::string& c) { return c.find("removed on the other") != std::string::npos; });
        if (xIsTheirs || !removed) CHECK((json(merged) == expected));
        for (const auto& c : conflicts) UNSCOPED_INFO(c);
        CHECK((removed || conflicts.empty()));
    }
}

TEST_CASE("merge: random edits on both sides") {
    const auto seed = GENERATE(range(1u, 61u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Project base = sampleSong();
    randomEdits(base, random, static_cast<int>(seed % 3) * 20);
    Fork f(base);
    randomEdits(f.mine, random, 3 + static_cast<int>(random() % 30));
    randomEdits(f.theirs, random, 3 + static_cast<int>(random() % 30));
    const Project merged = f.merge();
    Fork unshared = f;                                          // comparing values instead of pointers
    unshared.mine = deepCopy(f.mine);
    unshared.theirs = deepCopy(f.theirs);
    CHECK((json(unshared.merge()) == json(merged)));
    std::swap(unshared.mine, unshared.theirs);
    unshared.merge();

    // Tracks that only one side knows are in the result as they were.
    for (const Project* side : {&f.mine, &f.theirs})
        for (const auto& t : side->tracks)
            if (!base.findTrack(t->id)) CHECK(merged.findTrack(t->id) != nullptr);
    // What both sides left alone is unchanged.
    for (const auto& t : base.tracks) {
        const auto same = [&](const Project& p) { const int i = p.trackIndex(t->id); return i >= 0 && p.tracks[static_cast<std::size_t>(i)].same(t); };
        if (same(f.mine) && same(f.theirs)) CHECK(same(merged));
    }
}

TEST_CASE("merge: any edit can be taken back from the middle of the history") {
    const auto seed = GENERATE(range(1u, 31u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Document doc(sampleSong());
    while (doc.history().size() < 12) static_cast<void>(doc.edit({"random"}, [&](Project& p) { return randomEdit(p, random); }));
    for (const auto& entry : doc.history()) {
        Project merged = must(mergeProjects(*entry.after, *entry.before, doc.project()));
        restoreChains(merged, roleOf);
        CHECK(problemsIn(merged) == "");
    }
    // The newest one: exactly the state before it.
    const auto& last = doc.history().back();
    CHECK((json(must(mergeProjects(*last.after, *last.before, doc.project()))) == json(*last.before)));
}
