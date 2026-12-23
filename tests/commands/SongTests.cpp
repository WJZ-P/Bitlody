// Song, tracks and clips: what a call does, that one call is one undo step, and what is said when it cannot work.
#include "Rig.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

constexpr Tick kBar = kTicksPerBeat * 4;

int notesBetween(const Track& t, Tick from, Tick to) {
    int count = 0;
    for (const auto& c : t.clips) visitClipNotes(*c, [&](const Note&, Tick start, Tick) { count += start >= from && start < to; });
    return count;
}

int firstPitch(const Clip& c) { return c.midi->notes.empty() ? -1 : c.midi->notes.front().pitch; }

// A small band to work on: drums and bass over four bars.
void band(Rig& rig) {
    rig.ok("track_edit", Json::parse(R"({"ops":[{"op":"add","name":"Drums","sound":"drums"},{"op":"add","name":"Bass","sound":"poly"},{"op":"add","name":"Space","type":"return","sound":"reverb"}]})"));
    rig.ok("notes_write", Json::parse(R"({"text":"[Drums]\nkick/16: X--- ---- X--- ---- | %x3\n[Bass]\nbass/8: A1 - A1 A2 - A1 G1 A1 | % | F1 - F1 F2 - F1 E1 F1 | %"})"));
}

}  // namespace

TEST_CASE("tempo, meter, key and sections of a song") {
    Rig rig;
    rig.ok("song_edit", Json::parse(R"({"ops":[{"op":"tempo","bpm":96},{"op":"tempo","bpm":140,"at":"5"},{"op":"meter","meter":"3/4"},{"op":"key","key":"F# dorian"},{"op":"swing","amount":"30%"},
        {"op":"section","name":"intro","bars":"1-4"},{"op":"section","name":"verse","bars":"5-12"}]})"));
    const Project& p = rig.song();
    REQUIRE(p.tempo.size() == 2);
    CHECK(p.tempo[0].bpm == 96.0);
    CHECK(p.tempo[1].bpm == 140.0);
    CHECK(p.meters.front().num == 3);
    CHECK(p.key.root == 6);
    CHECK(p.key.scale == "dorian");
    CHECK(p.swing == Catch::Approx(0.3));
    REQUIRE(p.markers.size() == 2);
    CHECK(p.markers[1].name == "verse");
    CHECK(rig.steps() == 1);                            // all of it is one step

    // Sections can be used wherever bars are asked for.
    rig.ok("song_edit", {{"ops", {{{"op", "duplicate"}, {"bars", "intro"}, {"times", 2}}}}});
    CHECK(rig.song().markers.size() >= 2);
    REQUIRE(rig.session.document().undo());
    REQUIRE(rig.session.document().undo());
    CHECK(rig.song().markers.empty());
    CHECK(rig.song().tempo.size() == 1);

    CHECK_FALSE(rig.fails("song_edit", {{"ops", {{{"op", "tempo"}, {"bpm", "fast"}}}}}).hint.empty());
    CHECK_FALSE(rig.fails("song_edit", {{"ops", {{{"op", "key"}, {"key", "H minor"}}}}}).message.empty());
    // One bad operation takes back the good ones before it.
    rig.fails("song_edit", {{"ops", {{{"op", "tempo"}, {"bpm", 100}}, {{"op", "meter"}, {"meter", "4/5"}}}}});
    CHECK(rig.song().tempo.front().bpm == 120.0);
}

TEST_CASE("time is inserted and deleted on all tracks") {
    Rig rig;
    band(rig);
    const auto end = [&] { return rig.song().contentEnd(); };
    REQUIRE(end() == 4 * kBar);
    rig.ok("time_insert", {{"at", "3"}, {"length", "2 bars"}});
    CHECK(end() == 6 * kBar);
    for (const char* name : {"Drums", "Bass"}) CHECK(notesBetween(rig.track(name), 2 * kBar, 4 * kBar) == 0);
    rig.ok("time_delete", {{"bars", "3-4"}});
    CHECK(end() == 4 * kBar);
    CHECK(notesBetween(rig.track("Bass"), 2 * kBar, 4 * kBar) > 0);
    rig.ok("time_duplicate", {{"bars", "1-4"}, {"times", 3}});
    CHECK(end() == 16 * kBar);
}

