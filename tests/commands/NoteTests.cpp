// Notes: written as text, changed, generated.
#include "Rig.h"

#include <algorithm>
#include <set>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::vector<int> pitches(const Track& t) {
    std::vector<int> out;
    for (const auto& c : t.clips) visitClipNotes(*c, [&](const Note& n, Tick, Tick) { out.push_back(n.pitch); });
    return out;
}

std::vector<Tick> starts(const Track& t) {
    std::vector<Tick> out;
    for (const auto& c : t.clips) visitClipNotes(*c, [&](const Note&, Tick start, Tick) { out.push_back(start); });
    return out;
}

void keys(Rig& rig, const char* text) {
    rig.ok("track_add", {{"name", "Keys"}, {"sound", "poly"}});
    rig.ok("notes_write", {{"track", "Keys"}, {"text", text}});
}

}  // namespace

TEST_CASE("notes that are read can be written back without a change") {
    Rig rig;
    keys(rig, "lead/8: C4 E4 G4:2 B4 A4 G4 E4 | % \nchords/2: Am F | G C");
    rig.ok("notes_read", {{"track", "Keys"}});
    const std::string text = rig.text;
    CHECK(contains(text, "C4"));
    const auto before = rig.session.document().snapshot();
    rig.ok("notes_write", {{"text", text}});
    CHECK(diffProjects(*before, rig.song()).empty());

    // A mistake names the place and leaves the song alone.
    const auto error = rig.fails("notes_write", {{"track", "Keys"}, {"text", "lead/8: C4 E4 X9 G4"}});
    CHECK(contains(error.message + error.hint, "X9"));
}

TEST_CASE("one bar is rewritten and the others stay") {
    Rig rig;
    keys(rig, "lead/4: C4 C4 C4 C4 | D4 D4 D4 D4 | E4 E4 E4 E4");
    rig.ok("notes_write", {{"track", "Keys"}, {"bars", "2"}, {"text", "lead/2: G4 A4"}});
    CHECK(pitches(rig.track("Keys")) == std::vector<int>{60, 60, 60, 60, 67, 69, 64, 64, 64, 64});
    rig.ok("notes_write", {{"track", "Keys"}, {"bars", "3"}, {"mode", "merge"}, {"text", "lead/1: C5"}});
    CHECK(pitches(rig.track("Keys")).size() == 11);
}

TEST_CASE("notes are transformed") {
    Rig rig;
    keys(rig, "lead/8: C4 D4 E4 F4 G4 A4 C5 -");
    const auto played = pitches(rig.track("Keys"));

    rig.ok("notes_transform", Json::parse(R"({"track":"Keys","ops":[{"op":"transpose","semitones":2}]})"));
    CHECK(pitches(rig.track("Keys")).front() == 62);
    rig.ok("notes_transform", Json::parse(R"({"track":"Keys","ops":[{"op":"transpose","semitones":-2},{"op":"shift","by":"1/16"}]})"));
    CHECK(starts(rig.track("Keys")).front() == kTicks16th);
    rig.ok("notes_transform", Json::parse(R"({"track":"Keys","ops":[{"op":"quantize","grid":"1/4"}]})"));
    for (const Tick t : starts(rig.track("Keys"))) CHECK(t % kTicksPerBeat == 0);
    REQUIRE(rig.session.document().undo());
    REQUIRE(rig.session.document().undo());
    REQUIRE(rig.session.document().undo());
    CHECK(pitches(rig.track("Keys")) == played);

    rig.ok("notes_reverse", {{"track", "Keys"}});
    CHECK(pitches(rig.track("Keys")).front() == 72);
    rig.ok("notes_velocity", {{"track", "Keys"}, {"velocity", 90}});
    for (const auto& n : rig.track("Keys").clips.front()->midi->notes) CHECK(n.velocity == 90);
    rig.ok("notes_humanize", {{"track", "Keys"}, {"seed", 4}});
    CHECK(pitches(rig.track("Keys")).size() == played.size());
    rig.ok("notes_transform", Json::parse(R"({"track":"Keys","ops":[{"op":"remove"}]})"));
    CHECK(pitches(rig.track("Keys")).empty());
}

TEST_CASE("chords, a bass below them and drums are generated") {
    Rig rig;
    rig.ok("song_edit", Json::parse(R"({"ops":[{"op":"key","key":"A minor"}]})"));
    rig.ok("track_edit", Json::parse(R"({"ops":[{"op":"add","name":"Pad","sound":"poly"},{"op":"add","name":"Bass","sound":"poly"},{"op":"add","name":"Drums","sound":"drums"}]})"));
    rig.ok("generate", {{"kind", "chords"}, {"chords", "Am F C G"}, {"style", "pad"}, {"track", "Pad"}, {"bars", "1-4"}});
    CHECK(rig.track("Pad").clips.size() == 1);

    // The chords are voiced with inversions; the bass that follows them still plays their roots.
    rig.ok("generate", {{"kind", "bass"}, {"from", "Pad"}, {"style", "roots"}, {"track", "Bass"}, {"bars", "1-4"}, {"seed", 1}});
    std::vector<int> roots(4, -1);
    for (const auto& c : rig.track("Bass").clips)
        visitClipNotes(*c, [&](const Note& n, Tick start, Tick) {
            int& root = roots[static_cast<std::size_t>(std::clamp<Tick>(start / (4 * kTicksPerBeat), 0, 3))];
            if (root < 0) root = n.pitch % 12;
        });
    CHECK(roots == std::vector<int>{9, 5, 0, 7});

    rig.ok("generate", {{"kind", "drums"}, {"style", "house"}, {"track", "Drums"}, {"bars", "1-4"}, {"seed", 3}});
    const auto once = pitches(rig.track("Drums"));
    CHECK(once.size() > 30);
    rig.ok("generate", {{"kind", "drums"}, {"style", "house"}, {"track", "Drums"}, {"bars", "1-4"}, {"seed", 3}});
    CHECK(pitches(rig.track("Drums")) == once);         // the same number, the same beat

    // Without a track nothing changes: the notes come back as text.
    const auto before = rig.revision();
    rig.ok("generate", {{"kind", "chords"}, {"chords", "Dm7 G7 Cmaj7"}});
    CHECK(rig.revision() == before);
    CHECK_FALSE(rig.text.empty());
    CHECK_FALSE(rig.fails("generate", {{"kind", "chords"}, {"chords", "Am Hx"}}).message.empty());
}
