// Track headers: selecting, order, groups, heights, names, lights and drops.
#include "Rig.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

using namespace arrange_test;

namespace {

std::vector<TrackId> orderOf(Rig& r) {
    std::vector<TrackId> ids;
    for (const auto& t : r.song().tracks) ids.push_back(t->id);
    return ids;
}

}  // namespace

TEST_CASE("clicks on headers select tracks like files in a folder") {
    Rig r;
    r.click(70, r.name(r.lead));
    CHECK(r.editor().selectedTracks() == std::vector<TrackId>{r.lead});
    r.click(70, r.name(r.voice), kShift);
    CHECK(r.editor().selectedTracks().size() == 3);
    r.click(70, r.name(r.bass), kMod);
    CHECK(r.editor().selectedTracks().size() == 2);
    CHECK_FALSE(r.editor().isSelected(r.bass));
    r.click(70, r.name(r.lead));                    // of several only this one stays
    CHECK(r.editor().selectedTracks() == std::vector<TrackId>{r.lead});
}

TEST_CASE("a header is dragged to another place, in one step for undo") {
    Rig r;
    const auto before = orderOf(r);
    const auto steps = r.steps();
    r.drag(70, r.name(r.lead), 70, r.y(r.voice, 0.9f));
    CHECK(orderOf(r) == std::vector<TrackId>{r.bass, r.voice, r.lead});
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.doc().undo());
    r.frames(30);
    CHECK(orderOf(r) == before);
    // Up again, and dropped where it was: nothing to undo.
    r.drag(70, r.name(r.bass), 70, r.name(r.bass) + 8.0f);
    CHECK(orderOf(r) == before);
    CHECK(r.steps() == steps);
    // Esc lets everything stay.
    r.input.press(70, r.name(r.lead));
    r.input.drag(70, r.y(r.voice, 0.9f));
    r.frames(5);
    CHECK(r.input.key(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.input.release(70, r.y(r.voice, 0.9f));
    r.frames(30);
    CHECK(orderOf(r) == before);
}

TEST_CASE("the middle of a group takes a track in, and it can be dragged out again") {
    Rig r;
    REQUIRE(r.session->run("track_add", {{"type", "group"}, {"name", "All"}}));
    r.frames(30);
    TrackId group;
    for (const auto& t : r.song().tracks)
        if (t->type == TrackType::group) group = t->id;
    REQUIRE(group);
    r.drag(70, r.name(r.lead), 70, r.y(group, 0.5f));
    CHECK(r.track(r.lead).parent == group);
    r.drag(70, r.name(r.bass), 70, r.y(group, 0.5f));
    CHECK(r.track(r.bass).parent == group);
    CHECK(r.track(r.lead).parent == group);
    // Folded away with its light and controls, and back
    REQUIRE(r.session->run("track_view", {{"track", group.str()}, {"folded", true}}));
    r.frames(40);
    CHECK(r.input.findById("arrange." + r.lead.str()) == nullptr);
    selectTrack(r.ui, group);
    REQUIRE(r.shortcut("track.fold"));
    r.frames(40);
    CHECK(r.input.findById("arrange." + r.lead.str()) != nullptr);
    CHECK_FALSE(r.track(group).folded);
    // To the upper edge of the first track: out of the group
    r.drag(70, r.name(r.lead), 70, r.y(orderOf(r).front(), 0.1f));
    CHECK_FALSE(r.track(r.lead).parent);
    CHECK(orderOf(r).front() == r.lead);
}

TEST_CASE("a group does not go into itself") {
    Rig r;
    REQUIRE(r.session->run("track_group", {{"track", Json::array({r.lead.str(), r.bass.str()})}}));
    r.frames(30);
    const auto before = orderOf(r);
    TrackId group;
    for (const auto& t : r.song().tracks)
        if (t->type == TrackType::group) group = t->id;
    r.drag(70, r.name(group), 70, r.y(r.bass, 0.4f));
    CHECK(orderOf(r) == before);
    CHECK_FALSE(r.track(group).parent);
}

TEST_CASE("the lower edge changes the height; Ctrl does it for all, a double click resets it") {
    Rig r;
    const auto steps = r.steps();
    RectF h = r.placeOf("arrange." + r.lead.str());
    r.drag(80, h.bottom() - 1.0f, 80, h.bottom() + 39.0f);
    CHECK(r.track(r.lead).height == 86);
    CHECK(r.track(r.bass).height == 0);
    h = r.placeOf("arrange." + r.lead.str());
    CHECK(h.h == Approx(86.0f));
    r.drag(80, h.bottom() - 1.0f, 80, h.bottom() + 13.0f, kMod);
    CHECK(r.track(r.lead).height == 100);
    CHECK(r.track(r.bass).height == 100);
    CHECK(r.track(r.voice).height == 100);
    h = r.placeOf("arrange." + r.lead.str());
    r.input.click(80, h.bottom() - 1.0f);
    r.input.click(80, h.bottom() - 1.0f, {}, 2);
    r.frames(40);
    CHECK(r.placeOf("arrange." + r.lead.str()).h == Approx(46.0f));
    CHECK(r.steps() == steps);                          // looks are not part of the history
}

TEST_CASE("a double click on the name renames, Tab goes on with the next track") {
    Rig r;
    r.doubleClick(70, r.y(r.lead, 0.32f));
    REQUIRE(r.input.findById("arrange." + r.lead.str() + ".name") != nullptr);
    r.input.type("Hook");
    r.input.key(juce::KeyPress(juce::KeyPress::tabKey));
    r.frames(5);
    CHECK(r.track(r.lead).name == "Hook");
    REQUIRE(r.input.findById("arrange." + r.bass.str() + ".name") != nullptr);
    CHECK(r.editor().track == r.bass);
    r.input.type("Low");
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(5);
    CHECK(r.track(r.bass).name == "Low");
    CHECK(r.input.findById("arrange." + r.bass.str() + ".name") == nullptr);
    // F2 does the same for the selected track, Esc leaves it as it was.
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::F2Key)));
    r.frames(5);
    r.input.type("X");
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.frames(5);
    CHECK(r.track(r.bass).name == "Low");
}

