// The audio graph on its own: timing, levels, routing and delay compensation, to the sample.
#include "EngineRig.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Matchers::WithinAbs;

TEST_CASE("Notes start on the exact sample, whatever the block size") {
    Project p = emptySong();
    std::vector<Note> notes;
    for (int i = 0; i < 32; ++i) notes.push_back(note(i * 0.25, 0.2, 40 + i));
    addPart(p, "impulse", notes);
    std::vector<int> expected;
    for (int i = 0; i < 32; ++i) expected.push_back(i * 6000);
    for (const int size : {1, 37, 128, 256, 1024}) {
        GraphRig rig(p);
        rig.blockSize = size;
        CHECK(hits(rig.play(0, 192000).l) == expected);
    }
}

TEST_CASE("Tempo changes and ramps are followed exactly") {
    Project p = emptySong();
    p.tempo = {{0, 100.0, false}, {beatsToTicks(4), 173.3, true}, {beatsToTicks(12), 61.7, true}, {beatsToTicks(16), 140.0, false}};
    std::vector<Note> notes;
    std::vector<int> expected;
    const TempoMap map(p);
    for (int i = 0; i < 80; ++i) {
        notes.push_back(note(i * 0.25, 0.1));
        expected.push_back(static_cast<int>(std::llround(map.ticksToSeconds(static_cast<double>(i * kTicks16th)) * 48000.0)));
    }
    addPart(p, "impulse", notes);
    p.normalise();
    GraphRig rig(p);
    const auto out = rig.play(0, expected.back() + 1000);
    CHECK(hits(out.l) == expected);
    // The position that devices see follows as well.
    const auto fx = addDevice(p, p.tracks[0]->id, "position");
    GraphRig other(p);
    const auto position = other.play(0, 480000);
    for (int i = 0; i < 480000; i += 1000) {
        const int grid = i / 128 * 128;
        CHECK_THAT(position.l[static_cast<std::size_t>(i)], WithinAbs(map.secondsToTicks(grid / 48000.0) / 960.0, 1.0e-4));
    }
    CHECK(fx);
}

TEST_CASE("Loops repeat with a constant length and restart notes") {
    Project p = emptySong(125.0);
    addPart(p, "impulse", {note(0, 0.5), note(1, 0.5), note(3.9, 1.0), note(5, 1)});
    p.loop = {true, beatsToTicks(1), beatsToTicks(4)};
    GraphRig rig(p);
    const auto out = rig.play(0, 23040 * 11);
    // One beat is 23040 frames: played once from 0, then bars from 1 to 4 again and again.
    std::vector<int> expected = {0};
    for (int pass = 0; pass < 4; ++pass)
        for (const double beat : {1.0, 3.9})
            if (const int at = static_cast<int>(std::lround((beat + 3 * pass) * 23040)); at < 23040 * 11) expected.push_back(at);
    CHECK(hits(out.l) == expected);

    // A note that crosses the loop end stops there.
    Project held = emptySong(125.0);
    addPart(held, "hold", {note(3.5, 4)});
    held.loop = {true, 0, beatsToTicks(4)};
    GraphRig other(held);
    const auto level = other.play(0, 23040 * 8);
    CHECK(level.l[static_cast<std::size_t>(23040 * 4 - 1)] == 0.125f);
    CHECK(level.l[static_cast<std::size_t>(23040 * 4)] == 0.0f);
    CHECK(level.l[static_cast<std::size_t>(23040 * 7.5) - 1] == 0.0f);
    CHECK(level.l[static_cast<std::size_t>(23040 * 7.5)] == 0.125f);
}

TEST_CASE("Repeated notes are released before they are struck again") {
    Project p = emptySong();
    addPart(p, "hold", {note(0, 1), note(1, 1), note(2, 1), note(1, 0.5, 72)});
    GraphRig rig(p);
    const auto out = rig.play(0, 24000 * 4);
    CHECK(out.l[23999] == 0.125f);
    CHECK(out.l[24000] == 0.25f);
    CHECK(out.l[36000] == 0.125f);
    CHECK(out.l[24000 * 3 - 1] == 0.125f);
    CHECK(out.l[24000 * 3] == 0.0f);
}

