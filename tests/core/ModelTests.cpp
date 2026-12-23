#include "core/Document.h"
#include "core/Music.h"
#include "core/ProjectJson.h"
#include "core/TempoMap.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;

namespace {

Project songWithClip(ClipId& clipId) {
    Project p = Project::createEmpty();
    Track t;
    t.id = p.makeId<TrackId>();
    t.name = "Lead";
    Clip c;
    c.id = clipId = p.makeId<ClipId>();
    c.length = kTicksPerBeat * 4;
    t.clips.emplace_back(c);
    p.tracks.emplace_back(t);
    return p;
}

Note note(int pitch, double start, double length) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.start = beatsToTicks(start);
    n.length = beatsToTicks(length);
    return n;
}

}  // namespace

TEST_CASE("ids print with a prefix and reject other kinds") {
    CHECK(TrackId(3).str() == "t3");
    CHECK(TrackId::parse("t3") == TrackId(3));
    CHECK_FALSE(TrackId::parse("c3").has_value());
    CHECK_FALSE(TrackId::parse("t").has_value());
    CHECK_FALSE(TrackId::parse("t3x").has_value());
    CHECK_FALSE(TrackId::parse("t0").has_value());
}

TEST_CASE("copies of a project are independent") {
    ClipId clip;
    Project a = songWithClip(clip);
    Project b = a;
    CHECK(a.tracks[0].same(b.tracks[0]));
    REQUIRE(b.editMidi(clip, [](MidiContent& m) { m.notes.push_back(note(60, 0, 1)); }));
    CHECK(a.findClip(clip)->midi->notes.empty());
    CHECK(b.findClip(clip)->midi->notes.size() == 1);
    CHECK(b.findClip(clip)->midi->notes[0].id);
}

TEST_CASE("linked clips share edits") {
    ClipId first;
    Project p = songWithClip(first);
    p.editClip(first)->linkGroup = 7;
    Clip copy = *p.findClip(first);
    copy.id = p.makeId<ClipId>();
    copy.start = kTicksPerBeat * 4;
    p.tracks[0].edit().clips.emplace_back(copy);
    p.editMidi(first, [](MidiContent& m) { m.notes.push_back(note(64, 1, 1)); });
    CHECK(p.findClip(copy.id)->midi->notes.size() == 1);
    CHECK(p.findClip(copy.id)->midi.same(p.findClip(first)->midi));
}

TEST_CASE("visitClipNotes applies offset, loop and clip end") {
    Clip c;
    c.start = beatsToTicks(8);
    c.length = beatsToTicks(5);
    c.offset = beatsToTicks(1);
    c.loop = true;
    c.loopLength = beatsToTicks(2);
    auto& notes = c.midi.edit().notes;
    notes = {note(60, 0, 0.5), note(62, 1, 4), note(64, 3, 1)};
    std::vector<std::tuple<int, double, double>> heard;
    visitClipNotes(c, [&](const Note& n, Tick s, Tick l) { heard.emplace_back(n.pitch, ticksToBeats(s), ticksToBeats(l)); });
    const std::vector<std::tuple<int, double, double>> expected = {{62, 8, 1}, {60, 9, 0.5}, {62, 10, 1}, {60, 11, 0.5}, {62, 12, 1}};
    CHECK(heard == expected);

    c.loop = false;
    c.offset = beatsToTicks(1);
    heard.clear();
    visitClipNotes(c, [&](const Note& n, Tick s, Tick l) { heard.emplace_back(n.pitch, ticksToBeats(s), ticksToBeats(l)); });
    const std::vector<std::tuple<int, double, double>> plain = {{62, 8, 4}, {64, 10, 1}};
    CHECK(heard == plain);
}