TEST_CASE("light, S and R act on the whole selection; with Ctrl only this track is left") {
    Rig r;
    const auto press = [&](TrackId id, const char* what, juce::ModifierKeys mods = {}) {
        const RectF p = r.placeOf("arrange." + id.str() + "." + what);
        r.click(p.cx(), p.cy(), mods);
    };
    const auto steps = r.steps();
    press(r.lead, "on");
    CHECK(r.track(r.lead).mute);
    CHECK_FALSE(r.track(r.bass).mute);
    CHECK(r.steps() == steps + 1);
    r.click(70, r.name(r.lead));
    r.click(70, r.name(r.bass), kMod);
    press(r.bass, "solo");
    CHECK(r.track(r.lead).solo);
    CHECK(r.track(r.bass).solo);
    CHECK(r.steps() == steps + 2);
    press(r.bass, "solo", kMod);
    CHECK_FALSE(r.track(r.lead).solo);
    CHECK(r.track(r.bass).solo);
    press(r.bass, "solo", kMod);
    CHECK_FALSE(r.track(r.bass).solo);
    const auto now = r.steps();
    press(r.voice, "arm");
    CHECK(r.track(r.voice).armed);
    CHECK(r.steps() == now);                            // arming is no step for undo
}

TEST_CASE("holding a letter and going over other tracks sets them all, in one step") {
    Rig r;
    const RectF a = r.placeOf("arrange." + r.lead.str() + ".solo"), c = r.placeOf("arrange." + r.voice.str() + ".solo");
    const auto steps = r.steps();
    r.drag(a.cx(), a.cy(), c.cx(), c.cy(), {}, 12);
    CHECK(r.track(r.lead).solo);
    CHECK(r.track(r.bass).solo);
    CHECK(r.track(r.voice).solo);
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("volume and pan in the header move selected tracks together") {
    Rig r;
    r.click(70, r.name(r.lead));
    r.click(70, r.name(r.bass), kMod);
    const RectF v = r.placeOf("arrange." + r.lead.str() + ".volume");
    const auto steps = r.steps();
    r.drag(v.x + v.w * 0.7f, v.cy(), v.x + v.w * 0.5f, v.cy());
    CHECK(r.track(r.lead).volumeDb < 0.0);
    CHECK(r.track(r.bass).volumeDb == Approx(r.track(r.lead).volumeDb));
    CHECK(r.track(r.voice).volumeDb == 0.0);
    CHECK(r.steps() == steps + 1);
    // The wheel over a knob scrolls, it does not turn.
    const RectF p = r.placeOf("arrange." + r.lead.str() + ".pan");
    r.input.wheel(p.cx(), p.cy(), 0.0f, 1.0f);
    CHECK(r.track(r.lead).pan == 0.0);
    r.input.wheel(p.cx(), p.cy(), 0.0f, 1.0f, kAlt);
    CHECK(r.track(r.lead).pan != 0.0);
}

TEST_CASE("the stripe chooses a colour, for all selected tracks") {
    Rig r;
    r.click(70, r.name(r.lead));
    r.click(70, r.name(r.bass), kMod);
    r.click(9, r.y(r.lead));
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(r.view("arrange." + r.lead.str())));
    CHECK(r.editor().selectedTracks().size() == 2);
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
}