TEST_CASE("Starting inside a long note is silent, unless notes are chased") {
    Project p = emptySong();
    addPart(p, "hold", {note(0, 8), note(4, 1, 72)});
    GraphRig rig(p);
    CHECK(rig.play(2, 100).l[50] == 0.0f);
    CHECK(rig.run(24000 * 2).l.back() == 0.125f);       // the second note
    GraphRig chasing(p);
    chasing.chase = true;
    chasing.rebuild();
    CHECK(chasing.play(2, 100).l[50] == 0.125f);
}

TEST_CASE("Swing delays every second sixteenth and nothing else") {
    Project p = emptySong();
    p.swing = 2.0 / 3.0;
    addPart(p, "impulse", {note(0, 0.1), note(0.25, 0.1), note(0.5, 0.1), note(0.75, 0.1)});
    GraphRig rig(p);
    CHECK(hits(rig.play(0, 24000).l) == std::vector<int>{0, 8000, 12000, 20000});
}

TEST_CASE("Note chance is decided once per pass and is repeatable") {
    Project p = emptySong();
    std::vector<Note> notes;
    for (int i = 0; i < 400; ++i) {
        Note n = note(i * 0.01, 0.005);
        n.chance = 30;
        n.id = NoteId(static_cast<std::uint32_t>(i + 1));
        notes.push_back(n);
    }
    addPart(p, "impulse", notes);
    p.loop = {true, 0, beatsToTicks(4)};
    GraphRig a(p), b(p);
    b.blockSize = 77;
    const auto first = hits(a.play(0, 96000).l), second = hits(a.run(96000).l);
    CHECK(first == hits(b.play(0, 96000).l));
    CHECK(first != second);
    CHECK(first.size() > 80);
    CHECK(first.size() < 160);
}

TEST_CASE("0 dB in is 0 dB out, and faders do what they say") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 64)});
    GraphRig rig(p);
    CHECK(rig.play(0, 1000).l[500] == 0.125f);
    CHECK(rig.run(10).r[5] == 0.125f);

    p.editTrack(a)->volumeDb = -6.0;
    p.master.edit().volumeDb = -12.0;
    GraphRig quiet(p);
    CHECK_THAT(quiet.play(0, 1000).l[500], WithinAbs(0.125 * std::pow(10.0, -18.0 / 20.0), 1.0e-7));
    p.editTrack(a)->volumeDb = kSilenceDb;
    GraphRig silent(p);
    CHECK(hits(silent.play(0, 1000).l, 0.0f).empty());
}

TEST_CASE("Pan keeps the power constant and leaves the centre alone") {
    for (const double pan : {-1.0, -0.6, -0.2, 0.0, 0.3, 0.9, 1.0}) {
        Project p = emptySong();
        p.editTrack(addPart(p, "hold", {note(0, 64)}))->pan = pan;
        GraphRig rig(p);
        const auto out = rig.play(0, 1000);
        const double l = out.l[500] / 0.125, r = out.r[500] / 0.125;
        CHECK_THAT(l * l + r * r, WithinAbs(2.0, 1.0e-5));
        if (pan == 0.0) CHECK(l == 1.0);
        if (pan == -1.0) CHECK(r == 0.0);
        if (pan == 1.0) CHECK(l == 0.0);
        if (pan > 0.0) CHECK(r > l);
    }
}

TEST_CASE("Mute, solo, groups and returns") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 64)}), b = addPart(p, "hold", {note(0, 64), note(0, 64, 64)});
    const auto group = addTrack(p, TrackType::group, "Group"), send = addTrack(p, TrackType::fxReturn, "Return");
    p.editTrack(b)->parent = group;
    p.editTrack(b)->sends = {{send, 0.0, false, true}};
    const auto level = [](const Project& song) {
        GraphRig rig(song);
        return rig.play(0, 1000).l[900];
    };
    CHECK(level(p) == 0.625f);                          // a 0.125, b 0.25 and b again through the return
    Project q = p;
    q.editTrack(a)->mute = true;
    CHECK(level(q) == 0.5f);
    q = p;
    q.editTrack(b)->mute = true;
    CHECK(level(q) == 0.125f);
    q = p;
    q.editTrack(group)->mute = true;                    // also silences what the children send
    CHECK(level(q) == 0.125f);
    q = p;
    q.editTrack(b)->solo = true;                        // group and return stay open
    CHECK(level(q) == 0.5f);
    q = p;
    q.editTrack(group)->solo = true;
    CHECK(level(q) == 0.5f);
    q = p;
    q.editTrack(send)->solo = true;                     // only the return, still fed
    CHECK(level(q) == 0.25f);
    q = p;
    q.editTrack(send)->mute = true;
    CHECK(level(q) == 0.375f);
    q = p;
    q.editTrack(b)->volumeDb = -6.0;
    q.editTrack(b)->sends[0].preFader = true;
    CHECK_THAT(level(q), WithinAbs(0.125 + 0.25 * std::pow(10.0, -0.3) + 0.25, 1.0e-6));
    q.editTrack(b)->sends[0].enabled = false;
    CHECK_THAT(level(q), WithinAbs(0.125 + 0.25 * std::pow(10.0, -0.3), 1.0e-6));
}