TEST_CASE("undo, redo, merging and session state") {
    ClipId clip;
    Document doc(songWithClip(clip));
    const TrackId track = doc.project().tracks[0]->id;
    int events = 0;
    const auto connection = doc.changed.connect([&](const DocumentChange&) { ++events; });

    for (int i = 1; i <= 5; ++i)
        REQUIRE(doc.edit({"Volume", Actor::user(), "vol"}, [&](Project& p) -> Result<void> { p.editTrack(track)->volumeDb = -i; return {}; }));
    CHECK(doc.history().size() == 1);
    doc.endGesture();
    REQUIRE(doc.edit({"Volume", Actor::user(), "vol"}, [&](Project& p) -> Result<void> { p.editTrack(track)->volumeDb = -9; return {}; }));
    CHECK(doc.history().size() == 2);

    REQUIRE(doc.edit({"Loop", Actor::user(), {}, false}, [](Project& p) -> Result<void> { p.loop.enabled = true; p.master.edit().height = p.tracks[0].edit().height = 44; return {}; }));
    CHECK(doc.history().size() == 2);
    REQUIRE(doc.undo());
    CHECK(doc.project().findTrack(track)->volumeDb == -5);
    CHECK(doc.project().loop.enabled);          // not touched by undo
    CHECK(doc.project().tracks[0]->height == 44);
    CHECK(doc.project().master->height == 44);
    REQUIRE(doc.undo());
    CHECK(doc.project().findTrack(track)->volumeDb == 0);
    CHECK_FALSE(doc.undo());
    CHECK_FALSE(doc.isModified());
    REQUIRE(doc.redo());
    CHECK(doc.isModified());
    CHECK(doc.project().findTrack(track)->volumeDb == -5);
    CHECK(events == 10);

    const auto failed = doc.edit({"Bad"}, [](Project& p) -> Result<void> { p.name = "broken"; return makeError("nope", "no"); });
    CHECK_FALSE(failed);
    CHECK(doc.project().name == "Untitled");
}

TEST_CASE("groups become one undo step") {
    Document doc;
    doc.beginGroup({"AI edit", Actor::ai("Claude")});
    for (int i = 0; i < 3; ++i)
        REQUIRE(doc.edit({"step"}, [i](Project& p) -> Result<void> { p.name = std::to_string(i); return {}; }));
    doc.endGroup();
    REQUIRE(doc.history().size() == 1);
    CHECK(doc.history()[0].actor.isAi());
    CHECK(doc.project().name == "2");
    doc.undo();
    CHECK(doc.project().name == "Untitled");
}

TEST_CASE("what an open group has changed is not settled yet") {
    Document doc;
    const auto name = [&](const char* text) { REQUIRE(doc.edit({"Name"}, [text](Project& p) -> Result<void> { p.name = text; return {}; })); };
    name("before");
    const auto before = doc.snapshot();
    CHECK(doc.settled() == before);
    doc.beginGroup({"Drag"});
    name("moving");
    CHECK(doc.project().name == "moving");
    CHECK(doc.settled() == before);
    doc.cancelGroup();
    CHECK(doc.settled() == before);
    doc.beginGroup({"Drag"});
    name("moved");
    doc.endGroup();
    CHECK(doc.settled()->name == "moved");
}

TEST_CASE("tempo map converts both ways") {
    const TempoMap map({{0, 120, false}, {beatsToTicks(4), 60, true}, {beatsToTicks(8), 120, false}}, {{0, 4, 4}, {beatsToTicks(8), 3, 4}});
    CHECK(map.ticksToSeconds(static_cast<double>(beatsToTicks(4))) == Catch::Approx(2.0));
    // Linear ramp from 60 to 120 over 4 beats: 4 * ln(2) seconds.
    CHECK(map.ticksToSeconds(static_cast<double>(beatsToTicks(8))) == Catch::Approx(2.0 + 4.0 * std::log(2.0)));
    CHECK(map.bpmAt(static_cast<double>(beatsToTicks(6))) == Catch::Approx(90.0));
    for (double beat = 0; beat < 20; beat += 0.37) {
        const double t = beat * kTicksPerBeat;
        CHECK(map.secondsToTicks(map.ticksToSeconds(t)) == Catch::Approx(t).margin(1e-6));
    }
    CHECK(map.format(beatsToTicks(8)) == "3.1.1");
    CHECK(map.format(beatsToTicks(11.25)) == "4.1.2");
    CHECK(map.barStart(3) == beatsToTicks(11));
    CHECK(map.barIndexAt(beatsToTicks(10.9)) == 2);
    CHECK(map.parse("4.1.2") == beatsToTicks(11.25));
    CHECK_FALSE(map.parse("0").has_value());
    CHECK_FALSE(map.parse("2.x").has_value());
}

