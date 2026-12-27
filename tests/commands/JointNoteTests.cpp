// Exact notes across clips, as an AI or a script would address them.
#include "Rig.h"

#include <string>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("explicit joint note commands collapse linked copies and reject stale or locked targets atomically", "[joint]") {
    Rig r;
    r.ok("track_add", {{"name", "Left"}});
    r.ok("track_add", {{"name", "Right"}});
    r.ok("notes_write", {{"track", "Left"}, {"notes", Json::array({Json{{"at", "1:2"}, {"p", "C4"}, {"v", 90}, {"len", 0.5}}})}});
    const auto first = r.track("Left").clips.front()->id.str();
    r.ok("clip_duplicate", {{"clip", first}, {"linked", true}, {"to_track", "Right"}, {"to", "2"}});
    const auto second = r.track("Right").clips.front()->id.str();
    const auto id = r.clip(first).midi->notes.front().id.str();
    const Json both{{first, Json::array({id, id})}, {second, Json::array({id})}};
    const int before = r.steps();
    r.ok("notes_edit_selection", {{"notes_by_clip", both}, {"semitones", 2}, {"beats", 0.25}, {"velocity_delta", 7}});
    CHECK(r.steps() == before + 1);
    for (const auto& clip : {first, second}) {
        const Note& note = r.clip(clip).midi->notes.front();
        CHECK(note.pitch == 62);
        CHECK(note.start == 5 * kTicks16th);
        CHECK(note.length == 2 * kTicks16th);
        CHECK(note.velocity == 97);
    }
    CHECK(r.clip(first).midi.same(r.clip(second).midi));
    REQUIRE(r.session.document().undo());
    CHECK(r.clip(first).midi->notes.front().pitch == 60);
    r.fails("notes_edit_selection", {{"notes_by_clip", {{first, Json::array({id})}, {second, Json::array({"n999999"})}}}, {"delete", true}});
    r.fails("notes_edit_selection", {{"notes_by_clip", Json::object()}, {"delete", true}});
    r.fails("notes_edit_selection", {{"notes_by_clip", {{first, Json::array()}}}, {"delete", true}});
    r.fails("notes_edit_selection", {{"notes_by_clip", both}, {"velocity", 100}, {"velocity_delta", -10}});
    r.fails("notes_edit_selection", {{"notes_by_clip", both}, {"semitones", 2}, {"delete", true}});
    r.click("track_lock", {{"track", "Right"}});
    const Json onlyLeft{{first, Json::array({id})}};
    CHECK(r.fails("notes_edit_selection", {{"notes_by_clip", onlyLeft}, {"semitones", 2}}).code == "locked");
    CHECK(r.clickFails("notes_edit_selection", {{"notes_by_clip", onlyLeft}, {"delete", true}}).code == "locked");
}