TEST_CASE("Paths with different latency stay aligned") {
    // One hit on several tracks: whatever way it takes, everything arrives on the same sample.
    Project p = emptySong();
    const std::vector<Note> hit = {note(1, 0.5)};
    const auto dry = addPart(p, "impulse", hit), slow = addPart(p, "impulse", hit), grouped = addPart(p, "impulse", hit);
    const auto group = addTrack(p, TrackType::group, "Group"), wet = addTrack(p, TrackType::fxReturn, "Return");
    addDevice(p, slow, "latent", {{"frames", 700}});
    addDevice(p, slow, "latent", {{"frames", 311}});
    p.editTrack(grouped)->parent = group;
    addDevice(p, group, "latent", {{"frames", 2000}});
    p.editTrack(dry)->sends = {{wet, 0.0, false, true}};
    p.editTrack(slow)->sends = {{wet, 0.0, true, true}};
    addDevice(p, wet, "latent", {{"frames", 1500}});
    addDevice(p, p.master->id, "latent", {{"frames", 64}});
    GraphRig rig(p);
    CHECK(rig.plan->latency == 1011 + 1500 + 64);
    const auto out = rig.play(0, 48000);
    CHECK(hits(out.l) == std::vector<int>{24000 + rig.plan->latency});
    CHECK_THAT(out.l[static_cast<std::size_t>(24000 + rig.plan->latency)], WithinAbs(5.0, 1.0e-5));

    // A bypassed device has no latency.
    for (auto& d : p.editTrack(wet)->devices) d.edit().enabled = false;
    GraphRig other(p);
    CHECK(other.plan->latency == 2064);
    CHECK(hits(other.play(0, 48000).l) == std::vector<int>{24000 + 2064});
}

TEST_CASE("Sidechains arrive in time") {
    Project p = emptySong();
    const auto key = addPart(p, "impulse", {note(1, 0.5)}), listener = addPart(p, "impulse", {note(1, 0.5)});
    addDevice(p, key, "latent", {{"frames", 900}});
    addDevice(p, listener, "latent", {{"frames", 100}});
    addDevice(p, listener, "listen", {}, {{"sidechain", key.str()}});
    p.editTrack(key)->mute = true;                      // silent itself, but still heard by the sidechain
    GraphRig rig(p);
    CHECK(rig.plan->latency == 900);
    const auto out = rig.play(0, 48000);
    CHECK(hits(out.l) == std::vector<int>{24900});      // own signal
    CHECK(hits(out.r) == std::vector<int>{24900});      // the other one

    // The other way round: the source is early and waits.
    Project q = emptySong();
    const auto early = addPart(q, "impulse", {note(1, 0.5)}), late = addPart(q, "impulse", {note(1, 0.5)});
    addDevice(q, late, "latent", {{"frames", 1234}});
    addDevice(q, late, "listen", {}, {{"sidechain", early.str()}});
    q.editTrack(early)->mute = true;
    GraphRig other(q);
    const auto again = other.play(0, 48000);
    CHECK(hits(again.l) == std::vector<int>{25234});
    CHECK(hits(again.r) == std::vector<int>{25234});
}