TEST_CASE("an instrument dropped between two tracks makes a new one, on a header it replaces the old one") {
    Rig r;
    auto* target = dynamic_cast<DropTarget*>(&r.view("arrange.headers"));
    REQUIRE(target != nullptr);
    const DeviceSpec* chip = findDeviceSpec("chip");
    REQUIRE(chip != nullptr);
    const DragItem item = deviceDrag(r.ui, *chip);
    const float top = r.placeOf("arrange.headers").y;
    CHECK(target->canDrop(item, 40, r.y(r.bass, 0.5f) - top));
    target->drop(item, 40, r.y(r.bass, 0.5f) - top);
    r.frames(5);
    CHECK(r.track(r.bass).devices.size() == 1);
    CHECK(r.song().tracks.size() == 3);
    CHECK(target->canDrop(item, 40, r.y(r.bass, 0.05f) - top));
    target->drop(item, 40, r.y(r.bass, 0.05f) - top);
    r.frames(5);
    REQUIRE(r.song().tracks.size() == 4);
    CHECK(orderOf(r)[0] == r.lead);
    CHECK(orderOf(r)[2] == r.bass);
    CHECK(r.song().tracks[1]->devices.size() == 1);
}

TEST_CASE("a new track goes where the line says, also into a group") {
    Rig r;
    r.click(70, r.name(r.lead));
    r.click(70, r.name(r.bass), kMod);
    CHECK(r.editor().selectedTracks().size() == 2);
    REQUIRE(r.shortcut("track.mute"));
    CHECK(r.track(r.lead).mute);
    CHECK(r.track(r.bass).mute);
    REQUIRE(r.shortcut("track.group"));                 // keys mean all selected tracks
    r.frames(40);
    CHECK(r.track(r.bass).parent == r.track(r.lead).parent);
    const TrackId group = r.track(r.lead).parent;
    REQUIRE(group);
    auto* target = dynamic_cast<DropTarget*>(&r.view("arrange.headers"));
    REQUIRE(target != nullptr);
    const DragItem item = deviceDrag(r.ui, *findDeviceSpec("chip"));
    const float top = r.placeOf("arrange.headers").y;
    // Between two members it becomes a member, on the group itself it goes behind it.
    target->drop(item, 40, r.y(r.bass, 0.05f) - top);
    r.frames(40);
    REQUIRE(r.song().tracks.size() == 5);
    CHECK(r.song().tracks[2]->parent == group);
    CHECK(r.song().tracks[3]->id == r.bass);
    target->drop(item, 40, r.y(group, 0.5f) - top);
    r.frames(40);
    REQUIRE(r.song().tracks.size() == 6);
    CHECK_FALSE(r.song().tracks[4]->parent);
    CHECK(r.song().tracks[5]->id == r.voice);
}

TEST_CASE("a double click below the headers adds a track") {
    Rig r;
    const RectF last = r.placeOf("arrange." + r.voice.str());
    r.doubleClick(80, last.bottom() + 70.0f);
    CHECK(r.song().tracks.size() == 4);
}

TEST_CASE("a track may vanish while its header is being dragged or typed in") {
    Rig r;
    r.input.press(70, r.name(r.lead));
    r.input.drag(70, r.y(r.voice, 0.9f));
    r.frames(2);
    REQUIRE(r.doc().edit(EditInfo("Delete", Actor::ai("Helper")), [&](Project& p) { return edit::removeTracks(p, {r.lead}); }));
    r.frames(3);
    r.input.drag(30, 200);
    r.input.release(30, 200);
    r.frames(10);
    CHECK(r.song().tracks.size() == 2);
    r.doubleClick(70, r.y(r.bass, 0.32f));
    REQUIRE(r.doc().edit(EditInfo("Delete", Actor::ai("Helper")), [&](Project& p) { return edit::removeTracks(p, {r.bass}); }));
    r.frames(10);
    CHECK(r.song().tracks.size() == 1);
}