TEST_CASE("tracks are added, changed, grouped and removed") {
    Rig rig;
    band(rig);
    REQUIRE(rig.song().tracks.size() == 3);
    rig.ok("track_edit", Json::parse(R"({"ops":[{"op":"set","track":"Bass","volume":"-9dB","pan":"20R","color":"blue","sends":{"Space":"-12dB"}},{"op":"set","track":["Drums","Bass"],"mute":true}]})"));
    CHECK(rig.track("Bass").volumeDb == Catch::Approx(-9.0));
    CHECK(rig.track("Bass").pan == Catch::Approx(0.2));
    REQUIRE(rig.track("Bass").sends.size() == 1);
    CHECK(rig.track("Bass").sends[0].levelDb == Catch::Approx(-12.0));
    CHECK(rig.track("Drums").mute);
    CHECK(rig.track("Bass").mute);
    rig.ok("track_unmute_all");
    CHECK_FALSE(rig.track("Bass").mute);

    rig.ok("track_group", Json::parse(R"({"track":["Drums","Bass"],"name":"Rhythm"})"));
    const TrackId group = rig.track("Rhythm").id;
    CHECK(rig.track("Drums").parent == group);
    CHECK(rig.track("Bass").parent == group);
    rig.ok("track_ungroup", {{"track", "Rhythm"}});
    CHECK_FALSE(rig.track("Bass").parent);

    rig.ok("track_duplicate", {{"track", "Bass"}, {"name", "Bass 2"}});
    CHECK(rig.track("Bass 2").clips.size() == rig.track("Bass").clips.size());
    CHECK(rig.track("Bass 2").id != rig.track("Bass").id);
    rig.ok("track_move", {{"track", "Bass 2"}, {"before", "Drums"}});
    CHECK(rig.song().tracks.front()->name == "Bass 2");
    rig.ok("track_remove", {{"track", "Bass 2"}});
    CHECK(rig.song().tracks.size() == 3);

    // A typo is answered with the names that exist.
    CHECK(contains(rig.fails("track_mute", {{"track", "Bas"}}).message + rig.fails("track_mute", {{"track", "Bas"}}).hint, "Bass"));
    CHECK_FALSE(rig.fails("track_add", {{"name", "X"}, {"sound", "no such sound at all"}}).message.empty());
}

TEST_CASE("an AI asks before it deletes the work of the user, once for all of it") {
    Rig rig;
    for (const char* name : {"Bass", "Lead"}) {
        rig.click("track_add", {{"name", name}});
        rig.click("notes_write", {{"text", std::string("[") + name + "]\nbass/4: C2 C2 C2 C2"}});
    }
    const Json both = {{"track", Json::array({"Bass", "Lead"})}};
    const Error refusal = rig.fails("track_remove", both);
    CHECK(refusal.code == "needs_ok");
    CHECK(contains(refusal.message, "Bass"));
    CHECK(contains(refusal.message, "Lead"));
    CHECK(rig.song().tracks.size() == 2);
    const std::size_t at = refusal.hint.find("\"confirm\": \"");
    REQUIRE(at != std::string::npos);
    const std::size_t begin = at + 12;
    Json agreed = both;
    agreed["confirm"] = refusal.hint.substr(begin, refusal.hint.find('"', begin) - begin);
    rig.ok("track_remove", agreed);
    CHECK(rig.song().tracks.empty());

    rig.ok("track_add", {{"name", "Pad"}});                    // its own work needs no question
    rig.ok("notes_write", {{"text", "[Pad]\nbass/4: C2 C2 C2 C2"}});
    rig.ok("track_remove", {{"track", "Pad"}});
}