TEST_CASE("A track without a sound of its own hears its sidechain") {
    // A compressor there has to know of the kick already when the pad comes in, wherever the blocks begin.
    for (const bool waits : {false, true}) {
        Project p = emptySong();
        const auto key = addPart(p, "hold", {note(1, 2)}), listener = addPart(p, "hold", {note(2, 0.5)});
        if (waits) addDevice(p, listener, "latent", {{"frames", 700}});
        addDevice(p, listener, "listen", {}, {{"sidechain", key.str()}});
        p.editTrack(key)->mute = true;
        GraphRig small(p), large(p);
        small.blockSize = 64;
        large.blockSize = 1024;
        const int late = small.plan->latency;
        const auto a = small.play(0, 100000), b = large.play(0, 100000);
        CHECK(a.r[static_cast<std::size_t>(24000 + late - 10)] == 0.0f);
        for (const int at : {24000 + 10, 47000, 49000, 71000}) CHECK(a.r[static_cast<std::size_t>(at + late)] == 0.125f);
        CHECK((a.l == b.l));
        CHECK((a.r == b.r));
    }
}

TEST_CASE("Tracks and sends that are removed or moved do not click") {
    // Constant signals show every step.
    const auto steepest = [](const std::vector<float>& x, float before) {
        float step = 0.0f;
        for (const float v : x) step = std::max(step, std::abs(v - std::exchange(before, v)));
        return step;
    };
    const float level = 0.125f, soft = 0.0011f;
    Project p = emptySong();
    const auto group = addTrack(p, TrackType::group, "Group"), wet = addTrack(p, TrackType::fxReturn, "Return");
    const auto a = addPart(p, "hold", {note(0, 64)}), b = addPart(p, "hold", {note(0, 64)});
    p.editTrack(b)->parent = group;
    const auto without = [](Project song, TrackId track) {
        std::erase_if(song.tracks, [&](const auto& t) { return t->id == track; });
        song.normalise();
        return song;
    };

    SECTION("a track that is heard") {
        GraphRig rig(p);
        CHECK(rig.play(0, 5000).l.back() == 2 * level);
        rig.set(without(p, a));
        const auto out = rig.run(5000).l;
        CHECK(steepest(out, 2 * level) < soft);
        CHECK(out[300] == level);
    }
    SECTION("a track that is not heard") {
        p.editTrack(group)->mute = true;
        GraphRig rig(p);
        CHECK(rig.play(0, 5000).l.back() == level);
        rig.set(without(p, b));
        CHECK(rig.run(1000).l == std::vector<float>(1000, level));
    }
    SECTION("the faders behind it count") {
        p.editTrack(group)->volumeDb = -40.0;
        p.master.edit().volumeDb = -40.0;
        GraphRig rig(p);
        const float before = rig.play(0, 5000).l.back();
        CHECK_THAT(before, WithinAbs(0.00125 + 0.0000125, 1.0e-6));
        rig.set(without(p, b));
        const auto out = rig.run(1000).l;
        CHECK(*std::max_element(out.begin(), out.end()) <= before);
        CHECK_THAT(out[900], WithinAbs(0.00125, 1.0e-6));
    }
    SECTION("into a group that changes nothing: not to be noticed") {
        GraphRig rig(p);
        rig.play(0, 5000);
        p.editTrack(a)->parent = group;
        rig.set(p);
        const auto out = rig.run(1000).l;
        CHECK(std::all_of(out.begin(), out.end(), [&](float x) { return std::abs(x - 2 * level) < 1.0e-6f; }));
        p.editTrack(a)->parent = {};
        rig.set(p);
        const auto back = rig.run(1000).l;
        CHECK(std::all_of(back.begin(), back.end(), [&](float x) { return std::abs(x - 2 * level) < 1.0e-6f; }));
    }
    SECTION("out of a group with effects, which is deleted") {
        addDevice(p, group, "gain", {{"gain", -20.0}});
        GraphRig rig(p);
        CHECK_THAT(rig.play(0, 5000).l.back(), WithinAbs(1.1 * level, 1.0e-6));
        p.editTrack(b)->parent = {};
        rig.set(without(p, group));
        const auto out = rig.run(1000).l;
        CHECK(steepest(out, 1.1f * level) < soft);
        CHECK_THAT(out[900], WithinAbs(2 * level, 1.0e-6));
    }
    SECTION("a send") {
        p.editTrack(a)->sends = {{wet, 0.0, false, true}};
        GraphRig rig(p);
        CHECK(rig.play(0, 5000).l.back() == 3 * level);
        p.editTrack(a)->sends.clear();
        rig.set(p);
        const auto out = rig.run(1000).l;
        CHECK(steepest(out, 3 * level) < soft);
        CHECK(out[900] == 2 * level);
        p.editTrack(a)->sends = {{wet, 0.0, false, true}};
        rig.set(p);
        const auto again = rig.run(1000).l;
        CHECK(steepest(again, 2 * level) < soft);
        CHECK(again[900] == 3 * level);
    }
    SECTION("a track whose sound still waits for others") {
        addDevice(p, b, "latent", {{"frames", 700}});
        GraphRig rig(p);
        CHECK(rig.play(0, 5000).l.back() == 2 * level);
        rig.set(without(p, a));
        const auto out = rig.run(1000).l;
        CHECK(steepest(out, 2 * level) < soft);
        CHECK(out[900] == level);
    }
}