TEST_CASE("songs survive a round trip through JSON") {
    ClipId clip;
    Project p = songWithClip(clip);
    p.name = "\xE6\xB5\x8B\xE8\xAF\x95";
    p.key = {9, "minor"};
    p.editMidi(clip, [](MidiContent& m) {
        m.notes = {note(60, 0, 1), note(67, 1.5, 0.25)};
        m.notes[1].chance = 50;
        m.controls.push_back({0, 1, 64});
    });
    Device d;
    d.id = p.makeId<DeviceId>();
    d.type = "chip";
    d.params["duty"] = 0.25;
    p.tracks[0].edit().devices.emplace_back(d);
    p.tracks[0].edit().locked = true;
    p.midiMap.push_back({"Launchkey", 1, 21, p.tracks[0]->id, {d.id, "duty"}, 0.2, 0.9});
    const Json j = projectToJson(p);
    const auto back = projectFromJson(Json::parse(prettyJson(j)));
    REQUIRE(back);
    CHECK(projectToJson(*back).dump() == [&] { Json k = j; k["nextId"] = back->nextId; return k.dump(); }());
    CHECK(back->findClip(clip)->midi->notes[1].chance == 50);
    REQUIRE(back->midiMap.size() == 1);
    CHECK(back->midiMap[0].target == ParamRef{d.id, "duty"});
    CHECK(back->tracks[0]->locked);
    Project without = *back;
    without.tracks[0].edit().devices.clear();
    without.normalise();
    CHECK(without.midiMap.empty());             // mappings of removed devices go away
    CHECK_FALSE(projectFromJson(Json::object()));
    Json newer = j;
    newer["version"] = 99;
    CHECK(projectFromJson(newer).error().code == "newer_file");
}

TEST_CASE("note names, scales and chords") {
    CHECK(noteName(60) == "C4");
    CHECK(noteName(61, true) == "Db4");
    CHECK(parseNoteName("C4") == 60);
    CHECK(parseNoteName("Cb4") == 59);
    CHECK(parseNoteName("B#3") == 60);
    CHECK(parseNoteName("f#-1") == 6);
    CHECK(parseNoteName("72") == 72);
    CHECK_FALSE(parseNoteName("H4").has_value());
    CHECK_FALSE(parseNoteName("C12").has_value());
    for (int i = 0; i < 128; ++i) CHECK(parseNoteName(noteName(i)) == i);

    CHECK(inScale(63, 0, "minor"));
    CHECK_FALSE(inScale(64, 0, "minor"));
    CHECK(snapToScale(61, 0, "major") == 60);
    CHECK(stepInScale(60, 2, 0, "major") == 64);
    CHECK(stepInScale(60, -1, 0, "major") == 59);
    CHECK(stepInScale(60, 7, 0, "major") == 72);

    CHECK(parseChord("Am7")->intervals == std::vector<int>{0, 3, 7, 10});
    CHECK(parseChord("Cmaj7")->intervals == std::vector<int>{0, 4, 7, 11});
    CHECK(parseChord("F#m7b5")->root == 6);
    CHECK(parseChord("F#m7b5")->intervals == std::vector<int>{0, 3, 6, 10});
    CHECK(parseChord("Bbsus4")->intervals == std::vector<int>{0, 5, 7});
    CHECK(parseChord("C/E")->bass == 4);
    CHECK(parseChord("G7#9")->intervals == std::vector<int>{0, 4, 7, 10, 15});
    CHECK(parseChord("C6/9")->intervals == std::vector<int>{0, 4, 7, 9, 14});
    CHECK_FALSE(parseChord("Xm").has_value());
    CHECK_FALSE(parseChord("Cfoo").has_value());
    CHECK(detectChord({57, 60, 64}) == "Am");
    CHECK(detectChord({52, 60, 67}) == "C/E");
}