TEST_CASE("an AI leaves locked tracks alone") {
    Rig rig;
    band(rig);
    rig.click("track_lock", {{"track", "Bass"}});
    REQUIRE(rig.track("Bass").locked);
    rig.fails("track_set", {{"track", "Bass"}, {"volume", "-3dB"}});
    rig.fails("notes_write", {{"text", "[Bass]\nbass/4: C2 C2 C2 C2"}});
    rig.fails("clip_clear_range", {{"track", "Bass"}, {"bars", "1-2"}});
    rig.fails("track_remove", {{"track", "Bass"}});
    rig.click("track_set", {{"track", "Bass"}, {"volume", "-3dB"}});         // the user may
    CHECK(rig.track("Bass").volumeDb == Catch::Approx(-3.0));
}

TEST_CASE("clips are moved, copied, looped, cut and joined") {
    Rig rig;
    band(rig);
    REQUIRE(rig.track("Bass").clips.size() == 1);
    const std::string clip = rig.track("Bass").clips.front()->id.str();

    rig.ok("clip_duplicate", {{"clip", clip}, {"times", 2}, {"linked", true}});
    REQUIRE(rig.track("Bass").clips.size() == 3);
    CHECK(rig.track("Bass").clips[1]->start == 4 * kBar);
    CHECK(rig.track("Bass").clips[2]->start == 8 * kBar);
    // Linked copies follow.
    rig.ok("notes_transform", {{"clip", clip}, {"ops", {{{"op", "transpose"}, {"semitones", 12}}}}});
    CHECK(firstPitch(*rig.track("Bass").clips[2]) == firstPitch(*rig.track("Bass").clips[0]));
    const std::string copy = rig.track("Bass").clips[1]->id.str();
    rig.ok("clip_make_unique", {{"clip", copy}});
    rig.ok("notes_transpose", {{"clip", copy}, {"semitones", -12}});
    CHECK(firstPitch(*rig.track("Bass").clips[1]) == firstPitch(*rig.track("Bass").clips[0]) - 12);

    rig.ok("clip_split", {{"clip", clip}, {"at", "3"}});
    CHECK(rig.track("Bass").clips.size() == 4);
    CHECK(rig.track("Bass").clips[0]->length == 2 * kBar);
    rig.ok("clip_join", {{"clip", Json::array({rig.track("Bass").clips[0]->id.str(), rig.track("Bass").clips[1]->id.str()})}});
    CHECK(rig.track("Bass").clips.size() == 3);
    CHECK(rig.track("Bass").clips[0]->length == 4 * kBar);

    rig.ok("clip_clear_range", {{"track", "Bass"}, {"bars", "5-12"}});
    CHECK(rig.track("Bass").clips.size() == 1);
    rig.ok("clip_loop", {{"clip", rig.track("Bass").clips[0]->id.str()}, {"length", "2 bars"}, {"end", "17"}});
    CHECK(rig.track("Bass").clips[0]->end() == 16 * kBar);
    rig.ok("clip_move", {{"clip", rig.track("Bass").clips[0]->id.str()}, {"to", "5"}});
    CHECK(rig.track("Bass").clips[0]->start == 4 * kBar);

    rig.fails("clip_move", {{"clip", "c9999"}, {"to", "5"}});
    rig.fails("clip_add", {{"track", "Bass"}, {"file", "/no/such/file.wav"}});
}

TEST_CASE("the selection stands in for a missing target, for the user only") {
    Rig rig;
    band(rig);
    rig.session.editor().track = rig.track("Bass").id;
    rig.click("track_mute", {});
    CHECK(rig.track("Bass").mute);
    CHECK_FALSE(rig.track("Drums").mute);

    rig.session.editor().clips = {rig.track("Bass").clips.front()->id};
    rig.click("edit_copy");
    rig.session.engine().setPosition(8 * kBar);
    rig.click("edit_paste");
    CHECK(rig.track("Bass").clips.size() == 2);
    rig.click("edit_delete");                           // what was pasted is selected
    CHECK(rig.track("Bass").clips.size() == 1);
}