TEST_CASE("Feedback is refused and the rest keeps playing") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 64)});
    const auto one = addTrack(p, TrackType::fxReturn, "One"), two = addTrack(p, TrackType::fxReturn, "Two");
    p.editTrack(a)->sends = {{one, 0.0, false, true}};
    p.editTrack(one)->sends = {{two, 0.0, false, true}};
    p.editTrack(two)->sends = {{one, 0.0, false, true}};
    addDevice(p, a, "listen", {}, {{"sidechain", two.str()}});
    GraphRig rig(p);
    CHECK(rig.plan->warnings.size() == 2);
    CHECK(rig.plan->warningsZh.size() == 2);
    CHECK(rig.play(0, 1000).l[900] == 0.375f);          // itself, One, One through Two
}

TEST_CASE("Automation follows its curve") {
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 64)});
    AutomationLane lane;
    lane.id = p.makeId<LaneId>();
    lane.target.param = "volume";
    lane.points = {{0, 0.0}, {beatsToTicks(2), -20.0}, {beatsToTicks(3), -20.0, 0.0, true}, {beatsToTicks(4), 0.0}};
    p.editTrack(t)->automation.emplace_back(lane);
    GraphRig rig(p);
    const auto out = rig.play(0, 24000 * 5);
    const ParamSpec& spec = *mixerParam("volume");
    std::vector<AutomationPoint> normal = lane.points;
    for (auto& point : normal) point.value = spec.toNormal(point.value);
    for (int i = 0; i < 24000 * 5; i += 128) {
        const double expected = dbToGain(spec.fromNormal(automationAt(normal, i / 25.0, 0.0)));
        if (i > 24000 * 4 - 256 && i < 24000 * 4 + 256) continue;       // the jump at beat 4 takes one grid step
        CHECK_THAT(out.l[static_cast<std::size_t>(i)], WithinAbs(0.125 * expected, 2.0e-4));
    }

    // A device parameter, and the knob takes over when the lane is switched off.
    Project q = emptySong();
    const auto u = addPart(q, "hold", {note(0, 64)});
    const auto gain = addDevice(q, u, "gain", {{"gain", -6.0}});
    AutomationLane other;
    other.id = q.makeId<LaneId>();
    other.target = {gain, "gain"};
    other.points = {{0, -20.0, 0.0, true}, {beatsToTicks(1), 0.0}};
    q.editTrack(u)->automation.emplace_back(other);
    GraphRig device(q);
    const auto heard = device.play(0, 48000);
    CHECK_THAT(heard.l[1000], WithinAbs(0.0125, 1.0e-6));
    CHECK_THAT(heard.l[24000 + 127], WithinAbs(0.125, 1.0e-6));
    q.editTrack(u)->automation[0].edit().enabled = false;
    device.set(q);
    CHECK_THAT(device.run(1000).l[900], WithinAbs(0.125 * std::pow(10.0, -0.3), 1.0e-6));
}

TEST_CASE("Automation is applied where its sound is when there is latency") {
    // The fader sits behind a device with latency; the change must hit the same notes as without.
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 64)});
    AutomationLane lane;
    lane.id = p.makeId<LaneId>();
    lane.target.param = "mute";
    lane.points = {{0, 0.0, 0.0, true}, {beatsToTicks(1), 1.0, 0.0, true}, {beatsToTicks(2), 0.0, 0.0, true}};
    p.editTrack(t)->automation.emplace_back(lane);
    addDevice(p, t, "latent", {{"frames", 12800}});
    GraphRig rig(p);
    const auto out = rig.play(0, 24000 * 4);
    CHECK(out.l[12800 + 24000 - 300] == 0.125f);
    CHECK(out.l[12800 + 24000 + 300] == 0.0f);
    CHECK(out.l[12800 + 48000 - 300] == 0.0f);
    CHECK(out.l[12800 + 48000 + 300] == 0.125f);
}

