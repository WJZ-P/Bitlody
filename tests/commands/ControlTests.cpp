// Values that move: automation, and the knobs of MIDI controllers.
#include "Rig.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

void lead(Rig& rig) {
    rig.ok("track_add", {{"name", "Lead"}, {"sound", "poly"}});
    rig.ok("notes_write", {{"track", "Lead"}, {"text", "lead/4: C4 D4 E4 F4 | G4 F4 E4 D4"}});
}

}  // namespace

TEST_CASE("a fade is written, seen and cleared") {
    Rig rig;
    lead(rig);
    rig.ok("automation_write", Json::parse(R"({"ops":[{"op":"shape","track":"Lead","param":"volume","shape":"ramp","bars":"1-2","from":"-30dB","to":"-6dB"}]})"));
    REQUIRE(rig.track("Lead").automation.size() == 1);
    const auto& points = rig.track("Lead").automation.front()->points;
    REQUIRE(points.size() >= 2);
    CHECK(points.front().value == Catch::Approx(-30.0));
    CHECK(points.back().value == Catch::Approx(-6.0));
    CHECK(std::is_sorted(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; }));

    rig.ok("automation_points", Json::parse(R"({"track":"Lead","param":"cutoff","points":[{"at":"1","value":"300Hz"},{"at":"2","value":"6kHz","hold":true}]})"));
    CHECK(rig.track("Lead").automation.size() == 2);
    rig.ok("automation_lane_remove", {{"track", "Lead"}, {"param", "volume"}});
    CHECK(rig.track("Lead").automation.size() == 1);
    const auto error = rig.fails("automation_shape", Json::parse(R"({"track":"Lead","param":"cutof","shape":"sine","bars":"1-2","to":"1kHz"})"));
    CHECK_FALSE(error.message.empty());
}

TEST_CASE("knobs of a MIDI controller are mapped to parameters") {
    Rig rig;
    lead(rig);
    rig.ok("midi_map");
    CHECK(rig.data["mappings"].empty());
    rig.ok("midi_map_set", {{"track", "Lead"}, {"param", "cutoff"}, {"controller", 21}, {"from", "300Hz"}, {"to", "6kHz"}});
    rig.ok("midi_map_set", {{"track", "Lead"}, {"param", "volume"}, {"controller", 7}, {"channel", 2}});
    REQUIRE(rig.song().midiMap.size() == 2);
    CHECK(rig.song().midiMap[0].from > 0.0);
    CHECK(rig.song().midiMap[0].to < 1.0);
    rig.ok("midi_map");
    CHECK(rig.says("CC 21"));
    CHECK(rig.says("Hz"));

    // The same controller again: it drives only the new parameter.
    rig.ok("midi_map_set", {{"track", "Lead"}, {"param", "pan"}, {"controller", 21}});
    CHECK(rig.song().midiMap.size() == 2);
    rig.fails("midi_map_set", {{"track", "Lead"}, {"param", "pan"}, {"controller", 22}, {"from", "10R"}, {"to", "10R"}});
    rig.fails("midi_map_set", {{"track", "Lead"}, {"param", "pan"}, {"controller", 128}});

    rig.ok("midi_map_remove", {{"controller", 7}});
    CHECK(rig.song().midiMap.size() == 1);
    rig.fails("midi_map_remove", {{"controller", 7}});
    REQUIRE(rig.session.document().undo());
    CHECK(rig.song().midiMap.size() == 2);
    rig.ok("midi_map_remove", {{"all", true}});
    CHECK(rig.song().midiMap.empty());

    // Learning waits for the user; it can be called off.
    rig.ok("midi_learn", {{"track", "Lead"}, {"param", "cutoff"}});
    CHECK(rig.session.midiMapper().learning().has_value());
    rig.ok("midi_learn", {{"cancel", true}});
    CHECK_FALSE(rig.session.midiMapper().learning().has_value());
    rig.fails("midi_learn");
}