TEST_CASE("Note effects change the notes that instruments get") {
    Project p = emptySong();
    const auto t = addPart(p, "pitch_meter", {note(0, 1, 60)});
    addDevice(p, t, "transpose", {{"steps", 7}});
    GraphRig rig(p);
    CHECK(rig.play(0, 100).l[50] == 0.067f);
}

TEST_CASE("Broken devices are silenced and cannot damage the rest") {
    for (const int mode : {1, 2, 3}) {
        Project p = emptySong();
        const auto t = addPart(p, "hold", {note(0, 64)});
        const auto bad = addDevice(p, t, "broken");
        addPart(p, "hold", {note(0, 64)});
        GraphRig rig(p);
        CHECK(rig.play(0, 1000).l[900] == 0.25f);
        p.editDevice(bad)->params["mode"] = mode;
        rig.set(p);
        const auto out = rig.run(1000);
        CHECK(std::all_of(out.l.begin(), out.l.end(), [](float x) { return std::isfinite(x) && std::abs(x) <= 0.25f; }));
        CHECK(out.l[900] == 0.125f);
        p.editDevice(bad)->params["mode"] = 0;
        rig.set(p);
        CHECK(rig.run(1000).l[900] == 0.25f);
    }
}

TEST_CASE("Helpers change nothing about the sound") {
    Project p = emptySong(133.0);
    std::mt19937 random(7);
    std::vector<TrackId> returns, groups;
    for (int i = 0; i < 2; ++i) returns.push_back(addTrack(p, TrackType::fxReturn, "Return"));
    for (int i = 0; i < 3; ++i) groups.push_back(addTrack(p, TrackType::group, "Group"));
    p.editTrack(groups[1])->parent = groups[0];
    for (const auto g : groups) addDevice(p, g, "latent", {{"frames", static_cast<double>(random() % 500)}});
    for (int i = 0; i < 24; ++i) {
        std::vector<Note> notes;
        for (int k = 0; k < 60; ++k) {
            const auto start = random() % 64, length = random() % 20, pitch = random() % 48, velocity = random() % 80;      // one after the other: the same song everywhere
            notes.push_back(note(start * 0.25, 0.1 + length * 0.1, 36 + static_cast<int>(pitch), 40 + static_cast<int>(velocity)));
        }
        const auto t = addPart(p, "tone", notes);
        Track& track = *p.editTrack(t);
        track.pan = (random() % 200) / 100.0 - 1.0;
        track.volumeDb = -static_cast<double>(random() % 20);
        if (i % 3 == 0) track.parent = groups[random() % 3];
        if (i % 2 == 0) track.sends = {{returns[random() % 2], -6.0, i % 4 == 0, true}};
        if (i % 5 == 0) addDevice(p, t, "latent", {{"frames", static_cast<double>(random() % 3000)}});
        if (i > 4 && i % 7 == 0) addDevice(p, t, "listen", {}, {{"sidechain", p.tracks[static_cast<std::size_t>(6 + i % 3)]->id.str()}});
    }
    p.loop = {true, beatsToTicks(2), beatsToTicks(9)};
    p.normalise();
    GraphRig serial(p), parallel(p), otherBlocks(p);
    parallel.workers.start({4, false, 48000.0, 256, {}});
    REQUIRE(parallel.workers.threads() == 4);
    parallel.threads = engine::Graph::Threads::all;
    otherBlocks.blockSize = 1024;
    const auto a = serial.play(0, 480000), b = parallel.play(0, 480000), c = otherBlocks.play(0, 480000);
    CHECK(hits(a.l).size() > 100000);
    // As one truth value, because Catch would print half a million numbers. Blocks of another size may differ in the last
    // bit: compilers calculate the ends of a loop in another way than its middle.
    const auto farthest = [](const std::vector<float>& x, const std::vector<float>& y) {
        double most = x.size() == y.size() ? 0.0 : 1.0e9;
        for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i) most = std::max(most, static_cast<double>(std::abs(x[i] - y[i])));
        return most;
    };
    CHECK(farthest(a.l, b.l) == 0.0);
    CHECK(farthest(a.r, b.r) == 0.0);
    CHECK(farthest(a.l, c.l) < 1.0e-6);
    CHECK(farthest(a.r, c.r) < 1.0e-6);
}
